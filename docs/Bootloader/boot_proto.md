# boot_proto（boot_proto.c）

> 组件文档 | 代码行数：193 | 最后核对：`bd51f29`

## 一、总作用

它是维护模式（USB CDC）的**协议服务端**：把 [boot_usb](boot_usb.md) 收到的字节流喂给主固件的 `SerialProto_Feed`，然后处理组好的帧——`SYS_INFO` / 全部 `FS_*` / `OTA_APPLY` / `SYS_REBOOT`。
**组帧与校验完全复用主固件的 `SerialProto.c`**（CMake 里编译定义 `BOOTLOADER` 切换投递方式：帧直接回调本文件的 `Boot_Proto_OnFrame`，不发消息队列），所以上位机代码不需要区分"运行在主程序"还是"停在 bootloader"。
关键设计：`OTA_APPLY` **不直接擦写内部 Flash**，只校验升级包并写一个 `REQ.BIN` 然后重启，真正的搬运留给下一次上电的 [boot_ota](boot_ota.md)——这样掉电/中断都能幂等重来。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Boot_Proto_Poll` | 函数 | `Inc/boot.h:307` | 由 `Stay_Forever` 每圈调用：把 USB 环形缓冲取空并喂给解析器 |
| `Boot_Proto_OnFrame` | 函数 | `SerialProto.c:22`（extern 声明） | `SerialProto.c` 在 `#ifdef BOOTLOADER` 下直接调用的帧回调 |
| `BOOT_FEATURE_BITS` | 宏 `0x0001\|0x0004\|0x0008\|0x0010` | `boot_proto.c:19` | 特性位：bit0 USB / bit2 FS / bit3 OTA / **bit4 维护模式**。主固件报的是 `0x000F`（无 bit4），上位机据此识别"设备停在 bootloader" |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Boot_Proto_Poll(void)` | `boot_proto.c:184` | 循环 `Boot_Usb_Read(chunk, 128)` 直到读空，每块调 `SerialProto_Feed(LINK_USB, chunk, n)`。一次取 128 字节以减少长帧的循环次数 |
| `void Boot_Proto_OnFrame(const ProtoFrame_t *frame)` | `boot_proto.c:179` | 单行转发到 `static handle()`；**在主循环上下文执行，所以可以放心做文件操作** |
| `static void handle(const ProtoFrame_t *req)` | `boot_proto.c:130` | 分发命令，见下方命令表；处理完先 `reply()` 再按需 `HAL_Delay(300)` + `__disable_irq()` + `NVIC_SystemReset()` |
| `static uint8_t cmd_info(uint8_t *out, uint16_t *out_len)` | `boot_proto.c:41` | 拼 `SYS_INFO` 负载：PROTO_VER / 固件串 "XM Power Kit Bootloader" / 参数个数 0 / 参数字节 0 / 特性位 / 蓝牙波特率 0 / 总容量 KB / 空闲 KB。**字段顺序与主固件 `Serial_HandleSysInfo`（`SerialCoreTask.c:85-113`）逐字节一致** |
| `static uint8_t cmd_apply(uint8_t *out, uint16_t *out_len)` | `boot_proto.c:80` | ① `Boot_FindPackage` 找包（无 → `ST_E_NOTFOUND`）② `Boot_Pkg_Load` 校验（失败 → 回 13 字节明细后返回 `ST_E_CRC`）③ 读状态记录取 `token+1` ④ 写 8 字节 `REQ.BIN`（op=UPGRADE）。**不搬固件，不重启**（重启由 `handle` 统一做） |
| `static void reply(uint8_t cmd, uint8_t seq, uint8_t status, const uint8_t *data, uint16_t len)` | `boot_proto.c:24` | 组 `[status][data...]` 后 `SerialProto_Send(LINK_USB, ...)`。`out` 是 `PROTO_MAX_PAYLOAD+1`=513 字节的静态缓冲 |

### 命令表（`boot_proto.c:136-166`）

| CMD | 值 | 处理 | 结束后重启 |
|---|---|---|---|
| `CMD_SYS_INFO` | 0x01 | `cmd_info` | 否 |
| `CMD_FS_LIST/READ/WRITE/DELETE/RENAME/MKDIR/STAT/INFO/SYNC` | 0x20~0x28 | 直接转发主固件 `FileService_Handle` | 否 |
| `CMD_OTA_APPLY` | 0x36 | `cmd_apply` | **成功时是** |
| `CMD_SYS_REBOOT` | 0x02 | 回 `ST_OK` | 是 |
| 其余（含 `CMD_OTA_INFO/BEGIN/DATA/COMMIT/ABORT/ROLLBACK`、`CMD_PARAM_*`、`CMD_SYS_BT_BAUD`） | — | 回 `ST_E_UNSUPPORTED` | 否 |

### `cmd_apply` 失败应答（13 字节，`boot_proto.c:98-102`）

| 偏移 | 内容 |
|---|---|
| 0 | `pkg.reason`（`BOOT_PKG_E_*`，0~5） |
| 1~4 | `pkg.file_size`（u32 小端） |
| 5~8 | `pkg.want_crc`（u32） |
| 9~12 | `pkg.got_crc`（u32） |

注意：状态码固定返回 `ST_E_CRC`，**具体原因看负载第 0 字节**。

## 四、依赖关系

- 依赖：[boot_img](boot_img.md)（`Boot_FindPackage`/`Boot_Pkg_Load`）、[boot_state](boot_state.md)（`Boot_State_Load`）、[boot_usb](boot_usb.md)（`Boot_Usb_Read`/`Boot_Usb_Send`/`Boot_Usb_Configured`）、[boot_crc](boot_crc.md)、主固件 `SerialProto.c`（`SerialProto_Feed/Send`）与 `FileService.c`（`FileService_Handle/GetCapacity`）
- 被依赖：[boot_main](boot_main.md) 的 `Stay_Forever`（每圈 `Boot_Proto_Poll`）、`SerialProto.c:177`（帧回调）；上位机"写入并安装"流程
- 协议定义：[SerialCoreTask.h](../../UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h)（帧格式、CMD/状态枚举）、[FileService](../UserCode/Task/FileService.md)

## 五、与主固件的一致性核对（逐项）

| 检查项 | 主固件 | bootloader | 结论 |
|---|---|---|---|
| 帧格式 `A5 5A LEN(2) CMD SEQ ... CRC16` | `SerialProto.c` | 同一个 `SerialProto.c`（`BOOTLOADER` 宏） | **完全一致**，同一份源码编译 |
| CRC16-CCITT-FALSE | `SerialProto.c:29` | 同上 | 一致 |
| `SYS_INFO` 字段顺序 | `SerialCoreTask.c:95-110` | `boot_proto.c:49-68` | **一致**（ver, len, fw, 参数个数, 参数字节, 特性位, 波特率, 总KB, 空闲KB） |
| 特性位 | `0x000F` | `0x0011 + 0x0004 + 0x0008 = 0x001D` | **有意不同**：bit1(BT) 在主固件置 1，bootloader 置 0；bit4 只有 bootloader 置 1，这正是上位机判断"维护模式"的依据 |
| 参数个数/字节数 | `Param_Number` / 248 | 0 / 0 | **有意不同**：维护模式没有参数，上位机会据此置灰参数页 |
| `FS_*` 命令 | `FileService_Handle` | 同一个 `FileService.c` | **完全一致**，同一份源码编译 |
| `OTA_APPLY` | 主固件**不支持**（`Serial_Handle` 的 case 列表里没有 0x36） | bootloader 支持 | 一致（`OtaService.h:66` 也注明 −APPLY 只在 bootloader 处理） |
| `OTA_*` 其余命令 | `Ota_Handle` | `ST_E_UNSUPPORTED` | 一致：维护模式下上传走"`FS_WRITE` 写 /ota/FW.BIN + `OTA_APPLY`" |
| `REQ.BIN` 令牌 | `next_token() = flash->token + 1`（`OtaService.c:101-112`） | `rec.token + 1`（`boot_proto.c:109`） | 算法等价（都用 bootloader 记录里的 token+1）；但 bootloader 处理完会把 `token` 写进记录，主固件用记录值，二者一致 |
| `REQ.BIN` CRC | `CRC32(前6字节) & 0xFFFF`（`OtaService.c:168`） | 读时校验标准或 legacy 两种（`boot_ota.c:30-31`） | 一致；应用写的记录 bootloader 能用标准算法验过 |
| 升级包头 `ota_head_t` / `boot_pkg_head_t` | `OtaService.h:44-53` | `Inc/boot.h:68-78` | **字段一一对应、均 80 字节** |

## 六、约束与陷阱

- **`OTA_APPLY` 必须走"写 REQ + 重启"，不能在维护循环里直接擦写**（`boot_proto.c:75-79` 注释）：维护模式的 USB 中断与 Flash 擦写（单扇区最长约 2s，128KB）同时进行会让上位机超时；而且重启后才复用 `Boot_Ota_Boot` 的"应用无效就续装"逻辑，掉电可恢复。
- **应答必须先于复位**：`handle` 在 `reply()` 之后才 `HAL_Delay(300)` + `NVIC_SystemReset()`（`boot_proto.c:168-175`）。主固件对应的是 `Serial_RebootIfPending` 的 500ms；**不要缩短这个延时**，否则上位机收不到 ACK。
- **`Boot_Usb_Send` 有 500ms 等待上限**（见 [boot_usb](boot_usb.md)），而 `reply` 忽略其返回值：上位机没在收（例如刚复位）时这一帧会**静默丢失**，不会报错。
- **`cmd_apply` 校验的是"`/ota` 里找到的第一个包"**：`Boot_FindPackage` 优先 `FW.BIN`，没有就扫第一个 `.BIN`。如果 `/ota` 里残留了别的 `.bin` 而恰好没有 `FW.BIN`，会被校验后当成升级包——所以**失败时上位机要先确认文件名**。
- **维护模式没有 `PARAM_*` 命令**：上位机在 bootloader 里改不了参数，只能先修好固件让应用起来。
- **`Feature bits` 的 bit4 是唯一的"我在 bootloader"标识**（`boot_proto.c:19`）：改这一位会让上位机把维护模式当成正常运行的主程序（参数页可编辑但写不进去）。

## 七、待确认

- **`SerialProto.c` 在 `BOOTLOADER` 下把帧放在 `static ProtoFrame_t frame` 里**（`SerialProto.c:164`），并注释"bootloader 栈很小"。`ProtoFrame_t` 含 `data[512]`，约 519 字节；这是 RAM 里的固定开销（远小于 39KB 的 bss 余量，无风险）。
- 主固件 `Serial_HandleSysInfo` 把固件版本串截断到 40 字节（`SerialCoreTask.c:91-93`），bootloader 的 `BOOT_FW_STRING` 只有 22 字节，无截断。
- `cmd_info` 的"参数个数"写 0 而"参数字节数"也写 0（`boot_proto.c:56-58`）；若上位机以"参数字节数==0"判断"无参数"，与"参数个数==0"是冗余判据。
