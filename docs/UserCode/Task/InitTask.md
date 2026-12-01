# InitTask（InitTask.c / UserTask.h）

> 组件文档 | 代码行数：243 | 最后核对：`bd51f29`

## 一、总作用

它是上电后第一个真正干活的业务任务：挂接 USB 设备驱动 → 按固定顺序初始化屏幕、风扇、按键、编码器、外部 FLASH、FATFS、INA226、TMP102、两路 MCP4725 → 读取 `0:/uparam.bin` 用户参数并把参数里记录的亮度/翻转/旋转/蜂鸣音量/休眠计时真正写进硬件 → 最后 `Serial_Init()` 打开上位机链路、`osThreadResume(PageSelectTaskHandle)` 放行 APP 机、`osThreadExit()` 自删。

任何一环失败，任务就不退出，而是在 LCD 上画"系统初始化状态"清单并死循环往 USART3 每 2 秒重发错误码——也就是说**失败路径是"可见但不可用"的有意设计，不是卡死**。

任务的栈/优先级由 CubeMX 生成在 `Core/Src/freertos.c:63`（`InitTaskHandle`）与 `Core/Src/freertos.c:64`（`InitTask_attributes`：384×4 = 1536 byte 栈，`osPriorityRealtime7`，最高优先级），由 `Core/Src/freertos.c:337` 创建。`Core/Src/freertos.c:395` 还有一个 `__weak Start_InitTask`，本文件的强定义覆盖它。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_InitTask` | 函数 | `InitTask.c:61` | 任务体，强定义覆盖 `freertos.c:395` 的 `__weak` 版本 |
| `HAL_StatusTypeDef` 返回值不给调用者——没有对外函数 |
| `hina226_input` | 全局 `INA226_HandleTypeDef` | `InitTask.c:42` | 输入 INA226 句柄，SensorTask 与 DPS 采集共用（extern 于 `SensorTask.c:37`） |
| `htmp102_dcdc` | 全局 `TMP102_HandleTypeDef` | `InitTask.c:44` | DCDC 温度传感器句柄（extern 于 `SensorTask.c:35`） |
| `hmcp4725_DC` | 全局 `MCP4725_HandleTypeDef` | `InitTask.c:46` | 数控电源 DAC，挂在 **I2C3**（extern 于 `UserTask.h:41`） |
| `hmcp4725_OSC` | 全局 `MCP4725_HandleTypeDef` | `InitTask.c:47` | 波形发生器 DAC，挂在 **I2C1**（extern 于 `UserTask.h:42`） |
| `fs` | 全局 FATFS 卷对象 | `InitTask.c:40` | 全工程共享；P0-02 起 `fil`/`res`/`br` 已删除，一律函数内局部，多步序列由 `FsGuard` 串行化 |
| `Flash_pass` … `UserParam_pass` | 7 个 `bool` | `InitTask.c:49`–`55` | 各环节初始化结果，失败时保持 `false` 直到死循环 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_InitTask(void*)` | `InitTask.c:61` | `MX_USB_DEVICE_Init()` → `Sys_Init()`；成功则 `Serial_Init()` + 恢复 PageSelectTask + `osThreadExit()`；失败则画状态页并死循环每 2 s 发一次 UART3 错误串 |
| `static bool Sys_Init(void)` | `InitTask.c:137` | 真正的初始化序列（见下方"初始化顺序"），返回 `pass`；所有失败点都会把对应 `*_pass` 置 `false` 并让 `pass = false` |

### 初始化顺序（`Sys_Init` 内，逐步核对过行号）

| 步 | 行 | 动作 | 失败后果 |
|---|---|---|---|
| 1 | `InitTask.c:141` | `LCD_Init()` + `LCD_Clear(0x0000)` | 无返回值可判 |
| 2 | `InitTask.c:143` | `HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2)` 背光 PWM | — |
| 3 | `InitTask.c:145`–`146` | `PWM_SetFanDuty(0)` 后启动 TIM1 CH3 风扇 PWM | — |
| 4 | `InitTask.c:149`–`150` | `Key_Init()`、`Encoder_Init()` | — |
| 5 | `InitTask.c:153` | `FLASH_Init()`（W25Q256 等 SPI Flash） | `Flash_pass = false` |
| 6 | `InitTask.c:159` | `f_mount(&fs, "0:", 1)` | `Fatfs_pass = false` |
| 6b | `InitTask.c:166` | **仅挂载成功时** `Ota_BootConfirm()`：向 bootloader 确认本次启动成功并清掉升级请求 | 必须早于一切 Flash 写操作，否则掉电会误触发回滚 |
| 7 | `InitTask.c:170` | `INA226_Init(&hina226_input, &hi2c1, INPUT_ADDR, 16.0f, 0.005f)` | `INA226_pass = false` |
| 8 | `InitTask.c:176`–`179` | 手工填 `htmp102_dcdc.hi2c = &hi2c1`、`dev_addr = 0x48 << 1`，再 `TMP102_Init()` | `TMP102_pass = false` |
| 9 | `InitTask.c:185` | `MCP4725_Init(&hmcp4725_DC, &hi2c3, MCP4725_ADDR)` | `MCP4725_DC_pass = false` |
| 10 | `InitTask.c:189` | `MCP4725_Init(&hmcp4725_OSC, &hi2c1, MCP4725_ADDR)` | `MCP4725_OSC_pass = false` |
| 11 | `InitTask.c:195` | `UserParam_LoadAllValues()`，读 `0:/uparam.bin` 到 `UserParam` | `UserParam_pass = false`，但**后续仍会用默认值继续跑** |
| 12 | `InitTask.c:202`–`207` | 亮度兜底：参数 <10 或 >100 时强制 100，然后 `PWM_SetBrightness()` | — |
| 13 | `InitTask.c:210` | `Sensor_ResetIdleTimer()` | — |
| 14 | `InitTask.c:213`–`224` | 蜂鸣音量：>100 截到 100；==0 时 `HAL_TIM_PWM_Stop(htim9, CH1)` 且 CCR 写 0；否则 CCR = `(volume-1)/2` | — |
| 15 | `InitTask.c:226` | `DpsRelease_ON()`（PD3 泄放电阻接通） | — |
| 16 | `InitTask.c:229`–`233` | `Screen_ShowFlip == 0` 发 `0x21`（开反色），否则发 `0x20` | — |
| 17 | `InitTask.c:236`–`237` | `LCD_SetOrientation(Rotate180 & 1, FlipHorizontal & 1)` | — |
| 18 | `InitTask.c:239` | `WaveGen_DC(1000, 0, 0, 0)` 把波形输出拉到 0 V | — |

### 失败提示页（`InitTask.c:74`–`133`）

- `InitTask.c:74`：FLASH 与 FATFS **同时**失败时整屏涂 `0xf806` 红屏——因为读不到字库，后续所有 `GFX_DrawString` 都没有字形可用。
- 七行清单：FLASH / FATFS / INA226 / TMP102 / MCP4725_DC / MCP4725_OSC / 用户配置；成功绿 `0x7e0`、失败红 `0xf800`。
- `InitTask.c:103` 的死循环用 `sprintf` + `HAL_UART_Transmit(&huart3, ..., 100)` + `HAL_Delay(2000)`，注释明确"此处要用占用CPU的延迟"。

## 四、依赖关系

- 依赖：`ST7789` / `graphics`（画状态页）、`Flash`（`FLASH_Init`）、`ff`（挂载与参数文件）、`INA226_Driver`、`TMP102`、`MCP4725`、`SwitchManager`（`PWM_SetFanDuty` / `PWM_SetBrightness` / `DpsRelease_ON`）、`wave_generator`、[UserDefineManage](../Manager/UserDefineManage.md)（`UserParam_LoadAllValues`）、`SerialCoreTask`（`Serial_Init`）、`OtaService`（`Ota_BootConfirm`）、`Keys` / `Encoder`、`tim`。
- 被依赖：`Core/Src/freertos.c:337` 创建任务；[SensorTask](SensorTask.md) 使用它初始化的 `hina226_input` / `htmp102_dcdc`；DPS/AWG 使用 `hmcp4725_DC` / `hmcp4725_OSC`。

## 五、约束与陷阱

- **顺序不可乱**：`f_mount` 成功之后、任何 Flash/文件写之前必须调用 `Ota_BootConfirm()`（`InitTask.c:164`–`166` 注释）。bootloader 靠 `BOOTOK` 判断本次启动是否成功，晚于其它写操作一旦掉电会被算作失败启动，累计 3 次自动回滚。
- `Sys_Init` 里**绝不能**调用 `UserParam_SaveAllValues()`：此时 `UserParam` 可能还是全 0/默认值，会把 `uparam.bin` 整片覆盖（见 `UserCode/Task/APP/SerialCoreTask/OtaService.c:240`–`243` 对同一个坑的注释）。
- 参数加载失败（`InitTask.c:195`）**不会**阻止系统继续启动：`load` 内部失败时会把 `UserParam` 置为 `UserParamDefault` 并重建文件，只有内存分配失败才返回 `HAL_ERROR`。
- 亮度兜底区间是 `10..100`（`InitTask.c:204`），蜂鸣器 >100 截到 100、0 表示关断（`InitTask.c:215`–`224`）。**蜂鸣器 CCR 必须用 `(volume-1)/2`**：注释指出若按 `(0-1)/2` 算会得到 32767，三极管常通发热。
- `Screen_ShowFlip` 语义是反的：**0 = 发 `0x21` 开反色**、1 = `0x20` 关反色（`InitTask.c:229`）。bootloader 的注释（`Bootloader/Inc/boot.h:161`）也是"0=开反色 1=关反色"，改动时要两处一起改。
- 风扇与背光共用 TIM1：CH2 = 背光、CH3 = 风扇。两路都必须在 `InitTask` 里 `HAL_TIM_PWM_Start` 才能输出，APP 代码只管写比较值。
- 任务栈只有 1536 字节，但 `Sys_Init` 内是纯调用、没有大局部数组；不要在这个任务里加缓冲区（例如把 `char message[40]` 放大到几百字节）。
- 优先级 `osPriorityRealtime7` 高于 `SerialCoreTask`(`Realtime1`)：初始化期间其它任务拿不到 CPU，USB 中断来的请求会排队到 `SerialReqQueue`（深度 3）里。
- `hma226` 的量程注释：16 A × 0.005 Ω = 80 mV < INA226 ±81.92 mV。改分流电阻或额定电流时必须重算，否则会削顶。

## 六、待确认

- `Sys_Init` 失败时任务死循环，但 **SensorTask 等其它任务已经在跑**（它们在 `MX_FREERTOS_Init` 里一次性创建）：此时传感器值会继续更新、`LcdFlushTask` 也在消费队列，只是没有任何 APP 被唤醒。是否符合预期不明。
- `InitTask.c:74` 的红屏条件写的是 `!Flash_pass && !Fatfs_pass`；只要单独 FLASH 失败、FATFS 却挂上了（理论上不可能，因为挂载依赖 Flash 驱动），就不会红屏，会走正常的清单页并在黑屏/乱码字上画字。
- `InitTask.c:102` 的 `char message[40]` 与 `sprintf` 只写常量串，属于历史写法，无需改但可简化。
