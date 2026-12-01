# boot_app（boot_app.c）

> 组件文档 | 代码行数：117 | 最后核对：本次 P0-12 提交

## 一、总作用

它是"能不能跳、怎么跳"的判定与执行者：读应用区起始的两个字（栈顶 SP、复位向量 PC），用**地址区间**判断里面是不是一个看起来合法的 Cortex-M 镜像，再做最小化的内核清理后跳过去。
P0-12 起它做**两级检查**：先看向量表是否合理（SP 在 SRAM、PC 在应用区且为 Thumb），再按 [boot_state](boot_state.md) 记录里上次写入并回读校验过的 `app_crc`/`app_size` **逐块重算镜像 CRC** 比对。这样"部分擦写、位翻转、升级中途掉电"留下的"看起来能跳"的坏固件会被挡在门外；状态记录里没有指纹（`0` / `0xFFFFFFFF`，例如刚用 ST-Link 烧过）时退化为只查向量表，保持开发流程可用。
它**不看版本号、不看 OTA 状态位**——状态机的判定在 [boot_ota](boot_ota.md)，跳转前的完整决策在 [boot_main](boot_main.md) 的 `main` 里。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Boot_App_Valid` | 函数 | `Inc/boot.h:177` | 应用区向量表是否合理；自检第 6 项与跳转前判断共用 |
| `Boot_App_Jump` | 函数 | `Inc/boot.h:178` | 不返回，跳转到 `BOOT_APP_ADDR` |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static bool read_vector(uint32_t offset, uint32_t *value)` | `boot_app.c:10` | 读 `BOOT_APP_ADDR + offset` 处的字；先判 `addr + 4` 是否越过 `BOOT_APP_ADDR + BOOT_APP_SIZE`，越界返回 false |
| `bool Boot_App_Valid(void)` | `boot_app.c:22` | 取偏移 0 的 SP 与偏移 4 的 PC：SP 必须落在 `0x20000000..0x20020000`（`BOOT_RAM_START/BOOT_RAM_END`，128KB SRAM 全段）；PC 必须落在 `BOOT_APP_ADDR + 0x100` 到应用区末尾之间且 bit0 = 1（Thumb 态）。向量表通过后再 `Boot_State_Peek` 取 `app_crc/app_size`（要求 `app_crc` 非 0/`0xFFFFFFFF`、`app_size` 在 `1024..BOOT_APP_SIZE`），按 1024 字节分块 `Boot_Crc32_Update` 重算并与 `app_crc` 比对，不符返回 false |
| `void Boot_App_Jump(void)` | `boot_app.c:47` | 灭 LED → 关总中断 → 清 SysTick（CTRL=0、VAL=0、置 PENDSTCLR）→ 清 NVIC 的 ICER[0..7] 与 ICPR[0..7] → `SCB->VTOR = BOOT_APP_ADDR` → `DSB/ISB` → `__set_MSP(sp)` → 调 PC。**不重新开中断** |

为什么下限取 `BOOT_APP_ADDR + 0x100`：它把"PC 落在向量表自身"和"PC 指回 bootloader 区"这两类典型垃圾值排除，同时不限制应用真正的 `Reset_Handler` 位置。

## 四、依赖关系

- 依赖：`Inc/boot.h` 的分区宏、`cmsis_gcc.h` 的内核内建、`main.h`（LED 引脚）、`boot_main.c:31` 的 `Boot_Led` 间接经 `BOOT_LED_*` 宏
- 被依赖：[boot_main](boot_main.md)（上电流程最后一步与"应用无效"分支）、[boot_selftest](boot_selftest.md)（第 6 项）、[boot_ota](boot_ota.md)（升级完成后跳转）、[boot_proto](boot_proto.md)（`SYS_INFO` 回报应用状态时间接依赖其结论）

## 五、约束与陷阱

- **CRC 校验依赖状态记录，不是自包含的**：记录里的 `app_crc/app_size` 只由 [boot_ota](boot_ota.md) 的 `program` 在"写入并回读校验成功"之后写入。**用 ST-Link 直接烧应用不会更新它** —— 若记录里还留着旧镜像的指纹，新镜像会因为"CRC 不符"被判定无效、bootloader 拒绝跳转。开发流程：烧完应用同时 `flash erase_address 0x0800C000 0x4000` 擦掉状态区（此时 `app_crc=0xFFFFFFFF`，退化为只查向量表）。
- **镜像 CRC 只覆盖 `app_size` 字节**：尾部未使用的 Flash 不参与，所以"应用区剩余空间被擦成 0xFF"不影响判定；反过来，若状态记录里的 `app_size` 大于真实镜像，会把后面的垃圾算进 CRC 而误判无效 —— `app_size` 与 `app_crc` 必须由同一次搬运一起写。
- **SP 区间取的是全 128KB**（`0x20000000..0x20020000`）：F429 的 SRAM 由 SRAM1(112KB)+SRAM2(16KB) 组成，地址连续，宏值正确；但若应用把栈放在 CCM（F407 类是 0x10000000）或外部 SDRAM，这里会误判为无效 —— 换芯片型号时要同步改 `Inc/boot.h:20-21`。
- **跳转前必须清 NVIC 与外设中断**（`boot_app.c:60-74`）：bootloader 里已经跑过 SysTick 与 USB OTG 中断；若不清，应用还没跑 `HAL_Init` 就可能被挂起的 OTG 中断打断，进应用的未初始化中断向量（通常直接 HardFault）。这也是为什么这里是逐个清 `ICER/ICPR[0..7]`，而不是只关 PRIMASK。
- **不清外设寄存器**：USART/SPI/I2C/USB 的使能位保持 bootloader 里的状态，应用 `MX_*_Init` 会重新配置，但**时钟使能不会自动关闭**；若应用得靠复位后的默认状态工作（例如某外设当 GPIO 用），需自行反初始化。
- **不重新开中断**：跳转时 `__disable_irq()` 之后没有恢复，依赖应用的 `SystemInit/reset handler` 自己开。若应用假设"中断是开着的"而在早期就用 `HAL_Delay` 等 tick，会死等。
- **`VTOR` 必须在 `__set_MSP` 之前设置**（`boot_app.c:70-76`）：顺序颠倒时，若在两条指令之间来了 NMI/HardFault，会按 bootloader 的向量表取地址，异常上下文对不上。
- 本函数**不返回**，调用方无法在跳转失败后继续处理（例如应用一进去就崩，bootloader 已不存在）；"跳过去就挂了"的唯一恢复路径是重新上电并按住按键进维护模式，见 [_OVERVIEW](_OVERVIEW.md)。

## 六、待确认

- 应用区最后 4 字节等边界情况：当 `BOOT_APP_SIZE` 不是整数个扇区时，`read_vector` 的越界检查只保向量表两个字的读，不保证应用映像本身不越界。
- 实际产品是否允许"SP 落在 SRAM 之外"的应用（例如未来换 F429 的 SDRAM 栈）——若允许，需改这里的判据。
- `boot_app.c:60-74` 清 NVIC 用 `NVIC->ICER[i] = 0xFFFFFFFF`，对 F4 的 8 组寄存器足够覆盖全部 82 个中断；换更大中断数的芯片要复查循环上界。
