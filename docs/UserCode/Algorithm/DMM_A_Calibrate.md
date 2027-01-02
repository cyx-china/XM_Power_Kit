# DMM_A_Calibrate（DMM_A_Calibrate.c、DMM_A_Calibrate.h）

> 组件文档 | 代码行数：294（DMM_A_Calibrate.c 285 / DMM_A_Calibrate.h 9） | 最后核对：`bd51f29`

## 一、总作用

它是**万用表电流档的校准页**，按"原点 → 系数"两段手动标定 2 个参数：零点 `DMM_Current_Original` 与量程系数 `DMM_Current_Factor`。

电流档只用一个 TP181 霍尔/运放电流检测通道进 ADC，正负共用同一系数（不像电压档分 R/B），所以流程比 [DMM_V_Calibrate](DMM_V_Calibrate.md) 少一段。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `DMM_A_Calibrate_Enter(void)` | 函数 | `DMM_A_Calibrate.h:7` | 进页：画首页、`DMM_ADC_Init`、注册回调、600 点 DMA、TIM8 20kHz、`DMM_Switch_Mode(Dmm_Mode_Current)` |
| `DMM_A_Calibrate_Refresh(void)` | 函数 | `DMM_A_Calibrate.h:8` | `FormatFloatWithTenThousandth(DMM_Current, ...)` 分两段画到 (41,90) 与 (234,90) |
| `dmm_a_cal_handler(KeyEventMsg_t msg)` | 函数 | `DMM_A_Calibrate.h:6` | 按键分发到 `DmmACalPage_handlers[DmmACal_current_page]` |
| `DmmACalPage_e DmmACal_current_page` | 全局变量 | `DMM_A_Calibrate.c:103` | **非 static**，当前页面 |
| `uint8_t DmmACal_Origin_Edit_Cursor` | 全局变量 | `DMM_A_Calibrate.c:123` | **非 static**，原点页焦点 |
| `uint8_t DmmACal_Coefficient_Edit_Cursor` | 全局变量 | `DMM_A_Calibrate.c:212` | **非 static**，系数页焦点 |

状态机（4 页）：

```
DmmACal_Origin_Main ─> DmmACal_Origin_Edit（±1 改 DMM_Current_Original）
     └─下一步─> DmmACal_Coefficient_Main ─> DmmACal_Coefficient_Edit（±0.01 改 DMM_Current_Factor）
                      └─下一步─> Cal_SaveParamsChecked + ReturnToMain
                                  + DMM_Switch_Mode(Voltage) + PC12 拉低 + DMM_ADC_DeInit
```

**方向键与其它校准页相反**（`DMM_A_Calibrate.c:126-133` 与 `215-222`）：
- 上键 / 编码器左转 / `ENCODER_EVENT_PRESS_LEFT` 使焦点 **+1**
- 下键 / 编码器右转 / `ENCODER_EVENT_PRESS_RIGHT` 使焦点 **−1**

其它文件（DPS / AWG / DMM_V / DMM_R）都是"下键/右转 → +1"。这是本文件独有的交互差异。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static DrawDmmACalibratePage(void)` | `DMM_A_Calibrate.c:29` | 画整屏：顶栏"电流表校准"、两段进度（原点/系数）、数据区 `+0.000` + 末位 `0`、提示"请使数值接近0。"、原点编辑框、下一步 |
| `DMM_A_Calibrate_Enter(void)` | `DMM_A_Calibrate.c:67` | 见对外接口（TIM8 PSC=0 / ARR=7199） |
| `DMM_A_Calibrate_Refresh(void)` | `DMM_A_Calibrate.c:87` | 刷 `DMM_Current` 读数 |
| `dmm_a_cal_handler(KeyEventMsg_t msg)` | `DMM_A_Calibrate.c:118` | 查表分发 |
| `static DmmACal_Origin_Main_handler(KeyEventMsg_t msg)` | `DMM_A_Calibrate.c:124` | 方向键见上；选下一步时切页、提示"测已知电流，使显示值等于实际值"、编辑框换 `DMM_Current_Factor`、高亮进度 |
| `static DmmACal_Origin_Edit_handler(KeyEventMsg_t msg)` | `DMM_A_Calibrate.c:187` | ±1 改 `DMM_Current_Original`（`cal_clamp_i16`） |
| `static DmmACal_Coefficient_Main_handler(KeyEventMsg_t msg)` | `DMM_A_Calibrate.c:213` | 方向键见上；选下一步即完成：保存 → 返回主页 → 切电压模式 → 关硬件 → 反初始化 ADC |
| `static DmmACal_Coefficient_Edit_handler(KeyEventMsg_t msg)` | `DMM_A_Calibrate.c:263` | ±0.01 改 `DMM_Current_Factor`（`cal_clamp_f`） |

### 动效挂接（Phase 4 第四批）

- 原点→系数阶段切换后调用 `Cal_ProgressPulse(2)`；只描当前激活步骤框。
- 保存路径经 `Cal_SaveParamsChecked` 自动显示/停止忙碌 spinner；页面状态机与标定值不受动画影响。

## 四、依赖关系

- 外部声明（`DMM_A_Calibrate.c:13-16`，实现在 [DmmCoreTask](../Task/DmmCoreTask.md)，不属于本组件）：`DMM_ADC_Init`、`CB_DMM_ADC_ConvCpltCallback`（只注册、不自实现）、`FormatFloatWithTenThousandth`、`DMM_ADC_DeInit`
- 依赖：[DmmCoreTask](../Task/DmmCoreTask.md)（`DMM_ADC_Init` / `DMM_ADC_DeInit` / `CB_DMM_ADC_ConvCpltCallback` / `dmm_adc_raw_buf` / `DMM_Current` / `FormatFloatWithTenThousandth`）、[SwitchManager](../Manager/SwitchManager.md)（`DMM_Switch_Mode`）、[UserDefineManage](../Manager/UserDefineManage.md)、[CalCommon](CalCommon.md)、[CalClamp](CalCommon.md)
- 被依赖：[CalibrateTask](../Task/CalibrateTask.md)
- 参数消费者：`DmmCoreTask.c:1697-1698`

## 五、约束与陷阱

### 1. 字段与公式

```c
int32_t temp2 = (int32_t)ch2_14bit - (8192 + UserParam.DMM_Current_Original);   // DmmCoreTask.c:1697
float raw_current = (float)temp2 * (3.3f / 16383.0f) * UserParam.DMM_Current_Factor; // :1061
```

| 参数 | 写入者 | 作用形式 |
|---|---|---|
| `DMM_Current_Original` | 编辑页 ±1 | **加号**：校正点 = `8192 + Original`。与电压档 `8192 − Original` 符号相反，改任何一边前先确认 |
| `DMM_Current_Factor` | 编辑页 ±0.01 | 乘数，`K = 1 / R / TP181放大倍率`（`UserDefineManage.c:67` 注释），默认 1.33 |

- 两种限幅照旧：`cal_clamp_i16(... ±2000)` 与 `cal_clamp_f(... 0.1..200)`。0 系数会让 `raw_current` 恒为 0，超量程判断 `DMM_Current_OL` 永不触发——**0 必须被限幅挡住**。
- 电流读数是 14 位过采样的**双极性**量：`temp2` 可正可负，正负共用同一个 `Factor`；只能靠原点来纠正零漂，不能靠第二个系数。
- 显示 `FormatFloatWithTenThousandth` = `±0.000` + 第 4 位小数分段画，缓存 8 + 2 字节**恰好够用**。

### 2. 交互一致性

- 方向键语义与另外 5 个校准页相反（见第二节）。改这一处会让肌肉记忆不同的用户误操作；统一时应连同 `ENCODER_EVENT_PRESS_LEFT/RIGHT` 的额外分支一起处理。
- `dmm_a_cal_handler` 里**没有 `Is_Busy` 之类的重入保护**（不像 [DSO_Calibrate](DSO_Calibrate.md) 的 `Is_Busy`）；但本页没有长阻塞循环，风险较低。
- 焦点变量是**非 static 的全局量**（`DmmACal_Origin_Edit_Cursor`、`DmmACal_Coefficient_Edit_Cursor`、`DmmACal_current_page`），存在与其他编译单元撞名/被外部误改的风险。

### 3. 退出顺序

`DMM_A_Calibrate.c:232-240` 必须保持：保存 → `Calibrate_ReturnToMain` → `DMM_Switch_Mode(Dmm_Mode_Voltage)` → `PC12 拉低` → `DMM_ADC_DeInit`。漏掉切模式会让万用表停在电流档，漏掉 `DeInit` 会让 ADC/DMA 继续空转。

### 4. 定时器与 DMA

- `AdcTim_OFF()` 必须在 `HAL_ADC_Start_DMA` 之前（`DMM_A_Calibrate.c:75-78`）。
- TIM8 用 PSC=0 / ARR=7199（20kHz），与 [DPS_Calibrate](DPS_Calibrate.md)/[DSO_Calibrate](DSO_Calibrate.md) 的 64kHz 不同；切换校准页时每个 Enter 都会重设 TIM8，不能假设它保持上一次的配置。
- 本文件不使用 `format.h` 的 `fmt_fixed`，但编译单元里仍 `#include "format.h"`（未使用，无害）。

### 5. 页面枚举与处理表

- `DmmACalPage_e`（`DMM_A_Calibrate.c:94`）4 项与 `DmmACalPage_handlers[]`（`111` 行）按指定初始化器绑定，`DmmACal_Page_Num` 必须留在最后。

## 六、待确认

- 提示"测已知电流，使显示值等于实际值"没有指定电流大小；`DMM_CURRENT_RANGE = ±2A`（`DMM_CURRENT_RANGE` 见 `DmmCoreTask`），实测值靠近量程端会更好，但代码没有提示。
- `DMM_A_Calibrate.c:126` 把 `ENCODER_EVENT_PRESS_LEFT` 也当焦点切换，而其它按键枚举事件在本页没有处理；是否与"编码器按下同时左转"的硬件行为重叠，读代码无法确认。
- 与 `DMM_V_Calibrate` 一样在退出时 `DMM_ADC_DeInit()`；`DMM_ADC_Init` 是否幂等需看 `DmmCoreTask` 实现。
