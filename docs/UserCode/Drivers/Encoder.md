# Encoder（Indev_Drivers/Encoder.c / Encoder.h）

> 组件文档 | 代码行数：249 | 最后核对：`bd51f29`

## 一、总作用

旋转编码器输入驱动：**硬件用 TIM4 正交解码**（`TIM_ENCODERMODE_TI12`，PD12/PD13），软件把计数差换算成"格数"、
处理正反转抖动死区，并把旋转事件与编码器按键（PC6）的状态机结果统一投递到 `KeyEventQueue`。
它只是"生产者"，事件的分发由各 APP/GUI 自己从队列取（见 [Keys](Keys.md) 第五节分工说明）。
`Encoder_Scan()` 由 `Start_IndevDetectTask`（`UserCode/Task/IndevDetectTask.c:66`）每 10ms 调用一次。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Encoder_Init(void)` | 函数 | `Encoder.h:15` | 启动 TIM4 编码器模式并复位状态 |
| `Encoder_Scan(void)` | 函数 | `Encoder.h:17` | 10ms 周期扫描：先取旋转差量，再跑按键状态机，最后把旋转事件入队 |
| `get_encoder_data(int32_t *diff, bool *pressed)` | 函数 | `Encoder.h:11` | 取"格数"差量与按键稳定电平，供外部轮询 |
| `reset_encoder_state(void)` | 函数 | `Encoder.h:14` | 清零计数、累加量与按键状态机（不启动定时器） |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static get_encoder_delta(void)` | `Encoder.c:48` | 读 `__HAL_TIM_GET_COUNTER(&htim4)` 与 `last_cnt` 求差，按 65536 回绕修正（`delta > 32767` 减 65536，`< -32767` 加 65536） |
| `static is_encoder_button_pressed(void)` | `Encoder.c:60` | `GPIOC/GPIO_PIN_6` 低电平即按下 |
| `static EncoderButton_Scan(void)` | `Encoder.c:69` | 编码器按键状态机 `BTN_IDLE/DEBOUNCE/PRESSED/LONG_HOLD`：`DEBOUNCE_CYCLES`(=2) 稳定后进入 PRESSED；按住 `LONG_PRESS_CYCLES`(=100，≈1s) 发 `KEY_EVENT_LONG_PRESS`；继续按住每 `LONG_HOLD_INTERVAL`(=20，≈200ms) 发 `KEY_EVENT_LONG_HOLD`；释放时若未到长按阈值发 `KEY_EVENT_CLICK`。**本次按下期间若旋转过（`rotated_while_down`），三种按键事件全部抑制** |
| `get_encoder_data(int32_t *diff, bool *pressed)` | `Encoder.c:149` | 累计脉冲；检测到正负翻转且 `|累计|<6` 时清零（抖动抑制）；`|累计| < DEADZONE(3)` 输出 0，否则输出 `累计/4`（4 脉冲 = 1 格）并保留余数；`pressed` 输出按键稳定电平 `enc_btn.level` |
| `reset_encoder_state(void)` | `Encoder.c:183` | 清 `last_cnt/accumulated_pulses/last_sign`、`__HAL_TIM_SET_COUNTER(&htim4,0)`、复位 `enc_btn` 全部字段 |
| `Encoder_Init(void)` | `Encoder.c:199` | `HAL_TIM_Encoder_Start(&htim4, TIM_CHANNEL_ALL)` + `reset_encoder_state()`；`InitTask.c:150`、`Suspend_IndevDetectTask`/`Resume_IndevDetectTask`（`IndevDetectTask.c:83/89`）都会调用 |
| `Encoder_Scan(void)` | `Encoder.c:204` | `get_encoder_data(&diff,NULL)` → `EncoderButton_Scan()` → 若 `diff!=0`：按按下/未按下分别投递 `ENCODER_EVENT_PRESS_LEFT/RIGHT` 或 `ENCODER_EVENT_LEFT/RIGHT`（`msg.key=KEY_ENCODER`）到 `KeyEventQueueHandle`，并调用 `WakeUp()` 重置休眠计时 |

## 四、依赖关系

- 依赖：TIM4 正交解码（`Core/Src/tim.c:168-191`，Period=65535、`TIM_ICPSC_DIV2`、`IC1/IC2Filter=3`）、PC6 按键、`KeyEventQueueHandle`（深度 8，`Core/Src/freertos.c:321`）、`WakeUp()`（SensorTask）
- 被依赖：`UserCode/Task/IndevDetectTask.c:36/66/83/89`（`Start_IndevDetectTask` 与挂起/恢复）；事件消费方为 GUI/各 APP

## 五、约束与陷阱

- **只投递事件，不做分发**：`Encoder_Scan` 只往 `KeyEventQueue` 放 `KeyEventMsg_t`（8 字节值拷贝），**谁消费谁决定语义**——GUI 在 `gui_task.c:79` 取、各 APP 在自己的循环里取（`DpsCoreTask.c:1409/1448`、`DsoCoreTask.c:423`、`AwgTask.c:1157`、`DmmCoreTask.c:172`、`PdTask.c:653`、`CalibrateTask.c:175`）。队列深度 8，消费者不快会丢事件（`osMessageQueuePut(...,0,0)` 不等待）。
- **4 个脉冲 = 1 格，另有死区 3**：`get_encoder_data` 的 `DEADZONE=3`、除数 `4`（`Encoder.c:165/171`），TIM4 又配置了 `IC1/IC2Prescaler=DIV2`（`Core/src/tim.c` 内），实际"转一格"对应的物理棘轮数与机械编码器规格相关，**改除数前先用 `get_encoder_data` 实测**。
- **必须在 10ms 节拍调用**：`DEBOUNCE_CYCLES/LONG_PRESS_CYCLES/LONG_HOLD_INTERVAL` 的单位都是"扫描周期"（`Keys.h:51-55`），由 `IndevDetectTask` 的 `osDelay(10)` 保证；改变扫描周期会直接改变长按时长。
- **旋转期间抑制长按/单击**：`rotated_while_down` 一旦置位，本次按下期间的 CLICK/LONG_PRESS/LONG_HOLD 全部不发（`Encoder.c:103/117/129`），目的是"边转边按"只被当作调节而不是确认。**这是交互层面的硬约定**，各 APP 的"按一下确认"逻辑依赖它。
- **任务运行开关**：只有 `IsIndevDetectTaskRunnin==true` 时才扫描（`IndevDetectTask.c:65`）；`Suspend_IndevDetectTask` 会调用 `Encoder_Init` 重新启动 TIM4。
- **PC6 未在 `Key_Init` 中配置**：`Key_Init` 只处理 PB12~PB15 与 PE4（`Keys.c:30-33`），编码器按键的上拉/下拉依赖 CubeMX 生成的 GPIO 初始化，改硬件时需确认 PC6 的 `Pull` 设置。
- **TIM4 计数器无捕获中断**：完全轮询 `__HAL_TIM_GET_COUNTER`，高速旋转时两次扫描之间可能溢出 65536，代码按 16 位回绕修正，但单次超过 32767 个脉冲的判断会失效（实际转速远达不到）。

## 六、待确认

- `Encoder.c:104` 注释"保持兼容，或改成 BTN_ENCODER"，说明 `key` 字段用 `KEY_ENCODER` 是兼容性选择。
- `get_encoder_data` 的返回值语义是"有变化或按键按下"，但 `Encoder_Scan` 只用了 `diff`，返回值实际未使用。
- `reset_encoder_state` 只清计数不清 TIM4 的 CNT 以外寄存器，`Encoder_Init` 重复调用是幂等的。
