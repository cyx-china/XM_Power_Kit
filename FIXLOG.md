# 修复日志（FIXLOG）

> 项目：XM_POWER KIT（STM32F407VE），工作区 `F:\STM32_Clion\XM_Power_Kit_V7`
> 用途：按 BUG 编号记录每一次修复——问题、根因、改动、验证、遗留。
> 编号与 [docs/ROADMAP.md](docs/ROADMAP.md) 的 P0/P1/P2 编号一一对应，便于回查原始条目。
> 建立时间：2026-11-30

## 索引

| 编号 | 标题 | 模块 | 状态 | 日期 |
|---|---|---|---|---|
| P0-01 | ADC 时钟使能顺序错误 + 重配前未复位句柄（DPS / DMM / DSO 三处） | DPS / DMM / DSO / Core | 已修复·已上板验证（DPS 入页配置正确） | 2026-11-30 ~ 12-01 |
| P0-16 | AWG 波形库负向钳位是死代码 | AWG / Algorithm | 已修复·上板对照（本平台无可观测差异，属 UB/告警清理） | 2026-12-01 |
| P0-15 | DSO 软件触发微调的循环上界是魔法数字 | DSO | 已修复·已上板自检（边界统计） | 2026-12-01 |
| P0-13 | bootloader 应答缓冲区 513B 与协议上限 512B 不一致 | Bootloader / 协议 | 已修复·未上板（守卫分支协议不可达，靠代码审查 + 正路径实机无回归） | 2026-12-01 |
| P0-09 | OTA 提交忽略 f_close 返回值 | OTA / 文件系统 | 已修复·已上板（close_strict；全流程 OTA 实测通过，失败注入未做） | 2026-12-01 ~ 12-02 |
| P0-14 | DMM 二极管/电阻计算的除零与 NaN | DMM | 已修复·已上板验证判定函数（10 组边界输入） | 2026-12-01 |
| P0-06 | Error_Handler 只闪灯不死机复位 | 系统 / main | 已修复·已上板验证（注入错误→记录→复位→恢复） | 2026-12-01 |
| P0-19 | DPS 写 DAC 失败仍继续上电 | DPS / DpsCoreTask | 已修复·已上板验证（NACK 注入→不合闸） | 2026-12-01 |
| P0-18 | DPS 扫描模式完全关闭保护 | DPS / DpsSafety | 已修复·已上板验证（1.2 倍仍 30ms 切断） | 2026-12-01 |
| P0-20 | 校准失败仍可保存坏系数 | CAL / DPS_Calibrate | 已修复·已上板验证（保存门控+DAC 换算） | 2026-12-01 |
| P0-17 | 蓝牙 DMA 接收「正好写满一圈」时整圈丢包 | SerialLink / 协议链路 | 已修复·已上板自检（指针算术 5 组） | 2026-12-01 |
| P0-02 | FATFS 全局 fil / res / br 跨任务共享 | 参数 / 图形 / 文件服务 | 已修复·已上板并发压测（400 轮 0 失败） | 2026-12-01 |
| P0-03 | 参数文件无 magic/版本/CRC，Save/Reset 原地覆盖 | UserDefineManage（参数持久化） | 已修复·已上板验证（A/B 双槽 + 迁移 + 损坏回落） | 2026-12-01 |
| P0-04 | 参数加载后不做范围/NaN 校验 | UserDefineManage（参数持久化） | 已修复·已上板验证（20 组非法值全回默认，20 组合法值零误修） | 2026-12-01 ~ 12-02 |
| P0-05 | 全工程无 IWDG / WWDG 看门狗 | 系统 / 任务调度 | 已修复·已上板验证（挂起 SensorTask 后 1.5 s 复位；4 分钟老化 0 复位） | 2026-12-02 |
| P0-07 | InitTask 初始化失败即死循环，无法降级/恢复 | 系统 / InitTask | 已修复·已上板验证（分级/降级/重试恢复/按键回 bootloader 四路径） | 2026-12-02 |
| HOTFIX-01 | bootloader「配置文件」自检永远失败 + GUI 无文字/图片 | 参数持久化 / Bootloader / 外部 Flash 资源 | 已修复·已上板验证（启动 9.39 s → 0.78 s，50 个资源文件回灌） | 2026-12-02 |
| P0-08 | bootloader 在任何挂载失败时自动格式化 | Bootloader / 文件系统 | 已修复·已上板验证（I/O 错误不格式化、真空白卷才格式化） | 2026-12-02 |
| P0-10 | 手动回滚不校验 PREV.BIN（应用侧） | OTA / OtaService | 已修复·已上板验证（坏快照被拒，status 7） | 2026-12-02 |
| P0-11 | OTA 状态记录整扇区擦写，掉电即丢 | Bootloader / 状态区 | 已修复·已上板验证（256 槽追加日志 + 300 条压测） | 2026-12-02 |
| P0-12 | 应用镜像无完整性校验，只看向量表 | Bootloader / 应用校验 | 已修复·已上板验证（坏镜像被挡，有 PREV 则自动恢复） | 2026-12-02 |
| HOTFIX-02 | 短路时 LM5176 打嗝限流导致 SCP 有时不触发 | DPS / DpsSafety | 已修复·编译通过，**待上板验证** | 2026-12-19 |

---

## P0-01 ADC 时钟使能顺序错误（DPS / DMM / DSO 三处）

- **对应大纲条目**：docs/ROADMAP.md → P0-01
- **状态**：代码已修复，应用与 bootloader 均编译通过，Review 构建告警数不变（210 → 210），**未上板验证**
- **日期**：2026-11-30
- **改动文件**：`UserCode/Task/APP/DpsCoreTask.c`、`UserCode/Task/APP/DmmCoreTask.c`、`UserCode/Task/APP/DsoTask/DsoCoreTask.c`
- **未改动**：`Core/Src/adc.c`（CubeMX 生成文件，最终确认无需修改，见"根因分析"第 3 条）

### 1. 问题现象

三个 APP 各自重配 ADC，但都把 `__HAL_RCC_ADCx_CLK_ENABLE()` 写在 `HAL_ADC_Init` / `HAL_ADC_ConfigChannel` **之后**；三个 DeInit 又会 `__HAL_RCC_ADCx_CLK_DISABLE()`。首次上电因为 CubeMX 的 `MX_ADC1_Init` 已经开过时钟而"碰巧正确"，**第二次进入 APP 起 ADC 配置全部落空**，表现为：

- 回到 DPS 后电压/电流读数冻结，或分辨率、采样时间沿用上一次 DMM（12 bit / 480 周期）或 DSO（8 bit / 3 周期）的配置；
- 回到 DSO 后三重交替采样的从机不出数，或采样率与 ADCCLK 分频不符。

### 2. 实测的寄存器链路（根因分析）

1. **HAL_ADC_Init 的时钟陷阱**：`HAL_ADC_Init()` 只在 `hadc->State == HAL_ADC_STATE_RESET` 时调用 `HAL_ADC_MspInit()`；之后靠 `ADC_Init(hadc)` 直接写 `CR1/CR2/SMPR` 与 `ADC123_COMMON->CCR`。没有 RCC 时钟时这些写操作**全部落空**，而 HAL **没有任何错误路径**，照样返回 `HAL_OK`，外层 `if (... != HAL_OK) Error_Handler();` 也永远不触发 —— 这类 bug 天然静默。
2. **HAL_ADC_DeInit 只复位 ADC 自身寄存器**：`HAL_ADC_MspDeInit()` 只 `__HAL_RCC_ADC1_CLK_DISABLE()`，**不触碰** `ADC123_COMMON->CCR`（`ADCPRE`/`DELAY`/`MULTI` 等）。CCR 的复位值 `ADCPRE=2`、`VBATE=0`、`TSVREFE=0`。
3. **时钟断言不成立（确认 CubeMX 侧无需改动）**：
   - 上电时 `MX_ADC1_Init()` → `HAL_ADC_Init()` 第一步即 `HAL_ADC_MspInit()` → `__HAL_RCC_ADC1_CLK_ENABLE()`，且 `adc.c` 中 `HAL_ADC_MspDeInit` 全工程**无调用者** → ADC1 时钟在启动后始终为开；
   - DSO 自己 `__HAL_RCC_ADC2_CLK_ENABLE()` / `ADC3_CLK_ENABLE()` 且其 `DSO_ADC_DeInit` 的关时钟在"退出多重模式"之后（`s_adc_multi=false` 时也照常开 ADC2/3 时钟），从机时钟不受影响；
   - 结论：三个 APP 里这些"自己开关 ADC 时钟"的语句本来就不是必要条件，是历史遗留。
4. **真正的隐患在 ADCPRE 的恢复上**：HAL_ADC_DeInit 不复位 CCR，但一旦有人真的把 ADC1 时钟关掉，CCR 会随之复位到 `ADCPRE=2`（= PCLK/8，即 9 MHz），而三个 APP 的 Init 里都配置的是 `ADC_CLOCK_SYNC_PCLK_DIV2`（= 36 MHz）。DSO 用 8 bit + 3 周期采样时间，采样窗口会从约 417 ns 变成约 1.67 µs，高频波形与"触发 800 kHz"的时序前提全部失真。所以"DeInit 里关时钟"这一动作是必须去掉的错误做法，而不是必须保留的清理动作。

### 3. 修复方案

统一成一条不变量：**凡是要进 HAL_ADC_Init 的 ADC，RCC 时钟必须在调用之前已经打开；APP 的 DeInit 不负责关 ADC 时钟**（时钟归属下层 MspInit/MspDeInit）。

- `DPS_ADC_Init()`：把 `__HAL_RCC_ADC1_CLK_ENABLE()` 从"GPIO 初始化"段移到函数开头（`hadc1.Instance = ADC1;` 之前），并加注释说明为什么必须提前。
- `DPS_ADC_DeInit()`：删除 `__HAL_RCC_ADC1_CLK_DISABLE()`，注释说明 CCR/从机 ADCCLK 的连带影响。
- `DMM_ADC_Init()`：同 DPS，时钟使能提到函数开头。
- `DMM_ADC_DeInit()`：删除 `__HAL_RCC_ADC1_CLK_DISABLE()`。
- `DSO_ADC_Init()`：把 ADC1/ADC2/ADC3 三个时钟使能全部提到 `dso_adc_config(&hadc1, ADC1, true)` **之前**；原来的"使能时钟"段只保留 GPIOA/GPIOB 时钟。
- `DSO_ADC_DeInit()`：删除 `__HAL_RCC_ADC1/2/3_CLK_DISABLE()`；保留 `ADC->CCR &= ~(MULTI|DMA|DDS)` 的"退出多重模式"清理（这是必须的，且不受时钟影响）。

### 4. 验证

| 项目 | 结果 |
|---|---|
| Release 构建（应用 + bootloader） | 通过，无新增告警 |
| Review 构建（`-Wextra -Wshadow -Wformat=2 -Wundef`） | 通过，告警总数 210 → 210（未变） |
| 应用尺寸 | text 172944 / data 33540 / bss 72568（改动前 text 172992，减少 48 B） |
| bootloader 尺寸 | text 43564 / data 468 / bss 39388（未变，bootloader 不涉及） |
| 上板功能验证 | **未做**，需要按下面清单验证 |

**上板验证清单（待执行）**

1. 从主界面进入 DPS → 退出 → 再进入，重复 3 次。每次读数正常、5.00 V / 2.00 A 显示正确、无冻结。
2. DPS ↔ DMM 来回切换 3 次，确认 DMM 12 bit/480 周期与 DPS 12 bit/144 周期互不污染。
3. DPS → DSO → DPS，示波器能在所有时基档正常出波形（特别是 1/2/5 µs 档，验证 3.2 MSa/s 三重交替）。
4. DMM → DSO 切换，确认示波器从机 ADC2/ADC3 出数。
5. 用调试器（或临时打印）在每次 `*_ADC_Init` 返回后读一次 `ADC1->CR1`、`ADC1->CR2`、`ADC->CCR`：
   - DPS：`CR1.RES == 00`（12 bit）、`SMPR1` 对应通道 144 周期、`CCR.ADCPRE == 01`（PCLK/2）
   - DSO：`CR1.RES == 01`（8 bit）、`SMPR2` 对应通道 3 周期、`CCR.ADCPRE == 01`
6. 示波器检查 ADC 采样时序无异常（8 bit + 3 周期窗口约 417 ns）。

### 4.1 上板回归：第一次实测结果（2026-11-30，用户报告）

> **现象**：新固件刷入后，DPS ↔ DMM 来回切换，**第二次**切回 DPS 并开启输出（5V/2A），
> 显示 `0V 1.677A`（实际输出确为 5V），再切一次 DPS↔DMM 后恢复正常；DPS → DSO → DPS 一直正常。
>
> **能从这个现象直接读出的结论**：
> 1. `1.677A = 6.44*N/(4*4096)` 在 N = 0,1,2 时整数值完美吻合 → 显示的电流对应 ADC 原始码 **N≈0~2**，
>    也就是说"电压通道"采到的不是电压；
> 2. DPS 的 ADC 回调**还在跑**（否则不会刷新读数、也不会在默认 5.00V/2.00A）；
> 3. DSO 正常 → ADC1/2/3 的时钟链和 CCR 没坏；问题在 **ADC1 的规则组序列 / 通道映射**这一层。
>
> **"响度"曲线**：第一次 DPS↔DMM → 正常；第二次 → 坏；第三次 → 又正常。说明故障与"切换次数"的
> 奇偶/时序相关，而不是某个固定的配置错误——这类特征通常指向 **DeInit/Init 交错** 或
> **某一块 DMA 数据是在 DMM 采集期间写进 DPS 缓冲的**（在途回调没被拦住）。

### 4.2 已加入的回归自检（本次一并提交）

为了让这类"静默失效"以后能被直接定位，给三个 APP 的 `*_ADC_Init` 末尾都加了
`*_ADC_VerifyConfiguration()`：

| 函数 | 校验内容 |
|---|---|
| `DPS_ADC_VerifyConfiguration()` | 静态位（12bit/SCAN/EXTEN=T8_TRGO/SQR1.L=1/SQ1=ch9/SQ2=ch8）+ **软件触发 dry-run**：置 ADON 后检查 ADON 真的置上、SWSTART 后 EOC 真的到来，结束后恢复 CR2 原值 |
| `DMM_ADC_VerifyConfiguration()` | 静态位（12bit/SCAN/EXTEN/SQR1.L=2/SQ1=ch2/SQ3=ch0）+ 同样的 dry-run |
| `DSO_ADC_VerifyConfiguration()` | 8bit/SQR1.L=0/SQ1=ch3，多模式下额外校验 `ADC_CCR.MULTI == ADC_TRIPLEMODE_INTERL` |

- `Resume_DpsCoreTask` 里的 `HAL_ADC_Start_DMA` 现在检查返回值，失败直接 `Error_Handler()`，不再静默冻结。
- `DPS_ADC_Init` 在 `HAL_ADC_Init` 之后**显式清空 SQR1/SQR2/SQR3**，避免 DMM 的 3 通道序列残留。

**临时调试版**：`build/Release/XM_Power_Kit_DBG.hex`（与正式版同一份代码，仅多了
`dps_dbg_*` 观测变量和转储函数，验证完会删除）。

用户没有 ST-Link，改用 **DPS 主界面长按 MODE 键** 把现场快照写进外部 Flash 的
`0:/dpsdbg.txt`，再把该文件取出来分析。转储内容：

| 行 | 含义 | 正常值 | 故障时预期 |
|---|---|---|---|
| `==== SEG n ====` | 第几次转储（最多保留 8 段，满了从头覆盖） | 递增 | — |
| `verify=` | `DPS_ADC_VerifyConfiguration()` 返回值 | 1 | 0 = ADC 配置没写进硬件（CR1/CR2/SQR1） |
| `blocks=` | 每秒约 1000 递增 | 递增 | 不涨 = DMA/T8 触发停了 |
| `mode=` | 0=CV 1=CC | 空载 0 | 1 = 误入 CC（DAC 被往下压） |
| `dac=` / `pid_dac=` | 最近一次写入 MCP4725 的码值 | 5V 约 3562 | 明显偏离 = 控制环异常 |
| `sum_v=` / `sum_i=` | 64 个采样的累加（原始码 × 64） | 5V 时 sum_v≈20700 | sum_v≈0 且 sum_i 正常 = 通道顺序反了 |
| `vraw=` / `iraw=` | 本块原始值（未滤波） | vraw≈5.0 iraw≈0 | — |
| `vfilt=` / `ifilt=` | 本块滤波值 | 同上 | — |
| `V= Current= Power=` | 界面显示值 | 5.000/0.000 | 0.000/1.677 复现故障 |
| `smp=` | 128 个 `dps_adc_raw_buf` 原始码（每行 16 个，偶=ch9 电压，奇=ch8 电流） | 电压约 324、电流约 0 | 若偶数位全是 0~2 就是电压通道采空 |

转储文件位置：外部 Flash 的 FAT 分区 `0:/dpsdbg.txt`，把设备当 U 盘接电脑即可拷出。

### 4.3 追加定位（2026-12-01，接 ST-Link 实机调试）

> 这一段推翻并重写了 4.1 的推测，是本 BUG 的最终结论。

**(a) 用 ST-Link 直接读 ADC1 寄存器（MCU 运行中热连接）**

| 时刻 | SQR1 | SQR3 | ADC_CCR | 结论 |
|---|---|---|---|---|
| 刚上电、停在主界面 | 0x00000000 | 0x00000003（只有 ch3） | 0x00000000 | ADC1 里是 DSO 留下的资料，不是 DPS 的 |
| 用户进入 DPS 后（修复前） | 0x00000010（L=1） | 0x00000003（仍是 ch3） | 0x00030000 | 组长度对了，**通道还是错的** |
| 在 DPS_ADC_Init 末尾加检查点后 | 检查点被写入 | — | — | DPS_ADC_Init 确实执行过 |

结论：DPS_ADC_Init 执行了、HAL_ADC_Init 生效了，但 **HAL_ADC_ConfigChannel 写进去的通道位随后被覆盖成 ch3**。

**(b) 更早一处错：为清 DMM 残留而加的三行**

```c
ADC1->SQR1 = 0;  ADC1->SQR2 = 0;  ADC1->SQR3 = 0;   // 为清 DMM 3 通道残留而加（错误）
```

HAL_ADC_ConfigChannel 分配 rank 时调用 HAL 的“只置位”宏把 L 调到 max_rank；
这个宏写的是“带置位掩码的 SQR1 写回”。若在此之前先把 SQR1 整个写成 0，
该宏就等于“把清零后的 SQR1 原样写回”，L 永远停在 0 —— 2 通道序列退化成 1 通道，
电压/电流交替采样直接失效。**这三行已删除，原位置留下“为什么不能清”的注释。**

**(c) 真正需要补的两处（已补）**

1. 三个 APP 重配 ADC1 前先 `HAL_ADC_DeInit()`。
   `HAL_ADC_Init` 只在 `State == HAL_ADC_STATE_RESET` 时才走 `MspInit`；DPS/DMM/DSO 各有自己的
   `ADC_HandleTypeDef` 却都指向同一个 ADC1，切换过程中没有任何一方清理别人留下的句柄状态
   （`State`/`Lock`/内部 `y2x` 等）。先 DeInit 再 Init，才能保证每次都从复位态开始配置。
2. DeInit 里不再关 ADC1 的 RCC 时钟（4.1 已做）。`HAL_ADC_DeInit` 不复位 `ADC123_COMMON->CCR`，
   但时钟一关 CCR 跟着复位，ADCPRE 回到 PCLK/8，而三个 APP 都按 PCLK/2 使用。

**(d) 新增的回归自检**（编译进正式固件，失败直接 `Error_Handler()`，不再静默）

- `DPS_ADC_VerifyConfiguration()` / `DMM_ADC_VerifyConfiguration()` / `DSO_ADC_VerifyConfiguration()`
- `Resume_DpsCoreTask` 里的 `HAL_ADC_Start_DMA` 检查返回值。

**(e) 构建结果**：应用 text 172992 → **173328**（+336 B，自检代码）；bootloader 不变。

### 4.4 上板验证记录（2026-12-01，ST-Link 实机）

| 项 | 方法 | 结果 |
|---|---|---|
| ADC1 序列恢复 | 进入 DPS 后 SWD 读 ADC1 | **通过**：SQR1=0x00100000（L=1，2 转换）、SQR3=0x00000109（SQ1=ch9 电压、SQ2=ch8 电流）、CR1=0x04000100（12bit+SCAN）、CR2=0x1E000301（ADON+T8_TRGO 上升沿）、SMPR2=0x00100000（ch8/ch9 均 144 周期）、TIM8 已启动 |
| 修复前对照 | 同上 | SQR1=0、SQR3=0x00000003（只剩 DSO 的 ch3）、CR2=0x1E000600（EXTSEL 仍是 DSO 的) |
| 开机自检 | 上电后读 7 个 pass 标志 | 全部 1（Flash/FATFS/INA226/TMP102/MCP4725_DC/MCP4725_OSC/用户配置） |
| DPS 电压电流读数 | 界面 | 见下 |
| DPS↔DMM 来回 3 次 | 切换后开输出 5V/2A | 见下 |

**调试探针已全部删除**，探针固件（text 173384）已换回干净修复版 **text 173328**。

**读寄存器踩过的坑（勿再重复）**：
1. 固件一变，静态变量地址就变（`RunningApp` 从 0x2000F4FF 变到 0x2000F4F7），用错地址读出 0 会误判成“初始化没跑完”。
2. STM32_Programmer_CLI 的 `-r32` 只回一行且不可靠；读寄存器要 `-u <addr> <size> <file>`，但**外设区域的多次读取会串行错位**（同一次读到的 TIM8 CR1 一会儿 0xb2 一会儿 0x07），关键判断应做多次一致校验。
3. 固件跑在 CCM（0x20000000），ST-Link 的软复位命令会被 FIFO 截断——需要用户手动按 RESET 键。
### 5. 遗留与备注

- 本次未清理 `adc.c` 的 `HAL_ADC_MspDeInit`（仍会关 ADC1 时钟）。当前全工程没有调用者，但如果今后有人手动调 `HAL_ADC_DeInit` 后再 `HAL_ADC_Init`，MspInit 会重新开时钟，链路依然成立。
- 三个 APP 的 Init 仍各自 `HAL_ADC_Init` + 重配 GPIO/DMA，重复配置是设计现状（P2-21/P2-22/P2-23 的拆分项里可进一步抽公共层），本次只修顺序，不改结构。
- 三条 `HAL_ADC_PollForTransfer/hadc1` 相关的时序假设未改动。
- **调试代码清单（验证完必须删除）**：`dps_dbg_*` 10 个变量、`Dps_DebugDump()` 及其 `#define DPS_DBG_*`、
  `DpsCoreTask.c` 主界面/曲线页各一处 `KEY_MODE && KEY_EVENT_LONG_PRESS` 分支、`#include <stdio.h>`（若无其它用户）。
  删除前先确认 warm reset，因为 `static char buf[]` 占 SRAM。



### 4.5 重做与二次上板验证（2026-12-01 晚，分支 fix/roadmap）

上一轮的改动已被回退，本轮在 fix/roadmap 分支上**重新实现**了同样四处（DPS/DMM/DSO 各一处 Init 前置 DeInit + 开时钟 + Verify，DPS Resume 判 HAL_ADC_Start_DMA 返回值），实现细节与 4.3(c)(d) 一致，结论未变。二次上板验证如下。

**验证方法**：无法按实体键切 APP，临时在 UserCode/Task/PageSelectTask.c 的 Start_PageSelectTask 里插入探针（#define ADC_SWITCH_PROBE），开机后自动走 DPS → DMM → DSO → DPS 的切换路径（每步 600 ms），每步把 ADC1 现场写入 volatile adc_probe_rec_t g_adc_probe[6]，再用 OpenOCD mdw 读回。**验证完探针已删除**，最终固件不含探针。

**结果（PASS）**

| 记录点 | 场景 | ADC1 CR1 | SQR1 | SQR3 | SMPR2 | ADC_CCR |
|---|---|---|---|---|---|---|
| rec0 | 开机（CubeMX 默认） | 0x02000000（8bit） | 0 | 0x00000003（ch3） | 0 | 0 |
| rec1 | 首次进 DPS | 0x04000100 | 0x00100000（L=1） | 0x00000109（ch9/ch8） | ch8/ch9=144 周期 | 0 |
| rec2 | 切到 DMM | 0x04000100 | 0x00200000（L=2） | 0x00000022（ch2/ch1/ch0） | ch0/1/2=480 周期 | 0 |
| rec3 | 切到 DSO（多重交替） | 0x06000000（8bit） | 0 | 0x00000023 | ch3=3 周期 | 0x00006017（MULTI=0x17、DMA=1） |
| rec4 | **第二次进 DPS（原 BUG 点）** | 0x04000100 | 0x00100000 | **0x00000109** | ch8/ch9=144 周期 | 0 |
| rec5 | DPS 稳定运行 600 ms | 0x04000100 | 0x00100000 | 0x00000109 | ch8/ch9=144 周期 | 0 |

修复前 rec4/rec5 的 SQR3 会是 0x00000003（只剩 DSO 的 ch3），现象就是电压/电流读数冻结。本轮三个 APP 的 *_ADC_VerifyConfiguration() 全部通过，没有触发 Error_Handler()。

**构建**：text 173600 / data 33540 / bss 72568（比修复前 +608 B，自检代码）。bootloader 未改动。

**烧写注意（再确认一次）**：应用必须烧 .bin 到 0x08010000；烧 .hex 会因 .ccmram_rtos（0x10000000，32 KB FreeRTOS 堆）报 no flash bank found for address 0x10000000 并 Verify Failed。

### 4.6 验证中发现的既有问题（非本 BUG 引入，未修，转 P0-04）

DPS 输出关闭、任务运行 600 ms 后 Voltage 读出 0x7FC00000（NaN）。用 gdb 在 0x200050c8（UserParam.DPS_Voltage_Factor）下硬件观察点，命中 UserParam_LoadAllValues_NoLock()（Start_InitTask 调用）里的 memcpy：**加载前文件里就是 NaN**。板上 0:/uparam.bin 前 8 字节是 60 EA 00 00 00 00 C0 7F（DPS_Voltage_Original=0xEA60、DPS_Voltage_Factor=NaN），其后 240 字节与本仓库 boot_param_default[248] 完全一致。用串口 CMD_FS_WRITE 把前 8 字节改成正确值后，**复位一次又变回上述 8 字节**，说明复位到应用加载参数之间存在一次覆盖写入；芯片里的 bootloader 与 build/Release/Bootloader 构建产物不一致（前 4 KB 指令就不同），其 boot_param_default 区域内并没有这 8 字节，来源待查。

- 影响：DPS 界面电压显示 NaN；不影响本 BUG 的寄存器结论。
- 处置：**不属 P0-01**。P0-04（参数加载范围/NaN 校验）会给 LoadAllValues 加 isfinite + 范围钳位，把 NaN 打回默认值；bootloader 侧留待 P0-08/P0-12 重编重烧后复核。

---

## P0-16 AWG 波形库负向钳位是死代码

- **对应大纲条目**：docs/ROADMAP.md → P0-16
- **状态**：已修复并上板对比验证；**结论修正**：在 Cortex-M4 + arm-none-eabi-gcc 上这是"死代码 + UB + 12 条告警"，不是可观测的硬件缺陷（见第 4 节）
- **日期**：2026-12-01
- **改动文件**：`UserCode/Algorithm/wave_generator.c`

### 1. 问题

12 个波形生成函数都是这个写法：

```c
dac1_buffer[i] = (uint16_t)roundf(val);          // 先转 uint16_t
dac1_buffer[i] = (dac1_buffer[i] > DAC_MAX) ? DAC_MAX
               : (dac1_buffer[i] < 0) ? 0 : dac1_buffer[i];   // 再判 <0 —— 恒假
```

`dac1_buffer` 是 `uint16_t`，`< 0` 永远不成立，所以负向钳位（`? 0`）是死代码。
编译时 `wave_generator.c` 报 12 条 `comparison is always false`（P2-40 想让该文件进 `-Werror`，必须先把这里清掉）。

另外 `WaveGen_Square` 的 `low_level` 与 `WaveGen_Noise` 的上下限也是同样的"先转再判"顺序。

### 2. 根因

C 标准规定：浮点值转无符号整型时，若值不在目标类型可表示范围内，行为**未定义**（C99 6.3.1.4）。
旧写法先做这个转换、再想用 `< 0` 兜底，顺序颠倒——转换后的结果已经不是"负"的了。

### 3. 修复

新增一个统一入口（`UserCode/Algorithm/wave_generator.c`）：

```c
static uint16_t wave_clamp_dac(float val) {
    if (!(val > 0.0f))          { return 0U; }                  // 顺带挡住 NaN
    if (val >= (float)DAC_MAX)  { return (uint16_t)DAC_MAX; }
    return (uint16_t) roundf(val);
}
```

- 11 处 `dac1_buffer[i] = (uint16_t)roundf(val)` + 下一行钳位 → `dac1_buffer[i] = wave_clamp_dac(val);`
- `WaveGen_Square`：`high_level`/`low_level` 改为 `wave_clamp_dac(2047.5f ± amp_code)`，删掉两行事后钳位
- `WaveGen_Noise`：`s_noise_lo/s_noise_hi` 也走 `wave_clamp_dac`
- 用 `!(val > 0.0f)` 而不是 `val <= 0.0f`，是为了让 NaN 也落到 0（NaN 与任何数比较都为假）

### 4. 上板验证（含"修复前"对照）

临时在 `InitTask` 末尾和 `wave_generator.c` 加自检：把 `UserParam.DDS_Factor` 强制成 2.0（`amp_code` = 4.95×4095/(2×3.3) = 3071 > 2047.5，正弦下半周必落负值），依次调用 Sin/Square/Sawtooth，扫描 `dac1_buffer` 统计 min/max/等于 0 的样本数/等于 4095 的样本数，结果放 `volatile uint16_t g_wave_test[4][6]`，用 OpenOCD 读回。

| 版本 | 波形（N=500） | min | max | ==0 样本 | ==4095 样本 |
|---|---|---|---|---|---|
| 修复前（HEAD 原码） | Sine | 0 | 4095 | 133 | 133 |
| 修复前 | Square | 0 | 4095 | 250 | 250 |
| 修复前 | Sawtooth | 0 | 4095 | 84 | 84 |
| **修复后** | Sine | 0 | 4095 | **133** | **133** |
| **修复后** | Square | 0 | 4095 | **250** | **250** |
| **修复后** | Sawtooth | 0 | 4095 | **84** | **84** |

**两者完全一致。** 原因：Cortex-M4 没有"浮点转无符号"的截断指令，GCC 生成的是 `VCVTR.U32.F32`，它在值 <0 时**饱和到 0**（ARM 架构保证），所以旧代码在负面值上碰巧等价于新代码。

结论修正（写进本项）：P0-16 在本平台**没有可观测的硬件缺陷**（不会出现"输出顶到 4095 平台"），原来那条判断是纸上推演；它真正的问题是 **C 标准 UB（换了编译器/优化等级就可能变）+ 12 条告警 + 死代码**，属于必须清理但风险较低的一类。

### 5. 构建与遗留

- `wave_generator.c` 现在 0 条 `comparison always false` 告警；可继续做 P2-40（该文件加 `-Werror`）
- text 173820（含自检的旧版）→ **173312**（干净修复版，比 P0-01 后的 173600 少 288 B，因为 12 处内联钳位收敛成一个函数）
- 自检代码（`WAVE_SELFTEST`/`g_wave_test`/`WaveGen_SelfTest` 与 `InitTask` 里的调用）已全部删除
- 未做：负向偏置/超幅的真实示波器波形观察（需要按键进 AWG 界面，本次无法操作）

---

## P0-15 DSO 软件触发微调的循环上界是魔法数字

- **对应大纲条目**：docs/ROADMAP.md → P0-15
- **状态**：代码已修复，**已上板自检（边界统计全部符合预期）**
- **涉及文件**：`UserCode/Task/APP/DsoTask/DsoCoreTask.c`（唯一改动文件）

### 1. 问题（ROADMAP 原文的判断需要更正）

ROADMAP 写的是：`DsoCoreTask.c` 的 `Software_Trigger_FineTune()` 循环 `for (i = center - 125; i <= center + 125; i++)` 里访问 `buffer[i+1]`，上界 599 会让 `i=599` 读到 `buffer[600]`，而缓冲区只有 600 点 → 越界 1 字节。

**核对后：越界不成立。** `UserCode/Task/APP/DsoTask/DsoCoreTask.h:11` 定义 `#define DSO_ShowBuffer_Deep 601`，`DSO_SAMPLE_SHOW_BUFFER[601]` 的合法下标是 0..600；`i = 599` 读 `buffer[600]` 在界内。

真正的缺陷是**上界 599 是硬编码的魔法数字**，它默认了"缓冲区正好 600 点"这个错误前提：

- 缓冲区实际 601 点，`center = 300` 是触发点，前后各 300 点；
- 谁要是按注释/"600 点"去把 `DSO_ShowBuffer_Deep` 调小一档，`i` 的上界不会跟着变，立刻变成真实的越界；
- 而且这种越界读只会读到一个无意义的 RAM 字节，不报错、不崩溃，属于最难查的一类。

### 2. 改动

把"区间"交给调用者传入，函数内部只按 `len` 推导合法区间：

```c
static int16_t Software_Trigger_FineTune(const uint8_t* buffer, uint16_t len, EdgeType_e edge_type) {
    if ((buffer == NULL) || (len < 3U)) { return 0; }

    // 可用的最大下标：还要能读 buffer[i+1]
    const int16_t last = (int16_t) (len - 2U);
    int16_t i_begin = (int16_t) (center - search_range);
    int16_t i_end   = (int16_t) (center + search_range);
    if (i_begin < 1)    { i_begin = 1; }
    if (i_end > last)   { i_end = last; }

    for (int16_t i = i_begin; i <= i_end; i++) {
        uint8_t pos1 = buffer[i-1];
        uint8_t pos2 = buffer[i+1];
        ...
    }
}
```

- 函数签名新增 `uint16_t len`，原型与定义同步，唯一调用点 `Start_DsoCoreTask()` 传 `DSO_ShowBuffer_Deep`；
- 删掉 `if (i < 1 || i > 599) continue;`（这条正是魔法数字的来源）；
- 增加 `buffer == NULL || len < 3` 的入口守卫——`len` 太小的时候 `last` 会变成负数，`i_begin > i_end` 使循环自然不执行，返回值是 0（无微调），不是野值；
- `center = 300` 保留，但注释写明它对应 `DSO_BuildShowBuffer()` 的"触发点在显示缓冲第 300 点"约定。

### 3. 上板验证（自动化偏移统计）

因为板上没有可用的实体按键（无法进 DSO 界面看波形），改用"把边界统计打印到 RAM、再用 OpenOCD 读回"的方式证明循环实际走过的下标区间：

1. 临时把 `search_range` 从 125 改成 **300**（比正常值大一倍多，专门把 `i` 推到区间边缘）；
2. 在循环体里记录 `min_i / max_i / 命中次数`；
3. 在 `InitTask.c` 的 `Sys_Init()` 尾部临时调用 10000 次：
   - 第一段：`buf[601]`，`len = DSO_ShowBuffer_Deep (601)`；
   - 第二段：同一块缓冲，故意只传 `len = 302`，验证边界随 `len` 收缩；
4. `arm-none-eabi-nm` 取符号地址 → OpenOCD `mdw/mdh` 读回。

实测结果（`mdw 0x20005340 4` + `mdh 0x200055aa 2`）：

| 段 | 传入 len | 命中次数 | min_i | max_i | 期望 | 结论 |
|---|---|---|---|---|---|---|
| 1 | 601 | 5,990,000 (0x005B6670) | 1 | 599 (0x0257) | 10000×599，[1,599] | 一致 |
| 2 | 302 | 3,000,000 (0x002DC6C0) | 1 | 300 (0x012C) | 10000×300，[1,300] | 一致 |

- 第 1 段：`search_range = 300` 时理论区间是 [-1? , 600]，被夹到 [1, 599]，**max_i 恒为 599，从不出现 600**（`i=600` 会读 `buffer[601]`，那才是真越界）；
- 第 2 段：只把 `len` 改成 302，`max_i` 自动收缩成 300 —— 证明上界确实由 `len` 决定，而不是某个写死的常量；
- 两段都是 10000 次循环、次数正好等于 `10000 × (max_i - min_i + 1)`，说明区间首尾都被完整覆盖，没有跳过。

验证完成后临时代码已全部删除：`DsoCoreTask.c` 里的 `FT_SELFTEST` 统计块与 `FT_SelfTest()`、`DsoCoreTask.h` 的 `FT_SELFTEST` 宏、`InitTask.c` 里的调用。删除后重新构建并烧写，串口 `CMD_SYS_INFO` 应答正常（版本串 `STM32F407VE.261120.Rel.0015`）。

### 4. 构建

- text **173312** / data **33540** / bss **72568**，与 P0-16 之后完全相同：本项只改区间计算，没有引入新数据。
- 编译无新告警（`DsoCoreTask.h:11` 那条 `-Woverflow` 是 P0-15 之前就存在的，见第 5 节）。

### 5. 遗留与观察

- **未做**：进 DSO 界面用肉眼确认触发位置是否对齐。本机无实体按键输入手段，只能证明"下标不越界"，不能证明"波形看起来对"。
- 构建时 `DsoCoreTask.h:11` 有一条 `-Woverflow` 告警：`unsigned conversion from 'int' to 'EdgeType_e' changes value from '601' to '89'`。这是宏 `DSO_ShowBuffer_Deep 601` 被某个 `EdgeType_e` 形参接收导致的（历史遗留的弱类型写法），与本次改动无关，但会挡住 P2-40 的 `-Werror`，需要单独处理。
- `center = 300` 仍与 `DSO_BuildShowBuffer()` 的"触发点在第 300 点"约定耦合：如果以后改前触发深度（`DSO_PreTrigger_Deep`），这里必须同步，否则微调会围着一个错的中心搜索。

---

## P0-13 bootloader 应答缓冲区 513B 与协议上限 512B 不一致

- **对应大纲条目**：docs/ROADMAP.md → P0-13
- **状态**：代码已修复，应用与 bootloader 均编译通过，**未上板**（见第 4 节：bootloader 需先备份再烧，和 P0-08/09/10/11/12 一起做一次批量上板）
- **涉及文件**：`Bootloader/boot_proto.c`（唯一改动文件）

### 1. 问题

`reply()` 里是 `static uint8_t out[PROTO_MAX_PAYLOAD + 1U]`（513 字节），发送长度是 `len + 1`（状态码 + 数据）。而 `SerialProto_Send()` 的入口检查是：

```c
if ((uint32_t)link >= (uint32_t)LINK_NUM || len > PROTO_MAX_PAYLOAD) {
    return;                                  // 静默丢弃，没有返回值
}
```

`PROTO_MAX_PAYLOAD = 512`（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.h:44`），所以：

- 数据 `len = 511` → 负载 512 → 正常发出；
- 数据 `len = 512` → 负载 513 → `Send` 直接 return，**帧根本没出去，上位机只能等到超时**。

`out` 被声明成 513 字节这件事本身就说明"允许 513 字节负载"的假设还留在代码里。

### 2. 现在为什么还没炸，以及为什么仍然要修

当前唯一可能产生大应答的是 `FileService_Handle()` 的 `fs_read`：

- `FS_CHUNK_MAX = 432U`（`SerialCoreTask.h:48`），应答 = 2 字节实际长度 + 432 字节数据 = 434；
- 再 +1 状态码 = 435 ≤ 512，所以**实际链路跑不到 513**。

也就是说这是一条**潜在缺陷**：一旦有人为了提速把 `FS_CHUNK_MAX` 提到 510 以上（哪怕只是改一个常量），满帧应答就会开始被静默丢弃，而现象是"偶发超时、复位一下又好"，几乎无法定位。这类"静默丢弃"必须在有边界的地方显式挡掉。

### 3. 改动

```c
/* 一帧的负载 = 1 字节状态码 + 数据，总长不能超过 PROTO_MAX_PAYLOAD(512) */
#define BOOT_RSP_DATA_MAX   (PROTO_MAX_PAYLOAD - 1U)

/* FS 应答 = 2 字节实际长度 + FS_CHUNK_MAX 字节数据，再加 1 字节状态码必须放得下 */
_Static_assert((FS_CHUNK_MAX + 3U) <= PROTO_MAX_PAYLOAD,
               "FS response exceeds one frame payload (P0-13)");

static void reply(uint8_t cmd, uint8_t seq, uint8_t status, const uint8_t *data, uint16_t len)
{
    static uint8_t out[PROTO_MAX_PAYLOAD];      /* 513 -> 512，与实际可发长度一致 */

    if (len > BOOT_RSP_DATA_MAX)
    {
        /* 放不进一帧：回一个明确的错误码，而不是让 Send 静默丢帧 */
        out[0] = ST_E_PARAM;
        (void)SerialProto_Send(LINK_USB, cmd, seq, out, 1U);
        return;
    }

    out[0] = status;
    if ((len > 0U) && (data != NULL))
    {
        memcpy(&out[1], data, (size_t)len);      /* 原来的逐字节循环改成 memcpy */
    }
    (void)SerialProto_Send(LINK_USB, cmd, seq, out, (uint16_t)(len + 1U));
}
```

三点：

1. `out` 从 513 收到 512，和"一帧最多 512 字节负载"对齐；
2. 超长时**回 `ST_E_PARAM` 而不是静默丢帧**——上位机能立刻看到错误码，排障不再靠猜；
3. 加了 `_Static_assert`，把"FS 应答必须塞得进一帧"变成**编译期**约束：以后谁调大 `FS_CHUNK_MAX` 超过 509，bootloader 直接编不过，而不是运行时静默丢包。

### 4. 为什么这次没有上板

这条改动只在 bootloader 里生效，要验证就必须重烧 `0x08000000`。而本机芯片里的 bootloader **并不是仓库构建出来的那一份**（P0-01 排查时对比过：`0x08000000` 起前 4KB 就与 `build/Release/Bootloader/XM_Power_Kit_Boot.bin` 不同，来源未知），直接烧会覆盖掉一个无法复原的镜像。

所以决定：**先把 P0-08/09/10/11/12/13 这六项 bootloader 改动全部做完，再一次性做备份 + 烧写 + 验证**：

1. `dump_image` 备份 `0x08000000` 起 48KB（bootloader）与 `0x0800C000` 起 16KB（OTA 状态）；
2. 备份外部 Flash 上的 `0:/uparam.bin`（串口 `CMD_FS_READ`）；
3. 烧新 bootloader，验证维护模式（`CMD_SYS_INFO` 特性位）与正常启动；
4. 任何异常都用第 1、2 步的备份回滚。

在备份完成之前，这一项的状态记为"已修复·未上板"。

### 5. 构建

| 目标 | text | data | bss | 结果 |
|---|---|---|---|---|
| `XM_Power_Kit.elf`（应用） | 173312 | 33540 | 72568 | 与本项前一致（boot_proto.c 不进应用） |
| `XM_Power_Kit_Boot.elf` | 43556 | 464 | 39392 | 48KB 区内共 44020 B，余量 5132 B |

`_Static_assert` 通过（`FS_CHUNK_MAX + 3 = 435 ≤ 512`）。

### 6. 遗留

- **上板验证未做**（计划同上）。验收标准：构造 512 字节数据调用 `reply()` 时，上位机收到 `ST_E_PARAM`（而不是超时）；正常 `FS_READ`（≤434 字节数据）行为不变。
- **应用侧有同型问题**：`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:33-38` 也是 `s_rsp[PROTO_MAX_PAYLOAD]` + `SerialProto_Send(..., s_rsp, data_len + 1U)`，没有 `data_len + 1 ≤ 512` 的检查。当前 `FileService`（434）与 `Ota_Handle`（小应答）都到不了 512，所以同样只是潜在缺陷；**本次未改应用侧**（P0-13 只点了 bootloader），建议随 P1 的协议层整理一起加同一个守卫。

---

## P0-09 OTA 提交忽略 f_close 返回值

- **对应大纲条目**：docs/ROADMAP.md → P0-09
- **状态**：代码已修复，应用编译通过，**未上板**（需注入 `f_close` 失败，见第 4 节）
- **涉及文件**：`UserCode/Task/APP/SerialCoreTask/OtaService.c`

### 1. 问题

`ota_commit()` 在升级包收完之后是这么写的：

```c
(void)f_close(&s_file);
s_open = false;
if (!snapshot_current()) { ... }
if (!write_req(OTA_OP_UPGRADE)) { return ST_E_FS; }
s_reboot = true;
return ST_OK;
```

`f_close()` 是 FatFs 把文件最后一段数据、目录项、FAT 链**真正写出去**的地方（`f_write` 只写窗口缓冲）。它失败意味着升级包在介质上其实缺一截，但代码继续往下走：快照 → 写 REQ → 重启。bootloader 醒来后会拿一个缺尾巴的包去写内部 Flash。

验收标准里那句"OTA 状态保持旧版本"，在 `f_close` 失败时是不成立的。

同样的 `(void)f_close` 还出现在：

- `write_req()`：REQ 文件没落盘，但函数返回成功 → 上位机以为要升级了，重启后 bootloader 什么也没做；
- `snapshot_current()`：回滚快照 PREV.BIN 没落盘，但函数返回成功 → 回滚时读到坏快照（与 P0-10 呼应）。

### 2. 改动

新增一个**唯一入口**，避免以后再有人写 `(void)f_close`：

```c
/* FatFs 的 f_close 会做最后的目录项/缓冲回写，失败意味着"以为写进去了其实没有"。
   FileService.c 的 fs_write 已经严格检查这一点，OTA 这边以前一律 (void)f_close，
   等于把"快照/请求/升级包没落盘"当成成功（P0-09）。 */
static bool close_strict(FIL *file) {
    return f_close(file) == FR_OK;
}
```

`ota_commit()` 改为：

```c
/* 升级包的最后一段到这里才真正落盘：f_close 失败就不能继续快照/写 REQ/重启，
   否则 bootloader 会把一个缺尾巴的包当成已安装（P0-09）。 */
if (!close_strict(&s_file)) {
    s_open = false;
    (void)f_unlink(OTA_FILE_FW);     /* 包不完整，删掉让主机重传 */
    s_written = 0U;
    return ST_E_FS;
}
s_open = false;
```

`write_bootok()` / `write_req()` 改为 `bool okc = close_strict(&file); return okw && okc;`，`snapshot_current()` 的收尾改为 `return close_strict(&file);`。

这样三处"commit 决策"都建立在"数据真的到了介质上"这个前提上；失败时：

| 函数 | 失败后的状态 | 上位机看到 |
|---|---|---|
| `ota_commit` | 临时包被删除、`s_open=false`、**不写 REQ、不重启** | `ST_E_FS`，可以整包重传 |
| `write_req` | REQ 文件要么旧内容要么不存在，`s_reboot` 不会被置位 | `ST_E_FS` |
| `snapshot_current` | PREV.BIN 可能不完整，`ota_commit` 走 `f_unlink(OTA_FILE_FW)` 分支 | `ST_E_FS` |

### 3. 构建

- text 173340（+28 B）/ data 33540 / bss 72568，无新告警。

### 4. 为什么没有上板

要触发这条分支必须让 `f_close` 失败，正常板子上做不到。可选的注入手段都不理想：

- 在 `close_strict()` 里临时改成 `return false` 跑一次——能验证"失败后的行为"（不写 REQ、不重启、回 `ST_E_FS`），但需要先跑通一次完整的 OTA 上传（约 200KB，串口 ~30s），而 `ota_begin` 之后 `s_reboot` 前的任何一步都会影响板子的实际升级状态；
- 拔卡/断电注入会污染外部 Flash 的 OTA 目录。

因此本项的处理是：**先改代码，等 bootloader 批量验证那一轮一起做**（那时已经备份了 bootloader、OTA 状态区和 `0:/uparam.bin`，可以放心测一次完整 OTA + 一次 `close_strict` 强制失败）。

### 5. 遗留

- 上板验证未做（计划同上）；验收标准：强制 `close_strict()` 返回 false 时，上位机收到 `ST_E_FS`，板子不重启，`0:/ota/FW.BIN` 被删除，再次 OTA 能正常开始。
- `OtaService.c` 里仍有 3 处 `(void)f_close`：`head_from_file()`（只读，失败无所谓）、`ota_abort()`（本来就要删文件）、`snapshot_current()` 的两个错误分支（已经在返回 false 的路径上）——这几处**故意**保持忽略，不是漏改。

---

## P0-14 DMM 二极管/电阻计算的除零与 NaN

- **对应大纲条目**：docs/ROADMAP.md → P0-14
- **状态**：代码已修复，**已上板验证判定函数（10 组边界输入全部符合预期）**；界面肉眼确认未做
- **涉及文件**：`UserCode/Task/APP/DmmCoreTask.c`

### 1. 问题

二极管页在 `Refresh_Diode()` 里算等效电阻：

```c
float Res = UserParam.DMM_Res_R2K * Diode_Vol / (UserParam.DMM_Res_R2K_Voltage - Diode_Vol);
```

三种输入会把它打穿：

| 输入 | 结果 | 后果 |
|---|---|---|
| `Diode_Vol == DMM_Res_R2K_Voltage`（非 0） | `±inf` | `res <= 30` 成立 → **假短路**，屏幕显示 `inf` 类乱码并持续蜂鸣 |
| `Diode_Vol == DMM_Res_R2K_Voltage == 0` | `0/0 = NaN` | 所有比较都为 false → `dio_short` **保持上一次状态**，真短路时蜂鸣消失 |
| `DMM_Res_R2K == 0`（参数没加载/被写坏） | `Res == 0` | 恒判短路，一直响 |

`FormatFloatWithHundredth()` 是定点格式化，拿到 `inf/NaN` 会做浮点转整型，输出无意义数字。

同一类问题还散落在：

- 电压/电流页：`Refresh_Voltage()` / `Refresh_Curerrent()` 只看 `DMM_Voltage_OL` / `DMM_Current_OL`，**没有 isfinite 检查**——校准系数是 NaN 时（板上 `uparam.bin` 真的出现过 NaN，见 P0-01 的 4.6 节）会把 NaN 送进格式化；
- 电阻页：`Refresh_Resistance()` 已有 `!(Res >= 0.0f) || Res > full_scale` 的判断，NaN/±inf 都会落到 OL，**这一处原本就是好的**；`dmm_res_autorange()` 也用 `!(res >= 0.0f)` 挡住了 NaN。

### 2. 改动

**把判定从绘制里拆出来**，这样边界值可以在上板上直接喂进去看结果：

```c
typedef enum {
    DIO_VIEW_OL = 0,        /* 开路 / 超量程 / 数值非法 */
    DIO_VIEW_READY,         /* 有有效等效电阻 */
} dio_view_t;

static dio_view_t dio_decide(float diode_vol, float r_ref, float v_ref, float *res_out) {
    if (res_out != NULL) { *res_out = 0.0f; }
    if (!isfinite(diode_vol) || !isfinite(r_ref) || !isfinite(v_ref)) { return DIO_VIEW_OL; }
    if (!(r_ref > 0.0f)) { return DIO_VIEW_OL; }   /* 参数坏：宁可 OL 也不要假短路 */
    if (diode_vol > 1.0f) { return DIO_VIEW_OL; }  /* 原逻辑：>1V 视为开路 */

    float denom = v_ref - diode_vol;
    if (fabsf(denom) < 1e-6f) { return DIO_VIEW_OL; }   /* 除零 */

    float res = r_ref * diode_vol / denom;
    if (!isfinite(res) || res < 0.0f) { return DIO_VIEW_OL; }
    if (res_out != NULL) { *res_out = res; }
    return DIO_VIEW_READY;
}
```

`Refresh_Diode()` 改成先问 `dio_decide()`：OL 就画 OL（原来的防重绘逻辑保留），否则用算出来的 `Res` 走原来的 30Ω/33Ω 迟滞判断。**正常输入的算法与原来逐位一致**（同样的乘法除法顺序、同样的迟滞门限）。

电压/电流页各加一个判断：

```c
if (DMM_Voltage_OL || !isfinite(Voltage)) { ... 画 OL ... }
if (DMM_Current_OL || !isfinite(Current)) { ... 画 OL ... }
```

### 3. 上板验证（直接喂边界值）

判定函数被拆出来之后，可以在 `InitTask` 里用固定输入调用它、把结果写进 RAM，再用 OpenOCD 读回。10 组用例全部跑真实代码 `dio_decide()`，不是模拟：

| # | diode_vol | r_ref | v_ref | 期望 | 实测 view | 实测 res |
|---|---|---|---|---|---|---|
| 0 | 0.6 | 2000 | 1.2 | READY, 2000Ω | 1 (READY) | `0x44F9FFFF` ≈ 2000.0 |
| 1 | 1.2 | 2000 | 1.2 | OL（分母 0） | 0 (OL) | 0 |
| 2 | 0.0 | 2000 | 0.0 | OL（0/0 = NaN） | 0 (OL) | 0 |
| 3 | NaN | 2000 | 1.2 | OL | 0 (OL) | 0 |
| 4 | +Inf | 2000 | 1.2 | OL | 0 (OL) | 0 |
| 5 | 0.01 | 2000 | 1.2 | READY, ≈16.81Ω | 1 (READY) | `0x4186742B` ≈ 16.807 |
| 6 | 0.6 | 0 | 1.2 | OL（基准电阻 0） | 0 (OL) | 0 |
| 7 | 0.6 | 2000 | NaN | OL | 0 (OL) | 0 |
| 8 | 1.5 | 2000 | 1.2 | OL（>1V） | 0 (OL) | 0 |
| 9 | 0.6 | 2000 | 0.5 | OL（算出 -12000Ω） | 0 (OL) | 0 |

读回命令：`mdw 0x2000e5e0 20`（`g_dio_probe`，`arm-none-eabi-nm` 查到）。10 组全部符合预期，单精度浮点的 `0x44F9FFFF` / `0x4186742B` 与 Python 复算的 2000.0 / 16.80672 一致。

探针（`DMM_DIO_SELFTEST` 宏、`g_dio_probe`、`DMM_DioSelfTest()` 与 `InitTask` 里的调用）验证后已全部删除，重新构建并烧写，串口 `CMD_SYS_INFO` 应答正常。

### 4. 构建

- text **173524**（+184 B）/ data 33544（+4）/ bss 72576（+8）。

### 5. 遗留

- **界面肉眼确认未做**：本机没有实体按键输入，进不了 DMM 页看 `OL` / 电阻 / 压降的实际显示。已验证的是"判定结果正确"，不是"画面正确"。
- `dmm_rel_ref`（`:529`）在电阻 REL 模式下也会调用 `dmm_res_compute()`，此时若算出 inf/NaN 会存进 REL 基准，之后 `Res -= inf` 仍然是 inf → 走 OL 分支，**不会**产生乱码，所以本次没动。
- 参数侧 NaN 的根因在 `UserParam_LoadAllValues_NoLock()`（P0-01 的 4.6 节），由 **P0-04** 统一处理；本项只是让坏参数不再画出乱码。

---

## P0-06 Error_Handler 只闪灯不死机复位

- **对应大纲条目**：docs/ROADMAP.md → P0-06
- **状态**：代码已修复，**已上板验证（注入致命错误 → 记录 → 2s 复位 → 再次失败 → 第三次启动恢复）**
- **涉及文件**：`Core/Src/main.c`、`Core/Inc/main.h`、`STM32F407XX_FLASH.ld`、`UserCode/Task/InitTask.c`

### 1. 问题

原实现：

```c
void Error_Handler(void)
{
  //__disable_irq();
  while (1)
  {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_0);
    HAL_Delay(100);
  }
}
```

- 设备**挂着但不复位**：LCD 停在最后一帧，上位机超时，用户看到的是"死机"而不是"重启"；
- 没有看门狗（P0-05 未做），这个死循环就是终点；
- 错误信息什么都没有留下，复位后也查不到原因；
- 调用点全是 `Error_Handler()`，没有参数，HAL 库内部（`adc.c`/`dac.c`/`dma.c`/`fsmc.c`）也调它，所以**不能改成带参函数**，只能另开一个入口。

### 2. 改动

#### 2.1 跨复位错误记录（`.noinit`）

`STM32F407XX_FLASH.ld` 在 `.bss` 与 `._user_heap_stack` 之间加了一段：

```ld
  .noinit (NOLOAD) :
  {
    . = ALIGN(4);
    *(.noinit)
    *(.noinit*)
    . = ALIGN(4);
  } >RAM
```

`startup_stm32f407xx.s` 的清零循环只清 `_sbss.._ebss`，`.noinit` 在 `_ebss` 之后（map 里是 `0x20010A84`，长度 16），所以**软复位不会覆盖**，只有断电才丢——正好符合"下一次启动报告上一次错误"的语义。

记录结构（`Core/Inc/main.h` 的 USER CODE 区）：

```c
#define SYS_ERROR_MAGIC   0x45525231U        /* 'ERR1' */
#define SYS_ERROR_UNKNOWN 0xFFFFFFFFU
typedef struct {
    uint32_t magic;    /* SYS_ERROR_MAGIC 才认为记录有效 */
    uint32_t code;     /* 调用点传入的错误码 */
    uint32_t tick;     /* 出错时的 HAL_GetTick() */
    uint32_t count;    /* 连续进入致命错误的次数 */
} sys_error_t;
void Error_Handler_Report(uint32_t code);
const volatile sys_error_t *ErrorLog_Get(void);
```

#### 2.2 `Error_Handler_Report()`（main.c USER CODE 0 区）

```c
void Error_Handler_Report(uint32_t code)
{
    if (g_sys_error.magic != SYS_ERROR_MAGIC) { g_sys_error.count = 0U; }
    g_sys_error.magic = SYS_ERROR_MAGIC;
    g_sys_error.code  = code;
    g_sys_error.tick  = HAL_GetTick();
    g_sys_error.count++;

    /* 红灯常亮（PC0 = SYS_LED）；错误可能发生在 GPIO 初始化之前，先补一次配置 */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    ... HAL_GPIO_Init / HAL_GPIO_WritePin ...

    /* 约 2s 忙等：DWT 周期计数器，不依赖 SysTick/中断 */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT = 0U;
    while ((DWT->CYCCNT < SystemCoreClock * 2U) && (guard < 40000000U)) { guard++; }

    NVIC_SystemReset();
    for (;;) { }
}
```

`Error_Handler()` 本身变成一行 `Error_Handler_Report(SYS_ERROR_UNKNOWN);`（仍在 USER CODE 区内），所以 HAL 库内部的所有调用点自动获得新行为，不用改 CubeMX 生成的代码。

#### 2.3 下次启动怎么"报告"

`UserCode/Task/InitTask.c` 的 `Start_InitTask()` 一进来就读记录：

- 有记录：通过 `huart3` 打一行 `Last fatal error: 0x........ count=N tick=N`；
- 初始化失败页（红屏/状态表）底部再画一行 `LAST ERR 0x........ xN`（y=222，红字，用英文字形避免字体缺字）；
- 没有记录：什么都不做，正常启动零开销。

### 3. 上板验证

在 `Start_InitTask()` 开头临时插一段自检："记录存在且 `count < 2` 就主动 `Error_Handler_Report(0xE0000001)`"，于是前两次启动必然走致命错误路径，第三次必须正常起来。

| 观察点 | 内容 | 结论 |
|---|---|---|
| 烧写后 1.5s 读 PC | `0x08029746` | 正在 `Error_Handler_Report()` 里（函数入口 `0x080296D0`，偏移 0x76 落在 DWT 等待循环） |
| OpenOCD 日志 | 两次 `external reset detected` | 确实复位了两次，不是挂着 |
| `mdw 0x20010A84 4` | `45525231 E0000001 00000001 00000002` | magic=`'ERR1'`、code=`0xE0000001`、tick=1、count=2 |
| 8s 后 PC / 串口 | `0x08018382`（任务上下文）+ `CMD_SYS_INFO` 应答正常 | 第三次启动成功，**没有变成复位循环** |

两次复位都在 8s 内完成（每次约 2s 等待 + 启动时间），满足"3s 内复位"。

自检代码已删除，重新构建烧写，串口正常。

### 4. 构建

- text **173892**（P0-14 后是 173524，+368 B）/ data 33544 / bss 72592（+16，就是 `g_sys_error`）。
- `.noinit` 在 map 中位于 `0x20010A84`，`._user_heap_stack` 从 `0x20010A94` 开始，RAM 仍余量充足。

### 5. 遗留与注意

- **与 P0-05（IWDG）的相互作用**：这里的 2s 忙等期间**不喂狗**。IWDG 一旦启用，超时必须 > 2s（或在这段忙等里喂一次，但那时不能依赖中断）。做 P0-05 时必须一起看这条。
- `SYS_LED` 的有效电平没有在代码里写死依据（`gpio.c` 初始化时写高），本项只保证"错误时灯是常亮/常灭的稳定态"，不保证"红"。实际颜色未肉眼确认。
- 失败页那行 `LAST ERR ...` 的显示效果没看到（本机无法让初始化失败并拍照）；只验证了记录与串口报告。
- `ErrorLog_Get()` 的返回值是 `const volatile sys_error_t *`，调用方只读；清空靠断电。

---

## P0-19 DPS 写 DAC 失败仍继续上电

- **对应大纲条目**：docs/ROADMAP.md → P0-19
- **状态**：代码已修复，**已上板验证（注入 I2C NACK → 不合闸 → 弹提示 → 恢复后正常）**
- **涉及文件**：`UserCode/Task/APP/DpsCoreTask.c`

### 1. 问题

原 `Dps_TurnOutputOn()`：

```c
static void Dps_TurnOutputOn(void) {
    IsPowerOn = true;
    DpsSafety_Reset();
    Dps_ResetOutputAndWriteDac();       // 返回值/失败都没人管
    DpsPower_ON(); ...
}
```

`Dps_ResetOutputAndWriteDac()` 里 `MCP4725_WriteFast()` 的 `HAL_StatusTypeDef` 被直接丢弃，`osMutexAcquire()` 失败时整段跳过。MCP4725 是"写进去才变、不写就保持上一次"的器件，所以 I2C 一颗 NACK/超时，就会**带着上一次（可能是 30V 或上一次 CC 拉满）的 DAC 值合闸**，输出瞬间是未知电压。

### 2. 改动

- `Dps_ResetOutputAndWriteDac()` 改返回 `bool`：互斥锁失败立即返回 false；写失败等 1 个节拍重试一次，两次都失败返回 false。
- `Dps_TurnOutputOn()` 改返回 `bool`，**把"DAC 已写入"变成合闸的前置条件**：

```c
if (!Dps_ResetOutputAndWriteDac()) {
    IsPowerOn = false;
    DpsSafety_Disarm();     // 清防抖计时
    DpsPower_OFF();         // 双保险：三路开关全部断开
    DpsRelease_ON(); DpsDc_OFF(); DpsGnd_OFF();
    return false;
}
IsPowerOn = true;           // 写成功之后才置位，PID 任务不会拿旧值参与控制
DpsSafety_Reset(); ...合闸序列...
```

- 新增 `dps_dac_alert` 标志与 `Dps_ShowDacAlert()`：合闸失败时切回主界面，复用保护框样式弹 `DAC / OUTPUT OFF / SET CLEAR`。
- `Dps_DrawProtectDialog(void)` 改成 `Dps_DrawProtectDialog(const char *code)`，保护跳闸处传 `DpsSafety_CodeText(dps_fault_shown)`，DAC 路径传 `"DAC"`。
- 主循环新增与保护提示并列的 `dps_dac_alert` 分支：提示挂着时只接受点击清除，不刷新页面（否则提示框会被数值刷新覆盖）。
- 两处长按 SET（主界面 / 曲线页）都检查返回值，失败不再画 "ON"。
- 进入 APP 的初始化块里清 `dps_dac_alert`。

### 3. 上板验证

自检 `DPS_DacGateSelfTest()`（临时，`DAC_GATE_SELFTEST`）记录到 `g_dac_gate_probe[8]`，用**真实 I2C 失败**注入：把 `hmcp4725_DC.dev_addr` 改成 `0x61`（总线上没有这个从机，必然 NACK）。

| 下标 | 含义 | 实测 | 期望 |
|---|---|---|---|
| 0 | 正常路径返回值 | 1 | 1 |
| 1 | 正常路径 IsPowerOn | 1 | 1 |
| 2 | NACK 时返回值 | 0 | 0 |
| 3 | NACK 时 IsPowerOn | 0 | 0 |
| 4 | NACK 时 PD2（DpsPower）电平 | 0 | 0（断开） |
| 5 | 弹提示后 dps_dac_alert | 1 | 1 |
| 6 | 弹提示后 current_page | 0 | 0（PAGE_MAIN） |
| 7 | 恢复地址后返回值 | 1 | 1 |

`mdw 0x2000E5E0 8` → `00000001 00000001 00000000 00000000 00000000 00000001 00000000 00000001`，与期望逐项一致：**DAC 写不进去时继电器不闭合，界面弹 DAC 提示**。

自检代码已删除，重新构建烧写，串口正常。

### 4. 构建

- text **174172**（P0-06 后 173892，+280）/ data 33544 / bss 72592。

### 5. 遗留与注意

- `Dps_ShowDacAlert()` 的提示框只验证了标志位与页码，**没有肉眼确认画面**（无按键，且自检在启动阶段跑，画面随后被覆盖）。
- 稳态运行中（已合闸）PID 任务的 DAC 写失败仍只在下次变化时重试，会**保持上一次的 DAC 值**；有 OVP/OCP 兜底，但没有单独报错。若后续要做，可在 PID 任务里连续失败 N 次后走保护关机。
- 合闸失败后用户点 SET/编码器清提示，再次长按 SET 会重新尝试写 DAC。

---

## P0-18 DPS SetScanMode(true) 完全关闭 OVP/OCP/SCP

- **对应大纲条目**：docs/ROADMAP.md → P0-18
- **状态**：代码已修复，**已上板验证（阈值放宽生效、OVP 仍能在 30ms 内切断、SCP 关闭）**
- **涉及文件**：`UserCode/Task/APP/DpsSafety.c`、`UserCode/Task/APP/DpsSafety.h`（+ docs 同步）

### 1. 问题

原实现：

```c
if (s_scan_mode) {                      /* 诊断扫描：保护全部让位 */
    counters_clear();
    return s_fault;
}
```

`DPS_Calibrate` 的零点扫描从 1V 一路扫到 36V、限流放到 10A。扫描本身确实需要放宽保护（低压段本来就在恒流，SCP 会误切），但**整段保护全部跳过**意味着扫描期间任何真实过压/过流都没有兜底：硬件只有保险丝，一次失控就是 36V 直出。

### 2. 改动

- 新增 `DPS_SCAN_MARGIN_SCALE 1.5f`（`DpsSafety.h`）：扫描期间 OVP/OCP 的**余量乘以 1.5**，不是关闭判据。
- 删掉 `if (s_scan_mode) return`，改为在 `DpsSafety_Update()` 开头算一个缩放系数：

```c
const float scan_scale = s_scan_mode ? DPS_SCAN_MARGIN_SCALE : 1.0f;
normal_margin = margin_of(...DPS_OVP...) * scan_scale;
limit = target_current + margin_of(...DPS_OCP...) * scan_scale;
```

- SCP 在扫描期间保持关闭（唯一真正让位的判据）：`if (!s_scan_mode && ((int32_t)(now - s_scp_arm_tick) >= 0))`。理由写进注释：扫描起点 1V、限流 10A，低压段本来就在恒流，SCP 判据没有意义。
- 阈值含义：OVP 余量 = max(0.4V, 8%) × 1.5 → 5V 目标时 5.6V 切断（目标的 1.12 倍），36V 目标时 40.32V 切断。**1.2 倍过压一定会被切断**，正常的扫描过冲不会。
- 同步更新 `docs/UserCode/Task/DpsSafety.md`、`docs/_constraints_dps.md`、`docs/UserCode/Algorithm/DPS_Calibrate.md` 里"三路保护全关"的描述。

### 3. 上板验证

自检 `DPS_ScanSafetySelfTest()`（临时）：直接调用 `DpsSafety_Update()` 灌入合成电压/电流，测"多久跳闸"，结果存 `g_scan_probe[8]`。每组先 `Reset` + prime 一次（建立目标快照并进入 300ms 静默期），再等 350ms 才开始计时。

| 下标 | 场景 | 期望 | 实测 |
|---|---|---|---|
| 0 | 正常模式，5V 目标 / 6.0V 实测 | OVP(1) | 1 |
| 1 | 上述跳闸耗时 | ~30ms | 30ms |
| 2 | **扫描模式**，5V 目标 / 6.0V 实测 | OVP(1) | 1 |
| 3 | 上述跳闸耗时 | ~30ms | 30ms |
| 4 | 扫描模式，5.5V（超过正常阈值 5.4V、未超放宽阈值 5.6V） | 不跳(0) | 0 |
| 5 | 正常模式，5.5V | OVP(1) | 1 |
| 6 | 扫描模式，0.5V + CC | 不跳(0) | 0 |
| 7 | 正常模式，0.5V + CC | SCP(3) | 3 |

`mdw 0x2000E5C8 8` → `00000001 0000001e 00000001 0000001e 00000000 00000001 00000000 00000003`，逐项吻合：**扫描模式仍能 30ms 内切断 1.2 倍过压，只是不误切 1.1 倍**；SCP 在扫描期间确实关闭。

自检代码已删除，重新构建烧写，串口正常。

### 4. 构建

- text **174180**（P0-19 后 174172，+8；缩放系数被 LTO 折叠进原计算序列）/ data 33544 / bss 72592。

### 5. 遗留与注意

- 1.5 倍是折中值：零点校准的过冲实测没超过目标的 1.1 倍，但**没有在 36V 满载扫描全程实测**（需要人工接校准流程），后续做完整校准回归时确认不误切。
- OCP 同样放宽到 1.5 倍余量（10A 目标 → 11.5A 切断），扫描时输出电流本身很小，主要防的是"短路/负载异常"。
- 扫描结束仍然必须 `SetScanMode(false)` + `Reset()`，这一点没变。

---

## P0-20 校准失败仍置 mode=1，可保存坏系数

- **对应大纲条目**：docs/ROADMAP.md → P0-20
- **状态**：代码已修复，**已上板验证（保存门控 3 态 + DAC 换算 5 点）**；完整校准流程需人工接万用表，未跑
- **涉及文件**：`UserCode/Algorithm/calibrate/DPS_Calibrate.c`、`UserCode/Algorithm/PID.c`、`UserCode/Algorithm/PID.h`

### 1. 问题

```c
(void) DpsCal_RunZeroSweep();   // 返回值直接丢弃
 ...
MCP4725_WriteFast(&hmcp4725_DC, 2800, MCP4725_MODE_NORMAL);   // 写死 2800
 ...
if (fit_flags == 0U) { ...成功... } else { ...失败提示... }
mode = 1;                        // 失败也进"保存态"
```

三个后果：

1. 拟合失败（R2 过低、点数不够）后 `mode` 仍是 1，**再按一次 SET 就把坏系数写进参数区**，之后 DPS 精度不可信且没有任何提示；
2. `DpsCal_RunZeroSweep()` 失败（例如带载时电压扫不上去）也照样进入显示校准，用旧零点数据继续；
3. 合闸前硬写 DAC=2800。按当前系数（-102.09 / 4072.2）反算约 **12.5V**，而当时目标是 5V：合闸瞬间输出先被顶到两位数电压，再由 PID 拉回。

另外 `mode` 从不清零，第二次进校准会直接跳过校准进保存态。

### 2. 改动

- 新增 `cal_state`（`CAL_STATE_IDLE/OK/FAIL`）与 `dps_cal_can_save()`：**只有拟合成功才允许保存**；`mode = dps_cal_can_save() ? 1 : 0`，失败时再按一次 SET = 重试。
- 保存分支加双保险：`else if (mode == 1) { if (dps_cal_can_save()) {...} else { mode = 0; } }`。
- `DPS_Calibrate_Enter()` 里复位 `mode = 0; cal_state = IDLE;`（每次进校准都从头开始）。
- `DpsCal_RunZeroSweep()` 返回值参与流程：失败就停在原点页（函数内部已经把"请移除负载"等原因写在提示框里），不带着旧系数继续。
- 硬写 2800 改为 `PID_VoltageToDac(Target_Voltage)`，写完调 `PID_InvalidateDacCache()`；PID 里新增对外包装（`voltage_to_dac` 原本是 static）。

### 3. 上板验证

自检 `DPS_CalSaveGateSelfTest()`（临时）记录到 `g_cal_gate_probe[8]`：

| 下标 | 内容 | 实测 | 说明 |
|---|---|---|---|
| 0 | `cal_state=OK` → can_save | 1 | 成功可保存 |
| 1 | `cal_state=FAIL` → can_save | 0 | **失败禁止保存** |
| 2 | `cal_state=IDLE` → can_save | 0 | 没跑过也不能保存 |
| 3 | `PID_VoltageToDac(1.0V)` | 3970 | 4072.2-102.09≈3970 |
| 4 | `PID_VoltageToDac(5.0V)` | 3562 | 4072.2-510.45≈3562 |
| 5 | `PID_VoltageToDac(12.5V)` | 2796 | **≈ 旧的 2800，证实原硬编码约等于 12.5V** |
| 6 | `PID_VoltageToDac(36.0V)` | 397 | 上限 |
| 7 | `PID_VoltageToDac(100.0V)` | 397 | 超量程被钳到 36V |

`mdw 0x2000E5E0 8` → `00000001 00000000 00000000 00000f82 00000dea 00000aec 0000018d 0000018d`，逐项吻合。

自检代码已删除，重新构建烧写，串口正常。

### 4. 构建

- text **174276**（P0-18 后 174180，+96）/ data 33544 / bss 72592。

### 5. 遗留与注意

- **完整校准未跑**：9 点扫描会把输出推到 36V、需要万用表读数，本轮只验证了状态机与 DAC 换算，没验证"失败后按下 SET 走的是重试"这条 UI 路径（要真实制造拟合失败）。
- 失败后 `cal_state=FAIL`，界面上仍显示失败原因，再按 SET 重跑；没有再单独加"禁止保存"的提示文字（`DpsCal_FormatFailMsg` 已经说明失败原因）。
- `PID_VoltageToDac()` 只做电压→DAC，不改 PID 内部状态；外部用完必须 `PID_InvalidateDacCache()`。

---

## P0-17 蓝牙 DMA 接收「正好写满一圈」时整圈丢包

- **对应大纲条目**：docs/ROADMAP.md → P0-17
- **状态**：代码已修复，**已上板算术自检**（灌 NDTR/base/half 合成状态）；真实 1MB 蓝牙连续收包未测（无蓝牙对端）
- **涉及文件**：`UserCode/Task/APP/SerialCoreTask/SerialLink.c`、`docs/UserCode/Task/SerialLink.md`、`docs/_constraints_serial.md`、`docs/INDEX.json`

### 1. 问题

蓝牙链路（USART3 + DMA1_Stream1 循环模式）在高吞吐连续收包时会**整圈 512 字节凭空消失**，且没有任何计数或告警，上位机只看到超时。

### 2. 根因

旧实现用「相对位置」推断 DMA 写指针：

```c
uint32_t pos = BT_RX_RING_SIZE - DMA1_Stream1->NDTR;   /* 0..511 */
if (pos == s_bt_rx_pos) return;                        /* 认为没有新数据 */
```

两个缺陷叠加：

1. **两次 drain 之间 DMA 恰好写满一圈**（512 字节）时，`pos` 与上次完全相同，函数判定「无新数据」直接返回，整圈被丢；超过一圈则被新数据静默覆盖。
2. **只有 IDLE 中断触发 drain**。主机连续发送时 IDLE 可能很久不来，期间累计很容易超过一圈。

### 3. 改动（`SerialLink.c`）

改用「绝对字节计数 + DMA 半满/全满双中断」：

| 符号 | 作用 |
|---|---|
| `s_bt_base_abs` / `s_bt_half` | DMA 当前半区起点（绝对计数）与所处半区（0=前半，1=后半） |
| `s_bt_rd_abs` | 已喂给协议层的绝对计数 |
| `s_bt_overflow` | 消费者跟不上时真正丢弃的字节数（诊断用） |
| `bt_feed_abs(start_abs, len)` | `start = start_abs % 512`，绕回时拆成「尾部 + 头部」两段喂 `SerialProto_Feed(LINK_BT, ...)` |
| `bt_rx_drain_ndtr(ndtr)` | `total = s_bt_base_abs + pos - (s_bt_half ? 256 : 0)`；`delta = total - s_bt_rd_abs`；`delta > 512` 时计 `s_bt_overflow += delta - 512` 并只喂最近 512 字节 |
| `DMA1_Stream1_IRQHandler` | HT 事件 → `base += 256; half = 1`，TC 事件 → `base += 256; half = 0`，任一事件后 `bt_rx_drain()` |

`bt_rx_start()` 同步改为 `CR = CHSEL(4) | MINC | CIRC | HTIE | TCIE`，并**先清零四个状态量再开 DMA**；`DMA1_Stream1` 与 `USART3` 的 NVIC 优先级都设 6（同优先级互不嵌套，`SerialProto_Feed` 的内部状态不会被两边同时改）。

### 4. 验证

**上板算术自检**（`g_bt_probe[8]`，直接灌合成 `NDTR/base/half`，探针已删）：

| 场景 | 期望 | 实测 |
|---|---|---|
| 前进 100 字节 | rd=100, ovf=0 | `0x64` / `0` |
| HT 事件后到 300 | rd=300 | `0x12C` |
| TC 事件后绕回到 522 | rd=522 | `0x20A` |
| **恰好一圈未 drain**（total=1034） | rd=1034, ovf=0（旧实现此处丢 512） | `0x40A` / `0` |
| 超过一圈（total=1600） | rd=1600, ovf=54 | `0x640` / `0x36` |

### 5. 构建

- text **174492**（P0-20 后 174276，+216）/ data 33544 / bss 72600（+8）。

### 6. 遗留与注意

- **真实吞吐未测**：没有蓝牙对端，只验证了指针算术。整机连续性需要上位机通过蓝牙模块灌 1MB 数据才能确认。
- **`s_bt_overflow` 目前无读者**，只能调试器看。它是判断链路丢包的唯一线索，建议后续在 `CMD_SYS_INFO` 或诊断页暴露。
- **DMA1_Stream1 被独占且新开了中断**：任何新增使用 DMA1 Stream1 的代码都会与蓝牙接收抢流。
- `bt_rx_drain()` 现在被两个中断（USART3 IDLE、DMA1_Stream1）调用，两者的 NVIC 优先级必须保持一致（都是 6），否则会出现重入。

---

## P0-02 FATFS 全局 fil / res / br 跨任务共享

- **对应大纲条目**：docs/ROADMAP.md → P0-02
- **状态**：代码已修复，**已上板并发压测**（400 轮参数写入 + 读回校验，GUI 同时刷新，0 失败）
- **涉及文件**：`UserCode/Utils/fs_guard.c`（新增）、`UserCode/Utils/fs_guard.h`（新增）、`UserCode/Manager/UserDefineManage.c`、`UserCode/Drivers/TFT_LCD/graphics.c`、`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c`、`UserCode/Task/InitTask.c`、`UserCode/os_handles.h`

### 1. 问题

参数保存（SerialCoreTask / InitTask）、图片与字模绘制（GuiTask）、串口文件服务与 OTA 三条路径共用同一组 FATFS 对象：

```c
FATFS fs;   FIL fil;    FRESULT res;    UINT br;    // InitTask.c:40
UINT bw;                                             // UserDefineManage.c:94
```

`os_handles.h` 还把 `fil`/`res`/`br` 声明成 extern 给全工程用。轻则图片花屏，重则参数被写坏（`br` 被另一个任务改成别的值后，`f_read` 的返回值校验失效）。

### 2. 根因

1. **共享的可变全局对象**：`FIL` 是被 `f_open` 重置的句柄，`UINT br/bw` 是调用方提供的接收变量。两个任务并发使用，FATFS 层面不报错，数据层面互相覆盖。
2. **`FF_FS_REENTRANT=1` 不是万能的**：`FATFS/ffconf.h:61` 只保证**单次** `f_*` 调用互斥，保证不了 `open → lseek → read/write → close` 这条多步序列（中间可能被别的任务的 `f_open` 插入）。
3. 只有参数模块有 `Param_Mutex`，图形层与文件服务完全没有互斥。

### 3. 改动

**新增 `UserCode/Utils/fs_guard.c/.h`**：一把 `osMutexRecursive` 的全局互斥量，`FsGuard_Take()/FsGuard_Give()`。递归是刻意的——串口任务持锁处理命令时，内部还会调 `UserParam_LoadAllValues()`（它自己也取锁），非递归会自锁。

**消除全局对象**：

- `InitTask.c` 只保留 `FATFS fs;`（卷对象可以共享），`f_mount` 改用局部 `FRESULT mount_res`；
- `os_handles.h` 删掉 `extern FIL fil / FRESULT res / UINT br`；
- `UserDefineManage.c` 删掉 `UINT bw;`，6 个 `*_NoLock` 函数各自声明 `FIL fil; FRESULT res; UINT br/bw;` 局部变量；
- `graphics.c` 的 `GFX_DrawImage` 与 `gfx_glyph_get` 的 `br` 改为局部。

**把序列包进锁**：

| 位置 | 保护范围 |
|---|---|
| `UserDefineManage.c:193-201` | `Param_Lock/Unlock` 改为转调 `FsGuard_*`，覆盖全部参数文件读写 |
| `graphics.c:69` / `graphics.c:819` / `graphics.c:666` / `graphics.c:942` | `gfx_file_get`（含句柄淘汰）、字模 `f_lseek+f_read`、`GFX_DrawImage` 全程、`GFX_ServiceCacheInvalidate` |
| `SerialCoreTask.c:176/193/209` | `CMD_PARAM_*`、`CMD_FS_*`（`FileService_Handle`）、`CMD_OTA_*`（`Ota_Handle`）分发 |
| `SerialCoreTask.c:48/70` | `bt_cfg_load` / `bt_cfg_save` |

锁序固定 **`FsGuard → Flash_Mutex`**：`FATFS/diskio.c` 每次扇区读写内部会取非递归的 `Flash_Mutex`，所以绝不能反过来先拿 `Flash_Mutex` 再调 `f_*`。

### 4. 验证（上板）

`build/tools/fs_stress.py`：把 `0:/uparam.bin` 当前 248 字节读出来当基准，循环 `CMD_PARAM_SET`（写 248B）+ `CMD_PARAM_GET`（读回比对），每 5 轮再插一次字库文件读取；期间 GUI 一直在首页刷新字体，也就是 **GuiTask 每帧都在 `f_open`/`f_read` 字模文件**，与参数保存真正并发。

| 轮次 | 结果 |
|---|---|
| 100 轮（33.4s） | failures=0，最终文件与基准逐字节相同 |
| 300 轮（101.1s） | failures=0，最终文件与基准逐字节相同，压测后 `CMD_SYS_INFO` 仍正常 |

### 5. 构建

- text **174524**（P0-17 后 174492，+32）/ data 33544 / bss **72544**（-56，全局对象搬到了栈上）。
- `FIL` 约 56 字节，放栈上对 InitTask / SerialCoreTask 的栈余量无影响（`FileService` 早就用局部 `FIL`）。

### 6. 遗留与注意

- **持锁期间会等 LCD DMA**：`GFX_DrawImage` 在锁内刷新（`graphics.c:705`），大图会让参数保存在 GUI 任务后面排队几十毫秒。实测无异常，但不要为了这点延迟把锁拆细。
- **没有超时兜底**：`osWaitForever` 一旦有任务持锁后死掉，其它任务会一直阻塞——由 P0-05（看门狗）兜底。
- **同一条命令写两次参数**的老问题（`Write_Current_Data` + `UserParam_LoadAllValues`）仍在，只是现在都在同一把锁内；等 P0-03（双槽 + CRC）重写时收敛。
- `docs/INDEX.json` 的行号已用新增的 `build/tools/refresh_index.py` 全量重算（302 条），因为本轮多个文件的函数行号整体位移。

---

## P0-03 参数文件无 magic / 版本 / CRC，Save/Reset 原地覆盖

- **对应大纲条目**：docs/ROADMAP.md → P0-03
- **状态**：代码已修复，**已上板验证**（迁移 / 双槽交替 / 单槽损坏回落 / 双槽损坏 / 旧文件兼容）
- **涉及文件**：`UserCode/Manager/UserDefineManage.c`（参数文件读写层整体重写）、docs 若干

### 1. 问题

`0:/uparam.bin` 是 248 字节裸负载：没有 magic、没有版本、没有长度、没有 CRC。三个后果：

1. **写一半掉电 = 参数全毁**。`SaveAllValues` / `ResetToDefault` 都是 `FA_CREATE_ALWAYS` 覆盖写，写头几个字节后掉电，文件长度/内容都不完整，下次启动读到的是半份数据（旧代码读到 `br != 248` 时只补写，不校验内容）。
2. **改参数表结构后旧文件被当作有效数据**。插一项、删一项都会让整份参数错位，而读取端毫无察觉（实测板上文件是 **252 字节 = 63 项**，比现在的 62 项多一项，旧代码靠 `min(size, 248)` 静默截断）。
3. **单份存储没有回退点**。任何一次写坏都没有第二份可用数据。

### 2. 改动

**A/B 双槽 + 16 字节头**（`UserCode/Manager/UserDefineManage.c:206`–`:650`）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | `magic` | `0x58504152`（`XPAR`） |
| 4 | 2 | `layout_version` | `1`；参数表结构变了必须递增 |
| 6 | 2 | `payload_len` | 必须等于 `PARAM_TOTAL_BYTES` |
| 8 | 4 | `seq` | 写入序号，A/B 比较新旧 |
| 12 | 4 | `payload_crc32` | CRC-32/IEEE（`0xEDB88320`）覆盖 248 字节负载 |

槽文件：`0:/uparam.a`、`0:/uparam.b`；旧格式 `0:/uparam.bin` 只作为兼容层。

**写入**（`param_store`，`.c:432`）：永远写「非当前有效槽」，`seq` = 有效槽 +1；`param_write_slot`（`.c:313`）写完 `f_close` 严格判失败，再回读比对 `seq` 和逐字节内容，全过才算成功。

**读取**（`param_load_slot`，`.c:360`）：两槽都校验头 + CRC；都有效取 `seq` 大的（`(int32_t)(seq0-seq1) > 0` 处理回绕）；都无效才回落旧文件（`param_read_legacy`，`.c:390`），旧文件迁移成功后 `f_unlink` 尽力删除。

**兼容层细节**：旧文件先 `Process_Default_Data` 打底再覆盖 `min(size, 248)` 字节，保持「旧文件有几项用几项」；文件比现在长（板上是 252 字节）直接截断。

### 3. 验证（上板）

| # | 场景 | 结果 |
|---|---|---|
| 1 | 板上升级（旧 `uparam.bin` 252 字节）首次启动 | 生成 `uparam.a`，`seq=1`、CRC 通过、负载与旧文件前 248 字节**逐字节相同** |
| 2 | 连续 6 次 `CMD_PARAM_SET` | 每次写对侧槽，`seq` 交替 1→2→3…→7，两个槽始终一份最新一份完整可回落，读回比对 6/6 一致 |
| 3 | 破坏当前有效槽的 16 字节头 | 下一次 `CMD_PARAM_GET` 立即回落另一槽，返回正确数据（`status=0`） |
| 4 | 槽损坏状态下再写一次 | 写回损坏的那个槽、`seq` = 有效槽 +1，CRC 校验通过 |
| 5 | 两个槽都写坏 + 旧文件存在 | 重启后从旧文件迁移恢复，`GET` 返回旧数据 |
| 6 | 两个槽都写坏 + 旧文件不存在 | `CMD_PARAM_GET` 返回错误码（损坏**可见**），不再假装成功 |

第 1 组一开始失败（生成的是默认值），探针查出根因：**板上旧文件是 252 字节**，而最初的兼容层要求 `size <= 248` 才读，于是整份落到默认值分支。改成 `min(size, 248)` 截断后一致——这条修正本身有价值，它证明旧代码一直在静默丢弃多出来的那一项。

### 4. 构建

- text **174992**（+468：CRC32 + 双槽读写 + 回读校验）/ data 33540 / bss **72800**（+256：`s_param_scratch[248]` 回读比对缓冲，持锁内单线程使用）。
- 所有缓冲区仍走 `pvPortMalloc`，不改任务栈需求。

### 5. 遗留与注意

- **`layout_version` 必须跟着参数表结构走**：给 62 项里插/删/调序后要 +1，否则旧负载会被当成有效数据。已写进 AGENTS.md 第 4 条与 `docs/_constraints_system.md` 第 1/5 条。
- **`layout_version` 变了旧负载直接判无效**（不尝试逐项兼容），此时会回落到旧 `uparam.bin` 或默认值，校准数据需要重做——这是刻意的取舍。
- 测试中观察到 `f_unlink("0:/uparam.bin")` 偶尔「复活」（FATFS 目录扇区回写时机 + 复位打断）。双槽设计不依赖它：旧文件只是最后兜底，删不掉也不会盖过有效槽。
- 与 P0-02 的锁配合：所有槽读写都在 `FsGuard` 内，`s_param_scratch` 才有单线程保证。

---

## P0-04 参数加载后不做范围 / NaN 校验

- **对应大纲条目**：docs/ROADMAP.md → P0-04
- **状态**：已修复·已上板验证（20 组非法值全回默认，20 组合法值零误修）
- **日期**：2026-12-01 ~ 12-02
- **改动文件**：`UserCode/Manager/UserDefineManage.c`、`UserCode/Manager/UserDefineManage.h`、`UserCode/Gui/gui_diag.c`

### 1. 问题

`UserParam_LoadAllValues` 把磁盘/串口来的 248 字节原样 `memcpy` 进 `UserParam`，没有任何合法性检查。
参数文件是外部 Flash 上的普通文件（可被上位机 `CMD_PARAM_SET` 整包覆盖，也可能半写），
一个 NaN 或越界值就能让设备进入危险状态：

- `DPS_Voltage_DAC_Coefficient = NaN` → `voltage_to_dac()` 返回 NaN，强转 `uint16_t` 得到随机 DAC 码，输出可能打到满量程；
- `DPS_Voltage_Factor = NaN/0` → 电压/电流读数为 NaN，PID 积分被污染后发散布；
- `DPS_Loop_P = 1e9` → CC 环增益爆掉，DAC 直接饱和；
- `Screen_Brightness = 0` → 黑屏（`InitTask` 里有 1..100 的夹紧，但那只是显示层）；
- `Fan_FullTemperature < Fan_StartTemperature` → 风扇曲线反了。

### 2. 根因

加载路径只做「文件在哪、CRC 对不对」，**不判断值本身是否物理合理**。P0-03 加的头/CRC 只能防写坏，防不了上位机写进来的合法 CRC 非法值。

### 3. 改动

1. **`param_rules[]`（`UserDefineManage.c:497`）**：44 条 `{uint8_t id; float lo; float hi;}`。
   按枚举 id **显式列出**（不是位置初始化），因此插项/调序不会像 `param_desc_table` 那样静默错位，最多是漏校验。
2. **`param_validate()`（`.c:577`）** 三步：
   - 所有 `data_len == 4` 的项先过 `isfinite()`，NaN/±Inf → 整项回默认值；
   - 命中规则的项按 `lo ≤ v ≤ hi` 检查，越界 → 整项回默认值（判定写法 `!(v >= lo) || !(v <= hi)` 顺带挡住 NaN）；
   - 交叉字段：`UserParam.Fan_FullTemperature < UserParam.Fan_StartTemperature` 时两者一起回默认。
   2 字节项统一按 `int16_t` 读：`uint16` 的 40000 读成 int16 是负数，正好被判越界。
3. **修复即落盘**：`UserParam_LoadAllValues_NoLock`（`.c:637`）在 `param_apply_payload` 后调用，
   返回值 > 0 时 `param_pack_current` + `param_store` 写回干净值，避免每次上电重复修复；
   旧格式 `0:/uparam.bin` 迁移前也过同一套校验，写回的是校验后的负载。
4. **`UserParam_GetRepairCount()`（`.c:627`，声明 `.h:188`）** + 诊断页「参数」行显示 `62/248B !N`（`gui_diag.c:118`）。

### 4. 设计取舍：不实现「关键系数为 0 就拒绝进入 APP」

大纲建议关键系数为 0 时拒绝进入对应 APP。实际做法是不拒绝，理由：
DAC 系数规则是 `-100000 … -0.001`，0 天然在量程外，会被同一条规则修成默认值；
**修复之后不存在「系数为 0 仍进入 APP」的路径**，拒绝分支永远不可达，加了也只是死代码。
真正需要防的是「用户不知道参数被改过」，因此把可见性放在诊断页的修复计数上。
（另一层现实原因：工程里没有全局 toast/蜂鸣接口，`set_toast_show` 是 `gui_settings.c` 的 static，
拒绝进入 APP 时没有任何提示手段，用户只会觉得按钮坏了。）

修复策略也刻意不用 clamp：夹到边界仍是错值（DAC 系数夹到 0 等于没输出），
整项回默认至少保证设备能用，而且默认值一定在量程内。

### 5. 验证（上板，2026-12-02）

固件烧 `0x08010000`（`-- Verified OK`），串口 `COM3` 用 `build/tools/p004_sweep.py`：

| 用例 | 结果 |
|---|---|
| 20 组非法值（NaN/Inf/负数/超量程/亮度 0/风扇倒挂）整包注入 | `GET` 回来后 20/20 等于默认值 |
| 20 组合法非默认值注入（12.5 / -100.5 / 50 / 3.3 / 0.5 / 22.0 / 60 / 300 / 64 / 35/70 / 0.02 …） | 20/20 原样保留，无误修 |
| 复位后读回 | 修复值已落盘，仍是默认值（不再触发修复） |
| 基线恢复 | 248 字节与注入前逐字节一致 |

单项用例（`build/tools/p004_test.py`）：`DPS_Voltage_Factor` NaN→12.0、`DPS_Voltage_DAC_Coefficient` 0→-102.09、
`DPS_Loop_P` 1e9→40、`DPS_Loop_I` Inf→30、`DMM_Res_R2K` 0→2000、`Screen_Brightness` 0→100、
`Fan_Start/Fan_Full` 70/60→40/60，重启后全部保持。

构建：FLASH 176636 B / 448 KB（38.50 %），RAM 73576 B（56.13 %），CCMRAM 32 KB。

### 6. 遗留与注意

- `param_rules[]` 是「第五份副本」的弱耦合点：漏一条只是少一条校验，不会错位；但新增参数若量程明确应补规则。
- 规则边界必须围着默认值放宽：窄了会把合法校准值判成非法并**静默**改回默认。
- 校验是静默的，唯一线索是诊断页的 `!N`；`UserParam_GetRepairCount()` 只在 `LoadAllValues` 里更新，GUI 改参数不会刷新它。
- `DPS_Current_Zero_K/B = 0` 是「未校准」的合法值，不能当越界处理（规则里留了 0 在内）。

## P0-05 全工程无 IWDG / WWDG 看门狗

- **对应大纲条目**：docs/ROADMAP.md → P0-05
- **状态**：已修复，Release 构建通过，**已上板验证**（挂起注入 + 4 分钟老化）
- **日期**：2026-12-02
- **新增文件**：`UserCode/Task/WdtTask.c`（311 行）、`UserCode/Task/WdtTask.h`（46 行）
- **改动文件**：`UserCode/Task/InitTask.c:85`（唯一启动点）、`SensorTask.c:60`、`IndevDetectTask.c:45`、`PdTask.c:422`、`AwgTask.c:799`、`SerialCoreTask.c:246`、`DsoCoreTask.c:419`、`DmmCoreTask.c:183`、`DpsCoreTask.c:927` / `:1713`（9 处心跳）
- **文档**：`docs/UserCode/Task/WdtTask.md`（新增）、`docs/ARCHITECTURE.md`（14→15 任务）、`docs/_constraints_system.md` 第 33 条、`AGENTS.md` 组件表、`docs/INDEX.json`（+11 函数，778→789）

### 1. 问题现象

全工程 grep 不到 `IWDG`/`WWDG` 任何寄存器操作。后果是"任务还在、但不干活"这一类故障没有任何自愈手段：
GUI 卡死、PID 死循环、DSO 采集停摆、SerialCoreTask 死锁，都只能等人发现后手动断电。

FreeRTOS 只保证"调度器还在切任务"，不保证"每个任务都在推进"，所以单靠 SysTick 或 `HAL_GetTick()` 做超时也没用。

### 2. 根因

1. 没有使能独立看门狗（IWDG 由 LSI 驱动，一旦启动无法关闭，最适合做最后兜底）。
2. `Core/Inc/stm32f4xx_hal_conf.h` 没有 `HAL_IWDG_MODULE_ENABLED`（CubeMX 生成，改 .ioc 之外的修改会在下次重新生成时丢失），
   所以走 `HAL_IWDG_Init()` 这条路要么编不过、要么改配置被覆盖。

### 3. 改动

- **喂狗条件从"监控任务自己活着"改成"所有应跑任务都在期限内踢过心跳"**：
  `wdt_monitor`（`WdtTask.c:176`，100 ms 周期，栈 256*4 字节，`osPriorityLow`）遍历 9 个心跳源，
  全部满足 `now - s_last_beat_tick[id] <= wdt_deadline_ms[id]` 才写一次 `IWDG->KR = 0xAAAA`。
- **期限表** `wdt_deadline_ms[]`（`WdtTask.c:51`）：Sensor 600、Indev 300、Dps 400、PID 300、Dso 2000、Awg 0、Dmm 800、Pd 2000、Serial 0（0 = 只记录不判定）。
  Dso 给 2000 ms 是因为时基 100 ms/div 时 `refresh_time/2 = 1250 ms`；收紧到 500 ms 会在慢时基下误复位。
- **按 APP 决定要求哪些任务**（`wdt_required`，`WdtTask.c:158`）：Sensor/Indev 永远要求；切 APP 后给 2 s 宽限期；
  `APP_POWER` 要 Dps+PID，`APP_DSO/DMM/PD` 各要自己的任务；`APP_AWG` 不要（`AwgTask` 空闲时阻塞在按键队列 `osWaitForever`）；
  GUI / `LcdFlushTask` / `CalibrateTask` 不参与——界面卡死不该掩盖真正的逻辑死锁，校准是等人操作的。
- **IWDG 定时 1.5 s**：`wdt_hw_start()`（`WdtTask.c:115`）自己开 LSI、等 LSIRDY，然后
  `KR=0x5555` → `PR=4`（÷32 → 1 kHz）→ `RLR=1500` → `KR=0xAAAA` → `KR=0xCCCC` 启动，
  再等 `IWDG_SR` 的 `PVU/RVU` 清零后重写一次并回读校验。
- **失联记录写 `.noinit`**：`g_wdt_hang`{magic, hung_id, tick, feed_count}（`WdtTask.c:48`），复位后 `Wdt_Init` 读出，
  串口打 `WDT: on, last reset=IWDG hang=Sensor`，然后清 magic 避免重复报。
- **调试冻结**：`__HAL_DBGMCU_FREEZE_IWDG()`，断点停下时不被狗咬。

### 4. 上板验证（COM3 + OpenOCD）

| 项目 | 方法 | 结果 |
|---|---|---|
| IWDG 真的起来且参数生效 | OpenOCD `mdw 0x40003000 4` | `KR=0, PR=4, RLR=0x5DC(1500), SR=0` |
| 监控任务在喂 | 读 `s_feed_count`（`0x2000e088`）间隔 3 s | 149 → 181（10.7 次/s，与 100 ms 周期一致） |
| 心跳源在踢 | 读 `s_beat`（`0x2000e004`）间隔 3 s | Sensor 136→162（8.7/s）、Indev 1697→2019（107/s） |
| **任务挂起 → 复位** | 临时探针：`Screen_Sleeptime == 3600` 时 `SensorTask` 在 5 s 后 `for(;;){}` | **6.54 s 时 USB 消失**（5.0 s 挂起 + ~1.5 s IWDG），随后重新枚举，参数 `Screen_Sleeptime` 仍为 3600，恢复后串口正常 |
| 正常老化 | 240 s 内每 5 s 发一次 `CMD_SYS_INFO` | **45 次轮询 0 失败**，无复位（243 s） |
| 无复位循环 | `RCC->CSR` 复位标志、`g_sys_error` 全 0 | 通过 |

探针验证完已删除（`SensorTask.c` 里 `WDT_SENSOR` 心跳后已无临时块），重烧后 4 分钟老化 0 复位。

### 5. 踩坑记录（都是这次上板才发现）

1. **`osThreadNew` 漏了**：第一版只在 `Wdt_Init` 里开狗、忘了建监控任务，没人喂 → 每 ~2.2 s 复位一次（1.5 s 狗 + 0.7 s 启动），
   `g_sys_error` 全 0 排除了 `Error_Handler`，最后靠"`s_beat` 只有 2.9 s 的量"定位。现在 `osThreadNew` 失败时**不开狗**。
2. **`IWDG_SR` 的 `PVU/RVU` 在未启动时恒为 1**：照 RM0090"先等 SR 清零再启动"会死等，且此时写 `PR/RLR` 被硬件忽略（回读仍是默认 `PR=0`/`RLR=0xFFF`）。
   正确顺序是先写好 `PR/RLR` 再 `0xCCCC` 启动，启动后 SR 才清。
3. **`CDC_Transmit_FS` 只登记指针**：最先用栈上 `char msg[64]` 直接发，函数返回后 USB 中断读到已释放内存，**整条 USB 卡死**（设备不再枚举）。
   改成静态 `s_report_buf[96]`。
4. **LTO 会内联掉 static 符号**：`nm` 里找不到 `s_hung_id`/`s_dog_ok`，调试时只能读保留下来的 `s_beat`/`s_feed_count`/`g_wdt_hang`。

### 6. 遗留

- **24 h 老化没做**，只做了 4 分钟（45 次轮询 0 失败）。长时间 LSI 温漂（26~39 kHz → 真实窗口 1.2~1.85 s）需要现场观察。
- 诊断页没有显示看门狗状态（`gui_diag.c` 的 `DIAG_ITEM_NUM = 8` 已把 320x240 纵向空间用满），现场只能看串口 banner 或 `Wdt_GetXxx()`。
- `WDT_IWDG_RELOAD = 1500`（1.5 s）比 ROADMAP 建议的 2 s 短；要更宽松可改 2000（最坏 2.46 s）。
- HardFault 目前由 `Error_Handler_Report`（P0-06）忙等 2 s 后软复位，与 IWDG 1.5 s 会"抢"——两者都能恢复，但复位原因可能记成 IWDG 而不是 HardFault。


## P0-07 InitTask 初始化失败即死循环，无法降级/恢复

- **对应大纲条目**：docs/ROADMAP.md → P0-07
- **状态**：已修复·已上板验证（分级/降级/可恢复重试/按键回 bootloader 四条路径都实测）
- **日期**：2026-12-02
- **改动文件**：`UserCode/Task/InitTask.c`（整体重写，243 → 319 行）、`UserCode/Drivers/Indev_Drivers/Keys.c` / `Keys.h`（新增 `Key_AnyPressed`）、`UserCode/Task/UserTask.h`（`INIT_WARN_*` 宏与 `Init_WarnFlags`）、`UserCode/Gui/gui.h`（`GUI_COL_WARN`）、`UserCode/Gui/gui_home.c`（标题右侧黄色 `!`）

### 1. 问题现象

初始化任意一环失败（外部 Flash 掉线、FATFS 挂载失败、某颗 I2C 器件不响应），`Start_InitTask` 都进同一个死循环：每 2 秒往 USART3 重发一行错误串，界面停在状态页，**永远不恢复**。拔掉 INA226 或 TMP102 这种"不是必须"的器件也会让整机停在初始化页，用户只能断电；而且没有任何进入维护模式（重传字库/固件）的入口。

### 2. 根因

- `Sys_Init` 把七项结果汇总成一个 `pass` 布尔，任何一项失败都返回 false，调用方不区分"致命"和"可降级"。
- 失败循环里没有任何重试逻辑（Flash 接触不良是瞬态故障，重挂一次通常就好）。
- 失败页面没有任何按键处理；而 bootloader 恰好支持"上电按住任意键进 USB 维护模式"，应用却没有把控制权交回去的通道。

### 3. 改动

- **分级**：`Init_Periph_Once()`（LCD/风扇/按键/编码器，只做一次）→ `Init_Storage()`（**致命**：`FLASH_Init` + `f_mount`）→ `Init_Devices()`（**可降级**：INA226/TMP102/MCP4725×2/参数）。
- **致命路径**：`while (!Init_Storage())` 每 2 秒重试；错误页（红底，因为字库就在外部 Flash 里）上每 20 ms 轮询 `Key_AnyPressed()`，按住累计 1.5 秒 → `NVIC_SystemReset()` 交还 bootloader（它检测到按键会停在 USB 维护模式）。**不在应用里格式化**：应用需要 `0:/font` 下 17 个字库文件，而 `Boot_Storage_Provision()` 只补目录和两个文件，格式化后 GUI 再也画不出字。
- **可降级路径**：失败只置 `Init_WarnFlags` 位（`INIT_WARN_INA226/TMP102/MCP4725_DC/MCP4725_OSC/PARAM`），状态页停 2 秒，进系统后主界面标题右侧画黄色 `!`（`gui_home.c:91`）。
- **`f_mount` 失败先 `f_mount(NULL, "0:", 0)` 卸卷**再重试：FATFS 在卷已挂载时再 `f_mount` 直接返回 `FR_OK`，不卸卷的重试是"假成功"。
- **`Key_AnyPressed()`** 直接读 GPIO（不消抖、不入队、不碰 `keys[]`）。初始化期 `InitTask` 是 `Realtime7`，`IndevDetectTask` 的 `Key_Scan` 根本不跑，队列里不会有事件。

### 4. 上板验证（COM3 + OpenOCD 读 RAM，探针已删净）

用临时探针（`P007_PROBE` 0/1/2/3，验证后删除）在各阶段记录 `HAL_GetTick()`，读 `g_p007_t[8]`：

| 场景 | 外部 Flash 阶段 | 状态页停留 | 初始化总时长 | 结果 |
|---|---|---|---|---|
| 正常启动 | 2 ms | 0 | 193 ms | `Init_WarnFlags = 0`，串口 55 字节应答正常 |
| 前两次 `FLASH_Init` 失败 | 4237 ms（2×2 s 重试） | 0 | 4428 ms | **自动恢复**，`Init_WarnFlags = 0`，系统照常进主界面 |
| 强制 INA226 失败 | 2 ms | 2096 ms | 2288 ms | `Init_WarnFlags = 1`（bit0），系统继续运行，主界面出 `!` |
| 永久失败 + 按键按住 | — | — | — | 每次 1.5 s 后 `NVIC_SystemReset`，`.noinit` 计数器 50 s 内 0→1→2→3→4→5 递增，即反复交还 bootloader |

另：正常启动 4 分钟串口轮询（每 2 s 一次 `CMD_SYS_INFO`）无失败，`s_feed_count` 稳定增长，无复位。构建：FLASH 177680 B（38.73%）、RAM 73784 B（56.29%）。

### 5. 取舍与遗留

- 不做"参数非法就拒绝进入对应 APP"：P0-04 的校验会把越界/NaN 一并修回默认值，不存在"系数为 0 还能进 APP"的路径，那个分支不可达。
- 错误页只在"按住按键"时才复位；没有自动复位（避免现场误以为设备坏了又在重启）。
- `Init_WarnFlags` 置位后没有清除点，要保持到复位；其它 APP 页面暂时不显示 `!`，也看不到具体是哪一项降级——诊断页尚未展开这 5 位。
- 真实拔线（INA226 / TMP102 / 外部 Flash 接触不良）没有物理操作条件，用探针在代码里等价注入；按键按住同样是探针注入（`|| 1`），按下 1.5 s 的判定逻辑本身是真跑过的。

---

## HOTFIX-01 bootloader「配置文件」自检永远失败 + GUI 无文字/图片

- **日期**：2026-12-02
- **分支 / 提交**：fix/roadmap（本次提交）
- **触发**：用户现场反馈 m02584 ——"每次启动 bootloader 都显示「应用配置」不通过；进主程序后文字、图片都不显示，但没死机"。原 P0 路线图暂停，先修现场。

### 1. 现象

| 现象 | 细节 |
|---|---|
| 开机慢 | bootloader 自检表里「配置文件」红字失败 → 8 秒倒计时后才跳应用（正常应直接跳） |
| GUI 空白 | 应用能进、页面能切、串口协议正常，但所有汉字、数字、图标、波形缩略图都画不出来 |

### 2. 根因（两个独立问题叠在一起）

**A. 设备里烧的 bootloader 是旧版本，要求 `0:/uparam.ck`**

用 `openocd -c 'dump_image ... 0x08000000 0xC000'` 把在跑的 bootloader 读出来（`build/tools/dump/boot.bin`，49152 B），`strings` 里有 `0:/uparam.ck`、`0:/uparam.bak`、`0:/uparam.bkc` 三个字符串；而仓库源码/构建产物（`build/Release/Bootloader/XM_Power_Kit_Boot.hex` → bin 44020 B）只有 `0:/uparam.bin`。旧版对参数文件有 CRC 旁文件校验，P0-03 之后应用只写 `0:/uparam.a` / `0:/uparam.b` 并把裸 `0:/uparam.bin` 删掉，所以这项**每次必然失败**。

**B. `0:/font` 与 `0:/images` 下的资源被清空**

用 `build/tools/pmtool.py` 逐个探测：`0:/font/bootloader/boot.bin` 在（`42 46 4e 54` = "BFNT"）、`0:/uparam.a` / `0:/uparam.b` 在，但 `0:/font/yahei16x16.bin`、`0:/font/ui_text.bin`、`0:/font/ui_title.bin`、`0:/images/wave1_212x57.bin` 全部读不到 → 卷被重新格式化过。触发点是 `Boot_Fs_Mount()` 失败即无条件 `Boot_Fs_Format()`（`Bootloader/boot_main.c:258-266`），而 `Boot_Storage_Provision()`（`Bootloader/boot_storage.c:43`）只补 4 个目录 + `boot.bin` + `uparam.bin`，应用要的 21 个字库与 29 张图片一个都不补。字模/位图读不到，GUI 就什么都不画——所以"没死机但没字"。

### 3. 改动

1. **应用侧加 bootloader 兼容镜像**（`UserCode/Manager/UserDefineManage.c`）
   - 新增 `param_write_mirror()`（`:363`）：把裸 248 字节负载写成 `0:/uparam.bin`，无头无 CRC，失败不影响双槽结果。
   - 新增 `param_mirror_sync()`（`:380`）：启动时**按内容**（不是只看 fsize）核对镜像，不一致就重写——bootloader 可能刚用编译期默认值创建过它。
   - `param_store()`（`:478`）：槽写成功后同步镜像，保证每次参数落盘 bootloader 都能读到最新值。
   - 迁移分支不再 `f_unlink("0:/uparam.bin")`：它现在是有意保留的 bootloader 读取源。
2. **重烧仓库版 bootloader**：先 `dump_image` 备份旧镜像（`build/tools/dump/boot.bin`）与 OTA 状态区（`build/tools/dump/state.bin`，`0x0800C000` 16 KB），再 `program boot_repo.bin 0x08000000 verify`。
3. **资源回灌**：新脚本 `build/tools/upload_assets.py`（build/ 下，不入库）按 `font.c` / `ui_fonts.c` / `images.c` 里的路径清单，把 `图片与字体/` 下的同名 bin 用 `CMD_FS_WRITE(0x22)` 分块（`FS_CHUNK_MAX = 432` B）上传并**逐文件全量回读比对**：50 个文件、674656 字节、约 150 s（≈4.7 KB/s）。

### 4. 上板验证（COM3 + OpenOCD）

| 检查 | 修复前 | 修复后 |
|---|---|---|
| 复位到应用应答 `CMD_SYS_INFO` 的时间 | 9.39 s（8 s 倒计时 + 启动） | **0.78 s**（自检全绿直跳） |
| `0:/uparam.bin` | 不存在 | 存在，前 16 B = `00 00 00 00 00 00 40 41 14 2e cc c2 33 83 7e 45`（12.0 / −102.09 / 4072.2） |
| 资源文件 | 0:/font、0:/images 下应用资源全缺 | 50/50 上传成功、回读逐字节一致（`0:/font/ui_text.bin` 64000 B、`0:/images/wave14_212x57.bin` 24168 B 等） |
| 镜像自愈 | — | 删掉 `0:/uparam.bin` 后重启：bootloader 用默认值重建 → 应用启动后 `param_mirror_sync` 按内容改写成双槽真实值（注入 11.5 后实测镜像 = 11.5） |
| 参数链路 | — | `CMD_PARAM_SET` 写 `DPS_Voltage_Factor` 11.5 → 镜像同步 11.5、其他槽保持 12.0；再改回 12.0 正常 |

构建：FLASH 177816 B（38.76%）、RAM 73784 B（56.29%）。

### 5. 取舍与遗留

- **没有改 bootloader 源码**：本次只把仓库已有版本烧回去。根因 A 本质是"设备上的 bootloader 与仓库源码不是同一份"，重烧即可；仓库版本只 `f_stat("0:/uparam.bin")`，配合应用镜像就能通过。
- **自动格式化仍在**（P0-08 未做）：`Boot_Fs_Mount()` 失败仍会无条件格式化整卷，格式化会再次清空这 674 KB 资源且设备自身无法恢复（必须靠上位机重新上传）。建议 P0-08 改成"只在卷签名无效时才格式化 / 需要按键确认"，并把"应用字库缺失"纳入 bootloader 自检项。
- 上传速度受协议限制（432 B/帧、逐帧应答，≈4.7 KB/s），全量回灌约 2.5 分钟；恢复出厂时建议先用 `V7上位机` 的批量文件功能。
- 设备上现在的 bootloader 版本与仓库一致，但**其它机器若还烧着旧版 bootloader，会出现同样的"配置文件永远失败"**——发布时务必成对升级 bootloader 与应用（版本串 `STM32F407VE.261120.Rel.0015`）。

## P0-08 bootloader 在任何挂载失败时自动格式化

- **对应大纲条目**：docs/ROADMAP.md → P0-08
- **状态**：代码已修复，正常路径/故障注入两组均上板验证
- **日期**：2026-12-02
- **分支 / 提交**：fix/roadmap（本次提交）
- **改动文件**：`Bootloader/Inc/boot.h`、`Bootloader/boot_fs.c`、`Bootloader/boot_main.c`、`Bootloader/boot_ui.c`、`Bootloader/boot_font.bin`

### 1. 问题现象

`boot_main.c` 原第 6 段只拿一个 bool：

```c
bool fs_ok = flash_ok && Boot_Fs_Mount();
...
if (!fs_ok && flash_ok) { Boot_Fs_Format(); }
```

于是**任何**挂载失败都会格式化整卷——SPI 接触不良、上电瞬间读错、`FR_DISK_ERR`、`FR_NOT_READY` 全都算。格式化会清掉 `0:/font` 下 21 个应用字库、`0:/images` 下 29 张图片与 `0:/ota` 里的固件包，设备自身无法恢复（`Boot_Storage_Provision()` 只补 4 个目录 + `boot.bin` + `uparam.bin`）。HOTFIX-01 的现场事故（GUI 无字无图）就是这个分支造成的。

### 2. 根因

`Boot_Fs_Mount()` 把 `FRESULT` 压成 `bool`，调用方拿不到"失败原因"，无法区分两种完全不同的情况：

- `FR_NO_FILESYSTEM`：卷里真的没有文件系统（新片 / 整片擦除过）→ 格式化是合理的自愈；
- 其余（`FR_DISK_ERR` / `FR_NOT_READY` / `FR_TIMEOUT` …）→ 介质读不出来，格式化只会把数据毁掉。

### 3. 改动

1. **`Inc/boot.h`**：新增三档结果枚举
   ```c
   typedef enum { BOOT_FS_RESULT_OK = 0, BOOT_FS_RESULT_NO_FILESYSTEM, BOOT_FS_RESULT_IO_ERROR } boot_fs_result_e;
   boot_fs_result_e Boot_Fs_MountEx(void);
   ```
   枚举定义在 `boot.h` 里，所以 bootloader 其它模块不必包含 `ff.h`。另加 `BOOT_FS_FAULT` 排障宏（默认 0；1=强制 I/O 错误、2=强制无文件系统）与两条新文案的外部声明。
2. **`boot_fs.c`**：新增 `Boot_Fs_MountEx()`（`:165`）：`f_mount` 后用 `f_opendir("0:/")` 二次确认根目录可读；任一失败先 `f_mount(NULL, "0:", 0)` **卸卷**再返回分类结果——不卸卷时下一次 `f_mount` 会对着半挂载的卷对象假成功。`Boot_Fs_Mount()`（`:186`）降级成一行薄包装。
3. **`boot_main.c`**：第 6 段整体重写（`:244-328`）
   - `IO_ERROR`：先重试 3 次（每次间隔 20 ms，覆盖上电瞬态），仍失败 → `Ui_Show()` + 错误页「外部 Flash 读取失败 / 按住任意键 3 秒强制格式化」，每 20 ms 采样 `Boot_Key_Pressed()`，按住累计满 3000 ms 才调 `Boot_Fs_Format()`；格式化失败 → 「格式化失败」+ `Stay_Forever()` 交给 ST-Link/上位机。
   - `NO_FILESYSTEM`：保持原来的"现场格式化"自愈路径（`did_format` 照旧传给自检）。
   - `BOOT_FORCE_FORMAT=1` 的一次性工具固件行为不变。
4. **`boot_ui.c`**：新增 `Boot_Txt_FsBroken`（`:74`）、`Boot_Txt_FsHold`（`:75`）。
5. **`boot_font.bin`**：重跑 `python Bootloader/tools/gen_boot_font.py`，字形 219 → 235、7256 → 7896 B（新文案的汉字进去了）。改 bootloader 文案后**必须**重跑这个脚本，否则新字显示成方块/空白。

### 4. 上板验证（COM3 + OpenOCD）

构建：正式 bootloader FLASH 44844 B / RAM 39848 B（48 KB 上限，余 4308 B）；两个排障固件 44676 / 44552 B。

| 场景 | 做法 | 结果 |
|---|---|---|
| 正常路径 | 正式固件 | 复位到应用应答 `CMD_SYS_INFO` **0.79 s**（修复前 0.78 s）；三处资源/参数快照逐字节不变 |
| 模拟 `FR_DISK_ERR`（`BOOT_FS_FAULT=1`） | 烧排障固件 | bootloader 停在错误页：COM3 不枚举（应用始终没启动）、`mdw g_boot_stage` = 5、halt 时 PC 落在 `HAL_Delay`（即 20 ms 轮询循环）。重烧正式固件后 `0:/font/ui_text.bin@4096`、`0:/images/pd.bin@0`、`0:/uparam.a` 头 16 B 与测试前**逐字节相同 → 没有格式化** |
| 模拟 `FR_NO_FILESYSTEM`（`BOOT_FS_FAULT=2`） | 烧排障固件 | 确实格式化：12 s 后应用应答（含 8 s 自检倒计时），`0:/images/pd.bin`、`0:/font/ui_text.bin` 已读不到；`0:/uparam.bin`（248 B）与 `0:/font/bootloader/boot.bin`（BFNT）被 provision 重建，应用启动后自动补出 `0:/uparam.a`（seq=1） |
| 恢复现场 | `upload_assets.py` 回灌 + 重烧正式 bootloader | 50/50 文件上传并回读一致；boot 0.69 s；`pd.bin`/`ui_text.bin` 与故障注入前的快照逐字节一致 |

未实测项：「按住任意键 3 秒强制格式化」这条人工通道没做电气实测——台架上无法无人值守地按住按键。逻辑是每 20 ms 采样一次、松开立刻清零 `held_ms`，误触不会累积；代码审查已确认。

### 5. 取舍与遗留

- **没有做"格式化前把 /ota 固件包读进 RAM"**：`FW.BIN` 最大 448 KB，bootloader 只有 128 KB SRAM 且还要给 USB 与协议缓冲，搬不动。改成人工按键确认，风险更小。
- **没有把"应用字库缺失"加进 bootloader 自检**：bootloader 只保证 `boot.bin` 与 `uparam.bin`，21 个字库 / 29 张图仍靠上位机回灌。若将来要真正"自恢复"，需要把资源打进内部 Flash（余量不够）或从 U 盘/上位机拉取。
- 正式固件必须保持 `BOOT_FS_FAULT=0`；排障固件只用于验证，不要留在设备上。
- 文档已同步：`docs/Bootloader/boot_fs.md`（三档接口、函数表、约束）、`docs/Bootloader/boot_main.md`（第 6 段与行号、Flash 预算、约束）、`docs/_constraints_bootloader.md`（新增 2 条、改写 1 条）、`docs/INDEX.json`。

## P0-10 手动回滚不校验 PREV.BIN（应用侧）

- **对应大纲条目**：docs/ROADMAP.md → P0-10
- **状态**：已修复·已上板验证（坏快照被拒，状态码 7）
- **日期**：2026-12-02
- **改动文件**：`UserCode/Task/APP/SerialCoreTask/OtaService.c`

### 1. 问题

`OTA_ROLLBACK`(0x35) 只 `f_stat` 一下 `PREV.BIN` 就写 `REQ.BIN(op=2)` 并重启，不校验快照本身是否完整。若 `PREV.BIN` 是上次 `snapshot_current` 中途掉电留下的半截文件，设备会重启进 bootloader、`Boot_Pkg_Load` 判 CRC 失败、停在 `BOOT_Txt_RollbackFail` 暗屏页——应用和回滚都没了，只能进维护模式重烧。

### 2. 根因

回滚决策在应用侧就完成了（写 REQ 并复位），但唯一的完整性检查在 bootloader 的 `Boot_Pkg_Load` 里，**检查失败发生在重启之后**，此时已经没有退路。

### 3. 改动

| 位置 | 改动 |
|---|---|
| `OtaService.c:461` | 新增 `static bool verify_pkg_crc(const char *path, const ota_head_t *head)`：读 80 B 包头、复算前 48 B 的 `head_crc`、再按 512 B 分块流式重算 `image_size` 字节的镜像 CRC（`s_crc` 复用同一张半字节表） |
| `OtaService.c:499` | `ota_rollback()`：`PREV.BIN` 存在 → `verify_pkg_crc` → 通过才 `write_req(OTA_OP_ROLLBACK)`；文件不存在回 `ST_E_NOTFOUND`，CRC 不符回 `ST_E_CRC`(7)，**两种失败都不置 `s_reboot`** |
| `OtaService.c:135` | 顺带补 `static bool close_strict(FIL *file)`：`f_close` 失败时删掉刚写的文件并返回 false，`ota_begin`/`ota_commit` 改用它（P0-09 的遗留项） |

### 4. 上板验证（COM3）

| 场景 | 做法 | 结果 |
|---|---|---|
| 坏快照 | 用 `pmtool.py write` 把 `0:/ota/PREV.BIN` 偏移 100 的字节改成 `ff` | 发 `CMD_OTA_ROLLBACK` → 应答 `status = 7`（`ST_E_CRC`），**设备不重启**（USB 不掉、`CMD_SYS_INFO` 立即可用） |

未测项：「合法 PREV + 手动回滚」的完整链路没单独跑一遍——测试结束时设备上的 `PREV.BIN` 已被删掉（见 P0-12 的"无恢复源"用例）。该链路与 P0-12 的自动恢复共用 bootloader 的 `program()`，而自动恢复路径已在 P0-12 实测通过。

### 5. 取舍

- 校验放在**写 REQ 之前**而不是 bootloader 里：这样失败还能回话给上位机（`ST_E_CRC`），而不是让设备重启后停在暗屏。
- 流式校验按 512 B 分块读，不额外占 RAM（复用 `s_buf[OTA_CHUNK]` 之外的局部缓冲）。

## P0-11 OTA 状态记录「整扇区擦写」（单条记录，掉电即丢）

- **对应大纲条目**：docs/ROADMAP.md → P0-11
- **状态**：已修复·已上板验证（日志递增 + 300 条压测 + 正常启动）
- **日期**：2026-12-02
- **改动文件**：`Bootloader/Inc/boot.h`、`Bootloader/boot_state.c`、`Bootloader/boot_ota.c`、`Bootloader/boot_app.c`、`UserCode/Task/APP/SerialCoreTask/OtaService.c`

### 1. 问题

`Boot_State_Save` 每次都 `Boot_IntFlash_EraseSector(3)` 擦掉 16 KB 再写一条 56 B 记录。擦除窗口约 26 ms，**期间掉电就整条记录丢失**，下次 `Boot_State_Load` 回落成 `IDLE + fail_count=0`：升级状态机被重置（新固件不再要求 BOOTOK 确认、坏固件也不会累计失败次数触发自动回滚）。

### 2. 根因

状态区只有一个 16 KB 扇区，而 STM32F4 的擦除粒度就是整扇区，**做不了真正的 A/B 双记录**（两个副本在同一扇区，擦除会一起没）。

### 3. 改动（扇区内追加日志）

| 位置 | 改动 |
|---|---|
| `Inc/boot.h:66-67` | `BOOT_STATE_SLOT_BYTES = 64`、`BOOT_STATE_SLOT_COUNT = 256`（256×64 = 16 KB 正好占满扇区） |
| `boot_state.c:83` | `state_scan()`：线性扫 256 槽，跳过空白与 magic/CRC 不合法者，取 `serial` 最大的一条；同时返回第一个空白槽下标与最大 `serial`。**只读** |
| `boot_state.c:148` | `Boot_State_Save()`：先 `state_scan` 找下一个空白槽；`serial <= max` 时强制 `max+1`（调用方不必维护单调性）；重算 CRC；**只有 256 槽全满才 `Boot_IntFlash_EraseSector(3)`** 并回到槽 0；写完 16 个字后**回读 `state_scan` 校验 magic/serial/crc** |
| `boot_state.c:125` | 新增 `Boot_State_Peek()`：只读扫描，不回落、不写 Flash（给 `Boot_App_Valid` 每次启动用） |
| `boot_state.c:134` | `Boot_State_Load()` 改为扫描取最新；找不到才回落默认记录并回写 |

### 4. 上板验证

| 场景 | 做法 | 结果 |
|---|---|---|
| 日志递增 | 擦状态区后多次 OTA 提交/重启 | 槽 0 serial 1（默认记录）→ 槽 1 serial 2（WAIT_BOOTOK）→ 槽 2 serial 3（BOOTOK 确认）→ 槽 3 serial 4（自动恢复后），**一条都没被擦掉** |
| 槽满擦除 | 临时宏 `BOOT_STATE_STRESS` 每次启动连写 300 条（验证后已删） | 256 条写满后擦 sector 3，从槽 0 继续：槽 0 = serial `0x101`(257)、`fail_count=0xfc`、**`app_crc` 保留**；应用正常启动，0.69 s 应答 |
| 正常启动 | 正式固件 | 0.68 s 进应用；状态记录仍在槽 3（serial 4） |

### 5. 取舍

- **不做真正的双备份**：单扇区物理上做不到；追加日志把「一次保存的坏窗口」从 26 ms 的整扇区擦除缩到 64 B 的写入，且坏一条只丢这一条。
- **擦除只在槽满时发生**，一次擦除会丢掉全部历史（当前只有 `fail_count` 在用，影响可接受）；没有做「压实/整理」，避免额外复杂度。
- bootloader 体积：45 184 / 49 152 B（91.93%），比 P0-08 的 44 844 B 增 340 B。

## P0-12 应用镜像无完整性校验（只看向量表）

- **对应大纲条目**：docs/ROADMAP.md → P0-12
- **状态**：已修复·已上板验证（坏镜像被挡；有 PREV 时自动恢复）
- **日期**：2026-12-02
- **改动文件**：`Bootloader/Inc/boot.h`、`Bootloader/boot_app.c`、`Bootloader/boot_ota.c`、`Bootloader/boot_state.c`、`UserCode/Task/APP/SerialCoreTask/OtaService.c`

### 1. 问题

`Boot_App_Valid()` 只看向量表（SP 在 SRAM、PC 在应用区且 Thumb）。部分擦写、位翻转、升级中途掉电都可能留下一个**向量表合法但内容已坏**的镜像，bootloader 照样跳进去 → 应用 HardFault/跑飞，且不会触发任何恢复。

### 2. 改动

| 位置 | 改动 |
|---|---|
| `Inc/boot.h:69-80` | `boot_record_t` 从 56 B 扩到 **64 B**：新增 `app_crc`（应用镜像 CRC32，0 表示未知）、`app_size`（镜像字节数）；CRC 覆盖 `offsetof(crc)` 之前的 60 B |
| `boot_ota.c:94` | `program()` 在 `Boot_State_Save` 前写 `rec->app_crc = pkg.want_crc`、`rec->app_size = pkg.image_size` —— 这两个值来自 `Boot_Pkg_Load` 的包头并对整包**回读校验过** |
| `boot_app.c:22` | `Boot_App_Valid()` 向量表通过后 `Boot_State_Peek()` 取指纹，若 `app_crc` 非 0/`0xFFFFFFFF` 且 `app_size` 在 `1024..BOOT_APP_SIZE`，按 1024 B 分块 `Boot_Crc32_Update` 重算比对；不符返回 false |
| `OtaService.c:33-45` | 应用侧 `ota_record_t` 同步为 64 B（同序加 `app_crc/app_size`），`OTA_REC_SLOT_BYTES/COUNT` 对齐 |
| `OtaService.c:96` | `read_record()` 改为**扫 256 槽取 `serial` 最大者**（P0-11 的日志格式），扫不到才退回「只认槽 0 的 magic」以兼容旧 bootloader |

### 3. 上板验证

| 场景 | 做法 | 结果 |
|---|---|---|
| 坏镜像 + 有恢复源 | `mkbad.py` 把应用镜像 offset 0x8000 的 `0x70` 翻成 `0x2A` 烧进 `0x08010000` | bootloader 判 CRC 不符 → 从 `PREV.BIN` 重刷 → `mdw 0x08018000` 恢复成 `0x4629bd70`，槽 3 = serial 4、`app_crc = d76ba78e`，应用正常启动 |
| 坏镜像 + 无恢复源 | 先 `del 0:/ota/PREV.BIN`，再烧同一个坏镜像 | 应用**始终没启动**：串口收到的是 bootloader 自己的应答（版本串 `XM Power Kit Bootloader`，43 B），证明坏了就不跳 |
| 正常镜像 | 重烧正式应用 | 0.69 s 应答 `CMD_SYS_INFO`，版本串正确，状态记录 serial 4 有效 |

### 4. 取舍与遗留

- **CRC 校验依赖状态记录**：用 ST-Link 直接烧应用不会更新 `app_crc`，新镜像会被判无效。开发流程改为「烧应用 + `flash erase_address 0x0800C000 0x4000` 擦状态区」，已写进 `docs/_constraints_bootloader.md`。
- **`program()` 若在 `Boot_State_Save` 失败返回 false**：内部 Flash 已是新镜像、记录还是旧的 → 下次启动判定无效。此时可用 PREV 恢复或擦状态区兜底（已写进 `boot_ota.md` 待确认）。
- **三项一起提交**：P0-10/11/12 共用 `boot_record_t`（56→64 B）与状态区布局，拆开提交会出现「编译过但结构不匹配」的中间态，因此合成一个提交（commit 消息逐项列出）。
- 文档已同步：`docs/Bootloader/boot_state.md`（全量重写：日志布局/函数表/约束）、`boot_app.md`（CRC 校验）、`boot_ota.md`（`app_crc` 写入）、`boot_h.md`（结构体/API 索引）、`_OVERVIEW.md`、`docs/UserCode/Task/OtaService.md`（日志扫描/回滚校验/行号）、`docs/_constraints_bootloader.md`（+3 条）、`docs/_constraints_serial.md`（+2 条）、`docs/INDEX.json`（800 函数、约束 437 条）。

## 补记：P0-09 / P0-13 的实机覆盖情况（2026-12-02）

P0-09 与 P0-13 早先标记为「未上板」。随着 P0-10 / P0-11 / P0-12 的实机 OTA 链路跑通（commit `25563be`），这两项的实际覆盖情况更新如下：

- **P0-09（`f_close` 返回值）**：`ota_commit` 现在走 `close_strict()`（`OtaService.c:427`），`write_req`（:218）、`snapshot_current`（:259）、`write_bootok`（:194）也都改成严格检查。**正路径**已随两次完整 OTA（178 056 B，`COMMIT status 0`）在实机验证；**失败注入未做**（没有可靠手段让 FatFs 的 `f_close` 单独失败），负路径仍靠代码审查。
- **P0-13（bootloader 应答缓冲 513 B）**：守卫断言的是「`data_len + 1 ≤ 512`」，而协议里所有 FS 命令的单帧数据上限是 432 B（`FS_CHUNK_MAX`）、`SYS_INFO` 43 B，**正常命令构造不出 512 B 应答**，因此这条分支在实机上不可达，无法做黑盒验证；本次 OTA 全流程与维护模式 `SYS_INFO` 应答已验证正常路径无回归。
- 以上两点的结论：**代码已修、正路径已实机覆盖、负路径为防御性代码不可注入**。

## HOTFIX-02 短路时 LM5176 打嗝限流导致 SCP 有时不触发

- **对应大纲条目**：非 ROADMAP 条目（复刻者反馈；与 P1-30 的 SCP 绝对门限问题相关）
- **状态**：代码已修复，Release 构建通过，**未上板验证**
- **日期**：2026-12-19
- **改动文件**：`UserCode/Task/APP/DpsSafety.c`、`UserCode/Task/APP/DpsSafety.h`、`UserCode/Task/APP/DpsCoreTask.c`

### 1. 问题现象

设定 5V/2A，输出短路时设备有概率不进入 SCP：屏幕停在约 0.03V / 0.47A，输出保持开启；
此时电源芯片 LM5176 已进入打嗝保护，但 DPS 侧没有任何故障提示与继电器切断。

### 2. 根因

原 SCP 判据是 `cc_mode && voltage < 0.9V` 持续 300ms（`DpsSafety.c`），其中 `cc_mode` 来自 PID 的 `PowerMode`：

- PID 只在 `Current_PID >= Target_Current + 0.05A`（2A 设定 → 2.05A）时进入 CC；
- LM5176 打嗝限流时平均电流只有约 0.47A，**永远到不了 CC 进入阈值**，PID 一直是 CV 模式，SCP 条件恒假；
- 即使短路瞬间电流冲高进入过 CC，打嗝的断电间隙会让电流低于 1.95A，连续 100ms 后 PID 按 `CC_EXIT_DELAY_THRESHOLD` 退出 CC，SCP 的 300ms 连续计时也随之被清零。
  是否触发取决于短路瞬间的电流尖峰是否足以让 CC 保持 300ms，所以表现为"有概率"。
- OCP 也兜不住：阈值为 `2A + max(0.3A, 10%)` = 2.3A，打嗝后的平均电流远低于它。

### 3. 修复

- `DpsSafety_Update()` 去掉 `cc_mode` 参数（`DpsCoreTask.c:1719` 调用同步修改），SCP 不再依赖 PID 模式。
- SCP 判据改为：`target_voltage > 0.9V && voltage < 0.9V` 连续 300ms（仍受 800ms 开输出静默期约束）。
  目标电压被 `MIN_OUTPUT_VOLTAGE = 1.0V` 钳在门限以上，正常输出不会长期低于 0.9V；加 `target_voltage > 0.9V` 守卫，未来若放宽最低电压档位只会关闭 SCP 而不会误触发。
- 新判据只看电压塌陷，短路时不论硬件限流把电流压到多少（包括 LM5176 打嗝、限流点低于目标电流）都能在约 1.1s 内（800ms 静默 + 300ms 防抖）切断输出。
- 同步更新 `docs/UserCode/Task/DpsSafety.md`、`docs/UserCode/Task/DpsCoreTask.md`、`docs/_constraints_dps.md`。

### 4. 构建验证

| 项目 | 结果 |
|---|---|
| Release 构建（应用 + bootloader） | 通过 |
| 应用尺寸 | FLASH 178072 B（38.82%）、RAM 73784 B（56.29%） |

### 5. 上板验证清单（待执行）

1. 5V/2A 输出反复短路（含带载突然短路、开机即短路）≥10 次，每次都应在约 1.1s 内显示 SCP 并断输出，不再停在 0.03V/0.47A。
2. 不同设定（1V/0.1A、12V/1A、36V/2A）短路均能触发 SCP；硬件限流/打嗝电流低于设定电流时同样有效。
3. 正常空载/带载启动、大容性负载充电、1.0V 低压档不误触发 SCP。
4. 校准扫描（`SetScanMode(true)` 期间 SCP 关闭）与 OVP/OCP 回归：OVP 30ms、OCP 100ms 仍有效。

### 6. 取舍与遗留

- **未重新加入"处于 CC/限流"信号**：该信号在硬件打嗝场景下不可靠；电压门槛 + 目标电压守卫 + 静默期已能区分正常输出与短路。
- 800ms 静默期沿用原值，未实测超大容性负载充电是否会逼近 300ms 防抖导致误判；如有需要可单独评估延长静默或按电流限流状态放宽。
- 阈值 0.9V 为绝对门限；改为相对门限（如目标的一定比例）属于 P1-30 的后续设计决定，本次未改动。
