# DpsSafety（DpsSafety.c / DpsSafety.h）

> 组件文档 | 代码行数：311 | 最后核对：`bd51f29`

## 一、总作用

它是数控电源的**硬保护判定层**：由 1ms 的 PID 任务每周期喂入实测值、目标值和输出开关状态，判定 OVP / OCP / SCP 三路故障。
它只做"判定"和"锁存故障码"，**不做任何界面与 I2C 动作**；切断主电源、泄放、弹提示都由调用方（`Start_PIDTask` + DpsCoreTask 主循环）完成。
三层保护里它位于最外层：`PID.c` 的软回退（`max(0.2V, 5%)`）负责"先自己救回来"，只有救不回来才由这里硬切断。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DPS_OVP_ABS_MARGIN` | 宏 `0.4f` | `DpsSafety.h:32` | 过压绝对余量（V） |
| `DPS_OVP_RATIO_MARGIN` | 宏 `0.08f` | `DpsSafety.h:33` | 过压相对余量（目标电压的 8%） |
| `DPS_OVP_DELAY_MS` | 宏 `30U` | `DpsSafety.h:34` | 过压须持续 30ms |
| `DPS_OCP_ABS_MARGIN` | 宏 `0.3f` | `DpsSafety.h:35` | 过流绝对余量（A） |
| `DPS_OCP_RATIO_MARGIN` | 宏 `0.10f` | `DpsSafety.h:36` | 过流相对余量（目标电流的 10%） |
| `DPS_OCP_DELAY_MS` | 宏 `100U` | `DpsSafety.h:37` | 过流须持续 100ms |
| `DPS_SCP_VOLTAGE_V` | 宏 `0.9f` | `DpsSafety.h:38` | 短路判据电压门限（V） |
| `DPS_SCP_DELAY_MS` | 宏 `300U` | `DpsSafety.h:39` | 短路须持续 300ms |
| `DPS_ARM_MS` | 宏 `300U` | `DpsSafety.h:41` | 开输出/改设定后 OVP/OCP 静默期 |
| `DPS_SCP_ARM_MS` | 宏 `800U` | `DpsSafety.h:42` | 短路保护静默期（容性负载充电更久） |
| `DPS_OVP_SETTLE_RISE_ABS` | 宏 `0.5f` | `DpsSafety.h:43` | 回落态允许的电压回升绝对量（V） |
| `DPS_OVP_SETTLE_RISE_RATIO` | 宏 `0.05f` | `DpsSafety.h:44` | 回落态允许的电压回升相对量（过程最低电平的 5%） |
| `DpsFault_t` | 枚举 | `DpsSafety.h:47` | `DPS_FAULT_NONE=0` / `OVP` / `OCP` / `SCP`，**0 必须保持 NONE**（调用方用 `!= DPS_FAULT_NONE` 判跳闸） |
| `DpsSafety_Reset` | 函数 | `DpsSafety.h:55` | 清故障锁存 + 重新进入静默期（开输出、进入 APP 时调用） |
| `DpsSafety_Disarm` | 函数 | `DpsSafety.h:56` | 清计时与目标快照、退出回落态，**保留**故障锁存 |
| `DpsSafety_ClearFault` | 函数 | `DpsSafety.h:57` | 用户确认后清故障，等同 `Reset` |
| `DpsSafety_SetScanMode` | 函数 | `DpsSafety.h:58` | 诊断扫描期间 OVP/OCP 阈值放宽 1.5 倍、关闭 SCP，**扫描结束必须置 false** |
| `DpsSafety_Update` | 函数 | `DpsSafety.h:76` | 1ms 一次的保护判定，参数：实测电压/实测电流/目标电压/目标电流/输出是否开启（**不再接收 CC 状态**） |
| `DpsSafety_GetFault` | 函数 | `DpsSafety.h:74` | 读锁存的故障码 |
| `DpsSafety_CodeText` | 函数 | `DpsSafety.h:75` | 故障码 → `"OVP"`/`"OCP"`/`"SCP"`/`"---"`（只返回静态字符串，界面直接画） |

本组件无跨文件全局变量；全部状态在 `static`（`DpsSafety.c:21-42`）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void counters_clear(void)` | `DpsSafety.c:47` | 清三路"条件成立中"标志与起始时刻；不动静默期、回落态、故障锁存 |
| `static void rearm(uint32_t now)` | `DpsSafety.c:58` | `counters_clear` 后设 `s_arm_tick = now + 300ms`、`s_scp_arm_tick = now + 800ms` |
| `static void cond_track(bool cond, uint32_t now, bool *active, uint32_t *since)` | `DpsSafety.c:66` | 上升沿记时：条件为假立即清 `active`；由假到真时记 `since = now`。**条件消失即重新计时**，不是积分型 |
| `static float margin_of(float base, float ratio, float absolute)` | `DpsSafety.c:79` | 返回 `max(base*ratio, absolute)` |
| `void DpsSafety_SetScanMode(bool on)` | `DpsSafety.c:88` | 置 `s_scan_mode`；开启时额外 `counters_clear` 并退出回落态，保证扫描结束不残留计时 |
| `void DpsSafety_Disarm(void)` | `DpsSafety.c:97` | 清计时、清 `s_settling`、`s_has_last=false`（下次开输出重新取目标快照并进静默期）。**不清 `s_fault`** |
| `void DpsSafety_Reset(void)` | `DpsSafety.c:104` | `osKernelGetTickCount()` 取 `now`；清故障、清快照、退出回落态、`rearm(now)` |
| `void DpsSafety_ClearFault(void)` | `DpsSafety.c:114` | 直接调用 `DpsSafety_Reset()` |
| `DpsFault_t DpsSafety_GetFault(void)` | `DpsSafety.c:119` | 返回 `s_fault` |
| `const char *DpsSafety_CodeText(DpsFault_t fault)` | `DpsSafety.c:124` | `switch` 映射为 3 字母缩写，默认 `"---"` |
| `DpsFault_t DpsSafety_Update(float voltage, float current, float target_voltage, float target_current, bool output_on)` | `DpsSafety.c:134` | 主判定：输出关 → `Disarm` 后返回锁存；扫描模式 → 清计时返回；已跳闸 → 返回锁存；否则更新快照/静默期，然后按 OVP → OCP → SCP 顺序依次判，任一成立即写 `s_fault` 并立即返回 |

### 判定顺序与数值（1ms 一次，全部用 `osKernelGetTickCount()` 计时）

| 保护 | 阈值（限值） | 持续 | 触发后 |
|---|---|---|---|
| OVP | `目标电压 + max(0.4V, 8%)`；回落态取 `max(正常限值, 过程最低电压 + max(0.5V, 5%))` | 30ms | `s_fault = DPS_FAULT_OVP` |
| OCP | `目标电流 + max(0.3A, 10%)` | 100ms | `s_fault = DPS_FAULT_OCP` |
| SCP | `目标电压 > 0.9V && 电压 < 0.9V`（不依赖 CC 状态） | 300ms（还须过 800ms 静默期） | `s_fault = DPS_FAULT_SCP` |

举例：36V/5A 满载时 OVP 限值 36+2.88=38.88V，OCP 限值 5+0.5=5.5A；1V/0.1A 时 OVP 限值 1.4V、OCP 限值 0.4A。

### 目标值变更与「回落态」

每次 `Update` 都比较 `|Δ目标电压| > 0.05V` 或 `|Δ目标电流| > 0.02A`（`DpsSafety.c:161-163`，是一个 DAC/采样台阶的量级）：
- 新目标低于当前实测电压（即实测 > 正常限值）→ 进入 `s_settling`，以进入时电平为 `s_v_trough`；已在回落态中再次下调则**不抬高**基准；
- 否则退出回落态；
- 无论哪种都更新快照并 `rearm`，本次直接返回 `NONE`。

回落态期间每周期把 `s_v_trough` 压到当前最低值，OVP 限值取 `max(正常限值, trough + max(0.5V, 5%))`——只禁"往上爬"，不禁"慢慢降"。电压落回 `目标 + 正常余量×0.5` 以内就退出回落态。

## 四、依赖关系

- 依赖：`cmsis_os2`（`osKernelGetTickCount`）、`math`（`fabsf`）
- 被依赖：[DpsCoreTask](DpsCoreTask.md)：`DpsSafety_Update`（`Start_PIDTask` 的 1ms 循环）、`DpsSafety_Reset`（`Dps_TurnOutputOn` / `Resume_DpsCoreTask`）、`DpsSafety_Disarm`（`Dps_TurnOutputOff` / `Suspend_DpsCoreTask`）、`DpsSafety_ClearFault` + `DpsSafety_GetFault` + `DpsSafety_CodeText`（故障提示框）；[DPS_Calibrate](../Algorithm/DPS_Calibrate.md)（扫描期间 `SetScanMode(true/false)`）

## 五、约束与陷阱

### 阈值层级（最关键的硬约束）

- **OVP 硬阈值 `max(0.4V, 8%)` 必须严格大于 PID 软回退 `max(0.2V, 5%)`**（`DpsSafety.h:17`、`PID.c:51-53`）。两组余量是**几何上**的包含关系：0.4V > 0.2V、8% > 5%，任何一侧单独调大都可能让"软回退"变成"硬切断"。
- **OCP 相对余量 10% 必须盖住 CC 的进入阈值**：CC 进入阈值 = `目标电流 + 0.05A`（`PID.c:154`），5A 时比目标高 1%；OCP 在 10% 之外才动，留出 9% 的调节余量。若把 `hysteresis_A` 调到接近 10%，OCP 会在正常限流时误跳。
- **OVP 判据用 `Voltage_PID`（α=0.2 快速滤波）而非显示值**：α=0.02 的显示值滞后约 50 个采样（≈43ms），用它会吃掉 30ms 防抖的全部余量。
- **SCP 不能依赖 `cc_mode`（即 `PowerMode`）**：外部电源芯片 LM5176 在短路时进入打嗝限流，平均电流远低于目标电流（设定 2A 时实测量级 0.47A），PID 到不了 CC 进入阈值（目标 + 0.05A），即使瞬间进入 CC 也会在 100ms 退出防抖里退回 CV，导致 `cc_mode && V<0.9V` 凑不满 300ms、短路保护失效。现判据为"目标电压 > 0.9V 且实测电压 < 0.9V 持续 300ms"，开启/改设定的 800ms 静默期已覆盖容性负载充电；目标电压被 `MIN_OUTPUT_VOLTAGE=1.0f` 钳在门限之上，代码另加了 `target_voltage > DPS_SCP_VOLTAGE_V` 守卫，未来若放宽最低输出电压需重新评估。

### 时序

- **三路判据都要求"连续成立"**，条件消失即 `*active = false` 并从零重新计时（`DpsSafety.c:66-76`）；用节拍而非调用计数计时，PID 任务被抢占不会把防抖时间算短（`DpsSafety.c:9-10`）。
- **静默期（arm）优先于一切判定**：开输出 / 改目标后 OVP/OCP 300ms、SCP 800ms 内一律返回 NONE（`DpsSafety.c:184-186`、`DpsSafety.c:225`）。SCP 静默期更长是因为容性负载上电充电期间本来就会"限流 + 低电压"。
- **`DpsSafety_Update` 必须在任务上下文调用**：内部读 `osKernelGetTickCount()`，虽可在 ISR 里读，但调用方约定为 PIDTask；不要在 ADC 回调里调用。
- **跳闸后锁存**：`s_fault != NONE` 时直接返回旧码（`DpsSafety.c:151-153`），只有 `Reset`/`ClearFault` 能清。这意味着 `TurnOutputOff` 期间的冲击不会改写故障码，界面显示的是**第一次**触发的原因。

### 状态机细节

- **`Disarm` 不清故障、`Reset` 清**：手动关机（`Dps_TurnOutputOff`）用 `Disarm`，故障码保留到用户确认；开输出（`Dps_TurnOutputOn`）用 `Reset`，清锁存并重启静默期。**顺序不能反**：`Reset` 之后必须紧跟写 DAC 与合闸，否则静默期跑掉一部分。
- **`SetScanMode(true)` 必须配对 `SetScanMode(false)`**（`DpsSafety.h:58`）。扫描期间 OVP/OCP 阈值放宽 1.5 倍、SCP 关闭（P0-18 之前是三路全关），若异常退出后没置回，保护会一直处于放宽态；当前唯一调用点是 `DPS_Calibrate.c:353/396`，中间如果提前 `return` 就会漏复位，改校准流程时要保证两条路径都复位。
- **目标值变更的判定门槛 `0.05V / 0.02A`**（`DpsSafety.c:162-163`）：小于此变化不重启静默期。编码器每格 0.01V，连续转动时只有累计超过 0.05V 才 rearm——否则每转一格就清一次计时，保护永远不生效；但反过来，**缓慢下调电压**（每 300ms 内只降 0.04V）不会触发回落态，只能靠正常限值判定，这是设计取舍。
- **回落态语义方向**：只有"新目标低于当前电压"才进回落态；上调设定时不进入（电压本来就在目标下方）。已在回落态中继续下调时**不重置** `s_v_trough`，否则基准会被一次次抬高，限值形同虚设（`DpsSafety.c:168-175`）。

## 六、待确认

- `DpsSafety.h:19-21` 描述"下调设定电压后电压只能靠负载或漏电慢慢回落"，前提是硬件没有泄放电阻；该硬件事实需与原理图核对。
- `DPS_SCP_VOLTAGE_V = 0.9f` 是绝对门限，不随目标电压缩放：目标设 1.0V 时，正常轻载输出 1.0V 不会误判；当前 `MIN_OUTPUT_VOLTAGE = 1.0` 保证目标电压恒大于门限，且代码显式增加了 `target_voltage > DPS_SCP_VOLTAGE_V` 条件——**若将来下调 MIN_OUTPUT_VOLTAGE，低于 0.9V 的档位会关闭 SCP（而不是误触发）**。
- `DpsSafety_Update` 在输出关闭时会调用 `DpsSafety_Disarm()` 并返回锁存值；而 `Start_PIDTask` 只在 `IsPowerOn == true` 时调用它，所以这条分支实际上只在 `IsPowerOn` 被其他任务（校准）置位的竞态窗口里生效，属防御性代码。
