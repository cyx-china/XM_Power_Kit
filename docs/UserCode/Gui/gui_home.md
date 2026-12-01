# gui_home（gui_home.c）

> 组件文档 | 代码行数：162 | 最后核对：`bd51f29`

## 一、总作用

主界面（APP 选择页）：2 行 4 列共 8 个图标卡片 + 焦点框，布局沿用原 LVGL 界面。
上键/下键（编码器左右转）移动焦点，SET（编码器单击）根据卡片类型发出切换 APP 请求、或用 `Gui_Navigate`
进入设置页/关于页。它是整个 GUI 的唯一根页面，`Gui_Init` 与 `Gui_Back` 栈空兜底都直接引用它。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `gui_screen_home` | `const GuiScreen` | `gui.h:93`，定义 `gui_home.c:157` | 页面单例：`on_enter`/`on_key`/`on_draw` 三个回调，`on_exit` 与 `on_tick` 未指定（NULL） |
| `s_tiles[8]` | **static** `const HomeTile_t` | `gui_home.c:42` | 8 张卡片的图标/文字/动作/目标 APP |
| `s_cursor` | **static** `uint8_t` | `gui_home.c:53` | 焦点索引 0~7；跨"进设置页再返回"保持 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t home_tile_x(uint8_t index)` | `gui_home.c:55` | `10 + (index%4)*76`，列起点 10/86/162/238 |
| `static uint16_t home_tile_y(uint8_t index)` | `gui_home.c:59` | `50 + (index/4)*93`，第 1 行 y=50、第 2 行 y=143 |
| `static void home_draw_tile(uint8_t index, bool focused)` | `gui_home.c:64` | **局部刷新**一张卡片：先用 `GUI_COL_BG` 擦掉 `(x-3,y-3)`~`(x+62,y+84)` 整块（含焦点框外扩区，防止残影），再 `lcd_draw_image` 画 56×56 图标、`Gui_TextCenter` 画标签（`y+64`，焦点时主题蓝、否则次级灰），focused 时再画 2px 主题蓝圆角焦点框 |
| `static void home_draw(void)` | `gui_home.c:83` | 整屏重绘：`Gui_Clear` → 标题 "XM Power Kit"（y=5，`ui_title`，标题蓝）→ 分隔线 y=34 → 循环 `home_draw_tile` |（P0-07 起：若 `Init_WarnFlags` 非零，标题右侧 `gui_home.c:91` 再画一个黄色 `!`）
| `static void home_activate(void)` | `gui_home.c:95` | 按当前卡片动作分派：SETTINGS → `Gui_Navigate(&gui_screen_settings)`；ABOUT → `Gui_Navigate(&gui_screen_about)`；APP → `osMessageQueuePut(AppSwitchQueueHandle, &app, 0, 10)`（10 tick 超时） |
| `static void home_move(int8_t delta)` | `gui_home.c:115` | 焦点环形移动（`+delta` 后按 8 取模并处理负数），只重画旧卡与新卡两张；无变化直接返回 |
| `static void home_on_key(GuiKey_t key)` | `gui_home.c:131` | UP/LEFT→-1，DOWN/RIGHT→+1，ENTER→`home_activate`，BACK→空操作（首页不响应返回） |
| `static void home_on_enter(void)` | `gui_home.c:150` | 钳 `s_cursor`（保险）后 `home_draw()` 整屏重绘；从设置/关于返回时保留原焦点位置 |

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
  `UserTask.h`（`AppListType`）
- 被依赖：[gui_core](gui_core.md)（`Gui_Init`/`Gui_Back` 兜底）、[GuiTask](../Task/GuiTask.md)（经屏栈间接驱动）、
  [PageSelectTask](../Task/PageSelectTask.md)（消费它发出的切换请求）

## 五、约束与陷阱

- **`HOME_TILE_NUM` 必须与 `s_tiles` 实际条目数一致**（`gui_home.c:27` 与 `gui_home.c:42`）：
  `s_tiles` 没有用 `sizeof` 推导长度，少拷一张卡片就会越界读 Flash。增删卡片时两处都要改。
- **`home_move` 只刷两张卡片，前提是卡片互不重叠**：`HOME_COL_STEP=76 > HOME_TILE_W+外扩`（60+6=66），
  `HOME_ROW_STEP=93 > HOME_TILE_H+外扩`（82+6=88）。改布局时必须保持"步长 − 卡尺寸 ≥ 6"，否则焦点框会残留。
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
