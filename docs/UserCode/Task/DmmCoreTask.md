# 万用表核心任务（DmmCoreTask.c）

> 组件文档 | 源码路径：UserCode/Task/APP/ | 代码行数：1814 | 最后核对：2027-01-02（工作区，基线 0351e75；远程遥测/控制曾在此前实机验证，本轮更新 5 s 设备端曲线（100 点/20Hz、坐标轴）与布局尚未上板验证）

## 一、总作用

万用表 APP 的全部业务：ADC1 三通道（电压/电流/电阻，TIM8 触发 + DMA）采集与滤波在**中断**里完成，本任务的线程循环只负责按键分发、静默停采看门狗和 50 ms 一次的 LCD 刷新。测量值换算、OL 判定、电阻自动量程、REL/HOLD、二极管/通断音都由本文件实现，硬件档位切换（继电器式 GPIO 开关）全部委托 [SwitchManager](../Manager/SwitchManager.md)（后文用 `[SwitchManager]` 指代）的 `DMM_Switch_Mode()` / `DMM_Res_Range_Ctrl()`。标定系数从 [UserDefineManage](../Manager/UserDefineManage.md)（后文 `[UserDefineManage]`）的 `UserParam` 读取。

量程：电压 **±36 V**、电流 **±2 A**、电阻 **2 KΩ / 30 KΩ 两档自动量程**（基准电阻实测为 200 Ω / 2 KΩ）、二极管 + 通断。

2027-01-02 新增上位机远程能力：`DMM_Remote_GetStatus`（只读主读数/页面/HOLD/REL/量程/OL/短路）与 `DMM_Remote_SetPage/SetHold/ToggleRel`。控制请求经 DMM 任务上下文内的单槽邮箱 `Dmm_Remote_Service` 执行，要求 `RunningApp==APP_DMM`；HOLD 仍只冻结设备显示刷新，遥测返回最近一次测量值（不是冻结瞬间的显示值）；换页会关闭 HOLD 并清除 REL；二极管页不支持 REL。

2027-01-02 更新界面布局：读数区压缩到 y=78..138，下方新增 y=142..183 的 5 s 曲线框，模式选择框保持 y=186..229；曲线每 50 ms 采样一个显示值（含 REL、电阻量程/二极管通断状态），环形保存 100 点，OL/非法值留空断开。曲线以 8 列一块的静态像素缓冲合成后 `lcd_draw_data()` 上屏，20 Hz 刷新；左侧标出纵轴上/中/下数值，底部标出 -5s/0s。曲线只在 `Is_Refresh_On` 时记录和重画，因此 HOLD 时曲线也冻结；换页、电阻换档、REL 切换及重新进入 APP 会清空曲线，避免跨单位/跨量程连线。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_DmmCoreTask` | 函数 | `APP/DmmCoreTask.c:160` | 任务体，入口先 `osThreadSuspend` 由 `Resume_DmmTask` 唤醒；由 `Core/Src/freertos.c:367` 创建（栈 512×4 B） |
| `Resume_DmmTask` | 函数 | `APP/DmmCoreTask.c:1744` | 进 APP：复位读数/页面/档位→`DMM_ADC_Init`→画界面→注册 ADC 回调→配 TIM8→启动 DMA→电压模式→恢复按键检测→唤醒任务 |
| `Suspend_DmmTask` | 函数 | `APP/DmmCoreTask.c:1805` | 退 APP：停蜂鸣→`DMM_Switch_Mode(Voltage)`→拉低 PC12→`DMM_ADC_DeInit`→挂起任务 |
| `DMM_ADC_Init` | 函数 | `APP/DmmCoreTask.c:1498` | 配 ADC1 三通道扫描/DMA2_Stream4 环形；标定模块 `DMM_A_Calibrate.c:13`、`DMM_R_Calibrate.c:12` 也 extern 它复用 |
| `DMM_ADC_DeInit` | 函数 | `APP/DmmCoreTask.c:1585` | 停 ADC/DMA（poll 100 ms）→DeInit ADC/GPIO/DMA |
| `CB_DMM_ADC_ConvCpltCallback` | 函数 | `APP/DmmCoreTask.c:1678` | ADC1 序列完成回调，**在中断上下文运行**；标定模块同样注册它（`DMM_A_Calibrate.c:74`） |
| `DMM_Draw_Mode_Boxes` | 函数 | `APP/DmmCoreTask.c:307` | 模式框批量/增量重绘（`new_idx==old_idx` 全量） |
| `FormatFloatWithThousandth` | 函数 | `APP/DmmCoreTask.c:447` | `fmt_fixed_ex` 包装：`±00.00` + 千分位 |
| `FormatFloatWithTenThousandth` | 函数 | `APP/DmmCoreTask.c:465` | `±0.000` + 万分位（电流/二极管电压） |
| `FormatFloatWithHundredth` | 函数 | `APP/DmmCoreTask.c:483` | `0000.0` + 百分位（电阻） |
| `FormatFloatWithTwoDigits` | 函数 | `APP/DmmCoreTask.c:501` | `00.00` + 千/万分位（30 KΩ 档） |
| `dmm_adc_raw_buf[600]` | 全局变量 (volatile) | `APP/DmmCoreTask.c:58` | DMA 目标缓冲，交错 3 通道 × 200 点 |
| `DMM_Voltage` / `DMM_Current` | 全局变量 (volatile) | `APP/DmmCoreTask.c:61-62` | 电压/电流实际值（V / A），每组样本更新一次 |
| `DMM_Resistance_Voltage` | 全局变量 (volatile) | `APP/DmmCoreTask.c:63` | 电阻/二极管档的**原始电压**（未除阻），电阻页与二极管页共用 |
| `DMM_Voltage_OL` / `DMM_Current_OL` | 全局变量 (volatile) | `APP/DmmCoreTask.c:112-113` | 中断里置位的超量程标志（不复位，每次采样重算） |
| `dmm_current_page` | 全局变量 | `APP/DmmCoreTask.c:95` | 当前页面（`DMM_AppPage_t`，0 电压 / 1 电流 / 2 电阻 / 3 二极管） |
| `dmm_res_mode` | 全局变量 (volatile) | `APP/DmmCoreTask.c:109` | 当前电阻档（`DMM_Res_RangeTypeDef`，见 `[SwitchManager]` 头文件）；`DMM_R_Calibrate.c`/回调里都直接读它 |
| `dmm_iir_prime` | 全局变量 (volatile) | `APP/DmmCoreTask.c:116` | 置位后下一个样本直接当 IIR 初值（换档/换页/停采重启） |
| `dmm_block_count` | 全局变量 (volatile) | `APP/DmmCoreTask.c:119` | 每完成一块采集 +1，供停采看门狗 |
| `DMM_Keymsg`, `dps_time_count` | 全局变量 | `APP/DmmCoreTask.c:83-84` | 按键缓存与 10 ms 刷新计数（未加 static，全局可见） |

## 三、函数表

### 3.1 采集与测量（中断上下文为主）

| 函数 | 位置 | 作用 |
|---|---|---|
| `void DMM_ADC_Init(void)` | `APP/DmmCoreTask.c:1498` | ADC1：PCLK/2、12 bit、扫描 3 通道、`T8_TRGO` 上升沿触发、采样 480 周期；通道 2/1/0 = PA2 电压 / PA1 电流 / PA0 电阻，Rank 1/2/3；DMA2_Stream4 Ch0、半字、**环形**、高优先级，并 `__HAL_LINKDMA` |
| `void DMM_ADC_DeInit(void)` | `APP/DmmCoreTask.c:1585` | Stop→Stop_DMA→`HAL_DMA_PollForTransfer(100 ms)`→ADC DeInit→关 ADC1 时钟→GPIOA0/1/2 DeInit→DMA DeInit |
| `static bool dmm_start_capture(void)` | `APP/DmmCoreTask.c:957` | 先 `HAL_ADC_Stop_DMA` + 清 `EOC|OVR`，再 `HAL_ADC_Start_DMA(600)`；失败再 Stop/Start 一次；流 BUSY 时 HAL 直接返回 HAL_BUSY 不做任何事，所以必须先 Stop |
| `void CB_DMM_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)` | `APP/DmmCoreTask.c:1678` | 每块 600 点的核心算法：`AdcTim_OFF`→三通道极值剔除求和→14 bit 换算→偏置/校准→OL 判定→电阻零点→IIR→`dmm_block_count++`→`AdcTim_ON`（详见 3.6） |
| `static uint32_t trimmed_sum_stride(const volatile uint16_t *base, uint16_t stride, uint16_t n)` | `APP/DmmCoreTask.c:1629` | 步长 `stride` 遍历交错的 n 个样本，用 4 槽插入表维护最小/最大各 4 个，返回 **n−8 个中间样本之和**；只做整数比较，不占栈（替代旧的 200 点拷贝 + qsort，省 1.2 KB 中断栈与约 1.3 ms） |
| `static float iir_filter(float current_val, float prev_val, float alpha)` | `APP/DmmCoreTask.c:1616` | `y = αx + (1−α)y`，三通道 α 均为 `0.1f`（`APP/DmmCoreTask.c:1599-1601`） |

### 3.2 量程与算法

| 函数 | 位置 | 作用 |
|---|---|---|
| `static float dmm_res_compute(float res_vol)` | `APP/DmmCoreTask.c:580` | `R = r_ref × Vx / (Vref − Vx)`；2 KΩ 档取 `DMM_Res_R200`/`DMM_Res_R200_Voltage`，30 KΩ 档取 `DMM_Res_R2K`/`DMM_Res_R2K_Voltage`。`Vref−Vx=0` 得 inf、二者皆 0 得 NaN，交给调用方当 OL |
| `static bool dmm_res_autorange(float res)` | `APP/DmmCoreTask.c:711` | 自动量程判据：2 KΩ 档 **res > 1800 Ω 升 30 KΩ**；30 KΩ 档 **res < 180 Ω 降 2 KΩ**；NaN 不切档；切了档返回 true，本帧不画 |
| `static void dmm_switch_res_range(DMM_Res_RangeTypeDef range)` | `APP/DmmCoreTask.c:691` | 同档直接返回；否则写 `dmm_res_mode`→`DMM_Res_Range_Ctrl(range)`（内含 20 ms 稳定延时）→`dmm_iir_prime=true`→清数据区→重画单位→启动量程框脉冲提示 |
| `static void dmm_rel_toggle(void)` | `APP/DmmCoreTask.c:662` | MODE 键：关 REL，或按当前页取基准值（电压/电流/电阻计算值）；二极管档与 NaN/inf/>1e9 基准只响蜂鸣不进入 REL |

### 3.3 页面与显示

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_goto_page(DMM_AppPage_t page)` | `APP/DmmCoreTask.c:974` | 换页：清 REL、关 HOLD、按页调 `DMM_Switch_Mode`（电阻页再 `DMM_Res_Range_Ctrl(dmm_res_mode)`，二极管页强制 `DMM_RES_RANGE_30K`，即 2 KΩ 基准）→`dmm_iir_prime=true`→模式框启动 120ms 选中过渡/量程标签/REL 指示/数据区/单位重画 |
| `static void dmm_common_page_handler(KeyEventMsg_t msg)` | `APP/DmmCoreTask.c:1027` | 四页共用按键：编码器右/左 = 下一页/上一页（首尾循环）、SET 单击 = HOLD 翻转、MODE 单击 = REL、编码器长按 = 压 `APP_HOME` 进 `AppSwitchQueueHandle`（超时 10 tick） |
| `static void DrawDmmMainBasicElement(void)` | `APP/DmmCoreTask.c:408` | 画背景/顶栏/模式框/量程标签/REL/HOLD 框/默认读数，HOLD 默认暗色 |
| `static void DMM_Draw_Single_Box(uint8_t idx, uint8_t is_selected)` | `APP/DmmCoreTask.c:291` | 单个模式框静态终态（宽 68、高 43、圆角 8，x 步进 76）；实际画色由 `dmm_draw_mode_box_colors()` 完成，选中态边框画成填充色（视觉无边框） |
| `void DMM_Draw_Mode_Boxes(uint8_t new_idx, uint8_t old_idx)` | `APP/DmmCoreTask.c:307` | `new_idx>3` 直接返回；相等则重画 4 个，否则只重画旧/新两个 |
| `static void Hold_ctrl(bool is_hold)` | `APP/DmmCoreTask.c:393` | 写 `Is_Refresh_On` 并重画 HOLD 字样（红 0xe22c / 暗 0xad55） |
| `static void dmm_clear_data_area(void)` | `APP/DmmCoreTask.c:516` | 擦数据区矩形，并把 4 个 OL 标志与 8 个影子串置失效——**否则新页面首帧会被去重逻辑跳过，屏幕只剩底色** |
| `static void dmm_redraw_units(void)` | `APP/DmmCoreTask.c:539` | 按页面补画单位；电阻 30 KΩ 档额外在 (288,110) 画 "K"；二极管页写 `dio_unit_shown='V'` |
| `static void dmm_draw_range_label(void)` | `APP/DmmCoreTask.c:643` | 左上角 70×24 框内居中显示量程：电压 "36V"、电流 "2A"（**不带小数点**，字体无 '.'）、电阻/二极管 "AUTO" |
| `static void dmm_draw_rel_indicator(void)` | `APP/DmmCoreTask.c:651` | 先清 (132,44)-(240,68)，REL 打开时画红 "REL" |
| `static bool dmm_take_text(char *shadow, uint8_t size, const char *text)` | `APP/DmmCoreTask.c:566` | 与影子串比较，不同则更新影子串并返回 true（调用方重画） |

### 3.3.1 模式框选中动效（Phase 4 第二批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_draw_mode_box_colors(uint8_t idx, uint16_t bg, uint16_t fg, uint16_t border)` | `APP/DmmCoreTask.c:271` | 按指定三种颜色画一个模式框；供静态终态与动画帧复用 |
| `static void dmm_mode_anim_stop(void)` | `APP/DmmCoreTask.c:326` | 停止并清状态；`DMM_Draw_Mode_Boxes` 开头调用，整页/增量静态重画前先停 |
| `static void dmm_mode_anim_finish(void)` | `APP/DmmCoreTask.c:332` | 旧框画未选中、新框画选中终态 |
| `static void dmm_mode_anim_start(int from, int to, uint32_t now_ms)` | `APP/DmmCoreTask.c:347` | 启动 120ms、20ms/步过渡；`dmm_goto_page` 使用 |
| `static void dmm_mode_anim_tick(uint32_t now_ms)` | `APP/DmmCoreTask.c:363` | 每轮 Poll；旧框填充/文字/边框→未选中色，新框反向→选中色 |

- 选中填充 `0x3c38`、未选中填充 `0x1908`、边框 `0x21aa`；文字由白 `0xFFFF` 渐变到灰 `0x8c51`。
- tick 在 `Start_DmmCoreTask` 主循环末尾调用；动画只重画旧/新两个 68×43 圆角框，不重画数据区。

### 3.3.2 自动量程换档提示（Phase 4 第三批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dmm_draw_range_label_colors(uint16_t text_color, uint16_t border_color)` | `APP/DmmCoreTask.c:591` | 以指定文字/边框色画量程框（背景固定 `0x1908`）；静态与动画帧共用 |
| `static void dmm_range_anim_stop(void)` | `APP/DmmCoreTask.c:624` | 停止换档提示；`dmm_draw_range_label`/整页重画前调用 |
| `static void dmm_range_anim_start(uint32_t now_ms)` | `APP/DmmCoreTask.c:628` | 立即画强调色并启动 150ms、20ms/步脉冲 |
| `static void dmm_range_anim_tick(uint32_t now_ms)` | `APP/DmmCoreTask.c:633` | 文字 `0x3c38→0xFFFF`、边框 `0x3c38→0x21aa` 插值 |
| `static void dmm_draw_range_label(void)` | `APP/DmmCoreTask.c:643` | 静态量程框入口：先停换档动画，再画普通色 |

- 只有 `dmm_switch_res_range` 真正换档时启动脉冲；页面切换/整页重画直接画静态终态。
- 提示只改 70×24 量程框的文字与边框，不动读数、数据区或硬件切档流程。

### 3.4 各页刷新（数值 → 屏幕）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Refresh_Voltage(float Voltage)` | `APP/DmmCoreTask.c:732` | `DMM_Voltage_OL`→画"OL"；否则减 REL 基准→`±00.00`+千分位→影子串未变则不画 |
| `static void Refresh_Curerrent(float Current)` | `APP/DmmCoreTask.c:767` | 同上，格式 `±0.000`+万分位，OL 来自 `DMM_Current_OL` |
| `static void Refresh_Resistance(float Res_Vol)` | `APP/DmmCoreTask.c:802` | `dmm_res_compute`→`dmm_res_autorange`（切档则返回）→OL 判据 → REL → 2 KΩ 档 `0000.0`+百分位；30 KΩ 档 `R/1000` 的 `00.00`+千/万分位 |
| `static void Refresh_Diode(float Diode_Vol)` | `APP/DmmCoreTask.c:901` | `V>1.0` 画 OL；否则用 2 KΩ 基准参数算等效电阻，30 Ω 进 / 33 Ω 出迟滞判定通断：短路时画电阻+Ω 且每帧 `StartBeezer(110)` 续响，否则画二极管电压+V |

### 3.5 收发与配置

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Start_DmmCoreTask(void *argument)` | `APP/DmmCoreTask.c:160` | 先自挂起；循环：`dps_time_count++`→队列取 1 条按键分发→停采看门狗→`dps_time_count>5`（约 50 ms）刷新当前页→模式框与换档提示 tick→`osDelay(10)` |
| `void Resume_DmmTask(void)` | `APP/DmmCoreTask.c:1744` | 见接口表；TIM8 设 `PSC=0`、`ARR=7199`（TIM8 时钟 144 MHz / 7200 = **20 kHz**，每块 200 次触发 = 10 ms，约 100 块/s） |
| `void Suspend_DmmTask(void)` | `APP/DmmCoreTask.c:1805` | 见接口表 |

### 3.6 测量算法（回调内流水线，`APP/DmmCoreTask.c:1678-1736`）

1. **停触发**：`AdcTim_OFF()` 停 TIM8，回调期间不再有新触发。
2. **求和去极值**：三个通道各 200 点，`trimmed_sum_stride(&buf[0/1/2], 3, 200)` 各去掉最小 4、最大 4，剩 192 点和。
3. **过采样到 14 bit**：`(sum >> 2) / 12`。192×4095/12 = 65520（>>2 后 16380），即 `14bit = (12bit × 4) × (192/192) / 4`，**12 bit 码值 ×4 的等效值，中点 8192 对应 0 V/0 A**。
4. **电压校准**：`temp = ch1 − (8192 − DMM_Voltage_Original)`；`V = temp × (3.3/16383) × (temp≥0 ? DMM_Voltage_Factor_R : DMM_Voltage_Factor_B)`——正负半轴各用一套倍率。
5. **电流校准**：`temp = ch2 − (8192 + DMM_Current_Original)`；`I = temp × (3.3/16383) × DMM_Current_Factor`（注意电压用减、电流用加，零点符号相反）。
6. **OL 判定（电压）**：`ch1 ≤ 20` 或 `ch1 ≥ 16360`（12 bit 削顶 0/4095 → 过采样 0/16380）或 `|V| > 36.5`；**电流**同理：`ch2` 同样门限或 `|I| > 2.05`。
7. **电阻零点**：`use_2k_ref = (页面==二极管) || (dmm_res_mode==DMM_RES_RANGE_30K)`，取 `DMM_Res_R2K_Original` 否则 `DMM_Res_R200_Original`；`Vres = (ch3 + res_original) × (3.3/16383)`（零点**加**）。
8. **IIR**：`dmm_iir_prime` 为真时三个通道直接用原始值作初值；否则 α=0.1 一阶低通，再回存 `iir_prev_*`。
9. **计数/恢复触发**：`dmm_block_count++`、`AdcTim_ON()`。

### 3.7 远程控制（上位机协议 0x48-0x4B）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Dmm_Remote_Abort(void)` | `APP/DmmCoreTask.c:1070` | 关中断清空远程邮箱状态（0 空闲）；`Suspend_DmmTask`/`Resume_DmmTask` 开头调用 |
| `static bool Dmm_Remote_Request(uint8_t op, uint8_t arg)` | `APP/DmmCoreTask.c:1076` | 单槽状态机：0 空闲/1 待取/2 执行中/3 完成；待取 200ms、总等待 500ms；`RunningApp!=APP_DMM` 或状态归零时取消；只允许一个在途请求 |
| `void DMM_Remote_GetStatus(DmmRemoteStatus_t *out)` | `APP/DmmCoreTask.c:1119` | 只读快照：`app/page/hold(!Is_Refresh_On)/rel_on/res_range/ol/shorted/value`；主读数按页计算：电压/电流（含 REL 且页匹配）、电阻（`dmm_res_compute`，满量程 2000/30000，OL 判据）、二极管（`dio_decide` 与 `dio_short`）；任意 APP 可读，20 字节遥测 |
| `bool DMM_Remote_SetPage(uint8_t page)` | `APP/DmmCoreTask.c:1193` | 0=V/1=A/2=R/3=二极管；经邮箱在 DMM 任务上下文调用 `dmm_goto_page`；越界或非 APP_DMM 返回 false；换页关闭 HOLD/清 REL/切输入模式 |
| `bool DMM_Remote_SetHold(bool hold)` | `APP/DmmCoreTask.c:1201` | 经邮箱调用 `Hold_ctrl(hold)`；仅冻结设备显示刷新，不影响采集/IIR，遥测仍为最近测量值 |
| `bool DMM_Remote_ToggleRel(void)` | `APP/DmmCoreTask.c:1209` | 经邮箱切换 REL（等价 MODE 按键）；二极管页直接返回 false；基准为 NaN/inf/|ref|>1e9 时拒绝进入 |
| `static void Dmm_Remote_Service(void)` | `APP/DmmCoreTask.c:1216` | 在 DMM 任务循环中取走待执行请求（PAGE=1/HOLD=2/REL=3），调用 `dmm_goto_page`/`Hold_ctrl`/蜂鸣/`dmm_rel_toggle`，写回结果；`Start_DmmCoreTask` 每轮调用 |

远程控制只做参数校验、APP 判断与投递，不直接写硬件；真正切页/切档/REL 仍在 DMM 任务上下文执行（`DMM_Res_Range_Ctrl` 内含 20ms 稳定延时）。HOLD 遥测线程安全快照读取 volatile 全局；20 字节遥测包含 `value` f32（V/A/Ω/二极管压降或通断电阻）与 `ol/shorted` 标志。详见 [SerialCoreTask](SerialCoreTask.md) §5.1 的 0x48-0x4B。
### 3.8 设备端 5 s 曲线（2027-01-02 新增，未上板验证）

| 函数/符号 | 位置 | 作用 |
|---|---|---|
| `DMM_CURVE_POINTS` 等 | `APP/DmmCoreTask.c:21-27` | 100 点 / 50 ms 采样 / 5 s 窗口；曲线绘图区 (52,146)-(300,171)、8 列块宽与配色常量 |
| `s_dmm_curve[]` / `s_dmm_curve_valid[]` / `s_dmm_curve_block[]` | `APP/DmmCoreTask.c:146-151` | 环形存放 100 个显示值与有效性；`s_dmm_curve_next/count/kind` 管理写指针、点数与单位/模式键；8×26 的块像素缓冲供 DMA 上屏 |
| `static void dmm_curve_reset(void)` | `APP/DmmCoreTask.c:1258` | 清空 100 点并重画空白图框；页面、电阻换档、REL、重新进入 APP 时调用 |
| `static void dmm_curve_format_axis(float,float,char*,uint8_t)` | `APP/DmmCoreTask.c:1270` | 按量程选择 0~5 位小数，用 `fmt_fixed` 生成纵轴刻度文字（禁 `%f`） |
| `static bool dmm_curve_slot_value(uint16_t,float*)` | `APP/DmmCoreTask.c:1291` | 读取环形缓冲中第 slot 个时间槽的有效值，OL/非法值返回 false |
| `static void dmm_curve_draw(void)` | `APP/DmmCoreTask.c:1314` | 固定 100 个时间槽、自动纵轴范围画最近 5 s；8 列块合成网格/折线后 `lcd_draw_data()` 上屏（约 32 块/帧，20 Hz）；OL/非法值不连线；左侧画上/中/下刻度、底部画 -5s/0s |
| `static void dmm_curve_record(void)` | `APP/DmmCoreTask.c:1440` | 通过 `DMM_Remote_GetStatus` 取当前页显示值；按页/量程/通断键检测变化并重置后采样 |
| 主循环采样点 | `APP/DmmCoreTask.c:214-221` | 主循环内按内核 tick 每 50 ms 调用 `dmm_curve_record`；`Is_Refresh_On=false`（HOLD）时不采样/不重画，和约 60 ms 的显示刷新节拍解耦 |

布局常量：读数文字由 y=98 上移到 y=86、单位由 y=136 上移到 y=108（30 KΩ 档 K 由 y=110 上移到 y=82），数据区顶/底由 80/166 改为 78/138；曲线框固定在 (12,142)-(308,183)，绘图区 (52,146)-(300,171)，纵轴刻度在 x=4、顶部 y=143/中部 y=155/底部 y=168，时间刻度 y=174。改变布局时必须同时检查模式框 y=186、HOLD/量程标签 y=44..68 与 6144 B 字形缓存。

## 四、依赖关系

- 依赖：`[SwitchManager]`（`DMM_Switch_Mode`、`DMM_Res_Range_Ctrl`、`AdcTim_ON/OFF` 宏 = `HAL_TIM_Base_Start/Stop(&htim8)`，`SwitchManager.h:23-24`）；`[UserDefineManage]`（`DMM_Voltage_Original/Factor_R/Factor_B`、`DMM_Current_Original/Factor`、`DMM_Res_R200* / DMM_Res_R2K*`）；`fmt_fixed_ex`/`fmt_fixed_unit`（`format.h`）；`lcd_draw_*`（LCD 驱动，字模走 SPI Flash）；`StartBeezer`（`IndevDetectTask.c:75`，发 `BeezerQueueHandle`）；[gui_anim](../Gui/gui_anim.md)（模式框选中过渡）。
- 被依赖：`PageSelectTask`（`PageSelectTask.c` 的 `SuspendTask/ResumeTask`，APP_DMM）；`DMM_A_Calibrate.c` / `DMM_R_Calibrate.c` / `DMM_V_Calibrate.c` 复用 `DMM_ADC_Init/DeInit`、回调、`dmm_adc_raw_buf`、`dmm_res_mode`。
- 外设：ADC1（PA0/1/2）、DMA2_Stream4 Ch0、TIM8（与 DPS/DSO/标定共用，谁在跑谁持有）、GPIOC12（退出时强制拉低关电压档）。

## 五、约束与陷阱

- **电压/电流没有硬件档位**：`DMM_VOLTAGE_RANGE 36.0f`/`DMM_CURRENT_RANGE 2.0f`（`APP/DmmCoreTask.c:19-20`）只是显示与 OL 判据，界面上写 "AUTO" 仅电阻/二极管成立（`APP/DmmCoreTask.c:753` 注释已说明）。
- **电阻档枚举按满量程命名**：`DMM_RES_RANGE_2K` = 200 Ω 基准、满量程 2 KΩ；`DMM_RES_RANGE_30K` = 2 KΩ 基准、满量程 30 KΩ（`SwitchManager.h:72-73`）。改枚举顺序会让界面标签与硬件基准错位。
- **远程请求的线程边界**：`DMM_Remote_GetStatus` 任意 APP 可读；`DMM_Remote_SetPage/SetHold/ToggleRel` 只允许 `RunningApp==APP_DMM`，否则返回 false（串口回 `ST_E_STATE`）；请求单槽、等待上限 500ms，由 `Dmm_Remote_Service` 在 DMM 任务上下文执行，串口任务同步等待会阻塞同一时刻其他串口命令。`Suspend_DmmTask`/`Resume_DmmTask` 开头调用 `Dmm_Remote_Abort`。
- **远程 HOLD/REL/换页语义**：HOLD 只停显示刷新（`Is_Refresh_On=false`），采集与 IIR 照常，遥测返回最近测量值而非冻结瞬间的显示值；远程换页复用 `dmm_goto_page`，会关闭 HOLD 并清除 REL；二极管页 `DMM_Remote_ToggleRel` 返回 false；REL 基准为 NaN/inf/|ref|>1e9 时拒绝。远程读数的主值按页计算：电压/电流含 REL 差值，电阻按当前量程满量程判 OL，二极管区分 `shorted` 与正向压降。
- **设备端曲线按内核 tick 采样**：`dmm_curve_record` 位于 `if (Is_Refresh_On)` 采样块内（`APP/DmmCoreTask.c:214-221`），每 50 ms 采一点，因此 HOLD 会同时冻结读数与曲线；不要为“让曲线继续跑”而把它移出该判断，也不要绑定到显示刷新计数（约 60 ms 的刷新节拍与 50 ms 采样解耦，100 点 × 50 ms = 5 s）。换页、电阻换档、REL 切换和 `DrawDmmMainBasicElement`/`Resume_DmmTask` 会重置曲线（`APP/DmmCoreTask.c:435`、`:682`、`:698`、`:1012`），否则不同单位/量程会连线。曲线语义键由页、电阻档和二极管短路状态组成（`APP/DmmCoreTask.c:1444-1449`），改页/档/通断键时必须同步。
- **曲线缓冲区与刷新开销**：100 点 `float` + 有效性数组约 500 B，8×26 像素块缓冲 416 B，共约 916 B 静态 RAM；20 Hz 重画约 32 个 `lcd_draw_data()` 块（每块 8 列）。改点数/窗口时要同时核对 RAM（`arm-none-eabi-size`）与 LCD 命令队列；不要退回每帧 100 条 `lcd_draw_line()` 造成命令池等待。OL/非法值必须保持 `valid=0` 并断开线段，不能把超量程画成跨屏直线。
- **曲线布局硬边界**：读数区为 y=78..138，曲线框为 (12,142)-(308,183)，绘图区 (52,146)-(300,171)，模式框仍从 y=186 开始（`APP/DmmCoreTask.c:408`、`:1314`）；移动读数文字/单位（y=86/108，30 KΩ 档 K 在 y=82）或曲线框会遮挡字形/模式框；纵轴刻度占 x=4..44，绘图区从 x=52 开始。
- **自动量程回差**：升档 1800 Ω、降档 180 Ω（`APP/DmmCoreTask.c:715-722`），比值 10 倍 = 两档满量程比，**不要在 2K 档提高于 2000 的升档门限**，否则 2K 档先报 OL 再升档；也不要缩小上下门限差，否则边界来回切。
- **OL 门限与量程的关系**：ADC 削顶门限（20/16360）必须比"校准后超量程门限"更早触发，两者都在 `APP/DmmCoreTask.c:1703-1708`；改 `DMM_VOLTAGE_RANGE` 必须同步改 +0.5 V / +0.05 A 的余量，否则显示量程与 OL 点不一致。
- **电阻 OL** 在任务侧判定：`!(Res ≥ 0) || Res > full_scale`（2 KΩ 档 2000、30 KΩ 档 30000，`APP/DmmCoreTask.c:811-812`）；NaN（悬空且 Vref=0）等同 OL。
- **换档必须 20 ms 稳定**：`DMM_Res_Range_Ctrl` 内部 `osDelay(20)`（`SwitchManager.c` 内），它在**任务上下文**被 `dmm_switch_res_range` 调用——**不能在 ADC 回调里切档**。
- **换档/换页后必须置 `dmm_iir_prime`**（`APP/DmmCoreTask.c:697`、`816`、`152`），否则 α=0.1 需要约 25 块才能爬到新值。
- **停采看门狗 200 ms**：`dmm_block_count` 200 ms 不增就重启采集并 `AdcTim_ON`（`APP/DmmCoreTask.c:179-187`）。ADC OVR/DMA 出错后 HAL 不会自恢复；删掉它整表会定格在最后一帧。
- **回调里不能有浮点以外的大开销**：`trimmed_sum_stride` 零栈占用是硬要求（回调跑在 DMA 中断，DMM 线程栈只有 512×4 B）；曾因 3×200 点拷贝 + qsort 需要 1.2 KB 中断栈。
- **回调里不要 `osDelay`/取互斥锁**；只写 `DMM_Voltage/DMM_Current/DMM_Resistance_Voltage/DMM_*`OL`/`dmm_block_count` 这几个 volatile。
- **两端不再二次校准/钳位**：`dmm_res_compute` 除零会产生 inf，`Refresh_Diode` 计算短路电阻时未做 inf 保护，**不能在分母上再加 `+0.0f` 等改写**——现有行为依赖 OL/迟滞分支兜底。
- **HOLD 只停显示**：`Is_Refresh_On=false` 时采集与 IIR 照常运行（`APP/DmmCoreTask.c:192`），恢复时立即显示当前值而非保留值。
- **REL 换页自动清除**（`APP/DmmCoreTask.c:982`），并记录 `dmm_rel_page`，防止跨页套用差值；基准为 NaN/inf/>1e9 时拒绝。
- **数据区被擦除时必须让影子串 + OL 标志都失效**（`dmm_clear_data_area`），否则新帧被去重跳过 → 只剩底色。
- **字体限制**：量程标签用 `JetBrainsMono14x18`，字符表无 '.'，电流量程必须格式化为整数（`APP/DmmCoreTask.c:600`）；所有数字用 `fmt_fixed_ex` 定点格式化，**全工程禁 `printf("%f")`**。
- **字形缓存只有 6144 B**，`DIN_Medium32x48` 每字模 1536 B，整串重画要重读 SPI Flash（`APP/DmmCoreTask.c:126-127`）——刷新必须走影子串去重。
- **退出顺序**：`Suspend_DmmTask` 先 `DMM_Switch_Mode(Dmm_Mode_Voltage)` 再把 PC12 拉低，相当于"电压模式后再关电压档"；直连 `HAL_GPIO_WritePin(GPIOC, 12, RESET)` 是因为 `DMM_Switch_Mode` 没有"全关"态。
- **二极管/通断固定 2 KΩ 基准**：`dmm_goto_page` 里 `DMM_Res_Range_Ctrl(DMM_RES_RANGE_30K)`（`APP/DmmCoreTask.c:1000`），`Refresh_Diode` 也只用 `DMM_Res_R2K*` 参数；两者必须保持一致，否则通断门限整体偏移。
- **通断迟滞 30/33 Ω**（`APP/DmmCoreTask.c:917-921`），短路时每帧 `StartBeezer(110)` 续响——蜂鸣时间单位是 ms，内部按 `time/10+1` 换算成 10 ms tick。
- **IIR 系数 0.1/0.1/0.1**（`APP/DmmCoreTask.c:1599-1601`）按约 100 块/s 的测量节拍更新，时间常数约 100 ms；显示仍约 60 ms 刷新一次，改刷新率不影响滤波速度。
- **模式框选中动画由 `Start_DmmCoreTask` 每轮 tick**（`dmm_mode_anim_tick`）；`DMM_Draw_Mode_Boxes` 开头会停止动画，`dmm_goto_page` 不再直接静态重画模式框。改页面切换流程时不要绕过动画，否则会与动画帧抢同一块区域。
- **换档提示只在 `dmm_switch_res_range` 启动**（`dmm_range_anim_start`）；`dmm_draw_range_label` 是全量/页面重画入口，必须先停动画再画静态终态。量程框脉冲只改文字/边框，不得阻塞或改变 `DMM_Res_Range_Ctrl` 的切档时序。

## 六、待确认

- **TIM8 触发频率已核对**：`Resume_DmmTask` 设 `PSC=0, ARR=7199`；TIM8 时钟为 144 MHz（APB2 72 MHz ×2），触发 = 20 kHz，每块 600 点（200 次触发 ×3 通道）≈ 10 ms，约 100 块/s，与“20 kHz 触发、100 次/秒有效数据”的注释一致。此前文档按 8.4 MHz 估算为 1166.67 Hz/512 ms 是时钟口径错误。
- **过采样换算**：`(sum>>2)/12` 的注释写"192 点求和后 /12"、"中点 8192"，但 `192 × 4096 = 786432`，除 48 才等于 16384；当前算式单位上等于"12 bit 码值 ×4"（中点 8192 对），注释的推导过程与算式对不上，但结果与 14 bit 语义一致，暂按"等效 14 bit"理解。
- `dmm_adc_raw_buf` 是 DMA 环形目标，但环形模式下 DMA 位置与回调读数之间没有同步（回调里停 TIM8 后读到的可能是上一块），属既有设计，未改动。
- `Refresh_Diode` 在 `Diode_Vol` 恰好等于 `DMM_Res_R2K_Voltage` 时会 inf，随后 `Res > 33` 判为非短路，界面上显示 inf 电阻；概率极低，未处理。
- `dmm_goto_page` 注释"二极管/通断用 2KΩ 基准测微小电阻"与传参 `DMM_RES_RANGE_30K`（= 2 KΩ 基准）一致，但同页电阻页用的是"当前档位"，从二极管页切到电阻页会保留 2 KΩ 基准，靠自动量程再判断。
