# 波形发生器任务（AwgTask.c）

> 组件文档 | 源码路径：UserCode/Task/APP/ | 代码行数：848 | 最后核对：`bd51f29`

## 一、总作用

信号源 APP 的界面与交互层：14 种波形的选择、预览、频率/占空比/幅值/偏置四个参数的**按数位编辑**、输出开关，以及把最终参数交给 [wave_generator](../Algorithm/wave_generator.md)（后文 `[wave_generator]`）生成 DMA 波形。它不直接碰 DAC/定时器，全部输出动作都通过 `WaveAttrTable[].gen_func` 函数指针完成。页面由 `awg_current_page` 决定，按键分发给 6 个页面处理函数。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_AwgTask` | 函数 | `APP/AwgTask.c:940` | 任务体；入口先自挂起，由 `Resume_AwgTask` 唤醒；`Core/Src/freertos.c:364` 创建（**栈 256×4 B**） |
| `Suspend_AwgTask` | 函数 | `APP/AwgTask.c:809` | 只挂起任务与按键扫描，**故意不停波形**——切到 DSO/DMM 可继续观察本机信号源 |
| `Resume_AwgTask` | 函数 | `APP/AwgTask.c:819` | 按 `IsOutputOn` 恢复输出（开着则重发当前波形，关着则 `WaveGen_Stop`+`WaveGen_DC(…,0,0,0)`），重置页面与左侧栏，重画 |
| `current_wave` / `previous_wave` | 全局变量 | `APP/AwgTask.c:202-203` | 当前/上次波形（`WaveCursor_e`） |
| `ColumnPageIndex` / `ColumnPageSelectIndex` / `last_idx` | 全局变量 | `APP/AwgTask.c:204-206` | 左侧栏起始索引(0~8)/页内选中(0~5)/上次高亮行 |
| `current_param` / `previous_param` | 全局变量 | `APP/AwgTask.c:209-210` | 参数选择页光标 |
| `freq_digit_current`, `freq_str[6]` | 全局变量 | `APP/AwgTask.c:213-214` | 频率编辑位与显示串（初值 "01000"） |
| `duty_digit_current`, `duty_str[4]` | 全局变量 | `APP/AwgTask.c:215-216` | 占空比编辑位与显示串 "050" |
| `amp_digit_current`, `amp_str[5]` | 全局变量 | `APP/AwgTask.c:217-218` | 幅值编辑位与显示串 "1.00" |
| `bias_digit_current`, `bias_str[6]` | 全局变量 | `APP/AwgTask.c:219-220` | 偏置编辑位与显示串 "+0.00" |
| `awg_pow10_table[]` | 全局常量 | `APP/AwgTask.c:229` | `{1,10,100,1000,10000}`，数位步进权重 |
| `awg_current_page` / `awg_previous_page` | 全局变量 | `APP/AwgTask.c:232-233` | 当前/上一个页面（`AWG_AppPage_t`） |
| `IsOutputOn` | 全局变量 | `APP/AwgTask.c:234` | 输出使能，决定参数变化是否实时重发波形 |
| `AWG_Keymsg` | 全局变量 | `APP/AwgTask.c:784` | 按键事件缓存 |
| `awg_main_page_handler` / `param_select_handler` / `freq_digit_handler` / `duty_digit_handler` / `amp_digit_handler` / `bias_digit_handler` | 函数 | `APP/AwgTask.c:467/540/756/761/766/771` | 6 个页面处理函数（非 static，但**工程内没有其它文件调用**，只经本文件的 `page_handlers` 表分发） |

## 三、函数表

### 3.1 绘制

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void DrawAwgMainBasicElement(void)` | `APP/AwgTask.c:385` | 画顶栏、背景、左侧栏、预览区、输出状态框、参数区；参数值一律取 `freq_str/duty_str/amp_str/bias_str` **当前串**，不写死初值；开头停止焦点/预览边框动画 |
| `static void DrawLeftColumn(uint8_t page_start_idx, uint8_t select_idx)` | `APP/AwgTask.c:354` | 擦 `last_idx` 高亮、画新选中高亮、画本页 6 个波形名；越界直接返回 |
| `static void DrawWavePreview(WaveCursor_e wave_idx)` | `APP/AwgTask.c:501` | 从属性表取预览图 `lcd_draw_image` 到预览区 |
| `static void DrawIndiccateBox(bool is_output)` | `APP/AwgTask.c:410` | 预览区双层面框按输出状态换色（0x9fec 开 / 0x528a 关） |
| `static void calc_render_params(WaveCursor_e p, uint8_t *out_top, uint8_t *out_rel)` | `APP/AwgTask.c:440` | 参数列表懒滚动：合法区间 `[p-5, p]` 钳到 `[0, MAX_TOP=8]`，仅当 `last_top` 越界才调整，输出 `top` 与页内相对下标 |

### 3.2 波形与参数

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void GenerateWave(WaveCursor_e wave_idx)` | `APP/AwgTask.c:425` | 调 `WaveAttrTable[idx].gen_func(FreqValue, AmpValue, BiasValue, DutyValue/100)`，**返回值被丢弃**——波形函数返回 HAL_ERROR 时界面无任何提示 |
| `static void awg_digit_handler(KeyEventMsg_t msg, const AwgDigitCtx_t *ctx)` | `APP/AwgTask.c:697` | 四个数位编辑页共用的按键逻辑：UP/PRESS_LEFT 升位、DOWN/PRESS_RIGHT 降位（首尾循环）、旋转按 `step×10^digit` 增减并钳在 `[value_min, value_max]`、重画数值、`IsOutputOn` 时立即重发波形；SET/ENCODER 返回参数选择页 |
| `static const AwgDigitCtx_t *awg_digit_active_ctx(void)` | `APP/AwgTask.c` 数位上下文之后 | 按 `awg_current_page` 返回当前数位编辑上下文；不在编辑页返回 NULL |
| `static void awg_digit_cursor_tick(uint32_t now_ms)` | 同上 | 250ms 周期闪烁当前数位的 10px 横条；进入编辑页/切换数位后重新计时并点亮，离开编辑页清状态。由 `Start_AwgTask` 每轮调用 |
| `awg_focus_anim_start/finish/stop/tick` | `APP/AwgTask.c` 参数选择页动效区 | 参数选择页焦点框 150ms 颜色淡出/淡入（旧框→`COLOR_PARAM_BG`、新框→`COLOR_TITLE_TEXT`）；快速切换先落终态；长按返回前 `finish` |
| `awg_focus_draw(index,color)` | 同上 | 按参数行坐标画 1px 圆角焦点框（x 100..303、y 行顶-3..+20、半径 12） |
| `awg_preview_anim_start/stop/tick` | `APP/AwgTask.c:349` 起 | 波形切换时新预览图已先画完，只对预览框外圈（图像外侧 +1/+2px）做 180ms 高亮边线淡出（0xef7d→背景 0x1908）；无 framebuffer 的像素混合 |
| `awg_preview_draw(color)` | 同上 | 只重画预览区外围两条圆角边线，不覆盖 212×57 预览图 |

### 3.3 页面按键处理

| 函数 | 位置 | 作用 |
|---|---|---|
| `void awg_main_page_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:574` | 上/下（或编码器旋转/按下）移动波形光标（**到两端钳位不循环**），输出中实时重发；波形变化后重画左侧栏与预览图并启动预览边框高亮；SET/ENCODER 短按进参数选择页；**SET 长按翻转 `IsOutputOn`** 并 `GenerateWave`/`WaveGen_Stop`；编码器长按压 `APP_HOME` |
| `void param_select_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:540` | 参数光标 4 项循环；SET/ENCODER 短按进 `current_param + PAGE_FREQ_DIGIT` 对应的编辑页（**依赖枚举顺序**）；长按返回主界面 |
| `void freq_digit_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:756` | `awg_digit_handler(msg, &freq_ctx)` |
| `void duty_digit_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:761` | `awg_digit_handler(msg, &duty_ctx)` |
| `void amp_digit_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:766` | `awg_digit_handler(msg, &amp_ctx)` |
| `void bias_digit_handler(KeyEventMsg_t msg)` | `APP/AwgTask.c:771` | `awg_digit_handler(msg, &bias_ctx)` |

### 3.4 任务入口

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Start_AwgTask(void *argument)` | `APP/AwgTask.c:940` | 自挂起后 `osMessageQueueGet(..., 20ms)` 等待按键：有按键时按 `awg_current_page` 查 `page_handlers` 分发；每轮（无论有无按键）调 `awg_digit_cursor_tick()`、`awg_focus_anim_tick()` 与 `awg_preview_anim_tick()` 驱动数位光标、参数焦点框和预览边框动画。**超时为 20ms**（旧版给 0 导致 100% 占 CPU 空转，osWaitForever 则无法驱动光标） |
| `void Suspend_AwgTask(void)` | `APP/AwgTask.c:809` | `Suspend_IndevDetectTask()` + 挂起自身；不停波形 |
| `void Resume_AwgTask(void)` | `APP/AwgTask.c:819` | 先恢复输出（不能无条件停输出，否则 `IsOutputOn` 与指示灯不一致，要按两次才开），再重置页面、按当前波形定位左侧栏、重画、唤醒任务、恢复按键扫描 |

#### 参数上下文（`AwgDigitCtx_t`，`APP/AwgTask.c:615-688`）

| 上下文 | 绑定值 | 数位范围 | step | 上下限 | 显示 |
|---|---|---|---|---|---|
| `freq_ctx`(`:644`) | `FreqValue` | `freq_unit..freq_ten_thousand` | 1 Hz | **10 ~ 50000 Hz** | `fmt_u32_padded` 宽 5 |
| `duty_ctx`(`:655`) | `DutyValue` | `duty_unit..duty_hundredth` | 1 % | **1 ~ 100 %** | `fmt_u32_padded` 宽 3 |
| `amp_ctx`(`:666`) | `AmpValue` | `amp_hundredth..amp_unit` | 0.01 V | **MIN_AMPLITUDE ~ MAX_AMPLITUDE**（0 ~ 4.95） | `fmt_fixed` 2 位小数 |
| `bias_ctx`(`:679`) | `BiasValue` | `bias_hundredth..bias_unit` | 0.01 V | **MIN_BIAS ~ MAX_BIAS`（±4.95） | `fmt_fixed` 2 位小数 + FMT_SIGN |

## 四、依赖关系

- 依赖：`[wave_generator]`（14 个 `WaveGen_*`、`WaveGen_Stop`、`MIN/MAX_AMPLITUDE`、`MIN/MAX_BIAS`）；`fmt_u32_padded`/`fmt_fixed`（`format.h`）；`lcd_draw_*`、`img_wave1..14_212x57`（图片资源）；`StartBeezer`；`AppSwitchQueueHandle`（返回主界面）；[gui_anim](../Gui/gui_anim.md)（参数焦点框颜色插值）。
- 被依赖：`PageSelectTask`（`PageSelectTask.c:77/91`，APP_AWG）；`UserTask.h:146-147` 声明 `Suspend/Resume_AwgTask`。
- 外设：无直接访问（DAC/TIM7 全在 `[wave_generator]`）。

## 五、约束与陷阱

- **幅值/偏置上下限必须与 `wave_generator.h` 一致**：`amp_ctx` 用 `MIN_AMPLITUDE/MAX_AMPLITUDE`、`bias_ctx` 用 `MIN_BIAS/MAX_BIAS`（`APP/AwgTask.c:669-671`、`682`）。若把界面上下限放宽到 4.96~5.00，`WaveGen_CommonInit` 校验失败直接 `HAL_ERROR`，界面显示新值但输出仍是旧波形。
- **频率上下限 10 ~ 50000 Hz** 写死在 `freq_ctx`（`APP/AwgTask.c:647`），`wave_generator` 内部再校验一次 `freq <= 0 || freq > 50000`（`wave_generator.c:59`）——两处都要改。
- **占空比下限是 1 % 不是 0**：`duty_ctx.value_min = 1.0f`（`APP/AwgTask.c:658`）；锯齿波函数内部再把 0.01~0.99 钳位（`wave_generator.c:250-251`），别在界面层放开到 0。
- **`WAVE_TOTAL_COUNT 14`、`WaveCursor_e` 枚举顺序、`WaveAttrTable` 行顺序三者必须一一对应**（`APP/AwgTask.c:31`、`91-107`、`242-257`），函数表按下标取 `gen_func`，错一行就整列错位。
- **`ParamCursor_e` 与 `AWG_AppPage_t` 顺序耦合**：`awg_current_page = current_param + PAGE_FREQ_DIGIT`（`APP/AwgTask.c:568`）要求 `PAGE_FREQ_DIGIT..PAGE_BIAS_DIGIT` 与 `Param_Freq..Param_Bias` 同序；`page_handlers` 用指定初始化器（`:774-781`），加页面必须同时加表项。
- **左侧栏懒滚动**：`calc_render_params` 只在 `last_top` 越界时调整（`APP/AwgTask.c:449-454`），`Resume_AwgTask` 进页前把 `last_top` 清 0 以强制重新定位（`:834`）；否则从别的 APP 回来左侧栏会停在上一次页。
- **`DrawLeftColumn` 依赖 `last_idx`**：擦旧高亮用的是 `last_idx` 而不是传参，调用顺序必须是"先擦后画"，`Resume` 里手工同步 `last_idx = column_rel`（`:840`）。
- **参数编辑步进**：`new = value + dir × step × 10^digit`，只在越界时钳位（`APP/AwgTask.c:711-713`）；小数参数用 float 累加，多次 0.01 步进会累积误差，显示用 `fmt_fixed` 两位小数掩盖。
- **`GenerateWave` 丢弃返回值**：见待确认；新增波形函数若可能失败，界面需要自行提示。
- **输出中改任何参数都会整表重算并重开 DMA（长度变化时）**：由 `[wave_generator]` 的迟滞/相位连续机制保证不咔哒，界面层不要额外先 `WaveGen_Stop` 再生成。
- **`Suspend_AwgTask` 不停波形**是刻意设计（`APP/AwgTask.c:810`）：离开 APP 后 DAC 继续输出，进入 DSO 可直接观察。因此 `IsOutputOn` 必须跨挂起保持，`Resume` 不能无条件 `WaveGen_Stop`。
- **任务栈只有 256×4 B**（`Core/Src/freertos.c:129`）：处理函数里不要放大数组（`DrawDmmMainBasicElement` 那种 `char buf[10]` 规格可以，别加 `snprintf` 大缓冲）。
- **取按键超时不能为 0**：必须 20ms 级别（当前用于数位光标闪烁，`APP/AwgTask.c` 任务入口），0 超时会让 `osPriorityNormal` 任务空转饿死同优先级任务；也不能改回 `osWaitForever`，否则光标不会闪烁。
- **数位光标闪烁的擦除色**：AWG 用 `COLOR_PARAM_BG`（0x18c6）擦/亮横条，DPS 用 0x29a7 擦下划线；改参数区背景色时必须同步这两处，否则闪烁会留下亮线/暗块。
- **`WAVE_COLUMN_PAGE_COUNT 6`、`SHOW_SIZE 6` 与波形数 14** 共同决定 `WAVE_COLUMN_MAX_PAGE = 8` / `MAX_TOP = 8`（`APP/AwgTask.c:33`、`84`）；波形数变化时两者自动跟随，但坐标常量（行高 32/29）不会。

## 六、待确认

- **`Wave_Triangle`（"三角波形"）绑定的是 `WaveGen_Sawtooth`**（`APP/AwgTask.c:245`），默认占空比 50 % 时才是三角波，改成其它占空比会变锯齿——属波形库设计，界面名"三角波形"容易误解。
- **主界面波形光标到两端是钳位而不是循环**（`APP/AwgTask.c:472/481`），参数选择页却循环（`:545/551`），交互不一致。
- `awg_main_page_handler` 的 `KEY_SET` 短按分支（`:487`）与长按分支（`:499`）顺序上短按在前，依赖按键扫描只发一种事件；若将来按键模块同时发 CLICK+LONG_PRESS，长按会被"进参数选择页"截走。
- `GenerateWave` 不看返回值（`APP/AwgTask.c:430`）；`Resume_AwgTask` 同理（`:822`），失败时界面仍显示"输出开"。
- 6 个页面处理函数以非 static 形式导出（`APP/AwgTask.c:268-273` 声明），但工程内无外部调用者，疑似历史遗留。
