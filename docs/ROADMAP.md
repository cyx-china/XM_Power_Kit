# XM_POWER KIT 改进大纲（Roadmap）

> 项目：XM_POWER KIT（STM32F407VE 一体化电源/仪器平台）
> 版本基线：STM32F407VE.261120.Rel.0015，文档核对提交 bd51f29（2026-11-28）
> 本文基于：docs 全部 68 份组件文档 + 8 份总览、docs/_constraints_*.md 的 425 条硬约束、docs/INDEX.json、全部源码通读、Release 全量构建（build/Review）与符号尺寸统计。
> 定位：这是**候选池**，不是承诺清单。每项动手前必须读对应组件文档的「五、约束与陷阱」与「六、待确认」，并 grep docs/_constraints_*.md 中同文件的约束。

## 0. 优先级定义与总览

| 级别 | 含义 | 处理原则 |
|---|---|---|
| P0 | 安全、数据损坏、确定性故障、上电即可能失效 | 先复现、先修，单独提交，必须上板验证 |
| P1 | 功能错误、可靠性隐患、明显体验缺陷 | 按模块分批，先修有明确触发条件的 |
| P2 | 性能、Flash/RAM 尺寸、可维护性、工程化 | 与功能迭代并行，设尺寸预算 |
| P3 | 新增功能、体验增强、平台化 | 先做需求与硬件可行性评审 |

当前统计：P0 20 项，P1 89 项，P2 50 项，P3 74 项，合计 233 项。

三个最值得先做的主题：

1. **启动与存储可靠性**：ADC 时钟顺序、参数文件完整性、bootloader 误格式化、OTA 回滚校验、看门狗。
2. **并发与共享状态**：FATFS 全局 fil/res/br 跨任务共享、ISR 与任务共享变量、LCD 图元池耗尽策略。
3. **测量正确性**：AWG 负向钳位死代码、DMM 除零/NaN、DSO 触发越界、DPS 快速设置高亮与 PID 限速失效。

---

## 1. P0：安全 / 数据 / 确定性故障（20 项）

### P0-01 ADC 时钟使能顺序错误（DPS / DMM / DSO 三处）
- 位置：DpsCoreTask.c:1923-1960（DPS_ADC_Init）、DmmCoreTask.c:1509-1552（DMM_ADC_Init）、DsoCoreTask.c:1846-1912（DSO_ADC_Init）。
- 问题：三处都在 HAL_ADC_Init / HAL_ADC_ConfigChannel 之后才 __HAL_RCC_ADC1_CLK_ENABLE()；三个 DeInit 又都关 ADC1 时钟。首次启动靠 CubeMX 已开时钟能工作，第二次进入 APP 时时钟已关，ADC 配置可能全部丢失。DSO 还先 dso_adc_config(&hadc1) 再开 ADC1 时钟，ADC2/3 同样先 config 后开时钟。
- 状态：DSO 部分已修复——每次 `DSO_ADC_Init` 开头先打开 ADC1/2/3 时钟再配置（`DsoCoreTask.c:1855-1864`），`DSO_ADC_DeInit` 已移除手动关 ADC2/ADC3 时钟的调用（`DsoCoreTask.c:1919-1937`）；DPS/DMM 未核对。
- 建议：把 RCC 使能移到 HAL_ADC_Init 之前；DeInit 只在确认无其它使用者时关时钟，或干脆不在 APP 里关 ADC 时钟。三处统一成一个 hal_adc_clock_enable() 辅助函数。
- 验收：DPS/DSO/DMM 各进入-退出-再进入 3 次，每次检查 ADC->CR1/CR2、SQR、SMPR 寄存器与首次一致；示波器看采样率与噪声底不变。
- 风险：改动小，但必须上板；这是本次调研置信度最高的系统级缺陷。

### P0-02 FATFS 全局 fil / res / br 跨任务共享
- 位置：InitTask.c:40 定义 FATFS fs; FIL fil; FRESULT res; UINT br;；os_handles.h:63 extern UINT br;；graphics.c:691 GFX_DrawImage 用全局 br；UserDefineManage.c 全程用全局 fil/res/br；SerialCoreTask.c:47/48/69 用局部变量遮蔽。
- 问题：参数保存、图片绘制、串口 BT 配置可能并发操作同一组 FATFS 对象与 br，互相覆盖返回值/字节数，轻则图片花屏，重则参数写坏。
- 建议：FATFS 操作全部改为函数内局部 FIL/FRESULT/UINT；fs 本身可共享但每次 f_open/f_read/f_write 必须在同一把 FS 互斥锁内完成；删除 os_handles.h 的 extern br。
- 验收：参数保存循环 + 图片轮播 + 串口配置并发压测 1 小时，无一次 f_read/f_write 返回值异常，参数 CRC 始终正确。

### P0-03 参数文件 0:/uparam.bin 无完整性保护
- 位置：UserDefineManage.c:237/348/394（load/save/reset），文件布局见 Bootloader/Inc/boot_param_default.h。
- 问题：无 magic、无版本、无长度、无 CRC；Load 只按 248B 顺序 memcpy；Save/Reset 原地 FA_CREATE_ALWAYS，写到一半掉电即整文件损坏；多处 f_close 返回值被忽略（UserDefineManage.c:370/416/525）。
- 建议：定义 16B 头（magic + layout_version + payload_len + crc32 + seq），双槽 A/B 交替写，写完回读校验再切换 active 槽；f_close 失败必须回滚并报错；保留 248B 兼容层用于首次升级。
- 验收：随机断电 100 次（写参数过程中），每次上电都能恢复到上一次完整参数；故意写坏一个槽，能自动回退另一个槽。
- 备注：这是本项目最高优先级的数据安全项，且与 bootloader 共享参数布局，改布局必须同步 Bootloader/tools/gen_param_default.py。

### P0-04 参数加载后不做范围 / NaN 校验
- 位置：UserDefineManage.c Param_Load 之后；消费点见 PID.c、DpsSafety.c、DsoCoreTask.c、DmmCoreTask.c。
- 问题：外部 Flash 中的 248B 可被任意改写；float 参数可能是 NaN/Inf，电压/电流/系数可能是 0 或超量程。当前只在个别 UI 处钳位，控制环直接使用。
- 建议：建立 param_validate()，按 param_desc_table[] 的 min/max/默认值逐项检查；NaN/Inf 一律回默认值并记录；关键系数（DAC 系数/常数、校准系数）为 0 时拒绝进入对应 APP。
- 验收：注入 20 组越界/NaN 参数，系统能启动、能提示、能用默认值工作，不出现 DAC 满量程或 PID 发散。

### P0-05 无看门狗
- 位置：全工程无 IWDG/WWDG 初始化；Core/Src/main.c 主循环。
- 问题：任一任务死锁、HardFault、DMA 卡死都只能人工断电；电源产品失控时没有最后一道复位。
- 建议：启用 IWDG（约 2s），由最低优先级监控任务按“所有关键任务心跳都更新”才喂狗；GUI/显示任务不参与喂狗，避免界面卡死仍喂狗；调试构建可用 DBGMCU 冻结。
- 验收：人为挂起 DpsCoreTask / 制造 HardFault，2s 内复位并记录复位原因；正常老化 24h 不复位。

### P0-06 Error_Handler 只闪灯不死机复位
- 位置：Core/Src/main.c Error_Handler；调用点 DpsCoreTask.c:1939/1948/1956/1979、DmmCoreTask.c:1523/1530/1538/1546/1569、DsoCoreTask.c:1793/1777/1849/1882。
- 问题：初始化失败后 toggle PC0 + HAL_Delay 死循环，设备挂着但不复位、不提示、不降级；看门狗若启用还会被死循环绕过（没有喂狗则会复位，但当前没有狗）。
- 建议：Error_Handler 记录错误码到后备寄存器/Flash 日志，点亮红灯，延时后 NVIC_SystemReset()；可选进入安全模式（只开 USB/串口维护）。
- 验收：逐个注入 ADC/I2C/Flash 初始化失败，设备均能在 3s 内复位并在下次启动报告上次错误码。

### P0-07 InitTask 初始化失败进入死循环且无法恢复
- 位置：InitTask.c 初始化流程（Flash/FATFS/传感器判断），红屏条件 if (!Flash_pass && !Fatfs_pass)。
- 问题：失败后 while(1) 但 SensorTask/LcdFlushTask 仍在跑；单独 FLASH 失败不红屏；INA226/TMP102/MCP4725 任一失败即判死，没有“降级可用”路径；用户无法按键恢复或进入维护模式。
- 建议：分级判定——外部 Flash/FATFS 为致命，传感器为可降级；致命失败显示错误页 + 按住 KEY 进入 USB 维护/格式化；非致命失败在主界面显示黄色警告并继续。
- 验收：拔掉 INA226、拔掉 TMP102、外部 Flash 接触不良三种场景分别可解释、可恢复。

### P0-08 bootloader 在任何挂载失败时自动格式化
- 位置：Bootloader/Src/boot_main.c（fs_ok=false 分支调用 Boot_Fs_Format）。
- 问题：接触不良、瞬态错误、FATFS 版本不匹配都会触发格式化，直接清空用户文件与固件包。
- 建议：只有 f_mount 返回 FR_NO_FILESYSTEM 且重试 2 次仍失败才格式化；其它错误进入错误页并等待 USB/串口维护；格式化前尽量把 /ota 下固件包读进 RAM 或提示确认。
- 验收：模拟 f_mount 返回 FR_DISK_ERR / FR_NOT_READY，确认不格式化；返回 FR_NO_FILESYSTEM 时才格式化。

### P0-09 OTA 提交忽略 f_close 返回值
- 位置：OtaService.c:384 ota_commit 中 (void)f_close。
- 问题：f_close 失败（掉电、写回失败）仍继续快照、写 REQ、重启；可能把未落盘的固件当成已安装。
- 建议：检查 f_close 返回值，失败则删除临时包、清除 REQ、回报错误，不重启；与 FileService.c 的严格检查保持一致。
- 验收：注入 f_close 失败，OTA 状态保持旧版本，重启后仍可重试。

### P0-10 OTA 回滚只校验 magic，不校验 CRC
- 位置：OtaService.c ota_rollback（PREV 槽）；bootloader 侧 Boot_State_Load / Boot_App_Valid。
- 问题：PREV magic 对但内容损坏时仍回滚，可能把坏镜像当可用版本；head_crc/image_crc 未参与判断。
- 建议：回滚前校验 PREV 的 head_crc 与 image_crc（或至少 image CRC），失败则保持当前版本并进入维护模式；bootloader 侧同样校验。
- 验收：故意破坏 PREV 镜像 1 字节，回滚被拒绝并给出明确错误。

### P0-11 Boot_State_Save 先擦后写，掉电丢状态
- 位置：Bootloader/Src/boot_state.c。
- 问题：sector3 先擦除再写，擦除后掉电就丢失 OTA 状态，可能把“待确认”当成“已确认”或反之。
- 建议：状态区双槽 + seq + CRC，写新槽成功后再擦旧槽；或至少“写新扇区→校验→擦旧扇区”。
- 验收：在擦除后、写入前、写入后三个点断电，重启都能得到旧状态或新状态之一，不出现空状态。

### P0-12 Boot_App_Valid 只查向量表，不校验应用 CRC
- 位置：Bootloader/Src/boot_app.c / boot_img.c。
- 问题：应用区被部分擦写、Flash 位翻转、升级中断都可能留下“向量表看起来合法”的坏固件，bootloader 仍跳转。
- 建议：应用镜像尾部或固定头记录 image CRC/length，Boot_App_Valid 校验后再跳；校验失败进入 OTA/恢复模式。
- 验收：随机破坏应用区 1 字节，bootloader 不跳转，进入恢复模式并能重装。

### P0-13 boot_proto 应答缓冲区 513B 与协议上限 512B 不一致
- 位置：Bootloader/Src/boot_proto.c reply 的 out[PROTO_MAX_PAYLOAD+1]；SerialProto_Send 拒绝 len>512。
- 问题：满 512B 应答时 len+1=513，被 Send 静默丢弃，上位机超时。
- 建议：out 改为 PROTO_MAX_PAYLOAD，长度字段单独处理；或在 reply 层把 payload 限制到 511B 并分片。
- 验收：构造 512B 应答，上位机能收到或收到明确的分片/错误，不再超时。

### P0-14 DMM 二极管/电阻计算除零与 NaN
- 位置：DmmCoreTask.c:901-951 Refresh_Diode；:578 dmm_res_compute。
- 问题：Diode_Vol == DMM_Res_R2K_Voltage 时分母为 0 → inf；0/0 → NaN；NaN 时 dio_short 可能保持上一次状态并格式化 NaN。电阻分母 v_ref-res_vol 也可为 0，autorange 只挡 NaN，显示层未挡 Inf。
- 建议：计算前判断分母绝对值 < 1e-9 则标记“开路/超量程”；所有显示入口统一 isfinite 检查；二极管短路判定加迟滞。
- 验收：开路、短路、0V、满量程四种输入，显示“OL/短路/0.000V”而不是 inf/NaN。

### P0-15 DSO 软件触发微调越界 1 字节（已修复）
- 位置：DsoCoreTask.c:890-950 Software_Trigger_FineTune，当前签名显式接收 `len`，循环上下界按 `[1, len-2]` 钳制（`DsoCoreTask.c:903-908`）。
- 原问题：旧实现把 i 上界写死到 599 并访问 buffer[i+1]，i=599 时越界 1 字节；当时 center=300、search_range=125 上限 425 而不触发。
- 修复：由 P0-15 改为按 `len` 推导上界并钳制（`DsoCoreTask.c:903-908`、`DsoCoreTask.c:914-915`）。
- 验收建议保留：临时调大 search_range 做边界回归，确认不会越过 `len-2`。

### P0-16 AWG 波形库负向钳位是死代码
- 位置：wave_generator.c:221/238/276/293/309/330/351/375/399/450/474/495，dac1_buffer[i] < 0 对 uint16_t 恒假；Square 的 low_level 同样。
- 问题：负向超幅时 (uint16_t)roundf(负值) 是实现定义转换，可能变成大正数再被 >DAC_MAX 钳到 4095，输出错误电平；12 条编译告警已证实。
- 建议：先用 int32_t 中间值计算并钳位到 [0, DAC_MAX]，再赋给 uint16_t；所有波形统一走一个 wave_clamp_dac()；补负向偏置/超幅单测。
- 验收：正弦/方波/三角在 bias=-5V、amp=10V 等越界组合下，输出不出现 4095 平台，示波器波形对称。

### P0-17 SerialLink 蓝牙 DMA 整圈丢 512B
- 位置：SerialLink.c bt_rx_drain：pos = 512 - NDTR；若两次 drain 间 DMA 正好写满一圈，pos == s_bt_rx_pos，整圈被丢。
- 问题：115200 下约 44ms 不取即可能触发；无 HT 中断，无法区分“刚写满”和“没新数据”。
- 建议：用 HT+TC 双中断维护写指针，或读 DMA 剩余计数 + 软件写索引 + 溢出标志；drain 时处理回绕区间；加溢出计数。
- 验收：115200 连续发 1MB 随机数据，0 丢包；人为阻塞任务 100ms 后恢复，能检测到溢出并报告，不静默丢。

### P0-18 DPS SetScanMode(true) 完全关闭 OVP/OCP/SCP
- 位置：DpsSafety.c SetScanMode / DpsSafety_Scan。
- 问题：扫描模式本意是避免误保护，但当前直接跳过所有保护；一旦扫描期间真实过压/过流，硬件无备份。
- 建议：扫描模式只放宽阈值（如 1.5 倍）并保留硬切断；或只关闭 SCP，保留 OVP/OCP；文档明确风险。
- 验收：扫描模式下强制过压 1.2 倍，仍能在 100ms 内切断。

### P0-19 DPS 写 DAC 失败仍继续上电
- 位置：DpsCoreTask.c:852 Dps_ResetOutputAndWriteDac，osMutexAcquire 失败会跳过写 DAC 但仍继续上电流程。
- 问题：DAC 可能保持上一次电压，上电瞬间输出未知电压。
- 建议：写 DAC 失败直接中止上电、报错、保持继电器断开；把“DAC 已写”作为上电状态机的前置条件。
- 验收：注入 I2C 忙/失败，输出继电器不闭合，界面显示“DAC 未就绪”。

### P0-20 校准失败仍置 mode=1，可保存坏系数
- 位置：DPS_Calibrate.c:768 失败后仍 mode=1；:497 忽略 RunZeroSweep 返回值；:523 硬写 DAC 2800。
- 问题：校准失败后仍允许保存，坏系数进入参数区，后续 DPS 输出精度不可信；DAC 2800 不走 voltage_to_dac，换硬件/改系数即偏。
- 建议：引入 cal_state（IDLE/RUNNING/OK/FAIL），失败禁止保存并提示重试；起点用 voltage_to_dac(Target_Voltage) 计算；检查 RunZeroSweep 返回值。
- 验收：拔掉负载/制造超差，校准失败后保存按钮无效，参数区不变。

---

## 2. P1：功能错误与可靠性隐患（89 项）

### 2.1 系统 / 任务 / 启动

- P1-01 PageSelectTask 的 Suspend/Resume switch 无 default；先挂当前再恢复目标，Resume 失败会全挂。建议先恢复目标成功后再挂当前，失败回滚；switch 加 default 报错。
- P1-02 SensorTask 周期是 counter>8 × osDelay(125) ≈ 1.125s，不是 1s。建议用 osDelayUntil 固定 1000ms，或计数改 8。
- P1-03 SensorTask 忽略 INA226/TMP102 读返回值。建议区分“读失败”和“值为 0”，失败保持上次值并置 stale 标志，界面显示“--”。
- P1-04 风扇参数未钳位：SK_FAN_TEMP/SK_FAN_FULL 可设成 full <= start。建议 UI 联动 + 保存前校验，full >= start+5℃。
- P1-05 Keys 单击判定依赖 press_cnt 清零顺序，< LONG_PRESS_CYCLES 实际恒真；CLICK_MAX_CYCLES、KEY_STATE_DEBOUNCE_PRESS 定义未用。建议重写为显式状态机，单击/长按/双击分开计时。
- P1-06 按键事件队列满时静默丢事件。建议丢最旧或置 overflow 标志，UI 可感知；队列深度按最坏连按估算。
- P1-07 LCD 图元池 16 块耗尽时生产者等 100ms 后丢图元，界面可能缺块。建议提高池到 24/32（先算 RAM），或按优先级丢弃低优先级图元，并统计丢帧。
- P1-08 LcdDraw_ReleaseMsg 用 offsetof 反推块地址，无校验；重复释放/野指针会破坏池。建议消息头加 magic + 池索引，Release 时校验。
- P1-09 有 INCLUDE_uxTaskGetStackHighWaterMark=1 但从未使用。建议启动 60s 后打印/记录各任务高水位，低于 20% 告警。
- P1-10 无 fault log / 复位原因记录。建议用 RTC 后备寄存器或 Flash 日志记录 HardFault 的 PC/LR/CFSR/HFSR、复位原因、上次任务。
- P1-11 版本串只在 UserTask.h:35 SYS_VERSION_CODE / :36 VERSION_STR；Sys_Version[30] extern 于 gui_about.c:13。建议单一来源生成 version.h，构建时注入 git hash/日期，GUI/串口/OTA 共用。
- P1-12 根目录无 .gitignore，build/、release/、截图、临时脚本长期未跟踪。建议补 .gitignore，保留 release/ 的发布说明但忽略产物。
- P1-13（2027-01-02 已修复）docs 的 DMM TIM8 频率曾写成 1166Hz/512ms；实际 20kHz、10ms/块、100 块/s。已修 docs/UserCode/Task/DmmCoreTask.md 并同步约束 A21。
- P1-14 boot.h:160 BOOT_PARAM_SCREEN_BRIGHT 定义但 bootloader 从未读取。建议删除或实现开机亮度。
- P1-15 SerialProto_Feed 在 ISR 栈上声明 ProtoFrame_t（data[512]，约 520B）。建议改为静态/全局双缓冲，ISR 只做搬运，解析放任务。
- P1-16 协议帧队列满时 osMessageQueuePut 0 超时静默丢帧。建议回 NAK/置 overflow 计数，上位机可重传。
- P1-17 无 CPU 空闲统计/任务运行时间统计。建议加 idle hook 计数，诊断页显示 CPU 负载与各任务栈水位。

### 2.2 DPS

- P1-18 快速设置页永远高亮第 1 项：DpsCoreTask.c:1629 (i == 0) ? 0x75ff : 0x632c；quick_menu_handler DpsCoreTask.c:1867 同样用 sel==0 决定颜色，未用 current_option/previous_option。建议用 current_option 比较。
- P1-19 PID.c:213 if (cv_adjust_timer >= CV_ADJUST_INTERVAL)，CV_ADJUST_INTERVAL=0 条件恒真，限速分支失效。建议改 >=1 或删除死分支，明确 CV 调整节拍。
- P1-20 PID.c SetTargetVoltage 末尾 osDelay(20)，编码器每格阻塞 UI 20ms。建议移除延时，由调用方按控制周期限速。
- P1-21 PID_ResetOutput 清 PowerMode 但不清 cc_extend_mode / Target_Current_Prev，下次 CC 继承上次方向（约 10mA 偏置）。建议一并清零。
- P1-22 开输出顺序 DpsCoreTask.c:878-899 与关机 80ms（:906-914）、Suspend 100ms（:2019）需与硬件手册核对；建议把时序参数集中为常量并加注释。
- P1-23 曲线/主界面 CC 颜色不一致：0x869f/0xec10 vs 0xf980/0xef7d。建议提取 DPS_COLOR_CC/CV 常量，两处共用。
- P1-24 快速设置项/预设电压电流读取用长三目链，新增项易漏。建议改成表驱动（索引→参数 id/格式/范围）。
- P1-25 DPS_Calibrate.c:375 用 Current（α=0.02 慢滤波）判断带载，切换后 800ms 内未跟上。建议用瞬时值或快滤波（α=0.2）判断。
- P1-26 DPS_Calibrate.c:523 显示校准起点硬写 DAC 2800，不走 voltage_to_dac、不检查系数。建议按目标电压计算并校验范围。
- P1-27 DPS_Calibrate.c:497 忽略 RunZeroSweep 返回值。建议失败即中止并恢复输出。
- P1-28 DPS_Calibrate.c:705 Suspend_IndevDetectTask 只有 :769 一处 Resume，异常退出会让输入扫描一直挂起。建议用统一 cleanup/状态机保证成对。
- P1-29 DPS_Calibrate.c:749 局部变量遮蔽全局 DPS_Voltage_DAC_Coefficient/Constant。建议改名或删局部。
- P1-30 DpsSafety 的 SCP 绝对门限 0.9V 隐含要求目标电压 >0.9V，MIN_OUTPUT_VOLTAGE=1.0 挡住；建议注释说明耦合，或改成相对门限。
- P1-31 保护阈值三层（PID 软回退 max(0.2V,5%) < DpsSafety OVP max(0.4V,8%)）应加编译期断言/运行期自检，防止后续调参破坏逐级放宽。
- P1-32 硬保护用 α=0.2 的 Voltage_PID/Current_PID，显示用 α=0.02；建议命名区分 fast/slow，避免误用。
- P1-33 DAC 与输出电压负相关（系数 −102.09、常数 4072.2）应在注释/文档/校准三处一致；建议加 voltage_to_dac 单测（含 CC 下限）。

### 2.3 DSO

- P1-34 Current_Original_Offset（DsoCoreTask.c:1085）按 V_div 手写映射 OSC_Original_*，未用 div_base[].magnify。建议表驱动，改档位自动生效。
- P1-35 ISR 与任务共享 software_offset/Is_conv_finish 等仅 volatile，无临界区。建议用短临界区或双缓冲/原子索引。
- P1-36 time_base 1/2/5/10/20us 五档 sample_rate 都是 3200000，仅 stretch 不同；FFT 分辨率固定 3125Hz。建议文档写清“显示拉伸≠真实采样率”，或实现真实变速采样。
- P1-37 DSO_Calibrate.c:272 voltage_div5 可能为 0（5 倍衰减读数 1.65V），除法 inf 直接写 OSC_Factor，无 cal_clamp_f。建议分母保护 + 系数范围校验。
- P1-38 DSO_Calibrate X64 用 0.12V，ADC 约 0.013V/LSB，单点误差大。建议提高激励或做多点拟合。
- P1-39 DSO 原点校准后不恢复 DDS 信号源状态。建议校准结束统一恢复输出/档位。
- P1-40 顶栏清栏矩形与字体宽度硬编码（DsoCoreTask.c:822-833）。建议用字体度量函数计算。
- P1-41 ~~DSO_ADC_DeInit 关 ADC1/2/3 时钟~~（已修复）：`DSO_ADC_DeInit` 已移除手动关闭 ADC2/ADC3 时钟的调用（`DsoCoreTask.c:1919-1937`）；退出 APP 再进入仍需重新全量配置并实机验收。
- P1-42 grid_data[201][38] 7638B 常量可运行时画网格/压缩（见 P2-01），先确认网格样式是否需逐点查表。

### 2.4 DMM

- P1-43 dmm_res_compute（:464）分母 v_ref-res_vol 可为 0；autorange 只挡 NaN，显示层未挡 inf。建议统一 finite 检查 + OL 显示。
- P1-44 dmm_adc_raw_buf 环形 DMA 与回调读数无同步。建议用半满/全满中断 + 读索引，或双缓冲。
- P1-45 自动量程门限 1800/180（10 倍差），换档 20ms 稳定，IIR α=0.1；建议量程切换加迟滞，避免临界值反复跳档。
- P1-46 DMM_V/A/R 校准提示不给具体电压/电流值；R 档存空载电压无合理性判断（应在 1~3.3V）；R 档注释与实现不符（:227）。建议提示目标值 + 保存前范围校验。
- P1-47 DMM_ADC_Init 是否幂等未验证；与 P0-01 一起做重复初始化测试。

### 2.5 AWG / 波形库

- P1-48 WaveAttrTable 把 Wave_Triangle 绑定到 WaveGen_Sawtooth（AwgTask.c:247），只有占空比 50% 才是三角波。建议实现独立 WaveGen_Triangle，或 UI 标明“三角=50% 锯齿”。
- P1-49 WaveGen_CommonInit k<=65536 与 16 位 ARR 上限 65535 是“巧合正确”。建议显式处理 k==65536（ARR=65535 + 1 周期跳过）。
- P1-50 噪声 s_noise_lo/hi 不随 bias 补偿，强偏置+大幅值时下限被钳 0，噪声均值偏移。建议在噪声生成时加 bias 并独立钳位。
- P1-51 WaveGen_DC 固定 1000Hz 调 CommonInit，会改写 TIM7 ARR/s_cur_n。建议 DC 模式单独配置，不污染其它波形状态。
- P1-52 主界面波形光标两端钳位（AwgTask.c:789/798），参数选择页循环（:863/869），交互不一致。建议统一为循环或统一为钳位。
- P1-53 GenerateWave 返回值被忽略（AwgTask.c:537），Resume 同理（:1193），失败仍显示输出开。建议检查返回值并回滚 UI 状态。
- P1-54 6 个页面 handler 非 static 导出（AwgTask.c:373-378），无外部调用者。建议 static，减少符号与误用。

### 2.6 PD

- P1-55 第六个指示灯 AVS 绑 CH224A_ST_AVS_EXIST（PdTask.c:82），CH224A（非 Q）该位大概率恒 0。建议按芯片型号条件显示，或改绑可用状态位。
- P1-56 pd_refresh 读电流失败即清 0（:277-281），提示从“PD 握手成功 3.0A”退化为“PD 握手成功”。建议保留上次值并显示 stale。
- P1-57 s_volt_mv 静态表与 s_volts 重复，加档位易漏。建议单一表 + 编译期长度断言。
- P1-58 请求后若实测电压本来就在目标附近，PD_PENDING 提前结束，“协商中”只亮约 200ms。建议加最小显示时间或状态机等待显式完成。
- P1-59 CH224A_Init/IsPresent/GetAddress 全工程无调用者。建议删除或接入上电自检。

### 2.7 GUI / UI

- P1-60 gui_settings.c:216-218 休眠选“关闭”只清 IsSleeping 不恢复亮度（睡眠时被强制 10%）。建议保存/恢复亮度。
- P1-61 SK_FAN_TEMP/SK_FAN_FULL 独立滑条，不保证 full>start；SensorTask.c:101-103 兜底 full=start+5℃ 但界面无提示。建议联动 + 提示。
- P1-62 set_draw_popup 面板高度固定按 6 项（panel_h=pad*2+item_h*6），档位增加不会变高；set_popup_key 的 %6 同步漏改。建议按实际项数计算。
- P1-63 Gui_Slider percent=0 且 h>w 时 fill_w=h 可能超出轨道；Gui_RoundFrame x2-i<0 的 uint16 下溢无防护。建议 clamp 到 0。
- P1-64 home_on_enter s_cursor>=HOME_TILE_NUM 是死分支（gui_home.c:151）。建议删除或改成实际校验。
- P1-65 字体/图片全在外部 Flash，挂载失败则整屏无字，无兜底提示（InitTask.c:159-162）。建议内置最小 ASCII 字体或显示错误图标。
- P1-66 gui_diag “%u/%uB” 语义易误读；UID 行格式固定 16 字符。建议改为“已用/总量 KB”并加单位。
- P1-67 大量颜色/坐标/字体 magic number。建议提取 gui_theme.h（颜色、间距、字体 id），先替换高频项。

### 2.8 驱动

- P1-68 Flash.c:294/357 越界判断 addr+length > FLASH_MAX_ADDR 末尾 1 字节误判；FLASH_Write 的同类判断写对（:592）。建议统一用 addr > FLASH_MAX_ADDR - length。
- P1-69 FLASH_ReadID 失败返回 0xFF（非 0xFFFF），diskio.c:35 !=0 无法区分。建议返回 0xFFFF 并让上层判 ID。
- P1-70 graphics.c:691 GFX_DrawImage 用全局 br；打开图片用 static FIL、尺寸不符直接 return。建议局部变量 + 失败清理。
- P1-71 图片缓存打开失败会关闭全部常驻句柄重试，可能影响其它模块。建议按句柄单独重开，或只在启动时重建缓存。
- P1-72 INA226 校准值 (int)cal_value 截断；CheckOverflow 只看 bit7 不清标志。建议四舍五入 + 读后清标志。
- P1-73 TMP102 头文件用 8 位地址（0x90），与 MCP4725/INA226 的 7 位约定相反。建议统一为 7 位，驱动内左移。
- P1-74 lcd_draw_api 的 refresh_msg_t.msg_mem/cmd_mem 恒 NULL，LcdFlushTask.c:54 死分支。建议删除字段或实现动态内存。
- P1-75 GFX_ClearScreen 坐标写死 319/239（graphics.c:150）。建议用 LCD_WIDTH-1/LCD_HEIGHT-1。
- P1-76 font.c:31 注释“yahei 18号”实为 16x20；图片与字体/font 下 acme_regular_24/26.bin 无 FontInfo，疑似废弃。建议修注释、删死文件或补 FontInfo。
- P1-77 ST7789.c:40 作者自注 18bit 读“没搞懂但能用”；:158-162 0xD0 连发两次。建议查手册确认，去掉重复命令并记录时序。

### 2.9 串口 / 文件 / OTA / bootloader

- P1-78 SerialLink.c bt_rx_start 清 DMA CR 后 busy-wait 等 EN=0，无超时。建议加超时与错误返回。
- P1-79 link_send_usb 200ms 轮询；link_send_bt busy 时直接返回 0，应答可能丢。建议发送队列 + 重试，或返回明确 BUSY 让上层重发。
- P1-80 FileService.c fs_norm 拒绝任何含 ".." 子串（含合法文件名如 a..b）。建议按路径段判断 ".."。
- P1-81 OtaService snapshot_current 在串口任务里对 200KB 应用算 CRC，阻塞数秒。建议移到低优先级任务或分块让出 CPU，并显示进度。
- P1-82 boot_img.c join_ota 空间不足静默截断仍返回 true。建议返回错误并删除半包。
- P1-83 boot_img.c sector_index_of >=0x08060000 一律返回 7。建议按实际扇区边界计算，越界报错。
- P1-84 Boot_FindPackage 取 /ota 下第一个 .BIN，多包时顺序不确定。建议按版本/时间排序，或只认固定文件名。
- P1-85 Boot_Pkg_Load 每次启动全量读 200KB 算 CRC。建议缓存校验结果或只在 OTA 后校验。
- P1-86 Boot_Pkg_Flash 先擦全部应用扇区再写（掉电靠 FW.BIN 续装）。建议按扇区边写边擦/记录进度，缩短掉电窗口。
- P1-87 OtaService.c write_bootok token=next_token()-1 语义可疑。建议明确 token 生成规则并加注释/断言。
- P1-88 OTA_FEATURE_BITS 未用。建议删除或实现能力协商。
- P1-89 UserDefineManage 多处 f_close 返回值未检查（370/416/525 等）。建议统一 fs_close_checked()，失败回滚并报错。

---

## 3. P2：性能 / 尺寸 / 可维护性（50 项）

### 3.1 Flash / RAM 尺寸

- P2-01 grid_data[201][38] 占 7638B Flash。建议运行时用直线/点阵画网格，或压缩成行程编码，目标省 6KB。
- P2-02 FFT_TW_SIN/FFT_TW_COS 各 1024 float（共 4KB）。建议半表 + 对称，或运行时生成，目标省 2KB。
- P2-03 fft_real/fft_imag 各 4096B（8KB RAM）。建议原地 FFT 或与 DSO 缓冲复用，评估是否可省 4KB。
- P2-04 glyph_pool 8192B。建议按实际字形裁剪、压缩或移到外部 Flash 缓存。
- P2-05 pixel_flush_buf 3200B：评估 320×2 行是否必需，能否减到 160×2 并提高刷新频率。
- P2-06 DSO_ADC_BUFFER 5632B：评估 200 点×3 通道是否可减，或与 FFT 缓冲复用。
- P2-07 应用 text 172992B / 448KB，已用约 38%，余量约 62%；bootloader 43564B / 48KB，余量约 5.5KB（约 11%），已很紧。建议 CI 加尺寸预算，bootloader 任何新增都要先看 size。
- P2-08 参数 load/save 每次 pvPortMalloc(248)（UserDefineManage.c:237/348/394）。建议静态缓冲或栈上 248B，去掉堆分配。
- P2-09 FreeRTOS 堆 32KB 在 CCM；建议统计 ucHeap 高水位，评估是否需要调整或改用静态分配。
- P2-10 任务栈单位是 word，当前多处按字节估算。建议加编译期断言 + 运行期高水位，统一用 stack_words() 宏。

### 3.2 性能 / 实时性

- P2-11 DSO 五档 time_base 采样率相同（3.2MSa/s），仅显示拉伸。建议实现真实变速采样或明确标注“插值显示”。
- P2-12 DMM IIR α=0.1 固定；建议按采样率/量程自适应，兼顾噪声与响应。
- P2-13 GUI 全屏刷新多；建议脏矩形/局部刷新，减少 SPI 流量与 LcdFlushTask 负载。
- P2-14 GFX_DrawImage 每次打开/解码；建议图片缓存 + LRU，或预解码到外部 Flash 缓存区。
- P2-15 串口 USB 发送 200ms 轮询；建议中断/DMA 发送 + 队列。
- P2-16 OTA CRC 分块计算并让出 CPU；避免阻塞串口任务数秒。
- P2-17 参数写入外部 Flash 频繁；建议合并写入/延时落盘，减少擦写次数。
- P2-18 曲线绘制逐点；建议查表/增量算法，降低 DPS/DSO 曲线 CPU。
- P2-19 FFT 只算前 N 点/加窗；建议按显示分辨率裁剪，省 CPU。
- P2-20 启动时全量校验/加载；建议并行化或延后非关键初始化。

### 3.3 代码结构 / 可维护性

- P2-21 DpsCoreTask.c 约 1500 行，混合 UI/控制/保护/校准；建议拆 dps_ui.c / dps_control.c / dps_protect.c。
- P2-22 DsoCoreTask.c 约 2300 行（两行参数叠层后为 2309 行）；建议拆 dso_ui.c / dso_acquire.c / dso_trigger.c / dso_measure.c。
- P2-23 DmmCoreTask.c 约 1000 行；建议拆 dmm_measure.c / dmm_ui.c / dmm_autorange.c。
- P2-24 gui_settings.c 31 个函数；建议按设置页拆文件，统一 slider/row 构造器。
- P2-25 颜色/坐标/字体重复定义；建议 gui_theme.h + 组件样式表。
- P2-26 长三目链/重复 switch；建议表驱动（参数 id、命令、页面）。
- P2-27 错误处理分散；建议统一 err_t + LOG_ERROR 宏，失败路径可追踪。
- P2-28 大量函数缺少 const/static；建议开启 -Wmissing-prototypes，逐文件收敛。
- P2-29 注释与实现不一致（font.c:31、DMM R 档 :227、boot sector 描述）；建议 docs 与源码同步修正。
- P2-30 命名不统一（Dps/DPS、Dso/DSO、dmm_/DMM_）；建议按模块前缀规范，先在新代码执行。
- P2-31 重复代码：CalCommon DoNothing 与 Cal_ShowMessage、DPS 颜色、PD 档位表；建议抽公共函数/表。
- P2-32 协议常量散落；建议 proto.h 集中 MAGIC/CMD/错误码/超时。
- P2-33 日志能力弱；建议分级 LOG（ERROR/WARN/INFO/DEBUG），可编译裁剪，串口/诊断页可读。
- P2-34 缺 assert/静态断言；建议关键布局（参数 248B、结构体偏移、APP_CAL 最后）加 _Static_assert。
- P2-35 版本/日期/ git hash 手工维护；建议构建脚本生成 version.h。
- P2-36 docs 与源码可能漂移；建议 CI 校验 INDEX.json 函数行号、参数表长度、分区常量。

### 3.4 工程化 / 测试

- P2-37 无 host 单元测试；建议先覆盖 PID、FFT、wave_generator、format、CRC16/32、参数布局。
- P2-38 无 CI；建议 GitHub Actions：cmake 构建 app+boot、-Werror、size 预算、host 单测。
- P2-39 应用只开 -Wall；建议加 -Wextra -Wshadow -Wformat=2 -Wundef，先清零 210 条告警。
- P2-40 12 条 wave_generator “comparison always false” 是真实 bug 信号；建议修 P0-16 后把该文件加入 -Werror。
- P2-41 PID.c:213 “comparison always true” 是逻辑 bug；建议修 P1-19 后加回归测试。
- P2-42 变量遮蔽 4 处（DPS_Calibrate.c:749、DsoCoreTask.c:1026、SerialCoreTask.c:47/48/69、DmmCoreTask.c:711）；建议全部改名。
- P2-43 unused parameter 多处；建议用 (void)param 或删参数，保持 -Wextra 干净。
- P2-44 建议引入 clang-tidy/cppcheck（重点 bugprone-*、cert-*），先跑报告不阻断。
- P2-45 建议协议 fuzz（SerialProto_Feed / boot_proto），覆盖长度、CRC、分片、超长。
- P2-46 建议加静态内存地图脚本，PR 自动对比 text/data/bss 变化。
- P2-47 建议 release 脚本：构建、生成 hex/bin、记录 size/版本/git hash、打包上位机。
- P2-48 建议加 .editorconfig/.clang-format，统一 4 空格/大括号/行宽。
- P2-49 建议把 docs 的 425 条约束做成 CI 检查（grep 关键常量/行号），防止文档失效。
- P2-50 建议清理未跟踪产物与死文件（acme 字体、旧截图、临时脚本），补 .gitignore。

---

## 4. P3：新增功能与体验增强（74 项）

### 4.1 可靠性与可维护性

- P3-01 安全模式：上电按住 KEY 跳过参数/校准，进入 USB/串口维护。
- P3-02 上电自检 POST：Flash ID、FRAM/EEPROM、I2C 设备、ADC 基准、DAC 回读、屏幕，逐项显示 PASS/FAIL。
- P3-03 故障黑匣子：HardFault 现场 + 最近 10 条错误日志存 Flash，诊断页可导出。
- P3-04 参数版本迁移：layout_version 升级时自动映射旧字段，保留出厂默认。
- P3-05 出厂重置：二级确认 + 保留校准/序列号选项。
- P3-06 OTA 固件签名：ECDSA/Ed25519 验签，bootloader 只跳合法镜像。
- P3-07 OTA 断点续传/差分升级：大包分片、断点、压缩差分（评估 Flash/RAM）。
- P3-08 双分区 A/B：当前 448KB 只够单应用，需评估压缩/外置 Flash 方案，暂列研究项。
- P3-09 运行时长/温度/风扇转速记录，诊断页曲线。
- P3-10 任务心跳可视化：诊断页显示各任务计数与栈水位。

### 4.2 DPS

- P3-11 软启动/软停止：电压斜率可设，减少上电冲击。
- P3-12 关机主动放电：按负载/电压选择放电电阻与时长。
- P3-13 可调 OVP/OCP/SCP 阈值（带三级放宽校验）。
- P3-14 输出继电器/接地继电器状态回读，防止粘连。
- P3-15 能量/电荷/运行时间统计并持久化。
- P3-16 电池充电模式：CC/CV/浮充，截止电流/时间。
- P3-17 远程补偿（硬件支持时）：开尔文 sense。
- P3-18 多组预设电压/电流/限流，一键调用。
- P3-19 输出序列/时序编排（多步电压、延时）。
- P3-20 数据记录：V/I/P 采样到外部 Flash/串口，支持导出。
- P3-21 负载瞬态测试模式（脉冲负载）。
- P3-22 保护事件记录：峰值、持续时间、触发阈值。

### 4.3 DSO

- P3-23 自动测量：Vpp/Vmax/Vmin/Vrms/Vavg/频率/周期/占空比/上升时间。
- P3-24 光标测量：双光标 ΔV/ΔT/1/ΔT。
- P3-25 单次/正常/自动触发，滚动模式，余晖/持久显示。
- P3-26 FFT 频谱页：窗函数、峰值标记、THD。
- P3-27 探头衰减 1X/10X/100X 与单位换算。
- P3-28 波形/截图保存到外部 Flash，文件浏览器预览。
- P3-29 触发斜率/脉宽/迟滞/保持off，触发计数器。
- P3-30 模板/掩码测试（Pass/Fail）。
- P3-31 数学通道：CH1+CH2、CH1-CH2、反相、积分/微分。
- P3-32 带宽限制 20MHz 与 AC/DC 耦合（硬件允许时）。
- P3-33 参考波形保存/比较。
- P3-34 串行解码（UART/I2C/SPI，硬件/采样率允许时）。

### 4.4 AWG

- P3-35 三角波独立算法 + 可调对称性。
- P3-36 AM/FM/FSK/PM 调制。
- P3-37 线性/对数扫频，起止频率/时间。
- P3-38 任意波导入（CSV/二进制），限幅/重采样。
- P3-39 相位调节与双通道相位同步（硬件允许时）。
- P3-40 噪声带宽/偏置/颜色可调。
- P3-41 脉冲串/Burst，周期数与触发。
- P3-42 输出阻抗/负载设置与幅度换算。
- P3-43 波形预览与参数联动（频率/幅度/偏置实时画）。
- P3-44 波形存储/调用（外部 Flash）。

### 4.5 DMM

- P3-45 最大/最小/平均/峰值保持。
- P3-46 dBm/dB 相对测量。
- P3-47 数据记录与趋势图。
- P3-48 通断锁存/蜂鸣模式。
- P3-49 温度测量（TMP102/热电偶，硬件允许）。
- P3-50 电容测量（硬件允许）。
- P3-51 相对值/清零（REL）。
- P3-52 二极管正向压降分级显示。

### 4.6 PD / 接口

- P3-53 PPS/AVS 档位请求与显示（CH224A 支持时）。
- P3-54 PD 协议报文解码/日志。
- P3-55 V/I 扫描曲线（电子负载配合时）。
- P3-56 线缆/E-marker 信息读取（硬件允许）。
- P3-57 USB CDC/MSC 复合设备：免驱文件访问 + 虚拟串口。
- P3-58 SCPI/Modbus 从机协议，支持上位机/PLC。
- P3-59 BLE/WiFi 模块（硬件允许）远程监控。
- P3-60 上位机增强：实时曲线、参数导入导出、固件升级、日志分析、Linux 支持。

### 4.7 GUI / 体验

- P3-61 帮助/关于页：按键说明、接线图、版本/序列号。
- P3-62 主题/亮度/自动熄屏，夜间模式。
- P3-63 截图到外部 Flash/U 盘（USB MSC）。
- P3-64 多语言（中/英），字库按需加载。
- P3-65 动画/过渡与局部刷新，提升流畅度。
- P3-66 可配置主页 tile/快捷方式。
- P3-67 工厂测试页：按键/编码器/屏幕/继电器/ADC/DAC 自检。
- P3-68 蜂鸣器音调/音量可调，统一提示音。

### 4.8 制造 / 文档

- P3-69 序列号/生产日期/校准日期写入参数区并只读显示。
- P3-70 老化测试模式：循环开关输出/切换档位/记录异常。
- P3-71 校准工装协议：上位机自动校准、生成报告。
- P3-72 用户手册/快速接线图/故障码表。
- P3-73 开发者文档：数据流图、任务时序、协议规范、参数布局。
- P3-74 发布检查清单：版本、size、告警、OTA 回滚、恢复模式演练。

---

## 5. 建议实施批次

### 批次 0：一周内（止血）
- P0-01 ADC 时钟、P0-02 FATFS 全局、P0-03/04 参数完整性、P0-14 DMM 除零、P0-15 DSO 越界、P0-16 AWG 钳位、P0-17 蓝牙丢包。
- 同时把 -Wextra/-Wshadow 打开，修 12 条 wave_generator 告警与 PID.c:213。
- 产出：一个可上板回归的补丁集，每项单独提交。

### 批次 1：可靠性与启动（2~3 周）
- P0-05 看门狗、P0-06 Error_Handler、P0-07 InitTask 降级、P0-08 boot 格式化、P0-09/10 OTA 校验、P0-11/12 boot 状态与 App CRC、P0-13 协议缓冲。
- P1-01~P1-17 系统项。
- 产出：断电/拔线/坏固件三类故障演练通过。

### 批次 2：测量正确性（2~3 周）
- DPS P1-18~P1-33；DSO P1-34~P1-42；DMM P1-43~P1-47；AWG P1-48~P1-54；PD P1-55~P1-59。
- 产出：每模块一份回归清单（含边界值/越界/重复进入）。

### 批次 3：体验与性能（2~3 周）
- GUI P1-60~P1-67；驱动 P1-68~P1-77；串口/OTA P1-78~P1-89。
- P2 尺寸/性能项按收益排序，先做 grid_data、FFT twiddle、参数去 malloc。
- 产出：Flash/RAM 预算表 + 帧率/CPU 负载对比。

### 批次 4：功能与平台化（持续）
- P3 按用户价值排序：DSO 自动测量/FFT、DPS 软启动/保护可调、AWG 调制/扫频、DMM 统计、PD PPS。
- 每项先做硬件可行性 + RAM/Flash 预算评审。

---

## 6. 验收与度量建议

- 每个 P0/P1 项必须有：复现步骤、修复说明、上板验证记录、回归范围。
- 建立 5 条硬指标：
  1. 断电 100 次参数不丢（P0-03）。
  2. 挂起任一关键任务 2s 内复位（P0-05）。
  3. OTA 坏包/断电可回滚（P0-09/10/11/12）。
  4. DPS 过压/过流 100ms 内切断（P0-18/19）。
  5. 蓝牙 1MB 连续数据 0 丢包（P0-17）。
- 尺寸预算：应用 text <= 200KB（当前 169KB），bootloader <= 46KB（当前 42.5KB），告警数 = 0（-Wextra）。
- 文档同步：每改一个文件，更新对应组件文档的「五、约束与陷阱」；参数布局变更必须重跑 gen_param_default.py 并更新 INDEX.json。

---

## 7. 待确认 / 需要人判断的问题

以下条目在 docs 的「六、待确认」中已有记录，实施前需要硬件/产品确认，不能仅凭代码推断：

1. DPS 开/关输出时序（10ms/80ms/100ms）是否符合继电器与负载要求。
2. DPS SCP 0.9V 绝对门限是否应改为相对门限；扫描模式是否允许完全关闭保护。
3. DSO 五档 time_base 共用 3.2MSa/s 是否为产品定义（显示拉伸）还是实现妥协。
4. DMM TIM8 20kHz/10ms 是否符合前端模拟带宽与采样需求。
5. PD AVS 指示灯在 CH224A（非 Q）上是否应隐藏。
6. bootloader 自动格式化的产品策略：是否允许无条件清空用户文件。
7. OTA 是否需要签名/差分；当前 Flash 余量是否支持。
8. 外部 Flash 型号 W25Q256/W25Q128 的 ID 与容量探测策略。
9. 参数区是否需要双备份（会占 2×248B + 头，外部 Flash 充足，但 bootloader 也要读）。
10. 是否允许在 Core/Src 之外修改 CubeMX 生成文件（本项目约定只改 USER CODE 区间）。

---

## 附录 A：本次构建基线

- 配置：cmake -S . -B build/Review -G Ninja -DCMAKE_BUILD_TYPE=Release，额外 -Wextra -Wshadow -Wformat=2 -Wundef。
- 应用：text 172992，data 33540，bss 72568。
- bootloader：text 43564，data 468，bss 39388。
- 告警：210 条；其中 wave_generator.c 12 条 always-false，PID.c:213 1 条 always-true，shadow 4 处，其余为 unused parameter/符号比较等。
- 最大符号：grid_data 7638，glyph_pool 8192，fft_real/imag 各 4096，DSO_ADC_BUFFER 5632，pixel_flush_buf 3200，ucHeap 32768，fs 4148，FFT_TW_SIN/COS 各 2052。

## 附录 B：docs 已知错误（需修正）

1.（2027-01-02 已修复）docs/UserCode/Task/DmmCoreTask.md 的 TIM8 频率：旧文档写成 1166Hz/512ms，实际 20kHz/10ms（PSC=0，ARR=7199，TIM8 时钟 144MHz）。
2. boot.h 的 sector 编号描述与 boot_state.c 不一致：实际 0/1/2=bootloader、3=状态、4~7=应用。
3. font.c:31 注释“yahei 18号”实为 16x20 字库。
4. DMM 电阻档注释与实现不符（DmmCoreTask.c:292 附近）。

## 附录 C：本文未覆盖/需补充调研

- 上位机（V7上位机/）代码质量与协议实现细节。
- USB Device（USB_DEVICE/）与 DFU/MSC 的边界条件。
- 硬件原理图/PCB 层面：继电器、DAC/ADC 基准、保护比较器、电源时序。
- 长期老化/EMC/温漂数据。
- 生产测试工装与校准流程。

> 说明：本文的 file:line 以当前工作区为准；若代码已变动，以 docs/INDEX.json 和实际 grep 为准。P0 项建议先在 build/Review 上编译通过，再上板逐项验证，不要一次性合入。
