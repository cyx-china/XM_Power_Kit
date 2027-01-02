# IndevDetectTask（IndevDetectTask.c）

> 组件文档 | 代码行数：96 | 最后核对：`bd51f29`

## 一、总作用

它是整机唯一的输入扫描 + 蜂鸣器服务任务：每 10ms 扫一遍旋转编码器与 5 个按键，把按键事件投进
`KeyEventQueueHandle` 供"当前运行的 APP（含 GUI）"消费；同轮里从 `BeezerQueueHandle` 取出蜂鸣时长并驱动
TIM9_CH1 的 PWM。
扫描并不是常开的：由 `IsIndevDetectTaskRunnin` 标志控制，GUI 与每个 APP 在各自的 Resume 里打开、
Suspend 里关闭，保证同一时刻只有一个消费者。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_IndevDetectTask` | 函数 | `IndevDetectTask.c:32` | 任务入口；`freertos.c:355` 创建，栈 128×4B，`osPriorityNormal4` |
| `StartBeezer` | 函数 | `UserTask.h:129`，定义 `IndevDetectTask.c:75` | 请求蜂鸣；`time_ms=0` 表示用 `UserParam.Beezer_Time`，否则按传入值 |
| `Suspend_IndevDetectTask` | 函数 | `UserTask.h:131`，定义 `IndevDetectTask.c:81` | 关扫描并复位按键/编码器状态 |
| `Resume_IndevDetectTask` | 函数 | `UserTask.h:132`，定义 `IndevDetectTask.c:87` | 开扫描并复位按键/编码器状态 |
| `IsIndevDetectTaskRunnin` | `bool`（**非 static**） | `IndevDetectTask.c:29` | 扫描总开关；头文件未声明，跨文件不可见 |
| `KeyEventQueueHandle` | 队列句柄 | `os_handles.h:56` | 深度 **8**（`freertos.c:321`），元素 `KeyEventMsg_t`（2 字节） |
| `BeezerQueueHandle` | 队列句柄 | `os_handles.h:57` | 深度 **8**（`freertos.c:324`），元素 `uint16_t` |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_IndevDetectTask(void *argument)` | `IndevDetectTask.c:32` | `Key_Init()` + `reset_encoder_state()` 后进入 10ms 周期循环，见 3.1 |
| `StartBeezer(uint16_t time_ms)` | `IndevDetectTask.c:75` | `osMessageQueuePut(BeezerQueueHandle, &time_ms, 0, 0)`，**不等待**；队列满时直接丢弃 |
| `Suspend_IndevDetectTask(void)` | `IndevDetectTask.c:81` | `Key_Init()` + `Encoder_Init()` 复位硬件状态，`IsIndevDetectTaskRunnin = false` |
| `Resume_IndevDetectTask(void)` | `IndevDetectTask.c:87` | 同上两步复位，`IsIndevDetectTaskRunnin = true` |

### 3.1 每轮循环做的事（`IndevDetectTask.c:44-70`）

1. **蜂鸣器请求**：`osMessageQueueGet(BeezerQueueHandle,…,0)` 成功时——
   - `UserParam.Beezer_Volume == 0`：丢弃请求，停 PWM（`IndevDetectTask.c:45-48`）。
   - 否则 `BeezerRemainTicks = Beezer_Time + 1`，若入参非 0 则 `BeezerTime/10 + 1`，`HAL_TIM_PWM_Start(htim9, CH1)`。
2. **蜂鸣器倒计时**：每轮 `BeezerRemainTicks--`，到 0 停 PWM（`IndevDetectTask.c:57-63`）。因为下发时多加 1，
   实际发声时长 = 请求值 + 一轮（约 10ms）。
3. **输入扫描**（`IndevDetectTask.c:65-68`）：`IsIndevDetectTaskRunnin == true` 时调 `Encoder_Scan()` 再调 `Key_Scan()`。
4. `osDelay(10)`。

### 3.2 与 GUI 的联动点

| 联动点 | 位置 | 说明 |
|---|---|---|
| 事件投递 | `Keys.c:91,108,124`、`Encoder.c:106,120,132,227` | 两条扫描路径都把 `KeyEventMsg_t` 投进 `KeyEventQueueHandle`；GUI 是它的消费者之一 |
| 唤醒设备 | `Keys.c` 各事件后、`Encoder.c` 旋转事件后 | 每次真实事件都调 `WakeUp()` 复位休眠计时并恢复亮度，所以"休眠中随便按一下"就能点亮 |
| 按键音 | `gui_task.c:82` | GuiTask 收到有效 GUI 事件后 `StartBeezer(0)`，音量和时长来自设置页 |
| 音量为 0 | `IndevDetectTask.c:45` | 设置页把音量为 0 时 `HAL_TIM_PWM_Stop` 静音；此处再兜一次底，防止 CCR 按 `(0-1)/2` 变成 32767 让三极管常通发热 |
| 扫描开关 | `gui_task.c:73,93,105`、各 APP 的 Suspend/Resume | GUI 上电、恢复时开扫描；切到 APP 时关闭 |

## 四、依赖关系

- 依赖：`Keys`（`Key_Init`/`Key_Scan`）、`Encoder`（`Encoder_Init`/`Encoder_Scan`/`reset_encoder_state`）、
  `tim.h`（`htim9` 蜂鸣器 PWM）、`UserDefineManage`（`UserParam.Beezer_Volume/Beezer_Time`）、`os_handles.h`
- 被依赖：[GuiTask](GuiTask.md)（`StartBeezer` 按键音、`Resume/Suspend_IndevDetectTask`）、
  [gui_settings](../Gui/gui_settings.md)（试听音量、改蜂鸣时长）、全部 APP 的 Suspend/Resume

## 五、约束与陷阱

- **音量为 0 不能走 PWM 占空比计算**：`(volume-1)/2` 在 `uint16_t` 下 0-1 溢出成 65535，除 2 得 32767，
  会导致 TIM9 输出常高、三极管常通发热（`IndevDetectTask.c:46`、`InitTask.c:212`、`gui_settings.c:234-239`
  三处都做了同样防护）。任何新增的"设置音量"代码都必须复制这个判断。
- **`KeyEventQueueHandle` 深度只有 8**（`freertos.c:321`），`Put` 超时为 0：快速连击或长按连发时会静默丢弃事件。
  不要靠"多投几条"来保证手势识别。
- **`Key_Init()` 会被反复调用且包含了按键 GPIO 初始化**（`Suspend_/Resume_` 都调），它是纯状态复位，不是外设重配。
- 本任务优先级 `osPriorityNormal4` **高于** GUI 的 `osPriorityNormal`：扫描 + 队列写入不会被 GUI 阻塞；
  但若 GUI 侧处理慢，队列会先满后丢。
- 本任务不在 ISR 中运行，但 `StartBeezer` 内部用的是非阻塞 `Put`，任务上下文都可以调。
- `IsIndevDetectTaskRunnin` 未在头文件声明、也未加 `volatile`，只在任务与 `Suspend/Resume` 两处写，
  读只发生在任务循环内；跨核/中断访问它都是错误用法。

## 六、待确认

- 注释 `IndevDetectTask.c:5` 说"仅由非 LVGL 应用启用"，但现在 GUI 也是自研框架、同样依赖本任务；注释过期。
- 蜂鸣计时用的是"轮数"而不是系统节拍，`osDelay(10)` 的实际周期略大于 10ms（含扫描开销），
  所以 `Beezer_Time` 的实际毫秒数会偏长，在高负载下更明显。
