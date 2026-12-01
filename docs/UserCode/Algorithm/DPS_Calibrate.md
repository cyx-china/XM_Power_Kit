# DPS_Calibrate（DPS_Calibrate.c、DPS_Calibrate.h）

> 组件文档 | 代码行数：840（DPS_Calibrate.c 831 / DPS_Calibrate.h 9） | 最后核对：`bd51f29`

## 一、总作用

它是**数控电源的输出校准页**：引导用户依次完成"电压原点 → 电流原点（含电流零点-电压自动扫描拟合）→ 电压显示 → 电流显示 → 输出校准（9 点自动扫描 + 最小二乘拟合）"，把 6 个 `UserParam` 系数写进去并落盘。

整页由 `CalibrateTask` 驱动：按键消息经 [CalibrateTask](../Task/CalibrateTask.md) 的 `page_handlers` 分发到 `dps_cal_handler`，每 100ms 调一次 `DPS_Calibrate_Refresh` 刷实时读数。**这是六类校准里唯一会在校准期间让 PID 任务并行运行、并且要抢 I2C3 的一次**。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DPS_Calibrate_Enter(void)` | 函数 | `DPS_Calibrate.h:7` | 进页：画首页、断电泄放、重配 ADC+DMA、把 TIM8 设到 64kHz、恢复 PIDTask |
| `DPS_Calibrate_Refresh(void)` | 函数 | `DPS_Calibrate.h:8` | 按 `DpsCal_Page_Current` 查 `page_refresh[]` 刷实时电压/电流（100ms 一次） |
| `dps_cal_handler(KeyEventMsg_t msg)` | 函数 | `DPS_Calibrate.h:6` | 按键分发到 `DpsCalPage_handlers[DpsCal_Page_Current]` |

跨文件可见的**全局变量**：无（本文件全部内部状态都是 `static`）。但它通过 `extern` 读写 `DpsCoreTask` 的 `IsPowerOn`、`Voltage`、`Current`、`Current_PID`、`dps_adc_raw_buf[128]`，见第四节。

### 校准页面状态机

```
原点校准 阶段（进度条 18..108 高亮）
  DpsCal_Origin_Voltage_Main ──选中"电压原点:"──> DpsCal_Origin_Voltage_Edit
        │                                           （±1 编辑 DPS_Voltage_Original）
        └──选中"下一步"──> DpsCal_Origin_Current_Main ──> ..._Edit（±1 编辑 DPS_Current_Original）
                                   │
                                   └──选中"下一步"──> 【DpsCal_RunZeroSweep()：15 点 ×1..36V 扫描，约 17 秒】
                                                      ⇒ 写 DPS_Current_Zero_K / DPS_Current_Zero_B 并落盘
                                                      ⇒ 断电放电回 0V，再开 2800 码 DAC、合闸
显示校准 阶段（进度条 115..205 高亮）
     DpsCal_Display_Voltage_Main ──> _Edit（±0.01 编辑 DPS_Voltage_Factor）
                                   └──"下一步"──> DpsCal_Display_Current_Main → 设 Target_Voltage=1.5V
                                              └──> _Edit（±0.01 编辑 DPS_Current_Factor）
                                                  └──"下一步"──> DpsCal_Output_Main（断电、泄放、断开香蕉头）
输出校准 阶段（进度条 212..302 高亮）
     DpsCal_Output_Main handler 第一击：9 点 ×400..3600 码扫描 → 最小二乘 → 写系数；mode=1
     DpsCal_Output_Main handler 第二击：Cal_SaveParamsChecked() + Calibrate_ReturnToMain()
```

## 三、函数表

### 入口与分发

| 函数 | 位置 | 作用 |
|---|---|---|
| `DPS_Calibrate_Enter(void)` | `DPS_Calibrate.c:127` | `DrawDpsCalibratePage` → `DpsPower_OFF`/`DpsRelease_ON` → `DPS_ADC_Init` + 注册 `CB_DPS_ADC_ConvCpltCallback` + `HAL_ADC_Start_DMA(&hadc1, 128)` → TIM8 PSC=149/ARR=14（64kHz）→ `PID_Init` + `PID_InvalidateDacCache` + `osThreadResume(PIDTaskHandle)` |
| `DPS_Calibrate_Refresh(void)` | `DPS_Calibrate.c:145` | `page_refresh[DpsCal_Page_Current]()` 间接调用 |
| `dps_cal_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:149` | `DpsCalPage_handlers[DpsCal_Page_Current](msg)` 间接调用 |

### 拟合与失败提示（核心）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static DpsCal_CheckLinearCoeff(float data[10], float *A, float *B, float *r2)` | `DPS_Calibrate.c:174` | 对 9 组 `(DAC, 电压)` 做最小二乘 `DAC = A·V + B`，返回 5 个失败标志位的或（0 = 成功）；**只有合法才写 `*A/*B`** |
| `static DpsCal_FormatFailMsg(uint8_t flags, float r2, char *buf, size_t size)` | `DPS_Calibrate.c:230` | 把标志位拼成 `失败，V,D,K,B,R:0.987`；R² 用千分位整数打印，**不用 `%f`** |
| `static bool DpsCal_FitZeroLine(const float *x, const float *y, uint8_t n, float *K, float *B, float *r2)` | `DPS_Calibrate.c:297` | 对 `(实测电压V, 零点残差计数)` 做最小二乘 `计数 = K·V + B`，带 K/B/R² 判据，失败返回 `false` |
| `static bool DpsCal_RunZeroSweep(void)` | `DPS_Calibrate.c:339` | 电流零点-电压补偿的**自动取点**：15 点 1..36V 扫描 + 拟合 + 落盘，成功返回 `true` |
| `static void DpsCal_ZeroHint(const char *text, uint16_t color)` | `DPS_Calibrate.c:289` | 扫描过程中用的单行提示框（与 `Cal_ShowMessage` 同坐标同配色，但本文件内联了一份） |

### 页面 handler（9 个，与 `DpsCalPage_e` 一一对应）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static DpsCal_Origin_Voltage_Main_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:421` | 焦点 0/1 循环；选 0 进编辑页，选 1 进电流原点页并重绘"A / 电流原点:" |
| `static DpsCal_Origin_Voltage_Edit_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:464` | 编码器左右 ±1 改 `DPS_Voltage_Original`（`cal_clamp_i16`），SET 回主页 |
| `static DpsCal_Origin_Current_Main_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:482` | 选 1 时**阻塞执行** `DpsCal_RunZeroSweep()`，然后切到电压显示页、直接写 DAC 2800 码、开输出 |
| `static DpsCal_Origin_Current_Edit_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:549` | ±1 改 `DPS_Current_Original` |
| `static DpsCal_Display_Voltage_Main_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:567` | 选 0 进编辑页；选 1 进电流显示页、重绘提示、`SetTargetVoltage(1.5f)` |
| `static DpsCal_Display_Voltage_Edit_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:612` | ±0.01 改 `DPS_Voltage_Factor`（`cal_clamp_f`） |
| `static DpsCal_Display_Current_Main_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:630` | 选 1 进输出校准页：`IsPowerOn=false`、断电、开泄放、断开 DC/接地、`SetTargetVoltage(2.0f)` |
| `static DpsCal_Display_Current_Edit_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:683` | ±0.01 改 `DPS_Current_Factor` |
| `static DpsCal_Output_Main_handler(KeyEventMsg_t msg)` | `DPS_Calibrate.c:703` | **两段式**：第一次按下做 9 点扫描+拟合（`mode 0→1`）；第二次按下保存并返回主界面 |

### 显示与绘制

| 函数 | 位置 | 作用 |
|---|---|---|
| `static Refresh_DpsCal_Origin_Voltage(void)` | `DPS_Calibrate.c:783` | `fmt_fixed` 3 位小数带符号 → 大字区 (58,90) 显示 `Voltage` |
| `static Refresh_DpsCal_Origin_Current(void)` | `DPS_Calibrate.c:789` | 同上显示 `Current_PID`（**不是** 显示用 `Current`） |
| `static Refresh_DpsCal_Display_Voltage(void)` | `DPS_Calibrate.c:795` | 2 位小数显示 `Voltage` |
| `static DrawDpsCalibratePage(void)` | `DPS_Calibrate.c:801` | 画整屏：顶栏"数控电源校准"、三段进度条、大字区、提示框"请移除负载，使数值接近0。"、电压原点编辑框、下一步按钮 |
| `static DoNothing(void)` | `DPS_Calibrate.c:66` | `page_refresh[]` 里输出校准页的占位（该页数据由 handler 手动刷） |

## 四、依赖关系

- 依赖：
  - [DpsCoreTask](../Task/DpsCoreTask.md)：`dps_adc_raw_buf[128]`、`Voltage`、`Current`、`Current_PID`、`IsPowerOn`、`CB_DPS_ADC_ConvCpltCallback`、`DPS_ADC_Init`、`DPS_Cal_CaptureStart` / `DPS_Cal_CaptureStop`（`DpsCoreTask.c:531` / `:544`，累加未补偿原始计数）
  - [PID](PID.md)：`PID_Init`、`PID_InvalidateDacCache`、`SetTargetVoltage`、`SetTargetCurrent`、`MAX_OUTPUT_CURRENT`
  - [DpsSafety](../Task/DpsSafety.md)：`DpsSafety_SetScanMode(true/false)`、`DpsSafety_Reset`
  - [SwitchManager](../Manager/SwitchManager.md)：`DpsPower_ON/OFF`、`DpsRelease_ON/OFF`、`DpsDc_ON/OFF`、`DpsGnd_ON/OFF`
  - [UserDefineManage](../Manager/UserDefineManage.md)：6 个 DPS 校准参数
  - `IIC3_MutexHandle` + `MCP4725_WriteFast(&hmcp4725_DC, ...)`：校准期间直接改 DAC
  - `Suspend_DpsCoreTask` / `Resume_IndevDetectTask` / `Suspend_IndevDetectTask`
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)（`page_handlers[PAGE_DPS_CAL]`、`CalItems[Main_DPS]` → `DPS_Calibrate_Enter`、刷新循环）
- 校准结果的消费者：[PID.c](PID.md) `voltage_to_dac` 与 `DpsCoreTask.c:598` 的 ADC 回调

## 五、约束与陷阱

### 1. 每类校准"拟合哪个字段"与公式

| 参数 | 写入函数 | 公式 | 检查 |
|---|---|---|---|
| `DPS_Voltage_Original` | 编辑页 ±1 | 计数，直接加到 ADC 电压通道均值上 | 限幅 ±2000 |
| `DPS_Current_Original` | 编辑页 ±1 | 计数，直接加到 ADC 电流通道均值上 | 限幅 ±2000 |
| `DPS_Voltage_Factor` | 编辑页 ±0.01 | `V = 计数 × 3.3/4096 × K` | 限幅 0.1..200 |
| `DPS_Current_Factor` | 编辑页 ±0.01 | `I = 计数 × 3.3/4096 × K` | 限幅 0.1..200 |
| `DPS_Voltage_DAC_Coefficient` | `DpsCal_Output_Main_handler` | 9 点最小二乘 `DAC = A·V + B`，**A ≈ -102（负相关）** | `-400 ≤ A ≤ -20`、`1000 ≤ B ≤ 9000`、`R² ≥ 0.999`、逐点 `0.20 V ≤ V ≤ 38.0 V` |
| `DPS_Voltage_DAC_Constant` | 同上 | 同上截距 B，默认 4072.2 | 同上 |
| `DPS_Current_Zero_K` | `DpsCal_RunZeroSweep` | 15 点最小二乘 `残差(计数) = K·V + B`，K ≈ 0.6 计数/V | `\|K\| ≤ 5`、`\|B\| ≤ 100`、`R² ≥ 0.90`、≥5 个有效点 |
| `DPS_Current_Zero_B` | 同上 | 同上截距，默认 0 | 同上 |

注意两点：
- **只有输出校准是真正的多点拟合**，其余 4 个是"人眼对着万用表按 ±1/±0.01"的手动标定，没有两点插值，也没有自动校验。
- `DpsCal_CheckLinearCoeff` 的 `data` **是交错的**：`data[2i] = DAC`、`data[2i+1] = 电压`，`DPS_Calibrate.c:183-184` 的读取顺序不能交换，否则 R² 的分母会用错量纲。
- R² 的计算 `DPS_Calibrate.c:203-219` 特意规定 **残差与总平方差都用 DAC（被预测量）的单位**；注释说明拿电压方差当分母会让 R² 恒在 0.99 附近、永远不达标。改回电压量纲会直接让校准永远失败。

### 2. 失败原因提示（`DpsCal_FormatFailMsg`）

`DPS_Calibrate.c:167-172` 定义的标志位，可以多位同时成立：

| 位 | 宏 | 触发条件 | 实际含义 |
|---|---|---|---|
| 0x01 | `DPS_CAL_FAIL_V` | 任一点电压 < 0.20V 或 > 38.0V | 没接线 / 没开电源 / 读数贴边 |
| 0x02 | `DPS_CAL_FAIL_D` | 分母 < 1e-3 或 `ss_tot ≤ 0` | 电压几乎不变，无法拟合 |
| 0x04 | `DPS_CAL_FAIL_K` | `a > -20` 或 `a < -400` | 斜率符号错或量级离谱（DAC 与电压必须负相关） |
| 0x08 | `DPS_CAL_FAIL_B` | `b < 1000` 或 `b > 9000` | 截距不在 0..4095 附近 |
| 0x10 | `DPS_CAL_FAIL_R` | R² < 0.999 | 采样抖动过大 |
| 0x80 | `DPS_CAL_FAIL_ARG` | 入参空指针 | 正常流程不会出现 |

- `DpsCal_FormatFailMsg` **故意跳过 `DPS_CAL_FAIL_R` 的字母分支**（`DPS_Calibrate.c:231-236` 的 `items[]` 只列了 V/D/K/B），R 在 `251-260` 单独按 `R:0.987` 打印实测值。往 `items[]` 里加 `{DPS_CAL_FAIL_R,'R'}` 会导致 R 被打印两次。
- 失败时**绝不写 `UserParam`**（`DPS_Calibrate.c:222` "不可信：不写 A/B" 与 `755-767` 只在 `fit_flags == 0` 时赋值）。这是 `bc717a1` 修复的旧 bug：原实现直接除分母，9 个点电压相近时 A/B 变成 inf/NaN 并被保存，之后电源再也调不起来。
- 失败后 `mode` 仍被置 1（`DPS_Calibrate.c:768`），第二次按下会走"保存 + 返回"，**此时保存的是上一次的旧系数**——这是设计如此（不至于卡死），但 UI 上没有任何"你刚刚校准失败了"的二次确认。

### 3. 电流零点补偿：何时生效，与 PID 的关系

**补偿在 ADC 回调里做，不在 PID 里做**（`DpsCoreTask.c:596-600`）：

```c
int32_t temp2 = (int32_t)(sum_ch2 >> 6) + UserParam.DPS_Current_Original;
if (IsPowerOn) {
    float vi_comp = UserParam.DPS_Current_Zero_K * raw_voltage + UserParam.DPS_Current_Zero_B;
    temp2 -= (int32_t)(vi_comp + ((vi_comp >= 0.0f) ? 0.5f : -0.5f));   // 四舍五入，非截断
}
```

- **只在 `IsPowerOn` 为真时生效**（最新提交 `bd51f29` 就是这个改动）。理由写在 `DpsCoreTask.c:593-595`：输出关闭时采样电阻共模是 0V，前端只剩固定失调，那一点已经被"电流原点"`DPS_Current_Original` 校准掉了；若此时仍套用拟合线，就会把截距 B 当成偏移加进去，把校准好的零点推偏约 1 计数（≈3.2mA）。
- **顺序必须是"先补偿再做 IIR"**（`DpsCoreTask.c:589-591`）：否则 `Current_PID` 也带着假电流，恒流环在高压下会误判。
- 与 PID 的关系：`Current_PID`（α=0.2 的快滤波）喂给 PID 与恒流环，`Current`（α=0.02 的慢滤波）只给显示。补偿是**输入侧**修正，PID 参数不需要随之调整；但 `DPS_Current_Zero_K/B` 拟合错（例如带载扫描）会直接表现为"高压下恒流误触发"。
- 拟合点的定义必须与回调一致：`DPS_Calibrate.c:384` 的 `DpsCal_Zero_I[count] = raw_i + DPS_Current_Original`，即 y 是"扣掉零点之后的残差"，所以 **V=0 那个点不在曲线上**（注释 `DPS_Calibrate.c:271-272`）。
- 扫描必须先断电泄放，保证起点接近 0V（`DPS_Calibrate.c:345-351`，`osDelay(600)`）；扫描期间 `DpsSafety_SetScanMode(true)` 把 OVP/OCP 阈值放宽 1.5 倍并关闭 SCP（P0-18 之后），全程 `SetTargetCurrent(MAX_OUTPUT_CURRENT)` 放开限流走恒压。
- 每点先用 `Current > DPS_ZERO_CAL_LOAD_LIMIT(0.20f)` 判"带载"并 `break`（`DPS_Calibrate.c:375`）——带载测出来的零点没有意义。**注意 `Current` 是慢滤波显示值**，判据滞后于真实电流。
- `DpsCal_FitZeroLine` 要求 `n ≥ 5`（`DPS_Calibrate.c:302`），少于 5 点直接放弃、提示"请移除负载"，**此时不写参数**——"宁可不补偿，也不能把 NaN 存进 uparam.bin"（`DPS_Calibrate.c:296`）。

### 4. 总线、任务与时序

- **I2C3 必须加锁**：校准期间 PIDTask 并行运行，两个地方直接写 DAC 都要 `osMutexAcquire(IIC3_MutexHandle, osWaitForever)`（`DPS_Calibrate.c:521-525`、`720-724`）。
- 手写过 DAC 之后**必须 `PID_InvalidateDacCache()`**（`DPS_Calibrate.c:141`、`:357`），否则 PID 以为缓存值就是当前值，不会重写。输出校准结束前还会 `Suspend_DpsCoreTask()`（`742`）防止 PID 把 DAC 抢回去。
- 扫描期间**不能中途退出**：`DpsCal_RunZeroSweep` 全程是 `osDelay` 阻塞（合计约 17 秒），按键队列会积压；`DpsSafety_SetScanMode(true)` 把 OVP/OCP/SCP 全关了（`DpsSafety.h:58` 明确"扫描结束后必须置 false"），若中途掉电/复位，保护状态也不会自动恢复。
- 扫描结束时 **必须先 `DpsSafety_SetScanMode(false)` 再 `DpsSafety_Reset()`**（`DPS_Calibrate.c:396-397`），顺序反了会让保护带着扫描期间的计时残留。
- `CalibrateTask` 栈只有 `512*4 = 2KB`（`Core/Src/freertos.c:122`），优先级 `osPriorityNormal`（低于 PIDTask 的 `osPriorityNormal1`）。本文件用到的最大局部量是 `char msg[40]` / `char fail_msg[32]`，修改时不要再加大的栈数组。
- **全工程禁 `printf("%f")`**：本文件所有浮点显示都走 `fmt_fixed`（`format.h`），R² 用 `int32` 千分位（`DPS_Calibrate.c:252`）。整型打印用 `PRId16` 之类，`snprintf` 只能配整型。

### 5. 页面枚举与映射表

- `DpsCalPage_e`（`DPS_Calibrate.c:44`）的 9 项与 `page_refresh[]`、`DpsCalPage_handlers[]` 两张表**按指定初始化器 `[枚举名] = ...` 绑定**，可以在中间插页而不错位；但 `DpsCal_Page_Num` **必须留在最后**，两个数组长度都取自它。
- `page_refresh[]` 里 **`DpsCal_Display_Current_Main/Edit` 复用 `Refresh_DpsCal_Origin_Current`**（`DPS_Calibrate.c:76-77`），所以电流显示页看到的是 3 位小数的 `Current_PID`，而不是系数。
- `DpsCal_Output_Main` 的刷新函数是 `DoNothing`（`DPS_Calibrate.c:78`），该页的显示全部在 handler 里手动刷。
- 输出校准扫描点表 `DpsCal_Voltage_Param[9]` 是 **DAC 码值** 3600→400 递减（`DPS_Calibrate.c:112-122`），与 `voltage_to_dac` 的负相关一致。

## 六、待确认

- `DPS_Calibrate.c:375` 用 `Current`（α=0.02 慢滤波）判断是否带载，切换电压后 800ms 内慢滤波其实还没跟上；若前一点就带载，可能要到第二点才 break。
- `DPS_Calibrate.c:523` 显示校准起点直接写 DAC 2800 码而不走 `voltage_to_dac`，也不检查 `DPS_Voltage_DAC_Coefficient` 是否已校准；设备出厂未校准时 2800 码对应的实际电压未知（推测约定在 10V 左右）。
- `DPS_Calibrate.c:497` 把 `DpsCal_RunZeroSweep()` 的返回值 `(void)` 掉了，扫描失败也只提示一次就进入显示校准——用户未必注意到下一步的数已经不准。
- `DPS_Calibrate.c:768` 失败后仍置 `mode = 1`：若用户误按第二下就会保存旧系数并退出，代码里没有"失败禁止保存"的守卫（推测是刻意避免卡死）。
- `Suspend_IndevDetectTask()` 在 `DPS_Calibrate.c:705` 挂起输入检测任务，但只有 `769` 一处 `Resume`；若第一次按下后中途被其他路径（非本页）退出，输入检测任务会一直挂着。
- `DPS_Calibrate.c:66` `DoNothing` 与 `CalCommon.c` 的 `Cal_ShowMessage` 功能重复（`DpsCal_ZeroHint` 是同一套绘制），三个校准文件各自维护一份，后续统一时应合并到 `CalCommon`。
