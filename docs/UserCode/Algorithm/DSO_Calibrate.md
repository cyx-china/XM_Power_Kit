# DSO_Calibrate（DSO_Calibrate.c、DSO_Calibrate.h）

> 组件文档 | 代码行数：501（DSO_Calibrate.c 492 / DSO_Calibrate.h 9） | 最后核对：`bd51f29`

## 一、总作用

它是**示波器前端校准页**，按"原点校准 → 分压校准 → 放大校准"三段完成示波器输入链路的标定：原点段把 X1..X32 六个放大档的 ADC 零点逐档调到 128（X16/X32 允许 ±2 计数窗口）；分压段量出 5 倍衰减器的实际倍数；放大段逐档量出 X2..X64 的实际增益。

它自己不跑任务，由 [CalibrateTask](../Task/CalibrateTask.md) 的 `page_handlers[PAGE_DSO_CAL]` 分发按键、每 100ms 调 `DSO_Calibrate_Refresh`。ADC 由本文件注册的 `CB_DSO_CAL_ADC_ConvCplt` 在 DMA 中断里处理。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DSO_Calibrate_Enter(void)` | 函数 | `DSO_Calibrate.h:7` | 进页：画首页、强制 DC 耦合/1 倍衰减/X1 放大、关三重交替、重配 ADC + DMA |
| `DSO_Calibrate_Refresh(void)` | 函数 | `DSO_Calibrate.h:8` | 用 `DSO_CAL_VOLTAGE` 刷大字区实时电压 |
| `dso_cal_handler(KeyEventMsg_t msg)` | 函数 | `DSO_Calibrate.h:6` | `Is_Busy` 时直接丢弃按键；否则分发给 `DsoCalPage_handlers` |
| `float DSO_CAL_VOLTAGE` | 全局变量 | `DSO_Calibrate.c:22` | **非 static**，当前 128 点均值换算的电压（V），在 ADC 中断里写 |
| `bool Is_Origin_Cal` | 全局变量 | `DSO_Calibrate.c:203` | **非 static**，原点段是否已完成（未加注释，全工程只有本文件用） |
| `bool Is_Divider_Cal` | 全局变量 | `DSO_Calibrate.c:256` | **非 static**，分压段是否已完成 |
| `bool Is_Magnify_Cal` | 全局变量 | `DSO_Calibrate.c:386` | **非 static**，放大段是否已完成 |

状态机是**单页式**：三个 handler 各带一个"已完成"标志，同一个 handler 第一次按下执行校准、第二次按下才翻页。页面枚举 `DsoCalPage_e` 只用来选 handler，界面切换靠 handler 自己重画进度条。

```
DsoCal_Origin_Main  ──第1击──> 6 档原点循环（X1..X32，每档 ≤10s）──失败──> 停留本页可重试
        │
        └──第2击──> DsoCal_Divider_Main ──第1击──> 1.5V 测 X1 与 5 倍衰减各一次，写 OSC_Factor
                                              └──第2击──> DsoCal_Magnify_Main
                                                          ──第1击──> X2..X64 六档增益
                                                          └──第2击──> Cal_SaveParamsChecked + 返回主页
```

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `DSO_Calibrate_Enter(void)` | `DSO_Calibrate.c:83` | `OSC_Couple_Ctrl(Couple_DC)` + `OSC_Attenuation_Ctrl(Attenuation_1)` + `OSC_Magnify_Ctrl(Magnify_1)`；`DSO_ADC_SetMulti(false)` 关三重交替；注册 `CB_DSO_CAL_ADC_ConvCplt`；`HAL_ADC_Start_DMA(&hadc1, 128)`；TIM8 PSC=149/ARR=14 |
| `DSO_Calibrate_Refresh(void)` | `DSO_Calibrate.c:70` | `fmt_fixed` 3 位小数把 `DSO_CAL_VOLTAGE` 画到 (58,90) |
| `dso_cal_handler(KeyEventMsg_t msg)` | `DSO_Calibrate.c:76` | `if (Is_Busy) return;` 后查表分发 |
| `static DrawDsoCalibratePage(void)` | `DSO_Calibrate.c:102` | 画整屏：顶栏"示波器校准"、三段进度（原点/分压/放大）、大字区、提示"请移除表笔，按下按键自动校准" |
| `static CalibrateSingleStep(const CalStep_t *step)` | `DSO_Calibrate.c:156` | 切放大档 → `while(1)` 每 100ms 取一次 `DSO_AVG_ADC_VAL` 快照；X1..X8 目标 128，X16/X32 目标 128±2，进入窗口并连续 10 次（1s）才成功；偏离窗口时向 128 方向 ±1；超 10s 判失败并返回 `false` |
| `static DsoCal_Origin_Main_handler(KeyEventMsg_t msg)` | `DSO_Calibrate.c:204` | 第 1 击跑完 `cal_steps[6]` 全体，任一步失败就整体中止；成功则第 2 击翻到分压段 |
| `static DsoCal_Divider_Main_handler(KeyEventMsg_t msg)` | `DSO_Calibrate.c:257` | 第 1 击：`WaveGen_DC(1000,0,1.5f,0)` 输出 1.5V，分别记录 1 倍与 5 倍衰减下的读数，写 `OSC_Factor = voltage / voltage_div5` |
| `static SetDACVoltage(float voltage)` | `DSO_Calibrate.c:334` | 单行包装 `WaveGen_DC(1000, 0, voltage, 0)` |
| `static float CalculateActualGain(uint16_t adc_avg, float dac_voltage)` | `DSO_Calibrate.c:338` | `v_adc = adc×3.3/255`，`v_amp = v_adc − 1.65`，`v_in = dac/5`，返回 `v_amp / v_in` |
| `static CalibrateSingleGainStep(const GainCalStep_t *step)` | `DSO_Calibrate.c:349` | 设 DAC 电压 → 切放大档 → 延时 100ms → 算增益写进 `step->gain_param` → 显示完成 |
| `static DsoCal_Magnify_Main_handler(KeyEventMsg_t msg)` | `DSO_Calibrate.c:387` | 第 1 击跑完 `gain_cal_steps[6]`；第 2 击 `Cal_SaveParamsChecked` + `Calibrate_ReturnToMain` |
| `static CB_DSO_CAL_ADC_ConvCplt(ADC_HandleTypeDef *hadc)` | `DSO_Calibrate.c:453` | **ADC DMA 中断**：关 TIM8 → 按 `DsoCal_Amp_Current` 取对应 `OSC_Original_*X` 偏置 → 逐点加偏置、钳到 0..255 → 四舍五入均值 → 写 `DSO_AVG_ADC_VAL` 与 `DSO_CAL_VOLTAGE` → 开 TIM8 |

### 标定表

| 表 | 位置 | 内容 |
|---|---|---|
| `cal_steps[]` | `DSO_Calibrate.c:142` | X1/X2/X4/X8/X16/X32 → `OSC_Original` / `OSC_Original_X2` / `..._X4` / `..._X8` / `..._X16` / `..._X32`；X16/X32 原点窗口放宽到 128±2 |
| `gain_cal_steps[]` | `DSO_Calibrate.c:324` | X2/X4/X8/X16/X32/X64，DAC 电压 3.94/1.97/0.98/0.49/0.25/0.12 V → `OSC_AMP_X2...OSC_AMP_X64` |

### 动效挂接（Phase 4 第四批）

- 原点自动校准（`CalibrateSingleStep` 循环）用 `Cal_BusyStart(CAL_STEP_NUM)`/`Cal_BusyProgress`/`Cal_BusyDelay`/`Cal_BusyStop`；分压、放大校准用同样的 busy 包裹，长等待全部改走 `Cal_BusyDelay`。
- 原点→分压、分压→放大阶段切换后调用 `Cal_ProgressPulse(1/2)`；`Is_Busy` 仍负责屏蔽按键，动画不改变标定状态。
- 超时分支也在 `Cal_BusyStop` 之后返回，避免 spinner 残留；进度条只占提示框底部 y=184..185。

## 四、依赖关系

- 外部声明（在文件头 `extern` 声明、实现在别处，不属于本组件）：`DSO_ADC_Init`、`DSO_ADC_SetMulti`（`DSO_Calibrate.c:17-18`）；ADC 回调 `CB_DSO_CAL_ADC_ConvCplt` 则是本文件自己注册并实现的（`DSO_Calibrate.c:93` / `:453`）
- 依赖：[SwitchManager](../Manager/SwitchManager.md)（`OSC_Couple_Ctrl` / `OSC_Attenuation_Ctrl` / `OSC_Magnify_Ctrl`）、[wave_generator](../Algorithm/wave_generator.md)（`WaveGen_DC`）、`DSO_ADC_Init` / `DSO_ADC_SetMulti`（[DsoCoreTask](../Task/DsoCoreTask.md)）、[UserDefineManage](../Manager/UserDefineManage.md)、[CalCommon](CalCommon.md)、[CalClamp](CalCommon.md)
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)；参数消费者 [DsoCoreTask](../Task/DsoCoreTask.md) `Calculat_ZoomFactors`（`DsoCoreTask.c:753-768`：`zoom_factor = target_gain / (gain × atten)`）

## 五、约束与陷阱

### 1. 每类字段与公式

| 参数 | 写入者 | 公式 |
|---|---|---|
| `OSC_Original` ~ `OSC_Original_X32`（6 个 int16） | `CalibrateSingleStep` | **逐次逼近**（不是拟合）：X1..X8 目标 128，X16/X32 目标 128±2；低于下限 +1、高于上限 −1；进入窗口并稳定 1s |
| `OSC_Factor` | `DsoCal_Divider_Main_handler` | **两点比值**：`(V_att1 − 1.65) / (V_att5 − 1.65)` |
| `OSC_AMP_X2` ~ `OSC_AMP_X64`（6 个 float） | `CalibrateSingleGainStep` | **单点**：`((adc×3.3/255) − 1.65) / (dac_v / 5)` |

- 六个放大档**都标定**了，但 `Calculat_ZoomFactors` 只用 X2..X32（`DsoCoreTask.c:760-766` 的 switch 没有 `Magnify_64`），`OSC_AMP_X64` 目前没有消费者。
- `OSC_Factor` 是"1 倍读数 / 5 倍读数"，消费者那边取 `atten = 1.0f / UserParam.OSC_Factor`（`DsoCoreTask.c:755`），所以**两个读数的减法次序不能反**。
- 分压/放大校准都靠 `WaveGen_DC` 产生的 1.5V 和 3.94..0.12V，**依赖信号源的输出本身准确**；信号源未校准时会把这部分误差叠进示波器系数。

### 2. `DSO_AVG_ADC_VAL` 的类型是被修过的

- 它必须是 `int16_t`（`DSO_Calibrate.c:27`）。原来是 `uint8_t`，`sum>>7` 最大约 265，存进 8 位会回绕成个位数，判据 `>128 / <128` 就会朝反方向调，**永远校不到 128**。
- 回调里必须先 `int32_t code = buf[i] + bias` 再钳位累加（`DSO_Calibrate.c:476-485`）。原写法 `sum += (buf[i] + bias)` 中 `sum` 是 `uint32`，**负偏置（如 -7）会被当成 42 亿这样的数**，均值直接失效。
- 钳位范围 0..255 必须与显示通路一致；改成 0..4095 之类的宽范围会让"调到 128"这个判据失去物理意义。

### 3. 超时与防卡死

- `DSO_CAL_STEP_TIMEOUT_MS = 10000`（`DSO_Calibrate.c:154`）。原实现是 `while(1)` 死等，输入悬空/信号源没开/一直饱和时只能断电重启。
- `CalibrateSingleStep` 返回 `false` 时，`DsoCal_Origin_Main_handler` 必须同时清 `Is_Busy` 与 `Is_Origin_Cal`（`DSO_Calibrate.c:214-221`）。只清一个会导致：要么卡在忙标志里所有按键被丢弃，要么标志为真直接翻页到分压段。
- `Is_Busy` 是文件私有的（`static`，`DSO_Calibrate.c:32`），原来是非 static 的通用名全局变量，容易与其他模块撞名。
- 退出校准页**没有恢复 ADC 三重交替模式**（`DSO_ADC_SetMulti(false)` 是单向的），推测由 `DsoCoreTask` 进入时自行重配。

### 4. 中断与总线

- `CB_DSO_CAL_ADC_ConvCplt` **在 DMA 中断里执行**：不能 `osDelay`、不能拿互斥锁、不能调用 LCD。它只读写 `DSO_CAL_ADC_BUFFER` / `DSO_AVG_ADC_VAL` / `DSO_CAL_VOLTAGE`。
- 回调首尾成对 `AdcTim_OFF()` / `AdcTim_ON()`（`DSO_Calibrate.c:455` / `490`），中途 `return` 会导致 TIM8 永久停掉、`DSO_AVG_ADC_VAL` 冻结。当前唯一的 `return` 在 `454`，位于 `AdcTim_OFF` **之前**，是正确的——改动时不要把这个 `return` 挪到后面。
- 显示刷新（`DSO_Calibrate_Refresh`）和 ADC 中断并发读写 `DSO_CAL_VOLTAGE`，没有临界区保护；float 在 Cortex-M4F 上是单条 `vldr/vstr`，实际撕裂风险低。原点校准每轮先取一次 `DSO_AVG_ADC_VAL` 局部快照再判断，减少一次迭代内读到新旧两个值的机会。

### 5. 页面枚举与处理表

- `DsoCalPage_e`（`DSO_Calibrate.c:35`）与 `DsoCalPage_handlers[]`（`61` 行）用指定初始化器绑定，`DsoCal_Page_Num` 必须留在最后。
- `AmpType_e`（`44` 行）与 `cal_steps[].amp_val` / `gain_cal_steps[].amp_val` 一一对应，加了 `Amp_X64` 的分支就必须在 `CalStep_t` 表里同时给出对应 `MagnifyTypeDef`。
- 三个 `Is_*_Cal` 标志是**跨进入退出保留的全局量**，再次进入校准页时不会清零；由于 `DSO_Calibrate_Enter` 不重置 `DsoCal_Page_Current`，第二次进入会从上次停留的页开始、且该页标志已为真，第一次按键直接翻页。

## 六、待确认

- `DsoCal_Divider_Main_handler` 只在第 1 击的 `!Is_Divider_Cal` 分支里设置 `Is_Busy`，第 2 击分支没有；若在 `Is_Divider_Cal` 为真时进入，按键不会被 `Is_Busy` 保护。
- `DSO_Calibrate.c:280` 的 `voltage_div5` 可能为 0（5 倍衰减时读数恰好 1.65V），除法会产生 inf 并直接写进 `OSC_Factor`；这里**没有** `cal_clamp_f` 兜底，与其他编辑页不一致。
- `CalculateActualGain` 用 `DSO_AVG_ADC_VAL`（已加偏置）而非原始码值，并把 `3.3/255` 当满量程；与 `DSO_CAL_VOLTAGE` 的换算一致，但 `255` 与 ADC 12 位满量程 4095 的比例是硬件缩放的约定，读代码无法确认。
- `gain_cal_steps` 里 X64 用 0.12V，`CalculateActualGain` 的 `v_in = 0.12/5 = 0.024V`，ADC 分辨率约 0.013V/LSB，单点增益误差可能很大；无重复采样或校验。
- `DsoCal_Origin_Main_handler` 成功后把放大档切回 X1 并设 `Attenuation_1`（`DSO_Calibrate.c:246-248`），但没有恢复 `UserParam.DDS_*` 信号源状态，退出后信号源仍停在最后一次 `WaveGen_DC` 的直流上。
