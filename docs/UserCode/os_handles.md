# os_handles（os_handles.h）

> 目录型文档 | 代码行数：65 | 最后核对：`bd51f29`

## 一、总作用

它是 `Core/Src/freertos.c` 的对外头文件：把 CubeMX 生成的**任务句柄、互斥锁、信号量、消息队列**全部 `extern` 出来，供 `UserCode` 下的任何文件包含使用。

**所有句柄的定义与创建都在 `Core/Src/freertos.c` 里**，本文件只有 `extern` 声明，不含任何定义（唯一的例外见第五节）。改了任务名字/优先级/栈大小，必须在 `freertos.c` 里改，本文件不受影响；反过来，**新增一个任务必须同时改两处**：`freertos.c` 导出句柄，本文件加 `extern`。

## 二、对外接口 / 目录：任务句柄

创建代码均在 `Core/Src/freertos.c:277` 的 `MX_FREERTOS_Init()` 里；下表"属性行"指 `_attributes` 结构体定义行，"创建行"指 `osThreadNew` 调用行。栈大小按 `N * 4` 字节换算。

| 句柄 | 声明（本文件） | 定义 | 属性行 | 创建行 | 栈 (byte) | 优先级 | 周期 / 触发 | 说明 |
|---|---|---|---|---|---|---|---|---|
| `InitTaskHandle` | `os_handles.h:25` | `freertos.c:63` | `freertos.c:64` | `freertos.c:337` | 1536 | `Realtime7` | 一次性，成功后自删 | 上电初始化，见 [InitTask](Task/InitTask.md) |
| `SensorTaskHandle` | `os_handles.h:26` | `freertos.c:70` | `freertos.c:71` | `freertos.c:340` | 768 | `Realtime` | `osDelay(125)` | INA226/TMP102 + 风扇 + 休眠 |
| `LcdFlushTaskHandle` | `os_handles.h:28` | `freertos.c:77` | `freertos.c:78` | `freertos.c:343` | 2048 | `High1` | 队列阻塞，超时 20 ms | 唯一的屏幕渲染者 |
| `PageSelectTaskHandle` | `os_handles.h:27` | `freertos.c:84` | `freertos.c:85` | `freertos.c:346` | 2048 | `High` | 队列阻塞（`osWaitForever`） | APP 机；自挂起，等 InitTask 恢复 |
| `GuiTaskHandle` | `os_handles.h:34` | `freertos.c:91` | `freertos.c:92` | `freertos.c:349` | 2048 | `Normal` | 队列阻塞，超时 10 ms | 自研 GUI 主界面 |
| `DpsCoreTaskHandle` | `os_handles.h:35` | `freertos.c:98` | `freertos.c:99` | `freertos.c:352` | 2048 | `Normal` | APP 内自定 | 数控电源 |
| `IndevDetectTaskHandle` | `os_handles.h:31` | `freertos.c:105` | `freertos.c:106` | `freertos.c:355` | 512 | `Normal4` | `osDelay(10)` | 按键/编码器扫描 |
| `PIDTaskHandle` | `os_handles.h:36` | `freertos.c:112` | `freertos.c:113` | `freertos.c:358` | 1024 | `Normal1` | 由 `DpsCoreTask` 管理 | DPS 电流环 |
| `CalibrateTaskHandle` | `os_handles.h:38` | `freertos.c:119` | `freertos.c:120` | `freertos.c:361` | 2048 | `Normal` | `osDelay(10)` | 校准，见 [CalibrateTask](Task/CalibrateTask.md) |
| `AwgTaskHandle` | `os_handles.h:37` | `freertos.c:126` | `freertos.c:127` | `freertos.c:364` | 1024 | `Normal` | APP 内自定 | 任意波形发生器 |
| `DmmCoreTaskHandle` | `os_handles.h:39` | `freertos.c:133` | `freertos.c:134` | `freertos.c:367` | 2048 | `Normal` | APP 内自定 | 数字万用表 |
| `PdTaskHandle` | `os_handles.h:40` | `freertos.c:140` | `freertos.c:141` | `freertos.c:370` | 2048 | `Normal` | APP 内自定 | USB PD 检测 |
| `DsoCoreTaskHandle` | `os_handles.h:41` | `freertos.c:147` | `freertos.c:148` | `freertos.c:373` | 2048 | `Normal` | APP 内自定 | 示波器 |
| `SerialCoreTaskHandle` | `os_handles.h:42` | `freertos.c:154` | `freertos.c:155` | `freertos.c:376` | 1536 | `Realtime1` | 队列阻塞（`osWaitForever`） | 上位机协议（USB CDC/蓝牙） |

> 共 **14 个任务静态创建在 `MX_FREERTOS_Init` 中**，**全部**在 `osKernelStart()` 之前创建完毕；真正"按需运行"靠各任务第一行的 `osThreadSuspend` 自挂起 + 由 APP 机 `osThreadResume` 唤醒。

## 三、目录：互斥锁

| 句柄 | 声明 | 定义 | 创建行 | 保护对象 |
|---|---|---|---|---|
| `IIC1_MutexHandle` | `os_handles.h:44` | `freertos.c:186` | `freertos.c:283` | I2C1 总线（INA226、TMP102、MCP4725_OSC 等） |
| `IIC3_MutexHandle` | `os_handles.h:45` | `freertos.c:191` | `freertos.c:286` | I2C3 总线 |
| `Flash_MutexHandle` | `os_handles.h:46` | `freertos.c:196` | `freertos.c:289` | 外部 SPI Flash；**`diskio.c` 内部也会获取它** |

## 四、目录：信号量

| 句柄 | 声明 | 定义 | 创建行 | 计数/初值 | 说明 |
|---|---|---|---|---|---|
| `FLASH_TX_Cplt_SemHandle` | `os_handles.h:49` | `freertos.c:201` | `freertos.c:297` | 1 / 0 | Flash 发送完成 |
| `FLASH_RX_Cplt_SemHandle` | `os_handles.h:50` | `freertos.c:206` | `freertos.c:300` | 1 / 0 | Flash 接收完成 |
| `LCD_DMA_Cplt_SemHandle` | `os_handles.h:51` | `freertos.c:211` | `freertos.c:303` | 1 / 0 | LCD DMA 完成（ST7789 层） |

## 五、目录：消息队列

| 句柄 | 声明 | 定义 | 创建行 | 深度 | 元素类型 | 生产者 → 消费者 |
|---|---|---|---|---|---|---|
| `AppSwitchQueueHandle` | `os_handles.h:55` | `freertos.c:161` | `freertos.c:315` | 1 | `AppListType` | 各 APP → `PageSelectTask` |
| `LcdMsgQueueHandle` | `os_handles.h:54` | `freertos.c:166` | `freertos.c:318` | 48 | `refresh_msg_t*` | 所有 UI → `LcdFlushTask` |
| `KeyEventQueueHandle` | `os_handles.h:56` | `freertos.c:171` | `freertos.c:321` | 8 | `KeyEventMsg_t` | `IndevDetectTask` → 各 APP |
| `BeezerQueueHandle` | `os_handles.h:57` | `freertos.c:176` | `freertos.c:324` | 8 | `uint16_t` | 任意 → `IndevDetectTask` 的蜂鸣器 |
| `SerialReqQueueHandle` | `os_handles.h:58` | `freertos.c:181` | `freertos.c:327` | 3 | `ProtoFrame_t` | USB/蓝牙 ISR → `SerialCoreTask` |

## 六、目录：文件系统对象

| 符号 | 声明 | 定义 | 说明 |
|---|---|---|---|
| `fs` | `os_handles.h:60` | `InitTask.c:40` | FATFS 工作区，全局唯一 |
| `fil` | `os_handles.h:61` | `InitTask.c:40` | FATFS 文件对象，**全工程共用** |
| `res` | `os_handles.h:62` | `InitTask.c:40` | 最近一次 `f_*` 返回值 |
| （已删除） | — | — | P0-02 起 `fil`/`res`/`br` 不再是全局对象，一律用函数内局部变量 |

## 四、依赖关系

- 依赖：`cmsis_os2.h`（`osThreadId_t` 等）、`ff.h`（`FATFS`/`FIL`/`FRESULT`/`UINT`）。
- 被依赖：几乎所有 `UserCode` 源文件。

## 五、约束与陷阱

- 本文件**不含 `DrawData_Done_SemHandle`**：它由 `LcdFlushTask.c:34` 定义、`UserTask.h:104` 声明，且**懒创建**（`LcdFlushTask.c:41`–`43`），不在 `MX_FREERTOS_Init` 里。找信号量时不要只翻这里。
- **`Flash_MutexHandle` 是非递归互斥量**：任何"在持 Flash 锁的情况下调用 FATFS"的代码都会立刻自锁（`UserDefineManage.c:187`–`189` 记录了这个坑）。参数模块因此自建私有互斥量。
- `AppSwitchQueue` 深度只有 **1**：连续快速切换 APP 时后一次投递会失败（`CalibrateTask.c:152` 给了 10 tick 超时）。
- `LcdMsgQueue` 深度 48 只是"缓冲"，真正的背压点是 16 块静态绘图池（`lcd_draw_api.c:15`）。
- `SerialReqQueue` 深度 3、元素 519 字节的 `ProtoFrame_t`：队列内存约 1.6 KB，占 `configTOTAL_HEAP_SIZE` 的 5%。
- 任务栈总和（不含堆）：1536+768+2048+2048+2048+2048+512+1024+2048+1024+2048+2048+2048+1536 = **23264 字节**，加上 TCB 与队列/信号量对象，全部来自 `freertos.c:50` 的 `ucHeap`（`configTOTAL_HEAP_SIZE = 32768`，`Core/Inc/FreeRTOSConfig.h:77`），`ucHeap` 被放到 `.ccmram_rtos` 段（`STM32F407xx_FLASH.ld:155`，`0x10000000` 起 64 KB CCMRAM）。**加任务前先算堆余量。**
- `freertos.c:395` 还有一个 `__weak Start_InitTask`：如果哪天把 `InitTask.c` 从构建里去掉，链接不会报错，只会退化成空转的弱版本（只初始化 USB）。同理，其余 `Start_*` 都是 `extern` 声明，缺实现会链接失败（除 `Start_InitTask` 之外）。

## 六、待确认

- `os_handles.h:36` 的 `PIDTaskHandle` 声明前多缩进一级，只是格式问题。
- `os_handles.h:25` 注释写"底层任务（上电即运行）"，但 `PageSelectTask` 实际上电第一件事是自挂起（`PageSelectTask.c:36`），需要 InitTask 恢复才动。
