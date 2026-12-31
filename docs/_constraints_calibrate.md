# 校准模块（UserCode/Algorithm/calibrate）硬约束汇总

> 每条都带 `文件:行号`，可直接跳过去看代码。核对提交：`bd51f29`。
> 配套文档：[CalCommon](UserCode/Algorithm/CalCommon.md)、[DPS_Calibrate](UserCode/Algorithm/DPS_Calibrate.md)、[DSO_Calibrate](UserCode/Algorithm/DSO_Calibrate.md)、[AWG_Calibrate](UserCode/Algorithm/AWG_Calibrate.md)、[DMM_V_Calibrate](UserCode/Algorithm/DMM_V_Calibrate.md)、[DMM_A_Calibrate](UserCode/Algorithm/DMM_A_Calibrate.md)、[DMM_R_Calibrate](UserCode/Algorithm/DMM_R_Calibrate.md)

## A. 公共限幅（CalClamp.h）

- A1 零点/偏置类 `int16_t` 只能通过 `cal_clamp_i16` 写，区间 `CAL_OFFSET_MIN(-2000) ~ CAL_OFFSET_MAX(2000)`：`UserCode/Algorithm/calibrate/CalClamp.h:18-19`
- A2 系数类 `float` 只能通过 `cal_clamp_f` 写，区间 `CAL_FACTOR_MIN(0.1f) ~ CAL_FACTOR_MAX(200.0f)`：`UserCode/Algorithm/calibrate/CalClamp.h:20-21`
- A3 下限是 0.1f 而不是 0：`DDS_Factor` 在 `wave_generator.c:136/139` 的分母里，0 会除零：`UserCode/Algorithm/wave_generator.c:136`
- A4 调用必须是"先 +1 再传"，即 `cal_clamp_i16((int32_t)v + 1, ...)`，不能 `cal_clamp_i16(v, ...) + 1`（后者在 2000 处溢出）：`UserCode/Algorithm/calibrate/CalClamp.h:23-29`
- A5 `int16` 参数必须提升到 `int32` 再比较，避免边界回绕：`UserCode/Algorithm/calibrate/CalClamp.h:24`

## B. 公共保存（CalCommon.c）

- B1 保存失败也必须返回上级页面（显示红字 + 蜂鸣 + 1.5s），返回值不被调用方检查：`UserCode/Algorithm/calibrate/CalCommon.c:12-21`
- B2 `Cal_SaveParamsChecked` 内含 `osDelay(1500)`，只能在 CalibrateTask 的按键 handler 上下文调用，不能放 ISR：`UserCode/Algorithm/calibrate/CalCommon.c:19`

## C. 电源校准（DPS_Calibrate.c）

- C1 `DPS_Voltage_DAC_Coefficient` 必须为负且在 -400..-20，截距 `DPS_Voltage_DAC_Constant` 在 1000..9000，否则不写参数：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:200-201`
- C2 输出校准 R² 必须 ≥ 0.999，且残差与总平方差都用 DAC 量纲（用电压量纲会让 R² 恒在 0.99 附近、永远失败）：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:203-219`
- C3 单点电压必须落在 0.20V..38.0V，否则置 V 标志：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:186`
- C4 `data[]` 是交错数组，`data[2i]=DAC`、`data[2i+1]=电压`，不可交换：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:183-184`
- C5 任何一项检查失败都不得写 `UserParam`（原 bug：inf/NaN 被保存后电源再也调不起来）：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:222-226`
- C6 `DpsCal_FormatFailMsg` 的 `items[]` 只列 V/D/K/B，R 单独带实测值打印，不可再加 `'R'` 否则重复：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:231-260`
- C7 电流零点补偿只在 `IsPowerOn` 为真时生效（输出关闭时套用拟合线会把截距 B 当偏移，推偏零点≈3.2mA）：`UserCode/Task/APP/DpsCoreTask.c:593-600`
- C8 补偿必须在 IIR 滤波之前做，否则 `Current_PID` 带假电流、恒流环高压误判：`UserCode/Task/APP/DpsCoreTask.c:589-591`
- C9 扫描取点的 y 必须定义为 `raw_i + DPS_Current_Original`（与回调里的零点定义一致）：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:384`
- C10 电流零点拟合要求 `|K| ≤ 5`、`|B| ≤ 100`、至少 5 个有效点；`R² < 0.90` 时仅当最大绝对残差 `>1 计数` 才判 R（残差 `≤1 计数` 仍通过）；15 点全平（`ss_tot≤0`）仍判 R；任一失败则不写参数：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:343-360`
- C11 扫描前必须先断电 + 泄放 600ms（保证起点接近 0V，否则"只升不降"不成立）：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:345-351`
- C12 扫描期间 `DpsSafety_SetScanMode(true)`，结束后**必须**先 `SetScanMode(false)` 再 `DpsSafety_Reset()`：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:353` / `:396-397`；接口约定见 `UserCode/Task/APP/DpsSafety.h:58`
- C13 带载（`Current > 0.20f`）的点必须丢弃并中止扫描：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:375`
- C14 校准期间直接写 DAC 必须持 `IIC3_MutexHandle`（PIDTask 并发写同一条 IIC3）：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:521-525`、`:720-724`
- C15 手写 DAC 后必须 `PID_InvalidateDacCache()`，否则 PID 不会重写：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:141`、`:357`
- C16 输出校准结束前必须 `Suspend_DpsCoreTask()`：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:742`
- C17 `page_refresh[]` / `DpsCalPage_handlers[]` 长度取自 `DpsCal_Page_Num`，该枚举项必须留在最后：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:44-55`

## D. 示波器校准（DSO_Calibrate.c）

- D1 `DSO_AVG_ADC_VAL` 必须是 `int16_t`（`uint8_t` 会在 `sum>>7≈265` 处回绕，判据反向、永远校不到 128）：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:24-27`
- D2 偏置累加必须每点转 `int32`（`uint32 sum` 遇到负偏置会加进 42 亿）：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:476-485`
- D3 偏置校正后必须钳到 0..255，与显示通路一致：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:482-483`
- D4 单档原点校准超时 10000ms 必须返回失败，禁止 `while(1)` 死等：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:154`、`:185-191`
- D5 单档失败时必须同时清 `Is_Busy` 与 `Is_Origin_Cal`：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:214-221`
- D6 `Is_Busy` 必须是文件私有 `static`：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:32`
- D7 ADC 回调里的 `return` 必须在 `AdcTim_OFF()` 之前，否则 TIM8 永久停掉：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:454`
- D8 ADC 回调在 DMA 中断上下文，禁止 `osDelay` / 取互斥锁 / 调 LCD：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:453-491`
- D9 原点校准 X1..X8 要求读数等于 128，X16/X32 允许 128±2 计数窗口；进入窗口并连续稳定 1s（10×100ms）才成功，超时仍失败：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:156-179`
- D10 `OSC_Factor = (V_att1−1.65)/(V_att5−1.65)`，消费者取 `atten = 1/OSC_Factor`，减法次序不可反：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:273-282`、`UserCode/Task/APP/DsoTask/DsoCoreTask.c:755`

## E. 信号源校准（AWG_Calibrate.c）

- E1 校准结束必须 `WaveGen_Stop()`，否则退出后仍挂着 1V 直流：`UserCode/Algorithm/calibrate/AWG_Calibrate.c:174`
- E2 `DDS_Original` 是从 DAC 码值里直接减掉的偏移（`dac2_val = 2047.5 − … − DDS_Original`）：`UserCode/Algorithm/wave_generator.c:139`
- E3 `DDS_Factor` 同时出现在幅度与偏置的分母里，所以必须先调原点再调系数：`UserCode/Algorithm/wave_generator.c:136` / `:139`
- E4 改完系数必须重新调 `WaveGen_DC` 才会生效：`UserCode/Algorithm/calibrate/AWG_Calibrate.c:152`、`:209`
- E5 系数编辑步进 0.001、显示 3 位小数：`UserCode/Algorithm/calibrate/AWG_Calibrate.c:195`、`:109`

## F. 万用表电压档（DMM_V_Calibrate.c）

- F1 零点以 `8192 − DMM_Voltage_Original` 减掉（**负号**，与电流档相反）：`UserCode/Task/APP/DmmCoreTask.c:1056`
- F2 正负读数分别用 `DMM_Voltage_Factor_R` / `DMM_Voltage_Factor_B`：`UserCode/Task/APP/DmmCoreTask.c:1058`
- F3 14 位中点固定 8192、满量程 16383，必须与 `CB_DMM_ADC_ConvCpltCallback` 的过采样倍数 `(sum>>2)/12` 一致：`UserCode/Task/APP/DmmCoreTask.c:1044-1051`
- F4 退出顺序：保存 → `Calibrate_ReturnToMain` → `DMM_Switch_Mode(Voltage)` → PC12 拉低 → `DMM_ADC_DeInit`：`UserCode/Algorithm/calibrate/DMM_V_Calibrate.c:331-340`
- F5 `AdcTim_OFF()` 必须在 `HAL_ADC_Start_DMA` 之前：`UserCode/Algorithm/calibrate/DMM_V_Calibrate.c:398-401`

## G. 万用表电流档（DMM_A_Calibrate.c）

- G1 零点以 `8192 + DMM_Current_Original` 加回（**正号**，与电压档方向相反）：`UserCode/Task/APP/DmmCoreTask.c:1060`
- G2 正负共用同一个 `DMM_Current_Factor`，没有第二斜率：`UserCode/Task/APP/DmmCoreTask.c:1061`
- G3 退出顺序同 F4：`UserCode/Algorithm/calibrate/DMM_A_Calibrate.c:232-240`
- G4 焦点方向键语义与其它校准页相反（上键/左转 = +1）：`UserCode/Algorithm/calibrate/DMM_A_Calibrate.c:126-133`、`:215-222`

## H. 万用表电阻档（DMM_R_Calibrate.c）

- H1 基准阻值 `R0 = Rx_std × (Vref − Vc) / Vc`，Vref 是本档空载电压、Vc 是接标准电阻时的读数：`UserCode/Algorithm/calibrate/DMM_R_Calibrate.c:372-375`
- H2 测量侧必须与标定式同形：`R = r_ref × Vx / (v_ref − Vx)`：`UserCode/Task/APP/DmmCoreTask.c:465-467`
- H3 参数名与档位枚举**错位**：`DMM_Res_R200*` 对应 `DMM_RES_RANGE_2K`（200Ω 基准），`DMM_Res_R2K*` 对应 `DMM_RES_RANGE_30K`（2KΩ 基准）：`UserCode/Task/APP/DmmCoreTask.c:465-466`、`UserCode/Manager/SwitchManager.h:72-73`
- H4 切档必须**同时**写 `dmm_res_mode` 与调 `DMM_Res_Range_Ctrl()`，只改一个会让电压存到错的档：`UserCode/Algorithm/calibrate/DMM_R_Calibrate.c:155-156`、`:241-242`
- H5 `DMM_Res_Range_Ctrl` 内部先双关再开目标档并 `osDelay(20)`，换档后需稳定时间：`UserCode/Manager/SwitchManager.c:175-184`
- H6 `DMM_Calc_R0_SinglePoint` 没有除零保护，`Vc_std = 0` 会写入 inf 并落盘——已知风险，改代码前须先加判据：`UserCode/Algorithm/calibrate/DMM_R_Calibrate.c:373`
- H7 电阻零点按档位取，二极管档固定用 2KΩ 基准的零点：`UserCode/Task/APP/DmmCoreTask.c:1074-1078`

## I. 全模块通用

- I1 全工程禁 `printf("%f")`，浮点一律走 `fmt_fixed` / `FormatFloatWith…`：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:252`（R² 用 `int32` 千分位）
- I2 整型打印用 `PRId16` 等宏 + `"%+03"`，不用裸 `%d`：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:443`
- I3 每个校准页的 `*_handlers[]` 用指定初始化器 `[枚举] = 函数` 绑定，`*_Page_Num` 必须留在枚举最后：`UserCode/Algorithm/calibrate/DSO_Calibrate.c:35-40` 等 6 处
- I4 CalibrateTask 栈仅 `512*4 = 2KB`，优先级 `osPriorityNormal`（低于 PIDTask），勿加大的栈数组：`Core/Src/freertos.c:120-124`
- I5 `UserParam` 每个参数落盘占 4 字节，结构体字段的 `int16` 不省空间：`UserCode/Manager/UserDefineManage.h:95`
- I6 所有校准入口都注册同一个 `hadc1` 的 `HAL_ADC_CONVERSION_COMPLETE_CB_ID` 回调，重新进入必须重新注册：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:133`、`DSO_Calibrate.c:93`、`DMM_V_Calibrate.c:397`、`DMM_A_Calibrate.c:74`、`DMM_R_Calibrate.c:389`
- I7 TIM8 频率各页不同（DPS/DSO 64kHz：PSC=149/ARR=14；DMM 三页 20kHz：PSC=0/ARR=7199），跨页不能假设保持：`UserCode/Algorithm/calibrate/DPS_Calibrate.c:136-137`、`DMM_V_Calibrate.c:403-404`

## J. 界面动效（Phase 4 第二批）

- 校准主界面卡片选中边框由 `cal_sel_anim_tick` 在 `Start_CalibrateTask` 每轮（仅 `PAGE_MAIN`）驱动；动画只重描旧/新两张卡片边框，不重画卡片文字/填充。
- 进入子页、返回 APP 前先 `cal_sel_anim_finish`；`DrawCalMainBasicElement` 整页重画开头 `cal_sel_anim_stop`。选中色 `0xe22c`、普通色 `0x21aa`。

## K. 校准进度与忙碌指示（Phase 4 第四批）

- `Cal_BusyStart/Stop` 必须成对；长等待一律用 `Cal_BusyDelay(ms)`（内部 10ms 片驱动 `Cal_BusyTick`），不能直接 `osDelay`，否则右上角 spinner 和底部进度条冻结。
- 进度条固定在提示框底部 y=184..185（不遮 y165 的校准提示文字），spinner 固定在右上角 (302,16) 附近；停止时分别用 `0x29a7` / `0x1908` 擦除。离开校准子页、回主菜单前必须先 `Cal_BusyStop` / `Cal_ProgressStop`。
- 步骤切换只在重画进度框后调用 `Cal_ProgressPulse(0/1/2)`（150ms 描边淡出）；动画只改颜色，不得改写 `*_Page_Current` 或校准值。DPS 自动校准进度按点更新；DPS/DSO 的超时/失败分支也要先停表再返回。
- 保存路径统一经 `Cal_SaveParamsChecked`：保存/失败提示期间显示 spinner，失败停留 1.5 秒期间用 `Cal_BusyDelay` 保持动画。

## L. DPS 零点扫描失败提示（2026-12-23）

- `DpsCal_RunZeroSweep` 失败时不得再统一显示"请移除负载，按下按钮后自动校准"；必须由 `DpsCal_FormatZeroFailMsg` 按 `DPS_ZERO_FAIL_*` 位显示原因（L 负载/电流超限、C 采样失败、P 点数不足、D 电压跨度小、K 斜率异常、B 截距异常、R 线性度不足并附 R²、S 保存失败、A 入参非法）。
- 与输出校准一致：提示格式 `失败，L,P` / `失败，K,B,R:0.987`，只显示代码和必要的 R² 千分位，禁止用 `%f`。
- `DpsCal_FitZeroLine` 必须返回 `uint16_t` 标志并在标志位非 0 时不写 `*K/*B`；成功路径（0）才允许写参数并落盘。负载/采样提前退出只记录原因，成功判定仍保持原逻辑：有效点 ≥5 且拟合、保存均成功才允许进入下一阶段。
- 零点扫描失败时必须在失败提示后写 `0:/dps_zero_fail.csv`（覆盖旧文件），恒 15 行，列为 `point,target_V,measured_V,residual_count,current_A,n_samples,status,fail_flags,fail_reason,r2`；状态用 `OK/LOAD/CAPTURE/NOT_RUN`，失败点标记 `LOAD`/`CAPTURE`，未执行点只保留目标电压。写入整段必须 `FsGuard_Take`/Give，`f_close` 失败要反映到 UI（`W`），不能静默当作已保存。
- 日志只能使用 `fmt_fixed` 等定点格式化，禁止 `%f`；`DpsCal_Zero_Cur` 记录切档判断前的显示电流，`residual_count` 记录 `raw_i + DPS_Current_Original`，不要改变原扫描/拟合顺序。
