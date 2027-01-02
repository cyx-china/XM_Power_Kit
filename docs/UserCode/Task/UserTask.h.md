# UserTask.h（Task 层总头文件）

> 目录型文档 | 代码行数：283 | 最后核对：2027-01-02（工作区，基线 `0351e75`；DPS/DSO/AWG/DMM/PD 远程声明曾在此前实机验证，本轮新增 DSO 设置/暂停帧声明尚未上板验证）

## 一、总作用

它是 `UserCode/Task/` 目录下所有 `.c` 的**公共头文件**：把任务之间共享的类型（绘图命令、APP 枚举）、全局变量（传感器值、APP 状态）、以及"挂起/恢复"这组跨任务 API 集中声明在一处。

它不是一个实体的实现，而是一张**跨任务契约表**：谁想控制另一个任务的运行状态，就从这里找函数；谁想看别的任务产出的全局量，也从这里找 `extern`（句柄类则去 [os_handles](../os_handles.md)）。

## 二、对外接口 / 目录：宏与版本

| 符号 | 位置 | 说明 |
|---|---|---|
| `SYS_VERSION_CODE` | `UserTask.h:35` | `"STM32F407VE.270103.Rel.0018"`；OTA 用它和 bootloader 记录的版本比对（`OtaService.c:232`） |
| `VERSION_STR` | `UserTask.h:36` | `"Rel.0018"` 给人看的短版本 |
| `Sys_Version[30]` | `UserTask.h:38`（定义 `main.c:45`） | 运行期版本串，初始化为 `SYS_VERSION_CODE` |

## 三、目录：类型

| 类型 | 位置 | 说明 |
|---|---|---|
| `LcdFlushType` | `UserTask.h:65`–`78` | 绘图命令枚举：`CLEAR_SCREEN=0` … `DRAW_IsoscelesTriangle=11` |
| `GFX_DrawCommand_t` | `UserTask.h:81`–`92` | 一条绘图命令；坐标打包成 `(x<<16)|y`，`param1/param2` 复用 |
| `refresh_msg_t` | `UserTask.h:95`–`101` | 消息块：`draw_command` + `msg_mem`/`cmd_mem`（释放用） |
| `Triangle_Direction_e` | `UserTask.h:103`–`108` | `Triangle_UP=0` / `RIGHT` / `DOWN` / `LEFT` |
| `AppListType` | `UserTask.h:115`–`124` | APP 枚举：`APP_NONE=0`、`APP_HOME`、`APP_POWER`、`APP_DSO`、`APP_AWG`、`APP_DMM`、`APP_PD`、`APP_CAL`；新增 APP 只能插在 `APP_CAL` 之前 |
| `DpsRemoteStatus_t` | `UserTask.h:143`–`154` | 上位机遥测只读快照：`app`（RunningApp）、`mode`（0=CV/1=CC）、`output_on`、`fault`（锁存故障码）、`alert`（0 无 / 1..3 保护提示 / 4 DAC 未就绪）、`voltage/current/power`（显示值）、`target_voltage/target_current`（目标值） |
| `DsoRemoteStatus_t` | `UserTask.h:163`–`184` | DSO 只读快照：`app/time_base/v_div/couple/edge/trigger_mode/flags`（bit0 暂停、bit1 测量有效、bit2 触轨、bit3 叠层显示）、`timing_valid`（bit0 TR、bit1 TF、bit2 +PW、bit3 -PW）、`freq_hz/duty_pct_x100/vpp_mv/vmax_mv/vmin_mv/vavg_mv/vrms_mv`、`rise_time_ns/fall_time_ns/pos_width_ns/neg_width_ns`、`sample_rate_hz` |
| `AwgRemoteStatus_t` | `UserTask.h:186`–`195` | AWG 状态快照：`app/wave(0..13)/output_on`、`freq_hz/duty_pct`、`amp_mv/bias_mv` |
| `DmmRemoteStatus_t` | `UserTask.h:197`–`207` | DMM 状态快照：`app/page(0=V/1=A/2=电阻/3=二极管)/hold/rel_on/res_range(0=2K/1=30K)/ol/shorted` 与主读数 `value` f32（V/A/Ω；二极管短路时为等效电阻Ω，否则正向压降V） |
| `PdRemoteStatus_t` | `UserTask.h:209`–`221` | PD 状态快照：`app/online/sel(0..5)/pending/status_raw`、`cur_limit_ma/pending_mv`、`input_voltage_mv/input_current_ma/input_power_mw` |
| `DsoRemoteFrameInfo_t` | `UserTask.h:226`–`237` | DSO 暂停帧元数据：`app`、帧采集时的 `time_base/v_div/couple/edge/trigger_mode/flags`、`total` 点数与 `sample_rate_hz`；配合 `DSO_REMOTE_WAVE_POINTS=601`（`UserTask.h:225`）使用，采样点由 `DSO_Remote_ReadFrame` 读取 |

## 四、目录：API 一览

| 符号 | 位置（声明） | 实现在 | 作用 |
|---|---|---|---|
| `WakeUp(void)` | `UserTask.h:62` | `SensorTask.c:155` | 重新开始休眠计时；睡眠中则恢复亮度 |
| `Sensor_ResetIdleTimer(void)` | `UserTask.h:63` | `SensorTask.c:151` | 只复位计时 |
| `StartBeezer(uint16_t time_ms)` | `UserTask.h:129` | `IndevDetectTask.c:75` | 投 `time_ms` 到 `BeezerQueue`（0 = 用设置里的时长） |
| `Suspend_IndevDetectTask(void)` | `UserTask.h:131` | `IndevDetectTask.c:81` | 复位按键/编码器状态并停扫（**不挂线程**，见陷阱） |
| `Resume_IndevDetectTask(void)` | `UserTask.h:132` | `IndevDetectTask.c:87` | 恢复扫描 |
| `Start_GuiTask(void*)` | `UserTask.h:135` | `Gui/gui_task.c` | 任务入口（已在 `freertos.c` 创建） |
| `Suspend_GuiTask(void)` | `UserTask.h:136` | `Gui/gui_task.c` | 挂起 GUI |
| `Resume_GuiTask(void)` | `UserTask.h:137` | `Gui/gui_task.c` | 恢复 GUI |
| `DPS_Remote_GetStatus(DpsRemoteStatus_t*)` | `UserTask.h:156` | `APP/DpsCoreTask.c:1020` | 只读电源遥测快照（任意 APP 可读，数据仅 `APP_POWER` 有效） |
| `DPS_Remote_SetTarget(float,float)` | `UserTask.h:157` | `APP/DpsCoreTask.c:1102` | 投递远程目标设定（1..36V / 0.1..10A），不改输出；只允许 `APP_POWER`，内部等 DPS 任务完成 |
| `DPS_Remote_SetOutput(bool)` | `UserTask.h:158` | `APP/DpsCoreTask.c:1110` | 投递远程开关输出请求；开输出走既有 `Dps_TurnOutputOn` 安全流程，失败保持关闭 |
| `DPS_Remote_ClearAlert(void)` | `UserTask.h:159` | `APP/DpsCoreTask.c:1114` | 投递清提示请求；清保护/DAC 提示及锁存，不打开输出 |
| `DSO_Remote_GetStatus(DsoRemoteStatus_t*)` | `UserTask.h:223` | `APP/DsoTask/DsoCoreTask.c:1944` | 只读示波器快照（任意 APP 可读，数据仅 `APP_DSO` 有效） |
| `DSO_Remote_SetSettings(uint8_t,uint8_t,uint8_t,uint8_t,uint8_t)` | `UserTask.h:238` | `APP/DsoTask/DsoCoreTask.c:2053` | 经 DSO 任务邮箱改时基/垂直档位/耦合/触发沿/触发模式；要求 `APP_DSO`，越界/忙/失败返回 false |
| `DSO_Remote_SetPaused(bool)` | `UserTask.h:240` | `APP/DsoTask/DsoCoreTask.c:2079` | 经邮箱暂停/继续示波器；继续时重新武装采集；要求 `APP_DSO` |
| `DSO_Remote_CaptureFrame(DsoRemoteFrameInfo_t*)` | `UserTask.h:241` | `APP/DsoTask/DsoCoreTask.c:2101` | 仅暂停（含单次触发完成）时复制 601 点显示缓冲到稳定快照并返回同帧元数据；运行中拒绝 |
| `DSO_Remote_ReadFrame(uint16_t,uint8_t*,uint16_t)` | `UserTask.h:242` | `APP/DsoTask/DsoCoreTask.c:2113` | 从已抓取快照按 offset/count 复制采样点，返回实际复制数；越界/无快照返回 0 |
| `AWG_Remote_GetStatus(AwgRemoteStatus_t*)` | `UserTask.h:243` | `APP/AwgTask.c:635` | 只读 AWG 快照（任意 APP 可读，数据仅 `APP_AWG` 有效） |
| `AWG_Remote_Apply(...)` | `UserTask.h:244` | `APP/AwgTask.c:652` | 经 AWG 任务单槽邮箱应用 wave/freq/duty/amp/bias；要求 `APP_AWG`；越界/忙/失败返回 false |
| `AWG_Remote_SetOutput(bool)` | `UserTask.h:246` | `APP/AwgTask.c:676` | 经单槽邮箱开/关 AWG 输出；开输出时生成失败会停止并返回 false；要求 `APP_AWG` |
| `DMM_Remote_GetStatus(DmmRemoteStatus_t*)` | `UserTask.h:247` | `APP/DmmCoreTask.c:1119` | 只读万用表快照（任意 APP 可读，数据仅 `APP_DMM` 有效） |
| `DMM_Remote_SetPage(uint8_t)` | `UserTask.h:248` | `APP/DmmCoreTask.c:1193` | 经 DMM 任务邮箱切页（0..3）；换页关 HOLD/清 REL；要求 `APP_DMM` |
| `DMM_Remote_SetHold(bool)` | `UserTask.h:249` | `APP/DmmCoreTask.c:1201` | 经 DMM 任务邮箱设置 HOLD（只冻结显示刷新）；要求 `APP_DMM` |
| `DMM_Remote_ToggleRel(void)` | `UserTask.h:250` | `APP/DmmCoreTask.c:1209` | 经 DMM 任务邮箱切换 REL；二极管页拒绝；要求 `APP_DMM` |
| `PD_Remote_GetStatus(PdRemoteStatus_t*)` | `UserTask.h:251` | `APP/PdTask.c:530` | 只读 PD 快照（任意 APP 可读，数据仅 `APP_PD` 有效） |
| `PD_Remote_Request(uint8_t)` | `UserTask.h:252` | `APP/PdTask.c:548` | 经 PD 任务邮箱请求 0..5 档电压；要求 `APP_PD`，复用 `pd_apply`（在线/28V EPR/I2C 校验）；真实改变输入且退出后保持 |
| `Suspend_DpsCoreTask(void)` | `UserTask.h:254` | `APP/DpsCoreTask.c:2013` | 先取消远程请求，再关输出并挂起 DPS/PID 任务 |
| `Resume_DpsCoreTask(void)` | `UserTask.h:255` | `APP/DpsCoreTask.c:2043` | 先取消远程请求，恢复 DPS；设备固定回到 5V/2A、输出关闭（上位机可随后恢复保存的目标） |
| `Suspend_CalibrateTask(void)` | `UserTask.h:259` | `APP/CalibrateTask.c:287` | 见 [CalibrateTask](CalibrateTask.md) |
| `Resume_CalibrateTask(void)` | `UserTask.h:260` | `APP/CalibrateTask.c:293` | 同上 |
| `Calibrate_ReturnToMain(void)` | `UserTask.h:263` | `APP/CalibrateTask.c:277` | 校准子模块返回主界面 |
| `Suspend_AwgTask(void)` | `UserTask.h:266` | `APP/AwgTask.c:1178` | 先取消远程邮箱，挂起任务与按键扫描；**不停波形输出**（APP_AWG 离开后输出保持） |
| `Resume_AwgTask(void)` | `UserTask.h:267` | `APP/AwgTask.c:1189` | 先取消远程邮箱，按 `IsOutputOn` 重发/停止并恢复界面与任务 |
| `Start_PdTask(void*)` | `UserTask.h:271` | `APP/PdTask.c:631` | PD 任务入口 |
| `Suspend_PdTask(void)` | `UserTask.h:272` | `APP/PdTask.c:668` | 取消远程邮箱后挂起 PD；不撤回诱骗电压 |
| `Resume_PdTask(void)` | `UserTask.h:273` | `APP/PdTask.c:674` | 取消远程邮箱后重探/重画并恢复 PD |
| `Resume_DmmTask(void)` | `UserTask.h:276` | `APP/DmmCoreTask.c:1744` | 取消远程邮箱后恢复 DMM |
| `Suspend_DmmTask(void)` | `UserTask.h:277` | `APP/DmmCoreTask.c:1805` | 取消远程邮箱后挂起 DMM |
| `Suspend_DsoCoreTask(void)` | `UserTask.h:280` | `APP/DsoTask/DsoCoreTask.c:2260` | 挂起 DSO |
| `Resume_DsoCoreTask(void)` | `UserTask.h:281` | `APP/DsoTask/DsoCoreTask.c:2278` | 恢复 DSO |

## 五、目录：它引出的全局变量

| 变量 | 类型 | extern 位置 | 定义位置 | 写入者 | 说明 |
|---|---|---|---|---|---|
| `hadc1` / `hdma_adc1` | `ADC_HandleTypeDef` / `DMA_HandleTypeDef` | `UserTask.h:32`–`33` | `Core/Src/adc.c` / `dma.c` | CubeMX | ADC1 同步采样 |
| `Sys_Version` | `char[30]` | `UserTask.h:38` | `Core/Src/main.c:45` | 启动初始化 | 版本串 |
| `hmcp4725_DC` / `hmcp4725_OSC` | `MCP4725_HandleTypeDef` | `UserTask.h:41`–`42` | `InitTask.c:46`–`47` | InitTask | 两路 DAC |
| `Input_Voltage` / `Input_Current` / `Input_Power` | `volatile float` | `UserTask.h:53`–`55` | `SensorTask.c:43`–`45` | SensorTask | 输入电参量 |
| `DCDC_Temperature` | `volatile float` | `UserTask.h:57` | `SensorTask.c:41` | SensorTask | DCDC 温度 |
| `Fan_Duty_Cycle` | `volatile uint8_t` | `UserTask.h:59` | `SensorTask.c:47` | SensorTask | 风扇占空比 |
| `IsSleeping` | `volatile bool` | `UserTask.h:61` | `SensorTask.c:49` | SensorTask **与** `gui_settings.c:214` | 休眠标志（多写者） |
| `DrawData_Done_SemHandle` | `osSemaphoreId_t` | `UserTask.h:112` | `LcdFlushTask.c:34` | LcdFlushTask | `DRAW_DATA` 完成信号（不在 os_handles.h 里） |
| `RunningApp` | `AppListType` | `UserTask.h:126` | `PageSelectTask.c` | PageSelectTask（切换过程中短暂为 `APP_NONE`） | 当前运行的 APP；远程命令/文件门禁/遥测都读取它 |
| `PowerMode` | `volatile bool` | `UserTask.h:140` | `APP/DpsCoreTask.c:169` | `Algorithm/PID.c` | DPS 工作模式：`false`=CV、`true`=CC（**不是输出开关**，输出开关是 `IsPowerOn`） |

## 四、依赖关系

- 依赖：`font.h`、`images.h`（`FontInfo`/`ImageInfo`）、`MCP4725.h`、`stm32f4xx_hal.h`、`cmsis_os2.h`、`Keys.h`（`KeyEventMsg_t`、`KEY_*`）。
- 被依赖：`Task/` 全目录、`Manager/UserDefineManage.c`、`freertos.c`。

## 五、约束与陷阱

- **`APP_CAL` 必须永远是 `AppListType` 的最后一项**（`UserTask.h:123` 注释）：`PageSelectTask.c:53` 用 `TargetApp > APP_CAL` 做越界校验。在它后面加 APP 会导致新 APP 永远切不过去。
- `APP_NONE` 必须是 0：`PageSelectTask` 用 `<= APP_NONE` 判定"空/非法"（`PageSelectTask.c:53`）。
- **`GFX_DrawCommand_t` 是刻意压缩过的结构**（`UserTask.h:80` 注释"这里扣扣索索省点内存"）：坐标打包成 32 位、`param1/param2` 复用到 6 种图元。加字段前先算 16 块静态池的总开销（`lcd_draw_api.c:15`）。`param1/param2` 的语义**随 `flush_type` 变化**，没有类型保护。
- **所有远程控制接口只能在任务上下文调用**：`DPS_Remote_*`、`AWG_Remote_*`、`DMM_Remote_*`、`DSO_Remote_*`、`PD_Remote_Request` 会阻塞等待对应 APP 任务执行（DPS 最长约 1.3s、AWG 约 0.8s、DMM 约 0.5s、DSO 约 0.5s、PD 约 0.8s），不得在中断里调用；也禁止从其他任务直接写 `Target_*`/`IsPowerOn`、AWG 参数、DMM 页面/REL、DSO 时基/档位/暂停状态或 CH224A 档位寄存器。各 `*RemoteStatus_t` 只用于只读快照。
- **远程接口的 APP 约束**：`*_Remote_GetStatus` 只读快照，任意 APP 可调用并带 `app` 字段；`DPS_Remote_SetTarget/SetOutput/ClearAlert` 要求 `APP_POWER`，`AWG_Remote_Apply/SetOutput` 要求 `APP_AWG`，`DMM_Remote_SetPage/SetHold/ToggleRel` 要求 `APP_DMM`，`DSO_Remote_SetSettings/SetPaused/CaptureFrame` 要求 `APP_DSO`（抓帧还要求处于暂停态），`PD_Remote_Request` 要求 `APP_PD`，否则返回 false。`Suspend_*`/`Resume_*` 必须取消各自单槽邮箱（Abort），避免跨 APP 的残留请求执行；`Suspend_AwgTask` 仍不停波形，`Suspend_PdTask` 仍不撤回诱骗电压。
- **DSO 暂停帧快照约束**：`DSO_Remote_CaptureFrame` 只能在 `Is_Pause`（含单次触发自动停帧）时抓帧，返回的元数据与 601 点显示缓冲来自同一帧；`DSO_Remote_ReadFrame` 只读稳定快照，调用方必须按 `offset/count` 分段并校验返回值。串口 0x50 的 16 字节元数据布局与 `DsoRemoteFrameInfo_t` 对应；0x51 每片最多 400 点。显示码 0~255 是屏幕缩放/钳位值，不是原始 ADC 校准值。
- **远程 DPS 接口只能在任务上下文调用**：`DPS_Remote_SetTarget/SetOutput/ClearAlert` 会阻塞等待 DPS 主任务执行（最长约 1.3 s），不得在中断里调用；`DpsRemoteStatus_t` 只用于只读快照，写操作一律走 `DPS_Remote_*`，串口任务不得直接写 `Target_*`/`IsPowerOn` 或调用 `Dps_TurnOutputOn/Off`。
- `LcdFlushType` 的顺序是协议的一部分：`lcd_draw_api.c` 里 `lcd_draw_send_cmd` 直接传枚举值，`LcdFlushTask.c:59` 的 `switch` 按值分派，两端必须同步改。
- **`Suspend_IndevDetectTask` / `Resume_IndevDetectTask` 并不挂起线程**（`IndevDetectTask.c:81`–`90`）：只是重置按键状态并翻转 `IsIndevDetectTaskRunnin` 标志，任务本身仍在 10 ms 轮询。名字有误导性。
- 所有 `Suspend_*`/`Resume_*` 内部都会调用 RTOS API，**不能在中断上下文调用**。
- `IsSleeping` 有两个写者（SensorTask 与 `gui_settings.c:214`），且后者不恢复亮度。
- `Input_*` / `DCDC_Temperature` 是 `volatile` 但**没有快照机制**：读 `Input_Voltage` 与 `Input_Current` 再相乘得到的功率，可能与 `Input_Power` 不一致（跨过一次 125 ms 更新）。

## 六、待确认

- `Start_GuiTask` / `Start_PdTask` 在这里声明，但它们对应的任务已经在 `freertos.c` 里静态创建并启动；这两个 `Start_*` 是否还有其它调用者（例如重新创建任务的路径）在本次通读范围内未找到。
- `refresh_msg_t.msg_mem` / `cmd_mem` 两个字段在改为静态池之后是否还被 `LcdDraw_ReleaseMsg` 使用，需要看 `lcd_draw_api.c:52` 的实现——目前释放逻辑按 `offsetof` 反推块地址，并不读这两个指针。
