# SerialCoreTask（SerialCoreTask.c/SerialCoreTask.h）

> 组件文档 | 代码行数：231 + 142 | 最后核对：`bd51f29`

## 一、总作用

上位机通信任务的「命令分发层」：从 `SerialReqQueueHandle` 取出一条已经组好并通过 CRC 校验的 `ProtoFrame_t`，按 `cmd` 分派给设备信息 / 参数 / 文件系统 / OTA 四组处理函数，再把结果从**请求进来的那条链路**发回去。链路无关——USB CDC 与 USART3 蓝牙共用同一套帧和命令。它本身不碰串口硬件（那是 [SerialLink](SerialLink.md)），也不做组帧（那是 [SerialProto](SerialProto.md)），只做查表式分派和几条 SYS_ 命令的实现。头文件同时是整个上位机协议族的**公共定义单一来源**（帧常量、命令字、状态码、`ProtoFrame_t`、小端辅助）：SerialProto / FileService / OtaService / SerialLink 全部包含它，bootloader 的 `boot_proto.c` 也直接复用。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Serial_Init(void)` | 函数 | `SerialCoreTask.h:140` | 启动通信：先 `bt_cfg_load()` 再 `SerialLink_Init()`；由 `InitTask.c:69` 在 `Sys_Init()` 成功后调用 |
| `Start_SerialCoreTask(void const *)` | 函数 | `SerialCoreTask.c:220` | RTOS 线程入口，在 `freertos.c:376` 创建；头文件里没有原型声明 |
| `LinkId_t` | 枚举 | `SerialCoreTask.h:31` | `LINK_USB=0`、`LINK_BT=1`、`LINK_NUM=2`；**顺序即 `s_asm[]` 下标** |
| `ProtoCmd_t` | 枚举 | `SerialCoreTask.h:51` | 全部命令字（见 §五 命令字表） |
| `ProtoStatus_t` | 枚举 | `SerialCoreTask.h:79` | `ST_OK=0` … `ST_E_CRC=7`，应答 `DATA[0]` |
| `ProtoFrame_t` | 结构体 | `SerialCoreTask.h:91` | 一帧请求：`link/cmd/seq/len/data[512]`，**sizeof = 518 字节** |
| `PROTO_HDR_SIZE` / `PROTO_CRC_SIZE` / `PROTO_MAX_PAYLOAD` / `PROTO_FRAME_MAX` | 宏 | `SerialCoreTask.h:42-45` | 6 / 2 / 512 / 520 |
| `FS_CHUNK_MAX` | 宏 | `SerialCoreTask.h:48` | 432，单次文件读写数据上限（主机必须遵守） |
| `PROTO_VER` | 宏 | `SerialCoreTask.h:40` | 2，出现在 SYS_INFO 应答首字节 |
| `ser_get_u16` / `ser_get_u32` / `ser_put_u16` / `ser_put_u32` | static inline | `SerialCoreTask.h:100/104/108/114` | 小端读写；`ser_put_*` 返回写入字节数（2/4），便于 `i += ser_put_u16(...)` |

跨文件可见的全局变量：本组件**没有**导出全局变量，全部状态是文件私有 static（见 §五）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Serial_ReplyStatus(const ProtoFrame_t *req, uint8_t status, uint16_t data_len)` | `SerialCoreTask.c:36` | 写 `s_rsp[0]=status`，把 `s_rsp[0..data_len]` 交给 `SerialProto_Send(link, cmd, seq, ...)`，CMD/SEQ 原样回填；所有应答的唯一出口 |
| `static void bt_cfg_load(void)` | `SerialCoreTask.c:42` | 从 `0:/btcfg.bin` 读 4 字节小端波特率，落在 1200~921600 才调 `SerialLink_SetBtBaud()`；文件缺失/长度不对静默返回 |
| `static void bt_cfg_save(uint32_t baud)` | `SerialCoreTask.c:61` | 用 `FA_CREATE_ALWAYS` 把 4 字节波特率写回 `0:/btcfg.bin`（局部 FIL，不碰共享 `fil`） |
| `static void Serial_HandleSysInfo(const ProtoFrame_t *req)` | `SerialCoreTask.c:75` | 组织 SYS_INFO 应答：协议版本、版本串（截断 40 字节）、参数个数、参数总字节数、特性位、蓝牙波特率、总/空闲 KB |
| `static void Serial_HandleParam(const ProtoFrame_t *req)` | `SerialCoreTask.c:105` | GET 调 `Process_Current_Data`/`Process_Default_Data` 回填 `PARAM_TOTAL_BYTES` 字节；SET 校验长度后 `Write_Current_Data` 落盘再 `UserParam_LoadAllValues()` 重载参数表 |
| `static void Serial_Handle(const ProtoFrame_t *req)` | `SerialCoreTask.c:138` | 命令分发主 switch：SYS 三条就地处理，FS 组 9 条转 `FileService_Handle`，OTA 组 6 条转 `Ota_Handle`，其余回 `ST_E_UNSUPPORTED` |
| `static void Serial_RebootIfPending(void)` | `SerialCoreTask.c:206` | 若 `Ota_RebootPending()` 为真，`osDelay(500)` 让应答发完再 `NVIC_SystemReset()` |
| `void Serial_Init(void)` | `SerialCoreTask.c:215` | `bt_cfg_load()` + `SerialLink_Init()`；**必须在 f_mount 之后** |
| `void Start_SerialCoreTask(void const *argument)` | `SerialCoreTask.c:220` | 死循环：`osMessageQueueGet(SerialReqQueueHandle, &s_req, NULL, osWaitForever)` → `Serial_Handle` → `Serial_RebootIfPending` |

## 四、依赖关系

- 依赖：[SerialProto](SerialProto.md)（`SerialProto_Send`）、[SerialLink](SerialLink.md)（`SerialLink_Init` / `SetBtBaud` / `GetBtBaud`）、[FileService](FileService.md)（`FileService_Handle` / `GetCapacity`）、[OtaService](OtaService.md)（`Ota_Handle` / `Ota_RebootPending`）
- 依赖：[UserDefineManage](../Manager/UserDefineManage.md)（`Process_Current_Data` / `Process_Default_Data` / `Write_Current_Data` / `UserParam_LoadAllValues` / `PARAM_TOTAL_BYTES` / `Param_Number`）、`UserTask.h`（`SYS_VERSION_CODE`）、`os_handles.h`（`SerialReqQueueHandle`）
- 被依赖：[InitTask](InitTask.md)（调 `Serial_Init`）、`Core/Src/freertos.c`（建线程与队列）、[SerialProto](SerialProto.md)（本头文件提供 `ProtoFrame_t` 与命令字）、[boot_proto](../../Bootloader/boot_proto.md)（`#include "SerialCoreTask.h"` 复用命令字与状态码）

## 五、约束与陷阱

### 5.1 命令字表（固件与上位机 `V7上位机/protocol.py:49-72` 逐条核对一致）

| 命令字 | 名称 | 请求负载 | 应答数据（`DATA[1..]`，`DATA[0]` 是状态码） | 实现 |
|---|---|---|---|---|
| `0x01` | `CMD_SYS_INFO` | 空 | `ver u8, verlen u8, ver[n], param_count u8, param_bytes u16, features u16, bt_baud u32, total_kb u32, free_kb u32` | `SerialCoreTask.c:75` |
| `0x02` | `CMD_SYS_REBOOT` | 空 | 无；应答后 `osDelay(100)` 复位 | `SerialCoreTask.c:144` |
| `0x03` | `CMD_SYS_BT_BAUD` | `baud u32`（1200~921600） | 无；**先应答**，再存盘切波特率 | `SerialCoreTask.c:150` |
| `0x10` | `CMD_PARAM_GET` | `kind u8`（0=当前值，1=默认值） | `PARAM_TOTAL_BYTES` 字节参数区 | `SerialCoreTask.c:105` |
| `0x11` | `CMD_PARAM_SET` | `PARAM_TOTAL_BYTES` 字节（长度不等直接 `ST_E_PARAM`） | 无 | `SerialCoreTask.c:105` |
| `0x20` | `CMD_FS_LIST` | `[len][path][start u16][max u8]` | `count u8, next u16, (attr u8, size u32, namelen u8, name)×count` | [FileService](FileService.md) |
| `0x21` | `CMD_FS_READ` | `[len][path][offset u32][len u16]` | `br u16, data[br]` | 同上 |
| `0x22` | `CMD_FS_WRITE` | `[len][path][offset u32][len u16][data]` | `bw u16` | 同上 |
| `0x23` | `CMD_FS_DELETE` | `[len][path]` | 无（失败时 `DATA[1]` = FRESULT） | 同上 |
| `0x24` | `CMD_FS_RENAME` | `[len][old][len][new]` | 无 | 同上 |
| `0x25` | `CMD_FS_INFO` | 空 | `total_kb u32, free_kb u32` | 同上 |
| `0x26` | `CMD_FS_MKDIR` | `[len][path]` | 无 | 同上 |
| `0x27` | `CMD_FS_STAT` | `[len][path]` | `attr u8, size u32` | 同上 |
| `0x28` | `CMD_FS_SYNC` | 空 | 无；触发图形层缓存失效 | 同上 |
| `0x30` | `CMD_OTA_INFO` | 空 | 84 字节：flags/uploading/app_size/PREV 版本+长度/FW 版本+长度+CRC/失败计数/状态 | [OtaService](OtaService.md) |
| `0x31` | `CMD_OTA_BEGIN` | 80 字节包头 | `0 u32` | 同上 |
| `0x32` | `CMD_OTA_DATA` | `offset u32 + data` | `written u32`；偏移不符时 `ST_E_PARAM` + `期望偏移 u32` | 同上 |
| `0x33` | `CMD_OTA_COMMIT` | 空 | 无；成功后 `s_reboot=true` | 同上 |
| `0x34` | `CMD_OTA_ABORT` | 空 | 无 | 同上 |
| `0x35` | `CMD_OTA_ROLLBACK` | 空 | 无；成功后重启 | 同上 |
| `0x36` | `CMD_OTA_APPLY` | 空 | 无。**应用侧未实现**（落入 default 回 `ST_E_UNSUPPORTED`），只有 bootloader 的 `boot_proto.c` 处理 | `Bootloader/boot_proto.c:154` |

共 **21 个命令字**（应用侧实际响应 20 个，`0x36` 仅在维护模式响应）。

- SYS_INFO 特性位：应用回 `0x000F`（bit0 USB / bit1 BT / bit2 FS / bit3 OTA，`SerialCoreTask.c:92`）；bootloader 回 `0x001D`（加 bit4 维护模式，`Bootloader/boot_proto.c:19`）。上位机 `protocol.py:24-28` 的 `FEATURE_*` 与之一一对应，多出的那条只用来判断「当前处在维护模式」。
- 应答状态码：`ST_E_FS` 时 `out[0]` 会被填成原始 FRESULT（如 `fs_read` 打不开文件时 `out[0]=6=FR_NO_PATH`），上位机优先按 FRESULT 解释；`ST_E_NOTFOUND/BUSY/TOOBIG` 三种映射只改状态码、不再报告具体 FRESULT。

### 5.2 硬约束

- **排队深度 3**：`Core/Src/freertos.c:327` 用 `osMessageQueueNew(3, sizeof(ProtoFrame_t), ...)`；`SerialProto_Feed` 以 0 超时投递（`SerialProto.c:179`），队列满时请求被**静默丢弃**（返回值被 `(void)` 掉），主机只能靠超时重发。**不要随意调大队列深度**：每条 518 字节，3 条已占约 1.55 KB SRAM。
- **线程优先级 `osPriorityRealtime1`、栈 384 字（1536 字节）**（`freertos.c:155-159`）。这个优先级**高于** LcdFlushTask（`osPriorityHigh1`，`freertos.c:81`），所以：
  - `Serial_HandleSysInfo` 内的 `FileService_GetCapacity` → `f_getfree` 会扫描 FAT；每读一个扇区都要拿 `Flash_MutexHandle`（`FATFS/diskio.c:74`）。若此时 LcdFlushTask 正在 `LCD_FLUSH_DMA` 中读字库，字库读会被本任务抢走 Flash。**这是本组件最容易造成界面掉帧/卡顿的路径**，上位机资讯页轮询 SYS_INFO 时尤其明显。
  - 同理 `FileService_InvalidateGfx()` 等待 200ms（`FileService.c:38`）期间，若 LcdFlushTask 还有绘制命令在队列里，就不会执行 `GFX_ServiceCacheInvalidate()`（`UserCode/Task/LcdFlushTask.c:47-50` 只在队列空闲时服务），本任务必然超时。
- **`ProtoFrame_t` 518 字节只能放静态区**：`SerialCoreTask.c:222` 的 `static ProtoFrame_t s_req`、`SerialProto.c:167` 的局部 `frame`（经队列/中断）、`SerialCoreTask.c:33` 的 `s_rsp[512]`。**禁止**在 SerialCoreTask 线程栈（1536B）上再放 `ProtoFrame_t` 或 `PROTO_FRAME_MAX` 大小的缓冲。
- **`bt_cfg_load()` 必须在 `f_mount` 之后**（`SerialCoreTask.c:216`）。`Serial_Init` 由 `InitTask.c:69` 在 `Sys_Init()`（含 `f_mount` 与 `Ota_BootConfirm`）成功后才调用；挂载失败时 `InitTask` 进入死循环，`Serial_Init` 根本不会执行——**FATFS 没起来时上位机连不上设备**。
- **`CMD_SYS_BT_BAUD` 的执行顺序是「应答 → `osDelay(50)` → 存盘 → 切波特率」**（`SerialCoreTask.c:160-163`）；先切波特率会让应答按新波特率发出去，主机收到的就是乱码。
- **`CMD_SYS_REBOOT` 是 `osDelay(100)` 后复位**（`SerialCoreTask.c:146`）；OTA COMMIT / ROLLBACK 走 `Serial_RebootIfPending` 的 `osDelay(500)`。两者都只是「尽量」让应答发完，**上位机必须容忍收不到应答**（`V7上位机/device.py` 的 `reboot()` 已捕获 `LinkError`）。
- **版本串在 SYS_INFO 里被截断到 40 字节**（`SerialCoreTask.c:81-83`），与 OTA 包头里 32 字节的版本串无关；两者不一致时不要以为是同一份数据。
- `Serial_Handle` 运行在任务上下文，**可以**做文件/Flash 操作；但它直接调用 `NVIC_SystemReset()`，**不要在复位前额外加长延时**——主循环、GUI 都被阻塞。

## 六、待确认

- `CMD_SYS_INFO` 不校验 `req->len`；`CMD_PARAM_GET` 的 `kind` 只认 `==1` 为默认值，其它值一律当当前值。
- `Serial_HandleParam` 的 SET 分支调 `UserParam_LoadAllValues()`：该函数内部经 `Param_Lock` 取 `FsGuard`（递归锁），`Write_Current_Data` 也在自己内部取锁，嵌套不会自锁；但同一条命令会把参数文件写两次（先 SET 落盘、再 LoadAllValues 补齐/重置），确认是否为有意设计（P0-03 双槽重写时收敛）。
- `V7上位机/worker.py:223` 提示「设备端不能删非空目录」——固件确实只调 `f_unlink`（`FileService.c:330`），递归删除由上位机 `filetree.build_delete_plan` + 逐条 `fs_delete` 完成，**固件没有递归删除命令**。
