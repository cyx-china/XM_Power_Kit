# PID（PID.c / PID.h）

> 组件文档 | 代码行数：310 | 最后核对：`bd51f29`

## 一、总作用

它是数控电源的控制内核：在 1ms 周期的 PID 任务里比较「实测值 vs 目标值」，算出 MCP4725 的 12 位 DAC 码值。
CV（恒压）时它不做闭环，只在目标电压对应的基准 DAC 上 ±1 逐级微调；CC（恒流）时它跑增量式 PID 调节 DAC。
CC 模式下 DAC 被硬性钳在「目标电压对应的 DAC」之上，避免卸负载时电压飙升——这是硬件负相关的唯一兜底。
它同时持有 `Target_Voltage` / `Target_Current` 两个全局目标值和 `pid_dac_force_write` 缓存失效标志，由 [DpsCoreTask](../Task/DpsCoreTask.md) 的 UI 与快速设置写、由 `Start_PIDTask` 读。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `MAX_OUTPUT_VOLTAGE` | 宏 `36.0f` | `PID.h:6` | 目标电压上限（V），`SetTargetVoltage`/`voltage_to_dac`/编辑页共用 |
| `MIN_OUTPUT_VOLTAGE` | 宏 `1.0f` | `PID.h:7` | 目标电压下限（V），**不随硬件 0V 最小输出变化** |
| `MAX_OUTPUT_CURRENT` | 宏 `10.0f` | `PID.h:9` | 目标电流上限（A），同时是 CC 进入阈值的上限 |
| `MIN_OUTPUT_CURRENT` | 宏 `0.1f` | `PID.h:10` | 目标电流下限（A），同时是 CC 退出阈值的下限 |
| `CV_VOLTAGE_TOLERANCE` | 宏 `0.01f` | `PID.h:12` | CV 微调死区（V）：误差小于它就不动 DAC |
| `CV_MAX_ADJUST_ERROR` | 宏 `0.15f` | `PID.h:13` | CV 误差超过它就放弃微调、DAC 直接回基准 |
| `CV_ADJUST_INTERVAL` | 宏 `0` | `PID.h:14` | CV 微调限速「中断次数」，现取值 0（等于每次都调） |
| `PID` | 结构体 | `PID.h:16` | 控制环状态：`mode`/`hysteresis_A`/`hysteresis_V`/`integral_max`/`integral_min`/`result`/`current_dac`/`prev_error`/`prev_prev_error` |
| `pid_controller` | 全局变量 | `PID.c:98` | 唯一控制环实例；`current_dac` 是**跨调用记忆的 DAC 状态**，PID 任务读回它写 I2C |
| `Target_Voltage` | 全局 `volatile float`（初值 5.0f） | `PID.h:30` | 目标电压（V）。写者：`SetTargetVoltage`、`digit_page_handler`（DpsCoreTask.c:1273/1284 先直接写变量，再调 `SetTargetVoltage`） |
| `Target_Current` | 全局 `volatile float`（初值 2.0f） | `PID.h:31` | 目标电流（A）。写者：`SetTargetCurrent`、`digit_page_handler` |
| `pid_dac_force_write` | 全局 `volatile uint8_t`（初值 1） | `PID.h:35` | DAC 缓存失效标志；置 1 时 PID 任务无条件写一次 MCP4725 |
| `cc_extend_mode` | 全局 `bool` | `PID.c:18` | CC 下电流调整方向：`true`=设定值在减小（要抬高输出电流），`false`=设定值在增大。注意注释写的是"0表减小"但代码是 `true` 表减小，见第五节 |
| `PID_Init` | 函数 | `PID.h:40` | 复位控制环参数与计数器（`Resume_DpsCoreTask` 调用） |
| `PID_ResetOutput` | 函数 | `PID.h:41` | 复位控制环并把 DAC 置于目标电压位置、`PowerMode=false` |
| `PID_Calculate` | 函数 | `PID.h:42` | 1ms 周期调用：处理 OVP 软回退、CV/CC 切换、返回目标 DAC 码值 |
| `SetTargetVoltage` | 函数 | `PID.h:44` | 限幅并写入 `Target_Voltage`，CV 下同步重置基准 DAC；**内含 `osDelay(20)`** |
| `SetTargetCurrent` | 函数 | `PID.h:45` | 写入 `Target_Current`，并根据变化方向设置 `cc_extend_mode` |
| `PID_InvalidateDacCache` | 函数 | `PID.h:36` | 置 `pid_dac_force_write = 1`，强制下一次写 I2C |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t voltage_to_dac(float voltage)` | `PID.c:29` | 目标电压 → DAC 码值：先把电压钳到 1.0~36.0V，再算 `lroundf(DPS_Voltage_DAC_Coefficient * V + DPS_Voltage_DAC_Constant)`，最后钳到 0~4095。系数默认 **-102.09**、常数 **4072.2**，即 36V→约 397V 码、1V→约 3970 码。所有"由电压反推 DAC"的地方都走这里 |
| `static uint16_t cc_dac_floor(void)` | `PID.c:45` | 返回 `voltage_to_dac(Target_Voltage)`。CC 模式下 DAC 不得低于此值——因为 DAC↑ = 电压↓，低于它等于把输出设定值抬到目标之上（卸负载时电压飙到 30V+ 的根因） |
| `static float ovp_margin(void)` | `PID.c:55` | 返回 `max(Target_Voltage * 0.05f, 0.2f)`：控制层软回退余量。低压档 0.2V、高压档 5% |
| `void PID_ResetOutput(void)` | `PID.c:64` | `mode=0`、`current_dac=voltage_to_dac(Target_Voltage)`、清误差/三计数器、`PowerMode=false`、`PID_InvalidateDacCache()`。开输出前必须先调用 |
| `void SetTargetVoltage(float Voltage)` | `PID.c:77` | 把电压钳到 [1.0, 36.0] 后写 `Target_Voltage`；**仅 CV 模式**下同步把 `current_dac` 重置为基准 DAC 并清 `cv_adjust_cnt`/`cv_adjust_timer`；结尾固定 `osDelay(20)`（在 PID 任务里 20ms 不控 DAC，不要放进中断或高频循环） |
| `void SetTargetCurrent(float Current)` | `PID.c:91` | 与 `Target_Current_Prev` 比较决定 `cc_extend_mode`（新值更小 → `true`），记录新值并写 `Target_Current`。**不做限幅**，也不重置 CC 误差历史 |
| `void PID_InvalidateDacCache(void)` | `PID.c:107` | `pid_dac_force_write = 1`。外部（校准、复位）直接改写过 DAC 后必须调用 |
| `void PID_Init(void)` | `PID.c:111` | 置 cache 失效、`mode=0`、死区 0.05A/0.05V、增量限幅 ±200、`current_dac=voltage_to_dac(5.0f)`、清误差与计数器 |
| `uint16_t PID_Calculate(float measured_current, float measured_voltage)` | `PID.c:129` | 主控制环，1ms 一次。顺序：①`dac_floor` 快照 → ②过压软回退 → ③CV↔CC 状态机 → ④CV 分层微调或 CC 增量 PID → ⑤写回 `pid_controller.current_dac` 并返回。副作用：写 `PowerMode`、`prev_error`/`prev_prev_error`/`result` 及三个静态计数器 |

### CV 分支（`PID.c:194` ~ `PID.c:233`）

`current_dac` 是 `uint16_t`，必须转成有符号的 `dac_temp` 再减，否则 0 处会回绕成 65535（`PID.c:195` 有显式注释）。按误差分三层：

| 误差区间 | 动作 |
|---|---|
| `|error| > 0.15V` | 判为环路跟不上：`dac_temp = voltage_to_dac(Target_Voltage)` 直接回基准，两个计数器清零 |
| `0.01V < |error| <= 0.15V` | `cv_adjust_cnt++`；累计到 **2** 才动作一次，再累加 `cv_adjust_timer`，到 `CV_ADJUST_INTERVAL`（=0）后执行 ±1 码微调；动作后两个计数器都清零。所以最短两次 PID 周期（2ms）才走 1 个 DAC 码 |
| `|error| <= 0.01V` | 不动，清所有计数器 |

微调方向直接体现负相关：电压偏低 → `dac_temp -= 1`；电压偏高 → `dac_temp += 1`（`PID.c:215-219`）。

### CC 分支（`PID.c:235` ~ `PID.c:258`）

`error = measured_current - Target_Current + temp`，其中 `temp = cc_extend_mode ? +0.01f : -0.01f`，是一个恒定的 10mA 偏置，用来让 PID 有"方向感"地朝新设定值收敛（避免在旧工作点积分饱和）。增量：

```
increment = P*(e - e1) + I*e + D*(e - 2*e1 + e2)
```

`increment` 先钳到 `[integral_min, integral_max]`（±200 码），再叠加到 `current_dac`，溢出钳到 0~4095，**最后**再钳一次 `dac_temp >= dac_floor`。P/I/D 默认 40.0 / 30.0 / 2.0（来自 `UserDefineManage.c`）。

## 四、依赖关系

- 依赖：`UserDefineManage`（`DPS_Voltage_DAC_Coefficient`/`_Constant`、`DPS_Loop_P/I/D`）、`cmsis_os2`（`osDelay`）、[UserTask.h](../Task/UserTask.h.md) 的 `PowerMode` 声明
- 被依赖：[DpsCoreTask](../Task/DpsCoreTask.md) 的 `Start_PIDTask`（1ms 调 `PID_Calculate`）、`Dps_ResetOutputAndWriteDac`、`Resume_DpsCoreTask`；[DPS_Calibrate](DPS_Calibrate.md)（`PID_Init`/`SetTargetVoltage`/`PID_InvalidateDacCache`）
- **模块本身不碰 I2C**：`PID_Calculate` 只返回码值，写 MCP4725 由 `Start_PIDTask` 在 `IIC3_MutexHandle` 保护下完成

## 五、约束与陷阱

- **DAC 与输出电压负相关**：系数默认 -102.09、常数 4072.2。DAC 增大 = 电压降低。任何"电压偏低就减 DAC 码"的直觉都反了（`PID.c:24-25`、`PID.c:215-218`）。若标定把系数拟合成正数，整个 CC 侧 `dac_floor` 的下限语义会翻转，不能只改一边。
- **CC 模式的 DAC 下限 = `voltage_to_dac(Target_Voltage)`**（`PID.c:252`）。删掉这一句，限流状态下卸负载时 DAC 会被电流环推到 0，外推标定曲线对应约 40V 输出（`PID.c:248-251` 注释实测"飙到 30 多伏"）。
- **软回退余量必须窄于硬保护余量**：PID 层 `max(0.2V, 5%)`（`PID.c:55`）< DpsSafety 层 `max(0.4V, 8%)`（`DpsSafety.h:32-33`）。改任何一个都必须同时核对另一个，否则正常回调还没拉回来就已经被硬切断。
- **软回退不看防抖**：实测电压 > 目标 + `ovp_margin()` 时，1 个 1ms 周期内就把 DAC 拉回 `dac_floor`、清 CC 误差历史并退出恒流（`PID.c:138-151`），故意不等 CC 退出用的 100ms。
- **CC 退出要连续 100 次成立**：`CC_EXIT_DELAY_THRESHOLD = 100`（`PID.c:17`，1ms/次 = 100ms）。判据是电流 ≤ 目标-0.05A **或** 电压 ≥ 目标+0.05V；中途任一次不成立就清零重来（`PID.c:174-188`）。所以进 CC 快（瞬时）、出 CC 慢（100ms），这是有意的滞环。
- **CV 死区 0.01V、回差 0.05V**：`CV_VOLTAGE_TOLERANCE = 0.01f` 小于 `hysteresis_V = 0.05f`，保证"电压刚超过目标就被 CC 退出判据接住"。若把 `hysteresis_V` 调到小于 0.01 会与死区打架，产生模式抖动。
- **不允许在 `uint16_t current_dac` 上直接做减法**（`PID.c:195`），必须先转 `int32_t`。
- **`SetTargetVoltage` 内含 `osDelay(20)`**（`PID.c:88`）：只能在任务上下文调用；不要在 PID 循环、回调、按键连发时高频调用（一次调 20ms 内 DAC 不更新）。
- **`SetTargetCurrent` 不做限幅**（`PID.c:91-96`）：越界值靠 `PID_Calculate` 里的 `fminf/fmaxf`（`PID.c:156-157`）兜住，但 `Target_Current` 本身可能暂时超范围，DpsSafety 的 OCP 阈值会按这个越界值算。
- **`cc_extend_mode` 语义**：代码 `Current < Target_Current_Prev` → `true`，而注释写"0表减小"（`PID.c:18`），以代码为准。它只在 `SetTargetCurrent` 里更新，所以"设定值一路单调上升"时恒为 `false`。
- **DAC 缓存失效**：PID 任务只在码值变化或 `pid_dac_force_write != 0` 时走 I2C（省掉每 1ms 一次的约 70µs 事务、约 7% CPU）。任何绕过 `PID_Calculate` 直接 `MCP4725_WriteFast` 的代码（校准扫描）结束时必须调 `PID_InvalidateDacCache()`，否则新码值恰好与缓存相同就不会被重写。
- **`PID.h` 被 DpsCoreTask.c 直接 include**，`PID_Calculate` 内部读写 `PowerMode`（CV/CC 的对外唯一标志），界面据此显示 CV/CC；不要另起一处写 `PowerMode` 做显示。

## 六、待确认

- `CV_ADJUST_INTERVAL = 0`：注释说"如果有过冲/震荡可以调大"，但取值 0 时比较 `cv_adjust_timer >= 0` 恒成立，限速分支形同虚设；设计意图应为 ≥1 才有意义。
- `SetTargetVoltage` 里 `osDelay(20)` 让 UI 编码器连转时按键处理被拉长；界面侧用节拍而非时间保证 10s 曲线窗口，暂无功能问题，但会拖慢 `dps_main_page_refresh_handler` 的 150ms 刷新节拍。
- `PID_ResetOutput` 把 `PowerMode` 清成 `false` 但不清 `cc_extend_mode` / `Target_Current_Prev`，下次 CC 第一次计算会继承上一次的偏置方向——影响很小（一个 10mA 偏置），未确认是否有意。
