# gui（gui.h）

> 组件文档（目录型） | 代码行数：98 | 最后核对：`bd51f29`

## 一、总作用

`gui.h` 是自研轻量 GUI 框架（替代 LVGL）的唯一总入口，声明了整个 Gui 目录对外暴露的全部符号：
页面描述结构 `GuiScreen`、框架 API（屏栈 / 按键分发 / 重绘）、按键事件枚举 `GuiKey_t`、
配色宏、绘制助手 API，以及四个页面单例的 `extern` 声明。
它不定义任何数据，被 `gui_core.c`、`gui_home.c`、`gui_settings.c`、`gui_about.c`、`gui_diag.c`、
`gui_task.c` 共同包含；所有绘制最终只落到 [lcd_draw_api](../Drivers/lcd_draw_api.md) 的命令队列，
不依赖任何第三方 GUI 库（`gui.h:10-11`）。

## 二、对外接口

### 2.1 页面结构 GuiScreen

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `GuiScreen` | 结构体 typedef | `gui.h:57` | 一个页面（界面）的 5 个回调；页面以 `const GuiScreen` 单例形式存在，框架只存指针，不拷贝 |
| `.on_enter` | 成员 `void (*)(void)` | `gui.h:58` | 切换到本页后调用；可为 NULL（NULL 时框架改调 `on_draw`，见 `gui_core.c:32-36`） |
| `.on_exit` | 成员 `void (*)(void)` | `gui.h:59` | 离开本页之前调用；可为 NULL |
| `.on_key` | 成员 `void (*)(GuiKey_t)` | `gui.h:60` | 按键回调；可为 NULL |
| `.on_tick` | 成员 `void (*)(uint32_t now_ms)` | `gui.h:61` | 周期回调，约 10ms 一次（即 GuiTask 每轮一次），可为 NULL；目前主界面（焦点框动画）与设置页（去抖/提示/焦点条）实现 |
| `.on_draw` | 成员 `void (*)(void)` | `gui.h:62` | 整屏重绘本页；`Gui_Redraw`/`Gui_Init` 都打到它 |

> 注意：结构体是**按位置**定义的普通 struct，页面里用指定初始化器（`.on_enter = ...`）赋值，
> 新增成员只能在末尾追加，否则会悄悄改变已有页面的回调映射（`gui_home.c:157-162`、
> `gui_settings.c:829-835`、`gui_about.c:58-64`、`gui_diag.c:165-171` 四处初始化器写法不一致：
> home/settings 未写 `.on_tick`，about/diag 写了 `= NULL`）。

### 2.2 按键事件 GuiKey_t

| 符号 | 值 | 声明位置 | 说明 |
|---|---|---|---|
| `GUI_KEY_NONE` | 0 | `gui.h:47` | 无事件；`Gui_Dispatch` 收到它直接返回 |
| `GUI_KEY_UP` | 1 | `gui.h:48` | 物理上键（导航态 = 上一个） |
| `GUI_KEY_DOWN` | 2 | `gui.h:49` | 物理下键（导航态 = 下一个） |
| `GUI_KEY_LEFT` | 3 | `gui.h:50` | 编码器左转（编辑态 = 减） |
| `GUI_KEY_RIGHT` | 4 | `gui.h:51` | 编码器右转（编辑态 = 加） |
| `GUI_KEY_ENTER` | 5 | `gui.h:52` | SET / 编码器单击 |
| `GUI_KEY_BACK` | 6 | `gui.h:53` | MODE（单击或长按首次触发） |

`GUI_KEY_NONE = 0` 显式赋值，`gui_task.c:81` 用它做"是否有有效事件"的判据。

### 2.3 框架 API

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Gui_Init` | 函数 | `gui.h:66` | 清屏 + 复位屏栈 + 进入首页；由 `Start_GuiTask` 在启动时调用一次 |
| `Gui_Dispatch` | 函数 | `gui.h:67` | 把按键交给当前页面 `on_key` |
| `Gui_Tick` | 函数 | `gui.h:68` | 把 `now_ms` 交给当前页面 `on_tick`；GuiTask 每轮（10ms 超时）调用 |
| `Gui_Navigate` | 函数 | `gui.h:69` | 压栈并进入新页面 |
| `Gui_Back` | 函数 | `gui.h:70` | 弹栈返回；栈空回首页 |
| `Gui_Redraw` | 函数 | `gui.h:71` | 请求当前页面整屏重绘 |

### 2.4 绘制助手

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Gui_Clear` | 函数 | `gui.h:74` | 整屏清色 |
| `Gui_Fill` | 函数 | `gui.h:75` | 实心矩形 |
| `Gui_RoundFill` | 函数 | `gui.h:76` | 实心圆角矩形 |
| `Gui_RoundFrame` | 函数 | `gui.h:77` | 空心圆角矩形，`thickness` 圈 |
| `Gui_Line` | 函数 | `gui.h:79` | 直线 |
| `Gui_TextWidth` | 函数 | `gui.h:81` | 估算字符串像素宽度（与 graphics.c 的步进规则对齐） |
| `Gui_Text` | 函数 | `gui.h:82` | 左对齐文字 |
| `Gui_TextCenter` | 函数 | `gui.h:84` | 以 cx 为中心的水平居中文字 |
| `Gui_TextRight` | 函数 | `gui.h:86` | 右对齐文字 |
| `Gui_Slider` | 函数 | `gui.h:89` | 进度条（轨道 + 填充 + 圆头） |
| `Gui_Switch` | 函数 | `gui.h:91` | 胶囊开关 |
| `Gui_SliderState` | 函数 | `gui.h:94` | 进度条状态版（0~1000，供动画逐帧绘制）；`Gui_Slider` 是它的薄包装 |
| `Gui_SwitchState` | 函数 | `gui.h:96` | 开关状态版（0~1000 滑块位置与胶囊颜色插值）；`Gui_Switch` 是它的薄包装 |

实现全部在 [gui_core](gui_core.md)。

### 2.5 配色宏

全部按 8-8-8 定义、编译期转 RGB565（屏幕 16 位色），宏定义在 `gui.h:26-28`（`GUI_RGB`）与 `gui.h:31-39`：

| 宏 | RGB | 用途 |
|---|---|---|
| `GUI_COL_BG` | 26,26,46 | 页面底色 |
| `GUI_COL_CARD` | 22,33,62 | 卡片/行底色 |
| `GUI_COL_ACCENT` | 33,149,246 | 主题蓝（焦点框、填充、开启态） |
| `GUI_COL_ACCENT_DARK` | 15,52,96 | 深蓝（进度条轨道、未选中按钮） |
| `GUI_COL_TITLE` | 14,165,233 | 标题蓝 |
| `GUI_COL_TEXT` | 255,255,255 | 主文字 |
| `GUI_COL_TEXT_SUB` | 170,170,170 | 次级文字 |
| `GUI_COL_TEXT_DIM` | 108,122,150 | 分组标题 / 版权 |
| `GUI_COL_OK` | 34,197,94 | 绿色（开关打开语义，当前 Gui 目录内未被引用） |
| `GUI_COL_WARN` | 234,179,8 | 黄色：初始化降级告警（`Init_WarnFlags` 非零时主界面标题右侧画 `!`，P0-07） |

### 2.6 页面单例（跨文件可见全局）

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `gui_screen_home` | `const GuiScreen` | `gui.h:93` | 定义在 `gui_home.c:157` |
| `gui_screen_settings` | `const GuiScreen` | `gui.h:94` | 定义在 `gui_settings.c:829` |
| `gui_screen_about` | `const GuiScreen` | `gui.h:95` | 定义在 `gui_about.c:58` |
| `gui_screen_diag` | `const GuiScreen` | `gui.h:96` | 定义在 `gui_diag.c:165` |

### 2.7 隐式依赖的全局（不在 gui.h，但页面实际使用）

| 符号 | 声明位置 | 使用处 |
|---|---|---|
| `ui_text` / `ui_title` / `ui_mono` | `UserCode/Drivers/TFT_LCD/fonts/ui_fonts.h:14-16` | 四个页面的全部文字，经 `gui.h:43` 的 `#include "ui_fonts.h"` 引入 |
| `UserParam` | `UserCode/Manager/UserDefineManage.h:177` | 设置页读写全部设置项 |
| `Sys_Version` | `UserTask.h:38` | 关于页 | 
| `IsSleeping` | `UserTask.h:61` | 设置页改休眠时间时清零 |

## 三、目录（代替函数表）

本文件自身无函数。按职责列出它组织的符号：

| 区块 | 行号 | 内容 |
|---|---|---|
| 配色 | `gui.h:25-39` | `GUI_RGB` + 9 个颜色宏 |
| 字体 | `gui.h:41-43` | 引入 `ui_fonts.h`（外部 Flash `0:/font/` 里的三个字库） |
| 按键 | `gui.h:45-54` | `GuiKey_t` |
| 页面结构 | `gui.h:56-63` | `GuiScreen` |
| 框架 API | `gui.h:65-71` | 6 个函数 |
| 绘制助手 | `gui.h:73-91` | 11 个函数 |
| 页面单例 | `gui.h:93-96` | 4 个 extern |

## 四、依赖关系

- 依赖：`font.h`、`images.h`、`lcd_draw_api.h`、`ui_fonts.h`（`gui.h:21-23,43`）
- 被依赖：[gui_core](gui_core.md)、[gui_home](gui_home.md)、[gui_settings](gui_settings.md)、
  [gui_about](gui_about.md)、[gui_diag](gui_diag.md)、[GuiTask](../Task/GuiTask.md)

> 动效缓动层独立为 [gui_anim](gui_anim.md)，不由 `gui.h` 导出；页面需要时自行包含。

## 五、约束与陷阱

- `GuiScreen` 新增回调只能追加在末尾（见 2.1），四个页面的初始化器写法不一致，中间插入成员会静默改变行为。
- 颜色宏一律 8-8-8，禁止直接写 RGB565 字面量；屏幕是 16 位色，低位会被截断（`gui.h:25-28`）。
- 所有绘制都是**异步入队**（`gui.h:10-11`）：函数返回时像素还没上屏，局部刷新擦残影必须保证覆盖区间足够大。
  `Gui_Text` 的 `bg` 参数决定字模背景，传错颜色会留下色块。
- `GuiKey_t` 的注释写"编码器左转（导航态 = 上一个）"，但 `gui_from_event` 把编码器左/右转映射成
  `GUI_KEY_LEFT/RIGHT`，导航态是 up/down 语义——见 [GuiTask](../Task/GuiTask.md) 第五节。
- 无独立的 GUI 栈内存池：屏栈只是指针数组，见 [gui_core](gui_core.md)。

## 六、待确认

- `Ui fonts` 三个字库放在外部 Flash，若 FATFS 挂载失败（`InitTask.c:159-162`）页面文字全部不显示；
  框架没有对"字体不可用"做兜底提示。
- `GUI_COL_OK` 在 Gui 目录内无引用，疑似为后续"开关打开=绿色"预留，当前开关开启色是 `GUI_COL_ACCENT`。
