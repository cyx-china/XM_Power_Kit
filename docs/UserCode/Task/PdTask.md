# USB PD 检测与诱骗任务（PdTask.c）

> 组件文档 | 源码路径：UserCode/Task/APP/ | 代码行数：689 | 最后核对：2027-01-02（工作区，基线 0351e75；远程遥测/请求已在实机离线芯片条件下验证）

## 一、总作用

USB PD APP：周期读 [CH224A](../Drivers/CH224A.md)（后文 `[CH224A]`）的 0x09 协议状态与 0x50 电流档位，点亮 BC1.2 / QC2 / QC3 / PD / EPR / AVS 六个指示；同时提供 **5V / 9V / 12V / 15V / 20V / 28V 六档诱骗**，把选择写进 0x0A 让芯片重新协商。实测电压/电流/功率直接取 SensorTask 算好的 INA226 全局量（`Input_Voltage/Current/Power`），本文件只做显示与"协商是否到位"的判定。

2027-01-02 新增上位机远程能力：`PD_Remote_GetStatus`（只读在线/档位/协商/协议位/电流上限/实测输入 V/I/P）与 `PD_Remote_Request`（请求 5/9/12/15/20/28V）。请求经 PD 任务上下文单槽邮箱 `Pd_Remote_Service` 执行，要求 `RunningApp==APP_PD`，复用 `pd_apply` 的离线与 28V EPR 校验；`pd_apply` 改为返回 bool。请求会真实改变输入供电且退出 APP 后保持，失败时只显示临时提示、不置协商中。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_PdTask` | 函数 | `APP/PdTask.c:631` | 任务体；入口自挂起，`Core/Src/freertos.c:370` 创建（栈 512×4 B）；每轮按键后调用 `Pd_Remote_Service()` |
| `Suspend_PdTask` | 函数 | `APP/PdTask.c:668` | 先 `Pd_Remote_Abort()`，再挂起按键扫描并挂起任务（不撤回已请求的诱骗电压） |
| `Resume_PdTask` | 函数 | `APP/PdTask.c:674` | 先 `Pd_Remote_Abort()`，再重探芯片→清协商/提示/电流状态→整页重画→唤醒→恢复按键扫描 |
| `CH224A_ST_BC12/QC2/QC3/PD/EPR_ACTIVE/EPR_EXIST/AVS_EXIST` | 宏（外部使用） | `CH224A.h:44-50` | 本文件按位解析 0x09 |
| 布局/时序常量 `PD_VOLT_NUM=6`、`PD_REFRESH_LOOPS=10`、`PD_REPROBE_MS=1000`、`PD_PENDING_MS=1000`、`PD_NOTICE_MS=1600` | 宏 | `APP/PdTask.c:62-66` | 档位数、10×20 ms 刷新、掉线重探、协商超时、临时提示停留 |
| `s_badges[6]`, `s_volts[6]`, `s_volt_mv[6]` | 静态常量表 | `APP/PdTask.c:82/91/470` | 指示灯文字+掩码、档位枚举顺序、档位 mV（5…28 kV） |

本文件**没有对其他文件可见的全局变量**，全部状态是 `static`。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void pd_draw_badges(void)` | `APP/PdTask.c:125` | 画 6 个协议指示块；亮灭 = `s_online && (s_status_raw & mask)` |
| `static void pd_draw_chip(uint8_t index)` | `APP/PdTask.c:163` | 画单个档位块静态终态；选中描边/文字 `PD_COL_ACC`；最后一档在 `EPR_EXIST` 未置位时未选中文字置灰（**仅视觉，不禁止请求**）；实际按色绘制在 `pd_draw_chip_colors()` |
| `static void pd_draw_page(void)` | `APP/PdTask.c:233` | 整页重画（顶栏在线状态、指示块、实测卡片、请求区、底部提示），并停止档位/状态动画、把 4 个影子串置空强制全刷 |
| `static void pd_draw_value(uint16_t x, uint16_t y, const char *text, char *shadow, size_t shadow_size, uint16_t color, uint16_t bg)` | `APP/PdTask.c:270` | 影子串比较，不同才 `lcd_draw_string` |
| `static void pd_draw_status(const char *text, uint16_t color)` | `APP/PdTask.c:285` | 状态行：文本立即换成新状态，仅文字颜色做旧色→新色过渡；首次绘制/整页重画后立即按目标色画 |
| `static void pd_update_status_text(void)` | `APP/PdTask.c:328` | 状态行优先级：临时提示未到期 > 离线 > `raw==0` 未握手 > 协商中 > PD(带电流) > QC3 > QC2 > BC1.2 |
| `static void pd_refresh(void)` | `APP/PdTask.c:376` | 20×10≈200 ms 一次：离线则每 1 s `CH224A_Probe`；在线读 0x09（变化才重画）与 0x50；判定协商是否完成；刷新 V/I/P 与状态行 |
| `static void pd_go_home(void)` | `APP/PdTask.c:446` | 蜂鸣 + 压 `APP_HOME` 进 `AppSwitchQueueHandle`（超时 10 tick） |
| `static void pd_select(int8_t dir)` | `APP/PdTask.c:452` | 档位下标循环移动，启动旧/新两个块的 120ms 选中过渡（原实现为直接重画 6 个块） |
| `static void pd_show_notice(const char *text)` | `APP/PdTask.c:473` | 写 `s_notice`，`s_notice_until = now + 1600 ms`，期间状态行不被覆盖 |
| `static bool pd_apply(void)` | `APP/PdTask.c:481` | 诱骗下发：离线提示并返回 false→28V 且无 `EPR_EXIST` 拒绝返回 false→`CH224A_RequestVoltage` 失败返回 false→成功置 `s_pending`/`s_pending_mv` 并返回 true |
| `static void pd_key_handler(KeyEventMsg_t msg)` | `APP/PdTask.c:614` | 旋转/UP/DOWN = 选档；SET/ENCODER 短按 = `pd_apply`；MODE 单击/长按 = `pd_go_home`；ENCODER 长按 = `pd_go_home` |
| `void Start_PdTask(void *argument)` | `APP/PdTask.c:631` | 自挂起→清状态→`CH224A_Probe`→画页→循环 `osMessageQueueGet(...,20)` 取键，每轮 tick 档位块与状态颜色动画，每 10 圈刷一次 |
| `void Suspend_PdTask(void)` | `APP/PdTask.c:668` | `Suspend_IndevDetectTask` + 挂起自身（**不撤回已请求的电压**） |
| `void Resume_PdTask(void)` | `APP/PdTask.c:674` | 见接口表；`s_online = CH224A_Probe()` 重新探测 |

### 3.1 档位块选中动效（Phase 4 第二批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void pd_draw_chip_colors(uint8_t index, uint16_t border, uint16_t text)` | `APP/PdTask.c:143` | 用指定边框色/文字色画一个档位块（填充固定 `PD_COL_CHIP`） |
| `static uint16_t pd_chip_unsel_text_color(uint8_t index)` | `APP/PdTask.c:158` | 未选中文字色；28V 且无 `EPR_EXIST` 时为 `PD_COL_DIM`，否则 `PD_COL_TEXT` |
| `static void pd_chip_anim_stop(void)` | `APP/PdTask.c:171` | 停止并清状态；`pd_draw_page` 开头调用 |
| `static void pd_chip_anim_finish(void)` | `APP/PdTask.c:177` | 旧块画未选中终态、新块画选中终态（显式指定色，不依赖当前 `s_sel`） |
| `static void pd_chip_anim_start(int from, int to, uint32_t now_ms)` | `APP/PdTask.c:193` | 启动旧块→未选中、新块→选中的 120ms、20ms/步过渡 |
| `static void pd_chip_anim_tick(uint32_t now_ms)` | `APP/PdTask.c:209` | 每轮 Poll，只重画旧/新两个档位块的边框与文字 |

- 选中色 `PD_COL_ACC`（边框/文字），未选中色 `PD_COL_CHIP`（边框）与 `PD_COL_TEXT/PD_COL_DIM`（文字）；填充不参与动画。
- 页面整页重画时停止动画；选择档位时启动，快速连转由 `pd_chip_anim_start` 先落上一段终态再重开。
- 动画帧不读写 CH224A，也不改变 `s_sel` 或协商状态；`28V` 的 EPR 置灰语义保持不变。

### 3.2 状态行颜色过渡（Phase 4 第三批）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void pd_status_redraw(const char *text, uint16_t color)` | `APP/PdTask.c:279` | 擦状态行并画文字，记录当前显示颜色 `s_pd_status_shown` |
| `static void pd_status_anim_tick(uint32_t now_ms)` | `APP/PdTask.c:314` | 120ms、20ms/步插值旧色→新色；完成时把 `s_pd_status_shown` 落到目标色 |

- 状态文本在 `pd_draw_status` 里**立即更新**；颜色过渡只改变文字颜色，不延迟"未检测到/未握手/协商中/握手成功"的可见时机。
- 状态重复上报（文本与目标色都未变）直接返回；新文本或新颜色到来时先停旧过渡，从当前显示色继续。
- 整页重画时停止状态动画并清 `s_pd_status_have`，让下一次状态刷新强制重画。

### 检测与诱骗两种状态

| | 检测（只读） | 诱骗（写寄存器） |
|---|---|---|
| 触发 | `pd_refresh` 每 200 ms | `pd_apply`（设备按键或上位机 `PD_Remote_Request`，均要求设备运行 APP_PD） |
| I2C 操作 | 0x09（`CH224A_ReadStatus`）+ 0x50（`CH224A_ReadMaxCurrentMa`） | 0x0A 写 1 字节 |
| 前置条件 | `s_online` | `s_online`；28V 额外要求 0x09 的 `EPR_EXIST`（BIT5） |
| 结果反馈 | 指示块亮灭 + 状态行 | `s_pending=1`，状态行"协商中 X ..."，实测电压进入 5 % 或 ±0.5 V 容差即结束，否则 1000 ms 超时 |
| 副作用 | 读失败即置 `s_online=0` 并每秒重探 | 不改 `UserParam`，不持久化；退出 APP 后电压保持 |

### 3.3 远程控制（上位机协议 0x4C-0x4D）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Pd_Remote_Abort(void)` | `APP/PdTask.c:521` | 关中断清空远程邮箱状态；`Suspend_PdTask`/`Resume_PdTask` 开头调用 |
| `void PD_Remote_GetStatus(PdRemoteStatus_t *out)` | `APP/PdTask.c:530` | 只读快照：`app/online/s_sel/pending/status_raw/cur_limit_ma/pending_mv/Input_Voltage/Input_Current/Input_Power`，按协议转 mV/mA/mW；任意 APP 可读，24 字节遥测 |
| `bool PD_Remote_Request(uint8_t volt_index)` | `APP/PdTask.c:548` | 校验 0..5（5/9/12/15/20/28V）与 `RunningApp==APP_PD`，经单槽邮箱等待 PD 任务执行 `pd_apply`；返回是否成功发起请求（离线/无 EPR/总线失败/忙/超时均 false） |
| `static void Pd_Remote_Service(void)` | `APP/PdTask.c:586` | 在 PD 任务循环中取走请求：若 `s_sel != idx` 先改 `s_sel` 并启动档位块选中动画（`pd_chip_anim_start`），再调用 `pd_apply()` 写回结果；`Start_PdTask` 每轮调用 |

远程请求与设备按键复用同一 `pd_apply`：离线、28V 无 `EPR_EXIST`、`CH224A_RequestVoltage != HAL_OK` 都返回 false；失败时仅显示临时提示，不置 `s_pending`。请求是真实硬件行为：会改变 CH224A 诱骗档位与输入供电，退出 APP 后仍保持（`Suspend_PdTask` 不撤回），上位机要求在确认框中明确警告；离线时 28V 按钮禁用、其余请求返回设备忙，输入电压不变。24 字节遥测字段见 [SerialCoreTask](SerialCoreTask.md) §5.1 的 0x4C 行。
## 四、依赖关系

- 依赖：[CH224A](../Drivers/CH224A.md)（`CH224A_Probe/ReadStatus/ReadMaxCurrentMa/RequestVoltage/VoltText`、状态位宏）；`SensorTask.c:43-45` 的 `Input_Voltage/Current/Power`（INA226，经 I2C1，约 125 ms 更新一次）；`fmt_fixed_unit`；`lcd_draw_*` + `pd_text` 字体（`0:/font/pd_text.bin`）；`StartBeezer`；[gui_anim](../Gui/gui_anim.md)（档位块选中过渡）。
- 被依赖：`PageSelectTask`（APP_PD，`PageSelectTask.c` 的 Suspend/ResumeTask 分支）；`UserTask.h:271-273` 声明。
- 外设：无直接访问，I2C3 全部经 `[CH224A]` 加锁。

## 五、约束与陷阱

- **远程请求的线程边界与安全约束**：`PD_Remote_GetStatus` 任意 APP 可读；`PD_Remote_Request` 只允许 `RunningApp==APP_PD`，请求单槽、待取 200ms、总等待 800ms，由 `Pd_Remote_Service` 在 PD 任务上下文调用 `pd_apply`（内含 20ms 级 I2C 访问）；`Suspend_PdTask`/`Resume_PdTask` 开头调用 `Pd_Remote_Abort`。远程请求与按键一样必须通过 `pd_apply` 的在线、28V EPR_EXIST 与 I2C 返回码检查，不能绕过；`pd_apply` 返回 false 时串口回 `ST_E_BUSY`。远程请求失败不置 `s_pending`。
- **请求会改变真实输入供电且切走 APP 不撤销**：`Suspend_PdTask` 原有行为不撤回诱骗电压，远程请求同样如此；退出 APP 后档位仍保持，只有当设备在 APP_PD 时才可再次远程请求。上位机确认框必须提示该副作用；未知适配器/负载时不要贸然请求 28V 或更高档位（本次实机在 CH224A 离线状态下验证了拒绝路径）。
- **档位枚举顺序 = 界面从左到右的顺序 = `s_volts` 顺序 = `s_volt_mv` 顺序**（`APP/PdTask.c:91-94`、`343`）；三者必须同序，加档位要三处一起改，同时 `PD_VOLT_NUM` 与 `pd_draw_chip` 里"最后一档 = EPR"的假设（`:166`）也要改。
- **0x0A 的取值范围是 0~5**（5/9/12/15/20/28 V），`CH224A_RequestVoltage` 拒绝 >5（`CH224A.c:143`）；界面层不要传 `CH224A_VOLT_28V` 以外的越界值。
- **28V 必须且只能用 `EPR_EXIST`（BIT5）放行**（`APP/PdTask.c:490`），不是 `EPR_ACTIVE`（BIT4，表示已激活）；判断依据是适配器能力而不是当前状态。
- **`pd_draw_chip` 的置灰只是显示**（`:128`）：无 EPR 时档位块变灰但仍可选、可按 SET，真正的拦截在 `pd_apply`。
- **协商超时 1000 ms**（`PD_PENDING_MS`）：此后无论电压到没到都撤掉"协商中"，避免状态行永远卡住；实测电压到位判定容差 `max(5 % × 目标, 0.5 V)`（`:289-295`）。
- **临时提示 1600 ms 内不允许被状态行覆盖**（`:205-211`）：`pd_show_notice` 后若立刻调 `pd_update_status_text`，仍然显示提示；删掉这个保护会让"适配器不支持 EPR"一闪而过。
- **刷新节拍 20 ms × 10 循环**（`:421-428`）：队列取键超时 20 ms，`loops` 不到 10 不刷新。把超时改大会让按键延迟变大，改小会让 I2C 访问变频繁（每次读 0x09 + 0x50 都取一次 `IIC3_MutexHandle`）。
- **`s_status_raw == 0` 代表"未握手"而非"离线"**（`[CH224A]` 头注释 `:99-100`）：拔掉适配器后芯片仍在线但状态位全 0，界面据此显示"未握手，请接快充适配器"。
- **读失败即判掉线**：`CH224A_ReadStatus` 失败会把地址清 0（`CH224A.c:95`），`pd_refresh` 立即 `s_online=0` 并每秒重探——一次偶发 NACK 就会让整页指示灯灭 1 s，属已知行为。
- **`Suspend_PdTask` 不撤回诱骗电压**：CH224A 上电后按电阻/I2C 保持最后请求档位，切到别的 APP 输入电压不会回到 5 V，侧效应要在文档外注意（如 DSO/DPS 共用输入时）。
- **实测值来自 `SensorTask`**：INA226 约 125 ms 刷新一次（`SensorTask.c` 循环 `osDelay(125)`），比 PD 的 200 ms 刷新略快，值有 1 帧滞后。
- **`Final` 字符串全走 `fmt_fixed_unit`**：`char buf[12]` 足够 "28.00V\0"，改精度或加单位要同时扩大缓冲（`:250`、`:201` 的 48 B 用于状态行）。
- **pd_text 字体是固定宽 16 px**（`:66-67/117-118`），居中计算 `n*16 − 2*(n−1)` 假设所有字形等宽；换成比例字体字会错位。
- **档位块选中过渡由 `Start_PdTask` 每轮 tick**（`pd_chip_anim_tick`）；只重画旧/新两块的边框与文字，填充与 EPR 置灰语义不变。`pd_draw_page` 开头会停止动画，改整页重画流程时不要绕过它。
- **状态行颜色过渡不得延迟文字上屏**：`pd_draw_status` 里先写新文本再启动颜色插值；`pd_draw_page` 开头停状态动画并清 `s_pd_status_have`，否则下一次刷新会被影子串去重。

## 六、待确认

- 头文件注释声称"BC1.2 / QC2 / QC3 / PD / EPR / AVS 检测"，但界面第六个指示灯绑的是 `AVS_EXIST`（BIT6，电源**支持** AVS），而 `CH224A.h:15` 又说 AVS(0x51/0x52) 只有 CH224A**Q** 支持——CH224A 上该位实际恒 0，指示灯大概率永远不亮。
- `pd_apply` 请求成功后若实测电压本来就在目标附近（例如处于 5 V 再次请求 5 V），`pd_refresh` 下一帧立即判定"已到位"，"协商中"只亮 200 ms。
- `s_volt_mv` 是静态表而不是从 `s_volts` 推导，加档位时容易漏改（编译器不会提示）。
- `pd_refresh` 中 `s_cur_limit_ma` 读失败即清 0（`:277-281`），会让 "PD 握手成功 3.0A" 退化成 "PD 握手成功"，属显示抖动。
