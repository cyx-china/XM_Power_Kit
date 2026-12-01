# InitTask（InitTask.c / UserTask.h）

> 组件文档 | 代码行数：319 | 最后核对：P0-07（2026-12-02，分级初始化）

## 一、总作用

上电后第一个干活的业务任务，P0-07 起改成**三级初始化**：每一级失败后的处理方式不同，不再"任一失败就死循环"。

1. **只做一次** `Init_Periph_Once()`：LCD 初始化/清屏、背光与风扇 PWM 启动、按键与编码器初始化。失败没有恢复路径（这几个调用本身无返回值）。
2. **致命** `Init_Storage()`：`FLASH_Init()` → `f_mount(&fs, "0:", 1)`。失败则 `while` 每 2 秒重试一次；重试窗口里在屏幕上刷红底错误页，并**轮询按键**——按住任意键 1.5 秒就 `NVIC_SystemReset()`，把控制权交还 bootloader（它上电检测到按键会停在 USB 维护模式，可重传字库/固件）。
3. **可降级** `Init_Devices()`：INA226 / TMP102 / MCP4725×2 / 用户参数，缺谁只把 `Init_WarnFlags` 对应位置 1，状态页停 2 秒后照常进系统；主界面标题右侧出现黄色 `!`。

最后 `Serial_Init()` 打开上位机链路 → `Wdt_Init()` 开看门狗 → `osThreadResume(PageSelectTaskHandle)` 放行 APP 机 → `osThreadExit()` 自删。

**为什么不在应用里格式化外部 Flash**：应用依赖 `0:/font` 下 17 个字库文件（`font.c:23` 起），而 bootloader 的 `Boot_Storage_Provision()`（`Bootloader/boot_storage.c:43`）只补目录、`0:/font/bootloader/boot.bin` 与 `0:/uparam.bin`。应用自己格式化会把这些字库删掉、再也画不出字，所以错误页只负责"交还给 bootloader"。

任务属性来自 CubeMX：`Core/Src/freertos.c:63` / `:64`（栈 384×4 = 1536 字节，`osPriorityRealtime7` 最高优先级），`:337` 创建，`:395` 是 `__weak Start_InitTask` 由本文件强定义覆盖。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_InitTask` | 函数 | `InitTask.c:83` | 任务体，覆盖 `freertos.c:395` 的 weak 版本 |
| `Init_WarnFlags` | `volatile uint32_t` | 定义 `InitTask.c:74`，声明 `UserTask.h:50` | 降级位图：`INIT_WARN_INA226`(bit0) / `TMP102` / `MCP4725_DC` / `MCP4725_OSC` / `PARAM`，宏在 `UserTask.h:45`–`49` |
| `Flash_pass` … `UserParam_pass` | 7 个 `bool` | `InitTask.c:62`–`68` | 各级结果，状态页直接读；初始化后不再变化 |
| `hina226_input` / `htmp102_dcdc` | 全局句柄 | `InitTask.c:53` / `:55` | SensorTask 与 DPS 采集共用 |
| `hmcp4725_DC` / `hmcp4725_OSC` | 全局句柄 | `InitTask.c:57` / `:58` | DPS DAC（I2C3）/ 波形 DAC（I2C1） |
| `fs` | 全局 `FATFS` | `InitTask.c:51` | 全工程共享卷对象；`fil`/`res`/`br` 自 P0-02 起一律函数内局部 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_InitTask(void*)` | `InitTask.c:83` | `MX_USB_DEVICE_Init()` → 打印上次致命错误（`ErrorLog_Get`，`:89`–`:103`）→ `Init_Periph_Once` → `while (!Init_Storage)` 重试 → `Init_Devices` → 有降级则状态页停 2 秒（`:118`–`:121`）→ `Serial_Init` + `Wdt_Init` + 恢复 PageSelect + 自删 |
| `static void Init_Periph_Once(void)` | `InitTask.c:134` | `LCD_Init`(`:137`)、`LCD_Clear`、`HAL_TIM_PWM_Start(htim1, CH2)`(`:139`) 背光、`PWM_SetFanDuty(0)` + `HAL_TIM_PWM_Start(htim1, CH3)`(`:141`–`:142`) 风扇、`Key_Init`/`Encoder_Init`(`:145`–`:146`) |
| `static bool Init_Storage(void)` | `InitTask.c:150` | `FLASH_Init` 失败置 `Flash_pass=false` 返回 false；`f_mount` 失败先 `f_mount(NULL, "0:", 0)` 卸卷（否则下次挂载直接返回 `FR_OK`，重试会假成功）再返回 false；成功后紧接着 `Ota_BootConfirm()`(`:171`) |
| `static void Init_Devices(void)` | `InitTask.c:176` | INA226（`:177`）→ TMP102（手工填 `hi2c`/`dev_addr = 0x48<<1`）→ MCP4725_DC（I2C3）→ MCP4725_OSC（I2C1）→ `UserParam_LoadAllValues()`(`:204`)，失败置位对应 `INIT_WARN_*` 但继续 → 亮度兜底 10..100（`:211`）→ `Sensor_ResetIdleTimer` → 蜂鸣 `(volume-1)/2`（`:222` 起）→ `DpsRelease_ON` → `Screen_ShowFlip` 反色（`:238`）→ `LCD_SetOrientation`（`:245`）→ `WaveGen_DC(1000,0,0,0)`（`:248`） |
| `static void Init_Draw_Status(bool fatal)` | `InitTask.c:252` | `fatal` 时只 `GFX_ClearScreen(0xf806)` 刷红底（字库在外部 Flash，可能读不到）；否则画 7 行清单（FLASH/FATFS/INA226/TMP102/MCP4725_DC/MCP4725_OSC/用户配置）成功绿 `0x7e0` 失败红 `0xf800`，底部一行 `LAST ERR 0x… xN`（来自 `ErrorLog_Get`）或 `DEGRADED - see ! on home` |
| `static void Init_Fatal_Wait(void)` | `InitTask.c:299` | 共 `INIT_RETRY_MS`=2000 ms 窗口、每 `INIT_KEY_POLL_MS`=20 ms 轮询一次；`Key_AnyPressed()` 为真则 `held += 20`，累计到 `INIT_KEY_HOLD_MS`=1500 ms 调 `NVIC_SystemReset()`；释放则清零 |

### 关键常量（`InitTask.c:71`–`73`）

| 宏 | 值 | 含义 |
|---|---|---|
| `INIT_RETRY_MS` | 2000 | 致命失败的重试间隔，也是错误页停留窗口 |
| `INIT_KEY_POLL_MS` | 20 | 错误页按键轮询周期（用 `HAL_Delay`，占用 CPU） |
| `INIT_KEY_HOLD_MS` | 1500 | 按住多久算"要进维护模式" |

## 四、依赖关系

- 依赖：`ST7789` / `graphics`（状态页与清屏）、`Flash`（`FLASH_Init`）、`ff`（`f_mount`/`f_mount(NULL)`）、`INA226_Driver`、`TMP102`、`MCP4725`、`SwitchManager`（`PWM_SetFanDuty` / `PWM_SetBrightness` / `DpsRelease_ON`）、`wave_generator`、[UserDefineManage](../Manager/UserDefineManage.md)（`UserParam_LoadAllValues`）、`SerialCoreTask`（`Serial_Init`）、`OtaService`（`Ota_BootConfirm`）、`Keys`（`Key_Init` / `Key_AnyPressed`）/ `Encoder`、`tim`、`WdtTask`（`Wdt_Init`）、`ErrorLog`（`ErrorLog_Get`）。
- 被依赖：`Core/Src/freertos.c:337` 创建任务；[SensorTask](SensorTask.md) 用它的 `hina226_input` / `htmp102_dcdc`；DPS/AWG 用两路 MCP4725 句柄；`gui_home.c:91` 读 `Init_WarnFlags`。

## 五、约束与陷阱

- **`Ota_BootConfirm()` 必须紧跟在 `f_mount` 成功之后、任何其它 Flash/文件写之前**（`InitTask.c:169`–`171`）。bootloader 用 `BOOTOK` 判定本次启动，晚于其它写操作一旦掉电会算失败启动，累计 3 次自动回滚。
- **`f_mount` 失败必须先把卷卸掉**（`(void)f_mount(NULL, "0:", 0)`，`InitTask.c:166`）。FATFS 在卷已挂载时再 `f_mount` 直接返回 `FR_OK`，重试会当场"假成功"，随后第一次文件操作才炸。
- **致命阶段按键检测只能用 `Key_AnyPressed()` 直接读 GPIO，不能读 `KeyEventQueue`**。本任务优先级 `Realtime7` 高于 `IndevDetectTask`，`Init_Fatal_Wait` 用的是 `HAL_Delay`（占 CPU 忙等），这段时间 `Key_Scan` 根本不会跑，队列里永远不会有事件。
- **不许在 `InitTask` 里调 `UserParam_SaveAllValues()`**：此时 `UserParam` 可能还是默认值，会把参数文件整片覆盖（同一坑见 `OtaService.c:240`–`243` 注释）。
- **参数加载失败不阻断启动**（`InitTask.c:204`）：`UserParam_LoadAllValues` 内部失败会回默认值/重建文件，只有内存分配失败才返回错误，这里只置 `INIT_WARN_PARAM`。
- 亮度兜底 10..100（`InitTask.c:211`）；蜂鸣器 >100 截到 100、0 表示关断（`:222` 起重算 CCR）。**CCR 必须是 `(volume-1)/2`**：按 `(0-1)/2` 会得 32767，三极管常通发热。
- `Screen_ShowFlip` 语义是反的：**0 = 发 `0x21` 开反色**、1 = `0x20` 关（`InitTask.c:238`；bootloader `boot.h:161` 注释一致，改动要两处一起改）。
- 风扇与背光共用 TIM1（CH2 背光、CH3 风扇），两路都必须在这里 `HAL_TIM_PWM_Start`，APP 代码只管写比较值。
- 任务栈只有 1536 字节：`char emsg[56]` / `msg[48]` 是仅有的局部缓冲，**不要加大**。
- **`Wdt_Init()` 必须在 `Serial_Init()` 之后、`osThreadResume(PageSelectTaskHandle)` 之前**（`InitTask.c:126`–`128`）：此时参数与所有任务都已就位，开狗才不会在冷启动期间误复位。
- 降级路径**不清理** `Init_WarnFlags`：一旦置位要保持到复位，否则主界面告警会闪一下消失（现在没有任何清除点）。

## 六、待确认

- `fatal` 状态页只刷红底。若 `FLASH_Init` 成功而 `f_mount` 失败，其实字库文件读不到（GFX 也是走 FATFS），刷红底是对的；但如果将来字库改放内部 Flash，这条保守策略会让用户少看到"哪一级失败"的信息。
- `Init_Fatal_Wait` 的按键判定用 `Key_ReadLevel` 原始电平、不消抖（`Keys.c:21`）。累计 1.5 s 的窗口对抖动不敏感，但如果按键长期接触不良（电平抖动且有 20 ms 以上的"按下"窗口），可能被误判为按住。
- `Init_WarnFlags` 只在主界面标题右侧画一个 `!`（`gui_home.c:91`–`92`），其它 APP 页面没有提示，也无法查看具体是哪一项——诊断页目前只显示参数修复计数，没有展开这 5 位。
- `Init_Draw_Status(false)` 用 `GFX_DrawString` 画 16×16/24×24 字模，依赖 `0:/font` 已挂载；这一支只在 `Init_Storage` 成功后调用，前提成立。
