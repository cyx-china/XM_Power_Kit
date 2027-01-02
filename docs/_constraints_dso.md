# 示波器（DSO）硬约束汇总

> 汇总自 [DsoCoreTask](UserCode/Task/DsoCoreTask.md) / [DsoSources](UserCode/Task/DsoSources.md) / [fft](UserCode/Algorithm/fft.md) 三个组件文档 | 最后核对：2027-01-02（工作区，基线 0351e75；远程只读快照曾在此前实机验证，本轮新增远程设置/暂停帧读取未上板验证）
>
> 每条都带 `文件:行号`。**改任何一条之前必须同时核对同组内的其它条目。**

## 一、采样链路（ADC123 三重交替 + DMA）

| # | 约束 | 出处 |
|---|---|---|
| 1 | 快档合成采样率锁死 **3.2MSa/s（TIM8 触发 800kHz）**，不要往上调：900kHz / 1MHz 实测波形变直线（ADC 供不上，CDR 里是旧值） | `DsoSources.c:12-18` |
| 2 | `sample_rate` 必须等于 `4 × 144MHz / ((psc+1)(arr+1))`，改 PSC/ARR 要同步改表 | `DsoSources.c:5`、`DsoSources.c:19-36` |
| 3 | ADC 采样时间固定 3 个 ADCCLK，加长会超出一轮 1.1µs 预算 | `DsoCoreTask.c:1798` |
| 4 | 分辨率固定 8 位，与 uint8 缓冲 / `y_lookup[256]` / FFT 输入 0~255 全链绑定 | `DsoCoreTask.c:1775` |
| 5 | 从机 ADC2/ADC3 必须在配置完通道后**手动** `SET_BIT(inst->CR2, ADC_CR2_ADON)` | `DsoCoreTask.c:1803-1806` |
| 6 | 多模式设置必须在三个 ADC 都 `HAL_ADC_Init` 之后（HAL_ADC_Init 会清 ADC_CCR.MULTI） | `DsoCoreTask.c:1871` |
| 7 | DMA 目标缓冲必须 4 字节对齐 | `DsoCoreTask.c:41-42` |
| 8 | DMA 配置为 8 位宽、环形、DMA2_Stream4/CH0、高优先级，不能改宽度 | `DsoCoreTask.c:1894-1905` |

## 二、中断 / DMA 回调上下文

| # | 约束 | 出处 |
|---|---|---|
| 9 | 四个采集回调全在 ISR 上下文，**禁止 osDelay / 拿互斥锁 / 刷屏**，只能碰 volatile 标志与 NDTR | `DsoCoreTask.c:243-335` |
| 10 | TIM3 ISR 的**第一条语句**必须读 NDTR，不能挪回回调里（触发点精度依赖它） | `stm32f4xx_it.c:192`、`DsoCoreTask.c:251-255` |
| 11 | 每次 `HAL_ADCEx_MultiModeStart_DMA` 之后**必须** `dso_dma_bind_callbacks()`，否则一帧都不画 | `DsoCoreTask.c:308-335`、`DsoCoreTask.c:351-366` |
| 12 | TIM3 / TIM11 / DMA2_Stream4 的 NVIC 优先级都是 5，改一个要一起改 | `tim.c:348`、`tim.c:391`、`dma.c:76` |
| 13 | `Dso_StartCapture` 的返回值必须检查（HAL_BUSY 会静默定格） | `DsoCoreTask.c:1005、DsoCoreTask.c:2363` |

## 三、触发链路

| # | 约束 | 出处 |
|---|---|---|
| 14 | 触发点位置公式固定：环形缓冲 `(5632 − NDTR) % 5632` → 排序缓冲 `[1440]` → 显示缓冲 `[300]` | `DsoCoreTask.c:851`、`DsoCoreTask.c:1041`、`DsoCoreTask.c:1180` |
| 15 | 一次触发只认第一次：`TriggerHandler` 先判 `Is_Trig`，并立刻关 TIM3 CC3 与 TIM11 | `DsoCoreTask.c:843-847` |
| 16 | 单次模式下 TIM11 不启动；`TimeBase_Set` 在"单次 + 暂停"时必须跳过 TIM11 启动；设置页切入单次模式时停止 TIM11 | `DsoCoreTask.c:386-388`、`DsoCoreTask.c:1011-1016`、`DsoCoreTask.c:2566` |
| 17 | 暂停恢复必须重新武装采集（只清 `Is_Pause` 会定格） | `DsoCoreTask.c:394-410` |
| 18 | `TriggerVoltage_Set` 含互斥锁 + 阻塞 I2C，只能在任务上下文调用；参数区间 −100~100 | `DsoCoreTask.c:862-876` |
| 19 | `Software_Trigger_FineTune` 的 `center=300` 与 `DSO_ShowBuffer_Deep=601` 的中点强耦合 | `DsoCoreTask.c:893`、`DsoCoreTask.h:11` |
| 20 | `Software_Trigger_FineTune` 显式接收 `len`，访问 `buffer[i-1]`/`buffer[i+1]` 的合法区间是 `[1, len-2]`；上界钳制不能删除（P0-15） | `DsoCoreTask.c:903-908`、`DsoCoreTask.c:914-915` |

## 四、缓冲区与内存预算（128KB SRAM）

| # | 约束 | 出处 |
|---|---|---|
| 21 | `raw_sorted_buf` 与 `grid_buffer` **同址 union**，`Calculate_WaveParas` 必须先于 `Refresh_DSO_Waveform` | `DsoCoreTask.c:46-49`、`DsoCoreTask.c:448-450`、`DsoCoreTask.c:1411-1412` |
| 22 | 示波器运行时缓冲合计约 16.5 KB（本文件 ≈12.4 KB + FFT 10 KB），新增缓冲前先算总量；两行叠层状态/显示缓存约新增 70 B（含 8×char[12] 影子缓存） | `DsoCoreTask.c:42/51/58/61`、`DsoCoreTask.c:160-179`、`fft.c:18-20` |
| 23 | FFT 的三个缓冲是 `static` 非 const，常驻 RAM，且使函数不可重入 | `fft.c:18-20` |
| 24 | 旋转因子表 4104 B 为 `static const`，默认落 Flash；若链接脚本把 .rodata 搬进 RAM 会吃掉 4.1KB SRAM，必须查 .map | `fft_twiddle.h:13`、`fft_twiddle.h:81` |
| 25 | `FFT_N` 不能翻倍（1024→2048 需 20KB 缓冲 + 8.2KB 表），提高分辨率只能切慢档 | `fft.c:18-20` |
| 26 | `grid_data`（7839 B）与 `y_lookup`（256 B）是只读表，不要做 RAM 副本 | `DsoSources.c:60`、`DsoSources.c:1270` |
| 27 | `grid_buffer` 声明 1608 项；叠层关闭 `rows=201` 时用满 1608、末尾 5 列用 1005，叠层显示 `rows=169` 时只用 169×8 / 169×5；所有循环和上屏长度必须统一用 `rows` | `DsoCoreTask.c:48`、`DsoCoreTask.c:674`、`DsoCoreTask.c:746-747`、`DsoCoreTask.c:805-806` |

## 五、枚举 / 数组下标耦合

| # | 约束 | 出处 |
|---|---|---|
| 28 | `TimeBase_e` 的枚举顺序就是 `time_base[]` 下标，且 `time_base[i].time_base == i` | `DsoCoreTask.h:27-45`、`DsoSources.c:20-35` |
| 29 | `Vdiv_e` 顺序就是 `div_base[]` 下标 | `DsoCoreTask.h:70-80`、`DsoSources.c:40-47` |
| 30 | 设置页用 `time_1us`/`time_100ms`/`div_10mv`/`div_2v` 做档位边界，新增档位必须在这两组枚举内部 | `DsoCoreTask.c:2523`、`DsoCoreTask.c:2528`、`DsoCoreTask.c:2551`、`DsoCoreTask.c:2556` |
| 31 | `TriggerMode_Msg[2]` / `CoupleType_Msg[2]` 直接用枚举值索引，只有两项，不能扩展 | `DsoCoreTask.c:647-648`、`DsoSources.c:50`、`DsoSources.c:54` |
| 32 | `Setting_CoupleMode` 必须留在 `DSO_SettingMenu_t` 最后（轮转边界） | `DsoCoreTask.h:113-119`、`DsoCoreTask.c:2501`、`DsoCoreTask.c:2506` |
| 33 | `page_handlers[DSO_PAGE_NUM]` 按指定下标填表，新增页面必须先扩枚举 | `DsoCoreTask.c:2385-2388` |

## 六、电压档位与标定

| # | 约束 | 出处 |
|---|---|---|
| 34 | `div_base[]` **不能加 const**（`zoom_factor` 运行期被写） | `DsoSources.c:39`、`DsoCoreTask.c:973` |
| 35 | `Calculat_ZoomFactors` 的 switch 只覆盖到 `Magnify_32`；要上 `Magnify_64/128` 必须先补 switch | `DsoCoreTask.c:963-971` |
| 36 | `zoom_factor` 仅在 `Resume_DsoCoreTask` 算一次；改标定参数后必须重新进示波器 | `DsoCoreTask.c:2339` |
| 37 | `Attenuation_5` 的衰减比来自标定量 `UserParam.OSC_Factor`（默认 5.0），不是硬编码 | `DsoCoreTask.c:960` |
| 38 | Vpp 换算依赖"一屏 8 格"，改网格格数必须同步改 `div_value * 8.0f` | `DsoCoreTask.c:1432` |
| 39 | `y_lookup` 必须是 0~200 的单调递减映射，屏幕中线对应码值 128 | `DsoSources.c:1270-1287` |
| 40 | `grid_data` 是 `[行][字节列]`，301 列 = 37×8 + 5；默认 201 行，叠层显示时只取上方 169 行；改尺寸要同步改 37/5/201/1608/1005 与 `DSO_MEAS_Y0` | `DsoSources.c:60`、`DsoCoreTask.c:687`、`DsoCoreTask.c:752`、`DsoCoreTask.c:135-152` |

## 七、FFT

| # | 约束 | 出处 |
|---|---|---|
| 41 | `FFT_N == (FFT_TW_N − 1) × 2`，否则 `#error`；改点数必须重跑 `gen_twiddle.py` | `fft.c:9-11`、`gen_twiddle.py:9-10` |
| 42 | `MID_START_IDX`（928）是手写常量，改 `FFT_N` 时要一起改 | `fft.c:15` |
| 43 | 只能传 `raw_sorted_buf`（2881 点原始码），禁止传显示缓冲 | `fft.h:14` |
| 44 | 函数读 `[928..1951]`，不检查入参长度，短缓冲会越界读 | `fft.c:168-169` |
| 45 | 抛物线插值的两道数值稳定性保护（分母 < 1e-6 或 < 1%·B、B 不高于两侧 10% 就放弃）不能删 | `fft.c:132-141` |
| 46 | 去直流只用 `UserParam.OSC_Original`（X1 零点），不区分 `V_div` | `fft.c:172` |
| 47 | 只测能量最大的单频成分，跳过 DC（k=1..511），谐波强的波形会报谐波频率 | `fft.c:183`、`fft.c:187` |
| 48 | `fft_twiddle.h` 自动生成，禁止手改 | `fft_twiddle.h:3` |

## 八、工程通用

| # | 约束 | 出处 |
|---|---|---|
| 49 | 全工程禁 `printf("%f")`，浮点显示一律走 `fmt_fixed_unit`（省约 4KB Flash） | `DsoCoreTask.c:1477`、`DsoCoreTask.c:1484`、`DsoCoreTask.c:1490`、`UserCode/Utils/format.h:3-7` |
| 50 | 底栏字符串显示缓冲是 `char[10]`，叠层数值缓存是 `char[12]`，格式化必须带 `sizeof` | `DsoCoreTask.c:105-107`、`DsoCoreTask.c:816-818`、`DsoCoreTask.c:1643-1677` |
| 51 | 暂停/恢复、进/出设置页的 UI 都要成对处理（`Dso_RestartAcquisition` ↔ `Dso_ResumeRunning`） | `DsoCoreTask.c:2396-2402`、`DsoCoreTask.c:2585-2591` |
| 52 | 退出示波器必须 `DSO_ADC_DeInit` 并清 `ADC_CCR.MULTI/DMA/DDS`，把 ADC1 还给 DPS/DMM | `DsoCoreTask.c:1925-1928`、`DsoCoreTask.c:2268-2269` |
| 53 | 刷新周期（TIM11）上限别超过约 500ms 级，否则主循环静默看门狗（50 圈 ≈ 500ms）会误判停摆 | `DsoCoreTask.c:483`、`DsoSources.c:35` |

## 九、界面动效（Phase 4 第二批）

- 设置项选中高亮由 `dso_sel_anim_tick` 在 `Start_DsoCoreTask` 每轮（仅 `DSO_PAGE_SETTING`）驱动；tick 必须用 `osKernelGetTickCount()` 的时间戳，不能改成逐帧累计。
- 选中色 `0xf3c0` / 普通色 `0xffff` / 顶栏底色 `0x1082` 已写在 `DsoCoreTask.c` 的常量里；改顶栏配色要同步改这三处，动画帧只重画对应项的小矩形。
- 值变化（上下键改时基/档位/边沿/触发模式/耦合）前先 `dso_sel_anim_stop` 再静态重画；进入设置页直接选中默认时基，MODE 长按退出时先 `finish` 再把当前项恢复普通色；整页 `DrawDsoMainBasicElement` 开头 `stop`。

## 十、长按 SET 的电压/时间参数叠层（两行）

| # | 约束 | 出处 |
|---|---|---|
| 54 | 叠层默认关闭，每次 `Resume_DsoCoreTask` 清零开关与读数，不写 Flash；仅主界面/设置页的 `KEY_SET + KEY_EVENT_LONG_PRESS` 开关，忽略 `KEY_EVENT_LONG_HOLD`；短按 SET 仍是暂停/继续 | `DsoCoreTask.c:2332-2336`、`DsoCoreTask.c:2405-2408`、`DsoCoreTask.c:2576-2579` |
| 55 | 面板固定 `x=9..309`、`y=188..219`（32 行，两行各 16 行），字库 `Mono5x7`（5×7）；每行四列：标签起点 `x=12/86/160/234`、字间距 1，数值从标签 x+25 起、域宽 49px；文本 y=192 为 VMAX/VMIN/VAVG/VRMS，y=208 为 TR/TF/+PW/-PW。数值字间距 1 的宽度超过 49px 时必须回退 0；显示时波形只画 `DSO_MEAS_Y0-DSO_WAVE_Y0=169` 行，关闭画 201 行，`Dso_WaveVisibleRows` 必须与这两个常量同步 | `DsoCoreTask.c:132-179`、`DsoCoreTask.c:1619-1621`、`DsoCoreTask.c:1675-1702`、`DsoCoreTask.c:1707-1720` |
| 56 | `Refresh_DSO_Waveform` 的网格解包、线段/触发三角裁剪与 `lcd_draw_data` 长度必须全部使用同一个 `rows`；关闭叠层必须重画 201 行覆盖旧面板；开关用 `DSO_SAMPLE_SHOW_BUFFER` 立即重画，暂停时也要生效 | `DsoCoreTask.c:672-807`、`DsoCoreTask.c:1736-1746` |
| 57 | VMAX/VMIN/VAVG/VRMS 与 TR/TF/+PW/-PW 必须来自同一帧 `raw_sorted_buf` 的 2881 点，在 `Refresh_DSO_Waveform` 覆盖 union 之前计算；电压必须经 `Current_Original_Offset()` 零点校正与 `zoom_factor` 换算，不能用 8 位显示码直算；VRMS 含直流，AC 耦合时读数为隔直后的相对 0 V | `DsoCoreTask.c:46-49`、`DsoCoreTask.c:448-458`、`DsoCoreTask.c:1407-1462` |
| 58 | 修改时基/档位/耦合后必须调用 `Dso_InvalidateMeasurements`：`valid=false` 显示 `--`、`clipped=false`、`timing_valid=0`，暂停时也立即重画；原始 ADC 触到 0 或 255 时有效数值前加 `~`，不得把近似值当精确值 | `DsoCoreTask.c:1446-1448`、`DsoCoreTask.c:1725-1730`、`DsoCoreTask.c:2523-2525`、`DsoCoreTask.c:2528-2530`、`DsoCoreTask.c:2540-2543`、`DsoCoreTask.c:2551-2553`、`DsoCoreTask.c:2556-2558`、`DsoCoreTask.c:2568-2571` |
| 59 | 叠层文字最多 5Hz（200ms）更新，且只在格式化结果变化时局部重画；`format_voltage` 必须按绝对值选 mV/V 并保留负号，负 VMIN 不得误走小值分支；`format_time` 按 ns/us/ms/s 分档；叠层文本统一使用 `Mono5x7`（5×7），不得退回 9×16 的 `ui_mono` | `DsoCoreTask.c:1527-1573`、`DsoCoreTask.c:1575-1613`、`DsoCoreTask.c:1643-1702` |
| 60 | `Mono5x7` 的 `font_map` 在原有 0..15 号字符之后追加 `M/X/I/N/G/R/S/-/~`（16..24）与 `T/F/P/+/s/u/n`（25..31），共 32 项、`font_num=32`；字模文件 `图片与字体/font/Mono5x7.bin` 为 1120 B，烧录固件的同时必须更新外部 Flash `0:/font/Mono5x7.bin`，否则新字形（标签字母/符号、时间单位、负号、`~`）不显示。改字形时必须同步 `font_map`、`font_num` 与两份 `.bin` | `font.c:682-723`、`font.c:720`、`docs/UserCode/Drivers/font.md` |
| 61 | 四项时间参数必须由同一帧 2881 点原始缓冲在波形刷新前计算；时间步长固定为 `1/time_base[TimeBase].sample_rate`（与 FFT 一致，不能用显示拉伸时间）；50% 边沿用 10% 幅度迟滞（最小 1 码）识别，TR/TF 取 10%/90%、+PW/-PW 取 50% 交点并用相邻样本线性插值；幅度差 <8 码或某项无完整事件时必须显示 `--`，不得输出伪造数值；每项最多统计帧内前 32 个完整事件的平均值，四项各自有 `timing_valid` 位 | `DsoCoreTask.c:1202-1400`、`DsoCoreTask.c:1448`、`DsoCoreTask.c:1643-1670` |

## 十一、上位机远程控制与暂停帧（2027-01-02 新增；只读快照已实机验证，设置/暂停帧未上板验证）

| # | 约束 | 出处 |
|---|---|---|
| 62 | `DSO_Remote_GetStatus` 只读全局与 `s_dso_meas`，不触发采集、不改设置、不抢 `Flash_Mutex`/I2C；任意 APP 可读取并带 `app` 字段，只有 `app==APP_DSO` 时上位机视为有效。`timing_valid` bit0..3 分别对应 TR/TF/+PW/-PW，`clipped` 为 ADC 触轨（0/255），`flags` bit0 暂停/bit1 测量有效/bit2 触轨/bit3 叠层显示。遥测固定 64B（version=1），遥测命令不要求设备运行 DSO | `DsoCoreTask.c:1944-1972`、`SerialCoreTask.h:64-79`、`SerialCoreTask.c:264-296` |
| 63 | **所有 DSO 远程写与抓帧都走单槽邮箱、在 DSO 任务上下文执行**：`DSO_Remote_SetSettings`（0x4E，改时基/垂直档位/耦合/触发沿/触发模式）、`DSO_Remote_SetPaused`（0x4F，暂停/继续）、`DSO_Remote_CaptureFrame`（0x50）均要求 `RunningApp==APP_DSO`，参数由任务侧再次校验；其它 APP、忙或超时返回失败。`DSO_Remote_Abort` 清邮箱与快照有效长度，并在 `Suspend/Resume_DsoCoreTask` 开头调用，防止跨 APP 残留 | `DsoCoreTask.c:1991-2113`、`DsoCoreTask.c:2147-2254`、`DsoCoreTask.c:2260-2282`、`SerialCoreTask.c:429-511` |
| 64 | **暂停帧只能抓稳定帧**：`DSO_Remote_CaptureFrame` 仅在 `Is_Pause`（含单次触发自动停帧）时复制 601 点显示缓冲；元数据记录该帧实际采集设置（`s_dso_frame_*`），暂停后改设置不得改写已抓帧的时基/档位；`DSO_Remote_ReadFrame` 只从稳定快照复制，0x51 每片最多 400 点、offset/count 由串口任务校验。显示码 0~255 是已缩放/钳位的屏幕数据，不是原始 ADC 校准值 | `DsoCoreTask.c:183-187`、`DsoCoreTask.c:443-447`、`DsoCoreTask.c:2101-2125`、`DsoCoreTask.c:2147-2254`、`SerialCoreTask.c:455-511` |
