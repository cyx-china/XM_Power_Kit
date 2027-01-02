# 串口 / OTA 组件硬约束汇总

> 汇总文档 | 最后核对：2027-01-02（工作区，基线 `0351e75`；第六/七节为新增，原远程/门禁曾在此前实机验证；DSO 设置/暂停帧 0x4E-0x51 已于 2027-01-03 上板验证）

本文集中列出 UserCode/Task/APP/SerialCoreTask 下 5 个组件（[SerialCoreTask](UserCode/Task/SerialCoreTask.md)、[SerialLink](UserCode/Task/SerialLink.md)、[SerialProto](UserCode/Task/SerialProto.md)、[FileService](UserCode/Task/FileService.md)、[OtaService](UserCode/Task/OtaService.md)）的硬约束。每条都带「文件:行号」，改代码前逐条对照。

## 一、Flash 分区（三处写死，必须同时改）

| 分区 | 地址 | 大小 | 定义处 |
|---|---|---|---|
| bootloader | `0x08000000` | 48KB（sector0） | `Bootloader/Inc/boot.h:16` |
| OTA 状态记录 | `0x0800C000` | 16KB（sector1） | `Bootloader/Inc/boot.h:17`、应用侧只读镜像 `UserCode/Task/APP/SerialCoreTask/OtaService.c:28` |
| 应用 | `0x08010000` | 448KB（sector2~7） | `Bootloader/Inc/boot.h:18-19`、`UserCode/Task/APP/SerialCoreTask/OtaService.h:37-38`、`STM32F407xx_FLASH.ld:61` |

- 应用**不能**烧到 `0x08000000`，否则 bootloader 被覆盖，OTA 与恢复能力一起失效（`README.md:37`）。
- 应用**只读** `0x0800C000`，写只能由 bootloader 做（`UserCode/Task/APP/SerialCoreTask/OtaService.c:32`）。写它有 16KB 整扇区擦除的代价，会清掉整条状态记录。
- 应用侧 `read_record` 只校验 magic、不校验 CRC（`UserCode/Task/APP/SerialCoreTask/OtaService.c:92-95`）：这是为了兼容早期 CRC 恒为 0 的 bootloader 记录，不要"修正"。
- 升级包镜像长度上限 448KB，写入前在 `UserCode/Task/APP/SerialCoreTask/OtaService.c:304` 校验；`load_addr` 必须等于 `OTA_APP_ADDR`（`UserCode/Task/APP/SerialCoreTask/OtaService.c:301`）。
- 快照长度来自链接脚本符号 `_image_end`（`STM32F407xx_FLASH.ld:208`，引用处 `UserCode/Task/APP/SerialCoreTask/OtaService.c:25`），**删掉该符号会导致链接失败**。
- bootloader 的滚动回滚阈值是 3 次（`Bootloader/boot_ota.c:11` 的 `ROLLBACK_FAIL_LIMIT`），状态机只有 `IDLE=0`、`WAIT_BOOTOK=1` 两个值（`Bootloader/Inc/boot.h:49-50`，应用侧对应 `UserCode/Task/APP/SerialCoreTask/OtaService.c:30`）。

## 二、Flash_Mutex（外部 SPI Flash 的唯一互斥量）

- `Flash_MutexHandle` 在 `Core/Src/freertos.c:196-198` 创建，**非递归**（`Core/Src/freertos.c:288-289` 未设置 `PTHREAD_MUTEX_RECURSIVE`）。
- 所有 FATFS 扇区读写都会自动加锁：读 `FATFS/diskio.c:74`（`osMutexAcquire(Flash_MutexHandle, osWaitForever)`）、写 `FATFS/diskio.c:107`，释放分别在 `FATFS/diskio.c:82` / `FATFS/diskio.c:115`。
- **禁止在外层再获取 `Flash_MutexHandle`**，否则会立刻自锁；这条警告写在 `UserCode/Manager/UserDefineManage.c:187`。串口/OTA 组件的代码里没有任何一处直接获取它，保持这一点。
- 内部 Flash（`0x0800C000` 状态记录）的读取是裸指针读，**不走** `Flash_Mutex`（`UserCode/Task/APP/SerialCoreTask/OtaService.c:89`），与外部 Flash 是两套介质。
- 隐含的性能约束：'SerialCoreTask' 优先级（`Core/Src/freertos.c:158`）高于 LcdFlushTask（`Core/Src/freertos.c:81`），而 `f_getfree` 会整表扫描 FAT 并反复抢 `Flash_Mutex`（`UserCode/Task/APP/SerialCoreTask/FileService.c:119`，调用点 `UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:108`），会导致字库读取被抢占、界面掉帧。

## 三、FATFS 单文件系统与共享 `fil`

- 只有一个卷：`FF_VOLUMES = 1`（`FATFS/ffconf.h:39`）；4KB 扇区（`FATFS/ffconf.h:41-42`）。
- `FF_FS_REENTRANT = 1`（`FATFS/ffconf.h:61`）：只保证**单次** `f_*` 调用互斥，**不保证**「open → lseek → write → close」这条序列原子（`UserCode/Manager/UserDefineManage.c:183-186`）。
- **FATFS 只有卷对象 `fs` 是共享的**（`UserCode/Task/InitTask.c:40`）；`FIL`/`FRESULT`/`UINT` 一律函数内局部（P0-02，`UserCode/os_handles.h:59-62`）。任何多步文件操作（open→lseek→read/write→close）必须整段包在 `FsGuard_Take()/FsGuard_Give()` 里，锁序固定 `FsGuard -> Flash_Mutex`，详见 docs/UserCode/Utils/fs_guard.md。
- **串口/OTA 组件的所有文件操作都必须用局部 `FIL`**，以避免踩坏全局 `fil`：`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:47`（bt_cfg_load）、`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:69`（bt_cfg_save）、`UserCode/Task/APP/SerialCoreTask/FileService.c:233`、`UserCode/Task/APP/SerialCoreTask/FileService.c:285`、`UserCode/Task/APP/SerialCoreTask/OtaService.c:114`、`UserCode/Task/APP/SerialCoreTask/OtaService.c:139`、`UserCode/Task/APP/SerialCoreTask/OtaService.c:165`、`UserCode/Task/APP/SerialCoreTask/OtaService.c:184`。
- 唯一长期持有句柄的是 OTA 上传会话的 `static FIL s_file`（`UserCode/Task/APP/SerialCoreTask/OtaService.c:43`），只在任务上下文由 OTA 命令串行访问——**不要把它改成可重入/多会话**。
- 同时打开的句柄上限 `FF_FS_LOCK = 16`（`FATFS/ffconf.h:60`），其中图形层常驻占 10 个（`UserCode/Drivers/TFT_LCD/graphics.c:18` 的 `GFX_FILE_CACHE_NUM`）。覆盖写/删除/重命名前必须先请图形层释放（`UserCode/Task/APP/SerialCoreTask/FileService.c:100-113`）。
- `FileService_Handle` 内部的 `static char s_path[128]` / `s_path2[128]`（`UserCode/Task/APP/SerialCoreTask/FileService.c:40-41`）**不可重入**，只能单线程调用。
- 文件名走 LFN，`FF_MAX_LFN = 64`、`FF_USE_LFN = 2`（栈动态缓冲，`FATFS/ffconf.h:28-29`），会吃调用线程的栈；SerialCoreTask 栈只有 1536 字节（`Core/Src/freertos.c:157`）。
- 图形缓存的失效是**异步**的：`UserCode/Task/APP/SerialCoreTask/FileService.c:104-111` 只发出请求并等最多 200ms（`GFX_RELEASE_WAIT_MS`，`UserCode/Task/APP/SerialCoreTask/FileService.c:38`），真正关闭句柄要 LcdFlushTask 队列空闲时才做（`UserCode/Task/LcdFlushTask.c:47-50`）。超时后 `f_unlink` 可能回 `FR_LOCKED`→`ST_E_BUSY`。

## 四、写入期间断电

- **应用区与 OTA 状态记录只能由 bootloader 写**；应用不擦写内部 Flash，因此不可能写出"半截固件"（见 §一）。
- 外部 Flash 上的 `FW.BIN` / `PREV.BIN` / `BOOTOK.BIN` / `REQ.BIN` 在写入过程中掉电会损坏：FATFS 的 `f_close` 才落盘目录项（`UserCode/Task/APP/SerialCoreTask/FileService.c:296`），`snapshot_current` 的 `f_close` 结果也没检查（`UserCode/Task/APP/SerialCoreTask/OtaService.c:217`）。
- 掉电重试依赖**顺序**：`Ota_BootConfirm` 先写 `BOOTOK.BIN` 再删 `REQ.BIN`（`UserCode/Task/APP/SerialCoreTask/OtaService.c:236-239`），所以「写成功标记前掉电」会被 bootloader 记为失败、「写成功后掉电」则已被视为成功。
- bootloader 读完 `REQ.BIN` 立刻删除（`Bootloader/boot_ota.c:164-166`），即使搬运中途掉电也能由「应用区无效」分支（`Bootloader/boot_ota.c:224-239`）用同一个包续装或退回 `PREV.BIN`。
- 上位机在上传后做回读校验（长度 + 头部 80 字节 + 尾部 64 字节，`V7上位机/device.py` 的 `verify_remote_file`），写入不完整会被发现。

## 五、协议与缓冲（补充）

- 帧最大 520 字节（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h:42-45`），`ProtoFrame_t` = 518 字节（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h:156-162`），**不能放线程栈**：请求帧是 `static`（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:670`），应答缓冲 `s_rsp[512]`（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:37`），发送缓冲 `s_tx[520]`（`UserCode/Task/APP/SerialCoreTask/SerialProto.c:80`），每链路重组缓冲 520×2（`UserCode/Task/APP/SerialCoreTask/SerialProto.c:79`）。
- 队列深度 3（`Core/Src/freertos.c:327`），中断侧投递超时 0（`UserCode/Task/APP/SerialCoreTask/SerialProto.c:179`），队列满即丢帧。
- 单次文件读写数据上限 432 字节（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h:90`），写超限直接 `ST_E_TOOBIG`（`UserCode/Task/APP/SerialCoreTask/FileService.c:273-275`）。
- `FS_WRITE` 的 `offset == 0` 会截断重建整个文件（`UserCode/Task/APP/SerialCoreTask/FileService.c:287`）。
- `SerialProto_Feed` 在中断上下文运行（`USB_DEVICE/App/usbd_cdc_if.c:265`、`UserCode/Task/APP/SerialCoreTask/SerialLink.c:97-121`），只能做 `memcpy` + `osMessageQueuePut(0)`。
- USART3 中断优先级 6（`UserCode/Task/APP/SerialCoreTask/SerialLink.c:63`），必须 ≥ `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`（`Core/Inc/FreeRTOSConfig.h:154`）。
- USB 发送锁 200ms、蓝牙 1000ms（`UserCode/Task/APP/SerialCoreTask/SerialLink.c:29` / `UserCode/Task/APP/SerialCoreTask/SerialLink.c:61`）；USB 发送缓冲在 `SerialLink_Send` 返回前不能改（`USB_DEVICE/App/usbd_cdc_if.c:292`）。
- `OTA_ROLLBACK` 必须先用 `verify_pkg_crc` 校验 `PREV.BIN`（48 字节包头 CRC + 全镜像流式 CRC）再写 `REQ.BIN`，坏快照回 `ST_E_CRC` 且不重启（`UserCode/Task/APP/SerialCoreTask/OtaService.c:461`、:499）。
- 状态记录是 256 槽追加日志，`read_record` 必须扫描取 `serial` 最大者，不能只读 `0x0800C000` 第一条（`UserCode/Task/APP/SerialCoreTask/OtaService.c:96`）。
- 蓝牙波特率只能改 MCU 侧 `BRR`（`UserCode/Task/APP/SerialCoreTask/SerialLink.c:212-224`），蓝牙模块需另行同步，否则失联。

## 六、DPS 远程命令与 APP 门禁（2027-01-02 新增，已实机验证）

- **协议向后兼容追加**：`PROTO_VER` 仍为 2；新增 `CMD_APP_SWITCH=0x04`、`CMD_DPS_TELEM=0x40`、`CMD_DPS_SET_TARGET=0x41`、`CMD_DPS_SET_OUTPUT=0x42`、`CMD_DPS_CLEAR_ALERT=0x43`、`PROTO_FEATURE_DPS=0x0020`、`ST_E_STATE=8`（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h:48`、`95`、`118-121`、`145`）。SYS_INFO 的 features 为 `0x000F | PROTO_FEATURE_DPS | PROTO_FEATURE_APPS = 0x6F`（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:102`）。不要改已有命令字/状态码/帧格式。
- **DPS 遥测固定 26 字节**（`DPS_TELEM_VERSION=1`、`DPS_TELEM_SIZE=26`，`SerialCoreTask.h:61-62`，布局注释 `52-58`），由 `Serial_HandleDps`（`SerialCoreTask.c:192`）调用 `DPS_Remote_GetStatus` 打包（`195-211`）；任意 APP 可读，但只有 `app==APP_POWER` 时上位机视为有效。遥测不经过 DPS 任务邮箱，不阻塞。
- **远程设定/开关/清除只在 `RunningApp==APP_POWER` 执行**（`SerialCoreTask.c:227`、`240`、`250` 返回 `ST_E_STATE`）；设定载荷 `<HH` mV/mA 必须在 1000..36000 / 100..10000 内，否则 `ST_E_PARAM`（`214-232`）；开关载荷必须 0/1；设备拒绝或等待超时回 `ST_E_BUSY`。**串口任务不得直接写 `Target_*`/`IsPowerOn` 或直接调用 `Dps_TurnOutputOn/Off`**，只能调用 `DPS_Remote_*`（`UserCode/Task/APP/DpsCoreTask.c:1020-1119`）。
- **远程调用同步阻塞串口任务最长约 1.3 s**（`DPS_Remote_Request` 等待 300ms+1200ms 上限，`UserCode/Task/APP/DpsCoreTask.c:1051`）；单邮箱深度 1，不能并发提交。不要从高频命令或中断里调用；新增远程能力时要评估对文件/OTA 请求排队时延的影响。
- **APP 切换异步且不经过 DPS 远程邮箱**：`Serial_HandleAppSwitch`（`SerialCoreTask.c:149`，投递点 `167-169`）校验 `APP_HOME..APP_PD`（拒绝 `APP_CAL`），同 APP 直接 OK，`APP_NONE`/投递失败回 `ST_E_BUSY`，成功投递 `AppSwitchQueueHandle`（深度 1，`168`）后立即回 OK；实际 Suspend/Resume 由 PageSelectTask 执行。**不要把切换做成同步阻塞**，也不要改设备进入 DPS 默认 5V/2A、输出关闭的行为。
- **文件/OTA 主界面门禁只在应用侧**：`Serial_NeedsHomeApp()`（`SerialCoreTask.c:522`）对 FS_READ/WRITE/DELETE/RENAME/MKDIR 与 OTA_BEGIN/DATA/COMMIT/ROLLBACK 返回 true；`Serial_Handle` 在 FS/OTA 分支入口检查 `RunningApp != APP_HOME` 时直接回 `ST_E_STATE`（`SerialCoreTask.c:591-593`、`523-525`），**在拿 FsGuard/进入 FileService/OtaService 之前**。FS_LIST/INFO/STAT/SYNC、OTA_INFO/ABORT 不拦。Bootloader 维护模式不走本文件，不受此门禁影响。不要放宽为“仅拒绝写入”——按要求读取/上传/下载/删除/重命名/建目录与 OTA 开始/数据/提交/回滚均需主界面。
- **上位机也需门禁**：主机在文件/OTA 操作前调用 `Device.require_home_app()`（`V7上位机/device.py`），且 OTA 回滚同样检查；批处理收到 `ST_E_STATE` 立即中止整批并提示。固件不支持 `PROTO_FEATURE_DPS` 时上位机必须拒绝文件/OTA 并提示升级，不能假定设备在主界面。
- **远程清除提示不恢复输出**：`DPS_Remote_ClearAlert` 仅清保护/DAC 提示与锁存故障，不置 `IsPowerOn`；远程开输出需单独确认并复用设备安全流程，有提示/锁存故障时设备返回 `ST_E_BUSY`。
- **上位机保存/恢复设定是主机行为**：主机仅在当前连接会话内缓存离开电源 APP 前的目标值，切回后只调用 `set_dps_target`（不改输出）；不写入设备 Flash，不改固件 Resume 默认值，也不是断线重连/重启后的持久保存。

## 七、DSO/AWG/DMM/PD 远程命令（2027-01-02 新增；原遥测/控制已实机验证，0x4E-0x51 扩展未上板验证）

- **能力位与命令追加**：`PROTO_FEATURE_APPS=0x0040`（`SerialCoreTask.h:50`）、`PROTO_FEATURE_REMOTE_EXT=0x0080`（`SerialCoreTask.h:52`）；`PROTO_VER` 仍为 2；新增 `CMD_DSO_TELEM=0x44` 至 `CMD_PD_REQUEST=0x4D`（`SerialCoreTask.h:125-134`）与 `CMD_DSO_SET=0x4E`、`CMD_DSO_PAUSE=0x4F`、`CMD_DSO_SNAP=0x50`、`CMD_DSO_WAVE=0x51`（`SerialCoreTask.h:136-139`）。四类遥测版本均为 1，负载固定 DSO 64B/AWG 24B/DMM 20B/PD 24B（`SerialCoreTask.h:64-79`，布局注释 `54-79`）；不要改已有命令字/状态码/帧格式。SYS_INFO features 应用值为 `0x00EF`。
- **分发与 APP 约束**：`Serial_HandleApps`（`SerialCoreTask.c:264-519`）由 `Serial_Handle` 的 `0x44-0x51` case 调用（`SerialCoreTask.c:630-645`）。遥测 0x44/0x45/0x48/0x4C 任意 APP 可读、不经过任务邮箱，回复首字节 version=1、第二字节 `RunningApp`；只有 `app` 等于对应 APP 时上位机视为有效。控制命令（0x46/0x47/0x49/0x4A/0x4B/0x4D/0x4E/0x4F/0x50）要求 `RunningApp` 等于对应 APP，否则 `ST_E_STATE`；参数越界 `ST_E_PARAM`；底层 API 返回 false 回 `ST_E_BUSY`。**新增命令号必须同时登记主 switch 与 `Serial_HandleApps` 内层 switch**；0x4E-0x51 曾因漏登记主 switch 全部回 `ST_E_UNSUPPORTED`，2027-01-03 已修复并上板验证。
- **参数与范围**：AWG_APPLY 8 字节 `<BHBhh`：wave 0..13、freq 10..50000Hz、duty 1..100%、amp 0..4950mV、bias ±4950mV；AWG_OUTPUT `u8 0/1`；DMM_SET `u8 0..3`；DMM_HOLD `u8 0/1`；DMM_REL 空负载；PD_REQUEST `u8 0..5`（5/9/12/15/20/28V）。串口层与设备端都校验，主机不得自行裁剪后绕过。
- **同步等待与单槽邮箱**：串口任务同步等待 APP 任务执行：AWG 待取 300ms/总 800ms（`APP/AwgTask.c:586-633`），DMM 待取 200ms/总 500ms（`APP/DmmCoreTask.c:1070-1117`），PD 待取 200ms/总 800ms（`APP/PdTask.c:521-584`）；各邮箱单槽、请求串行，不支持并发。`Suspend_*`/`Resume_*` 开头调用对应 Abort 清邮箱（AWG `APP/AwgTask.c:1179/1190`、DMM `APP/DmmCoreTask.c:1745/1804`、PD `APP/PdTask.c:669/675`），避免跨 APP 残留请求执行。等待期间会阻塞同一时刻其他串口命令，上位机只在选中的 APP 页轮询（DMM 20Hz，DSO/AWG/PD 约 5Hz）。
- **DSO 扩展命令（0x4E-0x51，未上板验证）**：`CMD_DSO_SET` 修改时基/垂直档位/耦合/触发沿/触发模式（5 字节），`CMD_DSO_PAUSE` 暂停/继续（1 字节），两者经 DSO 单槽邮箱在任务上下文执行，要求 `RunningApp==APP_DSO`；设置只运行时生效，不写 Flash，重进 APP 恢复默认。`CMD_DSO_SNAP` 仅在 `Is_Pause`（含单次触发完成）时抓 601 点显示缓冲与同帧元数据，16 字节元数据含版本、时基/档位/耦合/边沿/触发、flags、total 与采样率；运行中/失效 `ST_E_STATE`。`CMD_DSO_WAVE` 请求 `<u16 offset><u16 count>`，count 1..400，返回 `<u16 total><u16 offset><u16 count><data>`，只复制稳定快照，不重新采集。DSO 邮箱待取 200ms/总 500ms，`Suspend/Resume_DsoCoreTask` 开头调用 `DSO_Remote_Abort` 清邮箱与快照。
- **副作用边界**：AWG 离开 APP 不停止已开启输出（`Suspend_AwgTask` 故意不停波形），必须显式发 `AWG_OUTPUT 0`；DMM HOLD 只冻结显示刷新、遥测返回最近测量值，换页关 HOLD 并清 REL、二极管页 REL 被拒；PD_REQUEST 真实改变 CH224A 诱骗电压与输入供电、退出 APP 后仍保持，离线/无 EPR_EXIST/I2C 失败返回 `ST_E_BUSY` 且不置 `s_pending`。DSO/AWG/DMM/PD 遥测数据分别由对应 `*_Remote_GetStatus` 生成，不得在串口层直接拼内部状态绕过这些接口。
- **主机配套**：上位机 `protocol.py` 的 `FEATURE_APPS=0x0040`、`FEATURE_REMOTE_EXT=0x0080`、0x44-0x51 常量与解析器；`worker.py` 仅在当前页签为 dso/awg/dmm/pd 且已连接、非维护、具备 `FEATURE_APPS` 时以约 0.2s 轮询（DPS 监控仍独立 20Hz 轮询），`ST_E_STATE` 提示设备未运行该 APP，`ST_E_UNSUPPORTED` 禁用页面并提示升级；文件/OTA 门禁仍只依赖 `FEATURE_DPS` 与 `require_home_app()`。
