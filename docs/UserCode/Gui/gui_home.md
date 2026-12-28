# gui_home（gui_home.c）

> 组件文档 | 代码行数：162 | 最后核对：`bd51f29`

## 一、总作用

主界面（APP 选择页）：2 行 4 列共 8 个图标卡片 + 焦点框（带淡出/淡入过渡），布局沿用原 LVGL 界面。
上键/下键（编码器左右转）移动焦点，SET（编码器单击）根据卡片类型发出切换 APP 请求、或用 `Gui_Navigate`
进入设置页/关于页。它是整个 GUI 的唯一根页面，`Gui_Init` 与 `Gui_Back` 栈空兜底都直接引用它。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `gui_screen_home` | `const GuiScreen` | `gui.h:93`，定义 `gui_home.c:242` | 页面单例：`on_enter`/`on_exit`/`on_key`/`on_tick`/`on_draw` 五个回调全实现 |
| `s_tiles[8]` | **static** `const HomeTile_t` | `gui_home.c:42` | 8 张卡片的图标/文字/动作/目标 APP |
| `s_cursor` | **static** `uint8_t` | `gui_home.c:53` | 焦点索引 0~7；跨"进设置页再返回"保持 |
| `s_focus_anim` / `s_focus_anim_active` / `s_focus_anim_from/to` | **static** | `gui_home.c:61-64` | 焦点框淡入淡出动画状态；图标/文字在动画中不重画 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t home_tile_x(uint8_t index)` | `gui_home.c:55` | `10 + (index%4)*76`，列起点 10/86/162/238 |
| `static uint16_t home_tile_y(uint8_t index)` | `gui_home.c:59` | `50 + (index/4)*93`，第 1 行 y=50、第 2 行 y=143 |
| `static void home_draw_focus_ring(uint8_t index, uint16_t color)` | `gui_home.c:74` | 只画/擦一枚 2px 圆角焦点框；擦除时传入 `GUI_COL_BG`，因为框只落在卡片外圈背景上 |
| `static void home_draw_label(uint8_t index, bool focused)` | `gui_home.c:84` | 只擦并重画标签条（`y+62..y+81`），焦点切换时用它替代整块重画，避免再次读取图标 |
| `static void home_draw_tile(uint8_t index, bool focused)` | `gui_home.c:98` | 整屏/局部重画一张卡：擦 `(x-3,y-3)`~`(x+62,y+84)`，画 56×56 图标与标签，focused 时画焦点框 |
| `static void home_draw(void)` | `gui_home.c:114` | 整屏重绘：先停掉焦点动画 → `Gui_Clear` → 标题 → 分隔线 → 循环 `home_draw_tile`；P0-07 起标题右侧按 `Init_WarnFlags` 画黄色 `!` |
| `static void home_activate(void)` | `gui_home.c:95` | 按当前卡片动作分派：SETTINGS → `Gui_Navigate(&gui_screen_settings)`；ABOUT → `Gui_Navigate(&gui_screen_about)`；APP → `osMessageQueuePut(AppSwitchQueueHandle, &app, 0, 10)`（10 tick 超时） |
| `static void home_focus_anim_cancel(void)` | `gui_home.c:153` | 动画中途再移动时，用背景色擦掉旧/新两个过渡框并停表 |
| `static void home_focus_anim_start(uint8_t from, uint8_t to)` | `gui_home.c:164` | 启动 200ms、25ms/步的焦点框淡出/淡入（`HOME_FOCUS_ANIM_MS`） |
| `static void home_move(int8_t delta)` | `gui_home.c:172` | 焦点环形移动；只重画旧/新标签文字并启动焦点框过渡，不再重画图标；无变化直接返回 |
| `static void home_on_key(GuiKey_t key)` | `gui_home.c:192` | UP/LEFT→-1，DOWN/RIGHT→+1，ENTER→`home_activate`，BACK→空操作（首页不响应返回） |
| `static void home_on_enter(void)` | `gui_home.c:211` | 钳 `s_cursor`（保险）后 `home_draw()` 整屏重绘；从设置/关于返回时保留原焦点位置 |
| `static void home_on_exit(void)` | `gui_home.c:218` | 停止并清除焦点框动画状态 |
| `static void home_on_tick(uint32_t now_ms)` | `gui_home.c:223` | 推进焦点框动画：旧框 accent→BG，新框 BG→accent；完成帧后清活动标志 |

### 3.1 卡片表（`gui_home.c:42-51`）

| 索引 | 图标 | 文字 | 动作 | 目标 |
|---|---|---|---|---|
| 0 | `img_dy_56x56` | 电源 | APP | `APP_POWER` |
| 1 | `img_sbq_56x56` | 示波器 | APP | `APP_DSO` |
| 2 | `img_bxfsq_56x56` | 信号源 | APP | `APP_AWG` |
| 3 | `img_wyb_56x56` | 万用表 | APP | `APP_DMM` |
| 4 | `img_pd_56x56` | PD | APP | `APP_PD` |
| 5 | `img_jiaozhun_56x56` | 校准 | APP | `APP_CAL` |
| 6 | `img_sz_56x56` | 设置 | SETTINGS | — |
| 7 | `img_xinxi_56x56` | 关于 | ABOUT | — |

## 四、依赖关系

- 依赖：[gui_core](gui_core.md)（绘制助手、`Gui_Navigate`）、[gui_settings](gui_settings.md)/[gui_about](gui_about.md)（页面单例）、
  `images.h`（8 个图标）、`ui_fonts.h`（`ui_title`/`ui_text`）、`os_handles.h`（`AppSwitchQueueHandle`）、
  `UserTask.h`（`AppListType`）、[gui_anim](gui_anim.md)（焦点框淡入淡出）
- 被依赖：[gui_core](gui_core.md)（`Gui_Init`/`Gui_Back` 兜底）、[GuiTask](../Task/GuiTask.md)（经屏栈间接驱动）、
  [PageSelectTask](../Task/PageSelectTask.md)（消费它发出的切换请求）

## 五、约束与陷阱

- **`HOME_TILE_NUM` 必须与 `s_tiles` 实际条目数一致**（`gui_home.c:27` 与 `gui_home.c:42`）：
  `s_tiles` 没有用 `sizeof` 推导长度，少拷一张卡片就会越界读 Flash。增删卡片时两处都要改。
- **`home_move` 现在只重画标签和焦点框**：不再重画 56×56 图标；前提仍是卡片互不重叠（`HOME_COL_STEP=76 > 60+6`、`HOME_ROW_STEP=93 > 82+6`），否则焦点框淡出时擦到邻卡内容。
- **焦点框动画只允许改边框颜色，不允许跨卡片滑动**：框只占卡片外圈背景区；如果将来把框线加粗/圆角外扩或移动路径经过图标，背景色擦除会破坏图标/文字。
- **快速按键会 retarget**：动画中途再移动时 `home_focus_anim_cancel` 用背景色擦掉两个过渡框后，从当前焦点重新开始；不要改成排队，否则会出现拖尾/延迟。
- **`home_draw_tile` 的擦除区固定为 `x-3 .. x+W+2`、`y-3 .. y+H+2`**（`gui_home.c:69-70`），正好覆盖 2px 焦点框
  外扩的 2px；调大 `GUI_COL_ACCENT` 焦点框线宽或圆角外扩都会留下残影。
- **首页不响应 `GUI_KEY_BACK`**（`gui_home.c:144-146`）：MODE 键在首页什么也不做，这是唯一"返回无效"的页面。
- 切换 APP 用的是**非阻塞 10 tick** 的 `osMessageQueuePut`（`gui_home.c:109`），返回值被 `(void)` 丢弃；
  `AppSwitchQueueHandle` 深度只有 1，连按两次只会切一次。
- 图标来自外部 Flash 的图片资源（`images.h`），`lcd_draw_image` 读不到资源会静默不画。
- 焦点位置只存在 RAM，掉电复位后回到索引 0（电源）。

## 六、待确认

- `home_on_enter` 里的 `s_cursor >= HOME_TILE_NUM` 判断（`gui_home.c:151`）在当前代码下永远不会成立
  （`home_move` 已经取模），属于防御性代码留下的死分支。
- `s_tiles` 的 `label` 字段全部是 UTF-16/UTF-8 中文常量，需确认 `ui_text`（16x20 中文+ASCII 字库）收录了
  "电源/示波器/信号源/万用表/校准/设置/关于"这 8 个词的全部汉字，否则会按 0.7 倍宽前进导致错位。
