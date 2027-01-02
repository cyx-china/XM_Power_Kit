# 万用表 / 信号源 / PD 三组组件的硬约束汇总（DmmCoreTask、AwgTask、wave_generator、PdTask、CH224A）

> 最后核对：2027-01-02（工作区，基线 `0351e75`；DMM/AWG/PD 远程条目已随 `0351e75+worktree` 重新按当前源码核对，远程接口曾在此前实机验证；本轮更新 DMM 设备端 5 s 曲线（100 点/20Hz、坐标轴）与布局尚未上板验证）。每条都带 `文件:行号`。

## A. 万用表（DmmCoreTask.c）

| # | 约束 | 位置 |
|---|---|---|
| A1 | 电压/电流无硬件档位：`DMM_VOLTAGE_RANGE 36.0f` / `DMM_CURRENT_RANGE 2.0f` 只用于界面与 OL 判据，改它必须同步改 OL 余量（+0.5 V / +0.05 A） | `APP/DmmCoreTask.c:19-20`、`:1701-1706` |
| A2 | ADC 削顶 OL 门限：14 bit `<= 20` 或 `>= 16360`（12 bit 0/4095 过采样为 0/16380） | `APP/DmmCoreTask.c:1703`、`:1704` |
| A3 | 校准后超量程 OL：电压绝对值 > 36.5 V、电流绝对值 > 2.05 A，均不设迟滞 | `APP/DmmCoreTask.c:1704-1705`、`:1705-1706` |
| A4 | 电阻自动量程回差：2 KΩ 档 `R > 1800` 升 30 KΩ；30 KΩ 档 `R < 180` 降 2 KΩ；比值 10 = 两档满量程比，门限差不得缩小 | `APP/DmmCoreTask.c:715-722` |
| A5 | 电阻 OL：`!(R >= 0)`（含 NaN）或 `R > 2000`（2 KΩ 档）/ `R > 30000`（30 KΩ 档） | `APP/DmmCoreTask.c:811-812` |
| A6 | 电阻档枚举按"满量程"命名：`DMM_RES_RANGE_2K` = 200 Ω 基准/2 KΩ 满量程，`DMM_RES_RANGE_30K` = 2 KΩ 基准/30 KΩ 满量程；枚举顺序被界面标签与硬件基准共用 | `SwitchManager.h:72-73` |
| A7 | 换档必须 20 ms 稳定延时，且 `DMM_Res_Range_Ctrl` 在**任务上下文**调用（内部 `osDelay(20)`），不能在 ADC 回调里切档 | `SwitchManager.c:175-186`（`osDelay(20)` 在 `:185`）、`APP/DmmCoreTask.c:696` |
| A8 | 换档/换页/停采重启后必须置 `dmm_iir_prime=true`，否则 α=0.1 需约 25 块才爬到新值 | `APP/DmmCoreTask.c:697`、`:1005`、`:184` |
| A9 | IIR 系数三通道均 0.1（`IIR_ALPHA_VOLTAGE/CURRENT/RESISTANCE 0.1f`） | `APP/DmmCoreTask.c:1599-1601` |
| A10 | 静默停采看门狗 200 ms：`dmm_block_count` 不增即 `dmm_start_capture()` + `AdcTim_ON()`；ADC OVR/DMA 出错后 HAL 不自恢复 | `APP/DmmCoreTask.c:179-187` |
| A11 | `HAL_ADC_Start_DMA` 在流 BUSY 时直接返回 HAL_BUSY 且不做任何事——必须先 `HAL_ADC_Stop_DMA` 再 Start，并清 EOC/OVR | `APP/DmmCoreTask.c:958-965` |
| A12 | ADC 回调在 DMA 中断里运行：零栈占用（`trimmed_sum_stride` 用 8 槽插入表），禁止 200 点拷贝/qsort（需 1.2 KB 中断栈）、禁止 `osDelay`/取锁 | `APP/DmmCoreTask.c:1626-1629` |
| A13 | 默认参数 `DMM_Res_R200`=200 Ω/3.3 V、`DMM_Res_R2K`=2000 Ω/2.7 V，电阻公式 `R = r_ref·Vx/(Vref−Vx)`，除零产生 inf 交给 OL 分支 | `UserDefineManage.c:69-74`、`APP/DmmCoreTask.c:580-584` |
| A14 | 二极管/通断固定使用 2 KΩ 基准（`DMM_Res_Range_Ctrl(DMM_RES_RANGE_30K)`），并用 `DMM_Res_R2K*` 参数算等效阻；两处必须一致 | `APP/DmmCoreTask.c:1000`、`:913`、`:1710-1712` |
| A15 | 二极管开路判据 `V > 1.0` → OL；通断迟滞进 30 Ω / 出 33 Ω，短路时每帧 `StartBeezer(110)` 续响 | `APP/DmmCoreTask.c:902`、`:915-919`、`:933` |
| A16 | 数据区擦除必须让影子串 + 4 个 OL 标志同时失效，否则新帧被去重跳过只剩底色 | `APP/DmmCoreTask.c:519-533` |
| A17 | 字形缓存仅 6144 B、`DIN_Medium32x48` 每字模 1536 B —— 数值必须走影子串去重，不能整串每帧重画 | `APP/DmmCoreTask.c:126-127`、`:564-571` |
| A18 | 量程标签用 `JetBrainsMono14x18`（字符表无 "."），电流量程不能带小数点；全工程禁 `printf("%f")`，走 `fmt_fixed_ex` / `fmt_fixed_unit` | `APP/DmmCoreTask.c:650`、`:450`、`:468` |
| A19 | HOLD 只停显示（`Is_Refresh_On=false`），采集与 IIR 照常；REL 换页自动清除并记录 `dmm_rel_page` | `APP/DmmCoreTask.c:192`、`:980`、`:122-124` |
| A20 | REL 基准为 NaN / inf / 绝对值 > 1e9 时拒绝进入（蜂鸣提示）；二极管档不支持 REL | `APP/DmmCoreTask.c:670-676` |
| A21 | TIM8 触发 `PSC=0, ARR=7199`：TIM8 时钟 144 MHz（APB2 72 MHz ×2）/7200 = **20 kHz**；每块 200 次触发×3 通道 = 600 点≈10 ms，约 100 块/s。`AdcTim_ON/OFF` = `HAL_TIM_Base_Start/Stop(&htim8)`，TIM8 与 DPS/DSO/标定共用 | `APP/DmmCoreTask.c:1786-1787`、`SwitchManager.h:23-24` |
| A22 | 退出顺序：先 `DMM_Switch_Mode(Dmm_Mode_Voltage)` 再拉低 PC12 关电压档，最后 `DMM_ADC_DeInit`（`DMM_Switch_Mode` 无全关态） | `APP/DmmCoreTask.c:1808-1811` |
| A23 | DmmCoreTask 栈 512×4 B；`Start_DmmCoreTask` 入口先自挂起，只能由 `Resume_DmmTask` 唤醒 | `Core/Src/freertos.c:136`、`APP/DmmCoreTask.c:160` |
| A24 | 远程 DMM：`DMM_Remote_GetStatus` 任意 APP 可读（带 app，数据仅 APP_DMM 有效）；`SetPage/SetHold/ToggleRel` 要求 `RunningApp==APP_DMM`，经 DMM 任务单槽邮箱执行（待取 200ms/总 500ms），`Suspend_DmmTask`/`Resume_DmmTask` 开头 Abort；HOLD 只冻结显示刷新，遥测仍返回最近测量值；换页关闭 HOLD、清除 REL；二极管页 REL 返回 false；REL 基准 NaN/inf/>1e9 拒绝 | `APP/DmmCoreTask.c:1070-1252`、`APP/DmmCoreTask.c:1744`、`APP/DmmCoreTask.c:1805` |
| A25 | 设备端 5 s 曲线：100 点 / 50 ms 环形缓冲，主循环按内核 tick 每 50 ms 采样一次（与约 60 ms 显示刷新节拍解耦），且只在 `if (Is_Refresh_On)` 内采样/重画，因此 HOLD 同时冻结读数与曲线；换页、电阻换档、REL 切换与重新进入 APP 必须清空曲线 | `APP/DmmCoreTask.c:21-27`、`APP/DmmCoreTask.c:214-221`、`APP/DmmCoreTask.c:435`、`:682`、`:698`、`:1012` |
| A26 | 曲线语义键 = 页面 + 电阻档 + 二极管短路状态；变化时先重置，OL/非法值保持 `valid=0` 并断开线段，不能把超量程画成跨屏直线；纵轴自动缩放只对有效点统计，左侧显示上/中/下刻度、底部显示 -5s/0s | `APP/DmmCoreTask.c:1314-1461` |
| A27 | 曲线布局边界：读数区 y=78..138，曲线框 (12,142)-(308,183)，绘图区 (52,146)-(300,171)，模式框 y=186 起；读数文字 y=86、单位 y=108（30 KΩ 档 K 在 y=82），纵轴刻度 x=4..44。100 点数组约 500 B + 8×26 块缓冲 416 B；20 Hz 约 32 个 `lcd_draw_data()` 块，改点数/窗口需复核 RAM 与 LCD 队列 | `APP/DmmCoreTask.c:21-27`、`APP/DmmCoreTask.c:408`、`:1314`、`:146-151` |

## B. 信号源（AwgTask.c + wave_generator.c/.h）

| # | 约束 | 位置 |
|---|---|---|
| B1 | 幅值上限 `MAX_AMPLITUDE 4.95f`、下限 0；偏置 ±4.95f；界面上下限直接引用这些宏，放宽到 4.96~5.00 会让波形函数返回 HAL_ERROR 而界面无提示 | `wave_generator.h:22-25`、`APP/AwgTask.c:984-986`、`:997` |
| B2 | 频率范围：界面 10 ~ 50000 Hz，库内校验 `freq <= 0 || freq > 50000` → HAL_ERROR；两处都要改 | `APP/AwgTask.c:962`、`wave_generator.c:59` |
| B3 | 占空比：界面下限 1 %（`duty_ctx.value_min = 1.0f`），锯齿波函数内部再钳到 0.01~0.99 | `APP/AwgTask.c:973`、`wave_generator.c:250-251` |
| B4 | 采样点数候选 `N ∈ [WAVEGEN_N_MIN=16, min(512, 1e6/freq)]`，且 `K = round(72e6/(N·f)) ∈ [1, 65536]`；`n_max < 16` 直接报错（等效最高 62.5 kHz） | `wave_generator.h:17-19`、`wave_generator.c:68-70`、`:92-95` |
| B5 | `TIM_FREQ` 必须 = TIM7 实际时钟 72 MHz（APB1 42 MHz × 2）；改错会让全频段输出频率整体偏移 | `wave_generator.h:28`、`Core/Src/tim.c:211-225` |
| B6 | PSC 恒为 0，分频全部由 ARR 承担（`tim->PSC = 0`），任何情况下不要再引入 PSC 分频 | `wave_generator.c:124` |
| B7 | 迟滞：上次的 N 仍合法且误差 ≤ 0.1 % 时直接沿用，不重启 DMA，保证改频率时相位连续、无咔哒声 | `wave_generator.c:76-89` |
| B8 | 误差比较用 `err <= best_err`，误差相同时取更大的 N（点更多、占空比分辨率更高） | `wave_generator.c:99-105` |
| B9 | 输出中且长度未变时只写 `ARR`，不碰 CNT；未输出/长度变化时先 `HAL_TIM_Base_Stop` 再写 `PSC/ARR/CNT` + `EGR=UG` 并清 SR | `wave_generator.c:118-133` |
| B10 | 缓冲区 `dac1_buffer[512]` 全局唯一（512×2 = 1 KB RAM），所有波形共用，DMA 运行时被原地改写 | `wave_generator.h:17`、`wave_generator.c:13` |
| B11 | 长度与 swap 状态都没变时 `wavegen_commit` 直接返回（不重启 DMA），改幅度/占空比时波形不从相位 0 重来 | `wave_generator.c:193-194` |
| B12 | 除噪声外必须关 DMA 中断：50 kHz/N=20 时半传输+完成中断会以 200k 次/秒空转，白占约 20 % CPU | `wave_generator.c:187-189` |
| B13 | 噪声 `noise_fill` 在最低优先级 DMA 中断里运行：纯整数（LCG 2^32 自然回绕），禁止浮点与取模；中断优先级 15 | `wave_generator.c:514-524`、`:530-534` |
| B14 | `DMA1_Stream5_IRQHandler` / `DMA1_Stream6_IRQHandler` 定义在本文件，严禁在 `stm32f4xx_it.c` 再定义 | `wave_generator.c:612-619` |
| B15 | `DDS_SwapDac` 打开后波形走 DAC2、偏置走 DAC1；切换必须调 `WaveGen_ApplyDacSwap()`，不能只改 `UserParam` | `wave_generator.c:157-167`、`:639-653`、`gui_settings.c:248` |
| B16 | 两路 DAC 都以 `T7_TRGO` 触发（静态偏置用 `SetValue` 不受触发影响），改 CubeMX 触发源会同时破坏波形与偏置 | `Core/Src/dac.c:55-68` |
| B17 | 偏置码值端硬钳位 `[0, 4095]`，绝对值超过 `DDS_Factor×3.3/2 ≈ 4.95` 会被静默削平；`DDS_Factor` 默认 3.0 | `wave_generator.c:139-141`、`UserDefineManage.c:60` |
| B18 | `WaveGen_Stop` 清零 `s_cur_n`（迟滞记忆），停输出后再开重新穷举；校准退出必须 `WaveGen_Stop`，否则残留 1 V | `wave_generator.c:622-632`、`AWG_Calibrate.c:174` |
| B19 | 锯齿/方波分母保护：`breakpoint ∈ [1, N-1]`、`rise_div/fall_div >= 1`，去掉会产生 NaN → 未定义码值 | `wave_generator.c:256-264` |
| B20 | 指数波 `tau = N/8`，预计算 `norm_factor = exp(N/τ)−1` 防溢出，改 τ 需保持 `N/τ` 不大 | `wave_generator.c:363-365`、`:387-389` |
| B21 | 多音谐波次数必须是整数常量表 `{1,2,3}`（曾误用 `DDS_Factor` 产生非谐波杂散） | `wave_generator.c:429-433` |
| B22 | `WAVE_TOTAL_COUNT 14` / `WaveCursor_e` 枚举顺序 / `WaveAttrTable` 行顺序三者一一对应，错一行整列错位 | `APP/AwgTask.c:33`、`:93-109`、`:244-259` |
| B23 | `awg_current_page = current_param + PAGE_FREQ_DIGIT` —— `ParamCursor_e` 与 `AWG_AppPage_t` 的编辑页段必须同序 | `APP/AwgTask.c:887` |
| B24 | `Suspend_AwgTask` 故意不停波形（离开 APP 后 DAC 继续输出，DSO 可直接观察）；`IsOutputOn` 必须跨挂起保持，Resume 不能无条件 `WaveGen_Stop`。远程 `AWG_Remote_SetOutput(false)` 才会停止输出；Suspend/Resume 开头先 `Awg_Remote_Abort` | `APP/AwgTask.c:1178-1216`、`APP/AwgTask.c:676` |
| B25 | `Start_AwgTask` 的按键队列超时必须为 20ms 级：给 0 会 100% 占 CPU 空转，`osWaitForever` 会让数位光标/焦点动画停摆；每轮还须调用 `Awg_Remote_Service` | `APP/AwgTask.c:1157`、`APP/AwgTask.c:1162` |
| B26 | AwgTask 栈仅 256×4 B，处理函数里不要放大缓冲 | `Core/Src/freertos.c:129` |
| B27 | `GenerateWave` 返回 `HAL_StatusTypeDef`；远程 Apply/Output 检查返回值，失败会 `WaveGen_Stop` 并返回 false；本地按键/选择波形分支仍多数丢弃返回值，失败时界面可能仍显示旧状态 | `APP/AwgTask.c:532-537`、`APP/AwgTask.c:741-752`、`APP/AwgTask.c:690-782` |
| B28 | `WaveGen_Noise` 忽略 freq 参数，固定按 `1e6/512` 走 CommonInit（N=512、触发 1 MHz） | `wave_generator.c:549-551` |
| B29 | 远程 AWG：`AWG_Remote_GetStatus` 任意 APP 可读（带 app，数据仅 APP_AWG 有效）；`AWG_Remote_Apply/SetOutput` 要求 `RunningApp==APP_AWG`，经 AWG 任务单槽邮箱执行（待取 300ms/总 800ms），`Suspend_AwgTask`/`Resume_AwgTask` 开头 Abort；Apply 更新参数/显示串、切回主界面并重画，输出开启时立即 `GenerateWave`，失败会停止并返回 false；参数范围 wave 0..13 / freq 10..50000 / duty 1..100 / amp 0..4950mV / bias ±4950mV，不得越界写入 | `APP/AwgTask.c:586-782`、`APP/AwgTask.c:1178`、`APP/AwgTask.c:1189` |

## C. PD 检测与诱骗（PdTask.c + CH224A.c/.h）

| # | 约束 | 位置 |
|---|---|---|
| C1 | CH224A **只支持单字节读/写**，不能连写；PPS(0x53)/AVS(0x51,0x52)/功率区(0x60~0x8F) 仅 CH224Q 支持 | `CH224A.h:15-16` |
| C2 | 7 位 I2C 地址 0x22/0x23，调用 `HAL_I2C_*` 时必须左移 1 | `CH224A.h:31-32`、`CH224A.c:23`、`:28` |
| C3 | I2C3 与 MCP4725 共用，`IIC3_MutexHandle` **不可递归**：公开函数内部已加锁，公开函数之间不得互调后再加锁（内部实现拆成不带锁的 static） | `CH224A.h:22-23`、`CH224A.c:22-35` |
| C4 | 锁实际用 `osWaitForever`，`CH224A_MUTEX_TIMEOUT`(100) 未被使用；不能在 ISR 里调用任何公开函数 | `CH224A.c:55`、`:90`、`:116`、`:147` |
| C5 | I2C 单次事务超时 20 ms | `CH224A.h:35`、`CH224A.c:24`、`:29` |
| C6 | 注释写"连续失败"才掉线，但实现是**一次**读失败即清 `s_addr`（判离线），须由上层重新 Probe | `CH224A.c:94-97` |
| C7 | 0x0A 编码即档位序号：0=5V 1=9V 2=12V 3=15V 4=20V 5=28V，写值 > 5 被拒；改枚举顺序会直接改写请求电压 | `CH224A.h:54-61`、`CH224A.c:143` |
| C8 | 0x0A 写入成功即返回 HAL_OK，**不保证协商成功**；28V 属 PD3.1 EPR，需适配器支持且用带 eMarker 的公头 | `CH224A.c:140-152`、`CH224A.h:19` |
| C9 | 0x50 只有 PD 握手成功后才有效（先读 0x09 判 PD 位），单位 50 mA；PD 未握手返回 HAL_ERROR 且不清地址 | `CH224A.c:105-137` |
| C10 | 适配器拔掉后 0x09 = 0 但芯片仍在线：上层用 `raw == 0` 表示"未握手"，不能当作离线 | `CH224A.c:99-100`、`APP/PdTask.c:346-349` |
| C11 | 28V 放行条件是 `EPR_EXIST`（BIT5，电源支持 EPR），不是 `EPR_ACTIVE`（BIT4） | `APP/PdTask.c:490`、`CH224A.h:48-49` |
| C12 | 无 EPR 时 28V 档位块只做置灰（`pd_draw_chip` 的 dim），仍可选可按 SET；真正拦截在 `pd_apply` | `APP/PdTask.c:166`、`:490` |
| C13 | 协商判定：实测电压进入 `max(5 %×目标, 0.5 V)` 容差即结束，否则 1000 ms 超时强制结束 | `APP/PdTask.c:416-426`、`:65` |
| C14 | 临时提示 1600 ms 内优先于状态行，期间不得被状态刷新覆盖 | `APP/PdTask.c:333-339`、`:66` |
| C15 | 档位枚举顺序 = `s_volts` = `s_volt_mv` 三表同序，且"最后一档 = EPR"的假设写在 `pd_draw_chip` | `APP/PdTask.c:91-94`、`:470`、`:166` |
| C16 | 刷新节拍 20 ms × 10 循环（≈200 ms），每次刷新取一次 I2C3 锁；离线时每 1000 ms 重探 | `APP/PdTask.c:653-655`、`:63-64` |
| C17 | `Suspend_PdTask` 不撤回已请求的诱骗电压，切到其它 APP 后输入电压保持 | `APP/PdTask.c:668-672` |
| C18 | 实测值来自 SensorTask 的 `Input_Voltage/Current/Power`（INA226，经 I2C1，约 125 ms 一刷） | `UserTask.h:53-55`、`SensorTask.c:43-45`、`:79` |
| C19 | 界面字体 `pd_text` 固定宽 16 px，居中公式 `n*16 − 2*(n−1)` 依赖等宽字形 | `APP/PdTask.c:69-75`、`:135-137` |
| C20 | PdTask 栈 512×4 B，入口先自挂起 | `Core/Src/freertos.c:143`、`APP/PdTask.c:631` |
| C21 | 远程 PD：`PD_Remote_GetStatus` 任意 APP 可读（带 app，数据仅 APP_PD 有效）；`PD_Remote_Request` 只允许 `RunningApp==APP_PD`，经单槽邮箱（待取 200ms/总 800ms）在 PD 任务上下文执行 `pd_apply`（返回 bool），复用离线/28V EPR_EXIST/I2C 返回码校验，失败返回 false→串口 `ST_E_BUSY`，不置 `s_pending`；请求真实改变诱骗电压与输入供电，退出 APP 后仍保持，`Suspend_PdTask`/`Resume_PdTask` 先 Abort 但不撤回电压；离线/未知适配器禁止贸然请求高档位 | `APP/PdTask.c:481-627`、`APP/PdTask.c:668`、`APP/PdTask.c:674` |

## AWG 界面动效（Phase 4 第一批）

- AWG 参数选择页焦点框（x 100..303、y 行顶-3..+20、半径 12）旧位置淡回 `COLOR_PARAM_BG`、新位置淡入 `COLOR_TITLE_TEXT`（150ms、20ms/步）；由 `awg_focus_anim_tick` 在 `Start_AwgTask` 每轮调用，`DrawAwgMainBasicElement` 整页重绘时停止，长按返回主界面前先 `finish`。
- AWG 任务队列等待必须保持 20ms 超时（同时驱动数位光标 250ms 闪烁与焦点动画），不能改回 `osWaitForever` 或 0。
- AWG 波形预览切换时新图必须立即 `DrawWavePreview` 上屏；预览动效只允许在预览框外圈（图像外侧 +1/+2px）画 180ms 高亮边线，禁止覆盖/延迟 212×57 预览图；无 framebuffer 不做逐像素混合。

## DMM/PD 界面动效（Phase 4 第二批）

- DMM 模式框选中过渡由 `dmm_mode_anim_tick` 在 `Start_DmmCoreTask` 每轮驱动；旧/新框的填充 `0x3c38↔0x1908`、边框 `0x3c38↔0x21aa`、文字 `0xffff↔0x8c51` 插值。`DMM_Draw_Mode_Boxes` 开头 `stop`；`dmm_goto_page` 启动动画，不得再直接静态重画模式框。
- DMM 自动量程换档提示由 `dmm_range_anim_tick` 驱动（150ms、20ms/步）：只有 `dmm_switch_res_range` 真正换档时启动，量程框文字 `0x3c38→0xffff`、边框 `0x3c38→0x21aa`；页面切换/整页重画走 `dmm_draw_range_label` 会先停动画再画静态终态。
- PD 档位块选中过渡由 `pd_chip_anim_tick` 在 `Start_PdTask` 每轮驱动；只重画旧/新两块的边框和文字，选中色 `PD_COL_ACC`、未选中文字保留 28V 的 `PD_COL_DIM` 语义。`pd_draw_page` 开头 `stop`；`pd_select` 启动动画。
- PD 状态行过渡由 `pd_status_anim_tick` 驱动（120ms、20ms/步）：`pd_draw_status` 必须**先立即写入新文本**，只对文字颜色做旧色→新色；重复的"文本+目标色"直接返回。整页重画时 `stop` 并清 `s_pd_status_have`。
