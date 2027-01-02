# DsoSources（DsoSources.c）

> 组件文档 | 代码行数：1287 | 最后核对：`bd51f29`

## 一、总作用

它是示波器的**纯数据源**文件：没有一行函数，只有五张表——16 档时基参数表、8 档垂直灵敏度表、两张界面文字表、
一张 201×38 字节的网格位图、一张 256 项的电平→屏幕 Y 映射表，全部由 [DsoCoreTask](DsoCoreTask.md) 按枚举下标直接查。
它决定了"每一档时基对应的采样率/触发率/刷新周期/插值倍率"和"每一档电压量程的硬件衰减、程控放大、软件缩放系数"，
是改示波器标定与量程时唯一需要动的参数表。
时基表开头第 5~18 行的长注释就是**采样链路的完整设计依据**（三重交替为什么是 4 样本/触发、快档为什么锁 800kHz）。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `time_base[timebase_num]` | `const TimeBase_t[16]` | `DsoSources.c:19`（extern 于 `DsoCoreTask.h:64`） | 时基表，下标 = `TimeBase_e`。只读 |
| `div_base[div_num]` | `DivBase_t[8]`，**非 const** | `DsoSources.c:39`（extern 于 `DsoCoreTask.h:92`） | 垂直档位表。唯一被运行期改写的是 `zoom_factor` 字段（`Calculat_ZoomFactors`，`DsoCoreTask.c:973`） |
| `TriggerMode_Msg[2]` | `const char *const [2]` | `DsoSources.c:50`（extern 于 `DsoCoreTask.h:104`） | 自动 / 单次，按 `TriggerMode` 索引 |
| `CoupleType_Msg[2]` | `const char *const [2]` | `DsoSources.c:54`（extern 于 `DsoCoreTask.h:105`） | DC / AC，按 `CoupleType` 索引 |
| `grid_data[201][38]` | `const uint8_t` | `DsoSources.c:60`（extern 于 `DsoCoreTask.h:24`） | 网格位图，**7839 B ROM**；每行 38 字节、每字节 8 个水平像素（bit7 最左），有效 301 列，末字节只用高 5 位 |
| `y_lookup[256]` | `const uint8_t` | `DsoSources.c:1270`（extern 于 `DsoCoreTask.h:25`） | 采样码 0~255 → 屏幕行 Y（200~0），线性单调递减，用来替代逐点除法 |

### TimeBase_t 结构与 16 档实际取值（`DsoSources.c:19-36`）

结构定义见 `DsoCoreTask.h:52-62`：`TimeBase_e time_base; uint32_t sample_rate; uint16_t trigger_timer_psc; uint16_t trigger_timer_arr; uint16_t refresh_timer_psc; uint16_t refresh_timer_arr; uint16_t refresh_time; float stretch; char TimeBase_msg[8];`

| 档 | `sample_rate` | TIM8 PSC/ARR → 触发率 | TIM11 PSC/ARR → refresh_time | `stretch` | 一屏窗口 |
|---|---|---|---|---|---|
| 1us | 3200000 | 0 / 179 → **800 kHz** | 119 / 59999 → 50ms | 37.5130 | 24 µs |
| 2us | 3200000 | 0 / 179 → 800 kHz | 119 / 59999 → 50ms | 18.7565 | 48 µs |
| 5us | 3200000 | 0 / 179 → 800 kHz | 119 / 59999 → 50ms | 7.5026 | 120 µs |
| 10us | 3200000 | 0 / 179 → 800 kHz | 119 / 59999 → 50ms | 3.7513 | 240 µs |
| 20us | 3200000 | 0 / 179 → 800 kHz | 119 / 59999 → 50ms | 1.8757 | 480 µs |
| 50us | 2400000 | 0 / 239 → 600 kHz | 119 / 59999 → 50ms | 1.0000 | 1.2 ms |
| 100us | 1200000 | 0 / 479 → 300 kHz | 119 / 59999 → 50ms | 1.0000 | 2.4 ms |
| 200us | 600000 | 0 / 959 → 150 kHz | 119 / 59999 → 50ms | 1.0000 | 4.8 ms |
| 500us | 240000 | 0 / 2399 → 60 kHz | 119 / 59999 → 50ms | 1.0000 | 12 ms |
| 1ms | 120000 | 0 / 4799 → 30 kHz | 119 / 59999 → 50ms | 1.0000 | 24 ms |
| 2ms | 60000 | 0 / 9599 → 15 kHz | 119 / 59999 → 50ms | 1.0000 | 48 ms |
| 5ms | 24000 | 0 / 23999 → 6 kHz | 287 / 62499 → 125ms | 1.0000 | 120 ms |
| 10ms | 12000 | 0 / 47999 → 3 kHz | 575 / 62499 → 250ms | 1.0000 | 240 ms |
| 20ms | 6000 | 1 / 47999 → 1.5 kHz | 1124 / 63999 → 500ms | 1.0000 | 480 ms |
| 50ms | 2400 | 3 / 59999 → 600 Hz | 2749 / 63359 → 1210ms | 1.0000 | 1.2 s |
| 100ms | 1200 | 7 / 59999 → 300 Hz | 5624 / 63999 → 2500ms | 1.0000 | 2.4 s |

**采样率的来历**（`DsoSources.c:5`）：`sample_rate = 4 × 144MHz / ((psc+1)(arr+1))`，即"一次 TIM8 触发搬回 4 个样本"。

**显示窗口恒定 24 × 时基**，需要 `SORTED_BUF_SIZE = 2881` 个点：
- 慢档（50us 及以下）：令 `rate = 2881 / (24 × TimeBase)` 且 `stretch = 1`，一个原始点就是一个点；
- 快档（1us~20us）：触发率有硬件上限，`rate` 停在 3.2MSa/s，用 `stretch` 把窗口撑开。

**stretch 的含义**（`DsoCoreTask.c:1103-1159`）：每个**显示点**对应 `1/stretch` 个原始点；`stretch > 1.1` 时走 Catmull-Rom 重采样，并在一组 ±0.9 样本内取 5 个插值点的最大值。
校验：3200000 / 37.5130 ≈ 85303，即每个显示点只推进 1/37.513 ≈ 0.0267 个原始点（2881 个显示点只覆盖约 77 个真实样本）。所以 1us 档一屏展示的是约 8.33µs 的真实数据被 Catmull-Rom 拉宽到 24µs 的网格上——**时间轴由显示窗口而非采样率决定**。

### DivBase_t 结构与 8 档取值（`DsoSources.c:39-48`）

结构定义见 `DsoCoreTask.h:82-90`：`Vdiv_e div_type; float div_value; AttenuationTypeDef attenuation; MagnifyTypeDef magnify; float target_gain; float zoom_factor; char DivBase_msg[8];`

| 档 | `div_value` | 硬件衰减 | 程控放大 | `target_gain` | 初始 `zoom_factor` |
|---|---|---|---|---|---|
| 10mv | 0.01 | `Attenuation_1` | `Magnify_32` | 41.25 | 1 |
| 20mv | 0.02 | `Attenuation_1` | `Magnify_16` | 20.625 | 1 |
| 50mv | 0.05 | `Attenuation_1` | `Magnify_8` | 8.25 | 1 |
| 100mv | 0.1 | `Attenuation_1` | `Magnify_4` | 4.125 | 1 |
| 200mv | 0.2 | `Attenuation_1` | `Magnify_2` | 2.0625 | 1 |
| 500mv | 0.5 | `Attenuation_5` | `Magnify_4` | 0.825 | 1 |
| 1v | 1.0 | `Attenuation_5` | `Magnify_2` | 0.4125 | 1 |
| 2v | 2.0 | `Attenuation_5` | `Magnify_1` | 0.20625 | 1 |

`zoom_factor` 在 `Resume_DsoCoreTask` 里被改写成 `target_gain / (gain × atten)`：
`atten` = 1（`Attenuation_1`）或 `1/UserParam.OSC_Factor`（`Attenuation_5`，默认 5.0 → 0.2），`gain` = `OSC_AMP_X*`（`DsoCoreTask.c:957-975`）。
用默认标定算出来：10mv → **1.25**、500mv → **1.0**、2v → **1.0**，其余介于其间。

## 三、函数表

本文件不含函数，只有常量/变量定义。"作用"列给出每张表的消费点。

| 符号 | 位置 | 作用 |
|---|---|---|
| `const TimeBase_t time_base[timebase_num]` | `DsoSources.c:19` | 16 档时基参数。消费点：`TimeBase_Set` 取 PSC/ARR（`DsoCoreTask.c:997-1002`）、`Resume_DsoCoreTask` 同上（`DsoCoreTask.c:2356-2359`）、`Dso_RestartAcquisition` 取 `refresh_time/2`（`DsoCoreTask.c:384`）、`ApplyStretchToBuffer` 取 `stretch`（`DsoCoreTask.c:1107`）、`Calculate_WaveParas` 取 `sample_rate`（`DsoCoreTask.c:1461`）、顶栏文字取 `TimeBase_msg` |
| `DivBase_t div_base[div_num]` | `DsoSources.c:39` | 8 档垂直参数。消费点：`Div_Set` 取 `attenuation`/`magnify` 驱动 PC1 与 PC13-15（`DsoCoreTask.c:983-984`）、`Calculat_ZoomFactors` 改写 `zoom_factor`、`ApplyStretchToBuffer` 缩放电平（`DsoCoreTask.c:1155`）、`Calculate_WaveParas` 用 `zoom_factor`+`div_value` 换算 Vpp（`DsoCoreTask.c:1428-1432`） |
| `const char *const TriggerMode_Msg[2]` | `DsoSources.c:50` | 顶栏与设置页的触发模式文字（`DsoCoreTask.c:647`、`DsoCoreTask.c:2621`） |
| `const char *const CoupleType_Msg[2]` | `DsoSources.c:54` | 顶栏与设置页的耦合文字（`DsoCoreTask.c:648`、`DsoCoreTask.c:2624`） |
| `const uint8_t grid_data[201][38]` | `DsoSources.c:60` | 201 行 × 301 列网格位图，`Refresh_DSO_Waveform` 逐列解包成 `GRID_COLOR`/`BG_COLOR` 背景（`DsoCoreTask.c:687-700`）；长按 SET 叠层显示时只解包上方 169 行（底部 32 行让给两行参数面板）。1px 外框（行 0 与行 200）、每 25 行一条水平格线、每 25 列一条竖直虚线（字节图案 `0x84,0x21,0x08,…`） |
| `const uint8_t y_lookup[256]` | `DsoSources.c:1270` | 8 位采样码 → 屏幕行号：`y_lookup[0]=200`（底）、`y_lookup[255]=0`（顶）、`y_lookup[128]=128`。`Refresh_DSO_Waveform` 每次取 Y（`DsoCoreTask.c:706`、`DsoCoreTask.c:768`） |

## 四、依赖关系

- 依赖：只知道 `TimeBase_t`/`DivBase_t`/枚举类型（`#include "DsoCoreTask.h"`，`DsoSources.c:2`），不碰任何外设
- 被依赖：[DsoCoreTask](DsoCoreTask.md)（唯一消费者，所有表都按枚举下标直查）
- 反向耦合：`div_base[]` 的 `zoom_factor` 会被 `DsoCoreTask.c` 写，所以它必须是**可写变量**，不能加 `const`

## 五、约束与陷阱

### 5.1 时基表

- **快档锁死 800kHz / 3.2MSa/s**（`DsoSources.c:12-18`）：一次触发搬 4 个样本，单 ADC 一轮 `15 ADCCLK(约 417ns) + 2×DELAY(5 ADCCLK，约 278ns) = 约 1.1µs`。**触发周期必须大于它，否则 ADC 溢出（OVR）**，HAL 进错误态后采集再也起不来，屏上只剩一条直线。实测 800kHz（1250ns）稳定，900kHz（1111ns）、1MHz（1000ns）都变直线——**注释明确要求不要再往上试**。
- **`sample_rate` 必须等于 `4 × 144MHz / ((psc+1)(arr+1))`**（`DsoSources.c:5`）。TIM8 时钟 = APB2 定时器时钟 144MHz（SYSCLK 168MHz、APB2 分频 2、定时器 ×2）。任一行改 PSC/ARR 而忘了同步 `sample_rate`，频率读数就按比例偏。
  - 校验：50us 档 144M/240 = 600kHz × 4 = 2.4MSa/s；100ms 档 144M/8/60000 = 300Hz × 4 = 1200，均与表中一致。
- **慢档必须满足 `sample_rate ≈ 2881 / (24 × 时基)` 且 `stretch = 1`**（`DsoSources.c:8-9`）；快档必须 `sample_rate = 3200000` 并给出对应 `stretch`。混用会让一屏时间轴与网格（10 格 × 时基）对不上。
- **`stretch <= 1.1` 走 memcpy 分支**（`DsoCoreTask.c:1110`），所以 `1.0000` 的 11 个档**完全不做插值**，只有 5 个快档真正跑 Catmull-Rom。
- **TIM11 的 `refresh_time` 是 UI 刷新周期**，也是自动触发的最长等待：50ms 档就是"每 50ms 至少刷一帧"。`Dso_RestartAcquisition(true)` 会 `osDelay(refresh_time/2)`（`DsoCoreTask.c:384`），**100ms 档单帧至少要先等 1250ms 才开始触发**。同时主循环的静默看门狗阈值是 50 圈 ≈ 500ms（`DsoCoreTask.c:483`），刷新周期总长必须在它之下或配合调整，否则会被误判成采集停摆并反复重配 ADC。
- **PSC 与 ARR 都是 16 位**：100ms 档 PSC = 5624、50ms 档 2749、20ms 档 1124 就是为让 ARR 装得下而设的；想加更慢的档只能靠加 PSC。
- **枚举顺序 = 数组下标**：`time_base[i].time_base` 必须等于 `i`（`DsoSources.c:20-35` 第一列），改顺序会静默错档。

### 5.2 电压档位表

- **`div_base[]` 不能加 `const`**：`Calculat_ZoomFactors` 要写 `zoom_factor`（`DsoCoreTask.c:973`）。
- **`zoom_factor` 的初值 1 只是占位**，真正的值来自 `target_gain / (gain × atten)`；改 `target_gain` 会同时改变显示幅度与 Vpp 读数（Vpp 公式里有它，`DsoCoreTask.c:1432`）。
- **`magnify` 只能用 `Magnify_1`~`Magnify_32`**：`Calculat_ZoomFactors` 的 `switch` 只覆盖到 32，`Magnify_64`/`Magnify_128` 会落到 `default: gain = 1.0f`（`DsoCoreTask.c:970`），而硬件 `OSC_Magnify_Ctrl` 本身支持到 `Magnify_128`（`SwitchManager.h:52`）——**换更高倍率前必须先补 switch**。
- **`Attenuation_5` 的衰减比来自标定值 `UserParam.OSC_Factor`（默认 5.0）**，不是硬编码 5（`DsoCoreTask.c:960`）；量程换算依赖标定，标定跑过之后要重新进一次示波器才能生效。
- **`div_value × 8` = 一屏满量程电压**（`DsoCoreTask.c:1432`）：一屏固定 8 格，改网格格数必须同步改这个 8。

### 5.3 网格与 Y 表

- **`grid_data` 是 `uint8_t[201][38]`**，下标顺序是 `[行][字节列]`，**不是 `[行][像素]`**。1 字节含 8 个像素，bit7 在最左（`DsoSources.c:58-59`）。
- **301 列 = 37 字节 × 8 + 5**：叠层关闭 `rows=201` 时，`Refresh_DSO_Waveform` 先按 37 个满列块（201×8 像素）画，再单独处理最后 5 像素（201×5）；叠层显示（两行面板）`rows=169` 时改用 169×8 / 169×5（`DsoCoreTask.c:686-749`、`DsoCoreTask.c:751-807`）。**改 `[38]` 或 `[201]` 必须同步改这两段里硬编码的 37/5/201/1608/1005 与叠层常量 169**。
- **`grid_data` 占 7839 B ROM**，是示波器最大的常量表；不要做 RAM 副本（128KB SRAM 撑不起）。
- **`y_lookup` 必须是"递减 + 值域 0~200"**：`Refresh_DSO_Waveform` 之后还会 `CLAMP(raw_y − v_offset, 0, 200)`（`DsoCoreTask.c:707、DsoCoreTask.c:769`）。它只覆盖 0~255，**若以后把显示缓冲改成 12 位，这张表要一起扩**。
- **`y_lookup[128] = 128`** 与"触发电平 0 对应显示码 127、屏幕中线"的约定一致（`DsoCoreTask.c:898`）；改映射会让触发电平与显示对不上。

### 5.4 内存

| 项 | 大小 | 位置 |
|---|---|---|
| `time_base[]` | 16 × 24 B = 384 B（`const`） | `DsoSources.c:19` |
| `div_base[]` | 8 × 28 B = 224 B，**必在 RAM**（非 const） | `DsoSources.c:39` |
| `grid_data` | **7839 B** | `DsoSources.c:60` |
| `y_lookup` | 256 B | `DsoSources.c:1270` |
| 合计 | 约 **8.7 KB**，其中 8.1 KB 只读 | |

## 六、待确认

- **`time_base[].sample_rate` 名不副实**：它实际是"三重交替合成采样率"。若有代码在 `DSO_ADC_SetMulti(false)` 之后（校准流程）还用它算频率，结果会是实际的 4 倍。
- 1us/2us/5us/10us/20us 五档的 `sample_rate` 完全相同（3200000），只有 `stretch` 不同——即**这 5 档采的是同样 3.2MSa/s 的数据**，时间轴差异全部来自软件拉伸，所以 FFT 频率分辨率（3125 Hz）在这 5 档不变。属设计取舍，但与"一屏窗口"的直觉不同，建议在界面或手册注明。
- `div_base[500mv]` 的 `target_gain = 0.825`、`1v` 为 `0.4125`、`2v` 为 `0.20625` 正好 2 倍递减，与衰减/放大组合（5/4、5/2、5/1）同比例，说明这三档 `zoom_factor` 约等于 1；实测增益曲线是否如此未验证。
- `grid_data` 注释写"201行 × 301列"（`DsoSources.c:58`），而声明是 `[201][38]`；两者不矛盾，但注释里的"列"指像素、数组里的"列"指字节，易混淆。
- `y_lookup` 是纯线性 200→0 映射，未见对 LCD 像素非等距或探头带宽的非线性补偿。
