# 数控电源（DPS）约束与陷阱汇总

> 覆盖组件：[DpsCoreTask](UserCode/Task/DpsCoreTask.md)、[PID](UserCode/Algorithm/PID.md)、[DpsGraph](UserCode/Task/DpsGraph.md)、[DpsSafety](UserCode/Task/DpsSafety.md)
> 最后核对：2027-01-02（工作区，基线 `0351e75`；第十三节远程操作为新增，已在 COM3 USB + COM9 蓝牙实机验证）　｜　所有条目均来自源码注释（`@note`/`@attention`/`注意`/`必须`/`不能`）或可被代码直接验证的耦合关系。

## 一、阈值层级（改任何一处都要同时改另一处）

- [ ] **PID 软回退余量必须窄于 DpsSafety 硬阈值**：PID `max(0.2V, 5%)` < DpsSafety OVP `max(0.4V, 8%)` —— `Algorithm/PID.c:51-53`、`Algorithm/PID.c:55`、`APP/DpsSafety.h:17`、`APP/DpsSafety.h:32-33`
- [ ] **软回退 1ms 内生效且无防抖**（直接拉回 `dac_floor` 并退 CC），硬切断要连续成立 30ms 才动 —— `Algorithm/PID.c:138-151`、`APP/DpsSafety.c:210-214`
- [ ] **OCP 余量 `max(0.3A, 10%)` 必须盖住 CC 进入阈值 `目标 + 0.05A`** —— `APP/DpsSafety.h:35-36`、`Algorithm/PID.c:154`
- [ ] **OVP/OCP 判据用 `Voltage_PID/Current_PID`（α=0.2）**，不能用显示值（α=0.02，滞后约 43ms，会吃掉 30ms 防抖）—— `APP/DpsCoreTask.c:2137`
- [ ] **SCP 判据 = 目标电压 > 0.9V 且实测电压 < 0.9V 持续 300ms，禁止再引入 `cc_mode` 前置条件**：LM5176 短路打嗝时平均电流 0.47A 远低于 2A 目标，PID 永远进不了 CC；目标电压由 `MIN_OUTPUT_VOLTAGE=1.0f` 保证高于门限 —— `APP/DpsSafety.h:40-41`、`APP/DpsSafety.c:224-238`、`Algorithm/PID.h:7`
- [ ] **静默期优先于一切判定**：开输出/改目标后 OVP/OCP 300ms、SCP 800ms 内不判 —— `APP/DpsSafety.h:41-42`、`APP/DpsSafety.c:184-186`、`APP/DpsSafety.c:225`
- [ ] **目标值变更门槛 0.05V / 0.02A** 才重启静默期 —— `APP/DpsSafety.c:161-163`
- [ ] **回落态限值 = `max(正常限值, 过程最低电压 + max(0.5V, 5%))`**，只禁上行不禁下行 —— `APP/DpsSafety.h:43-44`、`APP/DpsSafety.c:199-208`

## 二、DAC 与输出电压的负相关

- [ ] **DAC 与电压负相关**（系数 -102.09、常数 4072.2）：DAC 增大 = 电压降低；所有"由电压反推 DAC"都走 `voltage_to_dac` —— `Algorithm/PID.c:24-25`、`Algorithm/PID.c:29-38`、`Manager/UserDefineManage.c:20-21`
- [ ] **CC 模式 DAC 下限 = `voltage_to_dac(Target_Voltage)`**，低于它等于把输出设定到目标之上（卸负载电压飙到 30V+ 的根因）—— `Algorithm/PID.c:45-47`、`Algorithm/PID.c:248-252`
- [ ] **禁止在 `uint16_t current_dac` 上直接做减法**（0 处回绕成 65535），必须转 `int32_t` —— `Algorithm/PID.c:195-196`
- [ ] **微调方向**：电压偏低 → `dac_temp -= 1`；电压偏高 → `dac_temp += 1` —— `Algorithm/PID.c:215-219`

## 三、CV / CC 切换状态机

- [ ] **进 CC 瞬时**（`I >= 目标 + 0.05A`），**出 CC 要连续 100 次成立**（`CC_EXIT_DELAY_THRESHOLD = 100`，1ms/次），中途失败即清零 —— `Algorithm/PID.c:17`、`Algorithm/PID.c:159-189`
- [ ] **CV 死区 0.01V 必须小于 CC 退出判据的电压回差 0.05V**，否则模式抖动 —— `Algorithm/PID.h:12`、`Algorithm/PID.c:114-115`
- [ ] **CC 进入/退出阈值限幅到 [0.1A, 10A]** —— `Algorithm/PID.c:156-157`
- [ ] **`PowerMode` 只能由 PID.c 写**，UI 只读用来画 CV/CC —— `APP/DpsCoreTask.c:169`、`Task/UserTask.h:140`、`Algorithm/PID.c:73/148/165/179`
- [ ] **`cc_extend_mode` 以代码为准**（`Current < Prev` → `true`），`PID.c:18` 的注释"0表减小"与实现相反 —— `Algorithm/PID.c:18`、`Algorithm/PID.c:91-96`

## 四、共享全局变量与读写权

- [ ] **`IsPowerOn` 由主任务与校准任务共同写**，PIDTask 只在跳闸时写 `false`；无互斥保护，靠"跳闸后主任务 10ms 内接管"的顺序 —— `APP/DpsCoreTask.c:186`、`APP/DpsCoreTask.c:2139`、`Algorithm/calibrate/DPS_Calibrate.c:526`
- [ ] **`Target_Voltage/Target_Current` 被 UI 先直接写、再经 `SetTarget*` 写一次**，靠两侧限幅一致（1..36V / 0.1..10A）才安全 —— `APP/DpsCoreTask.c:1273/1284`、`Algorithm/PID.c:79`
- [ ] **`SetTargetCurrent` 不做限幅**，越界值会暂时存在 `Target_Current` 中并被 OCP 阈值引用 —— `Algorithm/PID.c:91-96`
- [ ] **`Current` 有 <0.01A 归零，`Current_PID` 没有**：CC 判定与 OCP 必须用 `Current_PID` —— `APP/DpsCoreTask.c:831-833`
- [ ] **`current_page`/`previous_page` 类型为文件内私有枚举**，其它组件不可见 —— `APP/DpsCoreTask.c:61-68`、`APP/DpsCoreTask.c:166-167`

## 五、互斥锁与总线占用

- [ ] **I2C3 上只有 DC 这颗 MCP4725，PIDTask / 复位写 DAC / 校准三条路径都必须 `osMutexAcquire(IIC3_MutexHandle, osWaitForever)`** —— `APP/DpsCoreTask.c:854-865`、`APP/DpsCoreTask.c:2151-2156`、`Algorithm/calibrate/DPS_Calibrate.c:522-524`
- [ ] **DAC 只在码值变化时写 I2C**（每 1ms 无条件写 = 约 70µs + 7% CPU）；绕过 `PID_Calculate` 直接写 DAC 后**必须 `PID_InvalidateDacCache()`** —— `Algorithm/PID.h:33-36`、`APP/DpsCoreTask.c:2125-2162`

## 六、时序与中断上下文

- [ ] **ADC 回调里禁止 `osDelay`/`osMutexAcquire`/阻塞 API**，不得写 DAC —— `APP/DpsCoreTask.c:763-844`
- [ ] **`energy` 是 `volatile double`，任务侧必须用 `DPS_GetEnergy()` 短关中断读**，否则 64 位撕裂 —— `APP/DpsCoreTask.c:213-234`
- [ ] **`energy` 必须是 double**：5W 负载增量约 1.2e-6 Wh，float 累到几 Wh 后加法被舍入 —— `APP/DpsCoreTask.c:214-216`
- [ ] **能量步长不能写死 1ms**：TIM8 PSC=0/ARR=2249 → 64 对采样约 0.857ms，须由 `DPS_UpdateEnergyPeriod` 读寄存器刷新 —— `APP/DpsCoreTask.c:51-54`、`APP/DpsCoreTask.c:708-724`、`APP/DpsCoreTask.c:2100-2102`
- [ ] **`DPS_UpdateEnergyPeriod` 必须读 `htim8.Instance->PSC/ARR`**，不能读 `htim8.Init` —— `APP/DpsCoreTask.c:714`
- [ ] **开输出顺序：先复位控制环并写 DAC，再合闸** —— `APP/DpsCoreTask.c:847-851`、`APP/DpsCoreTask.c:878-899`
- [ ] **关输出顺序：断主电源 → 80ms 泄放 → 断 DC/GND** —— `APP/DpsCoreTask.c:901-914`
- [ ] **`SetTargetVoltage` 内含 `osDelay(20)`**，只能在任务上下文调用，禁止放进 PID 循环/回调 —— `Algorithm/PID.c:88`
- [ ] **保护跳闸两段式**：PIDTask 只 `DpsPower_OFF` + 置 `dps_fault_request`，不得在 1ms 节拍里 `osDelay` 泄放 —— `APP/DpsCoreTask.c:2134-2145`
- [ ] **曲线采样用 `osKernelGetTickCount()` 而非循环计数**，否则 10s 窗口变成十几秒 —— `APP/DpsCoreTask.c:1438-1445`
- [ ] **`Resume_DpsCoreTask` 必须先 `PID_Init` + 设置 5V/2A 再重画界面** —— `APP/DpsCoreTask.c:2072-2076`

## 七、采样与校准

- [ ] **电压偏移相加后超 4095 必须钳到满量程，不能回 0**（否则过压被当 0V，控制环与保护同时失效）—— `APP/DpsCoreTask.c:782-786`
- [ ] **电流零点补偿必须在 IIR 之前**，否则 `Current_PID` 带假电流 —— `APP/DpsCoreTask.c:791-793`
- [ ] **电流零点补偿只在 `IsPowerOn` 时施加**，否则截距 B 被重复计入，零点推偏约 1 计数（3.2mA）—— `APP/DpsCoreTask.c:795-802`
- [ ] **补偿量按乘以 `DPS_Voltage_Factor` 后的实际电压计算**（K 量纲为 计数/V）—— `APP/DpsCoreTask.c:789`、`APP/DpsCoreTask.c:800`
- [ ] **诊断扫描必须配对 `DpsSafety_SetScanMode(true/false)`**，期间 OVP/OCP 阈值放宽 1.5 倍、SCP 关闭（P0-18 之后），遗漏则保护一直处于放宽态 —— `APP/DpsSafety.h:58`、`APP/DpsSafety.c:88-95`、`Algorithm/calibrate/DPS_Calibrate.c:353/396`
- [ ] **ADC 时钟**：PLLM=4/PLLN=144/PLLP=2（HCLK 72MHz）、APB2=HCLK/2 → ADC 18MHz，低于 F407 的 36MHz 上限 —— `Core/Src/main.c:166-182`、`APP/DpsCoreTask.c:1926`

## 八、UI 刷新与显示缓存

- [ ] **影子串式刷新：任何整屏重画后必须把 `last_*Msg`/`graph_last_*Msg` 置空**，否则数值不再更新 —— `APP/DpsCoreTask.c:1608-1613`、`APP/DpsCoreTask.c:2230-2233`
- [ ] **`DrawBar` 的 `last_px` 必须在重画轨道底色后手动清零** —— `APP/DpsCoreTask.c:1558-1568`、`APP/DpsCoreTask.c:2253-2261`
- [ ] **从曲线页进入数位编辑时刷新必须继续走曲线页刷新函数**，否则主界面大字盖掉曲线页 —— `APP/DpsCoreTask.c:2392-2401`
- [ ] **故障提示挂着时只处理清除键、不刷新页面**，否则提示框会被数值刷新覆盖 —— `APP/DpsCoreTask.c:1407-1436`
- [ ] **快速设置页遮挡主界面时 `Flush_OutputData = false`**，返回时恢复 `true` —— `APP/DpsCoreTask.c:1744`、`APP/DpsCoreTask.c:1836/1857`

## 九、DpsGraph 渲染约束

- [ ] **`DPS_GRAPH_SAMPLE_NUM(266)` 必须等于绘图区列数**，有编译期 `#error` 校验；一列一点是"滚动只整像素平移"的前提 —— `Task/APP/DpsGraph.c:43-46`、`Task/APP/DpsGraph.h:22-23`
- [ ] **禁止在列与点之间做小数插值**，相位不一致会让历史曲线每帧"蠕动" —— `Task/APP/DpsGraph.c:266-268`
- [ ] **量程换挡必须带迟滞**（越界立刻放宽；收紧判据为"新量程 < 当前 60% 且完全落入旧量程"），且下限先钳 0 —— `Task/APP/DpsGraph.c:226-256`
- [ ] **`lcd_draw_data()` 阻塞到本块 DMA 完成，`block_buf` 才能复用**；`draw_value_tag` 必须在 `render_curves` 之后调用 —— `Task/APP/DpsGraph.c:326-327`、`Task/APP/DpsGraph.c:479-483`、`Task/APP/DpsGraph.c:500-502`
- [ ] **块缓冲固定 2080B（8×130×2），一帧 34 次 DMA**：调大 `BLOCK_W` 会成倍吃 RAM —— `Task/APP/DpsGraph.c:39-40`、`Task/APP/DpsGraph.c:94`
- [ ] **`sample_at` 用两次条件减法代替 `% 266`**，不要简化成取模 —— `Task/APP/DpsGraph.c:124-129`
- [ ] **`nice_step` 不引 `log10f/powf`**（省 libm 体积）—— `Task/APP/DpsGraph.c:138-141`

## 十、内存与体积

- [ ] **线程栈：`DpsCoreTask` 2048B、`PIDTask` 仅 1024B**，新增带大局部数组的调用要重新核算 —— `Core/Src/freertos.c:101`、`Core/Src/freertos.c:114`
- [ ] **大缓冲一律 `static`**：DpsGraph 采样 3192B + 块缓冲 2080B，合计约 5.4KB 静态 RAM（F407**VE** SRAM 128KB 无 CCM）—— `Task/APP/DpsGraph.c:84`、`Task/APP/DpsGraph.c:94`
- [ ] **`dps_adc_raw_buf[128]` 为 DMA 半字目标**，必须保持 `uint16_t` 对齐 —— `APP/DpsCoreTask.c:201`
- [ ] **全工程禁 `printf("%f")`**，一律走 `format.h` 定点格式化（省约 4KB Flash）—— `APP/DpsCoreTask.c:513-703`、`Task/APP/DpsGraph.c:174/337`

## 十一、界面动效（Phase 4 第一批）

- [ ] **DPS 焦点框/快速设置高亮动画统一在 `Start_DpsCoreTask` 主循环里 tick**（同一 `ui_now`，位于 `page_refreshers` 之后）；不要在按键处理里直接画终态，只有打断/整页重绘才 `finish/stop`。焦点框擦除色必须用页面底色 `0x29a7`；快速设置项背景色过渡用 `0x75ff/0x632c`。
- [ ] **快速设置页高亮必须按 `current_option`**（已修复原来固定 `i==0` 的 P1-18 问题）；项文本格式化用局部 ≥20 字节缓冲，不要再用全局 12 字节 `setN` 缓存。
- [ ] **DPS 整页重绘（`DrawDpsMainBasicElement` / `DrawDpsGraphPage`）开始必须停止焦点动画**，由整页重绘画终态；快速设置动画只在 `PAGE_QUICK_MENU` 运行，离开后自动停。

## 十二、保护提示动效（Phase 4 第四批）

- [ ] **保护提示文字/警示条必须首帧立即上屏**：`Dps_DrawProtectDialog` 先完整画保护码、OUTPUT OFF、SET CLEAR 和通栏红条，再启动边线动画；禁止改用滑入、延迟入场或遮住文字。
- [ ] 保护动画只改警示条上下 2px 边线（y146..147 / y205..206）颜色，240ms 从 `0xFFE0` 淡到 `0xF800`；故障分支和 DAC 未就绪分支的 `osDelay(10)` 前都调用 `dps_protect_anim_tick`。
- [ ] `DrawDpsMainBasicElement` 开头 `dps_protect_anim_stop`；故障清除/整页重画后不能留下高亮边线。

## 十三、上位机远程操作（2027-01-02 新增；原操作已实机验证，本轮目标显示同步未上板）

- [ ] **远程请求只能在 DPS 主任务上下文执行**：串口任务只经单槽邮箱（`s_dps_remote_state` 0/1/2/3）提交并等待；实际 `SetTargetCurrent/SetTargetVoltage`、`Dps_TurnOutputOff`、`Dps_TurnOutputOn`、清故障与重画都在 `Dps_Remote_Service()` 中执行（`Task/APP/DpsCoreTask.c:1119`，循环顶部 `Task/APP/DpsCoreTask.c:1383` 调用）。不要在 `Serial_HandleDps` 等串口/中断上下文直接调用 `Dps_TurnOutputOn/Off` 或写 `IsPowerOn`。
- [ ] **远程请求的等待与清理**：`Dps_Remote_Request()`（`Task/APP/DpsCoreTask.c:1051`）要求 `RunningApp==APP_POWER`，否则立即失败；state=1 超 300ms 或离开 APP 取消，state=2 超 1200ms 或离开 APP 丢弃结果，总等待 1300ms；仅 state 仍为 2 时完成方才能置 3。`Suspend_DpsCoreTask`（`1987`、`2003`）与 `Resume_DpsCoreTask`（`2018`）都调用 `Dps_Remote_Abort()`，防止切换 APP 后残留请求在恢复时执行。
- [ ] **远程设定只改目标、不置输出**：`DPS_Remote_SetTarget`（`Task/APP/DpsCoreTask.c:1102`）校验 1..36V / 0.1..10A；`Dps_Remote_Service` 要求无 `dps_fault_shown`、无 `dps_dac_alert` 才调用 `SetTargetCurrent(i)` → `SetTargetVoltage(v)`，不得借远程设定合闸。
- [ ] **远程目标显示必须同步设备界面**：`Dps_Remote_Service` 在 SET_TARGET 成功后调用 `Dps_RefreshTargetDisplay()`（`Task/APP/DpsCoreTask.c:1500`）；它按当前页面选择主界面/曲线页坐标，更新目标文字与进度条，不得整页重画、改变输出或切换页面。
- [ ] **远程开输出必须复用既有安全路径**：`DPS_Remote_SetOutput`（`Task/APP/DpsCoreTask.c:1110`）开输出仅在无保护/DAC 提示且 `DpsSafety_GetFault()==NONE` 时调用 `Dps_TurnOutputOn()`（写 DAC→`DpsSafety_Reset`→合闸）；`Dps_TurnOutputOn()` 失败要弹 `Dps_ShowDacAlert` 且不得合闸。不得绕过 `DpsSafety` 直接写 DAC/合闸；关输出调用既有 `Dps_TurnOutputOff()`，不得删减其泄放时序。
- [ ] **远程清除提示等于设备单击清除，不自动开输出**：`DPS_Remote_ClearAlert`（`Task/APP/DpsCoreTask.c:1114`）→ DAC 提示只清标志；保护提示清 `dps_fault_shown` 并 `DpsSafety_ClearFault()`；仅锁存故障也清锁存；只有原先有提示时才重画主界面并 `StartBeezer(0)`；**任何分支都不得置 `IsPowerOn`**。
- [ ] **设备默认值不能被远程功能改掉**：`Resume_DpsCoreTask` 仍强制 `SetTargetVoltage(5.0f)` / `SetTargetCurrent(2.0f)`、输出关闭（`Task/APP/DpsCoreTask.c:2075-2076`）；“保留原设定”是上位机在当前连接会话内保存并在切回电源 APP 后重新下发目标，只设目标、不置输出，缓存不写入设备 Flash。
- [ ] **远程遥测只读**：`DPS_Remote_GetStatus`（`Task/APP/DpsCoreTask.c:1020`）只做快照，不改任何状态；`alert` 编码 0 无 / 1..3 保护提示 / 4 DAC 未就绪，`fault` 取 `DpsSafety_GetFault()` 锁存码，`app` 取 `RunningApp`。
