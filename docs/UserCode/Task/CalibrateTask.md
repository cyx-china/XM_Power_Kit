# CalibrateTask（APP/CalibrateTask.c / UserTask.h）

> 组件文档 | 代码行数：215 | 最后核对：`bd51f29`

## 一、总作用

它是"设备校准"APP 的外壳任务：只实现校准的选择主界面（六张卡片）+ 键盘/编码器事件分发，真正的校准逻辑都在 `Algorithm/calibrate/` 下的六个子模块里。

它自己不是"页面系统"，而是**分发器**：`CAL_current_page` 决定按键事件交给 `page_handlers[]` 里的哪个回调；从主界面按"确定"会调用对应模块的 `XXX_Calibrate_Enter()`，子模块再自己调 `Calibrate_ReturnToMain()` 回来。

任务句柄 `Core/Src/freertos.c:119`，属性 `Core/Src/freertos.c:120`（`512*4` = 2048 byte 栈，`osPriorityNormal`），由 `Core/Src/freertos.c:361` 创建。**任务不是唤醒即跑**：`Start_CalibrateTask` 第一行就 `osThreadSuspend` 自挂起（`CalibrateTask.c:249`），只有在 APP 列表里切到 `APP_CAL`、`Resume_CalibrateTask()` 被调用后才开始吃按键。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_CalibrateTask` | 函数 | `CalibrateTask.c:249` | 任务体：自挂起 → 10 ms 轮询按键队列 + 每 100 ms 刷新当前页 |
| `Suspend_CalibrateTask` | 函数 | `CalibrateTask.c:287` / `UserTask.h:259` | 先挂起 `IndevDetectTask` 再挂起自己 |
| `Resume_CalibrateTask` | 函数 | `CalibrateTask.c:293` / `UserTask.h:260` | 画主界面 → `osDelay(150)` → 恢复自己 → 恢复 `IndevDetectTask` |
| `Calibrate_ReturnToMain` | 函数 | `CalibrateTask.c:277` / `UserTask.h:263` | 各校准子模块的"返回"入口：回到 `PAGE_MAIN`、光标归位、重画、恢复输入检测 |
| `cal_main_page_handler` | 函数 | `CalibrateTask.c:197` | 主界面按键处理（非 static，头文件 `CalibrateTask.c:42` 声明） |
| `CAL_current_page` / `CAL_previous_page` | `CAL_AppPage_t` | `CalibrateTask.c:57`–`58` | 当前/上一页；子模块通过修改 `CAL_current_page` 让 `Calibrate_ReturnToMain` 之外的分发生效 |
| `CAL_main_page_cursor_current` / `_past` | `MainPageCursor_e` | `CalibrateTask.c:81`–`82` | 主界面卡片光标 |
| `CAL_Keymsg` / `cal_time_count` | 全局 | `CalibrateTask.c:167`–`168` | 当前按键消息、刷新计数（非 static，注释未说明为何外露） |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void DrawCalMainBasicElement(void)` | `CalibrateTask.c:180` | 开头 `Cal_BusyStop`/`Cal_ProgressStop`；画标题栏（`lcd_draw_rect` 0,0–319,31）+`lcd_draw_line` 分割线 + 六张圆角卡片 + 把第 0 张描成选中色 |
| `cal_main_page_handler(KeyEventMsg_t)` | `CalibrateTask.c:197` | 上/左 → 光标循环前移；下/右 → 后移；`KEY_SET`/`KEY_ENCODER` 单击 → 切页并调对应 `*_Calibrate_Enter()`；`KEY_ENCODER` 长按 → 投 `APP_HOME` 到 `AppSwitchQueueHandle`；移动光标后启动旧/新两张卡片边框的 150ms 过渡（不再直接静态重描） |
| `Start_CalibrateTask(void*)` | `CalibrateTask.c:249` | 自挂起；每 10 ms 非阻塞取一条 `KeyEventQueueHandle` 交给 `page_handlers[CAL_current_page]`；每 10 次（约 100 ms）刷新当前校准页；每轮调用 Cal_BusyTick/Cal_ProgressTick，主界面时 tick 卡片选中动画 |
| `Calibrate_ReturnToMain(void)` | `CalibrateTask.c:277` | 置 `PAGE_MAIN`、光标归 `Main_DPS`、重画主界面、`Resume_IndevDetectTask()` |
| `Suspend_CalibrateTask(void)` | `CalibrateTask.c:287` | `Suspend_IndevDetectTask()` + `osThreadSuspend(CalibrateTaskHandle)` |
| `Resume_CalibrateTask(void)` | `CalibrateTask.c:293` | 画主界面 → 延时 150 ms 等 `LcdFlushTask` 画完 → 恢复自身 → 恢复输入检测 |

### 3.1 卡片选中动效（Phase 4 第二批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void cal_card_outline(int idx, uint16_t color)` | `CalibrateTask.c:115` | 只重描一张卡片边框（索引越界直接返回） |
| `static void cal_sel_anim_stop(void)` | `CalibrateTask.c:122` | 停止并清状态；`DrawCalMainBasicElement` 开头调用 |
| `static void cal_sel_anim_finish(void)` | `CalibrateTask.c:128` | 旧卡片边框画普通色、新卡片画选中色 |
| `static void cal_sel_anim_start(int from, int to, uint32_t now_ms)` | `CalibrateTask.c:143` | 启动 150ms、20ms/步边框颜色过渡 |
| `static void cal_sel_anim_tick(uint32_t now_ms)` | `CalibrateTask.c:159` | 主界面时每轮 Poll；只重描旧/新两张卡片的边框 |

- 选中边框 `0xe22c`、普通边框 `0x21aa`；只在 6 张卡片边框上插值，不重画卡片文字与填充。
- 选择移动走动画；进入子页/返回主界面前 `finish`，整页重画时 `stop`。tick 仅在 `CAL_current_page == PAGE_MAIN` 时调用。

### 3.2 校准忙碌/进度动画挂接（Phase 4 第四批）

- 本文件每轮任务循环调用 `Cal_BusyTick(osKernelGetTickCount())` 与 `Cal_ProgressTick(osKernelGetTickCount())`；具体 spinner/进度条/步骤脉冲实现见 [CalCommon](../Algorithm/CalCommon.md)。
- `DrawCalMainBasicElement` 开头先 `Cal_BusyStop()`、`Cal_ProgressStop()`，保证从校准子页回主菜单时不残留右上角旋转点、提示框底部进度条或步骤框高亮。
- 各校准子模块的阻塞等待必须使用 `Cal_BusyDelay(ms)`（内部 10ms 片 + tick），否则 spinner/进度条在长等待期间会冻结；DPS/DSO 自动校准期间进度条按点位更新。

### 页面与回调表

| 枚举（`CalibrateTask.c:46`–`54`） | 值 | 回调（`CalibrateTask.c:62`–`69`） | 子模块 |
|---|---|---|---|
| `PAGE_MAIN` | 0 | `cal_main_page_handler` | 本文件 |
| `PAGE_DPS_CAL` | 1 | `dps_cal_handler` | `DPS_Calibrate` |
| `PAGE_DSO_CAL` | 2 | `dso_cal_handler` | `DSO_Calibrate` |
| `PAGE_AWG_CAL` | 3 | `awg_cal_handler` | `AWG_Calibrate` |
| `PAGE_DMM_V_CAL` | 4 | `dmm_v_cal_handler` | `DMM_V_Calibrate` |
| `PAGE_DMM_A_CAL` | 5 | `dmm_a_cal_handler` | `DMM_A_Calibrate` |
| `PAGE_DMM_R_CAL` | 6 | `dmm_r_cal_handler` | `DMM_R_Calibrate` |
| `PAGE_NUM` | 7 | — | 页面总数 |

刷新只覆盖五个页面（`CalibrateTask.c:180`–`184`）：DPS / DMM_V / DMM_A / DMM_R / DSO，**AWG 校准没有周期刷新**。

## 四、依赖关系

- 依赖：[lcd_draw_api](UserTask.h.md)（`lcd_draw_*` 全部经过 [LcdFlushTask](../Task/LcdFlushTask.md) 的队列）、`font`（`yahei18x18`/`yahei20x20`）、`PID`、`SwitchManager`、`IndevDetectTask`（挂/恢复、`StartBeezer`）、六个 `*_Calibrate` 模块、[gui_anim](../Gui/gui_anim.md)（卡片边框选中过渡）。
- 被依赖：`PageSelectTask` 通过 `Resume_CalibrateTask`/`Suspend_CalibrateTask` 切换本 APP；各校准子模块调 `Calibrate_ReturnToMain()`。

## 五、约束与陷阱

- **`MainPageCursor_e` 与 `CAL_AppPage_t` 靠"值 + 1"耦合**：`CalibrateTask.c:137` 是 `CAL_current_page = (CAL_AppPage_t)(CAL_main_page_cursor_current) + 1`。只要在 `CAL_AppPage_t` 里插一个页、或在 `MainPageCursor_e` 里插一个卡片而不同步改另一个，就会整页错位。**两个枚举的顺序必须严格一一对应**。
- `page_handlers[PAGE_NUM]` 用指定初始化器（`[PAGE_MAIN] = ...`），缺项会静默变成 NULL 指针调用；新增页面必须同时补枚举与表项。
- 光标"选中态"是**只重描边框**（`CalibrateTask.c:158`–`163`），不是整页重绘；卡片位置由 `CalItem_t CalItems[6]`（`CalibrateTask.c:92`）决定，卡片文字坐标 `charx/chary` 与卡片框是分开写死的，改布局要一起改。
- 主界面按下"确定"时**先切 `CAL_current_page` 再调 `Enter`**（`CalibrateTask.c:136`–`137`），如果子模块的 `Enter` 内部失败又没调 `Calibrate_ReturnToMain`，就会停在"当前页=某校准页、但界面还在主界面"的状态。
- 长按编码器是**切换 APP 的唯一出口**（`CalibrateTask.c:149`–`153`）；它把 `AppListType APP = APP_HOME` 投进 `AppSwitchQueueHandle`，队列深度只有 1（`freertos.c:315`），投递超时 10 tick。
- 按键轮询用 `osMessageQueueGet(..., NULL, 0)`（`CalibrateTask.c:175`）**零超时**，所以主循环靠 `osDelay(10)` 限速；单次循环只消费一条事件，队列深度 8（`freertos.c:321`），连按时最多会积 8 条。
- `Resume_CalibrateTask` 里的 `osDelay(150)`（`CalibrateTask.c:211`）是刻意的——必须先让 `LcdFlushTask` 把主界面画完，否则在校准页画的图元会与主界面交错。
- 本任务优先级 `osPriorityNormal`，与所有 APP 同级；不要在这里加长阻塞操作（例如 `UserParam_SaveAllValues` 落盘），否则会拖慢同级的渲染与 PID。
- 主界面卡片是 6 个固定项，DSO 校准返回的 `CAL_previous_page` 初值被写成 `PAGE_AWG_CAL`（`CalibrateTask.c:195`），看起来只是为了"非 PAGE_MAIN"。

## 六、待确认

- `CalibrateTask.c:195` 把 `CAL_previous_page` 复位成 `PAGE_AWG_CAL` 而非 `PAGE_MAIN`，语义不明。
- `CAL_previous_page` 全文件只在 `CalibrateTask.c:136`、`195` 被写，**没有任何读者**，可能是遗留状态。
- AWG 校准页没有周期刷新（`CalibrateTask.c:180`–`184` 缺分支），是有意（AWG 校准只需按键驱动）还是遗漏，无法从代码判断。
- 文件头注释写"AWG core task module is independently developed by the author"（`CalibrateTask.c:13`），显然是从 AWG 任务拷贝的模板，与内容不符。
