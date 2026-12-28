# GUI 硬约束汇总（Gui / GuiTask / PageSelectTask / IndevDetectTask）

> 交叉索引 | 最后核对：`bd51f29`

每条约束都来自实际代码行。改 GUI 相关代码前请逐条核对。

## 一、枚举顺序 / 数组下标耦合

- `AppListType` 的 `APP_CAL` 必须保持在最后：`UserTask.h:115`；越界校验就写在 `PageSelectTask.c:53`
  （`TargetApp <= APP_NONE || TargetApp > APP_CAL`）。新增 APP 只能插在 `APP_CAL` 之前。
- `s_tiles` 的长度写死为 `HOME_TILE_NUM = 8`（`gui_home.c:27`），表体在 `gui_home.c:42-51`，两处必须同时改，
  `s_tiles` 没有用 `sizeof` 推导。
- `s_rows[]` 的行序就是焦点索引（`gui_settings.c:75`），焦点循环依赖 `SET_ROW_NUM`（`gui_settings.c:97`）。
- 休眠档位表 `s_sleep_seconds[6]` / `s_sleep_labels[6]`（`gui_settings.c:100-101`）与下拉面板的 `%6U`（`gui_settings.c:722,727`）、
  面板高度 `item_h * 6`（`gui_settings.c:430`）三处数量必须一致。
- `GuiScreen` 只能追加成员，不能插序：四个页面的初始化器分别在 `gui_home.c:157`、`gui_settings.c:829`、
  `gui_about.c:58`、`gui_diag.c:165`。

## 二、屏栈与导航

- 屏栈深度上限 `GUI_STACK_DEPTH = 4`（`gui_core.c:12`）；栈满时 `Gui_Navigate` 不压栈但仍切页（`gui_core.c:50-53`），
  会丢失返回层级。
- 屏栈内存：`s_stack[4]` + `s_current` + `s_depth`，约 21 字节 .bss（`gui_core.c:14-16`），不像 LVGL 那样有页面对象堆。
- `Gui_Back` 跳过 NULL 帧，全空时回首页（`gui_core.c:56-65`）；首页不响应 BACK（`gui_home.c:144-146`）。
- `Gui_Init` 先置 `s_current = NULL` 再进首页，保证首页 `on_exit` 不被错误调用（`gui_core.c:39-44`）。

## 三、绘制模型

- **整屏重绘 + 局部刷新，双模型共存**，没有脏矩形/缓冲。
  - 整屏：`Gui_Clear` → 全页重画，入口 `home_on_enter`（`gui_home.c:150`）、`set_draw_all`（`gui_settings.c:583`）、
    `Gui_Redraw`（`gui_core.c:82`）、`Resume_GuiTask`（`gui_task.c:107`）、方向切换后（`gui_settings.c:264,270`）。
  - 局部：只重画受影响卡片/行（Rel.0017 动效起：主界面焦点切换只重画标签+焦点框，设置页焦点切换只移动左侧焦点条），`home_move`、`set_focus_move`、
    `set_step`（`gui_settings.c:685`）、`set_draw_row`（`gui_settings.c:312`）。
  - 局部刷新的正确性依赖"先刷底色再画内容"的擦除区足够大：首页外扩 3px/2px（`gui_home.c:69-70`），
    设置页行外扩 2px（`gui_settings.c:348-349`）。焦点框或圆角参数变大时必须同步扩大擦除区。
- 绘制全部**异步入队**到 [lcd_draw_api](UserCode/Drivers/lcd_draw_api.md)：命令块池只有 16 块（`lcd_draw_api.c:17`），
  取块最多等 100ms（`lcd_draw_api.c:78`），超时**静默丢弃图元**（助手全部 `(void)` 忽略返回值）。
- 文字命令的字符串被拷进 48 字节块（`lcd_draw_api.c:18,99-106`），单条字符串 ≥48 字符会被截断。
- `Gui_RoundFrame` 每多 1px 线宽多发 1 条命令（`gui_core.c:104-111`），焦点框 thickness=2。

## 四、时间与任务时序

- `Gui_Tick` 不是严格 10ms：由 GuiTask 循环驱动（队列超时 10 tick + 处理耗时，`gui_task.c:79,88`），
  有按键时循环更快。设置页的 600ms 去抖 / 1200ms 提示条因此是"至少"这么久（`gui_settings.c:113-115`）。
- 时间比较一律用有符号差值：`gui_task.c:27`、`gui_settings.c:820,823`，不要改成 `now > deadline`。
- 从 APP 返回 GUI 后有 **1000ms 按键屏蔽窗口**（`gui_task.c:22`、`gui_task.c:104`），防止长按松手的 CLICK 二次进入。
- `Resume_GuiTask` 必须先清空 `KeyEventQueueHandle` 再恢复任务（`gui_task.c:101-106`）。
- 任务优先级：GuiTask=`osPriorityNormal`（`freertos.c:95`），IndevDetectTask=`osPriorityNormal4`（`freertos.c:109`，更高），
  LcdFlushTask=`osPriorityHigh1`（`freertos.c:81`，最高），PageSelectTask=`osPriorityHigh`（`freertos.c:88`）。
- 任务栈：GuiTask 512×4B、PageSelectTask 512×4B、IndevDetectTask 128×4B（`freertos.c:94,87,108`）。
- 队列深度：`KeyEventQueue` 8（`freertos.c:321`）、`BeezerQueue` 8（`freertos.c:324`）、`AppSwitchQueue` **1**（`freertos.c:315`）、
  `LcdMsgQueue` 48（`freertos.c:318`）。`Put` 失败一律静默丢弃。

## 五、设置项与硬件

- `Screen_ShowFlip` 语义取反：`0` = 反色开启（`gui_settings.c:181,225`、`InitTask.c:229-233`）。
  改这个字段前先读这两处。
- 蜂鸣器音量为 0 时**禁止**走 `(volume-1)/2` 的 CCR 计算，否则会溢出成 32767 使三极管常通发热：
  `IndevDetectTask.c:45-48`、`InitTask.c:212-224`、`gui_settings.c:234-239` 三处都有防护。
- 屏幕方向（旋转 / 左右翻转）只改 MADCTL 0x36（`ST7789.c:24-27`），改完必须 `Gui_Redraw()`（`gui_settings.c:264,270`）。
- 亮度下限 10：`InitTask.c:204`、`gui_settings.c:493`、滑条范围 10~100（`gui_settings.c:78`）；休眠时强制 10%（`SensorTask.c:146`）。
- 亮度写入是"目标值 + 2ms 一步渐变"（`SwitchManager.c:30-50`），不是立即跳变。
- `DDS_SwapDac` 只在值真正变化时才调 `WaveGen_ApplyDacSwap()`（`gui_settings.c:246-249`），避免停止输出。
- 风扇启转/满速温度两条滑条互不约束（`gui_settings.c:89-90`），间距兜底在 `SensorTask.c:101-103`。

## 六、参数落盘

- 保存去抖 600ms、失败重试 3000ms、提示 1200ms（`gui_settings.c:113-115`）；每次改动都重置 `s_save_due`（`gui_settings.c:561-564`）。
- 离开设置页立即落盘且**忽略返回值**（`gui_settings.c:812-815`）。
- 恢复默认成功后必须清脏位（`gui_settings.c:519`），否则去抖会重复写盘。
- `UserParam_ResetCalibrationDefaults` 只恢复 `0..DMM_Res_R2K`（`UserDefineManage.c:178,591`），
  不影响屏幕 / 蜂鸣器 / 风扇 / 方向设置。
- 所有 `UserParam_SaveAllValues` 走参数互斥锁（`UserDefineManage.c:563-569`），不要在持有 IIC 锁时调用。

## 七、外设与总线

- 设备信息页探测 I2C 必须持锁：I2C1 用 `IIC1_MutexHandle`，I2C3 用 `IIC3_MutexHandle`，均 `osWaitForever`
  （`gui_diag.c:45-58`）。
- 设置页直接操作 `htim9` CH1（蜂鸣器 CCR，`gui_settings.c:235,238,504`）与 `LCD_WR_CMD`（`gui_settings.c:227,229,497`）。
- GUI 目录所有函数都只能在任务上下文调用（内部会阻塞取命令块），禁止放进 ISR。

## 八、动效（Rel.0017）

- 动画状态一律用 `GuiAnim_t`（`gui_anim.c/.h`），进度由 `osKernelGetTickCount()` 时间戳计算，**不得逐帧累加**；`Gui_Tick` 周期不是严格 10ms。
- 主界面焦点框只做 `GUI_COL_ACCENT ↔ GUI_COL_BG` 的颜色淡出/淡入，**不跨卡片滑动、不重画图标**：擦除边界只能落在卡片外圈的背景区，否则会破坏图标/文字。快速移动时先擦两个过渡框再重新开始（retarget），不要排队。
- 设置页焦点指示是左侧 x=2..5 的 4×32px 竖条（`gui_settings.c` `set_draw_focus_bar`），动画帧只擦/画该竖条；竖条不得超出 `SET_ROW_X0=8` 左侧空白，否则擦除会破坏行卡片内容。滚动/整屏重绘时直接停表并画最终位置。
- 整屏重绘、离开页面、方向/颜色翻转后必须停止/重置动画状态；动画完成帧必须绘制最终颜色/位置，不能依赖下一帧。
- 动画每帧仍走现有阻塞式 `lcd_draw_*`；命令池仍只有 16 块，若后续实测动画背压影响按键，优先加“非阻塞/丢帧”发送接口，而不是加大命令池或阻塞等待。
- 安全相关提示（DPS 保护、故障、初始化错误）不得加入场延迟动画。
- **滑条/开关动画必须用 `Gui_SliderState` / `Gui_SwitchState`（0~1000）**：`Gui_Slider` / `Gui_Switch` 只是终态薄包装（`gui_core.c`）。每帧只重画控件本体的轨道+填充或胶囊+滑块，不要为了动画重画整行；控件动画同一时刻只保留一个（`gui_settings.c` `s_ctrl_anim`）。
- **弹层打开/关闭动画**（`gui_settings.c` `s_popup_anim` / `s_confirm_anim`）：打开 0→1000、关闭从当前进度→0（200ms、20ms/步）；关闭期间 `set_popup_closing`/`s_confirm_closing` 会挡住 `set_on_key`，淡出结束才执行 `*_close_apply` 并重绘整页。`set_repaint`/`set_draw_all` 必须先停动画再画终态面板，不要留下活动动画在下一 tick 覆盖新画面。
- **Toast 动画**：入场/退场 150ms（20ms/步）；`set_draw_toast()` 必须按 `s_toast_progress` 画，不能直接画终态；淡出结束才清 `s_toast_on` 并整屏恢复底层。Toast tick 在 popup/confirm 打开且无动画时需补画覆盖层终态，保持“body → toast → popup/confirm”的遮挡顺序。
- **列表滚动动画**：160ms、40ms/步，每帧重绘所有可见行（含焦点条/toast/覆盖层）；命令量远高于单个控件，若上板实测卡顿优先减少帧数/拉长 step。新的按键必须先 `set_scroll_finish` 落到终态再处理；中间偏移下顶部/底部被裁的行必须按 `set_row_height` 裁切（标题行留 `GUI_COL_BG`、不画被裁文字），禁止在屏幕外写图元。
- **滚动帧禁止整块刷底色**：必须使用 `set_draw_body_scroll`（`set_draw_body_impl(false)`），只清左侧焦点条列 + top/bottom 各 4px；卡片行不再先清整行背景，只清上方 4px 缝隙后直接画圆角卡片覆盖旧内容；否则每帧 `Gui_Fill(0,36,319,239,BG)` 会造成明显整屏闪暗（上板反馈的闪烁根因）。
- **数字编辑光标闪烁**（DPS `dps_digit_cursor_tick` / AWG `awg_digit_cursor_tick`）：250ms 周期，进入编辑页/切换数位重置为点亮；擦除色必须等于该页背景色（DPS 0x29a7、AWG `COLOR_PARAM_BG`），否则会留下亮线/暗块。AWG 任务队列等待必须是 20ms 级超时（用于驱动闪烁），不能为 0 也不能是 `osWaitForever`。

## 九、APP 动效统一约定（Phase 4）

- **每个 APP 在自身主循环用 `osKernelGetTickCount()` 驱动动画 tick**（DPS/AWG/DSO/DMM/PD/校准），不在按键处理里逐帧画；动画帧只重画发生变化的旧/新两个小元素，禁止整屏/整行擦除。
- **选择/焦点/选中高亮动画**（DPS 焦点框与快速设置项、AWG 参数焦点框、DSO 设置项、DMM 模式框、PD 档位块、校准卡片边框）在新选择到来时先 `finish` 上一段动画再重开；全页重绘/恢复页面时 `stop`；值变化时先停表再静态重画，避免半透明色覆盖新值或旧高亮残留。
- **尺寸/颜色必须来自源码常量**：DSO `0xf3c0/0xffff/0x1082`、DMM `0x3c38/0x1908/0x21aa/0xffff/0x8c51`、PD `PD_COL_ACC/PD_COL_CHIP/PD_COL_DIM`、校准 `0xe22c/0x21aa`；改 UI 配色时同步改动画端点，不要另抄一份临时颜色。
- **安全/保护/故障提示不以动画为前置条件**：DPS 保护、电源故障、初始化错误必须立即显示；动画不得抢在这些提示上屏之前执行。
- **状态/告警文字立即更新**：PD 状态行等文字必须立即换成新状态，只允许文字颜色做过渡；DMM 自动量程提示只脉冲量程框文字/边框（150ms），不改读数与切档时序。
- **过渡不是状态**：动画只改变绘制颜色/位置，不得改写 `s_sel`、`current_option`、`dso_current_setting`、`CAL_current_page` 等逻辑状态；这些状态仍由按键处理同步更新。
- **关键提示首帧优先**：DPS 保护框先完整画保护码/说明/警示条，之后才启动上下 2px 边线高亮淡出；禁止把保护框做成滑入或任何延迟首帧的动画。AWG 预览同理，先画新图，只在预览框外围做边线淡出，不覆盖图像。
- **忙碌动画不能靠阻塞等待自动出帧**：校准长等待必须用 `Cal_BusyDelay`（内部 `Cal_BusyTick`），`Cal_BusyStart/Stop` 成对；停止/整页重画/回主菜单前停止 busy 与 progress，避免 spinner/进度条残留。progress 条只画在提示框底部 y=184..185，不压提示文字。
