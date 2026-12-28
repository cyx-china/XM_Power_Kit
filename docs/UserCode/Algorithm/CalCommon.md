# CalCommon（CalCommon.c、CalCommon.h、CalClamp.h）

> 组件文档 | 代码行数：258（CalCommon.c 192 / CalCommon.h 28 / CalClamp.h 38） | 最后核对：`bd51f29`

## 一、总作用

这是六类校准页（电源 [DPS_Calibrate](DPS_Calibrate.md)、示波器 [DSO_Calibrate](DSO_Calibrate.md)、信号源 [AWG_Calibrate](AWG_Calibrate.md)、万用表 [DMM_V_Calibrate](DMM_V_Calibrate.md)/[DMM_A_Calibrate](DMM_A_Calibrate.md)/[DMM_R_Calibrate](DMM_R_Calibrate.md)）共用的**公共层**：统一的提示框绘制、忙碌 indicator（右上角旋转点 + 提示框底部进度条）、顶部步骤框高亮脉冲、"保存参数并检查结果"，以及校准编辑时的**步进限幅**。

它本身没有页面状态机、不直接操作任何外设；新增的动画只有少量 static 时间戳/状态。被全部 6 个校准文件 `#include`，其中 `CalClamp.h` 是头文件里唯一的 `static inline`，在每个编译单元里各展开一份，不进 `.c`，也不占 Flash 的符号表。

校准页的整体外形是同一套：320×240 屏，顶部 0..31 顶栏、47..73 进度条、82..146 数据区、158..188 提示框、200..231 调节区。本文件的提示框只负责 158..188 那一行。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Cal_ShowMessage(const char *text, uint16_t ft_color)` | 函数 | `CalCommon.h:8` | 在 (15,158)-(305,188) 画圆角提示框，前景色 `ft_color`，底 `0x29a7` |
| `Cal_SaveParamsChecked(void)` | 函数 | `CalCommon.h:26` | 调 `UserParam_SaveAllValues()`；失败时红字提示 + 蜂鸣 + 停 1.5 秒，返回 `false` |
| `Cal_BusyStart(uint16_t total_steps)` / `Cal_BusyStop(void)` | 函数 | `CalCommon.h:12/16` | 启动/停止忙碌指示：右上角旋转点 + 提示框底部进度条；`total_steps=0` 只显示 spinner |
| `Cal_BusyProgress(uint16_t step, uint16_t total_steps)` | 函数 | `CalCommon.h:13` | 更新进度目标，180ms ease-out 填充到 `step/total_steps` |
| `Cal_BusyTick(uint32_t now_ms)` / `Cal_BusyDelay(uint32_t ms)` | 函数 | `CalCommon.h:14/15` | 主循环/阻塞等待内驱动 spinner（80ms/步）与进度条；等待用 10ms 片内循环 |
| `Cal_ProgressPulse(uint8_t chip_index)` / `Cal_ProgressTick(uint32_t now_ms)` / `Cal_ProgressStop(void)` | 函数 | `CalCommon.h:19/20/21` | 顶部 0/1/2 步骤框的高亮描边 150ms 淡出；由 `CalibrateTask` 每轮 tick |
| `CAL_OFFSET_MIN` / `CAL_OFFSET_MAX` | 宏 | `CalClamp.h:18-19` | 零点/偏置类 `int16_t` 参数的允许区间：-2000 ~ +2000（单位 LSB） |
| `CAL_FACTOR_MIN` / `CAL_FACTOR_MAX` | 宏 | `CalClamp.h:20-21` | 系数类 `float` 参数的允许区间：0.1f ~ 200.0f |
| `cal_clamp_i16(int32_t value, int32_t min, int32_t max)` | `static inline` 函数 | `CalClamp.h:24` | 先按 `int32_t` 比较再转 `int16_t`，返回限幅后的 `int16_t` |
| `cal_clamp_f(float value, float min, float max)` | `static inline` 函数 | `CalClamp.h:31` | 浮点限幅，返回限幅后的 `float` |

跨文件可见的**全局变量**：无。本组件没有任何全局变量，四个限幅宏是唯一全局可见的"状态"。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Cal_ShowMessage(const char *text, uint16_t ft_color)` | `CalCommon.c:174` | 先 `lcd_draw_round_rect` 填 `0x29a7` 底再描 `0x632C` 边，最后在 (25,165) 用 `yahei16x16` 画一行字；**只重画这一个框**，调用方自己负责改其他区域 |
| `Cal_SaveParamsChecked(void)` | `CalCommon.c:180` | 期间启动 spinner；`UserParam_SaveAllValues()` 返回 `HAL_OK` 就直接 `true`；否则画"参数保存失败！"（红 `0xF800`）、`StartBeezer(0)`、`Cal_BusyDelay(1500)`，再停 spinner 返回 `false`（**返回值仍由调用方决定是否退出校准页**） |
| `Cal_BusyStart/Progress/Tick/Delay/Stop` | `CalCommon.c:58/71/86/103/112` | 旋转点固定在右上角 (302,16) 周围 8 点，每 80ms 换一亮点的颜色；进度条 x=25..295、y=184..185，填充色 `0xdf3c`，底 `0x18c6`；`Cal_BusyStop` 用顶栏底色/提示框底色擦除 |
| `Cal_ProgressPulse/Tick/Stop` | `CalCommon.c:143/155/169` | 步骤框坐标固定：{18..108}, {115..205}, {212..302} × y47..73；描边从 `0xef7d` 150ms 淡到激活底色 `0x048a` |
| `cal_clamp_i16(int32_t value, int32_t min, int32_t max)` | `CalClamp.h:24` | 在 `int32` 域里夹住再转 `int16`，避免 `int16` 参数先 `+1` 再限幅时在 ±32767 处回绕 |
| `cal_clamp_f(float value, float min, float max)` | `CalClamp.h:31` | 纯浮点夹取 |

## 四、依赖关系

- 依赖：`lcd_draw_api`（`lcd_draw_rect` / `lcd_draw_round_rect` / `lcd_draw_string` + `yahei16x16` 字体）、[UserDefineManage](../Manager/UserDefineManage.md)（`UserParam_SaveAllValues`）、`StartBeezer`、`cmsis_os2`、[gui_anim](../Gui/gui_anim.md)（进度条/步骤脉冲插值）
- 被依赖：6 个校准文件的 **每一个编辑页 handler**（`cal_clamp_i16` / `cal_clamp_f` 是唯一允许写校准参数的途径）以及每一个"保存并退出"分支（`Cal_SaveParamsChecked`）

每个校准文件里限幅的典型用法（各文件写法完全一致，只是参数名不同）：

```c
UserParam.DPS_Voltage_Original = cal_clamp_i16((int32_t) UserParam.DPS_Voltage_Original + 1, CAL_OFFSET_MIN, CAL_OFFSET_MAX);
UserParam.DPS_Voltage_Factor   = cal_clamp_f(UserParam.DPS_Voltage_Factor + 0.01f, CAL_FACTOR_MIN, CAL_FACTOR_MAX);
```

## 五、约束与陷阱

### 限幅为什么必须存在

`CalClamp.h:5-11` 写明了动机：校准页的所有编辑都是"按一下 ±1 / ±0.01"的**无符号检查的累加**，编码器卡住、连按、误触都会把参数推到物理上不可能的值（例如系数变成负数或 0、零点推到 3000）。**参数一旦保存，下次上电就完全无法用**——因为 ADC 回调直接拿这些系数乘出来当电压/电流，PID 再拿这些值做闭环。

- `cal_clamp_i16` 的三个参数都是 `int32_t`，调用处**必须先 `+1` 再传进来**，而不是先限幅后加：`cal_clamp_i16(iv + 1, ...)`。写成 `cal_clamp_i16(iv, ...) + 1` 会在 2000 处溢出。
- `CAL_FACTOR_MIN = 0.1f` 而不是 0：**0 系数会让除法/乘法的结果恒为 0 或 inf**，且会让 `wave_generator.c:136` 的 `DDS_Factor` 出现在分母里直接除零。任何"允许系数为 0 表示关闭"的改法都是错的。
- 限幅是**兜底而不是精度约束**：注释明确写"范围留得足够宽，正常校准碰不到边界"。把区间收紧到实际物理范围会让良品板的校准被误夹。
- 限幅**只管"按一下"的编辑**。自动拟合写进去的值（`DpsCal_RunZeroSweep` 的 K/B、`DpsCal_CheckLinearCoeff` 的 A/B）**不走限幅**，它们在各自的检查函数里做可信性判据；这是两套独立机制，不要指望 `CalClamp` 拦住 NaN 或 inf。
- `Cal_SaveParamsChecked` **失败时也返回**，注释 `CalCommon.h:24-25` 明确要求"就算保存失败调用方也照常返回上级页面，避免卡死在校准界面"。所有调用处都不检查返回值直接 `Calibrate_ReturnToMain()`。
- `Cal_SaveParamsChecked` 内部用 `Cal_BusyDelay(1500)` 并在保存期间显示 spinner，**只能在 CalibrateTask 上下文调用**（按键 handler 里）。它内部走 `UserParam_SaveAllValues` 的 `Param_Lock`（`UserDefineManage.c:204`），不要在外面再套一次参数互斥锁。
- **忙碌/进度指示只在任务上下文运行**：`Cal_BusyStart/Stop` 成对；阻塞等待必须用 `Cal_BusyDelay(ms)`（内部 10ms 片 + tick），不能直接 `osDelay` 否则 spinner 会冻结；等待结束后 `Cal_BusyStop` 必须在离开校准子页/整页重画前调用。`CalibrateTask` 主循环与 `CalibrateTask` 的整页重画都会 tick/stop。
- **进度条位置与提示框绑定**：底部进度条固定在 y=184..185（提示框 y158..188 内、文字下方），停止时用 `0x29a7` 擦除；右上角 spinner 固定在 (302,16) 附近，停止时用顶栏底色 `0x1908` 擦除。改校准页布局或顶栏标题时必须同步确认这两个区域不被占用。
- **进度脉冲只表示步骤切换**：`Cal_ProgressPulse(0/1/2)` 只描当前激活步骤框，结束色为该框激活底色 `0x048a`；不能把步骤逻辑（`*_Page_Current`）交给动画改变。
- `Cal_ShowMessage` 不擦除其他区域，也不刷新阴影串。写完提示后如果还要继续显示实时读数，需要另外调用本模块的 `*_Refresh`。

## 六、待确认

- `CalCommon.c:187-188` 提示串"参数保存失败！"与 `StartBeezer(0)` 都是硬编码，蜂鸣时长/音量不跟 `UserParam.Beezer_Time` / `Beezer_Volume`，与其他模块的提示方式不一致；读代码看不出这是有意为之。
- `CalClamp.h` 的文档说零点区间"正常校准碰不到边界"，但 DSO 原点校准（`DSO_Calibrate.c:174-175`）在输入饱和时会连续 ±1 累加，若信号源本身偏置大，确实可能贴到 ±2000 附近；此时判定为"已到边"还是"失败"代码没有区分。
