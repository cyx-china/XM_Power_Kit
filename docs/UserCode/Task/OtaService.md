# OtaService（OtaService.c/OtaService.h）

> 组件文档 | 代码行数：549 + 68 | 最后核对：本次 P0-10/11/12 提交

## 一、总作用

应用侧（非 bootloader）的 OTA 服务：接收上位机推上来的新固件包并写入外部 Flash 的 `0:/ota/FW.BIN`，提交时把**当前正在运行的镜像**备份成 `0:/ota/PREV.BIN` 作为回滚源，然后写 `0:/ota/REQ.BIN` 请求重启，由 bootloader 开机时把 `FW.BIN` 搬进内部 Flash。它还负责**启动确认**：应用启动成功后写 `0:/ota/BOOTOK.BIN`，bootloader 据此判定新版本可用；连续 3 次没确认就自动回滚。它与 bootloader 之间**没有函数调用**，全部通过外部 Flash 上的 4 个文件 + 内部 Flash 的 OTA 状态记录交互。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Ota_Handle(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | 函数 | `OtaService.h:60` | 6 条 OTA 命令分发，返回 `ProtoStatus_t` |
| `Ota_RebootPending(void)` | 函数 | `OtaService.h:63` | 一次性查询并清零；COMMIT / ROLLBACK 成功后为 true，由 [SerialCoreTask](SerialCoreTask.md) 在应答发完后复位 |
| `Ota_BootConfirm(void)` | 函数 | `OtaService.h:57` | 启动确认；`InitTask.c:166` 在 `f_mount` 成功后**紧接着**调用 |
| `ota_head_t` | 结构体 | `OtaService.h:44` | 80 字节升级包包头，与 `Bootloader/Inc/boot.h` 的 `boot_pkg_head_t` 字段一一对应 |
| `OTA_APP_ADDR` / `OTA_APP_MAX` | 宏 | `OtaService.h:37-38` | `0x08010000` / 448KB，**不能改**（链接脚本与 bootloader 都写死） |
| `OTA_DIR` / `OTA_FILE_FW` / `OTA_FILE_PREV` / `OTA_FILE_BOOTOK` / `OTA_FILE_REQ` | 宏 | `OtaService.h:28-32` | `0:/ota`、`0:/ota/FW.BIN`、`PREV.BIN`、`BOOTOK.BIN`、`REQ.BIN` |
| `OTA_MAGIC` / `OTA_BOARD` | 宏 | `OtaService.h:35-36` | `"XMK7OTA1"` / `"XM_Power_Kit_V7"` |
| `OTA_OP_UPGRADE` / `OTA_OP_ROLLBACK` | 宏 | `OtaService.h:40-41` | 1 / 2，REQ.BIN 的 `op` 字段 |
| `OTA_HEAD_SIZE` | 宏 | `OtaService.h:34` | 80 |
| `OTA_FEATURE_BITS` | 宏 | `OtaService.h:66` | `0x0001U`；**未被任何代码使用**（SYS_INFO 实际用 `SerialCoreTask.c:102` 的 `0x000F`） |

跨文件可见的全局变量：无。上传会话状态 `s_file` / `s_open` / `s_written` / `s_crc` / `s_head` / `s_reboot` 全是文件私有 static。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void crc_init(void)` | `OtaService.c:63` | 首次调用时生成 16 项半字节 CRC32 表（`0xEDB88320`），只占 64B RAM |
| `static uint32_t crc_update(uint32_t crc, const void *buf, uint32_t len)` | `OtaService.c:77` | 标准 CRC-32/ISO-HDLC（初值取反、结果取反、可按块增量）；与 zlib `crc32`、`Boot_Crc32` 等价 |
| `static uint32_t app_image_size(void)` | `OtaService.c:91` | `&_image_end - OTA_APP_ADDR`，即当前固件在内部 Flash 中占用的实际长度 |
| `static void read_record(ota_record_t *rec)` | `OtaService.c:96` | **按日志扫描** `0x0800C000` 起的 256 个 64B 槽，取 `serial` 最大且 `magic` 正确者；全扫不到时退回「只认槽 0 的 magic」（兼容旧 bootloader 的单条记录）。**故意不校验 CRC** |
| `static bool close_strict(FIL *file)` | `OtaService.c:135` | `f_close` 失败时删掉刚写的文件并返回 false；`ota_begin`/`ota_commit` 用它替代裸 `f_close` |
| `static uint32_t next_token(void)` | `OtaService.c:139` | `read_record` 取 `token` + 1（空白 Flash 的 `0xFFFFFFFF` 当 0），保证比 bootloader 记的值大 |
| `static bool head_from_file(const char *path, ota_head_t *head)` | `OtaService.c:154` | 读 80 字节包头并校验 magic，用于 OTA_INFO 展示 PREV/FW 信息 |
| `static bool write_bootok(const char *version)` | `OtaService.c:171` | 写 44 字节 `BOOTOK.BIN`：magic `'BOK1'` + version[32] + token + 前 40 字节的 CRC32 |
| `static bool write_req(uint16_t op)` | `OtaService.c:198` | 写 8 字节 `REQ.BIN`：token + op + 前 6 字节 CRC32 低 16 位 |
| `static bool snapshot_current(void)` | `OtaService.c:223` | 把当前镜像（`OTA_APP_ADDR` 起 `app_image_size()` 字节）连同 80 字节包头写进 `PREV.BIN`，按 512 字节分块 |
| `void Ota_BootConfirm(void)` | `OtaService.c:263` | 状态记录是 `WAIT_BOOTOK` 且记录里的版本 == `SYS_VERSION_CODE` 时写 BOOTOK 并删 REQ；否则什么都不做，让 bootloader 累加失败次数 |
| `static uint8_t ota_info(uint8_t *out, uint16_t *out_len)` | `OtaService.c:289` | 回 84 字节：文件标志位、上传中标志、当前镜像大小、PREV 版本/大小、FW 版本/大小/CRC、失败计数、状态 |
| `static uint8_t ota_begin(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | `OtaService.c:326` | 校验 80 字节包头（magic、head_crc、load_addr、size、board）后用 `FA_CREATE_ALWAYS` 建 `FW.BIN` 并先写包头，开始新的上传会话 |
| `static uint8_t ota_data(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | `OtaService.c:377` | 按 `offset == 80 + s_written` 严格顺序追加写，增量更新 `s_crc`；偏移不符回期望偏移供主机续传 |
| `static uint8_t ota_commit(void)` | `OtaService.c:414` | 校验长度与 CRC → `close_strict` → `snapshot_current()` → `write_req(OTA_OP_UPGRADE)` → `s_reboot = true` |
| `static uint8_t ota_abort(void)` | `OtaService.c:449` | 关闭会话并删掉 `FW.BIN`，清 `s_written` |
| `static bool verify_pkg_crc(const char *path, const ota_head_t *head)` | `OtaService.c:461` | **P0-10 新增**：按 512B 分块流式重算 `FW.BIN`/`PREV.BIN` 的镜像 CRC，并复算 48 字节包头 CRC；任一不符返回 false |
| `static uint8_t ota_rollback(void)` | `OtaService.c:499` | `PREV.BIN` 存在 → `verify_pkg_crc` 校验 → 通过才 `write_req(OTA_OP_ROLLBACK)` 并 `s_reboot = true`；文件不存在回 `ST_E_NOTFOUND`，CRC 不符回 `ST_E_CRC`（7） |
| `uint8_t Ota_Handle(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | `OtaService.c:516` | 6 条 OTA 命令分发（`CMD_OTA_APPLY` 不在此，只在 bootloader 处理） |
| `bool Ota_RebootPending(void)` | `OtaService.c:543` | 读后清的 `s_reboot` |

## 四、依赖关系

- 依赖：FATFS（`ff.h`）、`_image_end`（`STM32F407xx_FLASH.ld:208`）、`SYS_VERSION_CODE`（`UserTask.h:35`）、[SerialCoreTask](SerialCoreTask.md) 的协议定义与 `ser_get_u32/ser_put_u32`
- 被依赖：[SerialCoreTask](SerialCoreTask.md)（OTA 6 条命令 + 重启门控）、[InitTask](InitTask.md)（`Ota_BootConfirm`）
- 跨固件依赖：[boot_ota](../../Bootloader/boot_ota.md)（开机决策）、[boot_proto](../../Bootloader/boot_proto.md)（维护模式 `CMD_OTA_APPLY`）、[boot_state](../../Bootloader/boot_state.md)（状态记录读写）

## 五、约束与陷阱

### 5.1 分区与文件交互（固件侧与 bootloader 双向核对）

| 项 | 地址 / 大小 | 定义处 | 说明 |
|---|---|---|---|
| bootloader | `0x08000000` / 48KB | `Bootloader/Inc/boot.h:16` | sector0；应用**不能**烧到这里 |
| OTA 状态记录 | `0x0800C000` / 16KB | `Bootloader/Inc/boot.h:17` | sector 3，**256 槽 × 64 字节的追加日志**（`boot_record_t` 64 字节）；**只由 bootloader 写**，应用只读扫描（`OtaService.c:28/47/48`） |
| 应用 | `0x08010000` / 448KB | `Bootloader/Inc/boot.h:18-19`、`OtaService.h:37-38`、`STM32F407xx_FLASH.ld:61` | sector2~7；链接脚本 `FLASH ORIGIN = 0x8010000, LENGTH = 448K` |
| `0:/ota/FW.BIN` | 外部 Flash | `OtaService.h:29` / `boot.h:39` | 80 字节包头 + 镜像；bootloader 搬完后删除 |
| `0:/ota/PREV.BIN` | 外部 Flash | `OtaService.h:30` / `boot.h:40` | 升级前镜像快照（同样带 80 字节包头），回滚源，**bootloader 不会删** |
| `0:/ota/BOOTOK.BIN` | 外部 Flash，44 字节 | `OtaService.h:31` / `boot.h:41` | 应用写；bootloader 确认后自己删 |
| `0:/ota/REQ.BIN` | 外部 Flash，8 字节 | `OtaService.h:32` / `boot.h:42` | 应用写；bootloader **读到就立刻删**（`boot_ota.c:166`） |

`ota_record_t` 与 bootloader 的 `boot_record_t` 结构完全一致：`magic / serial / state / fail_count / version[32] / token / app_crc / app_size / crc`（共 64 字节）；`state` 只有 `0=IDLE`、`1=WAIT_BOOTOK`（`OtaService.c:30` 对应 `boot.h:49-50`）。`app_crc/app_size` 是 P0-12 加的镜像指纹，由 bootloader 搬运后写入，应用只读取展示、**不要改写**。
**读取规则与 bootloader 相同**：扫描 256 个槽，取 `serial` 最大且 `magic` 正确者（P0-11 的追加日志），不再假设「记录永远在 `0x0800C000` 第一条」。

### 5.2 完整升级 / 回滚时序

1. 上位机 `OTA_BEGIN`(包头) → 应用建 `FW.BIN` 写头；`OTA_DATA` 按 432 字节分块推镜像（`V7上位机/protocol.py:34` 的 `OTA_CHUNK = 432`）。
2. `OTA_COMMIT` → 校验 CRC → 备份当前镜像为 `PREV.BIN` → 写 `REQ.BIN(op=1, token=N+1)` → `s_reboot`。
3. [SerialCoreTask](SerialCoreTask.md) 在应答后 `osDelay(500)` 再复位。
4. bootloader 开机 `Boot_Ota_Boot`：读到 `REQ.BIN` 立即删掉（`boot_ota.c:164-166`），搬 `FW.BIN` 进内部 Flash，写状态记录 `state=WAIT_BOOTOK, fail_count=0, version=包头版本`，再删 `REQ.BIN/BOOTOK.BIN` 与 `FW.BIN`（`boot_ota.c:134-140`）。
5. 应用启动 `Ota_BootConfirm`：状态是 `WAIT_BOOTOK` 且 `rec.version == SYS_VERSION_CODE` → 写 `BOOTOK.BIN` → 删 `REQ.BIN`。
6. 下次 bootloader 读到 `BOOTOK.BIN` 且版本匹配 → `state=IDLE, fail_count=0`，删 `BOOTOK.BIN`（`boot_ota.c:197-203`）。
7. 若第 5 步失败（版本对不上 / 起不来），bootloader 每次启动 `fail_count++`，达到 `ROLLBACK_FAIL_LIMIT = 3`（`boot_ota.c:11,212`）就用 `PREV.BIN` 覆盖回滚。
8. 手动回滚：上位机 `OTA_ROLLBACK` → 应用先用 `verify_pkg_crc` 校验 `PREV.BIN`（包头 CRC + 全镜像流式 CRC），通过才 `write_req(op=2)` → bootloader 用 `PREV.BIN` 重刷（`boot_ota.c:168-176`）；校验失败回 `ST_E_CRC(7)` 且不重启。

### 5.3 硬约束

- **`OTA_APP_ADDR=0x08010000`、`OTA_APP_MAX=448KB` 是三处写死的同一个值**：`OtaService.h:37-38`、`Bootloader/Inc/boot.h:18-19`、`STM32F407xx_FLASH.ld:61`。**只改其中一处会让 OTA 写坏 bootloader 或自检失败**；改分区前必须同时重烧 bootloader。
- **`OTA_REC_ADDR` 是应用对 bootloader 私有数据的只读镜像**：应用**绝对不能**写 `0x0800C000`（写之前必须擦 16KB 整扇区，会把状态记录清掉，且擦写期间关中断会导致看门狗/时序问题）。应用侧全部写操作都在外部 Flash 上。
- **状态记录是追加日志，不能假设「第一条就是最新」**：`read_record` 必须扫全 256 槽取 `serial` 最大者；只读槽 0 会让应用拿着 P0-11 之前的老状态（升级后一直以为自己是 `IDLE`，`Ota_BootConfirm` 不写 BOOTOK → bootloader 连续 3 次判失败后自动回滚）。
- **`read_record` 故意不校验 CRC**（`OtaService.c:96`）：早期 bootloader 写的 CRC 恒为 0，若在此校验会把合法记录判为无效 → 令牌算错 → 升级请求被当成「已消费」。**不要"修正"成校验 CRC**，除非同时确认所有已出货设备的状态记录 CRC 都正确。
- **令牌算法与 bootloader 解耦**：bootloader 现在「读到 REQ.BIN 就删」，不再比对令牌（`boot_ota.c:160-163` 注释）；令牌只保留在 `BOOTOK.BIN` / 状态记录里做展示。**不要依赖令牌判断请求是否已处理**。
- **`snapshot_current()` 读的是内部 Flash 的 `0x08010000`**，即**正在执行的那份代码**（含向量表与 `.rodata`），通过 `_image_end` 界定长度（`STM32F407xx_FLASH.ld:204-209`，链接脚本专门加了 `.image_end` 符号只为这一步）。若链接脚本删掉该符号，`OtaService.c:25` 的 `extern uint32_t _image_end` 会链接失败。
- **`snapshot_current()` 要读 448KB 上限的镜像并按 512 字节块写外部 Flash**：`OTA_COMMIT` 的超时在上位机给到 90 秒（`V7上位机/device.py` 的 `ota_commit`）。**这期间断电极可能导致 `PREV.BIN` 半截**，下一次回滚会用坏包——但 bootloader 有 `Boot_Pkg_Load` 质检，坏包会被拒并报 `BOOT_PKG_E_*`。
- **写 `FW.BIN`/`PREV.BIN`/`BOOTOK`/`REQ` 期间断电 = 文件损坏**：FATFS 只有在 `f_close` 时才落盘目录项。`ota_commit` 里 `f_close` 的错误**没有**被检查（`OtaService.c:384`），见「待确认」。
- **`Ota_BootConfirm` 不能调用 `UserParam_SaveAllValues()`**（`OtaService.c:240-243` 的显式警告）：它在 `Sys_Init()` 里、`UserParam_LoadAllValues()` **之前**执行，此时 `UserParam` 全 0，保存会把 `uparam.bin` 整片清零（表现为亮度 0、校准全废，开机像白屏/黑屏）。
- **`Ota_BootConfirm` 必须早于界面刷新和其它 Flash 操作**（`InitTask.c:163-166` 注释）：掉电重试全靠这一步尽快落地。
- **只在 `state == WAIT_BOOTOK` 时才动外部 Flash**（`OtaService.c:226-228`）：稳定运行时直接返回，避免每次开机都擦写 `BOOTOK.BIN`（外部 Flash 擦写寿命有限）。
- **同一时刻只允许一个上传会话**：`s_open` / `s_file` 是全局的；再次 `OTA_BEGIN` 会先 `f_close` 旧的再重建（`OtaService.c:312-315`），**不会**因为并发而崩，但前一次上传的数据会全丢。第二次 `OTA_BEGIN` 的包头校验**失败**时旧会话依然保持打开。
- **`BOOTOK.BIN` 不能由应用删除**（`OtaService.c:238`）：它要留给 bootloader 读取，bootloader 确认后自己删。
- **本文件里没有任何直接擦写内部 Flash 的代码**：应用的 Flash 只能被 bootloader 改；应用只读 `0x0800C000` 的状态记录，并且是**未加锁的直接内存读**（不涉及 `Flash_Mutex`，内部 Flash 与外部 SPI Flash 是两套介质）。
- **与 `UserParam` 的互斥**：本文件不碰 `Flash_MutexHandle`；所有外部 Flash 访问都通过 FATFS 走到 `FATFS/diskio.c:74/107` 的互斥保护。**千万不要在外层再获取 `Flash_MutexHandle`**（非递归，会自锁，`UserDefineManager.c:187` 有明确警告）。
- **CRC 用 16 项半字节表**，是为省 RAM（`OtaService.c:52` 注释：256 项表要 1KB）；结果必须与 zlib `crc32` 一致，**不能换成 MPEG 或 Java CRC32**。

## 六、待确认

- `ota_commit` 里 `(void)f_close(&s_file)` 忽略返回值（`OtaService.c:384`），与 `FileService.c:296-300`「`f_close` 错误不能被吞」的做法不一致；若 `f_close` 失败（`FR_DISK_ERR`），代码仍会继续做快照、写 REQ 并重启，导致 bootloader 拿到一个 CRC 对不上文件长度的包。建议补上返回值判断。
- `ota_data` **不校验 `offset + count` 是否与 `s_head.image_size` 完全吻合**，只在 commit 时用 `s_written != s_head.image_size` 拦截，正常。
- `ota_abort` 无论是否有会话都返回 `ST_OK`，且删 `FW.BIN` 失败被忽略。
- （P0-10 已修）`ota_rollback` 现在会先 `verify_pkg_crc` 校验 `PREV.BIN` 的包头与全镜像 CRC，坏快照在应用侧就被拒绝（`ST_E_CRC`），不再让设备重启到 `BOOT_Txt_RollbackFail` 界面。
- `OTA_FEATURE_BITS`（`OtaService.h:66`）定义了但没被引用；SYS_INFO 用的是 `SerialCoreTask.c:102` 的字面量 `0x000F`。
- `write_bootok` 的 `ok.token = next_token() - 1U`（`OtaService.c:145`），即等于状态记录里的旧 token；与 `write_req` 用的 `next_token()`（+1）相差 1，bootloader 侧并不校验 token 所以无影响，但语义上容易误读。
- 上位机 `V7上位机/ota.py:11` 的注释写「load_addr 目标地址固定 0x08008000」，与实际 `OTA_APP_ADDR = 0x08010000` 不符（代码用的是常量，不影响功能），属于注释陈旧。
