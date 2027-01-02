# PageSelectTask（PageSelectTask.c）

> 组件文档 | 代码行数：110 | 最后核对：`bd51f29`

## 一、总作用

它是整机的"APP 调度器"：上电初始化成功后由 InitTask 唤醒，先恢复 GUI 主界面任务，然后阻塞在
`AppSwitchQueueHandle` 上，收到目标 APP 就"挂起当前 APP → 恢复目标 APP"。
所有 APP 的切换入口（首页图标、各 APP 内按长按编码器返回）都是往这个 1 深度的队列里 `Put` 一个 `AppListType`。
它自己不做任何绘制、不碰外设，只调用各 APP 的 `Suspend_xxxTask` / `Resume_xxxTask`。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `AppListType` | 枚举别名 | `UserTask.h:115-124` | APP 编号，见第五节约束 |
| `RunningApp` | `AppListType` | `UserTask.h:126`，定义 `PageSelectTask.c:29` | 当前运行的 APP；切换过程中会短暂为 `APP_NONE`。**跨文件可读全局**，各 APP 在按键处理里用它做防御 |
| `Start_PageSelectTask` | 函数 | `PageSelectTask.c:34` | 任务入口，由 `freertos.c:346` 创建（栈 512×4B，`osPriorityHigh`） |
| `AppSwitchQueueHandle` | 队列句柄 | `os_handles.h:55` | 深度 **1**（`freertos.c:315`），元素为 `AppListType`。队列满时 `Put` 带 10 tick 超时，超时即失败 |
| `PageSelectTaskHandle` | 线程句柄 | `os_handles.h:27` | InitTask 用 `osThreadResume` 放行 |
| `TargetApp` | **文件私有** `static` | `PageSelectTask.c:31` | 最近一次从队列取到的目标，用完即置 `APP_NONE` |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_PageSelectTask(void *argument)` | `PageSelectTask.c:34` | 先 `osThreadSuspend(PageSelectTaskHandle)` 自挂起；被 InitTask 恢复后立即 `osThreadResume(GuiTaskHandle)` 并置 `RunningApp = APP_HOME`；此后死循环从 `AppSwitchQueueHandle` 取目标 |
| `static void SuspendTask(AppListType APP)` | `PageSelectTask.c:72` | switch 表：HOME→`Suspend_GuiTask`、POWER→`Suspend_DpsCoreTask`、DSO→`Suspend_DsoCoreTask`、AWG→`Suspend_AwgTask`、DMM→`Suspend_DmmTask`、PD→`Suspend_PdTask`、CAL→`Suspend_CalibrateTask`、NONE→空操作 |
| `static void ResumeTask(AppListType APP)` | `PageSelectTask.c:86` | 同上对称的恢复表 |

### 3.1 主循环判定顺序（`PageSelectTask.c:43-68`）

1. `osMessageQueueGet(…, osWaitForever)` 失败 → `TargetApp = APP_NONE`，continue。
2. **越界校验**（`PageSelectTask.c:53`）：`TargetApp <= APP_NONE || TargetApp > APP_CAL` → 丢弃。
3. 与当前相同（`PageSelectTask.c:57`）：`TargetApp == RunningApp` → 丢弃，不重进。
4. `SuspendTask(RunningApp)` → `RunningApp = APP_NONE` → `ResumeTask(TargetApp)` → `RunningApp = TargetApp`。

## 四、依赖关系

- 依赖：`os_handles.h`（全部 APP 任务句柄与队列句柄）、`UserTask.h`（`AppListType` 与各 `Suspend_/Resume_` 原型）、
  `ST7789.h`、`wave_generator.h`（包含但未使用）
- 被依赖：`InitTask.c:70`（`osThreadResume(PageSelectTaskHandle)` 放行）、
  [gui_home](<../Gui/gui_home.md>)（图标 Enter 发切换请求）、各 APP（长按编码器返回时发切换请求）
- 调度对象：[GuiTask](GuiTask.md)、DpsCoreTask、DsoCoreTask、AwgTask、DmmCoreTask、PdTask、CalibrateTask

## 五、约束与陷阱

- **`APP_CAL` 必须永远是 `AppListType` 的最后一个枚举项**（`UserTask.h:115` 注释、`PageSelectTask.c:53`）。
  越界校验用的是单边条件 `TargetApp > APP_CAL`，中间插入任何 APP 都会让校验范围随之扩大，但只要保持
  "新增项加在 APP_CAL 之前"即安全；若把某项加到 APP_CAL 之后，该校验就会把它判为非法而丢弃。
- **必须先校验目标、再挂起当前 APP**（`PageSelectTask.c:49-52` 注释）：若先 `SuspendTask(RunningApp)`
  再发现目标非法，就会陷入"所有 APP 都挂起、只能复位"的死局。任何改造都不得调换这两步顺序。
- **`RunningApp` 在切换窗口内为 `APP_NONE`**（`PageSelectTask.c:63`），再恢复成功后才赋值；读它的代码
  要容忍 `APP_NONE`。
- `AppSwitchQueueHandle` 深度只有 **1**（`freertos.c:315`）：连续快速按两次切换键，第二次 `Put`（10 tick 超时）
  会失败并被调用方 `(void)` 丢弃，属于预期行为，不要改成立即阻塞等待。
- 同一个 APP 再次请求自己会被第 3 步丢弃，**不会**重新走一遍 `Suspend/Resume`，即不会重初始化该 APP。
- switch 表**没有 `default` 分支**，依赖第 2 步的越界校验保证值域；若将来有人绕过队列直接调用
  `SuspendTask/ResumeTask`（static，不会发生），非法值会静默通过。
- 本文件在任务上下文运行，优先级 `osPriorityHigh`，比 GUI/DPS 等 APP 任务（`osPriorityNormal`）高，
  `ResumeTask` 内部若阻塞（如 APP 里做了初始化）会持续抢占 CPU。
- 未实现的功能：队列元素只带 APP 编号，**不能携带"进入哪个子页"等参数**；各 APP 的初始页由自己的 Resume 决定。

## 六、待确认

- 文件尾部 `PageSelectTask.c:99-110` 有 12 行空行，无内容。
- `SuspendTask/ResumeTask` 的 switch 未启用 `-Wswitch-enum` 检查；新增 APP 时如果漏写某个 case，
  编译器不会告警，表现为"切过去后两个 APP 同时运行"。
