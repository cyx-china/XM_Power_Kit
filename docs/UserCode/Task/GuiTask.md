# GuiTask（gui_task.c + UserTask.h 尾声声明）

> 组件文档 | 代码行数：108 | 最后核对：`bd51f29`

## 一、总作用

它是自研 GUI 框架的"宿主任务"：上电后自挂起，等 PageSelectTask 唤醒，然后打开输入扫描、`Gui_Init()` 进入首页，
之后每轮从 `KeyEventQueueHandle` 取按键事件、翻译成 `GuiKey_t` 交给 `Gui_Dispatch`，再调一次 `Gui_Tick`。
同时它负责与 PageSelectTask 的挂起/恢复握手：切到其它 APP 时关掉输入扫描并自挂起，切回时清空残留事件、
设 1s 按键屏蔽窗口、恢复并整屏重绘。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_GuiTask` | 函数 | `UserTask.h:135`，定义 `gui_task.c:70` | 任务入口；`freertos.c:349` 创建，栈 512×4B，`osPriorityNormal` |
| `Suspend_GuiTask` | 函数 | `UserTask.h:136`，定义 `gui_task.c:92` | 关输入扫描 + 自挂起；由 PageSelectTask 调用 |
| `Resume_GuiTask` | 函数 | `UserTask.h:137`，定义 `gui_task.c:97` | 清队列、设屏蔽窗口、开扫描、恢复、重绘；由 PageSelectTask 调用 |
| `GuiTaskHandle` | 线程句柄 | `os_handles.h:34` | InitTask 不碰它，PageSelectTask 在启动时 `osThreadResume` 一次（`PageSelectTask.c:39`） |

跨文件可见全局变量：**无**（`s_ignore_until` 为 static）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static bool gui_key_ignored(void)` | `gui_task.c:26` | `(int32_t)(osKernelGetTickCount() - s_ignore_until) < 0` → 仍在屏蔽窗口内。用有符号差值比较，节拍回绕安全 |
| `static GuiKey_t gui_from_event(const KeyEventMsg_t *msg)` | `gui_task.c:31` | 事件翻译表，见 3.1 |
| `Start_GuiTask(void *argument)` | `gui_task.c:70` | 自挂起 → `Resume_IndevDetectTask()` → `Gui_Init()` → 死循环（见 3.2） |
| `Suspend_GuiTask(void)` | `gui_task.c:92` | `Suspend_IndevDetectTask()` 把输入扫描交给目标 APP，再 `osThreadSuspend(GuiTaskHandle)` |
| `Resume_GuiTask(void)` | `gui_task.c:97` | 循环 `Get(…,0)` 清空按键队列 → `s_ignore_until = now + 1000ms` → `Resume_IndevDetectTask()` → `osThreadResume` → `Gui_Redraw()` |

### 3.1 按键 → GUI 事件映射（`gui_task.c:31-68`）

| 物理事件 | GuiKey_t | 说明 |
|---|---|---|
| `KEY_UP` + CLICK / LONG_HOLD | `GUI_KEY_UP` | 长按连发也当作"上一个" |
| `KEY_DOWN` + CLICK / LONG_HOLD | `GUI_KEY_DOWN` | 同上 |
| `KEY_SET` + CLICK | `GUI_KEY_ENTER` | 长按 SET **不映射**（返回 NONE） |
| `KEY_MODE` + CLICK / LONG_PRESS | `GUI_KEY_BACK` | 长按首次触发也当返回；LONG_HOLD 不映射 |
| `KEY_ENCODER` + CLICK | `GUI_KEY_ENTER` | 编码器单击 = 确定 |
| `KEY_ENCODER` + LEFT / PRESS_LEFT | `GUI_KEY_LEFT` | 按下旋转也算 |
| `KEY_ENCODER` + RIGHT / PRESS_RIGHT | `GUI_KEY_RIGHT` | 按下旋转也算 |
| 其它（含 `KEY_PWR`、`KEY_ENCODER`+LONG_PRESS） | `GUI_KEY_NONE` | 丢弃 |

### 3.2 主循环（`gui_task.c:76-89`）

```
Get(KeyEventQueueHandle, 超时 10 tick)
 ├ 成功 → gui_from_event → key != NONE 且 不在屏蔽窗口
 │         ? StartBeezer(0)（按键音）; WakeUp()（唤醒屏幕）; Gui_Dispatch(key)
 │         : 丢弃
 └ 超时 → 无事
Gui_Tick(osKernelGetTickCount())
```

## 四、依赖关系

- 依赖：[gui_core](../Gui/gui_core.md)（`Gui_Init`/`Gui_Dispatch`/`Gui_Tick`/`Gui_Redraw`）、
  [IndevDetectTask](IndevDetectTask.md)（`StartBeezer`/`Resume_`/`Suspend_IndevDetectTask`）、
  `Keys`（`KeyEventMsg_t`）、`SwitchManager`（`WakeUp` 实现在 SensorTask.c）、`os_handles.h`
- 被依赖：[PageSelectTask](PageSelectTask.md)（`Suspend_GuiTask`/`Resume_GuiTask`）、`freertos.c:349`（创建）

## 五、约束与陷阱

- **`GUI_RESUME_IGNORE_MS = 1000`**（`gui_task.c:22`）：从 APP 返回后 1 秒内的按键全部丢弃。原因是长按编码器退出时
  松手产生的 CLICK 会被首页当成"进入"，表现为刚退出又自动进回原 APP。缩短这个值会重新引入该问题。
- **`Resume_GuiTask` 必须真的清空 `KeyEventQueueHandle`**（`gui_task.c:101-102`）：否则切换期间缓存的旧事件
  会在 GUI 恢复后被当作新操作。若把清队列挪到 `osThreadResume` 之后，又可能与 GUI 任务竞争。
- **`Gui_Redraw()` 在 `Resume_GuiTask` 里是"同步调用"**（`gui_task.c:107`）：它直接执行当前页的 `on_draw`，
  由调用方（PageSelectTask，`osPriorityHigh`）把整屏重绘的命令一口气投完，再切回 GUI 任务。
- **`Gui_Tick` 的周期不是固定的 10ms**：循环体 = 队列 10 tick 超时 + 处理耗时。有连续按键时循环会变快
  （GuiTask 会持续被唤醒）。**禁止**在页面 `on_tick` 里依赖严格等间隔——设置页只用它做"到期即执行"的比较。
- `Gui_Dispatch` 里页面回调可能长时间阻塞（例如把命令池耗尽的 100ms 等待叠加几十次），期间进不了 `Gui_Tick`。
- 任务栈只有 512×4B = 2KB。设置页 `set_draw_row` 里用了 `char value_text[12]`，诊断页 `diag_build` 用
  `snprintf` 格式化到静态 `s_items`；新增页面不要在这个栈上放几百字节的局部队列。
- `Start_GuiTask` 一上来就 `osThreadSuspend(GuiTaskHandle)` 自挂起，**任何 "`osThreadResume(GuiTaskHandle)` 之前就调用 GUI 接口"的代码
  都会在 GUI 任务未启动时投递绘制命令**（例如 InitTask 结束前的开机画面用的是老 GFX 接口，不是这里）。
- `KEY_PWR`（电源键）在这个映射表里没有出口，GUI 模式下不存在"关机/复位"按键。

## 六、待确认

- `gui_task.c:73` 注释说"各 APP 会在自己的 Resume 里重新打开"，但 `Resume_GuiTask` 与 `Start_GuiTask` 也都调用
  `Resume_IndevDetectTask`；两处都开扫描是幂等的（只是重复 `Key_Init`/`Encoder_Init`），不会重复投递事件。
- `gui_from_event` 把编码器旋转映射为 `GUI_KEY_LEFT/RIGHT`，而导航态页面（首页/设置页）把 LEFT/RIGHT 当作
  "上/下一条"处理，编辑态才当作"减/加"（`gui.h:48-51` 注释语义）：两种语义都在导航页里被使用了，
  实际效果是"编码器旋转 = 移动焦点，符合预期"，但注释与实现不完全对应。
