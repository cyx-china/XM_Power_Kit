# boot_main（boot_main.c）

> 组件文档 | 代码行数：455 | 最后核对：`bd51f29`

## 一、总作用

它是 Bootloader 的入口与总调度：`main()` 从"点亮背光"开始，按「时钟 → GPIO/按键 → 屏幕 → 外部 Flash → 文件系统 → 出厂文件 → 自检 → OTA → 跳转」的顺序把整机拉起来。
它本身只做**流程编排与判定**，每一段能力都委托给 `boot_*.c` 里的模块；同时提供两个全工程共用的工具 `Boot_Led` 与 `Boot_Gpio_*`。
设计取向是**正常启动全程不出图**：只有需要格式化、外部 Flash 读不出来、自检未通过、没有可用固件时，才把自检表/错误页画出来（见 [boot_ui](boot_ui.md)、[boot_selftest](boot_selftest.md)）。
它由 startup 的 `Reset_Handler` 直接调用，是 bootloader 里唯一的执行流，没有任务/队列概念。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `g_boot_stage` | 全局 `volatile uint8_t`（初值 0） | `Inc/boot.h:186` | 启动阶段 0~7（0=复位后，1=时钟，2=GPIO，3=屏幕，4=外部 Flash，5=文件系统，6=OTA 决策，7=跳转）。**被 `Boot_Panic` 用来决定 LED 闪烁次数**，排查"卡在上电"先看它 |
| `g_boot_lcd_ready` | 全局 `volatile uint8_t`（初值 0） | `Inc/boot.h:188` | 屏幕已初始化完成；`Boot_Panic` 只在其为 1 时才敢往 FSMC 写色块 |
| `Boot_Led` | 函数 | `Inc/boot.h:181` | 直写 `GPIOC->BSRR` 控制 PC0，不依赖 HAL |
| `Boot_Gpio_Setup` | 函数 | `Inc/boot.h:200` | 寄存器级 GPIO 配置（复用/推挽），全 bootloader 的引脚初始化都走它 |
| `Boot_Gpio_Input` | 函数 | `Inc/boot.h:199` | 寄存器级 GPIO 配成**输入**模式，专给按键用 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `int main(void)` | `boot_main.c:204` | 上电总流程。正常路径以 `Boot_App_Jump()` 结束且不返回；异常路径进 `Stay_Forever()` 常驻维护模式 |
| `void Boot_Led(bool on)` | `boot_main.c:31` | PC0 点亮/熄灭（`BSRR` 低 16 位置位、高 16 位清零）。被 `Stay_Forever` 的 400ms 慢闪、`Boot_Panic` 的闪烁计数、`Boot_App_Jump` 的跳转前熄灭共用 |
| `void Boot_Gpio_Setup(GPIO_TypeDef *port, uint32_t pins, bool is_af, uint32_t pull, uint32_t speed, uint32_t af)` | `boot_main.c:44` | 逐引脚写 `MODER/OTYPER/OSPEEDR/PUPDR`；复用模式再写 `AFR[i<8 ? 0 : 1]`。**非复用分支写的是输出（MODER=01）**，不能用来配输入引脚 |
| `void Boot_Gpio_Input(GPIO_TypeDef *port, uint32_t pins, uint32_t pull)` | `boot_main.c:73` | 把 `MODER` 对应两位清 0（输入）+ 设上/下拉。专门解决"按键脚被当输出拉低、永远读成按下"的问题（`boot_main.c:70-72`） |
| `static void Boot_Gpio_Init(void)` | `boot_main.c:88` | 开 GPIOC 时钟，PC0 先置灭再配成输出 |
| `static void Boot_Clock_Init(void)` | `boot_main.c:98` | HSE → PLL(M=4/N=144/P=2/Q=6) → **SYSCLK 168MHz、AHB 168、APB1 42、APB2 84**、`FLASH_LATENCY_4`、电压等级 SCALE1。任一步失败直接 `Boot_Panic(g_boot_stage)`；参数与应用 `SystemClock_Config` 保持一致 |
| `static void Ui_Show(void)` | `boot_main.c:133` | 惰性画自检界面：`s_ui_shown` 已置位或 `s_lcd_ok` 为假就直接返回；否则画标题栏/底栏 + `Boot_SelfTest_Paint()` 并置位 `s_ui_shown` |
| `static void Stay_Forever(void)` | `boot_main.c:146` | **维护模式主循环（不返回）**：初始化 USB CDC → 每圈 `Boot_Proto_Poll()` 收帧、检测枚举状态变化刷新提示行、每 400ms 翻转 LED、`HAL_Delay(1)` |
| `static void Make_Countdown_Text(char *out, uint32_t seconds)` | `boot_main.c:184` | 拼"N 秒后进入系统，按键停留"：`seconds>9` 取模 10 只印个位，尾串 `Boot_Txt_JumpIn`，输出最多 38 字符 + '\0'（调用方给 40 字节缓冲） |

### `main()` 分段（`boot_main.c:204` ~ `boot_main.c:392`）

| 段 | 行号 | 动作与分支 |
|---|---|---|
| 0 背光 | `209` | `Boot_Lcd_Backlight(true)` **在 `HAL_Init` 之前**，几微秒内出光，保证后面任何一步失败都不是全黑屏 |
| 1 时基+时钟 | `211-214` | `HAL_Init()`（SysTick 由 [boot_it](boot_it.md) 的 `SysTick_Handler` 驱动）→ `g_boot_stage=1` → `Boot_Clock_Init()` |
| 2 GPIO/按键/CRC | `216-220` | `g_boot_stage=2` → `Boot_Gpio_Init` / `Boot_Key_Init` / `Boot_Crc32_Init` → 点亮 LED 表示"正在启动" |
| 3 屏幕 | `222-223` | `g_boot_stage=3`；`s_lcd_ok = Boot_Lcd_Init()`。**屏幕失败不阻断启动**，只影响出图 |
| 4 外部 Flash | `225-226` | `g_boot_stage=4`；`flash_ok = Boot_Flash_Init()` |
| 5 屏幕补妆 | `230-242` | 屏幕可用时：`Boot_Font_Init()`（外部字库优先、内嵌兜底）→ `Boot_Lcd_SetInversion(true)` → `BacklightPwm(50)` → 整屏清黑 |
| 6 文件系统 | `244-328` | `g_boot_stage=5`；用 `Boot_Fs_MountEx()` 拿三档结果，I/O 错误最多重试 3 次（每次间隔 20ms）。分支：① `BOOT_FS_RESULT_NO_FILESYSTEM`（真空白卷）→ `Ui_Show()` + `Boot_Fs_Format()`，`did_format` 记录；② `BOOT_FS_RESULT_IO_ERROR` → **不格式化**，进错误页「外部 Flash 读取失败 / 按住任意键 3 秒强制格式化」，每 20ms 采样 `Boot_Key_Pressed()`，按住累计 3000ms 才格式化，格式化失败 → 「格式化失败」+ `Stay_Forever()`；③ `BOOT_FORCE_FORMAT=1` 无条件格式化（工具固件）；④ `BOOT_FS_FAULT=1/2` 是排障钩子，强制把结果改成 I/O 错误 / 无文件系统 |
| 7 出厂文件 | `331-340` | `fs_ok` 时 `Boot_Storage_Provision()`（建目录 / 写字库 / 建参数文件），位图 `prov` 传给自检 |
| 8 按参数修屏 | `342-361` | 读 `uparam.bin` 第 51/57/59 号参数修正反色与方向；若第 6 段已画过界面，则按新设置清屏重画 |
| 9 自检 | `363-370` | `Boot_SelfTest_Begin` + `Boot_SelfTest_Run(fs_ok, did_format, prov)`，静默执行；界面已亮则重画一次 |
| 10 按键停留 | `382-397` | 上电按住任意键 → `HAL_Delay(30)` 去抖后再确认 → 画自检表 + "按住按键：已停在维护模式" → `Stay_Forever()` |
| 11 OTA 决策 | `399-407` | `g_boot_stage=6`；`fs_ok` 时调 [boot_ota](boot_ota.md) 的 `Boot_Ota_Boot()`；之后**重新**算 `app_ok = Boot_App_Valid()` 并刷新自检表第 6 行 |
| 12 判定 | `409-454` | `g_boot_stage=7`。① `!fs_ok \|\| !app_ok` → 自检表常驻 + `Stay_Forever()`；② `Boot_SelfTest_AllOk()` → `Boot_App_Jump()`；③ 否则画"自检未通过"+ **8 秒倒计时**（每 100ms 采样一次按键，任一时刻按下即停留），超时后 `Boot_App_Jump()` |

## 四、依赖关系

- 依赖：`stm32f4xx_hal`（`HAL_Init`/`HAL_RCC_*`/`HAL_GetTick`/`HAL_Delay`）、[boot_lcd](boot_lcd.md)、[boot_font](boot_font.md)、[boot_flash](boot_flash.md)、[boot_fs](boot_fs.md)、[boot_storage](boot_storage.md)、[boot_selftest](boot_selftest.md)、[boot_ota](boot_ota.md)、[boot_app](boot_app.md)、[boot_usb](boot_usb.md)、[boot_proto](boot_proto.md)、[boot_crc](boot_crc.md)、[boot_it](boot_it.md)（`Boot_Panic`）
- 被依赖：`startup_stm32f407xx.s` 的 `Reset_Handler`；**全 bootloader** 都调用 `Boot_Led` / `Boot_Gpio_Setup` / `Boot_Gpio_Input`——这三个是公共工具，虽然定义在 main.c 里
- 编译期开关：`BOOT_FORCE_FORMAT`（`Inc/boot.h:26-28`，默认 0；CMake 选项 `BOOT_FORCE_FORMAT=ON` 同时会把产物改名 `XM_Power_Kit_Boot_FormatOnce`，见 `Bootloader/CMakeLists.txt:96-99`）；`BOOT_FS_FAULT`（`Inc/boot.h:34-36`，默认 0，1=强制模拟 I/O 错误、2=强制模拟无文件系统，只用于验证 P0-08 策略）

## 五、约束与陷阱

- **`Boot_Gpio_Setup` 非复用 = 输出，不能配输入**：按键必须走 `Boot_Gpio_Input`，否则引脚被配成推挽输出低电平，`IDR` 恒读 0 → 每次上电都判成"按住按键"直接进维护模式（`boot_main.c:70-72`、`boot_main.c:188`）。
- **背光必须先于点屏**：`Boot_Lcd_Backlight(true)` 位于 `HAL_Init()` 之前（`boot_main.c:208`），只依赖 `Boot_Gpio_Setup` + `HAL_GPIO_WritePin`，不依赖 SysTick。调整 init 顺序时不得把它挪到时钟初始化之后。
- **Flash 预算只剩约 4.2KB**（P0-08 后实测 FLASH 区 44844 B，上限 48KB = 49152 B）。本文件编译后体量居前（`main` 单独约 4.8KB），且新增文案会连带撑大内嵌字库（`gen_boot_font.py` 扫描 `Bootloader/*.c` 里的全部字符串），加功能前先估算。
- **`Ui_Show()` 是惰性的**：`s_ui_shown` 置位后不再重画标题栏；需要按新设置重画必须先手动 `s_ui_shown = false` 再清屏（`boot_main.c:292-296` 是唯一如此处理的地方）。
- **8 秒倒计时只在"应用有效但自检有 FAIL"时出现**：应用无效或文件系统不可用时界面常驻、不倒计时（`boot_main.c:350-357`）。想强制停留只能上电按键或让某项自检失败。
- **`Stay_Forever()` 的 USB 只初始化一次**：`Boot_Usb_Init()` 失败后不重试，且循环里的 `Boot_Proto_Poll()` 也随之不执行（`boot_main.c:153-170`）。热插拔只影响提示行，不影响轮询。
- **自动格式化只能由 `BOOT_FS_RESULT_NO_FILESYSTEM` 触发**（`boot_main.c:281`）：把 `IO_ERROR` 也放进格式化分支，等于「SPI 一抖动就清空字库和固件包」——HOTFIX-01 的事故就是这么来的。任何新增的挂载失败分支都必须先判断 `fs_res`，不得只判 `!fs_ok`。
- **`main()` 调用两次 `Boot_App_Valid()`**（`345`，以及自检内 `boot_selftest.c:164`）：OTA 搬运后必须重算，不能沿用 OTA 之前的结论。

## 六、待确认

- `boot_main.c:169` 只在 USB 初始化成功时刷"维护模式/已连接"提示；`Boot_Usb_Init` 失败时界面停在上一条自检提示，没有明确的"USB 不可用"提示。
- 参数 49（`Screen_Brightness`）在 bootloader 里**没有被读取**，亮度固定 50%（`boot_main.c:238`），与 README 描述一致但与"跟随用户设置"的直觉不同。
- 「按住任意键 3 秒强制格式化」这条人工通道只做了代码审查，未做电气实测（台架上无法无人值守地按住按键）；逻辑是每 20ms 采样一次、松开即清零 `held_ms`，误触不会累积。
- `Boot_Clock_Init` 失败时 `g_boot_stage` 已是 1，`Boot_Panic(1)` 会闪 2 次；但此时 `HAL_GetTick` 的时基状态不确定，`panic_wait` 是纯忙等循环，闪烁周期随主频变化，计数只能人工数。
