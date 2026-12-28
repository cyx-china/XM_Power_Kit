# AWG_Calibrate（AWG_Calibrate.c、AWG_Calibrate.h）

> 组件文档 | 代码行数：226（AWG_Calibrate.c 218 / AWG_Calibrate.h 8） | 最后核对：`bd51f29`

## 一、总作用

它是**信号源（波形发生器）的输出校准页**，只有两段手动标定：先让用户接万用表把直流输出的零点调到接近 0（`DDS_Original`），再把 1V 档的幅度系数调到万用表读数等于 1V（`DDS_Factor`）。

它是六类校准里**唯一的纯手动页**：没有自动扫描、没有拟合、没有线性度校验，全部是人眼对照万用表按 ±1 / ±0.001。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `AWG_Calibrate_Enter(void)` | 函数 | `AWG_Calibrate.h:7` | 进页：画首页，`WaveGen_DC(1000, 0, 0, 0)` 输出 0V |
| `awg_cal_handler(KeyEventMsg_t msg)` | 函数 | `AWG_Calibrate.h:6` | 按键分发到 `AwgCalPage_handlers[AwgCal_Page_Current]` |

本文件**没有 `AWG_Calibrate_Refresh`**（对比其他 5 个文件都有）：[CalibrateTask](../Task/CalibrateTask.md) 的刷新循环里也没有 `PAGE_AWG_CAL` 分支，所以校准页上的读数区一直显示首页画的 `"------"`，**用户看不到实时的万用表对照值，只能看外部万用表**。

跨文件可见的**全局变量**：无（`AwgCal_Page_Current` 等全部 `static`）。

状态机（4 页，全手动）：

```
AwgCal_Origin_Main  焦点 0 → AwgCal_Origin_Edit（±1 改 DDS_Original，改一次就重发 WaveGen_DC 0V）
                    焦点 1 → AwgCal_Output_Main（同时 WaveGen_DC 输出 1V）
AwgCal_Output_Main  焦点 0 → AwgCal_Output_Edit（±0.001 改 DDS_Factor，改一次就重发 WaveGen_DC 1V）
                    焦点 1 → Cal_SaveParamsChecked + WaveGen_Stop + Calibrate_ReturnToMain
```

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `AWG_Calibrate_Enter(void)` | `AWG_Calibrate.c:19` | `DrawAwgCalibratePage` + `WaveGen_DC(1000, 0, 0, 0)` 让输出停在 0V |
| `awg_cal_handler(KeyEventMsg_t msg)` | `AWG_Calibrate.c:49` | `AwgCalPage_handlers[AwgCal_Page_Current](msg)` |
| `static DrawAwgCalibratePage(void)` | `AWG_Calibrate.c:54` | 画整屏：顶栏"信号源校准"、两段进度（原点/输出）、数据区 `------`、提示"请接万用表，使数值接近0。"、输出原点编辑框、下一步 |
| `static AwgCal_Origin_Main_handler(KeyEventMsg_t msg)` | `AWG_Calibrate.c:87` | 焦点循环；选中下一步时切页、重绘"输出系数:"、按 `DDS_Factor` 格式化显示、`WaveGen_DC(1000,0,1.0f,0)` 输出 1V |
| `static AwgCal_Origin_Edit_handler(KeyEventMsg_t msg)` | `AWG_Calibrate.c:137` | 编码器左右 ±1 改 `UserParam.DDS_Original`（`cal_clamp_i16`），每次都 `WaveGen_DC(1000,0,0,0)` 重发 0V 让用户看到变化 |
| `static AwgCal_Output_Main_handler(KeyEventMsg_t msg)` | `AWG_Calibrate.c:157` | 焦点循环；选中下一步时保存 + `WaveGen_Stop()` 停输出 + 返回主界面 |
| `static AwgCal_Output_Edit_handler(KeyEventMsg_t msg)` | `AWG_Calibrate.c:193` | 编码器左右 ±0.001 改 `UserParam.DDS_Factor`（`cal_clamp_f`），每次 `WaveGen_DC(1000,0,1.0f,0)` 重发 1V |

### 动效挂接（Phase 4 第四批）

- 原点→输出阶段切换后调用 `Cal_ProgressPulse(2)`，只描当前激活步骤框。
- 两个校准入口的保存路径经 `Cal_SaveParamsChecked` 自动显示/停止右侧忙碌 spinner；动画不改变校准页状态机。

## 四、依赖关系

- 依赖：[wave_generator](../Algorithm/wave_generator.md)（`WaveGen_DC` / `WaveGen_Stop`）、[UserDefineManage](../Manager/UserDefineManage.md)、[CalCommon](CalCommon.md)、[CalClamp](CalCommon.md)、`lcd_draw_api`、`format.h`
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)（`page_handlers[PAGE_AWG_CAL]`、`CalItems[Main_AWG]`）
- 参数消费者：`wave_generator.c:136` 与 `:139`

## 五、约束与陷阱

- **两个字段都是单点修正式标定，不是拟合**：
  - `DDS_Original`（int16，LSB）直接出现在 `wave_generator.c:139`：`dac2_val = 2047.5 − (bias·DAC_MAX)/(DDS_Factor·VREF) − DDS_Original`，即**从 DAC 码值里减掉了整个偏移**。
  - `DDS_Factor` 同时出现在 `wave_generator.c:136`（幅度：`amp_code = amplitude·DAC_MAX/(DDS_Factor·VREF)`）与 `:139`（偏置项的分母）。**它在分母里，所以 0 会直接除零**，这也是 `CAL_FACTOR_MIN = 0.1f` 存在的直接原因。
- 因为 `DDS_Factor` 在两个地方都用，**先调原点再调幅度**的顺序是有意义：改系数会让已调好的偏置对应关系略微变化。当前流程正是这么规定的（原点页 → 输出页），不要调换。
- **校准结束时必须 `WaveGen_Stop()`**（`AWG_Calibrate.c:174` 注释："校准结束必须停输出，否则退出后仍挂着 1V"）。这一步在 `Cal_SaveParamsChecked` 之后、`Calibrate_ReturnToMain` 之前，不能省略。
- 每次改 `DDS_Original` / `DDS_Factor` 都重发一次 `WaveGen_DC`：`wave_generator` 只在调用时重新计算 `amp_code` 与 `s_bias_code`，**不主动重发参数不会生效**。
- `WaveGen_DC(1000, 0, x, 0)` 的第一个参数是频率 1000Hz（对直流模式无意义但必须给），第四个是相位 0。
- 编辑步进 **0.001**（`AWG_Calibrate.c:195/198`），比其它文件的 0.01 细 10 倍；显示用 `fmt_fixed(..., 3, 0, 0)`（`109` / `206` 行），3 位小数、不补零、不带符号。
- 页面枚举 `AwgCalPage_e`（`AWG_Calibrate.c:25`）与 `AwgCalPage_handlers[]`（`41` 行）按指定初始化器绑定，`AwgCal_Page_Num` 必须留在最后。
- 焦点变量 `AwgCal_Origin_Page_current` / `AwgCal_Output_Page_current` 是文件私有 `static`，范围只有 0/1，**没有"直接返回主页"的路径**，必须点两次下一步才退回。

## 六、待确认

- 提示文字仍写"请接万用表，使数值接近1V。"（`AWG_Calibrate.c:112`），但输出的是 1.0V 直流；若硬件实际放大倍数 `DDS_Factor` 默认值偏离较大，1V 可能接近满量程，量程边界行为代码里没有防护。
- `AwgCal_Origin_Edit_handler` 在 `UserParam.DDS_Original` 被限幅夹到边界后仍会重发 0V，用户看不出"已经到边界"，只能靠看万用表不动来推断。
- 本文件没有实时刷新函数（见第二节），首页脚本画的 `------` 会一直留着；推测是留给用户看外部万用表，但与其他 5 个页面的交互一致性存疑。
- `WaveGen_Stop` 在"下一步"分支才调用；若从校准页经其它路径（如 `PageSelectTask` 切 APP）直接离开，1V 直流会继续输出。
