# 万用表核心任务（DmmCoreTask.c）

> 组件文档 | 源码路径：UserCode/Task/APP/ | 代码行数：1175 | 最后核对：`bd51f29`

## 一、总作用

万用表 APP 的全部业务：ADC1 三通道（电压/电流/电阻，TIM8 触发 + DMA）采集与滤波在**中断**里完成，本任务的线程循环只负责按键分发、静默停采看门狗和 50 ms 一次的 LCD 刷新。测量值换算、OL 判定、电阻自动量程、REL/HOLD、二极管/通断音都由本文件实现，硬件档位切换（继电器式 GPIO 开关）全部委托 [SwitchManager](../Manager/SwitchManager.md)（后文用 `[SwitchManager]` 指代）的 `DMM_Switch_Mode()` / `DMM_Res_Range_Ctrl()`。标定系数从 [UserDefineManage](../Manager/UserDefineManage.md)（后文 `[UserDefineManage]`）的 `UserParam` 读取。

量程：电压 **±36 V**、电流 **±2 A**、电阻 **2 KΩ / 30 KΩ 两档自动量程**（基准电阻实测为 200 Ω / 2 KΩ）、二极管 + 通断。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_DmmCoreTask` | 函数 | `APP/DmmCoreTask.c:136` | 任务体，入口先 `osThreadSuspend` 由 `Resume_DmmTask` 唤醒；由 `Core/Src/freertos.c:367` 创建（栈 512×4 B） |
| `Resume_DmmTask` | 函数 | `APP/DmmCoreTask.c:1262` | 进 APP：复位读数/页面/档位→`DMM_ADC_Init`→画界面→注册 ADC 回调→配 TIM8→启动 DMA→电压模式→恢复按键检测→唤醒任务 |
| `Suspend_DmmTask` | 函数 | `APP/DmmCoreTask.c:1322` | 退 APP：停蜂鸣→`DMM_Switch_Mode(Voltage)`→拉低 PC12→`DMM_ADC_DeInit`→挂起任务 |
| `DMM_ADC_Init` | 函数 | `APP/DmmCoreTask.c:871` | 配 ADC1 三通道扫描/DMA2_Stream4 环形；标定模块 `DMM_A_Calibrate.c:13`、`DMM_R_Calibrate.c:12` 也 extern 它复用 |
| `DMM_ADC_DeInit` | 函数 | `APP/DmmCoreTask.c:949` | 停 ADC/DMA（poll 100 ms）→DeInit ADC/GPIO/DMA |
| `CB_DMM_ADC_ConvCpltCallback` | 函数 | `APP/DmmCoreTask.c:1194` | ADC1 序列完成回调，**在中断上下文运行**；标定模块同样注册它（`DMM_A_Calibrate.c:74`） |
| `DMM_Draw_Mode_Boxes` | 函数 | `APP/DmmCoreTask.c:263` | 模式框批量/增量重绘（`new_idx==old_idx` 全量） |
| `FormatFloatWithThousandth` | 函数 | `APP/DmmCoreTask.c:331` | `fmt_fixed_ex` 包装：`±00.00` + 千分位 |
| `FormatFloatWithTenThousandth` | 函数 | `APP/DmmCoreTask.c:349` | `±0.000` + 万分位（电流/二极管电压） |
| `FormatFloatWithHundredth` | 函数 | `APP/DmmCoreTask.c:367` | `0000.0` + 百分位（电阻） |
| `FormatFloatWithTwoDigits` | 函数 | `APP/DmmCoreTask.c:385` | `00.00` + 千/万分位（30 KΩ 档） |
| `dmm_adc_raw_buf[600]` | 全局变量 (volatile) | `APP/DmmCoreTask.c:35` | DMA 目标缓冲，交错 3 通道 × 200 点 |
| `DMM_Voltage` / `DMM_Current` | 全局变量 (volatile) | `APP/DmmCoreTask.c:38-39` | 电压/电流实际值（V / A），每组样本更新一次 |
| `DMM_Resistance_Voltage` | 全局变量 (volatile) | `APP/DmmCoreTask.c:40` | 电阻/二极管档的**原始电压**（未除阻），电阻页与二极管页共用 |
| `DMM_Voltage_OL` / `DMM_Current_OL` | 全局变量 (volatile) | `APP/DmmCoreTask.c:89-90` | 中断里置位的超量程标志（不复位，每次采样重算） |
| `dmm_current_page` | 全局变量 | `APP/DmmCoreTask.c:72` | 当前页面（`DMM_AppPage_t`，0 电压 / 1 电流 / 2 电阻 / 3 二极管） |
| `dmm_res_mode` | 全局变量 (volatile) | `APP/DmmCoreTask.c:86` | 当前电阻档（`DMM_Res_RangeTypeDef`，见 `[SwitchManager]` 头文件）；`DMM_R_Calibrate.c`/回调里都直接读它 |
| `dmm_iir_prime` | 全局变量 (volatile) | `APP/DmmCoreTask.c:93` | 置位后下一个样本直接当 IIR 初值（换档/换页/停采重启） |
| `dmm_block_count` | 全局变量 (volatile) | `APP/DmmCoreTask.c:96` | 每完成一块采集 +1，供停采看门狗 |
| `DMM_Keymsg`, `dps_time_count` | 全局变量 | `APP/DmmCoreTask.c:60-61` | 按键缓存与 10 ms 刷新计数（未加 static，全局可见） |

## 三、函数表

### 3.1 采集与测量（中断上下文为主）

| 函数 | 位置 | 作用 |
|---|---|---|
| `void DMM_ADC_Init(void)` | `APP/DmmCoreTask.c:871` | ADC1：PCLK/2、12 bit、扫描 3 通道、`T8_TRGO` 上升沿触发、采样 480 周期；通道 2/1/0 = PA2 电压 / PA1 电流 / PA0 电阻，Rank 1/2/3；DMA2_Stream4 Ch0、半字、**环形**、高优先级，并 `__HAL_LINKDMA` |
| `void DMM_ADC_DeInit(void)` | `APP/DmmCoreTask.c:949` | Stop→Stop_DMA→`HAL_DMA_PollForTransfer(100 ms)`→ADC DeInit→关 ADC1 时钟→GPIOA0/1/2 DeInit→DMA DeInit |
| `static bool dmm_start_capture(void)` | `APP/DmmCoreTask.c:766` | 先 `HAL_ADC_Stop_DMA` + 清 `EOC|OVR`，再 `HAL_ADC_Start_DMA(600)`；失败再 Stop/Start 一次；流 BUSY 时 HAL 直接返回 HAL_BUSY 不做任何事，所以必须先 Stop |
| `void CB_DMM_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)` | `APP/DmmCoreTask.c:1194` | 每块 600 点的核心算法：`AdcTim_OFF`→三通道极值剔除求和→14 bit 换算→偏置/校准→OL 判定→电阻零点→IIR→`dmm_block_count++`→`AdcTim_ON`（详见 3.6） |
| `static uint32_t trimmed_sum_stride(const volatile uint16_t *base, uint16_t stride, uint16_t n)` | `APP/DmmCoreTask.c:992` | 步长 `stride` 遍历交错的 n 个样本，用 4 槽插入表维护最小/最大各 4 个，返回 **n−8 个中间样本之和**；只做整数比较，不占栈（替代旧的 200 点拷贝 + qsort，省 1.2 KB 中断栈与约 1.3 ms） |
| `static float iir_filter(float current_val, float prev_val, float alpha)` | `APP/DmmCoreTask.c:979` | `y = αx + (1−α)y`，三通道 α 均为 `0.1f`（`APP/DmmCoreTask.c:962-964`） |

### 3.2 量程与算法

| 函数 | 位置 | 作用 |
|---|---|---|
| `static float dmm_res_compute(float res_vol)` | `APP/DmmCoreTask.c:464` | `R = r_ref × Vx / (Vref − Vx)`；2 KΩ 档取 `DMM_Res_R200`/`DMM_Res_R200_Voltage`，30 KΩ 档取 `DMM_Res_R2K`/`DMM_Res_R2K_Voltage`。`Vref−Vx=0` 得 inf、二者皆 0 得 NaN，交给调用方当 OL |
| `static bool dmm_res_autorange(float res)` | `APP/DmmCoreTask.c:568` | 自动量程判据：2 KΩ 档 **res > 1800 Ω 升 30 KΩ**；30 KΩ 档 **res < 180 Ω 降 2 KΩ**；NaN 不切档；切了档返回 true，本帧不画 |
| `static void dmm_switch_res_range(DMM_Res_RangeTypeDef range)` | `APP/DmmCoreTask.c:656` | 同档直接返回；否则写 `dmm_res_mode`→`DMM_Res_Range_Ctrl(range)`（内含 20 ms 稳定延时）→`dmm_iir_prime=true`→清数据区→重画单位→启动量程框脉冲提示 |
| `static void dmm_rel_toggle(void)` | `APP/DmmCoreTask.c:522` | MODE 键：关 REL，或按当前页取基准值（电压/电流/电阻计算值）；二极管档与 NaN/inf/>1e9 基准只响蜂鸣不进入 REL |

### 3.3 页面与显示

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_goto_page(DMM_AppPage_t page)` | `APP/DmmCoreTask.c:938` | 换页：清 REL、关 HOLD、按页调 `DMM_Switch_Mode`（电阻页再 `DMM_Res_Range_Ctrl(dmm_res_mode)`，二极管页强制 `DMM_RES_RANGE_30K`，即 2 KΩ 基准）→`dmm_iir_prime=true`→模式框启动 120ms 选中过渡/量程标签/REL 指示/数据区/单位重画 |
| `static void dmm_common_page_handler(KeyEventMsg_t msg)` | `APP/DmmCoreTask.c:953` | 四页共用按键：编码器右/左 = 下一页/上一页（首尾循环）、SET 单击 = HOLD 翻转、MODE 单击 = REL、编码器长按 = 压 `APP_HOME` 进 `AppSwitchQueueHandle`（超时 10 tick） |
| `static void DrawDmmMainBasicElement(void)` | `APP/DmmCoreTask.c:364` | 画背景/顶栏/模式框/量程标签/REL/HOLD 框/默认读数，HOLD 默认暗色 |
| `static void DMM_Draw_Single_Box(uint8_t idx, uint8_t is_selected)` | `APP/DmmCoreTask.c:247` | 单个模式框静态终态（宽 68、高 43、圆角 8，x 步进 76）；实际画色由 `dmm_draw_mode_box_colors()` 完成，选中态边框画成填充色（视觉无边框） |
| `void DMM_Draw_Mode_Boxes(uint8_t new_idx, uint8_t old_idx)` | `APP/DmmCoreTask.c:263` | `new_idx>3` 直接返回；相等则重画 4 个，否则只重画旧/新两个 |
| `static void Hold_ctrl(bool is_hold)` | `APP/DmmCoreTask.c:349` | 写 `Is_Refresh_On` 并重画 HOLD 字样（红 0xe22c / 暗 0xad55） |
| `static void dmm_clear_data_area(void)` | `APP/DmmCoreTask.c:470` | 擦数据区矩形，并把 4 个 OL 标志与 8 个影子串置失效——**否则新页面首帧会被去重逻辑跳过，屏幕只剩底色** |
| `static void dmm_redraw_units(void)` | `APP/DmmCoreTask.c:493` | 按页面补画单位；电阻 30 KΩ 档额外在 (288,110) 画 "K"；二极管页写 `dio_unit_shown='V'` |
| `static void dmm_draw_range_label(void)` | `APP/DmmCoreTask.c:609` | 左上角 70×24 框内居中显示量程：电压 "36V"、电流 "2A"（**不带小数点**，字体无 '.'）、电阻/二极管 "AUTO" |
| `static void dmm_draw_rel_indicator(void)` | `APP/DmmCoreTask.c:617` | 先清 (132,44)-(240,68)，REL 打开时画红 "REL" |
| `static bool dmm_take_text(char *shadow, uint8_t size, const char *text)` | `APP/DmmCoreTask.c:520` | 与影子串比较，不同则更新影子串并返回 true（调用方重画） |

### 3.3.1 模式框选中动效（Phase 4 第二批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_draw_mode_box_colors(uint8_t idx, uint16_t bg, uint16_t fg, uint16_t border)` | `APP/DmmCoreTask.c:237` | 按指定三种颜色画一个模式框；供静态终态与动画帧复用 |
| `static void dmm_mode_anim_stop(void)` | `APP/DmmCoreTask.c:292` | 停止并清状态；`DMM_Draw_Mode_Boxes` 开头调用，整页/增量静态重画前先停 |
| `static void dmm_mode_anim_finish(void)` | `APP/DmmCoreTask.c:298` | 旧框画未选中、新框画选中终态 |
| `static void dmm_mode_anim_start(int from, int to, uint32_t now_ms)` | `APP/DmmCoreTask.c:313` | 启动 120ms、20ms/步过渡；`dmm_goto_page` 使用 |
| `static void dmm_mode_anim_tick(uint32_t now_ms)` | `APP/DmmCoreTask.c:329` | 每轮 Poll；旧框填充/文字/边框→未选中色，新框反向→选中色 |

- 选中填充 `0x3c38`、未选中填充 `0x1908`、边框 `0x21aa`；文字由白 `0xFFFF` 渐变到灰 `0x8c51`。
- tick 在 `Start_DmmCoreTask` 主循环末尾调用；动画只重画旧/新两个 68×43 圆角框，不重画数据区。

### 3.3.2 自动量程换档提示（Phase 4 第三批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_draw_range_label_colors(uint16_t text_color, uint16_t border_color)` | `APP/DmmCoreTask.c:555` | 以指定文字/边框色画量程框（背景固定 `0x1908`）；静态与动画帧共用 |
| `static void dmm_range_anim_stop(void)` | `APP/DmmCoreTask.c:588` | 停止换档提示；`dmm_draw_range_label`/整页重画前调用 |
| `static void dmm_range_anim_start(uint32_t now_ms)` | `APP/DmmCoreTask.c:592` | 立即画强调色并启动 150ms、20ms/步脉冲 |
| `static void dmm_range_anim_tick(uint32_t now_ms)` | `APP/DmmCoreTask.c:597` | 文字 `0x3c38→0xFFFF`、边框 `0x3c38→0x21aa` 插值 |
| `static void dmm_draw_range_label(void)` | `APP/DmmCoreTask.c:609` | 静态量程框入口：先停换档动画，再画普通色 |

- 只有 `dmm_switch_res_range` 真正换档时启动脉冲；页面切换/整页重画直接画静态终态。
- 提示只改 70×24 量程框的文字与边框，不动读数、数据区或硬件切档流程。

### 3.4 各页刷新（数值 → 屏幕）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Refresh_Voltage(float Voltage)` | `APP/DmmCoreTask.c:659` | `DMM_Voltage_OL`→画"OL"；否则减 REL 基准→`±00.00`+千分位→影子串未变则不画 |
| `static void Refresh_Curerrent(float Current)` | `APP/DmmCoreTask.c:694` | 同上，格式 `±0.000`+万分位，OL 来自 `DMM_Current_OL` |
| `static void Refresh_Resistance(float Res_Vol)` | `APP/DmmCoreTask.c:729` | `dmm_res_compute`→`dmm_res_autorange`（切档则返回）→OL 判据 → REL → 2 KΩ 档 `0000.0`+百分位；30 KΩ 档 `R/1000` 的 `00.00`+千/万分位 |
| `static void Refresh_Diode(float Diode_Vol)` | `APP/DmmCoreTask.c:828` | `V>1.0` 画 OL；否则用 2 KΩ 基准参数算等效电阻，30 Ω 进 / 33 Ω 出迟滞判定通断：短路时画电阻+Ω 且每帧 `StartBeezer(110)` 续响，否则画二极管电压+V |

### 3.5 收发与配置

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Start_DmmCoreTask(void *argument)` | `APP/DmmCoreTask.c:136` | 先自挂起；循环：`dps_time_count++`→队列取 1 条按键分发→停采看门狗→`dps_time_count>5`（约 50 ms）刷新当前页→模式框与换档提示 tick→`osDelay(10)` |
| `void Resume_DmmTask(void)` | `APP/DmmCoreTask.c:1262` | 见接口表；TIM8 设 `PSC=0`、`ARR=7199`（8.4 MHz/7200 ≈ **精确 1166.67 Hz**，与注释"20 kHz"不符，见待确认） |
| `void Suspend_DmmTask(void)` | `APP/DmmCoreTask.c:1322` | 见接口表 |

### 3.6 测量算法（回调内流水线，`APP/DmmCoreTask.c:1041-1099`）

1. **停触发**：`AdcTim_OFF()` 停 TIM8，回调期间不再有新触发。
2. **求和去极值**：三个通道各 200 点，`trimmed_sum_stride(&buf[0/1/2], 3, 200)` 各去掉最小 4、最大 4，剩 192 点和。
3. **过采样到 14 bit**：`(sum >> 2) / 12`。192×4095/12 = 65520（>>2 后 16380），即 `14bit = (12bit × 4) × (192/192) / 4`，**12 bit 码值 ×4 的等效值，中点 8192 对应 0 V/0 A**。
4. **电压校准**：`temp = ch1 − (8192 − DMM_Voltage_Original)`；`V = temp × (3.3/16383) × (temp≥0 ? DMM_Voltage_Factor_R : DMM_Voltage_Factor_B)`——正负半轴各用一套倍率。
5. **电流校准**：`temp = ch2 − (8192 + DMM_Current_Original)`；`I = temp × (3.3/16383) × DMM_Current_Factor`（注意电压用减、电流用加，零点符号相反）。
6. **OL 判定（电压）**：`ch1 ≤ 20` 或 `ch1 ≥ 16360`（12 bit 削顶 0/4095 → 过采样 0/16380）或 `|V| > 36.5`；**电流**同理：`ch2` 同样门限或 `|I| > 2.05`。
7. **电阻零点**：`use_2k_ref = (页面==二极管) || (dmm_res_mode==DMM_RES_RANGE_30K)`，取 `DMM_Res_R2K_Original` 否则 `DMM_Res_R200_Original`；`Vres = (ch3 + res_original) × (3.3/16383)`（零点**加**）。
8. **IIR**：`dmm_iir_prime` 为真时三个通道直接用原始值作初值；否则 α=0.1 一阶低通，再回存 `iir_prev_*`。
9. **计数/恢复触发**：`dmm_block_count++`、`AdcTim_ON()`。

## 四、依赖关系

- 依赖：`[SwitchManager]`（`DMM_Switch_Mode`、`DMM_Res_Range_Ctrl`、`AdcTim_ON/OFF` 宏 = `HAL_TIM_Base_Start/Stop(&htim8)`，`SwitchManager.h:23-24`）；`[UserDefineManage]`（`DMM_Voltage_Original/Factor_R/Factor_B`、`DMM_Current_Original/Factor`、`DMM_Res_R200* / DMM_Res_R2K*`）；`fmt_fixed_ex`/`fmt_fixed_unit`（`format.h`）；`lcd_draw_*`（LCD 驱动，字模走 SPI Flash）；`StartBeezer`（`IndevDetectTask.c:75`，发 `BeezerQueueHandle`）；[gui_anim](../Gui/gui_anim.md)（模式框选中过渡）。
- 被依赖：`PageSelectTask`（`PageSelectTask.c` 的 `SuspendTask/ResumeTask`，APP_DMM）；`DMM_A_Calibrate.c` / `DMM_R_Calibrate.c` / `DMM_V_Calibrate.c` 复用 `DMM_ADC_Init/DeInit`、回调、`dmm_adc_raw_buf`、`dmm_res_mode`。
- 外设：ADC1（PA0/1/2）、DMA2_Stream4 Ch0、TIM8（与 DPS/DSO/标定共用，谁在跑谁持有）、GPIOC12（退出时强制拉低关电压档）。

## 五、约束与陷阱

- **电压/电流没有硬件档位**：`DMM_VOLTAGE_RANGE 36.0f`/`DMM_CURRENT_RANGE 2.0f`（`APP/DmmCoreTask.c:17-18`）只是显示与 OL 判据，界面上写 "AUTO" 仅电阻/二极管成立（`APP/DmmCoreTask.c:609` 注释已说明）。
- **电阻档枚举按满量程命名**：`DMM_RES_RANGE_2K` = 200 Ω 基准、满量程 2 KΩ；`DMM_RES_RANGE_30K` = 2 KΩ 基准、满量程 30 KΩ（`SwitchManager.h:72-73`）。改枚举顺序会让界面标签与硬件基准错位。
- **自动量程回差**：升档 1800 Ω、降档 180 Ω（`APP/DmmCoreTask.c:572-579`），比值 10 倍 = 两档满量程比，**不要在 2K 档提高于 2000 的升档门限**，否则 2K 档先报 OL 再升档；也不要缩小上下门限差，否则边界来回切。
- **OL 门限与量程的关系**：ADC 削顶门限（20/16360）必须比"校准后超量程门限"更早触发，两者都在 `APP/DmmCoreTask.c:1066-1071`；改 `DMM_VOLTAGE_RANGE` 必须同步改 +0.5 V / +0.05 A 的余量，否则显示量程与 OL 点不一致。
- **电阻 OL** 在任务侧判定：`!(Res ≥ 0) || Res > full_scale`（2 KΩ 档 2000、30 KΩ 档 30000，`APP/DmmCoreTask.c:666-667`）；NaN（悬空且 Vref=0）等同 OL。
- **换档必须 20 ms 稳定**：`DMM_Res_Range_Ctrl` 内部 `osDelay(20)`（`SwitchManager.c` 内），它在**任务上下文**被 `dmm_switch_res_range` 调用——**不能在 ADC 回调里切档**。
- **换档/换页后必须置 `dmm_iir_prime`**（`APP/DmmCoreTask.c:556`、`816`、`152`），否则 α=0.1 需要约 25 块才能爬到新值。
- **停采看门狗 200 ms**：`dmm_block_count` 200 ms 不增就重启采集并 `AdcTim_ON`（`APP/DmmCoreTask.c:147-156`）。ADC OVR/DMA 出错后 HAL 不会自恢复；删掉它整表会定格在最后一帧。
- **回调里不能有浮点以外的大开销**：`trimmed_sum_stride` 零栈占用是硬要求（回调跑在 DMA 中断，DMM 线程栈只有 512×4 B）；曾因 3×200 点拷贝 + qsort 需要 1.2 KB 中断栈。
- **回调里不要 `osDelay`/取互斥锁**；只写 `DMM_Voltage/DMM_Current/DMM_Resistance_Voltage/DMM_*`OL`/`dmm_block_count` 这几个 volatile。
- **两端不再二次校准/钳位**：`dmm_res_compute` 除零会产生 inf，`Refresh_Diode` 计算短路电阻时未做 inf 保护，**不能在分母上再加 `+0.0f` 等改写**——现有行为依赖 OL/迟滞分支兜底。
- **HOLD 只停显示**：`Is_Refresh_On=false` 时采集与 IIR 照常运行（`APP/DmmCoreTask.c:160`），恢复时立即显示当前值而非保留值。
- **REL 换页自动清除**（`APP/DmmCoreTask.c:791`），并记录 `dmm_rel_page`，防止跨页套用差值；基准为 NaN/inf/>1e9 时拒绝。
- **数据区被擦除时必须让影子串 + OL 标志都失效**（`dmm_clear_data_area`），否则新帧被去重跳过 → 只剩底色。
- **字体限制**：量程标签用 `JetBrainsMono14x18`，字符表无 '.'，电流量程必须格式化为整数（`APP/DmmCoreTask.c:484`）；所有数字用 `fmt_fixed_ex` 定点格式化，**全工程禁 `printf("%f")`**。
- **字形缓存只有 6144 B**，`DIN_Medium32x48` 每字模 1536 B，整串重画要重读 SPI Flash（`APP/DmmCoreTask.c:103-104`）——刷新必须走影子串去重。
- **退出顺序**：`Suspend_DmmTask` 先 `DMM_Switch_Mode(Dmm_Mode_Voltage)` 再把 PC12 拉低，相当于"电压模式后再关电压档"；直连 `HAL_GPIO_WritePin(GPIOC, 12, RESET)` 是因为 `DMM_Switch_Mode` 没有"全关"态。
- **二极管/通断固定 2 KΩ 基准**：`dmm_goto_page` 里 `DMM_Res_Range_Ctrl(DMM_RES_RANGE_30K)`（`APP/DmmCoreTask.c:809`），`Refresh_Diode` 也只用 `DMM_Res_R2K*` 参数；两者必须保持一致，否则通断门限整体偏移。
- **通断迟滞 30/33 Ω**（`APP/DmmCoreTask.c:726-730`），短路时每帧 `StartBeezer(110)` 续响——蜂鸣时间单位是 ms，内部按 `time/10+1` 换算成 10 ms tick。
- **IIR 系数 0.1/0.1/0.1**（`APP/DmmCoreTask.c:962-964`）与 50 ms 刷新节拍共同决定读数响应（约 0.8~1 s 稳定），改刷新率不影响滤波速度。
- **模式框选中动画由 `Start_DmmCoreTask` 每轮 tick**（`dmm_mode_anim_tick`）；`DMM_Draw_Mode_Boxes` 开头会停止动画，`dmm_goto_page` 不再直接静态重画模式框。改页面切换流程时不要绕过动画，否则会与动画帧抢同一块区域。
- **换档提示只在 `dmm_switch_res_range` 启动**（`dmm_range_anim_start`）；`dmm_draw_range_label` 是全量/页面重画入口，必须先停动画再画静态终态。量程框脉冲只改文字/边框，不得阻塞或改变 `DMM_Res_Range_Ctrl` 的切档时序。

## 六、待确认

- **TIM8 触发频率与注释矛盾**：`Resume_DmmTask` 注释写"20 kHz 触发，100 次/秒有效数据"（`APP/DmmCoreTask.c:1147`），实际 `PSC=0, ARR=7199`，TIM8 时钟 8.4 MHz（APB2 84 MHz、定时器 ×2 见 `main.c` 时钟树），触发 = 1166.67 Hz → 每块 600 点 ≈ **512 ms** 一块；若真是 100 块/秒，200 ms 看门狗与"50 ms 刷新"的关系会完全不同。按实现推算是 512 ms 一块。
- **过采样换算**：`(sum>>2)/12` 的注释写"192 点求和后 /12"、"中点 8192"，但 `192 × 4096 = 786432`，除 48 才等于 16384；当前算式单位上等于"12 bit 码值 ×4"（中点 8192 对），注释的推导过程与算式对不上，但结果与 14 bit 语义一致，暂按"等效 14 bit"理解。
- `dmm_adc_raw_buf` 是 DMA 环形目标，但环形模式下 DMA 位置与回调读数之间没有同步（回调里停 TIM8 后读到的可能是上一块），属既有设计，未改动。
- `Refresh_Diode` 在 `Diode_Vol` 恰好等于 `DMM_Res_R2K_Voltage` 时会 inf，随后 `Res > 33` 判为非短路，界面上显示 inf 电阻；概率极低，未处理。
- `dmm_goto_page` 注释"二极管/通断用 2KΩ 基准测微小电阻"与传参 `DMM_RES_RANGE_30K`（= 2 KΩ 基准）一致，但同页电阻页用的是"当前档位"，从二极管页切到电阻页会保留 2 KΩ 基准，靠自动量程再判断。
