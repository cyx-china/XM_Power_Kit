# DMM_R_Calibrate（DMM_R_Calibrate.c、DMM_R_Calibrate.h）

> 组件文档 | 代码行数：407（DMM_R_Calibrate.c 399 / DMM_R_Calibrate.h 8） | 最后核对：`bd51f29`

## 一、总作用

它是**万用表电阻档的校准页**，用"恒定基准电阻 + 空载电压"的分压法标定两个量程（200Ω 与 2KΩ 基准）：先测两档的空载电压 `DMM_Res_R200_Voltage` / `DMM_Res_R2K_Voltage`，再接 0.1% 标准电阻算基准阻值 `DMM_Res_R200` / `DMM_Res_R2K`，并单独修两档的零点 `DMM_Res_R200_Original` / `DMM_Res_R2K_Original`。

这是六类校准里**唯一含两个未知量的间接标定**：R0 不是直接量出来的，而是由"空载电压 + 标准电阻下的电压"反推（`DMM_Calc_R0_SinglePoint`）。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DMM_R_Calibrate_Enter(void)` | 函数 | `DMM_R_Calibrate.h:7` | 进页：画首页、`DMM_ADC_Init`、注册回调、600 点 DMA、TIM8 20kHz、`DMM_Switch_Mode(Dmm_Mode_Resistance)` |
| `DMM_R_Calibrate_Refresh(void)` | 函数 | `DMM_R_Calibrate.h:8` | `FormatFloatWithTenThousandth(DMM_Resistance_Voltage, ...)` 分两段画 |
| `dmm_r_cal_handler(KeyEventMsg_t msg)` | 函数 | `DMM_R_Calibrate.h:6` | 按键分发到 `DmmRCalPage_handlers[DmmRCal_Page_Current]` |

跨文件可见的**全局变量**：无。读写外部变量 `dmm_adc_raw_buf[600]`、`DMM_Resistance_Voltage`、`dmm_res_mode`（[DmmCoreTask](../Task/DmmCoreTask.md) / [SwitchManager](../Manager/SwitchManager.md) 的 `DMM_Res_RangeTypeDef`）。

状态机（8 页，其中 4 个"采集页"没有编辑段）：

```
DmmRCal_R200_Origin_Main ─> _Edit       （±1 改 DMM_Res_R200_Original）
     └─下一步─> DmmRCal_R2k_Origin_Main ─> _Edit（±1 改 DMM_Res_R2K_Original）
                    │ dmm_res_mode = DMM_RES_RANGE_30K（2KΩ 基准）
                    └─下一步─> DmmRCal_R200_Voltage_Main  按一下：存 DMM_Res_R200_Voltage，切 30K
                                └─> DmmRCal_R2K_Voltage_Main 按一下：存 DMM_Res_R2K_Voltage，切 2K
                                    └─> DmmRCal_R200_Fitting_Main 按一下：接 200Ω ⇒ 算 DMM_Res_R200，切 30K
                                        └─> DmmRCal_R2K_Fitting_Main 按一下：接 2KΩ ⇒ 算 DMM_Res_R2K
                                              ⇒ Cal_SaveParamsChecked + 切电压模式 + 关硬件
                                              + DMM_ADC_DeInit + ReturnToMain + dmm_res_mode = 2K
```

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `dmm_r_cal_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:71` | 查表分发 |
| `DMM_R_Calibrate_Refresh(void)` | `DMM_R_Calibrate.c:76` | 刷 `DMM_Resistance_Voltage` |
| `static DrawDmmRCalibratePage(void)` | `DMM_R_Calibrate.c:84` | 画整屏：顶栏"电阻表校准"、三段进度（原点/电压/测量）、数据区、提示"请短接表笔，使数值接近0。"、电压原点编辑框 |
| `static DmmRCal_R200_Origin_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:126` | 焦点循环；选下一步时切到 2K 原点页并 **`dmm_res_mode = DMM_RES_RANGE_30K` + `DMM_Res_Range_Ctrl(30K)`** |
| `static DmmRCal_R200_Origin_Edit_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:182` | ±1 改 `DMM_Res_R200_Original`（`cal_clamp_i16`） |
| `static DmmRCal_R2k_Origin_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:209` | 焦点循环；选下一步切到 200Ω 空载页，切回 `DMM_RES_RANGE_2K`（200Ω 基准） |
| `static DmmRCal_R2k_Origin_Edit_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:263` | ±1 改 `DMM_Res_R2K_Original` |
| `static DmmRCal_R200_Voltage_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:285` | 单击即 `UserParam.DMM_Res_R200_Voltage = DMM_Resistance_Voltage`，切 30K |
| `static DmmRCal_R2K_Voltage_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:302` | 单击即 `UserParam.DMM_Res_R2K_Voltage = DMM_Resistance_Voltage`，切 2K，提示"接200Ω 0.1%…" |
| `static DmmRCal_R200_Fitting_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:325` | 记 `Vol_Temp1`，`DMM_Res_R200 = DMM_Calc_R0_SinglePoint(DMM_Res_R200_Voltage, 200.0f, Vol_Temp1)`，切 30K |
| `static DmmRCal_R2K_Fitting_Main_handler(KeyEventMsg_t msg)` | `DMM_R_Calibrate.c:347` | 记 `Vol_Temp2`，`DMM_Res_R2K = DMM_Calc_R0_SinglePoint(DMM_Res_R2K_Voltage, 2000.0f, Vol_Temp2)`，保存并退出 |
| `static float DMM_Calc_R0_SinglePoint(float Vref, float Rx_std, float Vc_std)` | `DMM_R_Calibrate.c:372` | `R0 = Rx_std × (Vref − Vc_std) / Vc_std` |
| `DMM_R_Calibrate_Enter(void)` | `DMM_R_Calibrate.c:383` | 见对外接口（TIM8 PSC=0 / ARR=7199） |

### 动效挂接（Phase 4 第四批）

- 原点→电压（200Ω/2KΩ 均适用）、电压→测量阶段切换后调用 `Cal_ProgressPulse(1/2)`。
- 最终保存经 `Cal_SaveParamsChecked` 显示/停止忙碌 spinner；自动量程/档位切换时序未改。

## 四、依赖关系

- 外部声明（`DMM_R_Calibrate.c:12-15`，实现在 [DmmCoreTask](../Task/DmmCoreTask.md)，不属于本组件）：`DMM_ADC_Init`、`DMM_ADC_DeInit`、`CB_DMM_ADC_ConvCpltCallback`（只注册、不自实现）、`FormatFloatWithTenThousandth`
- 依赖：[DmmCoreTask](../Task/DmmCoreTask.md)（`DMM_ADC_Init/DeInit`、`CB_DMM_ADC_ConvCpltCallback`、`dmm_adc_raw_buf`、`DMM_Resistance_Voltage`、`FormatFloatWithTenThousandth`）、[SwitchManager](../Manager/SwitchManager.md)（`DMM_Res_Range_Ctrl`，内部有 `osDelay(20)`）、[UserDefineManage](../Manager/UserDefineManage.md)、[CalCommon](CalCommon.md)、[CalClamp](CalCommon.md)
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)
- 参数消费者：`DmmCoreTask.c:581-582`（`dmm_res_compute`）、`:913`（二极管档）、`:1711-1712`（零点）

## 五、约束与陷阱

### 1. 标定公式（三处必须一致）

校准写入（本文件）：

```
Vref  = DMM_Res_Rxxx_Voltage          空载电压（未接电阻）
Vc    = DMM_Resistance_Voltage        接标准电阻 Rx_std 时的读数
R0    = Rx_std × (Vref − Vc) / Vc
```

测量使用（`DmmCoreTask.c:581-582`）：

```c
float r_ref = (dmm_res_mode == DMM_RES_RANGE_2K) ? UserParam.DMM_Res_R200 : UserParam.DMM_Res_R2K;
float v_ref = (dmm_res_mode == DMM_RES_RANGE_2K) ? UserParam.DMM_Res_R200_Voltage : UserParam.DMM_Res_R2K_Voltage;
return r_ref * res_vol / (v_ref - res_vol);
```

| 参数 | 写入者 | 单位/含义 |
|---|---|---|
| `DMM_Res_R200_Original` / `DMM_Res_R2K_Original` | 编辑页 ±1 | int16 LSB，回调里 **加**到 ch3 过采样值上（`DmmCoreTask.c:1713-1714`） |
| `DMM_Res_R200_Voltage` / `DMM_Res_R2K_Voltage` | 空载页单击 | 伏特，**必须是在本档基准电阻下测的空载电压** |
| `DMM_Res_R200` / `DMM_Res_R2K` | 拟合页单击 | 欧姆，基准电阻实际值 |

- 注意**参数名与档位的错位**：`DMM_Res_R200` 对应 `DMM_RES_RANGE_2K`（200Ω 基准），`DMM_Res_R2K` 对应 `DMM_RES_RANGE_30K`（2KΩ 基准）。枚举名和结构体字段名都是"按档位量程/按基准电阻"混着写的（`SwitchManager.h:72-73`：`DMM_RES_RANGE_2K` = 200Ω 基准，满量程 2KΩ）。**读代码时只能以"哪个枚举决定哪两个参数"为准**，不能按名字推测。
- `DMM_Calc_R0_SinglePoint` **没有任何合法性检查**：`Vc_std` 为 0（表笔没接通/读数被 IIR 拖在 0）会直接 `/0` 得到 inf 并写进 `UserParam`，再经 `Cal_SaveParamsChecked` 落盘。这是本组件最大的单点风险。
- 校准结果 0.1% 的精度完全取决于标准电阻本身；校准仅用**单点 + 空载**两个点，不做过零点以外的线性度校验。

### 2. 每页只按一次、没有返回

- `R200_Voltage_Main` / `R2K_Voltage_Main` / `R200_Fitting_Main` / `R2K_Fitting_Main` 四个页面的 handler **按下即前进**（`DMM_R_Calibrate.c:287`、`303`、`326`、`348`），没有确认、没有重按、没有回退。
- 一旦某个空载电压在数值还在稳定时被存下，后续只能从头再来一遍整个流程。改页面前必须确认 `DMM_Resistance_Voltage` 的 IIR 已经稳定（`DmmCoreTask` 的 `dmm_iir_prime` 只在换档/换页后第一个样本直接取初值）。
- 最后一个页面在保存后**立即 `Calibrate_ReturnToMain()`**，然后才 `dmm_res_mode = DMM_RES_RANGE_2K` 恢复默认档（`DMM_R_Calibrate.c:365-366`，顺序是先返回后恢复）。

### 3. 档位切换

- 每次切档都要**同时**写 `dmm_res_mode` 与调用 `DMM_Res_Range_Ctrl()`：前者是软件语义（决定哪个 `_Voltage` 参与计算、哪个零点被用），后者改 GPIOE1/E2（`SwitchManager.c:175-184`，先双关再开目标档，末尾 `osDelay(20)`）。只改一个会让"存下来的电压"与"实际硬件档位"错配。
- 完整的档位序列：`2K(200Ω) → 30K(2KΩ) → 2K → 30K → 2K → 30K → … → 2K`；这是由参数名与枚举的错位决定的，`DMM_R_Calibrate.c:155`、`241`、`295`、`320`、`342`、`366` 共 6 处切档。
- `DmmRCal_R200_Origin_Main_handler` 切到 30K 是在**原点页**就切了（`155-156`），与"原点用哪一档"无关而是为了后续空载测量；改顺序会让空载电压跨档。

### 4. 溢出与量程（消费者侧）

- `dmm_res_compute` 里 `v_ref − res_vol` 为 0 时结果是 `inf`，悬空且 `v_ref` 也为 0 时是 `NaN`，两种都靠调用方按超量程处理（`DmmCoreTask.c:574-576`）。
- 校准时空载电压被存进 int16/float 参数表，`PARAM_TOTAL_BYTES = Param_Number × 4`，**每个参数固定 4 字节**；`DMM_Res_R200_Original` 虽声明 `int16_t` 但存储占 4 字节，新增参数必须按 4 字节对齐。

### 5. 显示与格式化

- `DMM_R_Calibrate.c:28` 的 `static float Vol_Temp1, Vol_Temp2` 带缩进写在文件作用域（不是函数内静态），是**跨页保存的暂存值**；不要改成立即释放的局部量，拟合页需要用到上一页的读数。
- 全部浮点显示走 `fmt_fixed` / `FormatFloatWithTenThousandth`，禁 `%f`。
- 提示文字 `DMM_R_Calibrate.c:317/339` 用了 `lcd_draw_string(..., 0)` 的最后一个参数（0 = 不透明覆盖？），与其它提示用 `1` 不同；若边框不重画会残留上一次提示。

### 6. 页面枚举与处理表

- `DmmRCalPage_e`（`DMM_R_Calibrate.c:33`）8 项与 `DmmRCalPage_handlers[]`（`59` 行）按指定初始化器绑定，`DmmRCal_Page_Num` 必须留在最后；枚举里 `R2K` 与 `R2k` 大小写混用（`DmmRCal_R2k_Origin_Main` vs `DmmRCal_R2K_Voltage_Main`），新增时注意与处理表名字逐字一致。

## 六、待确认

- `DMM_R_Calibrate.c:290` 与 `:306` 存空载电压时没有任何"数值是否合理"的判断（例如应在 1~3.3V 之间）；若在换档后的 `osDelay(20)` 内按下，可能存到切换过程的中间值。
- `DMM_R_Calibrate.c:317`、`:339` 的提示参数为 `0`（其余页为 `1`），语义未注明。
- `DMM_R_Calibrate.c:227` 注释写"切换到200Ω档原点校准"但实际进入的是 `DmmRCal_R200_Voltage_Main`（空载电压页），注释与实现不一致（无害，但会误导改动）。
- `DmmRCal_R2k_Origin_Main_handler` 进入 `R200_Voltage_Main` 时切到 2K 档，而 `R200_Voltage_Main` 单击后又切 30K，中间只隔一次按键——如果用户在看到提示前就按了，会有一次无效的档位往返。
