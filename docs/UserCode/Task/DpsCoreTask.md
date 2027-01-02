# DpsCoreTask（APP/DpsCoreTask.c / UserTask.h 中的 DPS 声明）

> 组件文档 | 代码行数：2412 | 最后核对：2027-01-02（工作区，基线 `0351e75`；原远程操作已在 COM3 USB + COM9 蓝牙实机验证，本轮新增的目标显示同步与 0.5s 实时下发尚未上板复验）

## 一、总作用

它是数控电源 APP 的任务主体：一个 10ms 周期的 `DpsCoreTask` 负责页面/按键/UI 刷新、输出开关、能量与运行时间，并**挂起/恢复**另一个 1ms 周期的 `PIDTask`。
`PIDTask` 是唯一的闭环执行者——先调 [DpsSafety](DpsSafety.md) 判保护，再调 [PID](../Algorithm/PID.md) 算 DAC，最后在 `IIC3_MutexHandle` 保护下写 MCP4725。
ADC 中断（TIM8 TRGO → DMA 环形 128 半字）把原始采样换算成 `Voltage/Voltage_PID/Current/Current_PID/Power/energy` 全局量，同时把 38ms 一点喂给 [DpsGraph](DpsGraph.md) 的趋势缓冲。
本文件只被 PageSelectTask 通过 `Suspend_DpsCoreTask`/`Resume_DpsCoreTask` 启停（`PageSelectTask.c:75/89`），CPU 侧的线程句柄在 `Core/Src/freertos.c:352/358` 创建。
2027-01-02 起增加上位机远程操作：`Dps_Remote_Service` 在 DPS 主任务循环顶部执行 `DPS_Remote_*` 投递的远程请求；串口任务只提交/等待结果，绝不在串口上下文中直接写目标、开关输出或清故障。

## 二、对外接口

### 2.1 跨文件可见的全局变量（AI 改参数时最容易踩到）

| 符号 | 类型 | 定义位置 | 谁写 / 谁读 |
|---|---|---|---|
| `IsPowerOn` | `volatile bool` | `DpsCoreTask.c:186` | 写：`Dps_TurnOutputOn/Off`、`dps_main_page_handler`（切 APP）、`dps_graph_handler`；**校准** `DPS_Calibrate.c:346/358/389/526/661` 也直接改写。读：PIDTask 主循环门控、ADC 回调（能量累计、电流零点补偿）、多处 UI |
| `PowerMode` | `volatile bool` | `DpsCoreTask.c:169`（声明在 `UserTask.h:140`） | **唯一写者是 PID.c**（`PID.c:73/148/165/179`）；本文件只读它画 CV/CC 按钮与曲线页状态栏。`false`=CV，`true`=CC |
| `Voltage` / `Voltage_PID` | `volatile float` | `DpsCoreTask.c:208-209` | 写：ADC 回调（α=0.02 / α=0.2 两套 IIR）。读：UI、DpsGraph 采样、`DpsSafety_Update`/`PID_Calculate` 用 `_PID` 版 |
| `Current` / `Current_PID` | `volatile float` | `DpsCoreTask.c:210-211` | 同上；`Current` 另有"<0.01A 归零"处理，`Current_PID` **不归零** |
| `Power` | `volatile float` | `DpsCoreTask.c:212` | ADC 回调里 `Voltage * Current` |
| `energy` | `volatile double` | `DpsCoreTask.c:213` | ADC 回调累加（Wh）；任务侧**只能**经 `DPS_GetEnergy()` 读 |
| `energy_dt_hour` | `double` | `DpsCoreTask.c:219` | `DPS_UpdateEnergyPeriod` 按 TIM8 实际 PSC/ARR 刷新 |
| `running_time` | `uint32_t` | `DpsCoreTask.c:236` | 主界面刷新每秒 +1（仅 `IsPowerOn`） |
| `Flush_OutputData` | `bool` | `DpsCoreTask.c:185` | 快速设置页遮挡主界面数值时置 `false`，返回后置 `true` |
| `dps_adc_raw_buf[128]` | `volatile uint16_t` | `DpsCoreTask.c:201` | DMA 环形缓冲；偶数列=电压（ADC 通道 9/PB0），奇数列=电流（通道 8/PB1） |
| `InputMsg`/`TempMsg`/`VoltageMsg`/…/`set1..set5` | `char[]` | `DpsCoreTask.c:172-183` | 显示格式化缓存，只在本文件用 |
| `DPS_Keymsg` | `KeyEventMsg_t` | `DpsCoreTask.c:242` | 从 `KeyEventQueueHandle` 取出的按键事件 |
| `current_page` / `previous_page` | 枚举（文件内类型） | `DpsCoreTask.c:166-167` | 页面状态机游标 |

> 注意：`current_page`/`previous_page` 的类型 `DPS_AppPage_t` 和 `main_page_cursor_current` 等定义在本 .c 内，其它文件不可见。

### 2.2 函数接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Suspend_DpsCoreTask` | 函数 | `UserTask.h:254` | 先 `Dps_Remote_Abort()` 取消远程请求 → 关输出 → 撤 ADC → 依次挂起 PIDTask / IndevDetectTask / 本任务 → 再清一次远程邮箱 |
| `Resume_DpsCoreTask` | 函数 | `UserTask.h:255` | 实现 `DpsCoreTask.c:2043`：先 `Dps_Remote_Abort()` → 复位状态、`PID_Init`、默认 5V/2A（`DpsCoreTask.c:2075-2076`）、重配 ADC/TIM8，再逆序恢复两个任务；上位机保存的设定在恢复后由上位机重新下发 |
| `DPS_Remote_GetStatus` | 函数 | `UserTask.h:156` | 只读快照：当前 APP、CV/CC、输出状态、锁存故障、提示类型、实测 V/I/P、目标 V/I（`DpsCoreTask.c:1020`） |
| `DPS_Remote_SetTarget` | 函数 | `UserTask.h:157` | 校验 1..36V / 0.1..10A 后投递远程目标设定，只改目标、不改输出（`DpsCoreTask.c:1102`） |
| `DPS_Remote_SetOutput` | 函数 | `UserTask.h:158` | 投递远程开/关输出请求；开走既有 `Dps_TurnOutputOn` 流程与安全判据，关立即执行（`DpsCoreTask.c:1110`） |
| `DPS_Remote_ClearAlert` | 函数 | `UserTask.h:159` | 投递清除保护/DAC 提示请求；清提示/锁存但不置 `IsPowerOn`（`DpsCoreTask.c:1114`） |
| `Start_DpsCoreTask` | 函数 | `DpsCoreTask.c:1377` | 10ms 主循环入口（freertos.c 创建） |
| `Start_PIDTask` | 函数 | `DpsCoreTask.c:2122` | 1ms 保护+PID+DAC 入口（freertos.c 创建） |
| `CB_DPS_ADC_ConvCpltCallback` | 函数 | `DpsCoreTask.c:763` | ADC 转换完成回调（注册于 `Resume_DpsCoreTask`） |
| `DPS_ADC_Init` / `DPS_ADC_DeInit` | 函数 | `DpsCoreTask.c:1912`/`DpsCoreTask.c:1992` | ADC1+DMA2_Stream4 配置/释放 |
| `DPS_GetEnergy` | 函数 | `DpsCoreTask.c:226` | 关中断读 `double energy`，避免 64 位撕裂 |
| `DPS_Cal_CaptureStart` / `DPS_Cal_CaptureStop` | 函数 | `DpsCoreTask.c:733`/`DpsCoreTask.c:746` | 校准用原始计数累加（供电流零点扫描拟合） |
| `DPS_UpdateEnergyPeriod` | 函数 | `DpsCoreTask.c:713` | 按 TIM8 的 PSC/ARR/APB2 分频刷新能量步长 |
| `formatFloatMessage` / `formatTempMessage` / `formatOutputMessage` | 函数 | `DpsCoreTask.c:513`/`DpsCoreTask.c:672`/`DpsCoreTask.c:685` | 定点格式化（全工程禁 `printf("%f")`） |

## 三、函数表

### 3.1 格式化工具

| 函数 | 位置 | 作用 |
|---|---|---|
| `void formatFloatMessage(float, float, char *)` | `DpsCoreTask.c:513` | `"VV.AAA V I.IIIA"`（各 3 位小数后接单位），用于状态栏与快速设置项 |
| `void formatTempMessage(float, char *)` | `DpsCoreTask.c:672` | `"XX.XC"` |
| `void formatOutputMessage(float, char *)` | `DpsCoreTask.c:685` | 4 位定点纯数字，用于大字号 V/A/W |
| `static void formatGraphValue(float, char, char *)` | `DpsCoreTask.c:698` | 曲线页实测值 `4 位 + 单位` |

### 3.2 采集与能量

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void DPS_UpdateEnergyPeriod(void)` | `DpsCoreTask.c:713` | 读 `htim8.Instance->PSC/ARR`（**读寄存器而非 Init 结构体**，因为运行期被 `__HAL_TIM_SET_xxx` 改写），按 APB2 分频算 tim_clk，算 `energy_dt_hour = PSC×ARR/tim_clk × 64 / 3600` |
| `void DPS_Cal_CaptureStart(void)` | `DpsCoreTask.c:733` | 清零 `cal_sum_v/cal_sum_i/cal_n`，置 `cal_capture=1`；累加在 ADC 回调里做，天然与 ISR 同步 |
| `void DPS_Cal_CaptureStop(uint16_t *raw_v, uint16_t *raw_i, uint32_t *n)` | `DpsCoreTask.c:746` | 清标志后返回均值（**未加偏移、未做零点补偿**的原始计数）与回调次数 |
| `void CB_DPS_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)` | `DpsCoreTask.c:763` | 见 3.2.1，整个数据流的核心 |
| `void DPS_ADC_Init(void)` | `DpsCoreTask.c:1912` | ADC1：PCLK/2、12 位、扫描、T8_TRGO 上升沿触发、2 通道、DMA 连续请求；通道 9(PB0)/8(PB1) 采样 144 周期；DMA2_Stream4/Channel0、半字、环形、高优先级 |
| `void DPS_ADC_DeInit(void)` | `DpsCoreTask.c:1992` | 停 ADC/DMA，`HAL_DMA_PollForTransfer` 100ms 等完成，再关时钟、释放 PB0/PB1 |

#### 3.2.1 ADC 回调（`DpsCoreTask.c:763`~843）

1. 只在 `hadc->Instance == ADC1` 时处理；先 `AdcTim_OFF()` 停触发源，处理完 `AdcTim_ON()`（**回调本身就是"关中断长时间计算"的临界区**）。
2. 累加 `dps_adc_raw_buf[2i]`（电压）与 `[2i+1]`（电流），64 对后右移 6 位取均值；`cal_capture` 时累加到校准计数。
3. 电压：`+DPS_Voltage_Original` → 钳 0..4095（**超量程按满量程而不是回 0**，否则过压会被当 0V）→ `×3.3/4096×DPS_Voltage_Factor`。
4. 电流：`+DPS_Current_Original`；**仅当 `IsPowerOn`** 时再减 `DPS_Current_Zero_K × raw_voltage + DPS_Current_Zero_B`（四舍五入到整数计数）→ 钳 0..4095 → `×3.3/4096×DPS_Current_Factor`。
5. 两套一阶 IIR：显示 α=0.02、PID α=0.2，得到 `Voltage/Current/Voltage_PID/Current_PID`；`Current < 0.01A` 归零；`Power = Voltage × Current`。
6. `IsPowerOn` 时 `energy += (double)Power × energy_dt_hour`。

### 3.3 输出开关与保护提示

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Dps_ResetOutputAndWriteDac(void)` | `DpsCoreTask.c:852` | `PID_ResetOutput()` 后，在 `IIC3_MutexHandle` 内 `MCP4725_WriteFast(&hmcp4725_DC, pid_controller.current_dac)`，保证开输出前 DAC 已落到目标电压位置 |
| `static void Dps_TurnOutputOn(void)` | `DpsCoreTask.c:878` | 顺序：`IsPowerOn=true` → `DpsSafety_Reset()` → 复位 PID 并写 DAC → `DpsPower_ON()` → 10ms → `DpsRelease_OFF()` → `DpsGnd_ON()` → `DpsDc_ON()` |
| `static void Dps_TurnOutputOff(void)` | `DpsCoreTask.c:906` | 顺序：`IsPowerOn=false` → `DpsSafety_Disarm()` → `DpsPower_OFF()` → `DpsRelease_ON()`（泄放）→ 80ms → `DpsDc_OFF()` → `DpsGnd_OFF()` |
| `static void Dps_DrawProtectDialog(const char *code)` | `DpsCoreTask.c:962` | 在 y 146..206 画通栏红条：第一行"OVP/OCP/SCP + OUTPUT OFF"，第二行"SET CLEAR"；先补一条 y144..145 的清底避免"快速设置"按钮残边。文字/警示条画完后启动上下 2px 边线高亮淡出（240ms，0xFFE0→0xF800），不延迟、不遮挡文字 |

### 3.3.1 保护提示边框动效（Phase 4 第四批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void dps_protect_draw_border(uint16_t color)` | `DpsCoreTask.c:924` | 只重画警示条上下 2px 边线（y146..147、y205..206），不碰保护码/说明文字 |
| `static void dps_protect_anim_start(void)` | `DpsCoreTask.c:934` | 文字全部画完后启动 240ms、20ms/步高亮淡出（0xFFE0→0xF800） |
| `static void dps_protect_anim_tick(uint32_t now_ms)` | `DpsCoreTask.c:942` | 故障/DAC 提示挂起期间由主循环每轮驱动；动画结束只保留基础红边 |

- **安全约束**：保护码、OUTPUT OFF、清除说明和通栏警示条先完整上屏，动画只改上下 2px 边线颜色；不做滑入、不做延迟入场、不遮挡文字。
- `DrawDpsMainBasicElement` 开头停止该动画（故障恢复/切换整页时覆盖）；故障提示分支与 DAC 未就绪分支的 `osDelay(10)` 前都调用 tick。

### 3.4 数位编辑与快速设置

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void digit_page_handler(KeyEventMsg_t, const DigitEditContext_t *)` | `DpsCoreTask.c:1230` | 电压/电流共用的数位编辑：UP/左按切换高位、DOWN/右按切低位（循环）、编码器左右 ±`0.01×pow10[数位]`（钳 1..36V / 0.1..10A）、SET 回原页并清下划线。**旋转时先直接写 `*ctx->pTarget`，再调 `SetTargetVoltage/SetTargetCurrent`** |
| `static const DigitEditContext_t *dps_digit_active_ctx(void)` | `DpsCoreTask.c` 上下文常量之后 | 按 `current_page`/`previous_page` 返回当前数位编辑上下文（主界面/曲线页各一套）；不在编辑页返回 NULL |
| `static void dps_digit_cursor_tick(uint32_t now_ms)` | 同上 | 250ms 周期闪烁当前选中数位的下划线（亮 `ctx->color` / 灭 0x29a7）；进入编辑页/切换数位后重置计时并点亮，离开编辑页清状态。由 `Start_DpsCoreTask` 每轮调用 |
| `void volt_digit_handler(KeyEventMsg_t)` | `DpsCoreTask.c:1329` | 按 `previous_page` 选主界面或曲线页的电压上下文 |
| `void curr_digit_handler(KeyEventMsg_t)` | `DpsCoreTask.c:1339` | 同上，电流上下文 |
| `static void apply_quick_set_by_index(uint8_t index)` | `DpsCoreTask.c:1350` | `switch` 0..4 → `SetTargetVoltage(UserParam.DPS_Fs_Voltage_N)` + `SetTargetCurrent(UserParam.DPS_Fs_Current_N)`。默认值：4.2V/1A、5V/2A、12V/3A、24V/3A、**36V/10A** |

### 3.5 任务主循环

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Start_DpsCoreTask(void *argument)` | `DpsCoreTask.c:1377` | 启动即 `osThreadSuspend(DpsCoreTaskHandle)` 自挂起；10ms 循环内依次：①`Wdt_Kick()` 后调用 `Dps_Remote_Service()`（`DpsCoreTask.c:1383`）执行上位机远程请求 ②跳闸请求处理（`dps_fault_request`）③故障提示挂着时只接受 SET/编码器单击清除 ④按节拍采样曲线 ⑤取按键队列分发 `page_handlers[current_page]` ⑥`page_refreshers[current_page]()` ⑦同一 `ui_now` 驱动数位光标/焦点框/快速设置动画 tick；故障/DAC 提示分支内驱动保护边线高亮淡出 ⑧`osDelay(10)` |
| `void Start_PIDTask(void *argument)` | `DpsCoreTask.c:2122` | 启动即自挂起；1ms 循环：`IsPowerOn` 时先 `DpsSafety_Update(Voltage_PID, Current_PID, Target_Voltage, Target_Current, PowerMode, true)`，非 NONE 就 `IsPowerOn=false; DpsPower_OFF(); dps_fault_request=1` 并立刻 continue（**不在控制节拍里 osDelay 泄放**）；否则 `PID_Calculate` → 码值变化或失效标志时加锁写 MCP4725，成功后清 `pid_dac_force_write` |

### 3.6 绘制

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void DrawBar(BarCtx_t *, float value)` | `DpsCoreTask.c:1476` | 通用进度条：像素数不变直接返回；减少时先刷底色再画；`last_px` 记录上次宽度。**重画整个轨道后必须手动把 `last_px` 清 0 才会重绘填充** |
| `static void DrawDpsMainBasicElement(void)` | `DpsCoreTask.c:1525` | 主界面全静态框架 + 当前值：三段背景、状态栏三个胶囊、大字号 V/A/W、两条进度条与设定值、开关键（按 `IsPowerOn` 配色）、CV/CC 键（按 `PowerMode`）、快速设置键、光标焦点框、时间/能量；最后把 5 个影子串置空强制下一帧刷新，并同步 `PowerMode_last`；开头停止焦点/保护边线动画 |
| `static void DrawQuickSetPage(void)` | `DpsCoreTask.c:1621` | 左半屏画 5 个快速设置项；高亮按 `current_option` 选择（已修复原来固定第 1 项高亮），文本用局部 20 字节缓冲格式化 |
| `static void DrawGraphPowerChip(void)` | `DpsCoreTask.c:2177` | 曲线页状态栏右侧 ON/OFF + CV/CC，仅在 `graph_chip_on/mode` 变化时重画 |
| `static void DrawDpsGraphPage(void)` | `DpsCoreTask.c:2219` | 曲线页整页：状态栏、实测值、设定值+双进度条、焦点框，再调 `DpsGraph_DrawChrome()` 并置 `graph_frame_pending=1` |

### 3.7 刷新与页面处理

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void UpdateStatusBarInfo(void)` | `DpsCoreTask.c:1639` | 输入电压/电流（`Input_Voltage/Input_Current`）与温度（`DCDC_Temperature`，>60℃ 变橙）只在字符串变化时重画；主界面与曲线页共用 |
| `static void UpdateLableValues(void)` | `DpsCoreTask.c:1661` | 主界面数值：`Flush_OutputData` 时刷 V/A/W 大字；开输出时刷能量；`PowerMode` 变化时重画 CV/CC 键 |
| `void dps_main_page_handler(KeyEventMsg_t)` | `DpsCoreTask.c:1713` | 主界面：光标循环（Voltage→Current→Setting）、SET 进入编辑/快速设置、**长按 SET 开关电源**、长按编码器向 `AppSwitchQueueHandle` 投递 `APP_HOME`、单击 MODE 进曲线页 |
| `void quick_menu_handler(KeyEventMsg_t)` | `DpsCoreTask.c:1802` | 快速设置菜单：上下切换选项、SET 应用并回主界面（同时恢复主界面数值与进度条、`Flush_OutputData=true`）、长按取消返回 |
| `void dps_graph_handler(KeyEventMsg_t)` | `DpsCoreTask.c:2275` | 曲线页：焦点只在电压/电流间切、SET 进数位编辑（记住 `previous_page=PAGE_MAIN_GRAPH`）、长按 SET 开关电源、长按编码器切 APP、单击 MODE 回主界面 |
| `void dps_main_page_refresh_handler(void)` | `DpsCoreTask.c:2343` | 15×10ms=150ms 刷数值；100×10ms=1s 刷运行时间（`running_time++`）与风扇 `Fan_Duty_Cycle` |
| `void dsp_graph_page_refresh_handler(void)` | `DpsCoreTask.c:2370` | 150ms 刷状态栏与实测值；时间/风扇计时照常推进（**但曲线页不重画时间**）；`graph_frame_pending` 时 `DpsGraph_DrawFrame(Target_Voltage, Target_Current, IsPowerOn)` |
| `void dps_digit_page_refresh_handler(void)` | `DpsCoreTask.c:2396` | 按 `previous_page` 分派：从曲线页进入编辑就继续刷曲线页，否则刷主界面（**否则主界面大字会盖掉曲线页**） |

### 3.7.1 界面动效（Phase 4 第一批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `dps_focus_anim_start/finish/stop/tick` | `DpsCoreTask.c` 动效区 | 主界面/曲线页焦点框：旧框 150ms 淡到 0x29a7、新框淡入目标色；快速移动先落到终态再重开；`DrawDpsMainBasicElement`/`DrawDpsGraphPage` 整页重绘时停止 |
| `dps_quick_anim_start/finish/stop/tick` | `DpsCoreTask.c` 动效区 | 快速设置选中项高亮：120ms 旧项→普通色、新项→高亮色；只在 `PAGE_QUICK_MENU` 运行，离开即停 |
| `dps_quick_draw_item(index,bg)` / `dps_quick_read` | `DpsCoreTask.c` 动效区 | 快速设置项按背景色重画；文本用局部 20 字节缓冲（不再依赖全局 12 字节 setN 缓存） |

### 3.8 挂起 / 恢复

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Suspend_DpsCoreTask(void)` | `DpsCoreTask.c:2013` | 先 `Dps_Remote_Abort()`（`DpsCoreTask.c:2014`）→ `DpsSafety_Disarm` → 关主电源 → 释放保护 → 100ms → 关 DC/GND → `DPS_ADC_DeInit` → 挂起 PIDTask / IndevDetectTask / 本任务 → 挂起后再 `Dps_Remote_Abort()`（`DpsCoreTask.c:2030`）清可能刚完成的结果 |
| `void Resume_DpsCoreTask(void)` | `DpsCoreTask.c:2043` | 先 `Dps_Remote_Abort()`（`DpsCoreTask.c:2045`）→ 清 UI 与状态变量 → `DpsGraph_Reset` → `PID_Init` + `SetTargetVoltage(5.0f)` + `SetTargetCurrent(2.0f)`（`DpsCoreTask.c:2075-2076`）→ `DpsSafety_Reset` → `DPS_ADC_Init` → 画主界面 → 150ms → 注册回调并 `HAL_ADC_Start_DMA(…,128)` → **TIM8: PSC=0、ARR=2249（≈64kHz 触发，64 对一组 ≈1ms）** → `DPS_UpdateEnergyPeriod` → 逆序恢复本任务 / IndevDetectTask / PIDTask；**设备每次进入 DPS 都回到 5V/2A、输出关闭** |

### 3.9 上位机远程操作（2027-01-02；原操作已实机验证，本轮目标显示同步未上板）

新增单槽邮箱（`DpsCoreTask.c:192` 附近：`s_dps_remote_state` 0 空闲 / 1 待取 / 2 执行中 / 3 完成，以及 `_op/_ok/_on/_v/_i`）。串口任务与 DPS 主任务通过它握手，同一时刻只允许一条远程操作；`SerialCoreTask` 串行处理请求，故无需队列。

| 符号 | 位置 | 作用 |
|---|---|---|
| `void DPS_Remote_GetStatus(DpsRemoteStatus_t *out)` | `DpsCoreTask.c:1020` | 只读快照：`RunningApp/PowerMode/IsPowerOn/DpsSafety_GetFault()/dps_dac_alert/dps_fault_shown/Voltage/Current/Power/Target_*`；`alert`：0 无、1..3 保护提示、4 DAC 未就绪 |
| `static void Dps_Remote_Abort(void)` | `DpsCoreTask.c:1037` | 关中断清远程邮箱 state=0；Suspend/Resume 调用，避免切走后残留请求在恢复后被误执行 |
| `static bool Dps_Remote_Request(uint8_t op, float v, float i, bool on)` | `DpsCoreTask.c:1051` | 仅 `RunningApp==APP_POWER` 可提交；邮箱非空闲直接失败；置 state=1 后 `osDelay(1)` 等待：state=3 取结果并清 0；state=1 超 300ms 或离开 APP 则取消；state=2 超 1200ms 或离开 APP 则丢弃结果；总等待 1300ms |
| `bool DPS_Remote_SetTarget(float voltage, float current)` | `DpsCoreTask.c:1102` | 校验 1..36V / 0.1..10A，投递 SET_TARGET |
| `bool DPS_Remote_SetOutput(bool on)` | `DpsCoreTask.c:1110` | 投递 SET_OUTPUT |
| `bool DPS_Remote_ClearAlert(void)` | `DpsCoreTask.c:1114` | 投递 CLEAR_ALERT |
| `static void Dps_Remote_Service(void)` | `DpsCoreTask.c:1119` | DPS 任务上下文取走 state=1（置 2）并执行；循环顶部 `DpsCoreTask.c:1383` 调用 |
| `static void Dps_RefreshTargetDisplay(void)` | `DpsCoreTask.c:1500` | SET_TARGET 成功后同步目标文字与进度条：主界面/快速设置/数位编辑用主界面坐标，曲线页及其数位编辑用曲线页坐标；不整页重画、不改变输出/当前页面 |

- **执行前置**：`Dps_Remote_Service` 仅在 `dps_fault_request==0` 时执行，否则回 `ok=false`；不绕过 `DpsSafety`、不绕开 DAC 就绪检查。
- **SET_TARGET**：要求无 `dps_fault_shown`、无 `dps_dac_alert` 且目标在范围内；按设备原有顺序 `SetTargetCurrent(i)` → `SetTargetVoltage(v)`（后者内部 `osDelay(20)`，在本任务上下文安全），然后调用 `Dps_RefreshTargetDisplay()` 同步设备目标文字/进度条，**只改目标、不置 `IsPowerOn`**。该同步不整页重画，主界面、快速设置、数位编辑页与曲线页都会显示新目标。
- **SET_OUTPUT**：关输出在 `IsPowerOn` 时调用 `Dps_TurnOutputOff()`；开输出若已开直接成功，否则要求无任何提示且 `DpsSafety_GetFault()==NONE`，调用既有 `Dps_TurnOutputOn()`（写 DAC→复位安全→合闸时序）；DAC 写失败会弹 `Dps_ShowDacAlert` 并保持不合闸。成功操作后按需切回 `PAGE_MAIN` 并重画主界面。
- **CLEAR_ALERT**：DAC 提示只清标志；保护提示清 `dps_fault_shown` 并 `DpsSafety_ClearFault()`；仅锁存故障则清锁存。仅在原先有提示时重画主界面并 `StartBeezer(0)`；**不置 `IsPowerOn`，不自动恢复输出**，与设备面板 SET/编码器单击清除路径一致。
- **线程约束**：远程操作只能在 DPS 任务上下文执行（`SetTargetVoltage`/`Dps_TurnOutputOff`/`Dps_TurnOutputOn` 含 `osDelay`，且触碰界面）；串口任务通过 `DPS_Remote_*` 提交并阻塞等待结果。`Suspend_DpsCoreTask`/`Resume_DpsCoreTask` 会先 `Dps_Remote_Abort()`，防止切换 APP 期间残留请求执行。
- **上位机侧责任**：设备每次进入 DPS 仍是 5V/2A、输出关闭；主机在离开电源 APP 时缓存最近一帧目标值，切回电源 APP 后自动调用 `set_dps_target` 恢复（仅目标，不置输出）。此缓存只存在于当前上位机连接会话中，不写入设备 Flash，上位机退出即丢失。

## 四、依赖关系

- 依赖：[PID](../Algorithm/PID.md)（`PID_Init`/`PID_ResetOutput`/`PID_Calculate`/`SetTarget*`）、[DpsSafety](DpsSafety.md)、[DpsGraph](DpsGraph.md)、`UserDefineManage`（`UserParam` 全部 DPS 校准/PID/快速设置字段）、`SwitchManager`（`DpsPower_ON/OFF`、`DpsRelease_*`、`DpsDc_*`、`DpsGnd_*`、`AdcTim_ON/OFF`、`MCP4725`）、`lcd_draw_api`/`graphics`/`font`/`format`、`cmsis_os2`、[gui_anim](../Gui/gui_anim.md)（焦点框/快速设置高亮/数位光标用缓动与插值）
- 被依赖：`PageSelectTask.c:75/89`（`Suspend/Resume`）、`DPS_Calibrate.c`（`DPS_Cal_CaptureStart/Stop`、`Suspend_DpsCoreTask`、直接改 `IsPowerOn`、`osThreadResume(PIDTaskHandle)`）
- 同步原语：`IIC3_MutexHandle`（与 PIDTask、校准三条路径串行化 I2C3 上的 MCP4725）、`KeyEventQueueHandle`、`AppSwitchQueueHandle`

### 4.1 任务协作关系（谁创建、谁挂起）

```
freertos.c:352  osThreadNew(Start_DpsCoreTask)  priority Normal   stack 2048B
freertos.c:358  osThreadNew(Start_PIDTask)      priority Normal1  stack 1024B   ← 更高优先级
   ↓ 两个任务第一句都是 osThreadSuspend(自己)
PageSelectTask → Resume_DpsCoreTask() → … → osThreadResume(DpsCoreTask) / Resume_IndevDetect / osThreadResume(PIDTask)
PageSelectTask → Suspend_DpsCoreTask()  → osThreadSuspend(PIDTask) / Suspend_IndevDetect / osThreadSuspend(DpsCoreTask)
```

- `PIDTask` 优先级 `Normal1` 高于 `DpsCoreTask` 的 `Normal`：DAC 调节不会被 UI 阻塞；因此主任务里任何写 `Target_*` 的动作都在下一个 1ms tick 被控制环看到。
- 保护跳闸**跨任务两段式**：PIDTask 只做 `DpsPower_OFF()` + 置 `dps_fault_request=1`（保证 1ms 节拍不被打断），主任务下一次循环完成关 DC/GND、切页、弹框、长鸣 800ms。
- 主任务与 PIDTask 共用 I2C3：PIDTask 与 `Dps_ResetOutputAndWriteDac`、校准路径都必须先 `osMutexAcquire(IIC3_MutexHandle, osWaitForever)`。

## 五、约束与陷阱

### 5.1 保护层级（软 vs 硬）

| 层 | 实现 | 阈值 | 动作 | 时延 |
|---|---|---|---|---|
| L1 控制软回退 | `PID.c:138` | `目标 + max(0.2V, 5%)` | DAC 拉回 `dac_floor`、退出 CC、清误差 | 1ms 生效，无防抖 |
| L2 硬切断 | `DpsSafety.c:134` | OVP `目标 + max(0.4V, 8%)` | `DpsPower_OFF` + 置跳闸请求 | 30ms 持续 |
| L2 硬切断 | 同上 | OCP `目标 + max(0.3A, 10%)` | 同上 | 100ms 持续 |
| L2 硬切断 | 同上 | SCP：目标 > 0.9V 且 `V < 0.9V`（不依赖 CC） | 同上 | 300ms 持续（另加 800ms 上电静默） |

- **L1 必须严格窄于 L2**，否则正常回调还没把电压拉回来就被硬切断（`PID.c:51-53`、`DpsSafety.h:17`）。
- **L2 应力求在 L3（硬件）之前动作**：本文件没有硬件比较器保护，全部依赖软件；因此 1ms 控制节拍**不能被 UI 或日志阻塞**。

### 5.2 时序

- `Start_PIDTask` 里 DAC 只在**码值变化**或 `pid_dac_force_write != 0` 时才走 I2C（400kHz 下 3 字节约 70µs，每 1ms 无条件写约占 7% CPU）。任何绕过 `PID_Calculate` 直接写 DAC 的路径（校准扫描）结束时必须 `PID_InvalidateDacCache()`。
- 开输出顺序固定：**先写 DAC 再合闸**（`Dps_TurnOutputOn`），关输出固定：**先断主电源再等 80ms 泄放再断 DC/GND**。两条路径都存在 `osDelay`，只能在任务上下文调用。
- `Resume_DpsCoreTask` 必须在重画界面之前调 `PID_Init`/`SetTargetVoltage/Current`（`DpsCoreTask.c:2072-2076` 注释），否则界面显示上一次的值。
- 曲线采样用 `osKernelGetTickCount()` 而不是循环计数（`DpsCoreTask.c:1438-1445`）：UI 刷新耗时会拖慢循环，用计数会让 10 秒窗口变成十几秒。
- `SetTargetVoltage` 内含 `osDelay(20)`，编码器每转一格都会阻塞 20ms——不要在 PID 循环里调用它。

### 5.3 中断上下文

- `CB_DPS_ADC_ConvCpltCallback` 跑在 ADC 中断里：只做整数累加与浮点 IIR，**禁止调 `osDelay`/`osMutexAcquire`/任何阻塞 API**，也不写 DAC。
- 回调首尾 `AdcTim_OFF()/ON()` 保证 DMA 缓冲不会被下一轮覆盖。
- `energy` 是 `volatile double`，在 ISR 里累加、任务里读 → **必须用 `DPS_GetEnergy()` 短关中断读取**（`DpsCoreTask.c:221-234`）；直接读会有 64 位撕裂。
- ADC 采样：`DPS_Voltage_Original` 等偏移加完后若超 4095 **按满量程钳位，不能回 0**（`DpsCoreTask.c:784-786`），否则过压被当成 0V，控制环与保护同时失效。

### 5.4 共享全局变量的读写权

- `IsPowerOn`：主任务与校准任务都可能写；PIDTask **只在跳闸时写 `false`**。它不是互斥量保护的，依赖"跳闸后主任务 10ms 内接管"的顺序。校准流程里直接置 `IsPowerOn=true`（`DPS_Calibrate.c:526`）会让 PIDTask 立刻开始控制环——校准期间必须已 `DpsSafety_SetScanMode(true)`。
- `PowerMode`：**只允许 PID.c 写**。UI 侧（`DrawDpsMainBasicElement`、`UpdateLableValues`、`DrawGraphPowerChip`）只读，用来决定按钮颜色与 CV/CC 字样。
- `Target_Voltage/Target_Current`：主任务经 `SetTarget*` 写；**`digit_page_handler` 还会先直接写一次 `*ctx->pTarget`**（`DpsCoreTask.c:1273/1284`），即变量在 `SetTargetVoltage` 限幅之前已被改成新值——若编码器上下限与 `SetTargetVoltage` 不一致，会有一拍的不一致窗口。当前两者都是 1..36V / 0.1..10A，一致。
- `Voltage_PID/Current_PID`：**给保护与 PID 用的是 α=0.2 的快速值，给 UI/曲线用的是 α=0.02 的慢值**。不要在保护判据里换成 `Voltage/Current`（`Voltage_PID` 比显示值快约 5 倍）。
- `Current` 有 `<0.01A` 归零，`Current_PID` 没有——CC 判定与 OCP 必须用 `Current_PID`。

### 5.5 能量累计

- **`energy` 必须是 `double`**（`DpsCoreTask.c:214-216`）：5W 负载单次增量约 1.2e-6 Wh，`float` 在累到几 Wh 后步进已大于增量，加法被舍入 → 能量不再增长。
- 步长 `energy_dt_hour` **不能写死 `MS_TO_HOUR`**：TIM8 实际是 PSC=0、ARR=2249（`DpsCoreTask.c:2100-2101`），64 对采样约 0.857ms 而非 1ms，写死会把能量算高约 17%（`DpsCoreTask.c:708-710` 注释）。
- `DPS_UpdateEnergyPeriod` **读 `htim8.Instance->PSC/ARR` 寄存器**，不能读 `htim8.Init`（运行期被 `__HAL_TIM_SET_xxx` 改写后不同步）。改 TIM8 时数必须同时改这里的前提。

### 5.6 电流零点补偿

- 前端失调随输出电压线性上升（≈2mA/V），由校准页"电流原点"扫描拟合出 `DPS_Current_Zero_K`（计数/V）/`_B`（计数），默认 K=B=0 即**出厂不做补偿**。
- **必须先补偿再做 IIR**（`DpsCoreTask.c:793`），否则 `Current_PID` 带假电流，高压下 CC 环误判。
- **数位光标闪烁的下划线底色**：DPS 主界面/曲线页编辑区的背景都是 0x29a7，`dps_digit_cursor_tick` 用 0x29a7 擦下划线；改页面背景色时必须同步，否则闪烁会留下亮线或暗块。
- **只在 `IsPowerOn` 时补偿**（`DpsCoreTask.c:799-802`）：输出关闭时采样电阻共模为 0V，固定失调已由 `DPS_Current_Original` 校准掉；若关输出仍套拟合线，会把截距 B 再加一遍，把零点推偏约 1 计数（≈3.2mA）。
- 补偿量按 **`raw_voltage`（已乘 `DPS_Voltage_Factor` 的实际电压）** 计算，K 的量纲是"计数/V"，不是"计数/LSB"。
- 粗偏移 `DPS_Current_Original` 为 0 时说明该板没跑过"电流零点"校准（`gui_diag.c:67` 用 `UserParam_IsDefault` 检测）。

### 5.7 快速设置与显示缓存

- 5 组快速设置**只存电压/电流**，默认 4.2V/1A、5V/2A、12V/3A、24V/3A、36V/10A；应用时先 `SetTargetVoltage` 再 `SetTargetCurrent`，两次调用各有 `osDelay(20)`。
- 主界面数值是"影子串比较"式刷新（`last_VoltageMsg` 等），**任何整屏重画后必须把影子串置空**，否则数值不再更新（`DrawDpsMainBasicElement` 末尾、`DrawDpsGraphPage` 开头都有这段）。
- `DrawBar` 的 `last_px` 防抖：重画轨道底色后必须手动 `last_px = 0`（`volt_bar_main.last_px = 0` 等），否则填充条停在旧位置。

### 5.8 内存与体积

- 线程栈：`DpsCoreTask` 512×4=2048B（`freertos.c:101`）、`PIDTask` 256×4=1024B（`freertos.c:114`）。采样缓冲（3.2KB）与块缓冲（2KB）都在 DpsGraph 里做成 `static`，**故意不放在任务栈上**；`PIDTask` 只有 1KB 栈，任何新增“大局部数组”的调用（格式化临时缓冲、I2C 打包缓冲）都要按 1KB 预算重新核算。
- `PIDTask` 优先级高于 `DpsCoreTask`（`osPriorityNormal1` vs `osPriorityNormal`），DAC 调节不会被 UI 长任务推迟。
- `MCP4725_WriteFast` 与 `fmt_*` 都只用栈上小数组，无动态分配。
- `dps_adc_raw_buf[128]` = 256B 的 DMA 目标必须半字对齐（`uint16_t` 数组，DMA 半字传输）。
- `static` 显示缓存与影子串约 200B，都在 .bss。
- **全工程禁 `printf("%f")`**：本文件所有数值都走 `fmt_fixed_digits`/`fmt_fixed_unit`（省约 4KB Flash）。

## 六、待确认

- ~~快速设置高亮固定第 1 项~~ 已修复（Phase 4 第一批）：`DrawQuickSetPage` 按 `current_option` 画高亮，`quick_menu_handler` 切换时启动 120ms 背景色过渡；原来 `quick_menu_handler` 的上一项/当前项颜色逻辑保留为过渡两端。
- DPS 主界面/曲线页焦点框现在做 150ms 颜色淡出/淡入（`dps_focus_anim_*`）；快速设置项高亮做 120ms 过渡（`dps_quick_anim_*`）。两者都由 `Start_DpsCoreTask` 每轮在 `page_refreshers` 之后统一 tick，不要在按键处理里直接画终态（`dps_focus_anim_finish` 只在打断或整页重绘时用）。
- `DrawDpsMainBasicElement` 里 `mode_bg = PowerMode ? 0x869f : 0xec10`，而 `UpdateLableValues` 里 `bg = PowerMode ? 0x869f : 0xec10` 与之相同，但主界面刷新用的是 `0x869f/0xec10`，曲线页 `DrawGraphPowerChip` 用的是 `0xf980/0xef7d`——两页 CC 颜色不同，是否有意未注明。
- `dps_main_page_refresh_handler` 的注释写"每150ms更新一次（15×10ms）// 8帧/s"，150ms 实为约 6.7 帧/s，注释数字不准确。
- `(uint16_t)(bar->x1 - bar->x0)` 当 `bar->x1 < bar->x0` 时会回绕成大正数，当前四套 `BarCtx_t` 都是 `x0 < x1`，未被触发。
- `DrawBar` 的 `now` 是 `uint8_t`，进度条跨度 129/107 像素不会溢出，但若以后加宽到 >255 会截断。
- `Dps_TurnOutputOn` 中 `DpsPower_ON()` 在 `DpsDc_ON()` 之前，且两者之间只有 10ms；而 `Suspend` 用的是 100ms 泄放（`DpsCoreTask.c:2019`），与关机的 80ms 不一致，物理上是"最长等待"，需与硬件手册核对。
- ADC 时钟：`Core/Src/main.c` 配置 PLLM=4/PLLN=144/PLLP=2（HCLK 72MHz）、APB2=HCLK/2（PCLK2 36MHz），`ADC_CLOCK_SYNC_PCLK_DIV2` → ADC 18MHz，低于 36MHz 上限，成立。
- `Input_Voltage`/`Input_Current`/`DCDC_Temperature`/`Fan_Duty_Cycle` 由其它组件提供，本文件只见使用不见定义。
- `Dps_ResetOutputAndWriteDac` 里 `osMutexAcquire` 失败会跳过写 DAC，此时 PIDTask 的 `last_dac_valid` 仍为旧值——`osWaitForever` 正常不失败，属防御路径。
