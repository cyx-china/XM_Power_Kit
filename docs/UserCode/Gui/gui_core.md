# gui_core（gui_core.c）

> 组件文档 | 代码行数：202 | 最后核对：`bd51f29`

## 一、总作用

它是自研 GUI 框架的"内核"：维护 `s_current` / `s_stack[]` 屏栈，实现页面切换（`Gui_Navigate`）、
返回（`Gui_Back`）、按键分发（`Gui_Dispatch`）、周期回调（`Gui_Tick`）和重绘请求（`Gui_Redraw`），
并提供 11 个绘制助手——每个助手只是把参数打包后投递到 [lcd_draw_api](../Drivers/lcd_draw_api.md)
的命令队列，真正上屏由 LcdFlushTask 完成。它**不含任何页面内容**，也不直接访问 UserParam 或外设。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Gui_Init` | 函数 | `gui.h:66` | 清屏、复位屏栈、进入首页；被 `Start_GuiTask` 调用一次 |
| `Gui_Dispatch` | 函数 | `gui.h:67` | 按键入口；由 GuiTask 主循环调用 |
| `Gui_Tick` | 函数 | `gui.h:68` | 周期入口；由 GuiTask 主循环每轮调用 |
| `Gui_Navigate` | 函数 | `gui.h:69` | 压栈进入新页面 |
| `Gui_Back` | 函数 | `gui.h:70` | 弹栈返回 |
| `Gui_Redraw` | 函数 | `gui.h:71` | 当前页面整屏重绘 |
| `Gui_Clear` … `Gui_Switch` | 函数 | `gui.h:74-91` | 11 个绘制助手，见 3.2 |

跨文件可见全局变量：**无**。屏栈状态全部 `static`：

| 变量 | 位置 | 含义 |
|---|---|---|
| `s_current` | `gui_core.c:14` | 当前页面指针（只读，指向 `const GuiScreen`） |
| `s_stack[GUI_STACK_DEPTH]` | `gui_core.c:15` | 返回栈，存"父页面指针" |
| `s_depth` | `gui_core.c:16` | 已用栈深 |

## 三、函数表

### 3.1 框架核心

| 函数 | 位置 | 作用 |
|---|---|---|
| `static gui_activate(const GuiScreen *screen)` | `gui_core.c:18` | 统一的切换收尾：同页只调 `on_draw`；否则先调旧页 `on_exit`、换 `s_current`、再调新页 `on_enter`（`on_enter` 为 NULL 时改调 `on_draw`）。`screen` 为 NULL 直接返回，**不改变任何状态** |
| `Gui_Init(void)` | `gui_core.c:39` | `s_depth=0`、`s_current=NULL` → `Gui_Clear(GUI_COL_BG)` 投递整屏清色 → 进入 `gui_screen_home` |
| `Gui_Navigate(const GuiScreen *screen)` | `gui_core.c:46` | 把**当前页**（可能为 NULL）压栈后进入新页。深度未满才压栈，满了**静默不压**仍会切换——此时 `Gui_Back` 会少返回一层 |
| `Gui_Back(void)` | `gui_core.c:56` | 循环弹栈，跳过 NULL 帧，找到第一个非 NULL 的父页就 `gui_activate` 并返回；整个栈都是 NULL 则回首页 `gui_screen_home` |
| `Gui_Dispatch(GuiKey_t key)` | `gui_core.c:67` | `key==GUI_KEY_NONE` 或 `s_current==NULL` 直接丢弃；否则同步调 `s_current->on_key(key)`。（文件范围为界，不在 ISR 中调用） |
| `Gui_Tick(uint32_t now_ms)` | `gui_core.c:76` | 同步调 `s_current->on_tick(now_ms)`；`now_ms` 由调用方取 `osKernelGetTickCount()`。目前主界面与设置页用 `on_tick` 做焦点/控件/保存/提示条等动画与计时 |
| `Gui_Redraw(void)` | `gui_core.c:82` | 同步调 `s_current->on_draw()`。**注意它是同步执行的**：在 `Resume_GuiTask` 里调用时 GUI 任务刚恢复，重绘由 GUI 任务自己跑完 |

### 3.2 绘制助手（全部只入队，不等待上屏）

| 函数 | 位置 | 作用 |
|---|---|---|
| `Gui_Clear(uint16_t color)` | `gui_core.c:89` | → `lcd_draw_clear_screen`，整屏填色 |
| `Gui_Fill(x1,y1,x2,y2,color)` | `gui_core.c:93` | → `lcd_draw_rect(..., is_filled=1)`，实心矩形；页面里被当作"擦除一块"广泛使用 |
| `Gui_RoundFill(x1,y1,x2,y2,r,color)` | `gui_core.c:97` | → `lcd_draw_round_rect(..., 1)` 实心圆角矩形（卡片底） |
| `Gui_RoundFrame(x1,y1,x2,y2,r,color,thickness)` | `gui_core.c:101` | 循环 `thickness` 次，每次向内缩 1px、半径减 1，投递**空心**圆角矩形；内缩到空时提前 break。一次调用会**产生 thickness 条命令**（焦点框 thickness=2 → 2 条） |
| `Gui_Line(x1,y1,x2,y2,color)` | `gui_core.c:114` | → `lcd_draw_line` |
| `Gui_TextWidth(const char *text, const FontInfo *font)` | `gui_core.c:120` | 纯计算，不入队。规则：`'.'` 记为 `font_width*6/10+1`；ASCII 记 `font_width`；UTF-8 多字节字符**按一个字形**记 `font_width` 并按首字节跳 2/3/4 字节。`text` 或 `font` 为 NULL 返回 0 |
| `Gui_Text(x,y,text,font,color,bg)` | `gui_core.c:150` | `text` 为 NULL 或空串直接返回（不发命令）；否则 `lcd_draw_string(x,y,text,font,color,bg,spacing=0)`。字符串会被 [lcd_draw_api](../Drivers/lcd_draw_api.md) 拷进 48 字节命令块，超过 47 字符被截断 |
| `Gui_TextCenter(cx,y,text,font,color,bg)` | `gui_core.c:158` | `x = cx - Gui_TextWidth/2`（下溢时钳 0）后调 `Gui_Text` |
| `Gui_TextRight(x_right,y,text,font,color,bg)` | `gui_core.c:165` | `x = x_right - Gui_TextWidth`（下溢时钳 0）后调 `Gui_Text` |
| `Gui_SliderState(x1,y,w,h,state_permille,track,fill)` | `gui_core.c:174` | 状态 0~1000 的进度条：先画满轨道圆角矩形，再按 `w*state/1000` 画填充；填充宽度 `< h` 时强制等于 `h`（至少露出圆头），并钳到不超过 `w` |
| `Gui_Slider(x1,y,w,h,percent,track,fill)` | `gui_core.c:197` | `percent` 钳到 0~100 后转发 `Gui_SliderState(percent*10)`；行为与旧接口一致 |
| `Gui_SwitchState(x,y,w,h,state_permille)` | `gui_core.c:207` | 状态 0~1000：胶囊颜色在 off=RGB(42,58,94) 与主题蓝间插值，白色滑块圆心从左/右端点按状态插值 |
| `Gui_Switch(x,y,w,h,on)` | `gui_core.c:224` | 转发 `Gui_SwitchState(on?1000:0)` |

## 四、依赖关系

- 依赖：[lcd_draw_api](../Drivers/lcd_draw_api.md)（`lcd_draw_clear_screen` / `lcd_draw_rect` /
  `lcd_draw_round_rect` / `lcd_draw_line` / `lcd_draw_string` / `lcd_draw_circle`）、`font.h`、
  [gui_anim](gui_anim.md)（`Gui_SwitchState` / `Gui_SliderState` 的颜色/坐标插值）
- 被依赖：[GuiTask](../Task/GuiTask.md)（`Gui_Init`/`Gui_Dispatch`/`Gui_Tick`/`Gui_Redraw`）、
  [gui_home](gui_home.md)、[gui_settings](gui_settings.md)、[gui_about](gui_about.md)、[gui_diag](gui_diag.md)（全部绘制助手 + `Gui_Navigate`/`Gui_Back`）

### 4.1 完整按键调用链（跨组件）

```
物理按键/编码器
  └─ IndevDetectTask 每 10ms: Key_Scan() / Encoder_Scan()        IndevDetectTask.c:66-67
       └─ osMessageQueuePut(KeyEventQueueHandle, &msg,0,0)        Keys.c:91,108,124 / Encoder.c:106,120,132,227
            （队列深度 8，满则丢弃，见 Core/Src/freertos.c:321）
  └─ 谁在消费 KeyEventQueueHandle？
       ├─ RunningApp == APP_HOME → GuiTask 循环里 Get(…,10ms)  → gui_from_event → Gui_Dispatch
       └─ 其它 APP → 各 APP 自己的 Get → 自己的界面函数（不经 Gui_Dispatch）
  └─ Gui_Dispatch(key) → s_current->on_key(key) → 页面改状态 + 调绘制助手
  └─ 绘制助手 → lcd_draw_send_cmd → 空闲块池(16) → LcdMsgQueueHandle → LcdFlushTask → ST7789/FSMC
```

GUI 自己的分发路径：`gui_task.c:79-85` → `gui_from_event`（`gui_task.c:31`）→ `Gui_Dispatch`（`gui_core.c:67`）→
页面 `on_key`。同一时刻只有一个消费者：PageSelectTask 切到其它 APP 时会先
`Suspend_GuiTask`（`PageSelectTask.c:74`），`Suspend_IndevDetectTask` 停扫描，APP 的 Resume 再重新开扫描。

## 五、约束与陷阱

- **屏栈深度 = 4**（`gui_core.c:12` `GUI_STACK_DEPTH`）。栈满时 `Gui_Navigate` 不压栈但仍然切页
  （`gui_core.c:50-53`），返回层级会丢失。当前页面拓扑最深是
  首页 → 关于 → 设备信息（3 层），设置页从首页直达（2 层），还有富余。
- **屏栈内存占用极小**：`s_stack` 是 4 个指针（STM32 为 32 位 → 16 字节）+ `s_current` 4 字节 +
  `s_depth` 1 字节，合计约 **21 字节 .bss**；页面结构体本身是 `const`，在 Flash。
- `Gui_Navigate` 重复进入同一页会正常压栈，但 `gui_activate` 判定 `s_current == screen` 时**只重绘不压 onChange**，
  即"自己跳自己"不会触发 `on_exit`/`on_enter`——重入初始化必须自己写在 `on_draw` 里。
- `Gui_RoundFrame` 的 `x1+i >= x2-i` 判断用的是**内缩后的开区间**，thickness 过大时循环提前结束，
  不会画出越界矩形；但它对每次内缩都发一条命令，thickness 拉大直接推高命令块消耗。
- 命令块池只有 **16 块**（`lcd_draw_api.c:17` `LCD_CMD_BLOCK_NUM`），取不到块会最多等 `LCD_CMD_WAIT_MS`=100ms
  （`lcd_draw_api.c:78`），超时**静默丢弃该图元**（返回 `osErrorNoMemory`，助手全部 `(void)` 忽略返回值）。
  一次整屏重绘（如设置页 `set_draw_all`）命令数远超 16，靠 LcdFlushTask（`osPriorityHigh1`，高于 GUI 任务
  的 `osPriorityNormal`）持续回收来流动；**禁止在 GUI 任务里再加入长时间阻塞**，否则会大量丢图元。
- `Gui_TextWidth` 与 graphics.c 的实际步进**并不完全一致**：未收录字形的实际步进是
  `font_width*7/10` 左右（`graphics.c:880`），而 `Gui_TextWidth` 仍按 `font_width` 估。用中文字库显示
  未收录的 ASCII 时居中/右对齐会偏右。参见第六节。
- 所有助手都假定 `x1<=x2, y1<=y2`，没有内部交换；传反会得到空矩形或异常结果。
- 本文件不可在中断中调用：`lcd_draw_send_cmd` 内部会 `osMessageQueueGet` 阻塞等待。

## 六、待确认

- `Gui_SliderState` 的 `fill_w` 已额外钳到不超过 `w`（解决旧注释里 `h>w` 时绘制到轨道外的问题）。
- **动画控件必须用 `Gui_SliderState` / `Gui_SwitchState`**：按整数 percent 或 bool 重画只能得到终态；状态版才能逐帧插值。
- `Gui_RoundFrame` 若 `x1 < i`（`i` 为 thickness 循环变量）时 `x1+i` 仍正确，但 `x2-i < 0` 的 `uint16_t`
  下溢没有被防护；页面里焦点框 x1 最小为 6（`SET_ROW_X0-2`），实际安全。
- 文件头注释声称"约 10ms 一次"的 `on_tick`，实际周期是 GuiTask 循环周期：队列 10ms 超时 + 处理时间，
  有按键时会更短。见 [GuiTask](../Task/GuiTask.md)。
