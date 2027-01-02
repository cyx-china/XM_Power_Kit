# fft（FFT/fft.c / FFT/fft.h / FFT/fft_twiddle.h）

> 组件文档 | 代码行数：201 + 15 + 149 | 最后核对：`bd51f29`

## 一、总作用

它把 [DsoCoreTask](../Task/DsoCoreTask.md) 每帧排好序的 2881 点 8 位原始采样截取中部 1024 点，加汉宁窗后做基 2 复数 FFT，
找出能量最大的交流频点并用三点抛物线插值做小数校正，返回"主频率（Hz）"——示波器底部栏的频率读数就是它。
旋转因子表是**编译期生成的常量表**（`gen_twiddle.py` 产出），运行时不再调用 `cosf/sinf`。
唯一调用方是 `Calculate_WaveParas`（`DsoCoreTask.c:1461`），在任务上下文串行执行，不进中断。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Get_Main_AC_Freq` | 函数 | `fft.h:16`（定义 `fft.c:154`） | 从 2881 点原始数据取中部 1024 点做 FFT，返回主交流分量频率（Hz，浮点） |
| `RAW_BUF_SIZE` | 宏 `2881U` | `fft.h:5` | 期望的输入长度，等于 `SORTED_BUF_SIZE`（`DsoCoreTask.h:13`）。**函数内部不用它做边界检查** |
| `FFT_N` | 宏 `1024U` | `fft.h:6` | FFT 点数，必须是 2 的幂 |
| `FFT_TW_N` | 宏 `513U` | `fft_twiddle.h:11` | 旋转因子表长度 = N/2 + 1（含 `cos(π) = −1` 这一项，汉宁窗要用） |
| `FFT_TW_COS[513]` | `static const float` | `fft_twiddle.h:13` | `cos(2πm/N)`，m = 0..512 |
| `FFT_TW_SIN[513]` | `static const float` | `fft_twiddle.h:81` | `sin(2πm/N)`，m = 0..512 |
| `MID_START_IDX` | 宏 `928U` | `fft.c:15` | 截取起点：`(2881 − 1024) / 2 = 928.5` 向下取整 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void FFT_Base2(float *x, float *y, int n)` | `fft.c:30` | 基 2 时间抽取：①位倒序重排（实虚部一起换）；②蝶形，`step = k/2`、`stride = n/k`，旋转因子取 `FFT_TW_COS[j*stride]`/`FFT_TW_SIN[j*stride]`，即 `W_k^j = e^{-j2πj/k}`（`fft.c:64-67`）。twin 表下标最大为 `511`，不越界 |
| `static void Apply_Hanning_Window(float *x, int n)` | `fft.c:90` | `n == FFT_N` 时用**周期汉宁窗** `w[i] = 0.5 − 0.5·cos(2πi/n)`，余弦查 `FFT_TW_COS`，用 `m = (i <= 513) ? i : (1024 − i)` 的半周期对称（`fft.c:107`）；其它长度退回 `n−1` 分母的 `cosf` 通用式 |
| `static float Quadratic_Interpolation(float *amp_sq, int max_k, int n_half)` | `fft.c:119` | 三点抛物线插值：先用 `sqrt(amp_sq)` 换成幅度，分母近零（< 1e-6 或 < 1%·B）、峰值不突出（B 不高于两侧 10%）时直接返回整数索引；否则 `delta = 0.5(A−C)/(A−2B+C)`，钳到 ±0.5 |
| `float Get_Main_AC_Freq(const uint8_t *raw_sorted_buf, uint32_t sample_rate)` | `fft.c:154` | 九步：清零三个静态缓冲 → 取 `raw_sorted_buf[928..1951]` 转 float → 去直流（`127 − UserParam.OSC_Original`）→ 汉宁窗 → `FFT_Base2` → 求 k = 1..511 的幅度平方 → 找最大点 → 抛物线校正 → 返回 `corrected_k × sample_rate / FFT_N` |

### 频率分辨率与量程（按各时基档）

`freq_res = sample_rate / 1024`，主频上限 = `511 × freq_res ≈ sample_rate/2`（只看正半轴）。

| 时基档 | `sample_rate` | `freq_res` | 可测上限（k = 511） |
|---|---|---|---|
| 1us~20us（5 档） | 3200000 | **3125 Hz** | ≈ 1597 kHz |
| 50us | 2400000 | 2344 Hz | ≈ 1198 kHz |
| 100us | 1200000 | 1172 Hz | ≈ 599 kHz |
| 200us | 600000 | 586 Hz | ≈ 299 kHz |
| 500us | 240000 | 234 Hz | ≈ 120 kHz |
| 1ms | 120000 | 117 Hz | ≈ 60 kHz |
| 2ms | 60000 | 58.6 Hz | ≈ 30 kHz |
| 5ms | 24000 | 23.4 Hz | ≈ 12 kHz |
| 10ms | 12000 | 11.7 Hz | ≈ 6 kHz |
| 20ms | 6000 | 5.86 Hz | ≈ 3 kHz |
| 50ms | 2400 | 2.34 Hz | ≈ 1.2 kHz |
| 100ms | 1200 | 1.17 Hz | ≈ 599 Hz |

窗口长度固定 1024 点 → 时间窗 = `1024 / sample_rate`（1us 档 320µs，100ms 档 853ms）。

### 汉宁窗形状（`w[i] = 0.5 − 0.5·FFT_TW_COS[m]`，已用表值核对）

| i | 0 | 128 | 256 | 384 | 448 | 480 | 512 |
|---|---|---|---|---|---|---|---|
| `w[i]` | 0.000 | 0.146 | 0.500 | 0.854 | 0.962 | 0.990 | 1.000 |

即"两端为 0、中点为 1"的标准汉宁窗（周期型）。`i > 512` 用 `1024 − i` 对称折叠，`i = 1023` 时 `m = 1`、`w = 0.0000094`。

## 四、依赖关系

- 依赖：`UserDefineManage`（只取 `UserParam.OSC_Original` 去直流，`fft.c:172`）、`fft_twiddle.h`、`math.h`（`sqrtf`/`fabsf`/`cosf`/`M_PI`）、`string.h`（`memset`）
- 被依赖：[DsoCoreTask](../Task/DsoCoreTask.md) 的 `Calculate_WaveParas`（`DsoCoreTask.c:1461`），结果写 `Wave_Freq`（KHz）
- 生成工具：`FFT/gen_twiddle.py`（不在编译列表里，只在改 `FFT_N` 时手工跑一次）

## 五、约束与陷阱

### 5.1 输入数据

- **只能传 `SortRawSamplesToBuffer` 的直接输出 `raw_sorted_buf`（2881 点 8 位原始码）**：`fft.h:14` 明确禁止传经过峰值抽取、缩放、插值的显示数据（如 `DSO_SAMPLE_SHOW_BUFFER`）——那是被钳到 0~255 的 601 点抽取结果，FFT 无意义。
- **函数读 `raw_sorted_buf[928]` 到 `[1951]`，不检查入参长度**：传入短于 1952 点的缓冲会越界读。
- **必须在 `Refresh_DSO_Waveform` 之前调用**：`raw_sorted_buf` 与 `grid_buffer` 是同址 union，刷屏会把它覆盖（`DsoCoreTask.c:448-450`）。

### 5.2 点数与表的强耦合

- **`FFT_N` 与 `FFT_TW_N` 必须满足 `FFT_N == (FFT_TW_N − 1) × 2`**，否则 `fft.c:9-11` 直接 `#error` 拦住编译。改 `FFT_N` 后**必须重跑 `gen_twiddle.py`**。
- **`MID_START_IDX`（928）是手写常量**（`fft.c:15`），不由 `FFT_N` 推导；改点数时这里也要改，否则窗口跑偏甚至越界。
- **汉宁窗分支依赖 `n/2 + 1 == FFT_TW_N`**：`fft.c:107` 的 `m = (i <= (int)FFT_TW_N) ? i : (n - i)`，当 `n > FFT_TW_N` 时 `i` 就可以取到大于 512 的值，`FFT_TW_COS[m]` 越界。**改 `FFT_N` 而忘了重生成表，会先被 `#error` 挡住；但如果只改了 `FFT_TW_N` 的对齐而没重算，这里会静默越界。**

### 5.3 内存（128KB SRAM，很紧）

| 项 | 大小 | 位置 | 说明 |
|---|---|---|---|
| `fft_real[1024]` | **4096 B** | `fft.c:18` | `static` 非 const，**常驻 RAM** |
| `fft_imag[1024]` | **4096 B** | `fft.c:19` | `static` 非 const，**常驻 RAM** |
| `fft_amp_sq[512]` | **2048 B** | `fft.c:20` | `static` 非 const，**常驻 RAM** |
| `FFT_TW_COS[513]` | 2052 B | `fft_twiddle.h:13` | `static const float` |
| `FFT_TW_SIN[513]` | 2052 B | `fft_twiddle.h:81` | `static const float` |
| **合计** | **约 14.3 KB** | | 运行时缓冲 10 KB + 因子表 4.1 KB |

- **旋转因子表是文件内 `static const`，Keil/GCC 默认放 `.rodata`（Flash）**，不占 SRAM；但若链接脚本把 `.rodata` 搬进 RAM，会**直接吃掉 4.1 KB SRAM**。核对余量前务必看 `.map` 里 `fft.c.o` 的两段表落在哪个区。
- 三个运行时缓冲是**文件级静态**：`Get_Main_AC_Freq` 不可重入，不能在两个任务里并发调用。
- 每帧用 `memset` 全清零 10 KB（`fft.c:163-165`），其中 `fft_imag` 与 `fft_amp_sq` 其实可以省掉（后续写入会覆盖），属于可以优化掉的固定开销。
- **`FFT_N` 一旦翻倍到 2048**：静态缓冲 20 KB + 表 8.2 KB，128KB SRAM 上放不下。**要提高频率分辨率的唯一正路是切慢档（降低 `sample_rate`），不是加点数。**

### 5.4 算法约束

- **只测"能量最大的单频成分"**：返回的就是 `max_k` 对应的频率。谐波比基频强的波形（方波、三角波）会报出谐波频率。
- **`k` 从 1 开始，跳过 DC**（`fft.c:183`、`fft.c:187`）：纯直流输入时 `max_k` 会停在小 k，返回值是个没有意义的小频率。
- **去直流用 `127.0f − UserParam.OSC_Original`**（`fft.c:172`），只按 X1 档零点算，**不看当前 `V_div`**：其它放大档的偏置与本处假设不同，残余 DC 经汉宁窗泄漏到 k = 1~2。
- **汉宁窗用周期型（分母 n 而非 n − 1）**（`fft.c:103-104`）：与标准汉宁窗相差不到 0.1%，换来复用旋转因子表、省掉 1024 次 `cosf`（约 1~2 ms）。改成分母 `n − 1` 就失去查表优化。
- **抛物线插值必须在幅度（`sqrt`）域做**（`fft.c:126-128`），且两道保护**不能删**：分母过小（< 1e-6 或 < 1%·B）或峰值不突出（B 不高于两侧 10%）就放弃插值、返回整数索引。删掉会在低信噪比下给出 1 格以上的乱跳。
- **`delta` 钳在 ±0.5**（`fft.c:147-148`）：超过说明三点不构成峰，钳位是兜底。
- 用本项目自己的旋转因子表做过离线验证：1024 点、320kSa/s、输入在 bin 51.3 时，峰值落在 bin 51、插值 delta = 0.247，输出 16014.8 Hz（真值 16031.2 Hz，误差 0.1%）；输入在整数 bin 200 时 delta = 0，输出正好 62500 Hz。

### 5.5 生成器

- `gen_twiddle.py` 的 `HALF = N // 2 + 1`（`gen_twiddle.py:10`）、表项 `%.9f`（`gen_twiddle.py:39`）。生成的头文件**禁止手改**（`fft_twiddle.h:3`："自动生成，请勿手工修改"）。
- 生成器把 `N = 1024` 写死（`gen_twiddle.py:9`）：改 `FFT_N` 时必须同步改这里再重跑，否则 `fft.c:9` 的 `#error` 会拦住。

## 六、待确认

- `Apply_Hanning_Window` 的非 1024 分支（`fft.c:95-98`）用 `n − 1` 分母，与主分支的周期窗定义不一致；当前工程永远走主分支，属遗留代码。
- `fft.h:12` 注释 "最大支持2.4MHz" 已过时：快档现在给的是 3.2MSa/s（`DsoSources.c:20-24`）。
- `RAW_BUF_SIZE`（`fft.h:5`）在 `fft.c` 里没有被使用，仅作文档说明；越界风险全靠调用方自觉。
`MID_START_IDX = 928` 就是 (2881 − 1024)/2 的向下取整，触发点 `raw_sorted_buf[1440]` 落在窗口内第 512 点、正好是窗中点；对频率测量无影响。
- `FFT_Base2` 的 `k` 同时用作"蝶形宽度"与内层循环变量（`fft.c:32`），可读性差但功能正确。
