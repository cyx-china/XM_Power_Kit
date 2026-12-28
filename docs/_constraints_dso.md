# 示波器（DSO）硬约束汇总

> 汇总自 [DsoCoreTask](UserCode/Task/DsoCoreTask.md) / [DsoSources](UserCode/Task/DsoSources.md) / [fft](UserCode/Algorithm/fft.md) 三个组件文档 | 最后核对：`bd51f29`
>
> 每条都带 `文件:行号`。**改任何一条之前必须同时核对同组内的其它条目。**

## 一、采样链路（ADC123 三重交替 + DMA）

| # | 约束 | 出处 |
|---|---|---|
| 1 | 快档合成采样率锁死 **3.2MSa/s（TIM8 触发 800kHz）**，不要往上调：900kHz / 1MHz 实测波形变直线（ADC 供不上，CDR 里是旧值） | `DsoSources.c:12-18` |
| 2 | `sample_rate` 必须等于 `4 × 144MHz / ((psc+1)(arr+1))`，改 PSC/ARR 要同步改表 | `DsoSources.c:5`、`DsoSources.c:19-36` |
| 3 | ADC 采样时间固定 3 个 ADCCLK，加长会超出一轮 1.1µs 预算 | `DsoCoreTask.c:1194` |
| 4 | 分辨率固定 8 位，与 uint8 缓冲 / `y_lookup[256]` / FFT 输入 0~255 全链绑定 | `DsoCoreTask.c:1171` |
| 5 | 从机 ADC2/ADC3 必须在配置完通道后**手动** `SET_BIT(inst->CR2, ADC_CR2_ADON)` | `DsoCoreTask.c:1199-1202` |
| 6 | 多模式设置必须在三个 ADC 都 `HAL_ADC_Init` 之后（HAL_ADC_Init 会清 ADC_CCR.MULTI） | `DsoCoreTask.c:1222` |
| 7 | DMA 目标缓冲必须 4 字节对齐 | `DsoCoreTask.c:39-40` |
| 8 | DMA 配置为 8 位宽、环形、DMA2_Stream4/CH0、高优先级，不能改宽度 | `DsoCoreTask.c:1251-1260` |

## 二、中断 / DMA 回调上下文

| # | 约束 | 出处 |
|---|---|---|
| 9 | 四个采集回调全在 ISR 上下文，**禁止 osDelay / 拿互斥锁 / 刷屏**，只能碰 volatile 标志与 NDTR | `DsoCoreTask.c:161-253` |
| 10 | TIM3 ISR 的**第一条语句**必须读 NDTR，不能挪回回调里（触发点精度依赖它） | `stm32f4xx_it.c:192`、`DsoCoreTask.c:169-173` |
| 11 | 每次 `HAL_ADCEx_MultiModeStart_DMA` 之后**必须** `dso_dma_bind_callbacks()`，否则一帧都不画 | `DsoCoreTask.c:226-253`、`DsoCoreTask.c:270` |
| 12 | TIM3 / TIM11 / DMA2_Stream4 的 NVIC 优先级都是 5，改一个要一起改 | `tim.c:348`、`tim.c:391`、`dma.c:76` |
| 13 | `Dso_StartCapture` 的返回值必须检查（HAL_BUSY 会静默定格） | `DsoCoreTask.c:258-259` |

## 三、触发链路

| # | 约束 | 出处 |
|---|---|---|
| 14 | 触发点位置公式固定：环形缓冲 `(5632 − NDTR) % 5632` → 排序缓冲 `[1440]` → 显示缓冲 `[300]` | `DsoCoreTask.c:659`、`DsoCoreTask.c:836`、`DsoCoreTask.c:975` |
| 15 | 一次触发只认第一次：`TriggerHandler` 先判 `Is_Trig`，并立刻关 TIM3 CC3 与 TIM11 | `DsoCoreTask.c:651-655` |
| 16 | 单次模式下 TIM11 不启动；`TimeBase_Set` 在"单次 + 暂停"时必须跳过 TIM11 启动 | `DsoCoreTask.c:304-306`、`DsoCoreTask.c:806-811`、`DsoCoreTask.c:1575` |
| 17 | 暂停恢复必须重新武装采集（只清 `Is_Pause` 会定格） | `DsoCoreTask.c:312-328` |
| 18 | `TriggerVoltage_Set` 含互斥锁 + 阻塞 I2C，只能在任务上下文调用；参数区间 −100~100 | `DsoCoreTask.c:668-685` |
| 19 | `Software_Trigger_FineTune` 的 `center=300` 与 `DSO_ShowBuffer_Deep=601` 的中点强耦合 | `DsoCoreTask.c:694`、`DsoCoreTask.h:11` |
| 20 | `Software_Trigger_FineTune` 访问 `buffer[i+1]`，i 上限 599 而缓冲只有 601 点，搜索范围不能再放宽 | `DsoCoreTask.c:705-710` |

## 四、缓冲区与内存预算（128KB SRAM）

| # | 约束 | 出处 |
|---|---|---|
| 21 | `raw_sorted_buf` 与 `grid_buffer` **同址 union**，`Calculate_WaveParas` 必须先于 `Refresh_DSO_Waveform` | `DsoCoreTask.c:44-49`、`DsoCoreTask.c:359-361`、`DsoCoreTask.c:1001-1002` |
| 22 | 示波器运行时缓冲合计约 16.5 KB（本文件 ≈12.4 KB + FFT 10 KB），新增缓冲前先算总量 | `DsoCoreTask.c:40/49/56/59`、`fft.c:18-20` |
| 23 | FFT 的三个缓冲是 `static` 非 const，常驻 RAM，且使函数不可重入 | `fft.c:18-20` |
| 24 | 旋转因子表 4104 B 为 `static const`，默认落 Flash；若链接脚本把 .rodata 搬进 RAM 会吃掉 4.1KB SRAM，必须查 .map | `fft_twiddle.h:13`、`fft_twiddle.h:81` |
| 25 | `FFT_N` 不能翻倍（1024→2048 需 20KB 缓冲 + 8.2KB 表），提高分辨率只能切慢档 | `fft.c:18-20` |
| 26 | `grid_data`（7839 B）与 `y_lookup`（256 B）是只读表，不要做 RAM 副本 | `DsoSources.c:60`、`DsoSources.c:1270` |
| 27 | `grid_buffer` 声明 1608 项，主循环用满 1608，末尾 5 列只用 1005 | `DsoCoreTask.c:46`、`DsoCoreTask.c:558`、`DsoCoreTask.c:614` |

## 五、枚举 / 数组下标耦合

| # | 约束 | 出处 |
|---|---|---|
| 28 | `TimeBase_e` 的枚举顺序就是 `time_base[]` 下标，且 `time_base[i].time_base == i` | `DsoCoreTask.h:27-45`、`DsoSources.c:20-35` |
| 29 | `Vdiv_e` 顺序就是 `div_base[]` 下标 | `DsoCoreTask.h:70-80`、`DsoSources.c:40-47` |
| 30 | 设置页用 `time_1us`/`time_100ms`/`div_10mv`/`div_2v` 做档位边界，新增档位必须在这两组枚举内部 | `DsoCoreTask.c:1537`、`DsoCoreTask.c:1541`、`DsoCoreTask.c:1562`、`DsoCoreTask.c:1566` |
| 31 | `TriggerMode_Msg[2]` / `CoupleType_Msg[2]` 直接用枚举值索引，只有两项，不能扩展 | `DsoCoreTask.c:463-464`、`DsoSources.c:50`、`DsoSources.c:54` |
| 32 | `Setting_CoupleMode` 必须留在 `DSO_SettingMenu_t` 最后（轮转边界） | `DsoCoreTask.h:113-119`、`DsoCoreTask.c:1522`、`DsoCoreTask.c:1526` |
| 33 | `page_handlers[DSO_PAGE_NUM]` 按指定下标填表，新增页面必须先扩枚举 | `DsoCoreTask.c:1413-1416` |

## 六、电压档位与标定

| # | 约束 | 出处 |
|---|---|---|
| 34 | `div_base[]` **不能加 const**（`zoom_factor` 运行期被写） | `DsoSources.c:39`、`DsoCoreTask.c:768` |
| 35 | `Calculat_ZoomFactors` 的 switch 只覆盖到 `Magnify_32`；要上 `Magnify_64/128` 必须先补 switch | `DsoCoreTask.c:758-766` |
| 36 | `zoom_factor` 仅在 `Resume_DsoCoreTask` 算一次；改标定参数后必须重新进示波器 | `DsoCoreTask.c:1367` |
| 37 | `Attenuation_5` 的衰减比来自标定量 `UserParam.OSC_Factor`（默认 5.0），不是硬编码 | `DsoCoreTask.c:755` |
| 38 | Vpp 换算依赖"一屏 8 格"，改网格格数必须同步改 `div_value * 8.0f` | `DsoCoreTask.c:1018` |
| 39 | `y_lookup` 必须是 0~200 的单调递减映射，屏幕中线对应码值 128 | `DsoSources.c:1270-1287` |
| 40 | `grid_data` 是 `[行][字节列]`，301 列 = 37×8 + 5，改尺寸要同步改 37/5/201/1608/1005 | `DsoSources.c:60`、`DsoCoreTask.c:501`、`DsoCoreTask.c:563` |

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
| 49 | 全工程禁 `printf("%f")`，浮点显示一律走 `fmt_fixed_unit`（省约 4KB Flash） | `DsoCoreTask.c:1047`、`DsoCoreTask.c:1054`、`DsoCoreTask.c:1060`、`UserCode/Utils/format.h:3-7` |
| 50 | 字符串显示缓冲只有 `char[10]`，格式化必须带 `sizeof` | `DsoCoreTask.c:103-105`、`DsoCoreTask.c:624-626` |
| 51 | 暂停/恢复、进/出设置页的 UI 都要成对处理（`Dso_RestartAcquisition` ↔ `Dso_ResumeRunning`） | `DsoCoreTask.c:1424-1430`、`DsoCoreTask.c:1587-1593` |
| 52 | 退出示波器必须 `DSO_ADC_DeInit` 并清 `ADC_CCR.MULTI/DMA/DDS`，把 ADC1 还给 DPS/DMM | `DsoCoreTask.c:1280-1283`、`DsoCoreTask.c:1307-1308` |
| 53 | 刷新周期（TIM11）上限别超过约 500ms 级，否则主循环静默看门狗（50 圈 ≈ 500ms）会误判停摆 | `DsoCoreTask.c:392`、`DsoSources.c:35` |

## 九、界面动效（Phase 4 第二批）

- 设置项选中高亮由 `dso_sel_anim_tick` 在 `Start_DsoCoreTask` 每轮（仅 `DSO_PAGE_SETTING`）驱动；tick 必须用 `osKernelGetTickCount()` 的时间戳，不能改成逐帧累计。
- 选中色 `0xf3c0` / 普通色 `0xffff` / 顶栏底色 `0x1082` 已写在 `DsoCoreTask.c` 的常量里；改顶栏配色要同步改这三处，动画帧只重画对应项的小矩形。
- 值变化（上下键改时基/档位/边沿/触发模式/耦合）前先 `dso_sel_anim_stop` 再静态重画；进入设置页直接选中默认时基，MODE 长按退出时先 `finish` 再把当前项恢复普通色；整页 `DrawDsoMainBasicElement` 开头 `stop`。
