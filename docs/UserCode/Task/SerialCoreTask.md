# SerialCoreTask（SerialCoreTask.c/SerialCoreTask.h）

> 组件文档 | 代码行数：680 + 207 | 最后核对：2027-01-02（工作区，基线 `0351e75`；原 DPS/APP 远程与门禁曾在此前实机验证，DSO 设置/暂停帧命令 0x4E-0x51 已于 2027-01-03 上板验证）

## 一、总作用

上位机通信任务的「命令分发层」：从 `SerialReqQueueHandle` 取出一条已经组好并通过 CRC 校验的 `ProtoFrame_t`，按 `cmd` 分派给设备信息 / APP 切换 / 参数 / 文件系统 / OTA / DPS 远程六组处理函数，以及 DSO/AWG/DMM/PD 四组远程处理函数，再把结果从**请求进来的那条链路**发回去。链路无关——USB CDC 与 USART3 蓝牙共用同一套帧和命令。它本身不碰串口硬件（那是 [SerialLink](SerialLink.md)），也不做组帧（那是 [SerialProto](SerialProto.md)），只做查表式分派和几条 SYS_ 命令的实现。头文件同时是整个上位机协议族的**公共定义单一来源**（帧常量、命令字、状态码、`ProtoFrame_t`、小端辅助）：SerialProto / FileService / OtaService / SerialLink 全部包含它，bootloader 的 `boot_proto.c` 也直接复用。
2027-01-02 新增设备 APP 切换（0x04）、DPS 遥测/设定/开关/清提示（0x40-0x43）与主界面门禁；本轮继续追加 DSO/AWG/DMM/PD 四组远程命令 0x44-0x4D、能力位 `PROTO_FEATURE_APPS=0x0040`，以及 DSO 设置/暂停帧扩展命令 0x4E-0x51 与 `PROTO_FEATURE_REMOTE_EXT=0x0080`（SYS_INFO features=0x00EF），协议版本仍为 2。`Serial_HandleDps`/`Serial_HandleApps` 在串口任务中同步等待各 APP 任务执行远程请求（DPS 最长约 1.3s，AWG 约 0.8s，DMM 约 0.5s，PD 约 0.8s），请求串行处理；遥测命令 `*_TELEM` 可在任意 APP 读取并带 `app` 字段，控制命令要求 `RunningApp` 等于对应 APP，否则回 `ST_E_STATE`。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Serial_Init(void)` | 函数 | `SerialCoreTask.h:205` | 启动通信：先 `bt_cfg_load()` 再 `SerialLink_Init()`；由 `InitTask.c:69` 在 `Sys_Init()` 成功后调用（实现 `SerialCoreTask.c:663`） |
| `Start_SerialCoreTask(void const *)` | 函数 | `SerialCoreTask.c:668` | RTOS 线程入口，在 `freertos.c:376` 创建；头文件里没有原型声明 |
| `LinkId_t` | 枚举 | `SerialCoreTask.h:31` | `LINK_USB=0`、`LINK_BT=1`、`LINK_NUM=2`；**顺序即 `s_asm[]` 下标** |
| `ProtoCmd_t` | 枚举 | `SerialCoreTask.h:93` | 全部命令字（见 §五 命令字表） |
| `ProtoStatus_t` | 枚举 | `SerialCoreTask.h:143` | `ST_OK=0` … `ST_E_CRC=7`、`ST_E_STATE=8`（当前 APP 不允许），应答 `DATA[0]` |
| `ProtoFrame_t` | 结构体 | `SerialCoreTask.h:156` | 一帧请求：`link/cmd/seq/len/data[512]`，**sizeof = 518 字节** |
| `PROTO_HDR_SIZE` / `PROTO_CRC_SIZE` / `PROTO_MAX_PAYLOAD` / `PROTO_FRAME_MAX` | 宏 | `SerialCoreTask.h:42-45` | 6 / 2 / 512 / 520 |
| `FS_CHUNK_MAX` | 宏 | `SerialCoreTask.h:90` | 432，单次文件读写数据上限（主机必须遵守） |
| `PROTO_VER` | 宏 | `SerialCoreTask.h:40` | 2，出现在 SYS_INFO 应答首字节 |
| `PROTO_FEATURE_DPS` / `DPS_TELEM_VERSION` / `DPS_TELEM_SIZE` | 宏 | `SerialCoreTask.h:48` / `59` / `60` | DPS 能力位 `0x0020`；遥测版本 1；遥测负载 26 字节（不含状态字节），布局注释在 `SerialCoreTask.h:54-60` |
| `PROTO_FEATURE_APPS` / `DSO/AWG/DMM/PD_TELEM_VERSION` / `*_TELEM_SIZE` | 宏 | `SerialCoreTask.h:50` / `78/80/82/84` / `79/81/83/85` | 应用远程能力位 `0x0040`；四类遥测版本均为 1；负载 DSO 64B、AWG 24B、DMM 20B、PD 24B（均不含状态字节），布局注释在 `SerialCoreTask.h:64-79` |
| `ser_get_u16` / `ser_get_u32` / `ser_put_u16` / `ser_put_u32` | static inline | `SerialCoreTask.h:165/169/173/179` | 小端读写；`ser_put_*` 返回写入字节数（2/4），便于 `i += ser_put_u16(...)` |

跨文件可见的全局变量：本组件**没有**导出全局变量，全部状态是文件私有 static（见 §五）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Serial_ReplyStatus(const ProtoFrame_t *req, uint8_t status, uint16_t data_len)` | `SerialCoreTask.c:40` | 写 `s_rsp[0]=status`，把 `s_rsp[0..data_len]` 交给 `SerialProto_Send(link, cmd, seq, ...)`，CMD/SEQ 原样回填；所有应答的唯一出口 |
| `static void bt_cfg_load(void)` | `SerialCoreTask.c:46` | 从 `0:/btcfg.bin` 读 4 字节小端波特率，落在 1200~921600 才调 `SerialLink_SetBtBaud()`；文件缺失/长度不对静默返回 |
| `static void bt_cfg_save(uint32_t baud)` | `SerialCoreTask.c:68` | 用 `FA_CREATE_ALWAYS` 把 4 字节波特率写回 `0:/btcfg.bin`（局部 FIL，不碰共享 `fil`） |
| `static void Serial_HandleSysInfo(const ProtoFrame_t *req)` | `SerialCoreTask.c:85` | 组织 SYS_INFO 应答：协议版本、版本串（截断 40 字节）、参数个数、参数总字节数、特性位（`0x000F|PROTO_FEATURE_DPS|PROTO_FEATURE_APPS|PROTO_FEATURE_REMOTE_EXT = 0x00EF`，line 102-103）、蓝牙波特率、总/空闲 KB |
| `static void Serial_HandleParam(const ProtoFrame_t *req)` | `SerialCoreTask.c:116` | GET 调 `Process_Current_Data`/`Process_Default_Data` 回填 `PARAM_TOTAL_BYTES` 字节；SET 校验长度后 `Write_Current_Data` 落盘再 `UserParam_LoadAllValues()` 重载参数表 |
| `static void Serial_HandleAppSwitch(const ProtoFrame_t *req)` | `SerialCoreTask.c:149` | 校验 `APP_HOME..APP_PD`（排除 `APP_CAL`）→ 同 APP 直接 OK → `APP_NONE` 返回 `ST_E_BUSY` → 否则向 `AppSwitchQueueHandle` 投递目标 APP（10ms 超时），异步由 PageSelectTask 统一 Suspend/Resume |
| `static int32_t Serial_Milli(float value)` / `static uint16_t Serial_TargetMilli(float value)` | `SerialCoreTask.c:177` / `SerialCoreTask.c:181` | 浮点 V/A 四舍五入转整数 mV/mA；目标值打包辅助 |
| `static void Serial_HandleDps(const ProtoFrame_t *req)` | `SerialCoreTask.c:192` | 处理 `CMD_DPS_TELEM`（`DPS_Remote_GetStatus` 打包 26 字节）、`SET_TARGET`（`<HH` mV/mA，1000..36000 / 100..10000）、`SET_OUTPUT`（u8 0/1）、`CLEAR_ALERT`；设定/开关/清除要求 `RunningApp==APP_POWER`，否则 `ST_E_STATE`；失败/越界按 `ST_E_BUSY`/`ST_E_PARAM` 返回 |
| `static void Serial_HandleApps(const ProtoFrame_t *req)` | `SerialCoreTask.c:264` | 处理 0x44-0x51：按固定布局打包 DSO/AWG/DMM/PD 遥测（64/24/20/24 字节）；控制命令先校验长度/取值，再要求 `RunningApp` 为对应 APP（否则 `ST_E_STATE`）；调用 `AWG_Remote_*`/`DMM_Remote_*`/`PD_Remote_*` 失败回 `ST_E_BUSY`；无 SYS 控制外的副作用 |
| `static bool Serial_NeedsHomeApp(uint8_t cmd)` | `SerialCoreTask.c:522` | 返回 true 的命令需设备位于 `APP_HOME` 才执行：FS_READ/WRITE/DELETE/RENAME/MKDIR、OTA_BEGIN/DATA/COMMIT/ROLLBACK；维护模式 bootloader 不走本函数 |
| `static void Serial_Handle(const ProtoFrame_t *req)` | `SerialCoreTask.c:540` | 命令分发主 switch：SYS 三条、APP 切换、DPS 四条、DSO/AWG/DMM/PD 十条，FS 组 9 条转 `FileService_Handle`（先检查主界面门禁），OTA 组 6 条转 `Ota_Handle`（先检查主界面门禁），其余回 `ST_E_UNSUPPORTED` |
| `static void Serial_RebootIfPending(void)` | `SerialCoreTask.c:654` | 若 `Ota_RebootPending()` 为真，`osDelay(500)` 让应答发完再 `NVIC_SystemReset()` |
| `void Serial_Init(void)` | `SerialCoreTask.c:663` | `bt_cfg_load()` + `SerialLink_Init()`；**必须在 f_mount 之后** |
| `void Start_SerialCoreTask(void const *argument)` | `SerialCoreTask.c:668` | 死循环：`osMessageQueueGet(SerialReqQueueHandle, &s_req, NULL, osWaitForever)` → `Serial_Handle` → `Serial_RebootIfPending` |

## 四、依赖关系

- 依赖：[SerialProto](SerialProto.md)（`SerialProto_Send`）、[SerialLink](SerialLink.md)（`SerialLink_Init` / `SetBtBaud` / `GetBtBaud`）、[FileService](FileService.md)（`FileService_Handle` / `GetCapacity`）、[OtaService](OtaService.md)（`Ota_Handle` / `Ota_RebootPending`）
- 依赖：[UserDefineManage](../Manager/UserDefineManage.md)（`Process_Current_Data` / `Process_Default_Data` / `Write_Current_Data` / `UserParam_LoadAllValues` / `PARAM_TOTAL_BYTES` / `Param_Number`）、`UserTask.h`（`SYS_VERSION_CODE`）、`os_handles.h`（`SerialReqQueueHandle`）
- 被依赖：[InitTask](InitTask.md)（调 `Serial_Init`）、`Core/Src/freertos.c`（建线程与队列）、[SerialProto](SerialProto.md)（本头文件提供 `ProtoFrame_t` 与命令字）、[boot_proto](../../Bootloader/boot_proto.md)（`#include "SerialCoreTask.h"` 复用命令字与状态码）

## 五、约束与陷阱

### 5.1 命令字表（固件与上位机 `V7上位机/protocol.py:49-72` 逐条核对一致）

| 命令字 | 名称 | 请求负载 | 应答数据（`DATA[1..]`，`DATA[0]` 是状态码） | 实现 |
|---|---|---|---|---|
| `0x01` | `CMD_SYS_INFO` | 空 | `ver u8, verlen u8, ver[n], param_count u8, param_bytes u16, features u16, bt_baud u32, total_kb u32, free_kb u32` | `SerialCoreTask.c:85`（分发 `542`） |
| `0x02` | `CMD_SYS_REBOOT` | 空 | 无；应答后 `osDelay(100)` 复位 | `SerialCoreTask.c:550` |
| `0x03` | `CMD_SYS_BT_BAUD` | `baud u32`（1200~921600） | 无；**先应答**，再存盘切波特率 | `SerialCoreTask.c:556` |
| `0x04` | `CMD_APP_SWITCH` | `app u8`（`APP_HOME..APP_PD`，不允许 `APP_CAL`） | 无；校验后投递 `AppSwitchQueueHandle` 异步切换；同 APP 为无操作，切换中 `ST_E_BUSY` | `SerialCoreTask.c:149`（分发 `546`） |
| `0x10` | `CMD_PARAM_GET` | `kind u8`（0=当前值，1=默认值） | `PARAM_TOTAL_BYTES` 字节参数区 | `SerialCoreTask.c:116` |
| `0x11` | `CMD_PARAM_SET` | `PARAM_TOTAL_BYTES` 字节（长度不等直接 `ST_E_PARAM`） | 无 | `SerialCoreTask.c:116` |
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
| `0x40` | `CMD_DPS_TELEM` | 空 | 26 字节 `DPS_TELEM`：`[0]version=1 [1]app [2]mode(0 CV/1 CC) [3]output_on [4]fault [5]alert(0无/1..3保护提示/4 DAC未就绪) [6..7]reserved [8..11]voltage_mv i32 [12..15]current_ma i32 [16..19]power_mw i32 [20..21]target_voltage_mv u16 [22..23]target_current_ma u16 [24..25]reserved`；任意 APP 均可读，数据仅在 `app==APP_POWER` 有效 | `SerialCoreTask.c:192`（分发 `623`） |
| `0x41` | `CMD_DPS_SET_TARGET` | `u16 voltage_mv, u16 current_ma`（1000..36000 / 100..10000） | 无；要求 `RunningApp==APP_POWER`，只改目标不改输出；越界 `ST_E_PARAM`，设备拒绝/超时 `ST_E_BUSY` | `SerialCoreTask.c:192`（分发 `623`） |
| `0x42` | `CMD_DPS_SET_OUTPUT` | `u8 on`（0 关 / 1 开） | 无；要求 `RunningApp==APP_POWER`；开输出走完整保护/合闸流程，有提示或锁存故障时返回 `ST_E_BUSY` | `SerialCoreTask.c:192`（分发 `623`） |
| `0x43` | `CMD_DPS_CLEAR_ALERT` | 空 | 无；要求 `RunningApp==APP_POWER`；清除保护/DAC 提示与锁存故障，输出保持关闭 | `SerialCoreTask.c:192`（分发 `623`） |
| `0x44` | `CMD_DSO_TELEM` | 空 | 64 字节：`[0]ver=1 [1]app [2]time_base [3]v_div [4]couple [5]edge [6]trig_mode [7]flags(bit0暂停/bit1测量有效/bit2触轨/bit3叠层) [8]timing_valid(bit0 TR/bit1 TF/bit2 +PW/bit3 -PW) [9..11]reserved [12..15]freq_hz u32 [16..19]duty_pct_x100 u32 [20..23]vpp_mv i32 [24..27]vmax_mv i32 [28..31]vmin_mv i32 [32..35]vavg_mv i32 [36..39]vrms_mv i32 [40..43]rise_ns u32 [44..47]fall_ns u32 [48..51]pos_width_ns u32 [52..55]neg_width_ns u32 [56..59]sample_rate_hz u32 [60..63]reserved`；任意 APP 可读，数据仅在 `app==APP_DSO` 有效 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x45` | `CMD_AWG_TELEM` | 空 | 24 字节：`[0]ver [1]app [2]wave(0..13) [3]output_on [4..7]freq_hz u32 [8..11]duty_pct u32 [12..15]amp_mv i32 [16..19]bias_mv i32 [20..23]reserved`；任意 APP 可读，数据仅在 `app==APP_AWG` 有效 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x46` | `CMD_AWG_APPLY` | 8 字节：`[0]wave u8 [1..2]freq_hz u16 [3]duty_pct u8 [4..5]amp_mv i16 [6..7]bias_mv i16`（wave 0..13 / freq 10..50000 / duty 1..100 / amp 0..4950 / bias -4950..4950） | 无；要求 `RunningApp==APP_AWG`；全参数范围校验，越界 `ST_E_PARAM`；内部经单槽邮箱在 AWG 任务执行，忙/失败/等待失败 `ST_E_BUSY` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x47` | `CMD_AWG_OUTPUT` | `u8 0=关/1=开` | 无；要求 `RunningApp==APP_AWG`；开输出时生成失败会停止并返回忙，关输出立即停止；跨 APP 保持输出是设备既有行为，本命令不会自动停止 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x48` | `CMD_DMM_TELEM` | 空 | 20 字节：`[0]ver [1]app [2]page(0V/1A/2R/3二极管) [3]hold [4]rel_on [5]res_range(0=2K/1=30K) [6]ol [7]shorted [8..11]value f32 [12..19]reserved`；任意 APP 可读，数据仅在 `app==APP_DMM` 有效 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x49` | `CMD_DMM_SET` | `u8 page 0..3` | 无；要求 `RunningApp==APP_DMM`；换页复用 `dmm_goto_page`（关 HOLD、清 REL、切输入模式）；越界 `ST_E_PARAM`，失败/忙 `ST_E_BUSY` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4A` | `CMD_DMM_HOLD` | `u8 0=关/1=开` | 无；要求 `RunningApp==APP_DMM`；只冻结设备显示刷新，遥测仍为最近测量值 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4B` | `CMD_DMM_REL` | 空 | 无；要求 `RunningApp==APP_DMM`；切换 REL；二极管页返回 `ST_E_BUSY` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4C` | `CMD_PD_TELEM` | 空 | 24 字节：`[0]ver [1]app [2]online [3]sel [4]pending [5]status_raw(0x09) [6..7]reserved [8..9]cur_limit_ma u16 [10..11]pending_mv u16 [12..15]input_voltage_mv i32 [16..19]input_current_ma i32 [20..23]input_power_mw i32`；任意 APP 可读，数据仅在 `app==APP_PD` 有效 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4D` | `CMD_PD_REQUEST` | `u8 index 0..5`（5/9/12/15/20/28V） | 无；要求 `RunningApp==APP_PD`；复用 `pd_apply` 的在线、28V `EPR_EXIST`、I2C 返回码校验；失败/离线/忙回 `ST_E_BUSY`，越界 `ST_E_PARAM`；真实改变输入供电且退出 APP 后保持 | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4E` | `CMD_DSO_SET` | 5 字节：`[0]time_base 0..15 [1]v_div 0..7 [2]couple 0/1 [3]edge 0/1 [4]trigger_mode 0/1` | 无；要求 `RunningApp==APP_DSO`；全部字段在串口层与 DSO 任务层双重校验；经单槽邮箱在 DSO 任务执行，忙/超时 `ST_E_BUSY`，越界 `ST_E_PARAM` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x4F` | `CMD_DSO_PAUSE` | `u8 0=暂停/1=继续` | 无；要求 `RunningApp==APP_DSO`；等效设备 SET 键，继续时重新武装采集；忙/超时 `ST_E_BUSY` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x50` | `CMD_DSO_SNAP` | 空 | 16 字节快照元数据：`[0]ver=1 [1]time_base [2]v_div [3]couple [4]edge [5]trigger_mode [6]flags(bit0暂停/bit1测量有效/bit2触轨/bit3叠层) [7]reserved [8..9]total u16 [10..13]sample_rate_hz u32 [14..15]reserved`；仅暂停（含单次完成）时允许，运行中 `ST_E_STATE`，忙 `ST_E_BUSY` | `SerialCoreTask.c:264`（分发 `644`） |
| `0x51` | `CMD_DSO_WAVE` | 4 字节：`[u16 offset][u16 count]`（count 1..400，offset+count≤快照 total） | 返回 `[u16 total][u16 offset][u16 count][data]`；尚无快照/已失效 `ST_E_STATE`，越界 `ST_E_PARAM`；只复制稳定快照，不重新采集 | `SerialCoreTask.c:264`（分发 `644`） |

共 **40 个命令字**（应用侧实际响应 39 个，`0x36` 仅在维护模式响应）。

- SYS_INFO 特性位：应用回 `0x00EF`（bit0 USB / bit1 BT / bit2 FS / bit3 OTA / bit5 `PROTO_FEATURE_DPS` / bit6 `PROTO_FEATURE_APPS` / bit7 `PROTO_FEATURE_REMOTE_EXT`，`SerialCoreTask.c:102-103`），bootloader 回 `0x001D`（加 bit4 维护模式，`Bootloader/boot_proto.c:19`）。协议帧版本 `PROTO_VER` 仍为 2；新命令与能力位只做向后兼容的能力追加，旧固件不支持 0x40+ 或 0x44+。上位机 `protocol.py` 的 `FEATURE_DPS=0x0020`、`FEATURE_APPS=0x0040`、`FEATURE_REMOTE_EXT=0x0080` 与之一一对应，多出的 `FEATURE_MAINT=0x0010` 只用来判断「当前处在维护模式」。
- 应答状态码：`ST_E_FS` 时 `out[0]` 会被填成原始 FRESULT（如 `fs_read` 打不开文件时 `out[0]=6=FR_NO_PATH`），上位机优先按 FRESULT 解释；`ST_E_NOTFOUND/BUSY/TOOBIG` 三种映射只改状态码、不再报告具体 FRESULT。

### 5.2 硬约束

- **排队深度 3**：`Core/Src/freertos.c:327` 用 `osMessageQueueNew(3, sizeof(ProtoFrame_t), ...)`；`SerialProto_Feed` 以 0 超时投递（`SerialProto.c:179`），队列满时请求被**静默丢弃**（返回值被 `(void)` 掉），主机只能靠超时重发。**不要随意调大队列深度**：每条 518 字节，3 条已占约 1.55 KB SRAM。
- **线程优先级 `osPriorityRealtime1`、栈 384 字（1536 字节）**（`freertos.c:155-159`）。这个优先级**高于** LcdFlushTask（`osPriorityHigh1`，`freertos.c:81`），所以：
  - `Serial_HandleSysInfo` 内的 `FileService_GetCapacity` → `f_getfree` 会扫描 FAT；每读一个扇区都要拿 `Flash_MutexHandle`（`FATFS/diskio.c:74`）。若此时 LcdFlushTask 正在 `LCD_FLUSH_DMA` 中读字库，字库读会被本任务抢走 Flash。**这是本组件最容易造成界面掉帧/卡顿的路径**，上位机资讯页轮询 SYS_INFO 时尤其明显。
  - 同理 `FileService_InvalidateGfx()` 等待 200ms（`FileService.c:38`）期间，若 LcdFlushTask 还有绘制命令在队列里，就不会执行 `GFX_ServiceCacheInvalidate()`（`UserCode/Task/LcdFlushTask.c:47-50` 只在队列空闲时服务），本任务必然超时。
- **`ProtoFrame_t` 518 字节只能放静态区**：`SerialCoreTask.c:670` 的 `static ProtoFrame_t s_req`、`SerialProto.c:167` 的局部 `frame`（经队列/中断）、`SerialCoreTask.c:37` 的 `s_rsp[512]`。**禁止**在 SerialCoreTask 线程栈（1536B）上再放 `ProtoFrame_t` 或 `PROTO_FRAME_MAX` 大小的缓冲。
- **`bt_cfg_load()` 必须在 `f_mount` 之后**（`SerialCoreTask.c:663-664`）。`Serial_Init` 由 `InitTask.c:69` 在 `Sys_Init()`（含 `f_mount` 与 `Ota_BootConfirm`）成功后才调用；挂载失败时 `InitTask` 进入死循环，`Serial_Init` 根本不会执行——**FATFS 没起来时上位机连不上设备**。
- **`CMD_SYS_BT_BAUD` 的执行顺序是「应答 → `osDelay(50)` → 存盘 → 切波特率」**（`SerialCoreTask.c:566-569`）；先切波特率会让应答按新波特率发出去，主机收到的就是乱码。
- **`CMD_SYS_REBOOT` 是 `osDelay(100)` 后复位**（`SerialCoreTask.c:550-553`）；OTA COMMIT / ROLLBACK 走 `Serial_RebootIfPending` 的 `osDelay(500)`。两者都只是「尽量」让应答发完，**上位机必须容忍收不到应答**（`V7上位机/device.py` 的 `reboot()` 已捕获 `LinkError`）。
- **版本串在 SYS_INFO 里被截断到 40 字节**（`SerialCoreTask.c:91-93`），与 OTA 包头里 32 字节的版本串无关；两者不一致时不要以为是同一份数据。
- `Serial_Handle` 运行在任务上下文，**可以**做文件/Flash 操作；但它直接调用 `NVIC_SystemReset()`，**不要在复位前额外加长延时**——主循环、GUI 都被阻塞。
- **APP 门禁（2027-01-02，已上板验证）**：`Serial_NeedsHomeApp()`（`SerialCoreTask.c:522`）只对会写入/修改设备资源的文件与 OTA 命令返回 true：FS_READ/WRITE/DELETE/RENAME/MKDIR、OTA_BEGIN/DATA/COMMIT/ROLLBACK；当 `RunningApp != APP_HOME` 时 `Serial_Handle` 直接回 `ST_E_STATE`（8），不进入 FileService/OtaService（FS 分支 `SerialCoreTask.c:591`，OTA 分支 `SerialCoreTask.c:610`）。FS_LIST/INFO/STAT/SYNC 与 OTA_INFO/ABORT 不拦，便于上位机在任意 APP 浏览/读状态/中止。**门禁只读 `RunningApp`，不放宽也不替代 Bootloader 维护模式的既有规则**。
- **远程 DPS 的线程边界**：`Serial_HandleDps`（`SerialCoreTask.c:192`）只做参数校验与 `DPS_Remote_*` 调用；真正写目标、开关输出、清提示由 DPS 主任务在 `Dps_Remote_Service()` 中执行（`DpsCoreTask.c:1119`，循环 `1381` 调用）。串口任务会同步等待邮箱结果，最长约 1.3 s（待取 300ms + 执行 1200ms 上限），会阻塞同一时刻的其他串口命令；请求本身串行，邮箱深度 1，不支持并发远程操作。`DPS_Remote_GetStatus` 只读快照，不发请求。
- **远程操作的 APP 约束**：设定目标、开/关输出、清提示只允许 `RunningApp==APP_POWER`，否则 `ST_E_STATE`；`APP_SWITCH` 忽略 `APP_CAL`。远程开输出必须通过 `Dps_TurnOutputOn` 既有流程（写 DAC→`DpsSafety_Reset`→合闸），有保护/DAC 提示或锁存故障时失败；清提示复用设备 SET/编码器路径，**只清提示与锁存，不打开输出**。

### 5.3 DSO/AWG/DMM/PD 远程命令（2027-01-02 新增；0x4E-0x51 扩展命令 2027-01-03 已上板验证）

- **分发**：`Serial_HandleApps`（`SerialCoreTask.c:264-519`）处理 0x44-0x51，`Serial_Handle` 的 case 块在 `SerialCoreTask.c:630-645`；遥测 0x44/0x45/0x48/0x4C 任意 APP 可读，回复固定 64/24/20/24 字节，首字节为 version=1、第二字节为设备当前 `RunningApp`；数据仅在 `app` 等于对应 APP 时有效，主机必须按 `app` 判断。控制命令（0x46/0x47/0x49/0x4A/0x4B/0x4D/0x4E/0x4F/0x50）先校验长度/取值，再要求 `RunningApp` 为该 APP，否则 `ST_E_STATE`；底层 API 返回 false 时回 `ST_E_BUSY`。
- **主分发器必须登记**：新增命令号必须同时出现在 `Serial_Handle` 的主 switch 与 `Serial_HandleApps` 的内层 switch。`0x4E-0x51` 曾因只登记内层而全部落入主 switch 的 `default`，统一返回 `ST_E_UNSUPPORTED`；2027-01-03 已补主 switch 路由并上板验证。
- **参数范围**：AWG_APPLY 8 字节 `<BHBhh`：wave 0..13、freq 10..50000Hz、duty 1..100%、amp 0..4950mV、bias -4950..4950mV；AWG_OUTPUT `u8 0/1`；DMM_SET `u8 0..3`（V/A/R/二极管）；DMM_HOLD `u8 0/1`；DMM_REL 空负载；PD_REQUEST `u8 0..5`（5/9/12/15/20/28V）。越界一律 `ST_E_PARAM`，不能靠主机自行裁剪后绕过设备校验。
- **同步邮箱与时限**：串口任务同步等待各 APP 任务执行（DPS 最长约 1.3s；AWG 待取 300ms/总 800ms；DMM 待取 200ms/总 500ms；PD 待取 200ms/总 800ms）。各任务单槽邮箱、请求串行，不支持并发；`Suspend_*`/`Resume_*` 开头取消邮箱，避免跨 APP 残留请求被执行。串口优先级高，等待期间会阻塞同一时刻其他串口命令，上位机只在选中的 APP 页轮询：DMM 为 20Hz，DSO/AWG/PD 约 5Hz；禁止在未选中页面轮询或高频刷遥测。
- **DSO 扩展命令（0x4E-0x51，2027-01-03 已上板验证）**：`CMD_DSO_SET` 改时基/垂直档位/耦合/触发沿/触发模式；`CMD_DSO_PAUSE` 暂停/继续；两者只改运行时设置，不写 Flash，重新进入示波器仍恢复默认设置（`Resume_DsoCoreTask`）。`CMD_DSO_SNAP` 仅在 `Is_Pause` 时复制 601 点显示缓冲与同帧元数据，运行中拒绝；`CMD_DSO_WAVE` 按 offset/count 从该稳定快照复制（每片最多 400 点），不能读取运行中的波形或原始 ADC 值。所有写/抓帧请求经 DSO 单槽邮箱在任务上下文执行，最长等待 500ms（待取 200ms + 执行 300ms 上限），期间阻塞同一串口任务。
- **DSO 暂停帧语义**：快照元数据取帧实际采集设置（`s_dso_frame_*`），显示码 0~255 为屏幕缩放/钳位后的值；暂停/继续/设置变更后由串口读取的是已抓取快照，不会重新采集。单次触发完成后设备自动进入暂停，同样可抓帧；退出示波器时 `DSO_Remote_Abort` 清空邮箱与快照。
- **副作用边界**：AWG 离开 APP 不停止已开启输出，必须显式发 AWG_OUTPUT 0；DMM HOLD 仅冻结设备显示刷新，遥测为最近测量值，换页关 HOLD 并清 REL，REL 在二极管页拒绝；PD_REQUEST 真实改变 CH224A 诱骗电压及输入供电，不受 App 切换撤销，离线/无 EPR/I2C 失败返回 `ST_E_BUSY`。文件/OTA 主界面门禁保持 5.2 描述不变。
- **能力位兼容**：`PROTO_VER` 仍为 2；`PROTO_FEATURE_APPS=0x0040` 与新增 `PROTO_FEATURE_REMOTE_EXT=0x0080`（`SerialCoreTask.h:50-52`）加入 SYS_INFO features 后应用为 `0x00EF`。旧固件（如 features=0x006F）缺少 bit7 时不识别 0x4E-0x51；上位机据此禁用 DSO 新控件但保留原有只读遥测。DPS 指令仍只要求 `FEATURE_DPS`，旧固件不支持 0x40+ 或 0x44+ 的页面会按原有逻辑禁用。

## 六、待确认

- `CMD_SYS_INFO` 不校验 `req->len`；`CMD_PARAM_GET` 的 `kind` 只认 `==1` 为默认值，其它值一律当当前值。
- `Serial_HandleParam` 的 SET 分支调 `UserParam_LoadAllValues()`：该函数内部经 `Param_Lock` 取 `FsGuard`（递归锁），`Write_Current_Data` 也在自己内部取锁，嵌套不会自锁；但同一条命令会把参数文件写两次（先 SET 落盘、再 LoadAllValues 补齐/重置），确认是否为有意设计（P0-03 双槽重写时收敛）。
- `V7上位机/worker.py:223` 提示「设备端不能删非空目录」——固件确实只调 `f_unlink`（`FileService.c:330`），递归删除由上位机 `filetree.build_delete_plan` + 逐条 `fs_delete` 完成，**固件没有递归删除命令**。
