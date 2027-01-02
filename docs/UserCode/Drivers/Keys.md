# Keys（Indev_Drivers/Keys.c / Keys.h）

> 组件文档 | 代码行数：149 | 最后核对：`bd51f29`

## 一、总作用

5 个实体按键（MODE/UP/DOWN/SET/PWR）的**扫描与事件产生**：每 10ms 读一次 GPIO，做消抖，用状态机判定单击/长按/长按连发，
把 `KeyEventMsg_t` 值拷贝投递进 `KeyEventQueue`。
**KeyEventQueue 的分发不在本组件**：本驱动只负责"产生事件"，消费与语义解释由 GUI 与各 APP 各自完成（见第五节）。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `KEY_NUM` = 5 | 宏 | `Keys.h:4` | 实体按键数量（**不含编码器按键**） |
| `IndevTypeDef` | 枚举 | `Keys.h:8-15` | `KEY_MODE=0, KEY_UP, KEY_DOWN, KEY_SET, KEY_PWR, KEY_ENCODER`；**顺序即数组下标**，`KEY_ENCODER` 必须留在最后（`Key_Scan` 只扫前 5 个） |
| `IndevEventTypeDef` | 枚举 | `Keys.h:18-27` | `KEY_EVENT_NONE/CLICK/LONG_PRESS/LONG_HOLD/ENCODER_EVENT_LEFT/RIGHT/PRESS_LEFT/PRESS_RIGHT` |
| `KeyStateTypeDef` | 枚举 | `Keys.h:30-35` | `KEY_STATE_IDLE/DEBOUNCE_PRESS/PRESSED/LONG_HOLD` |
| `KeyStruct_t` | 结构体 | `Keys.h:38-44` | 每个键的状态机上下文（`state/level/last_level/press_cnt/long_hold_cnt`） |
| `KeyEventMsg_t` | 结构体 | `Keys.h:46-49` | 队列消息：`key`(IndevTypeDef) + `event`(IndevEventTypeDef)，共 8 字节 |
| `DEBOUNCE_CYCLES`=2 / `CLICK_MAX_CYCLES`=30 / `LONG_PRESS_CYCLES`=100 / `LONG_HOLD_INTERVAL`=20 | 宏 | `Keys.h:52-55` | 扫描周期数：20ms 消抖 / 300ms / 1s 长按 / 200ms 连发 |
| `keys[KEY_NUM]` | 全局变量 | `Keys.h:62`（定义 `Keys.c:7`） | 5 个按键的状态机上下文，全局可见 |
| `Key_Init(void)` | 函数 | `Keys.h:58` | 配置上拉输入并清零状态 |
| `Key_Scan(void)` | 函数 | `Keys.h:59` | 10ms 调用一次，扫描全部按键 |
| `Key_Reset(void)` | 函数 | `Keys.h:60` | 等价于 `Key_Init()` |
| `Key_AnyPressed(void)` | 函数 | `Keys.h:61` | 直接读 5 个键的原始电平（不消抖、不产生事件、不入队），任意一个按下返回 1；供 InitTask 错误页与初始化期使用 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static Key_ReadLevel(IndevTypeDef key)` | `Keys.c:10` | 按 key 映射引脚并返回 1=按下：MODE=PB12、UP=PB13、DOWN=PB14、SET=PB15、PWR=PE4（低电平有效）；其它（含 `KEY_ENCODER`）返回 0 |
| `Key_Init(void)` | `Keys.c:31` | 把 PB12~PB15、PE4 强制重新配置为 `GPIO_MODE_INPUT + GPIO_PULLUP`（覆盖 CubeMX 的 `GPIO_NOPULL`），并清零 `keys[]` |
| `Key_AnyPressed(void)` | `Keys.c:21` | 依次 `Key_ReadLevel((IndevTypeDef)i)`（i < KEY_NUM），命中即返回 1。不消抖、不写 keys[]、不产生事件，只给需要「现在有没有人按键」的场合用 |
| `Key_Scan(void)` | `Keys.c:54` | 对 5 个键逐个：电平与 `last_level` 相同则 `press_cnt++`（按下）或清零（释放）；`press_cnt>=DEBOUNCE_CYCLES` 后进入状态机——IDLE→PRESSED 时清零计数重新数，到 `LONG_PRESS_CYCLES` 发 `KEY_EVENT_LONG_PRESS`，之后每 `LONG_HOLD_INTERVAL` 发 `KEY_EVENT_LONG_HOLD`；释放时若仍在 PRESSED 且未到长按阈值则发 `KEY_EVENT_CLICK`。**每次入队后都调用 `WakeUp()`** |
| `Key_Reset(void)` | `Keys.c:147` | 直接 `Key_Init()` |

## 四、依赖关系

- 依赖：GPIO（PB12~PB15、PE4）、`KeyEventQueueHandle`（深度 8，`Core/Src/freertos.c:321`）、`WakeUp()`（SensorTask，重置休眠计时）
- 被依赖：`UserCode/Task/IndevDetectTask.c:35/67/82/88`（初始化、10ms 扫描、挂起/恢复）；事件消费方见下表

## 五、约束与陷阱

- **分工：Keys/Encoder 只产生事件，Task/IndevDetectTask.c 负责扫描节拍与蜂鸣器，真正的"分发"在各消费方**
  - `UserCode/Task/IndevDetectTask.c:32` `Start_IndevDetectTask`：每 `osDelay(10)` 循环一次，在 `IsIndevDetectTaskRunnin==true` 时依次调 `Encoder_Scan()` 与 `Key_Scan()`（`:65-68`），同时处理 `BeezerQueue` 的蜂鸣请求；`Suspend_IndevDetectTask`/`Resume_IndevDetectTask`（`:81/87`）只改这个开关并 `Key_Init`+`Encoder_Init`。
  - 事件消费方（各自定义按键语义）：`UserCode/Gui/gui_task.c:79`（GUI 导航）、用户侧 `UserCode/Task/APP/DpsCoreTask.c:1409/1448`、`DsoTask/DsoCoreTask.c:423`、`AwgTask.c:1157`、`DmmCoreTask.c:172`、`PdTask.c:653`、`CalibrateTask.c:175`；`gui_task.c:101` 在切页时把队列中残留事件全部丢弃。
  - 结论：**没有"统一按键分发器"**。新增一个按键语义只需在对应消费方里加 case，不要改 Keys.c。
- **`KEY_NUM`/`IndevTypeDef` 顺序耦合**：`Key_Scan` 以 `for (i=0; i<KEY_NUM; i++)` + `Key_ReadLevel((IndevTypeDef)i)` 遍历（`Keys.c:46-49`），`keys[]` 也是同一顺序。**新增实体按键必须加在 `KEY_ENCODER` 之前**，并把 `KEY_NUM` 同步 +1，否则编码器键会被当成实体键扫描（`Key_ReadLevel` 返回 0，无害但误导），或数组越界。
- **必须在 10ms 节拍调用 `Key_Scan`**：所有阈值单位都是"扫描周期"（`Keys.h:51-55`）；`CLICK_MAX_CYCLES=30` 定义了但**代码未使用**，单击判定只要求"`press_cnt < LONG_PRESS_CYCLES`"（`Keys.c:119-120`），即 20ms~1s 之间的释放都算单击。
- **按下时的内部上拉是刻意的**：`Key_Init` 把 CubeMX 的 `GPIO_NOPULL` 改成 `GPIO_PULLUP`（`Keys.c:23-26`），原因是"PB14 下键 / PB15 SET 外部上拉偏弱时互相串扰，按下键触发 SET"，与 bootloader 保持一致。**改回外部上拉会复现该 bug**。
- **`Key_Init` 会覆盖 CubeMX 配置**：每次挂起/恢复都重新 `HAL_GPIO_Init`，若将来给这些脚加了中断或复用功能，会被这里重置。
- **事件不等待队列空间**：`osMessageQueuePut(...,0,0)` 超时 0，队列满（深度 8）时事件被丢弃；长按连发每 200ms 一条，正常消费不会溢出，但消费者卡住时会被静默丢掉。
- **`WakeUp()` 在每一次事件入队后调用**（包括长按连发），会重置休眠计时并可能点亮屏幕；需注意长按时设备不会进入睡眠。
- **PWR 键（PE4）在上述代码中没有关机动作**：`Key_Scan` 只产生事件，实际电源管理在消费方（`gui_task`/SensorTask），改按键行为要去那里。

- **`Key_AnyPressed` 绕过状态机**（`Keys.c:21`）：读的是 GPIO 瞬时电平，没有 `DEBOUNCE_CYCLES` 消抖、也不消费 `KeyEventQueue`。只能在 `Key_Scan` 跑不起来的场合用（`InitTask` 的致命错误页），正常业务请继续用事件队列；同时按下多个键只返回 1，不区分是哪个键。
## 六、待确认

- `CLICK_MAX_CYCLES`（`Keys.h:53`）与注释"<300ms 算单击"在 `Key_Scan` 中并未使用，可能是历史遗留。
- `KEY_STATE_DEBOUNCE_PRESS`（`Keys.h:32`）定义了但状态机从不进入该状态（消抖由 `press_cnt` 计数完成）。
- `KeyStruct_t.press_cnt` 注释写"扫描周期:10ms/单位"，与 `IndevDetectTask` 的 `osDelay(10)` 一致。
