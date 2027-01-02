# DMM_V_Calibrate（DMM_V_Calibrate.c、DMM_V_Calibrate.h）

> 组件文档 | 代码行数：416（DMM_V_Calibrate.c 407 / DMM_V_Calibrate.h 9） | 最后核对：`bd51f29`

## 一、总作用

它是**万用表电压档的校准页**，按"原点 → 正接 → 反接"三段，用外部已知电压手动标定 3 个参数：零点 `DMM_Voltage_Original`、正向分压系数 `DMM_Voltage_Factor_R`、反向分压系数 `DMM_Voltage_Factor_B`。

为什么正反要分开：电压前端是差分放大器进 14 位过采样 ADC，红/黑表笔各走一路分压比例略有差异，回调里按读书的正负选系数（`DmmCoreTask.c:1693-1695`）。校准页同样没有自动取点或拟合，全部由人眼对照外部源按 ±1 / ±0.01。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DMM_V_Calibrate_Enter(void)` | 函数 | `DMM_V_Calibrate.h:7` | 进页：画首页、`DMM_ADC_Init`、注册 `CB_DMM_ADC_ConvCpltCallback`、600 点 DMA、TIM8 设 20kHz、切 `Dmm_Mode_Voltage` |
| `DMM_V_Calibrate_Refresh(void)` | 函数 | `DMM_V_Calibrate.h:8` | `FormatFloatWithThousandth(DMM_Voltage, ...)` 分两段画到 (41,90) 与 (234,90)（第 3 位小数单独画） |
| `dmm_v_cal_handler(KeyEventMsg_t msg)` | 函数 | `DMM_V_Calibrate.h:6` | 按键分发到 `DmmVCalPage_handlers[DmmVCal_Page_Current]` |

跨文件可见的**全局变量**：无。读写的外部变量为 `dmm_adc_raw_buf[600]`、`DMM_Voltage`（[DmmCoreTask](../Task/DmmCoreTask.md)）。

状态机（6 页）：

```
DmmVCal_Origin_Main   ─> Origin_Edit   （±1 改 DMM_Voltage_Original）
       └─下一步─> DmmVCal_Positive_Main ─> Positive_Edit（±0.01 改 DMM_Voltage_Factor_R）
                       └─下一步─> DmmVCal_Negative_Main ─> Negative_Edit（±0.01 改 DMM_Voltage_Factor_B）
                                        └─下一步─> Cal_SaveParamsChecked + ReturnToMain
                                                   + DMM_Switch_Mode(Voltage)
                                                   + PC12 拉低（关电压档硬件）+ DMM_ADC_DeInit
```

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static DrawDmmVCalibratePage(void)` | `DMM_V_Calibrate.c:31` | 画整屏：顶栏"电压表校准"、三段进度（原点/正接/反接）、数据区 `+00.00` + 末位 `0`、提示"请短接表笔，使数值接近0。"、原点编辑框、下一步 |
| `DMM_V_Calibrate_Refresh(void)` | `DMM_V_Calibrate.c:72` | 刷新读数：主串与末尾的小数位用同一函数拆成两段画 |
| `dmm_v_cal_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:114` | 查表分发 |
| `static DmmVCal_Origin_Main_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:121` | 焦点循环；选下一步时切到正接页，重绘提示与"正接系数:"、按 `DMM_Voltage_Factor_R` 格式化、高亮进度条 |
| `static DmmVCal_Origin_Edit_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:191` | ±1 改 `DMM_Voltage_Original`（`cal_clamp_i16`） |
| `static DmmVCal_Positive_Main_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:218` | 焦点循环；选下一步切到反接页，提示改为"测已知负电压…"、编辑框换成 `DMM_Voltage_Factor_B` |
| `static DmmVCal_Positive_Edit_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:285` | ±0.01 改 `DMM_Voltage_Factor_R`（`cal_clamp_f`） |
| `static DmmVCal_Negative_Main_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:312` | 焦点循环；选下一步即**完成校准**：保存、返回主页、切电压模式、关硬件、反初始化 ADC |
| `static DmmVCal_Negative_Edit_handler(KeyEventMsg_t msg)` | `DMM_V_Calibrate.c:364` | ±0.01 改 `DMM_Voltage_Factor_B` |
| `DMM_V_Calibrate_Enter(void)` | `DMM_V_Calibrate.c:390` | 见对外接口；注意 TIM8 这里是 **PSC=0 / ARR=7199（20kHz）**，与 DPS/DSO 的 64kHz 不同 |

### 动效挂接（Phase 4 第四批）

- 原点→正接、正接→反接阶段切换后调用 `Cal_ProgressPulse(1/2)`。
- 保存路径经 `Cal_SaveParamsChecked` 自动显示/停止忙碌 spinner；`DmmVCal_Page_Current` 仍由按键处理同步更新。

## 四、依赖关系

- 外部声明（`DMM_V_Calibrate.c:13-17`，实现在 [DmmCoreTask](../Task/DmmCoreTask.md)，不属于本组件）：`DMM_ADC_Init`、`DMM_ADC_DeInit`、`CB_DMM_ADC_ConvCpltCallback`（ADC 中断回调本文件只注册、不自实现）、`FormatFloatWithThousandth`；另有 `FormatFloatWithTwoDigits` 声明了但本文件未使用
- 依赖：[DmmCoreTask](../Task/DmmCoreTask.md)（`DMM_ADC_Init` / `DMM_ADC_DeInit` / `CB_DMM_ADC_ConvCpltCallback` / `dmm_adc_raw_buf` / `DMM_Voltage` / `FormatFloatWithThousandth`）、[SwitchManager](../Manager/SwitchManager.md)（`DMM_Switch_Mode`）、[UserDefineManage](../Manager/UserDefineManage.md)、[CalCommon](CalCommon.md)、[CalClamp](CalCommon.md)
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)
- 参数消费者：`DmmCoreTask.c:1693-1695`

## 五、约束与陷阱

### 1. 字段与公式

回调里的实际计算（`DmmCoreTask.c:1693-1695`）：

```c
int32_t temp1 = (int32_t)ch1_14bit - (8192 - UserParam.DMM_Voltage_Original);
float raw_voltage = (float)temp1 * (3.3f / 16383.0f) *
                    (temp1 >= 0 ? UserParam.DMM_Voltage_Factor_R : UserParam.DMM_Voltage_Factor_B);
```

| 参数 | 写入者 | 作用形式 |
|---|---|---|
| `DMM_Voltage_Original` | 编辑页 ±1 | **注意符号**：零点是以 `8192 − Original` 减掉的，正值表示"显示读数会变小" |
| `DMM_Voltage_Factor_R` | 编辑页 ±0.01 | `temp1 ≥ 0` 时的乘数，即实际电压 = ADC 电压 × R |
| `DMM_Voltage_Factor_B` | 编辑页 ±0.01 | `temp1 < 0` 时的乘数，负数读数也乘这个正数（符号由 `temp1` 自带） |

- **`:1056` 与 `:1060` 的零点符号故意不同**：电压是 `8192 − Original`，电流（`DMM_A_Calibrate`）是 `8192 + Original`。改任何一边都要先确认另一边的约定，不要"统一"。
- 14 位中点 8192 与满量程 16383 是硬编码常量，必须与 `CB_DMM_ADC_ConvCpltCallback` 的过采样倍数一致（`sum >> 2 / 12`，192 点求和）；改过采样参数会让这里的 8192/16383 失效。
- 系数是**人为在正负两侧各标一次**的单点乘法，不是 `y=kx+b`：截距由 Original 承担，斜率由 R/B 承担，两者独立调节。
- 出厂默认 R/B 都是 22.36（47K+2.2K 分压），限幅 0.1..200 覆盖了这个数量级；限幅到 20 之类会误夹。

### 2. 退出必须做完四件事

`DMM_V_Calibrate.c:331-340` 的顺序不能乱：

1. `Cal_SaveParamsChecked()`（失败也继续）
2. `Calibrate_ReturnToMain()`（恢复 IndevDetectTask）
3. `DMM_Switch_Mode(Dmm_Mode_Voltage)` + `HAL_GPIO_WritePin(GPIOC, GPIO_PIN_12, GPIO_PIN_RESET)` 关电压档硬件
4. `DMM_ADC_DeInit()`

漏掉第 3 步会让电压档继电器/模拟开关一直吸合，漏掉第 4 步会让 ADC + DMA 继续往 `dmm_adc_raw_buf` 写而无人消费。

### 3. ADC 与定时器

- `HAL_ADC_Start_DMA(&hadc1, 600)` + TIM8 20kHz：三个通道在交错缓冲里**隔 0/1/2 个半字**（电压在这个校准页只用到 ch1，但缓冲是三通道复用的）。
- `AdcTim_OFF()` 必须在 `HAL_ADC_Start_DMA` 之前（`DMM_V_Calibrate.c:398`），否则启动瞬间就会丢触发。
- 刷新里 `FormatFloatWithThousandth` 的缓存 `DMM_V_Vol_formatted_buf[8]` / `...[2]` 是**恰好够用**的大小（`±00.00` + `\0` = 8；小数位 + `\0` = 2），加一位小数就要同步加长，否则截断。

### 4. 显示与格式化

- 全部浮点显示走 `fmt_fixed` / `FormatFloatWithThousandth`，**全工程禁 `printf("%f")`**。整型打印用 `PRId16` 配 `"%+03"`（`DMM_V_Calibrate.c:63` 等）。
- 编辑系数用 `fmt_fixed(..., DMM_Voltage_Factor_R, 2, 5, FMT_ZERO_PAD)`：**2 位小数、5 字符宽**。改成 3 位小数会超出 (110..186) 编辑框。
- `DMM_V_Calibrate.c:28` 的 `DMM_V_Vol_thousandth_buf[2]` 在 `FormatFloatWithThousandth` 里当作"第 3 位小数"，单独画在 (234,90)。

### 5. 页面枚举与处理表

- `DmmVCalPage_e`（`DMM_V_Calibrate.c:80`）6 项与 `DmmVCalPage_handlers[]`（`103` 行）按指定初始化器绑定，`DmmVCal_Page_Num` 必须留在最后。
- 与 DMM_A 不同，本文件的焦点变量都带 `static`（`DmmVCal_Origin_Page_current` 等）。

## 六、待确认

- 提示文字"测已知正电压/负电压"没有给出具体电压值，而分压系数是纯比例项，理论上换个电压值结果一样；但若与 `DMM_VOLTAGE_RANGE`（±36V）相差太大，ADC 有效位数不足会让误差放大，代码里没有任何提示或复核。
- 零点要求"短接表笔"，但校正点在 8192 而非 0；对差分输入来说短接后输出应是 `8192 + 残余失调`，`8192 − Original` 的符号取向只有实测才能确认。
- `DMM_V_Calibrate.c:337` 拉低的 `GPIOC / GPIO_PIN_12` 在其他文件里出现该引脚时要确认语义一致（推测是电压档分压网络的使能）。
- 本页与 `DMM_A_Calibrate` / `DMM_R_Calibrate` 都在退出时 `DMM_ADC_DeInit()`，但三者的进入都调用 `DMM_ADC_Init()`；`DMM_ADC_Init` 是否幂等（重复初始化是否会重复注册回调）需要看 `DmmCoreTask` 的实现。
