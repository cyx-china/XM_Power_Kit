# WdtTask（WdtTask.c / WdtTask.h）

> 组件文档 | 代码行数：311 + 46 | 最后核对：`bd51f29`（P0-05 新增）

## 一、总作用

它把"系统还活着"这件事从"监控任务自己还在跑"改成"每个必须持续运行的任务都在自己的期限里踢过心跳"：
一个 100 ms 周期的低优先级监控任务检查 9 个心跳源，**全部在期限内才写一次 IWDG->KR = 0xAAAA**；
任何一个超期就停止喂狗，由 IWDG（名义 1.5 s）复位整机，并把失联任务号写进 `.noinit`，下次启动打串口。

它解决的问题是"任务死锁但调度器还在跑"：没有它，GUI 卡死、PID 死循环、DSO 采集停摆都只能靠人发现。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Wdt_Init` | 函数 | `WdtTask.h:32` / `WdtTask.c:230` | 建监控任务 + 使能 IWDG；只在 `InitTask` 末尾调一次（`InitTask.c:85`） |
| `Wdt_Kick` | 函数 | `WdtTask.h:35` / `WdtTask.c:293` | 任务主循环每轮调一次，写 `s_beat[id]++` 与 `s_last_beat_tick[id]` |
| `Wdt_GetFeedCount` | 函数 | `WdtTask.h:38` / `WdtTask.c:301` | 已喂狗次数，诊断用（正常 +10/s） |
| `Wdt_GetHungId` | 函数 | `WdtTask.h:41` / `WdtTask.c:305` | 本次启动中检测到的失联任务，`0xFFFFFFFF` = 没有 |
| `Wdt_GetLastBootHungId` | 函数 | `WdtTask.h:44` / `WdtTask.c:309` | 上一次复位前记录的失联任务 |
| `WdtTaskId_t` | 枚举 | `WdtTask.h:18` | 心跳源编号，**顺序即 `wdt_deadline_ms[]` 下标** |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static const uint32_t wdt_deadline_ms[]` | `WdtTask.c:51` | 9 项期限表：Sensor 600 / Indev 300 / Dps 400 / PID 300 / Dso 2000 / Awg 0 / Dmm 800 / Pd 2000 / Serial 0（0 = 只记录不判定） |
| `static const char *wdt_task_name(uint32_t)` | `WdtTask.c:79` | 任务号 → 短名，只给串口日志用 |
| `static void wdt_report(const char *)` | `WdtTask.c:99` | 先 `snprintf` 进静态 `s_report_buf[96]`，再同时发 UART3 与 USB CDC；CDC 只登记指针，所以**必须传静态缓冲** |
| `static void wdt_hw_start(void)` | `WdtTask.c:115` | 开 LSI → 等 LSIRDY → `KR=0x5555`、`PR=4`（÷32 → 1 kHz）、`RLR=1500` → `0xAAAA` → `0xCCCC` 启动 → 等 SR 的 PVU/RVU 清 → 再写一次并回读校验，结果置 `s_dog_ok` |
| `static void wdt_feed(void)` | `WdtTask.c:153` | `IWDG->KR = 0xAAAA` |
| `static bool wdt_required(WdtTaskId_t)` | `WdtTask.c:158` | 该任务此刻是否必须踢狗：Sensor/Indev 永远要；宽限期（切 APP 后 2 s）内不要；`RunningApp` 决定 DPS+PID / DSO / DMM / PD 各自是否要；`APP_AWG` 不要 |
| `static void wdt_monitor(void *)` | `WdtTask.c:176` | 100 ms 循环：跟踪 `RunningApp` 变化给宽限期 → 遍历所有 required 任务比较 `now - s_last_beat_tick[id] > deadline` → 全活则 `wdt_feed()`；任一超期则写 `g_wdt_hang`（只写一次）并**停止喂狗** |
| `void Wdt_Init(void)` | `WdtTask.c:230` | 取 `RCC->CSR` 复位原因并清标志 → `osThreadNew(wdt_monitor, 256*4, osPriorityLow)`（失败则不开狗）→ `wdt_hw_start()` → 打 `WDT: on, last reset=%s hang=%s` → 清 `g_wdt_hang.magic` |
| `void Wdt_Kick(WdtTaskId_t)` | `WdtTask.c:293` | 心跳登记；越界 id 直接忽略 |
| `uint32_t Wdt_GetFeedCount(void)` | `WdtTask.c:301` | 返回 `s_feed_count` |
| `uint32_t Wdt_GetHungId(void)` | `WdtTask.c:305` | 返回 `s_hung_id` |
| `uint32_t Wdt_GetLastBootHungId(void)` | `WdtTask.c:309` | 返回 `s_last_boot_hang`（在 `Wdt_Init` 里从 `.noinit` 读出） |

### 心跳登记点（9 处，改动任务结构时必须同步）

| 心跳源 | 位置 | 周期 |
|---|---|---|
| `WDT_SENSOR` | `SensorTask.c:60` | 125 ms |
| `WDT_INDEV` | `IndevDetectTask.c:45` | 10 ms |
| `WDT_DPS` | `DpsCoreTask.c:1382` | 1 ms |
| `WDT_PID` | `DpsCoreTask.c:2131` | 1 ms（`Start_PIDTask` 循环首） |
| `WDT_DSO` | `DsoCoreTask.c:513` | 采集/绘制循环（10 ms 量级，时基 100 ms/div 时可达 1250 ms） |
| `WDT_AWG` | `AwgTask.c:1158` | 事件驱动（等按键时阻塞，故期限 0） |
| `WDT_DMM` | `DmmCoreTask.c:226` | 10 ms |
| `WDT_PD` | `PdTask.c:652` | 轮询 20 ms 超时 |
| `WDT_SERIAL` | `SerialCoreTask.c:676` | 事件驱动（期限 0） |

## 四、依赖关系

- 依赖：`cmsis_os2`（监控任务）、`stm32f4xx_hal`（`RCC->CSR`、LSI、DBGMCU 冻结）、`usart.h`（`huart3`）、`usbd_cdc_if.h`（`CDC_Transmit_FS` / `CDC_TransmitBusy`）、`UserTask.h`（`RunningApp`、`AppListType`）。
- 被依赖：`InitTask.c:85`（唯一启动点）与 9 个任务的心跳点。

## 五、约束与陷阱

- **监控任务必须先建起来再开狗**。`wdt_monitor` 是唯一喂狗者；`osThreadNew` 失败时代码走"宁可不开狗"分支。第一版漏了 `osThreadNew`，上板就是每 ~2 s 复位一次的循环（`Wdt_Init` 里喂最后一口，1.5 s 后 IWDG 咬）。
- **IWDG 一旦启动就不能关**。`wdt_hw_start()` 里必须先把 `PR/RLR` 写好再 `0xCCCC`；把"等 SR 清零"放在启动之前会死等（实测未启动时 `PVU/RVU` 恒为 1，写 `PR/RLR` 被忽略，回读还是 `PR=0`/`RLR=0xFFF`）。
- **不能走 `HAL_IWDG_*`**：`Core/Inc/stm32f4xx_hal_conf.h` 没有 `HAL_IWDG_MODULE_ENABLED`，而该文件由 CubeMX 从 `XM_Power_Kit_V7.ioc` 重新生成，改了会丢。故直接写 `IWDG->KR/PR/RLR`。
- **`wdt_deadline_ms[]` 与 `WdtTaskId_t` 顺序强绑定**（`WdtTask.h:17` 注释已声明）：加心跳源必须同时改枚举、期限表、`wdt_task_name`，否则期限错配。
- **期限必须大于该任务的最坏心跳间隔**：Dso 的 2000 ms 来自时基 100 ms/div 时 `refresh_time/2 = 1250 ms`；收紧到 500 ms 会在慢时基下误复位。改任何 `osDelay`/阻塞点时回来核这张表。
- **切 APP 有 2 s 宽限期**（`WDT_GRACE_MS`）：新 APP 任务要初始化、画界面、等外设。宽限期只在 `RunningApp != s_last_app` 时重新起算。
- **`APP_AWG` 刻意不要求心跳**：`AwgTask` 空闲时阻塞在按键队列（`osWaitForever`），计入判定必然误复位。同理 GUI / `LcdFlushTask` / `CalibrateTask` 不参与——界面卡死不该掩盖真正的逻辑死锁，校准是等人操作的。
- **`wdt_report()` 只能传静态缓冲**：`CDC_Transmit_FS` 只登记指针、由 USB 中断异步发送；传栈上字符串会在函数返回后读到已释放内存，实测会把 USB 卡死（设备不再枚举）。
- **`g_wdt_hang` 必须在 `.noinit`**：要跨 IWDG 复位保留；放 `.bss` 会被 startup 清零，等于没记录。
- **调试器 halt 靠 `DBGMCU` 冻结 IWDG**（`__HAL_DBGMCU_FREEZE_IWDG()`）：否则断点停下 1.5 s 就被复位。该位只影响调试，现场无调试器时不生效。
- **`Wdt_Init()` 必须在所有任务与参数就位之后**（`InitTask.c:85`，`Serial_Init()` 之后、`osThreadResume(PageSelectTaskHandle)` 之前）：早于 `f_mount` 会在 Flash 写期间被咬。
- 新增 `.c` 后必须重跑 `cmake -S . -B build/Release -G Ninja`，否则 `file(GLOB_RECURSE)` 收不到，链接报 `undefined reference to Wdt_Init`。

## 六、待确认

- `WDT_IWDG_RELOAD = 1500`（1.5 s）比 ROADMAP 建议的 2 s 短：LSI 实测 26~39 kHz，真实窗口 1.2~1.85 s。若现场对"误复位"比"复位慢"更敏感，可把 RLR 调到 2000（名义 2 s，最坏 2.46 s）。
- `s_beat[]` 只增不减，`uint32_t` 计满约 136 年，不需要回绕处理；但 `(now - s_last_beat_tick[id])` 依赖 49.7 天 tick 回绕，M4 上是无符号减法，回绕时仍正确。
- 看门狗状态目前只能从串口 banner 与 `Wdt_GetXxx()` 读，诊断页没有显示：`DIAG_ITEM_NUM = 8` 已经把 320x240 的纵向空间用满（最后一行 y=196，页脚线在 y=216），要加第 9 行得先压缩行高或改页脚。
