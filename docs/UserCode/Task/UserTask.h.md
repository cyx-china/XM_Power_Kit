# UserTask.h（Task 层总头文件）

> 目录型文档 | 代码行数：164 | 最后核对：`bd51f29`

## 一、总作用

它是 `UserCode/Task/` 目录下所有 `.c` 的**公共头文件**：把任务之间共享的类型（绘图命令、APP 枚举）、全局变量（传感器值、APP 状态）、以及"挂起/恢复"这组跨任务 API 集中声明在一处。

它不是一个实体的实现，而是一张**跨任务契约表**：谁想控制另一个任务的运行状态，就从这里找函数；谁想看别的任务产出的全局量，也从这里找 `extern`（句柄类则去 [os_handles](../os_handles.md)）。

## 二、对外接口 / 目录：宏与版本

| 符号 | 位置 | 说明 |
|---|---|---|
| `SYS_VERSION_CODE` | `UserTask.h:35` | `"STM32F407VE.261219.Rel.0016"`；OTA 用它和 bootloader 记录的版本比对（`OtaService.c:232`） |
| `VERSION_STR` | `UserTask.h:36` | `"Rel.0016"` 给人看的短版本 |
| `Sys_Version[30]` | `UserTask.h:38`（定义 `main.c:45`） | 运行期版本串，初始化为 `SYS_VERSION_CODE` |

## 三、目录：类型

| 类型 | 位置 | 说明 |
|---|---|---|
| `LcdFlushType` | `UserTask.h:57`–`70` | 绘图命令枚举：`CLEAR_SCREEN=0` … `DRAW_IsoscelesTriangle=11` |
| `GFX_DrawCommand_t` | `UserTask.h:73`–`84` | 一条绘图命令；坐标打包成 `(x<<16)|y`，`param1/param2` 复用 |
| `refresh_msg_t` | `UserTask.h:87`–`93` | 消息块：`draw_command` + `msg_mem`/`cmd_mem`（释放用） |
| `Triangle_Direction_e` | `UserTask.h:95`–`100` | `Triangle_UP=0` / `RIGHT` / `DOWN` / `LEFT` |
| `AppListType` | `UserTask.h:107`–`116` | APP 枚举：`APP_NONE=0`、`APP_HOME`、`APP_POWER`、`APP_DSO`、`APP_AWG`、`APP_DMM`、`APP_PD`、`APP_CAL` |

## 四、目录：API 一览

| 符号 | 位置（声明） | 实现在 | 作用 |
|---|---|---|---|
| `WakeUp(void)` | `UserTask.h:54` | `SensorTask.c:155` | 重新开始休眠计时；睡眠中则恢复亮度 |
| `Sensor_ResetIdleTimer(void)` | `UserTask.h:55` | `SensorTask.c:151` | 只复位计时 |
| `StartBeezer(uint16_t time_ms)` | `UserTask.h:121` | `IndevDetectTask.c:75` | 投 `time_ms` 到 `BeezerQueue`（0 = 用设置里的时长） |
| `Suspend_IndevDetectTask(void)` | `UserTask.h:123` | `IndevDetectTask.c:81` | 复位按键/编码器状态并停扫（**不挂线程**，见陷阱） |
| `Resume_IndevDetectTask(void)` | `UserTask.h:124` | `IndevDetectTask.c:87` | 恢复扫描 |
| `Start_GuiTask(void*)` | `UserTask.h:127` | `Gui/gui_task.c` | 任务入口（已在 `freertos.c` 创建） |
| `Suspend_GuiTask(void)` | `UserTask.h:128` | `Gui/gui_task.c` | 挂起 GUI |
| `Resume_GuiTask(void)` | `UserTask.h:129` | `Gui/gui_task.c` | 恢复 GUI |
| `Suspend_DpsCoreTask(void)` | `UserTask.h:134` | `APP/DpsCoreTask.c` | 关输出并挂起 DPS |
| `Resume_DpsCoreTask(void)` | `UserTask.h:135` | `APP/DpsCoreTask.c` | 恢复 DPS |
| `Suspend_CalibrateTask(void)` | `UserTask.h:139` | `APP/CalibrateTask.c:203` | 见 [CalibrateTask](CalibrateTask.md) |
| `Resume_CalibrateTask(void)` | `UserTask.h:140` | `APP/CalibrateTask.c:209` | 同上 |
| `Calibrate_ReturnToMain(void)` | `UserTask.h:143` | `APP/CalibrateTask.c:193` | 校准子模块返回主界面 |
| `Suspend_AwgTask(void)` | `UserTask.h:146` | `APP/AwgTask.c` | 停波形输出并挂起 |
| `Resume_AwgTask(void)` | `UserTask.h:147` | `APP/AwgTask.c` | 恢复 AWG |
| `Start_PdTask(void*)` | `UserTask.h:151` | `APP/PdTask.c` | PD 任务入口 |
| `Suspend_PdTask(void)` | `UserTask.h:152` | `APP/PdTask.c` | 挂起 PD |
| `Resume_PdTask(void)` | `UserTask.h:153` | `APP/PdTask.c` | 恢复 PD |
| `Resume_DmmTask(void)` | `UserTask.h:156` | `APP/DmmCoreTask.c` | 恢复 DMM |
| `Suspend_DmmTask(void)` | `UserTask.h:157` | `APP/DmmCoreTask.c` | 挂起 DMM |
| `Suspend_DsoCoreTask(void)` | `UserTask.h:160` | `APP/DsoTask/DsoCoreTask.c` | 挂起 DSO |
| `Resume_DsoCoreTask(void)` | `UserTask.h:161` | `APP/DsoTask/DsoCoreTask.c` | 恢复 DSO |

## 五、目录：它引出的全局变量

| 变量 | 类型 | extern 位置 | 定义位置 | 写入者 | 说明 |
|---|---|---|---|---|---|
| `hadc1` / `hdma_adc1` | `ADC_HandleTypeDef` / `DMA_HandleTypeDef` | `UserTask.h:32`–`33` | `Core/Src/adc.c` / `dma.c` | CubeMX | ADC1 同步采样 |
| `Sys_Version` | `char[30]` | `UserTask.h:38` | `Core/Src/main.c:45` | 启动初始化 | 版本串 |
| `hmcp4725_DC` / `hmcp4725_OSC` | `MCP4725_HandleTypeDef` | `UserTask.h:41`–`42` | `InitTask.c:46`–`47` | InitTask | 两路 DAC |
| `Input_Voltage` / `Input_Current` / `Input_Power` | `volatile float` | `UserTask.h:45`–`47` | `SensorTask.c:43`–`45` | SensorTask | 输入电参量 |
| `DCDC_Temperature` | `volatile float` | `UserTask.h:49` | `SensorTask.c:41` | SensorTask | DCDC 温度 |
| `Fan_Duty_Cycle` | `volatile uint8_t` | `UserTask.h:51` | `SensorTask.c:47` | SensorTask | 风扇占空比 |
| `IsSleeping` | `volatile bool` | `UserTask.h:53` | `SensorTask.c:49` | SensorTask **与** `gui_settings.c:214` | 休眠标志（多写者） |
| `DrawData_Done_SemHandle` | `osSemaphoreId_t` | `UserTask.h:104` | `LcdFlushTask.c:34` | LcdFlushTask | `DRAW_DATA` 完成信号（不在 os_handles.h 里） |
| `RunningApp` | `AppListType` | `UserTask.h:118` | `PageSelectTask.c` | PageSelectTask | 当前运行的 APP |
| `PowerMode` | `volatile bool` | `UserTask.h:132` | `DpsCoreTask.c` | DpsCoreTask | DPS 输出开关状态 |

## 四、依赖关系

- 依赖：`font.h`、`images.h`（`FontInfo`/`ImageInfo`）、`MCP4725.h`、`stm32f4xx_hal.h`、`cmsis_os2.h`、`Keys.h`（`KeyEventMsg_t`、`KEY_*`）。
- 被依赖：`Task/` 全目录、`Manager/UserDefineManage.c`、`freertos.c`。

## 五、约束与陷阱

- **`APP_CAL` 必须永远是 `AppListType` 的最后一项**（`UserTask.h:115` 注释）：`PageSelectTask.c:53` 用 `TargetApp > APP_CAL` 做越界校验。在它后面加 APP 会导致新 APP 永远切不过去。
- `APP_NONE` 必须是 0：`PageSelectTask` 用 `<= APP_NONE` 判定"空/非法"（`PageSelectTask.c:53`）。
- **`GFX_DrawCommand_t` 是刻意压缩过的结构**（`UserTask.h:72` 注释"这里扣扣索索省点内存"）：坐标打包成 32 位、`param1/param2` 复用到 6 种图元。加字段前先算 16 块静态池的总开销（`lcd_draw_api.c:15`）。`param1/param2` 的语义**随 `flush_type` 变化**，没有类型保护。
- `LcdFlushType` 的顺序是协议的一部分：`lcd_draw_api.c` 里 `lcd_draw_send_cmd` 直接传枚举值，`LcdFlushTask.c:59` 的 `switch` 按值分派，两端必须同步改。
- **`Suspend_IndevDetectTask` / `Resume_IndevDetectTask` 并不挂起线程**（`IndevDetectTask.c:81`–`90`）：只是重置按键状态并翻转 `IsIndevDetectTaskRunnin` 标志，任务本身仍在 10 ms 轮询。名字有误导性。
- 所有 `Suspend_*`/`Resume_*` 内部都会调用 RTOS API，**不能在中断上下文调用**。
- `IsSleeping` 有两个写者（SensorTask 与 `gui_settings.c:214`），且后者不恢复亮度。
- `Input_*` / `DCDC_Temperature` 是 `volatile` 但**没有快照机制**：读 `Input_Voltage` 与 `Input_Current` 再相乘得到的功率，可能与 `Input_Power` 不一致（跨过一次 125 ms 更新）。

## 六、待确认

- `Start_GuiTask` / `Start_PdTask` 在这里声明，但它们对应的任务已经在 `freertos.c` 里静态创建并启动；这两个 `Start_*` 是否还有其它调用者（例如重新创建任务的路径）在本次通读范围内未找到。
- `refresh_msg_t.msg_mem` / `cmd_mem` 两个字段在改为静态池之后是否还被 `LcdDraw_ReleaseMsg` 使用，需要看 `lcd_draw_api.c:52` 的实现——目前释放逻辑按 `offsetof` 反推块地址，并不读这两个指针。
