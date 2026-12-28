# gui_anim（gui_anim.c / gui_anim.h）

> 组件文档 | 代码行数：120 | 最后核对：Rel.0017 动效（2026-12-23）

## 一、总作用

轻量的时间驱动缓动层：给 GUI 页面提供“开始/推进/停止”一个动画所需的最小整数工具，不分配堆内存、不依赖浮点库、不创建任务。
页面在自己的 `GuiScreen.on_tick` 里调用 `Gui_Anim_Poll`，只有到达步进间隔或动画结束才重绘；进度由“当前时间戳 - 起始时间”计算，不靠逐帧累加。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `GuiAnim_t` | 结构体 typedef | `gui_anim.h:17` | 保存 `start_ms/duration_ms/step_ms/last_step_ms/active`；由调用方静态定义 |
| `Gui_Anim_Start` | 函数 | `gui_anim.c:16` | 设置时间起点、时长与步进；`step_ms` 为 0 时按 1ms 处理 |
| `Gui_Anim_Stop` | 函数 | `gui_anim.c:35` | 仅清 `active`，不绘制任何东西 |
| `Gui_Anim_Active` | 函数 | `gui_anim.c:42` | 查询是否仍在运行 |
| `Gui_Anim_Poll` | 函数 | `gui_anim.c:47` | 到步进点返回 true 并输出 0~1000 缓动后进度与 `finished`；完成时自动清 `active` |
| `Gui_Anim_EaseOutCubic` | 函数 | `gui_anim.c:83` | 线性进度 → ease-out cubic 进度（纯整数 1000 制） |
| `Gui_Anim_LerpU16` | 函数 | `gui_anim.c:94` | 16 位数值按进度插值（坐标/位移） |
| `Gui_Anim_LerpColor565` | 函数 | `gui_anim.c:106` | RGB565 颜色按进度插值（R5G6B5 分通道） |

跨文件可见全局变量：**无**。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t clamp_permille(uint16_t)` | `gui_anim.c:11` | 进度钳到 0~1000 |
| `void Gui_Anim_Start(...)` | `gui_anim.c:16` | `last_step_ms = now - step_ms`，保证下一次 Poll 立即可能出帧 |
| `bool Gui_Anim_Poll(...)` | `gui_anim.c:47` | 未到步进间隔返回 false；完成帧无视步进间隔强制返回 true |

## 四、依赖关系

- 依赖：仅 `stdbool.h` / `stdint.h`
- 被依赖：[gui_home](gui_home.md)、[gui_settings](gui_settings.md)、[gui_core](gui_core.md)（开关/滑块状态插值）；
  [DpsCoreTask](../Task/DpsCoreTask.md)（焦点框/快速设置高亮）、[AwgTask](../Task/AwgTask.md)（参数焦点框）、
  [DsoCoreTask](../Task/DsoCoreTask.md)（设置项选中高亮）、[DmmCoreTask](../Task/DmmCoreTask.md)（模式框选中）、
  [PdTask](../Task/PdTask.md)（档位块选中）、[CalibrateTask](../Task/CalibrateTask.md)（卡片边框选中）、
  [CalCommon](../Algorithm/CalCommon.md)（校准进度条/步骤脉冲）、DpsCoreTask（保护边框脉冲）、AwgTask（预览边框脉冲）

## 五、约束与陷阱

- **进度必须由时间戳计算**，不要改回逐帧累加；`Gui_Tick` 周期不是严格 10ms，累加会让时长漂移。
- **完成帧必须画**：`Gui_Anim_Poll` 在 `finished` 时强制返回 true，调用方应绘制最终位置/颜色并自行清页面动画标志。
- **步进限制重绘频率**：页面应把 `step_ms` 设为 20~25ms 左右，避免每 10ms 就刷一帧命令；实际每帧图元数仍由调用方控制。
- 本模块不处理异步绘制队列，也不保证图元不丢失；命令池背压仍由 `lcd_draw_api` 负责。
- 不是线程安全的共享对象：一个 `GuiAnim_t` 只能在同一个任务/页面内使用。

## 六、待确认

- GUI 页面（GuiTask）与 DPS/AWG/DSO/DMM/PD/校准任务均已接入；各 APP 在自身主循环用 `osKernelGetTickCount()` 驱动，跨任务复用前仍需确认调用上下文。
- 尚未实测各页面帧间隔的实际上屏延迟；如果命令池拥堵，后续需要增加“动画帧非阻塞发送/跳帧”接口。
