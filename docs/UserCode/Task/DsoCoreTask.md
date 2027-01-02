# DsoCoreTask（DsoCoreTask.c / DsoCoreTask.h）

> 组件文档 | 代码行数：2649 + 122 | 最后核对：2027-01-02（工作区，基线 0351e75；远程基础只读快照曾在此前实机验证，本轮新增设置/暂停/暂停帧读取尚未上板验证）

## 一、总作用

它是数字示波器 APP 的全部运行时：用 ADC123 三重交替采样（上限 3.2MSa/s）+ DMA2_Stream4 环形缓冲采样，
用「TIM3 硬件边沿捕获 + TIM11 定时触发」两路触发把 DMA 搬进来的 1 字节/样本数据定位到触发点，
再经「排序 → 时基拉伸插值 → 电压缩放 → 峰值抽取」得到 601 点显示缓冲并直接画到 LCD。
它由 [PageSelectTask](PageSelectTask.md) 的 `Resume_DsoCoreTask`/`Suspend_DsoCoreTask` 整体启停，主循环是 `Start_DsoCoreTask`；
每帧调用 [fft](../Algorithm/fft.md) 的 `Get_Main_AC_Freq` 测频。按键走 `KeyEventQueueHandle`，触发电平走 I2C1 上的 MCP4725（`hmcp4725_OSC`），耦合/衰减/放大走 [SwitchManager](../Manager/SwitchManager.md)。

主界面和设置页长按 SET 可开关波形区底部的两行参数叠层：第一行 VMAX / VMIN / VAVG / VRMS（相对输入 0 V），第二行 TR / TF / +PW / -PW（上升时间、下降时间、正脉宽、负脉宽，均由同一帧 2881 点原始采样计算）。叠层显示时波形只画叠层上方 169 行，关闭后恢复完整 201 行。开关状态不写 Flash，每次进入示波器默认关闭。

2027-01-02 新增上位机远程能力：`DSO_Remote_GetStatus` 返回只读快照；`DSO_Remote_SetSettings` 修改时基/垂直档位/耦合/触发沿/触发模式，`DSO_Remote_SetPaused` 暂停或继续采样，`DSO_Remote_CaptureFrame`/`DSO_Remote_ReadFrame` 在暂停（含单次触发完成）态抓取并分段读取 601 点显示缓冲。写操作与抓帧都经 DSO 任务上下文单槽邮箱执行，要求 `RunningApp==APP_DSO`；快照元数据记录该帧实际采集设置，不能用当前设置代替。上位机 DSO 页以 5Hz 轮询遥测，并可主动读取、显示、保存暂停帧；协议见 [SerialCoreTask](SerialCoreTask.md) §5.1 的 0x44 与 0x4E-0x51。

## 二、对外接口

### 函数

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DSO_Remote_GetStatus` | 函数 | `DsoCoreTask.c:1944` | 只读快照：`RunningApp`、`TimeBase/V_div/CoupleType/EdgeType/TriggerMode/Is_Pause`、`s_dso_meas_show`、`s_dso_meas`（vmax/vmin/vavg/vrms/rise/fall/pos_width/neg_width/timing_valid/valid/clipped）及 `time_base[TimeBase].sample_rate`；`Wave_Freq`(KHz→Hz)、`Wave_Duty`(%→×100)、`Wave_Vpp`/电压测量(V→mV)、时间(s→ns)；flags bit0暂停/bit1 meas.valid/bit2 clipped/bit3 叠层显示。任意 APP 可读 |
| `DSO_Remote_SetSettings` | 函数 | `DsoCoreTask.c:2053` | 经邮箱修改时基/垂直档位/耦合/触发沿/触发模式；参数与 APP 双重校验；改时基调用 `TimeBase_Set`，改档位重算 `Calculat_ZoomFactors` 并 `Div_Set`，改设置后作废旧测量并只重画顶栏 |
| `DSO_Remote_SetPaused` | 函数 | `DsoCoreTask.c:2079` | 经邮箱暂停/继续采集；暂停与设备 SET 键等价，继续时调用 `Dso_ResumeRunning` 重新武装采集 |
| `DSO_Remote_CaptureFrame` | 函数 | `DsoCoreTask.c:2101` | 经邮箱抓取暂停帧；仅 `Is_Pause` 时复制 601 点显示缓冲与帧元数据（采集时设置、采样率），返回 `DsoRemoteFrameInfo_t` |
| `DSO_Remote_ReadFrame` | 函数 | `DsoCoreTask.c:2113` | 从已抓取快照复制指定 offset/count 的采样点，返回实际复制数；供 0x51 分段读取 |
| `DSO_Remote_Abort` | 函数（static） | `DsoCoreTask.c:1991` | 清空单槽邮箱与快照有效长度；`Suspend_DsoCoreTask`/`Resume_DsoCoreTask` 开头调用 |
| `DSO_Remote_Service` | 函数（static） | `DsoCoreTask.c:2147` | DSO 任务循环中执行远程设置/暂停/快照，写回邮箱结果；`Start_DsoCoreTask` 每轮调用 |
| `Start_DsoCoreTask` | 函数 | `DsoCoreTask.c:418` | FreeRTOS 任务体（`freertos.c:373` 创建，栈 512×4 字、`osPriorityNormal`），首句挂起自身等 `Resume` |
| `Resume_DsoCoreTask` | 函数 | `DsoCoreTask.c:2278` | 进入示波器：全量复位参数/清缓冲 → 算缩放因子 → 画界面 → 配 ADC/DMA → 注册回调 → 启动 TIM8/TIM11/TIM3 |
| `Suspend_DsoCoreTask` | 函数 | `DsoCoreTask.c:2260` | 退出示波器：停 TIM8/TIM11/TIM3 与 DMA → `DSO_ADC_DeInit` → AC 耦合、最大化前级 → 挂起自身 |
| `DSO_ADC_SetMulti` | 函数 | `DsoCoreTask.c:1760` | 只置 `s_adc_multi` 标志（true=三重交替，false=只用 ADC1），真正生效在下一次 `DSO_ADC_Init`。调用方：`Resume_DsoCoreTask`（true）、`DSO_Calibrate.c:91`（false） |
| `DSO_ADC_Init` | 函数 | `DsoCoreTask.c:1846` | 配 ADC1/2/3 + 多模式 + PA3 模拟输入 + DMA2_Stream4，并 `__HAL_LINKDMA` |
| `DSO_ADC_DeInit` | 函数 | `DsoCoreTask.c:1919` | 停 ADC/DMA，清 `ADC_CCR` 的 MULTI/DMA/DDS，关闭从机 ADON；不再手动关 ADC2/ADC3 时钟，`HAL_ADC_DeInit(&hadc1)` 仍会经 MSP 关 ADC1 时钟（下次 `DSO_ADC_Init` 开头重新打开），释放 PA3/PB0/PB1 |
| `Div_Set` | 函数 | `DsoCoreTask.c:982` | 按档位表调硬件衰减（PC1）与程控放大（PC13/14/15） |
| `TimeBase_Set` | 函数 | `DsoCoreTask.c:987` | 切时基：停采集 → 改 TIM8/TIM11 的 PSC/ARR → 重启 DMA 采集与触发 |
| `TriggerVoltage_Set` | 函数 | `DsoCoreTask.c:860` | 触发电压 −100~100 → MCP4725 码值（带 IIC1 锁），并更新右侧三角标识与 `trigger_offset` |
| `DSO_BuildShowBuffer` | 函数 | `DsoCoreTask.c:1165` | 2881 点 → 601 点峰值抽取（前 300 段 / 触发点 / 后 300 段） |
| `Refresh_WaveInfo` | 函数 | `DsoCoreTask.c:813` | 格式化频率/占空比/峰峰值，仅字符串变化时才重画底栏 |
| `Draw_TrigEdge` | 函数 | `DsoCoreTask.c:527` | 在指定坐标画上升沿/下降沿符号（顶栏与设置页共用） |

### 全局变量（AI 改参数时最容易踩到）

| 符号 | 类型/初值 | 定义位置 | 说明 |
|---|---|---|---|
| `TimeBase` | `TimeBase_e`，`time_200us` | `DsoCoreTask.c:87` | 当前时基档；**采样率/触发率/拉伸全部由 `time_base[TimeBase]` 查表得到** |
| `V_div` | `Vdiv_e`，`div_500mv` | `DsoCoreTask.c:88` | 电压档；决定硬件衰减/放大与 `zoom_factor` |
| `CoupleType` | `CoupleTypeDef`，`Couple_DC` | `DsoCoreTask.c:89` | DC/AC 耦合（PC2） |
| `AttenuationType` | `AttenuationTypeDef`，`Attenuation_1` | `DsoCoreTask.c:90` | 硬件衰减记录值；**实际生效的衰减取自 `div_base[V_div].attenuation`，这个变量无人使用** |
| `EdgeType` | `EdgeType_e`，`EDGE_RISING` | `DsoCoreTask.c:91` | 触发边沿；同时喂给软件微调 `Software_Trigger_FineTune` |
| `TriggerMode` | `TriggerMode_e`，`TrigMode_Auto` | `DsoCoreTask.c:92` | 自动/单次；单次模式下 TIM11 不启动，只靠 TIM3 硬件边沿 |
| `offset_h` / `offset_w` / `offset_v` | `int16_t` / `int8_t` / `int8_t`，0 | `DsoCoreTask.c:95-97` | 水平偏移（±126）/ 垂直偏移（±75）/ 触发电平（±80），编码器改 |
| `Wave_Freq` / `Wave_Duty` / `Wave_Vpp` | `float`，0 | `DsoCoreTask.c:100-102` | 频率（**KHz**）/ 占空比（%）/ 峰峰值（V），每帧由 `Calculate_WaveParas` 重算 |
| `Freq_buf` / `Duty_buf` / `Vpp_buf` | `char[10]` | `DsoCoreTask.c:105-107` | 显示字符串；`Freq_buf_last`/`Duty_buf_last`/`Vpp_buf_last` 影子缓存（`DsoCoreTask.c:111-113`）用于"没变就不重画" |
| `Is_Trig` | `volatile bool` | `DsoCoreTask.c:68` | 已触发标志；ISR 置位、任务清 |
| `Is_conv_finish` | `volatile bool` | `DsoCoreTask.c:69` | 一帧采满标志；DMA 回调置位、主循环处理完清 |
| `post_trigger_counting` | `volatile bool` | `DsoCoreTask.c:70` | 后触发计数使能；`TriggerHandler` 置位，采满即清 |
| `Is_Pause` | `volatile bool` | `DsoCoreTask.c:72` | STOP/RUN 状态；暂停时全部采集与触发停摆 |
| `trigger_ndtr_at_capture` | `volatile uint32_t` | `DsoCoreTask.c:81` | 触发瞬间的 DMA 剩余计数，**在 `stm32f4xx_it.c:192` 的 TIM3_IRQHandler 入口读出**（不在本文件） |
| `trigger_pos` | `volatile uint32_t` | `DsoCoreTask.c:82` | 触发点在 5632 环形缓冲里的下标 |
| `trigger_offset` | `volatile int8_t` | `DsoCoreTask.c:83` | 触发电平换算成"显示码值 − 127"，−127~127；占空比阈值用它 |
| `software_offset` | `volatile int16_t` | `DsoCoreTask.c:84` | 软件触发微调量（显示缓冲点数，±125），每帧由 `Software_Trigger_FineTune` 写 |
| `DSO_Keymsg` | `KeyEventMsg_t` | `DsoCoreTask.c:116` | 当前按键消息 |
| `dso_current_page` | `DSO_AppPage_t` | `DsoCoreTask.c:117` | 主界面 / 设置界面 |
| `Bias_triangle` | `uint8_t` | `DsoCoreTask.c:118` | 0=左右偏移，1=上下偏移，2=触发调节 |
| `dso_current_setting` / `dso_past_setting` | `DSO_SettingMenu_t` | `DsoCoreTask.c:119-120` | 设置页当前/上一项选中；`dso_past_setting` 用 −1 表示"无" |
| `time_base[]` | `const TimeBase_t[16]` | `DsoSources.c:19` | 时基表，见 [DsoSources](DsoSources.md) |
| `div_base[]` | `DivBase_t[8]`（**非 const**） | `DsoSources.c:39` | 档位表，`zoom_factor` 是运行期被 `Calculat_ZoomFactors` 改写的字段 |

### 头文件中的编译期常量（`DsoCoreTask.h`）

| 宏 | 值 | 位置 | 用途 |
|---|---|---|---|
| `DSO_Buffer_Size` | 5632 | `DsoCoreTask.h:9` | DMA 环形缓冲字节数（= DMA 传输项数） |
| `DSO_ShowBuffer_Deep` | 601 | `DsoCoreTask.h:11` | 显示缓冲点数（301 列 × 2 − 1） |
| `SORTED_BUF_SIZE` | 2881 | `DsoCoreTask.h:13` | 1440 + 1 + 1440 |
| `PRE_TRIGGER_POINTS` / `POST_TRIGGER_POINTS` | 1440 / 1440 | `DsoCoreTask.h:15-17` | 触发点前后各 1440 点 |
| `TimeBase_e` | `time_1us=0 … time_100ms=15, timebase_num` | `DsoCoreTask.h:27-45` | 16 档，**下标即档位，顺序必须与 `time_base[]` 一一对应** |
| `Vdiv_e` | `div_10mv=0 … div_2v, div_num` | `DsoCoreTask.h:70-80` | 8 档，同上与 `div_base[]` 对应 |
| `DSO_SettingMenu_t` | `Setting_TimeBase=0 … Setting_CoupleMode` | `DsoCoreTask.h:113-119` | 设置页轮转项；**`Setting_CoupleMode` 必须留在最后**（轮转用它和 0 做边界） |

## 三、函数表

### 3.1 核心任务与采集状态机

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Start_DsoCoreTask(void *argument)` | `DsoCoreTask.c:418` | 主循环（`osDelay(10)`）：①从 `KeyEventQueueHandle` 取按键交给 `page_handlers[dso_current_page]`；②`Is_conv_finish && !Is_Pause` 时处理一帧并重启采集；③NDTR 静默看门狗；④每次都清 `ADC_FLAG_OVR`；⑤`capture_fault` 时每 200ms 重新武装；⑥设置页时按同一轮时间戳 tick 选中高亮动画 |
| `static bool Dso_StartCapture(void)` | `DsoCoreTask.c:343` | 先 `MultiModeStop_DMA` + 清 EOC/OVR，再 `HAL_ADCEx_MultiModeStart_DMA(&hadc1, DSO_ADC_BUFFER, 5632)`；失败最多重试 2 次，仍失败则 `DSO_ADC_DeInit`+`DSO_ADC_Init` 完整重配后再试。成功后**必须**调 `dso_dma_bind_callbacks()` |
| `static bool Dso_RestartAcquisition(bool wait_half_period)` | `DsoCoreTask.c:377` | `Dso_StartCapture` → 清 `Is_Trig` → `AdcTim_ON()`（= `HAL_TIM_Base_Start(&htim8)`）→ 可选 `osDelay(refresh_time/2)` 让缓冲先填半圈 → 非单次模式启 TIM11 → `__HAL_TIM_ENABLE_IT(&htim3, TIM_IT_CC3)` → 清 `post_trigger_counting` |
| `static void Dso_ResumeRunning(void)` | `DsoCoreTask.c:401` | 从暂停恢复：丢残留帧 → 重新武装（不等半周期）→ 单次模式补一次 TIM11 触发（等于"按一次恢复键采一帧"） |
| `void Suspend_DsoCoreTask(void)` | `DsoCoreTask.c:2260` | 见第二节 |
| `void Resume_DsoCoreTask(void)` | `DsoCoreTask.c:2278` | 见第二节；内含 `osDelay(100)` 等界面画完，**整个恢复约 100ms + 绘制时间** |

### 3.2 中断回调（全部跑在 ISR 上下文）

| 函数 | 位置 | 作用 |
|---|---|---|
| `void CB_Trigger_CaptureCallback(TIM_HandleTypeDef *htim)` | `DsoCoreTask.c:249` | TIM3 CC3 捕获（硬件边沿）→ `TriggerHandler()`。**NDTR 已经在 `TIM3_IRQHandler` 入口被 `stm32f4xx_it.c:192` 读走**，本函数内的读取被注释掉（`DsoCoreTask.c:255`） |
| `void CB_DSO_TIM11_UpdateCallback(TIM_HandleTypeDef *htim)` | `DsoCoreTask.c:264` | TIM11 更新（定时触发）→ 先 `trigger_ndtr_at_capture = __HAL_DMA_GET_COUNTER(&hdma_adc1)` 再 `TriggerHandler()` |
| `void CB_ADC_HalfConvCplt(ADC_HandleTypeDef *hadc)` | `DsoCoreTask.c:275` | DMA 半传输（2826 点）：`post = (trigger_ndtr − ndtr + 5632) % 5632`，≥ 1440 则 `AdcTim_OFF()` + `Is_conv_finish = true` |
| `void CB_DSO_ADC_ConvCplt(ADC_HandleTypeDef *hadc)` | `DsoCoreTask.c:294` | 同上逻辑，全传输（5632 点）时再判一次 |
| `static void dso_dma_cplt_cb(DMA_HandleTypeDef *hdma)` | `DsoCoreTask.c:316` | 绕开 HAL 多模式回调分派的适配层，转调 `CB_DSO_ADC_ConvCplt(&hadc1)` |
| `static void dso_dma_half_cb(DMA_HandleTypeDef *hdma)` | `DsoCoreTask.c:321` | 同上，转调 `CB_ADC_HalfConvCplt(&hadc1)` |
| `static void dso_dma_error_cb(DMA_HandleTypeDef *hdma)` | `DsoCoreTask.c:326` | 只置 `capture_fault = true`，交给主循环看门狗 |
| `static void dso_dma_bind_callbacks(void)` | `DsoCoreTask.c:331` | 把 `hdma_adc1.XferCpltCallback`/`XferHalfCpltCallback`/`XferErrorCallback` 改回自己的 |

### 3.3 触发

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void TriggerHandler(void)` | `DsoCoreTask.c:842` | `Is_Trig` 已置则直接返回；否则关 `TIM_IT_CC3`、停 TIM11、置 `Is_Trig`、`trigger_pos = (5632 − trigger_ndtr_at_capture) % 5632`、开 `post_trigger_counting` |
| `void TriggerVoltage_Set(int8_t offset)` | `DsoCoreTask.c:860` | `CLAMP(offset,−100,100)` → `dac_value = ((offset+100)*4095+100)/200` → 在 `IIC1_MutexHandle` 保护下 `MCP4725_WriteFast(&hmcp4725_OSC, …)`（阻塞 I2C，50ms 超时）→ 重画左侧三角 → `trigger_offset = (offset+100)*254/200 − 127` |
| `static int16_t Software_Trigger_FineTune(const uint8_t *buffer, uint16_t len, EdgeType_e edge_type)` | `DsoCoreTask.c:890` | 在中心 300±125 与合法区间 `[1, len-2]` 的交集内找"最像触发点"的位置：斜率 > 5 且电平落在阈值 ±5（模拟边沿），或相邻两点跨越阈值（矩形边沿）；评分 `10000 − abs(offset)*100` 取最大，返回 `i − 300`。当前 `len=601` |

### 3.4 数据处理（每帧顺序固定）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void SortRawSamplesToBuffer(uint32_t trigger_pos)` | `DsoCoreTask.c:1026` | 从 5632 环形缓冲按 `trigger_pos` 取「前 1440 + 触发点 + 后 1440」到 `raw_sorted_buf`；跨零时走两个 `memcpy` 分支 |
| `static uint8_t CatmullRomInterp(uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3, float t)` | `DsoCoreTask.c:1063` | Catmull-Rom 三次插值，结果钳 0~255（纯 float，未做定点优化） |
| `static void ApplyStretchToBuffer(void)` | `DsoCoreTask.c:1103` | ①`stretch <= 1.1` 直接 `memcpy`；否则按 `1/stretch` 重采样、每点取 ±0.9 样本内 5 个插值点的**最大值**（保尖峰）；②全体做 `128 + (code + offset_calib − 128) * zoom_factor` 并钳 0~255 |
| `static int16_t Current_Original_Offset(void)` | `DsoCoreTask.c:1085` | 按 `V_div` 返回对应的 `UserParam.OSC_Original_*` 校正量（**按档位手写映射，见第六节**） |
| `void DSO_BuildShowBuffer(void)` | `DsoCoreTask.c:1165` | 1440→300、1440→300 两段**峰值抽取**（每段取最大值），触发点单独占第 300 点 |
| `static void Calculate_WaveParas(void)` | `DsoCoreTask.c:1407` | 全部在**原始 2881 点**上算：Vpp = `(raw_max − raw_min) * zoom / 256 * div_value * 8`；同时计算叠层 VMAX/VMIN/VAVG/VRMS 并置 `s_dso_meas.valid=true`、`clipped=(raw_min==0||raw_max==255)`，再调用 `Dso_MeasureTiming(raw, raw_min, raw_max)` 计算四项时间参数（`DsoCoreTask.c:1448`）；占空比 = 高于触发阈值的点数占比；频率 = `Get_Main_AC_Freq(raw, time_base[TimeBase].sample_rate) / 1000`（KHz，`DsoCoreTask.c:1461`） |
| `static float Dso_TimeCross(const uint8_t *raw, uint16_t i0, uint16_t i1, float threshold, float dt)` | `DsoCoreTask.c:1202` | 对相邻两采样点之间跨过阈值的时刻线性插值，返回相对帧起点的时间（s）；`dt=1/time_base[TimeBase].sample_rate` |
| `static void Dso_MeasureTiming(const uint8_t *raw, uint8_t raw_min, uint8_t raw_max)` | `DsoCoreTask.c:1223` | 在未拉伸的 2881 点原始缓冲上测 TR/TF/+PW/-PW：10% 幅度迟滞状态机识别 50% 边沿、线性插值交点；每项取帧内最多前 32 个完整事件的平均值，结果写入 `rise_time/fall_time/pos_width/neg_width` 与 `timing_valid` 位图；幅度差 <8 码或没有完整事件时对应项无效 |

### 3.5 界面绘制

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void DrawDsoMainBasicElement(void)` | `DsoCoreTask.c:631` | 画三段背景条、顶栏（时基/档位/边沿/触发模式/耦合）、底栏文字、右侧三角，最后 `TriggerVoltage_Set(0)` |
| `static void Refresh_DSO_Waveform(const uint8_t* sample_data, int16_t h_offset, int8_t v_offset)` | `DsoCoreTask.c:672` | 按 `Dso_WaveVisibleRows()` 得到 `rows`（叠层关闭 201、显示 169）：37 列 × 8 像素 + 末尾 5 像素，每列把 `grid_data[row][col]` 按位解包成 `rows` 个 `uint16_t` 背景色，再叠波形竖线（相邻点间填满）与触发三角（两者裁剪到 `last_row`），最后以 `rows*8` / `rows*5` 个像素调用 `lcd_draw_data(...)` 整块上屏（防屏闪）。**会覆写 `grid_buffer`（与 `raw_sorted_buf` 同址）** |
| `void Refresh_WaveInfo(void)` | `DsoCoreTask.c:813` | 调三个 `format_*` 后与 `*_buf_last` 比较，变化才清栏并重画 |
| `static void format_frequency(float freq_khz, char *buffer, size_t buffer_size)` | `DsoCoreTask.c:1471` | <10KHz 3 位小数；10~100 两位 + 整数补到 2 位；≥100 一位 + 补到 3 位；一律走 `fmt_fixed_unit` |
| `static void format_percentage(float value, char *buffer, size_t buffer_size)` | `DsoCoreTask.c:1500` | <10% 两位小数；≥10% 一位；≥ 100−1e-6 直接输出 "100%" |
| `static void format_voltage(float voltage_v, char *buffer, size_t buffer_size)` | `DsoCoreTask.c:1527` | 按 `fabsf(voltage_v)` 选 mV/V 并保留正负号：<10/100/1000mV 分档，≥1V 用 V；Vpp 与叠层四项电压共用 |
| `static void format_time(float seconds, char *buffer, size_t buffer_size)` | `DsoCoreTask.c:1582` | 按绝对值选 ns/us/ms/s，按 10/100/1000 分档保留 3/2/1 位小数，走 `fmt_fixed_unit`；最坏约 8 个可见字符，适配 49px 数值域 |

### 3.5.1 设置项选中动效（Phase 4 第二批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dso_sel_draw_setting(int idx, uint16_t color)` | `DsoCoreTask.c:545` | 按颜色重画顶部栏某一项（时基/档位/边沿/触发模式/耦合），只清该项自身的小矩形 |
| `static void dso_sel_anim_stop(void)` | `DsoCoreTask.c:570` | 停止动画并清状态（整页重绘/值更新前使用） |
| `static void dso_sel_anim_finish(void)` | `DsoCoreTask.c:576` | 立刻把旧项画普通色、新项画选中色，再清状态 |
| `static void dso_sel_anim_start(int from, int to, uint32_t now_ms)` | `DsoCoreTask.c:591` | 启动旧项→普通色、新项→选中色的 120ms 过渡；`from<0` 或相同则直接画终态 |
| `static void dso_sel_anim_tick(uint32_t now_ms)` | `DsoCoreTask.c:607` | 主循环每轮 Poll；选中色 `0xf3c0`、普通色 `0xffff`、背景 `0x1082` |

- 选中/未选中颜色做 120ms ease-out、20ms/步；值变化时先 `stop` 再静态重画，不把编辑中的新值画成半透明色。
- 进入设置页直接画默认 `Setting_TimeBase` 选中色；MODE 长按退出时先 `finish` 再把当前选中项恢复普通色（避免橙色残留）；整页 `DrawDsoMainBasicElement` 开头 `stop`。
- tick 仅在 `dso_current_page == DSO_PAGE_SETTING` 时调用；每帧只重画两项，不重画顶部整条。

### 3.5.2 长按 SET 的电压/时间参数叠层（两行）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t Dso_WaveVisibleRows(void)` | `DsoCoreTask.c:1619` | 叠层显示时返回 `DSO_MEAS_Y0 - DSO_WAVE_Y0 = 188 - 19 = 169` 行，否则 `DSO_WAVE_ROWS = 201` 行 |
| `static uint16_t Dso_Mono5x7Width(const char *text, int8_t spacing)` | `DsoCoreTask.c:1626` | 按 `Mono5x7`（5×7）度量可见宽度：普通字符步进 5px，小数点步进 `width*6/10+1=4`px，`spacing>0` 时相邻字符再加 `spacing`；用于给叠层数值域选择字间距 1 或 0 |
| `static void dso_format_measure_value(unsigned idx, char *buffer, size_t buffer_size)` | `DsoCoreTask.c:1643` | 0-3 取电压、4-7 取时间：无有效帧输出 `--`；时间项还要求对应 `timing_valid` 位有效；文本走 `format_voltage` / `format_time`，`clipped` 时在前面加 `~` |
| `static void Refresh_DsoMeasureOverlay(bool force)` | `DsoCoreTask.c:1675` | 叠层隐藏时直接返回；`force=false` 时按 `DSO_MEAS_REFRESH_MS = 200ms` 限速（最多 5Hz）；遍历 8 项，只有格式化字符串与 `s_dso_meas_last[i]` 不同才清数值域并重画文字。数值左上角固定为标签 x+25、域宽 49px、高 7px；第 i 项所在行 y = `DSO_MEAS_TEXT_Y + (i / 4) * 16`（192 或 208）；字间距 1 的宽度不超过 49px 时用 1，否则回退 0 |
| `static void Dso_DrawMeasurePanel(void)` | `DsoCoreTask.c:1707` | 画不透明底板、细边框、8 个 `Mono5x7` 英文标签（两行 × 四列，字间距 1），清数值影子缓存并强制刷新当前数值 |
| `static void Dso_InvalidateMeasurements(void)` | `DsoCoreTask.c:1725` | 改时基/档位/耦合后把 `valid`、`clipped`、`timing_valid` 清零，并立即重画八个 `--`（暂停时也立即更新） |
| `static void Dso_ToggleMeasureOverlay(void)` | `DsoCoreTask.c:1736` | 翻转 `s_dso_meas_show`：显示时用 `DSO_SAMPLE_SHOW_BUFFER` 重画裁高波形再画面板；关闭时清影子缓存并恢复全高波形 |

- 常量与状态在 `DsoCoreTask.c:132-179`：面板 `x=9..309`、`y=188..219`（32 行，两个 16 行参数行），底色 `0x1082`、边框 `0x52AA`、标签色 `0x9CF3`、数值色 `0xFFFF`。字体为 DPS 曲线当前值小标签的 `Mono5x7`（5×7）。每行四列：标签起点 `x=12/86/160/234`（字间距 1），数值从标签 x+25 起、数值域宽 49px；第一行文本 `y=192` 为 VMAX/VMIN/VAVG/VRMS，第二行文本 `y=208` 为 TR/TF/+PW/-PW。数值字间距默认为 1，宽度超过 49px 时回退 0；面板为不透明底板。
- 字库依赖：`Mono5x7` 在旧 16 个字符 `0123456789.VAWmk` 之后追加 `M/X/I/N/G/R/S/-/~`（旧索引 16..24）与 `T/F/P/+/s/u/n`（索引 25..31），共 **32 个字符（1120 B）**，对应 `UserCode/Drivers/TFT_LCD/fonts/font.c` 的 `font_map_Mono5x7`（`font.c:682-723`）与 `FontInfo`（`font_num=32`，`font.c:720`），以及 `图片与字体/font/Mono5x7.bin`；仅烧录固件而不更新设备外部 Flash 的 `0:/font/Mono5x7.bin` 时，新追加的字形（含标签字母 T/F/P/+、时间单位 s/u/n、负号和 `~`）不会显示。旧 16 个字符的索引 0..15 保持不变，DPS 曲线小标签继续可用；生成器 `图片与字体/字体/Mono5x7_gen.py` 会同时写两份 bin。详见 `docs/UserCode/Drivers/font.md`。
- 每帧先由 `Calculate_WaveParas` 算完电压/时间八项，波形刷新完成后再由主循环调用 `Refresh_DsoMeasureOverlay(false)`（主循环顺序见 `DsoCoreTask.c:448-458`），因此八项与 Vpp/占空比/频率来自同一帧原始 2881 点。`s_dso_meas_show` 在 `Resume_DsoCoreTask` 中复位为 false（`DsoCoreTask.c:2332-2336`），不持久化。
- 四项都相对输入 0 V：`v_scale = zoom / 256 * (div_value * 8)`，`zero_err = Current_Original_Offset() - 128`；`Vmax = (raw_max + zero_err) * v_scale`、`Vmin = (raw_min + zero_err) * v_scale`、`Vavg = (mean_raw + zero_err) * v_scale`、`Vrms = v_scale * sqrt(mean_sq_raw + 2*zero_err*mean_raw + zero_err²)`。均值/均方根对整帧 2881 点计算，VRMS 含直流分量；AC 耦合时硬件已隔直，读数是隔直后的相对 0 V，不是输入原始直流绝对值。
- 第二行时间参数在 `Calculate_WaveParas` 内调用 `Dso_MeasureTiming(raw, raw_min, raw_max)`（`DsoCoreTask.c:1448`）计算，仍在波形刷新覆盖 union 之前完成。阈值按整帧幅度差 `span=raw_max-raw_min` 取 `low10=raw_min+10%span`、`mid=raw_min+50%span`、`high90=raw_min+90%span`；50% 边沿用 `mid±10%span`（最小 1 码）迟滞状态机确认，交点用相邻样本线性插值（`Dso_TimeCross`，`DsoCoreTask.c:1202-1212`），时间换算固定用 `dt=1/time_base[TimeBase].sample_rate`（与 FFT 同一时间基准，不使用显示拉伸后的横向时间）。
- 时间口径：TR=上升沿 10%→90%，TF=下降沿 90%→10%，+PW=50% 阈值上升沿→下降沿，-PW=50% 阈值下降沿→上升沿；四项分别统计帧内**最多前 32 个完整事件**的平均值（见 `DSO_TIME_MAX_EDGES`）。幅度差低于 8 码（`DSO_TIME_MIN_AMP_CODES`）或某项没有完整事件时，该项输出 `--`；四项各有独立 `timing_valid` 位。ADC 触轨时有效时间值前加 `~`，表示近似值；时间文本按值选 ns/us/ms/s（`format_time`，`DsoCoreTask.c:1575-1613`），最多约 8 个可见字符，仍适配 49px 数值域。
- 设置变更后 `Dso_InvalidateMeasurements` 作废全部旧读数（含四项时间），下一帧到来后恢复；叠层开关和设置页切换都不会重置采集或清除旧读数（设置值变化除外）。
- 主界面与设置页均在 `KEY_SET` 的 `KEY_EVENT_LONG_PRESS` 分支调用 `Dso_ToggleMeasureOverlay()` 后 `return`（`DsoCoreTask.c:2405-2408`、`DsoCoreTask.c:2576-2579`）；短按 SET 仍是暂停/继续，`LONG_HOLD` 不触发任何动作。

### 3.6 硬件配置

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Calculat_ZoomFactors(void)` | `DsoCoreTask.c:957` | 对 8 个档位写 `div_base[i].zoom_factor = target_gain / (gain * atten)`；`atten` 取 `UserParam.OSC_Factor`（5 倍衰减档），`gain` 取 `UserParam.OSC_AMP_X*` |
| `void Div_Set(Vdiv_e div_mode)` | `DsoCoreTask.c:982` | `OSC_Attenuation_Ctrl`（PC1）+ `OSC_Magnify_Ctrl`（PC13/14/15）。**不动 `zoom_factor`** |
| `void TimeBase_Set(TimeBase_e base)` | `DsoCoreTask.c:987` | 停 TIM8/TIM11/TIM3 与 DMA → 写 TIM8、TIM11 的 PSC/ARR → `Dso_StartCapture` → `AdcTim_ON` → 条件启动 TIM11 → 启动 TIM3 捕获 |
| `void DSO_ADC_SetMulti(bool on)` | `DsoCoreTask.c:1760` | 只改 `s_adc_multi` |
| `static void dso_adc_config(ADC_HandleTypeDef *h, ADC_TypeDef *inst, bool is_master)` | `DsoCoreTask.c:1770` | 8 位分辨率、单通道 ADC123_IN3、3 周期采样、`ContinuousConvMode=DISABLE`；主机用 `T8_TRGO` 上升沿 + `DMAContinuousRequests=ENABLE`，从机触发 `NONE`、DMA 请求关；从机配置完手动 `SET_BIT(inst->CR2, ADC_CR2_ADON)` |
| `void DSO_ADC_Init(void)` | `DsoCoreTask.c:1846` | 三 ADC 配置 → `HAL_ADCEx_MultiModeConfigChannel(ADC_TRIPLEMODE_INTERL, ADC_DMAACCESSMODE_1, ADC_TWOSAMPLINGDELAY_5CYCLES)`；非多模式时清 `ADC_CCR` 的 MULTI/DMA/DDS；PA3 模拟输入；DMA2_Stream4/CH0/字节宽/环形/高优先级 |
| `void DSO_ADC_DeInit(void)` | `DsoCoreTask.c:1919` | 见第二节；**退出多模式是给 DPS/DMM 复用 ADC1 让路** |

### 3.7 按键与页面

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void (*page_handlers[DSO_PAGE_NUM])(KeyEventMsg_t)` | `DsoCoreTask.c:2385` | 指定初始化器数组：`[DSO_PAGE_MAIN]`、`[DSO_PAGE_SETTING]`；`DsoCoreTask.c:241` 只是前置声明 |
| `static void dso_main_page_handler(KeyEventMsg_t msg)` | `DsoCoreTask.c:2391` | SET 单击 → 暂停/继续（恢复走 `Dso_ResumeRunning`）；SET 长按 → 开关叠层；MODE 单击 → `Bias_triangle` 0/1/2 轮转；ENCODER 单击 → 三个偏移归零 + `TriggerVoltage_Set(0)` + 暂停时立刻重画；编码器左右/上下键 → ±2 并 `CLAMP`；MODE 长按 → 进设置页（默认时基，直接选中）；ENCODER 长按 → 向 `AppSwitchQueueHandle` 发 `APP_HOME` 回 LVGL |
| `static void dso_setting_page_handler(KeyEventMsg_t msg)` | `DsoCoreTask.c:2495` | 编码器左右在 5 项间轮转；上下键改值（时基 `TimeBase_Set`、档位 `Div_Set`、边沿、触发模式含 TIM11 启停、耦合）；SET 暂停/继续，SET 长按也开关叠层；时基/档位/耦合变化后作废叠层旧读数；选择项移动用 120ms 高亮过渡；值变化时先停止动画再静态重画；MODE 长按退出前把当前项恢复普通色 |

## 四、依赖关系

- 依赖：[DsoSources](DsoSources.md)（`time_base[]`/`div_base[]`/字符表/`grid_data`/`y_lookup`）、[fft](../Algorithm/fft.md)（`Get_Main_AC_Freq`）、[SwitchManager](../Manager/SwitchManager.md)（`OSC_Attenuation_Ctrl`/`OSC_Magnify_Ctrl`/`OSC_Couple_Ctrl`、`AdcTim_ON/OFF` 宏）、`lcd_draw_api`、`format`、`mcp4725`（I2C1 + `IIC1_MutexHandle`）、`UserDefineManage`（`UserParam.OSC_*`）、[gui_anim](../Gui/gui_anim.md)（设置项选中高亮插值）、HAL 句柄 `htim3`/`htim8`/`htim11`/`hadc1`/`hdma_adc1`
- 被依赖：[PageSelectTask](PageSelectTask.md)（`Resume_DsoCoreTask`/`Suspend_DsoCoreTask`）、`DSO_Calibrate.c`（先 `DSO_ADC_SetMulti(false)`，再自己重配 ADC1）
- 外部还会改这里的量：`stm32f4xx_it.c:192`（TIM3 ISR 写 `trigger_ndtr_at_capture`）、`stm32f4xx_it.c:248`（`DMA2_Stream4_IRQHandler` → `HAL_DMA_IRQHandler(&hdma_adc1)`）
- `DsoCoreTask.h` **没有 extern 任何 DSO 全局变量**，其它文件只能通过 include 拿到类型与常量

## 五、约束与陷阱

### 5.1 中断 / DMA 上下文要求

- `CB_Trigger_CaptureCallback`、`CB_DSO_TIM11_UpdateCallback`、`CB_ADC_HalfConvCplt`、`CB_DSO_ADC_ConvCplt`、三个 `dso_dma_*_cb` **全部在 ISR 里跑，禁止 osDelay / 拿互斥锁 / 画屏**，它们只碰 volatile 标志和 NDTR（`DsoCoreTask.c:243-335`）。
- **TIM3 ISR 的第一条语句就读 NDTR**（`stm32f4xx_it.c:192`），故意绕过 `HAL_TIM_IRQHandler` 的层层调用以减小触发点误差；不要把它挪回回调（`DsoCoreTask.c:251-255`）。
- **TIM3 / TIM11 / DMA2_Stream4 的 NVIC 优先级都是 5**（`tim.c:391`、`tim.c:348`/`tim.c:428`、`dma.c:76`），彼此不抢占，消息顺序由硬件先后决定；改任何一个都要一起看。
- **HAL 的多模式启动会覆盖 DMA 三个回调**：`HAL_ADCEx_MultiModeStart_DMA` 把 `XferCpltCallback` 换成内部的 `ADC_MultiModeDMAConvCplt`/`ADC_MultiModeDMAHalfConvCplt`，它们只调**弱符号** `HAL_ADC_ConvCpltCallback()`，不会分派到 `HAL_ADC_RegisterCallback` 注册的 `hadc->ConvCpltCallback`。所以**每次启动之后都必须 `dso_dma_bind_callbacks()`**，否则 `Is_conv_finish` 永远为假，**一帧都不画，连网格都没有**（`DsoCoreTask.c:308-335`、`DsoCoreTask.c:351-366`）。
- `TriggerVoltage_Set` 里有 `osMutexAcquire(IIC1_MutexHandle, osWaitForever)` 与阻塞 I2C（`MCP4725_WriteFast` 超时 50ms），**只能在任务上下文调用**；当前由按键处理与 `DrawDsoMainBasicElement` 调用。

### 5.2 采样率 / 触发率（硬件上限）

- **快档锁死 800kHz 触发 / 合成 3.2MSa/s，不要再往上调**：一次触发要搬 4 个样本，单 ADC 一轮约 15 ADCCLK(417ns) + 2×DELAY(5 ADCCLK，278ns) ≈ 1.1µs；实测 800kHz(1250ns) 稳定，900kHz(1111ns) 与 1MHz(1000ns) 都会让波形变直线（`DsoSources.c:12-18`）。
- **从机 ADC 必须在配置通道之后手动置 ADON**（`DsoCoreTask.c:1803-1806`）：`HAL_ADCEx_MultiModeStart_DMA` 只打开主机。
- **多模式设置必须在三个 ADC 都 `HAL_ADC_Init` 之后**：`HAL_ADC_Init` 会清 `ADC_CCR` 的 MULTI 位（`DsoCoreTask.c:1871`）。
- **采样时间 3 个 ADCCLK**（`DsoCoreTask.c:1798`）：改长会抬高单 ADC 一轮耗时，直接顶掉 800kHz 触发率。
- **分辨率 8 位**（`DsoCoreTask.c:1775`）与整条处理链（`uint8_t` 缓冲、`y_lookup[256]`、FFT 输入 0~255）绑定，不能单独改。

### 5.3 内存预算（128KB SRAM，很紧）

| 缓冲区 | 大小 | 位置 | 说明 |
|---|---|---|---|
| `DSO_ADC_BUFFER` | **5632 B** | `DsoCoreTask.c:42` | DMA 目标，`__attribute__((aligned(4)))` |
| `dso_scratch`（`raw_sorted_buf` / `grid_buffer` union） | **3216 B** | `DsoCoreTask.c:46-49` | `grid` 是 1608×`uint16_t`；合并省下 2881 字节 |
| `stretched_buf` | **2881 B** | `DsoCoreTask.c:58` | |
| `DSO_SAMPLE_SHOW_BUFFER` | 601 B | `DsoCoreTask.c:61` | |
| 字符串/状态全局 | ~250 B | `DsoCoreTask.c:105-120`、`DsoCoreTask.c:160-179` | 6×`char[10]` + 若干标志；叠层结构体（含四个时间 float 与 `timing_valid`）、开关/时间戳与 8×`char[12]` 影子缓存（比单行版约多 65 B） |
| FFT 静态缓冲（另一文件） | 10240 B | `fft.c:18-20` | 1024×4×2 + 512×4 |
| 旋转因子表（另一文件） | 4104 B | `fft_twiddle.h:13` / `fft_twiddle.h:81` | `static const` |
| **本文件合计** | **约 12.4 KB** | | 加上 FFT 约 **16.5 KB** |

- `raw_sorted_buf` 与 `grid_buffer` **同址**，所以每帧顺序不可换：`Calculate_WaveParas`（要 FFT 原始数据）必须先于 `Refresh_DSO_Waveform`（覆写这块内存）（`DsoCoreTask.c:448-450`、`DsoCoreTask.c:1411-1412`）。
- `DSO_ADC_BUFFER` 强制 4 字节对齐（`DsoCoreTask.c:41-42`），字节/半字/字宽 DMA 才都安全；不要改对齐。
- `grid_buffer` 声明为 1608 个 `uint16_t`：叠层关闭时 `rows=201`，主循环用 201×8 = 1608，末尾 5 列用 201×5 = 1005；叠层显示时 `rows=169`，只用 169×8 / 169×5（`DsoCoreTask.c:674`、`DsoCoreTask.c:746-747`、`DsoCoreTask.c:805-806`）。循环、三角形裁剪和 `lcd_draw_data` 长度都必须使用同一个 `rows`。
- 新增 DSO 缓冲前先算总量：本文件 + FFT 已占约 16.5KB，另有 `grid_data`（7839 B）与 `y_lookup`（256 B）常量表（`DsoSources.c:60`、`DsoSources.c:1270`）。

### 5.4 触发链路的位置约定

- 触发点先落在**环形缓冲** `trigger_pos = (5632 − NDTR) % 5632`；排序后落在 `raw_sorted_buf[1440]`；显示缓冲里落在**第 300 点**（`DSO_ShowBuffer_Deep = 601` 的正中）。
- 硬件触发只给出粗触发点（±1 个 DMA 项），真正的对齐靠 `Software_Trigger_FineTune` 在显示缓冲上二次搜索，再由 `Refresh_DSO_Waveform` 用 `final_h_offset = software_offset − h_offset`、`start_sample_idx = 150 + final_h_offset`（钳 0~300）平移到屏幕中心 150 处（`DsoCoreTask.c:676-679`）。
- **一次触发只认第一次**：`TriggerHandler` 开头 `if (Is_Trig) return;` 并立刻关 TIM3 CC3 中断与 TIM11，直到下一帧重新武装（`DsoCoreTask.c:843-847`）。
- **单次模式下 TIM11 不启动**，只有 TIM3 硬件边沿能触发；`TimeBase_Set` 在"单次 + 暂停"时必须**跳过** TIM11 启动，否则"暂停着改时基却自己采了一帧"（`DsoCoreTask.c:1011-1016`）。
- **暂停恢复必须重新武装**：暂停时回调已 `AdcTim_OFF` 且触发中断被关，只把 `Is_Pause` 清零会让界面定格在最后一帧（`DsoCoreTask.c:394-410`）。
- **自动模式的保底触发是 TIM11**：每 `refresh_time` 来一次定时触发，保证无信号时也有帧可画。

### 5.5 看门狗与错误恢复

- F4 的 **OVR 一旦置位就卡住后续转换直到软件清零**，而本工程不开 ADC 中断，所以主循环每圈主动清一次 `ADC_FLAG_OVR`（`DsoCoreTask.c:494-500`）。没有这一步就会"采着采着不动"。
- NDTR 连续 50 圈（约 500ms）不变即判采集停摆，置 `capture_fault` 与 `capture_force_reinit`，下一次重试会完整 `DSO_ADC_DeInit`+`DSO_ADC_Init`（`DsoCoreTask.c:476-493`）。
- `capture_fault` 时每 200ms 重新武装一次（`DsoCoreTask.c:502-507`）。
- **`Dso_StartCapture` 的返回值必须检查**：`HAL_ADC_Start_DMA` 在 ADC 非 READY 时返回 `HAL_BUSY` 且什么都不做，不判就静默定格（`DsoCoreTask.c:1005、DsoCoreTask.c:2363`）。

### 5.6 枚举 / 数组下标耦合

- `TimeBase_e` 的顺序 = `time_base[]` 下标；设置页用 `TimeBase < time_100ms` / `TimeBase > time_1us` 做边界（`DsoCoreTask.c:2523`、`DsoCoreTask.c:2551`）。**新档只能插在 `timebase_num` 之前并同步改表**。
- `Vdiv_e` 同理，边界为 `div_2v` / `div_10mv`（`DsoCoreTask.c:2528`、`DsoCoreTask.c:2556`）。
- `TriggerMode_Msg[2]`、`CoupleType_Msg[2]` 直接用枚举值索引（`DsoCoreTask.c:647-648`），只有两项，不能扩展。
- `page_handlers[DSO_PAGE_NUM]` 用 `[DSO_PAGE_MAIN]` 指定下标；新增页面必须先扩 `DSO_AppPage_t` 再填表，否则是空指针调用。

### 5.7 其它

- **远程快照与暂停帧**：`DSO_Remote_GetStatus`（`DsoCoreTask.c:1944-1972`）只读全局与 `s_dso_meas`，不触发采集、不改设置、不抢 `Flash_Mutex`/I2C，也不需要 `RunningApp==APP_DSO` 才可读；上位机按 `app` 字段判定是否有效。`timing_valid` 四位分别对应 TR/TF/+PW/-PW，`clipped` 表示 ADC 触轨（0/255），`flags` 位定义见 `UserTask.h` 的 `DsoRemoteStatus_t` 注释。远程写（设置、暂停/继续）和抓帧只经 `DSO_Remote_*` 单槽邮箱在 DSO 任务上下文执行，要求 `RunningApp==APP_DSO`；`DSO_Remote_CaptureFrame`（`DsoCoreTask.c:2101`）仅在 `Is_Pause` 时复制显示缓冲与同帧元数据，运行中拒绝。快照元数据字段 `s_dso_frame_*`（`DsoCoreTask.c:183-187`）在每帧构建显示缓冲前记录，暂停后改设置不会倒改已抓帧的时基/档位说明。
- **全工程禁 `printf("%f")`**：`format_frequency`/`format_percentage`/`format_voltage`/`format_time` 全部走 `fmt_fixed_unit`，不要改回 `snprintf("%.2f")`（会多拉约 4KB Flash）。
- `zoom_factor` 只在 `Resume_DsoCoreTask` 里由 `Calculat_ZoomFactors` 算一次（`DsoCoreTask.c:2339`）：**改了标定参数（`OSC_Factor`/`OSC_AMP_*`）必须重新进一次示波器**。
- `AttenuationType` 全局没有任何读点，衰减一律来自 `div_base[V_div].attenuation`。
- 编码器步进固定 **±2**：水平 ±126、垂直 ±75、触发 ±80（`DsoCoreTask.c:2438-2474`）。
- `Refresh_DSO_Waveform` 里 `last_group_y` 是 `static` 且入口不重置，第一列会用上一帧末列连过来（`DsoCoreTask.c:673`）。

## 六、待确认

- 原有 `Software_Trigger_FineTune` 的 601 点越界访问已在 P0-15 修复：函数显式接收 `len`，访问区间钳到 `[1, len-2]`（`DsoCoreTask.c:903-908`）；不要把上界改回写死的 599 / 601。
- 原有 ADC 时钟顺序问题已修复：`DSO_ADC_Init` 先开 ADC1/2/3 时钟再配置，`DSO_ADC_DeInit` 已去除手动关 ADC2/ADC3 时钟的调用；`HAL_ADC_DeInit(&hadc1)` 仍会经 MSP 关闭 ADC1 时钟，所以每次 `DSO_ADC_Init` 都在配置前重新打开三个时钟（`DsoCoreTask.c:1855-1858`、`DsoCoreTask.c:1931-1933`）。
- 两行叠层（四项电压 + TR/TF/+PW/-PW）已上板验证；若后续修改，回归第二行标签/数值字形（外部 Flash 的 `0:/font/Mono5x7.bin`，32 字形/1120 B）、四种时间参数的边沿测量与阈值、幅度不足/无完整边沿时逐项 `--`、触轨 `~`、两行数值的 5Hz 局部刷新、叠层开关后的波形高度恢复（169/201 行），以及暂停状态下切换叠层/改设置后的立即重画与无残影。
- `Current_Original_Offset`（`DsoCoreTask.c:1085`）按 `V_div` 手写映射 `OSC_Original_*`，与 `div_base[]` 的 `magnify` 字段明明一一对应却没有利用；改档位表时这里最容易漏改。
- `software_offset`、`Is_conv_finish` 等在 ISR 与任务间共享但没有临界区保护，依赖 Cortex-M 单核 + volatile 的约定。
- 顶栏文字常量（`DsoCoreTask.c:651-653`）与 `Refresh_WaveInfo` 里三个清栏矩形坐标（`DsoCoreTask.c:822-833`）靠硬编码像素对齐，改字体要逐处核对。
