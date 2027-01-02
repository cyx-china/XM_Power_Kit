# 系统级硬约束汇总

> 汇总文档 | 最后核对：`bd51f29`

本文件把"改错了会静默出事、且编译器不会报错"的约束集中在这里，每条都给出可核对的 `文件:行号`。逐组件细节见各组件文档。

## 一、用户参数与 bootloader（最高优先级）

1. **参数结构体布局必须与 bootloader 默认值镜像逐项一致**：`UserParamType_t`（`UserCode/Manager/UserDefineManage.h:98`）的字段顺序、`UserParamType_e` 枚举（`UserDefineManage.h:8`）顺序、`param_desc_table[]`（`UserCode/Manager/UserDefineManage.c:105`，**位置初始化、无指定下标**）与 `boot_param_default[248]`（`Bootloader/Inc/boot_param_default.h:19`，`BOOT_PARAM_COUNT 62` / `BOOT_PARAM_BYTES 248`）是同一份数据的四个副本。任一处插项、删项、调序都会让参数负载整体错位。P0-03 起文件层有 `magic/version/len/CRC32` 保护（`UserDefineManage.c:280` `param_read_slot` 全部校验通过才认），但**负载内部的字段顺序依然没有任何运行期校验**：结构一变必须同时递增 `PARAM_LAYOUT_VERSION`（`UserDefineManage.c:222`），并重跑 `Bootloader/tools/gen_param_default.py`。
2. **默认值以 `UserDefineManage.c:16`（`UserParamDefault`）为唯一数据源**，改完必须重跑 `python Bootloader/tools/gen_param_default.py`（脚本头注释 `Bootloader/tools/gen_param_default.py:1`–`28`，输出 `Bootloader/Inc/boot_param_default.h`）。忘记重跑 = 新机/格式化后用旧默认值。
3. **bootloader 硬编码了 4 个参数下标**：`BOOT_PARAM_SCREEN_BRIGHT = 49`、`BOOT_PARAM_SCREEN_FLIP = 51`、`BOOT_PARAM_SCREEN_ROTATE = 57`、`BOOT_PARAM_SCREEN_MIRROR = 59`（`Bootloader/Inc/boot.h:160`–`163`）。这 4 个参数**在枚举里的位置不能动**，已在 `boot.h` 里按固定下标取值（`Boot_Storage_Param16`，`Bootloader/boot_storage.c:84`）。
4. **bootloader 绝不覆盖已存在的参数文件**：`Bootloader/boot_storage.c:69`–`76` 只在 `f_stat` 失败（文件缺失）时写入默认值；任何"顺手补写"都会清掉用户校准。
6. **参数加载后必须过校验表**：`param_validate()`（`UserCode/Manager/UserDefineManage.c:577`）在 `param_apply_payload` 之后跑，
   凡 `data_len == 4` 的项都查 `isfinite`（NaN/Inf → 回默认），命中 `param_rules[]`（`:497`）的项查量程，
   风扇两个温度倒挂时两者一起回默认。**修复不是 clamp 而是整项回默认值**——夹到边界仍是错值。
   新增参数若要参与校验，必须在 `param_rules[]` 里按枚举 id 补一条；边界围着默认值放宽。
   修复计数在诊断页「参数」行以 `!N` 显示，排障时先看它：它非 0 说明磁盘/上位机给过非法值。
5. **负载格式固定**：62 × 4 = 248 字节、小端、`int16_t`/`uint16_t` 只占低 2 字节高 2 字节恒 0（`UserDefineManage.c:514` `param_pack_current`、`:524` `param_apply_payload`）。磁盘上每份负载外面还有 16 字节头（布局见 `docs/UserCode/Manager/UserDefineManage.md` 4.0 节）：`0:/uparam.a` / `0:/uparam.b` 双槽，写非当前槽 + 回读校验，掉电最多丢最后一次修改。上位机协议 `CMD_PARAM_SET` 仍然只发 248 字节裸负载，长度严格等于 248（`UserCode/Task/APP/SerialCoreTask/SerialCoreTask.c:136`）。
6. **新增参数只能追加到末尾**：加载时只覆盖 `br/4` 项，其余保留默认值（`UserDefineManage.c:243`–`280`）。中间插入 = 旧文件被误读。
7. **"恢复校准参数"的边界写死为 `DMM_Res_R2K`**（`UserDefineManage.c:178` `PARAM_LAST_CALIBRATION`）；新校准参数必须放在它之前。
8. **参数模块禁用 `Flash_MutexHandle`**：`UserDefineManage.c:187`–`189` 明确说明 `diskio.c` 内部会获取非递归的 `Flash_Mutex`，外层再拿必然自锁；本模块走全局的 `FsGuard`（`UserDefineManage.c:193-201`，递归互斥量，见 docs/UserCode/Utils/fs_guard.md）。
9. **`InitTask` 的 `Sys_Init` 里不能调用 `UserParam_SaveAllValues()`**：`UserDefineManage.c:224`–`282` 的加载与 `OtaService.c:240`–`243` 的告诫——加载前 `UserParam` 还是全 0，保存会把文件清零。

## 二、启动顺序与 OTA

10. **`SCB->VTOR = 0x08010000U` 必须在 `HAL_Init()` 之前**（`Core/Src/main.c:84`–`86`），因为 `HAL_Init` 会启用 TIM6 中断；应用区从 `0x8010000` 起、448 KB（`STM32F407xx_FLASH.ld:57`–`61`）。
11. **`Ota_BootConfirm()` 必须在 `f_mount` 成功之后、任何其它 Flash/文件写之前**执行（`UserCode/Task/InitTask.c:164`–`166`）。晚于其它写操作时掉电会被算作启动失败，累计 3 次自动回滚。
12. **任务必须在 `osKernelStart()` 之前全部创建**（`Core/Src/main.c:127` → `Core/Src/freertos.c:277`）；`LcdDraw_InitPool()` 也在这里（`Core/Src/freertos.c:332` 注释"必须在 `osKernelStart()` 之前完成"）。
13. **失败即红屏**：FLASH 与 FATFS 都失败时整屏 `0xf806`（`InitTask.c:74`），因为字库不可用，后续任何 `GFX_DrawString` 都没有意义。

## 三、内存预算（STM32F407VE：Flash 512 KB / SRAM 128 KB / CCMRAM 64 KB）

14. **应用区 448 KB**（`STM32F407xx_FLASH.ld:61`）、**SRAM 128 KB**（`:57`）、**CCMRAM 64 KB**（`:58`）。
15. **RTOS 堆只有 32768 字节**（`Core/Inc/FreeRTOSConfig.h:77`），`ucHeap` 被刻意放进 `0x10000000` 的 `.ccmram_rtos` 段（`Core/Src/freertos.c:50`、`STM32F407xx_FLASH.ld:155`）。14 个任务的栈合计约 23264 字节（见 [os_handles](UserCode/os_handles.md)），加 TCB/队列后余量不大。
16. **`GFX_DrawCommand_t` / `refresh_msg_t` 是刻意压缩的结构**：坐标打包 `(x<<16)|y`、`param1/param2` 被 6 种图元复用（`UserCode/Task/UserTask.h:81`–`101`）；绘图走 16 块静态池（`UserCode/Drivers/TFT_LCD/lcd_draw_api.c:17`），不再逐条 `pvPortMalloc`。
17. **全工程禁用 `printf` 的 `%f`**：`CMakeLists.txt:119`–`121` 已移除 `-u _printf_float`，统一走 `UserCode/Utils/format.h`（定点格式化），否则约 4 KB Flash 直接消失。
18. **栈溢出钩子只闪 LED**：`configCHECK_FOR_STACK_OVERFLOW = 2`（`Core/Inc/FreeRTOSConfig.h:84`），钩子在 `Core/Src/freertos.c:258`，用 `SysLed`（PC0）100 ms 闪，**不会复位**——看到慢闪灯就是栈溢出。

## 四、并发与外设

19. **`Start_InitTask` 的优先级是 `osPriorityRealtime7`**（`Core/Src/freertos.c:64`–`68`）；`SerialCoreTask` 是 `Realtime1`（`freertos.c:155`–`159`）；`LcdFlushTask` 是 `High1`（`freertos.c:78`–`82`）——渲染必须高于所有 APP，否则界面被拖死。
20. **`LcdFlushTask` 是唯一的屏幕输出者**：任何页面都只能通过 `lcd_draw_*`（`UserCode/Task/LcdFlushTask.c:27`–`31`），不能直接写 ST7789；`DRAW_DATA` 的完成信号 `DrawData_Done_SemHandle` 是计数 1、初值 0（`LcdFlushTask.c:41`–`43`），生产者必须"先清后等"（`lcd_draw_api.c:195`、`209`）。
21. **I2C1 一把锁管两个器件**：INA226 与 TMP102 合并为一次 `osMutexAcquire`/`Release`（`UserCode/Task/SensorTask.c:66`–`78`）；INA226 的电压/电流**必须两次事务**（`SensorTask.c:69`）。
22. **PWM 占空比必须按 `ARR` 现算**：`PWM_SetDuty` 用 `(arr+1)*percent/100`（`UserCode/Manager/SwitchManager.c:11`–`17`），头文件明令禁止硬编码 4999（`SwitchManager.h:27`–`28`）；TIM1 CH2 = 背光、CH3 = 风扇，必须在 InitTask 里 `HAL_TIM_PWM_Start`（`InitTask.c:139`、`142`）。
23. **背光渐变服务在中断上下文**：`PWM_BrightnessService()` 由 TIM6 1 ms 回调调用（`Core/Src/main.c:207`–`211`），只能写静态变量与 CCR，禁止阻塞 API。蜂鸣器 CCR 必须是 `(volume-1)/2`，否则 0 体积会得 32767、三极管常通（`InitTask.c:221`–`233`）。
24. **`DMM_Switch_Mode` 内含两段 `osDelay(20)`**（`SwitchManager.c:139`、`166`）：不能在中断里、也不能在持锁区间调用；档位切换必须先全部回到 OffState。
25. **`OSC_Magnify_Ctrl` 必须先清 PC13/14/15 三位再置位**（`SwitchManager.c:78`）；三位编码是模拟开关真值表，不是二进制权重（`SwitchManager.c:81`–`110`）。
26. **`DpsDc_ON()` 低电平有效、`DpsGnd_ON()` 高电平有效**（`SwitchManager.h:11`–`15`）；`DMM_Switch_Mode` 里同引脚的 OffState 与宏语义相反（`SwitchManager.c:127`）。

## 五、枚举与下标耦合

27. **`APP_CAL` 必须是 `AppListType` 最后一项**（`UserTask.h:115`），`APP_NONE` 必须为 0；`PageSelectTask.c:53` 用 `TargetApp > APP_CAL` 校验越界。
28. **`MainPageCursor_e` 与 `CAL_AppPage_t` 靠 "+1" 对应**：`CAL_current_page = cursor + 1`（`UserCode/Task/APP/CalibrateTask.c:137`），两个枚举顺序必须一一对应。
29. **`LcdFlushType` 枚举值即协议**：`lcd_draw_api` 按值发送、`LcdFlushTask.c:59` 按值分派，两端必须同步。

## 六、休眠与显示语义

30. **`Screen_ShowFlip` 是反语义**：0 = 发 `0x21` 开反色、1 = `0x20` 关（`InitTask.c:238`–`243`，与 `Bootloader/Inc/boot.h:161` 的注释一致）。
31. **休眠以 1 ms tick 计**（`configTICK_RATE_HZ = 1000`，`Core/Inc/FreeRTOSConfig.h:74`）；`Screen_Sleeptime == 0` 表示关闭休眠（`SensorTask.c:141`）；改完休眠时间必须调 `Sensor_ResetIdleTimer()`（`gui_settings.c:215`）。
32. **风扇回差 2 ℃、满速至少比启转高 5 ℃**（`SensorTask.c:89`–`103`），否则会每秒启停或除零。
33. **IWDG 由 9 个任务的心跳共同喂**（`UserCode/Task/WdtTask.c:176` `wdt_monitor`）：`wdt_deadline_ms[]`（`WdtTask.c:51`）与 `WdtTaskId_t`（`WdtTask.h:18`）顺序强绑定，加心跳源必须同时改三处；`Wdt_Init()` 只能由 `InitTask.c:127` 在所有任务与参数就位后调一次，且监控线程 `osThreadNew` 失败时**不许开狗**（否则 1.5 s 复位循环）；`wdt_report()` 只能传静态缓冲（`CDC_Transmit_FS` 只登记指针，传栈缓冲会把 USB 卡死）；APP_AWG / GUI / LcdFlush / Calibrate 刻意不计入判定（事件驱动或等人操作）。
34. **初始化分三级，失败处理各不相同**（`UserCode/Task/InitTask.c:83` 起）：**致命**只有外部 Flash 与 FATFS（`Init_Storage`），失败时每 2 s 重试并在错误页轮询按键，按住 1.5 s 调 `NVIC_SystemReset()` 交还 bootloader；**可降级**是 INA226/TMP102/MCP4725×2/用户参数，只置 `Init_WarnFlags` 位（位定义 `UserTask.h:45`–`49`）后继续启动；**只做一次**是 LCD/风扇/按键/编码器。
35. **应用绝不许自己格式化外部 Flash**：应用要 `0:/font` 下 17 个字库文件（`font.c:23` 起），bootloader 的 `Boot_Storage_Provision()`（`Bootloader/boot_storage.c:43`）只补目录与两个文件，格式化后 GUI 再也画不出字。错误页只能 `NVIC_SystemReset()` 把控制交回 bootloader 的 USB 维护模式。
36. **初始化致命窗口里按键只能用 `Key_AnyPressed()`**（`Keys.c:21`，直接读 GPIO）：`InitTask` 优先级 `Realtime7` 且用 `HAL_Delay` 忙等，`IndevDetectTask` 的 `Key_Scan` 根本不跑，`KeyEventQueue` 里不会有事件；反过来正常业务不要用 `Key_AnyPressed`（无消抖、不分键）。
37. **`0:/uparam.bin` 是 bootloader 的硬依赖，不能删也不能只写长度**：bootloader 自检「配置文件」只看它是否存在（`Bootloader/boot_selftest.c:138`），开机屏幕方向/反色/亮度也只从它读（`Bootloader/boot_storage.c:100`）。应用侧 `param_store`（`UserDefineManage.c:478`）每次写槽成功后必须用同一份负载覆写镜像（`param_write_mirror` `UserDefineManage.c:363`），启动时 `param_mirror_sync`（`UserDefineManage.c:380`）**按内容**核对（bootloader 可能刚用编译期默认值建过它，只看 fsize 会漏）；镜像与双槽不一致时以双槽为准。删掉镜像的后果：每次开机 bootloader 自检失败 → 8 秒倒计时后才进应用。
