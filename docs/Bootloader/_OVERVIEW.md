# Bootloader 总览

> 总览文档 | 代码行数：17 个 .c 共 3630 行，另加 2 个头文件 | 最后核对：`bd51f29`

## 一、它是什么

XM_Power_Kit_V7 的 bootloader 是一个**无操作系统、无动态内存**的上电程序，占 48KB，起于 0x08000000，负责"自检 + 版本裁决 + 跳转到应用"，并在需要时提供一条 USB 维护通道。
它不参与业务：不采样、不控功率、不跑 PID，业务全在 0x08010000 的应用里。它存在的理由只有三个——**换固件不拆机、坏固件能回滚、白板能自检**。

实测镜像尺寸（`-Os` 与 LTO）：text **43564** 字节、data **468** 字节、bss **39388** 字节；48KB 上限下**只剩约 5.5KB**。这个数字是本文所有设计取舍的根源。

## 二、分区表

| 区域 | 起始地址 | 大小 | 扇区 | 内容 |
|---|---|---|---|---|
| Bootloader | `0x08000000` | 48KB | sector 0 / 1 / 2（16+16+16） | 本目录全部代码 |
| OTA 状态 | `0x0800C000` | 16KB | sector 3 | `boot_record_t`（64 字节）× 256 槽的**追加日志**，每条独立 CRC；槽满才擦扇区 |
| 应用 | `0x08010000` | 448KB | sector 4 / 5 / 6 / 7（128+128+128+64） | 主固件 |
| 外部 Flash 文件系统 | `0:/` | 整片 W25Q（32 或 64MB） | — | FAT，`0:/font`、`0:/ota`、`0:/images`、`0:/uparam.bin` |

分区宏定义在 `Inc/boot.h:16-19`。**注意：该处注释写的"sector0/1/2 起"与"sector2~7 共 480KB"和代码实际使用的扇区号不一致**（代码把状态放在 sector3、应用放在 sector4~7），以本表为准，详见 [boot_h](boot_h.md) 与 [boot_state](boot_state.md) 的"待确认"。

外部 Flash 上的关键文件：

| 路径 | 生成方 | 消费者 | 说明 |
|---|---|---|---|
| `0:/ota/FW.BIN` | 上位机（USB） | bootloader | 待安装升级包（80 字节包头加镜像） |
| `0:/ota/PREV.BIN` | bootloader | bootloader | 上一版备份，回滚用 |
| `0:/ota/REQ.BIN` | 应用 | bootloader | 升级或回滚请求（8 字节），**读完即删** |
| `0:/ota/BOOTOK.BIN` | 应用 | bootloader | 新固件启动成功的签收单（44 字节） |
| `0:/font/bootloader/boot.bin` | bootloader（由内嵌字库写出） | bootloader | BFNT 字库，缺失或大小不符时自动重写 |
| `0:/uparam.bin` | 应用（bootloader 只在缺失时创建） | 两侧 | 62 个参数 × 4 字节 = 248 字节，**存在即绝不覆盖** |

## 三、上电完整流程

入口在 `boot_main.c:205`，以下判定括号内为行号。

1. **点背光**（`boot_main.c:209`）：`Boot_Lcd_Backlight(true)` 只写 GPIO，不依赖时钟与 HAL，上电几微秒就有光。
2. **`HAL_Init`**（`boot_main.c:211`）→ `g_boot_stage = 1` → **时钟**（`boot_main.c:213`）：HSE 8MHz 经 PLL(M=4, N=144) 得 168MHz，APB1 /4 = 42MHz、APB2 /2 = 84MHz，与主固件一致。PLL 或时钟配置失败 → `Boot_Panic(1)`。
3. **`g_boot_stage = 2`：GPIO、按键、CRC**（`boot_main.c:215-219`）：PC0 指示灯与五个按键（PB12~15、PE4，上拉输入）配好。
4. **`g_boot_stage = 3`：LCD**（`boot_main.c:221`）：FSMC 与 ST7789 初始化，结果记入 `s_lcd_ok`（当前实现恒为真，见 [boot_lcd](boot_lcd.md)）。
5. **`g_boot_stage = 4`：外部 Flash**（`boot_main.c:224`）：JEDEC → 软复位 → 按容量选 3 字节或 4 字节地址模式；失败则 `flash_ok = false`。
6. **字库与屏幕基线**（`boot_main.c:229-242`）：外部字库优先、内嵌兜底；补发反显（面板默认不反显而应用默认反显，不补就是白底青字）；背光 PWM 50%；整屏清黑。**正常启动全程不出图**。
7. **`g_boot_stage = 5`：文件系统**（`boot_main.c:244-328`）：`Boot_Fs_MountEx()` 给出三档结果。**只有 `BOOT_FS_RESULT_NO_FILESYSTEM`（真空白卷）才现场格式化**，格式化前先 `Ui_Show()` 把自检表亮出来；`BOOT_FS_RESULT_IO_ERROR`（接触不良、读错、超时）**绝不格式化**，进错误页等人按住任意键 3 秒。编译开关 `BOOT_FORCE_FORMAT=1` 时无条件格式化（一次性工具固件）。
8. **出厂文件**（`boot_main.c:331-340`）：`Boot_Storage_Provision()` 补四个目录、补字库（大小不符即重写）、**仅在缺失时**创建 `uparam.bin`。
9. **按用户参数修正屏幕**（`boot_main.c:342-361`）：反色跟随 `Screen_ShowFlip`（为 0 开反显）；方向跟随 `Screen_Rotate180` 与 `Screen_FlipHorizontal`；若之前已出过图，按新设置重画。
10. **静默自检**（`boot_main.c:363-370`）：`Boot_SelfTest_Run(fs_ok, did_format, prov)` 六项，只记录不额外画屏。
11. **工具固件的终点**（`boot_main.c:372-380`，仅 `BOOT_FORCE_FORMAT`）：画自检表与提示后 `Stay_Forever()`，方便上位机传字库与固件。
12. **上电按住任意键 → 维护模式**（`boot_main.c:382-397`）：30ms 去抖后二次确认，直接 `Stay_Forever()`，**跳过 OTA 与应用**。这是应用起不来时唯一的自救入口。
13. **`g_boot_stage = 6`：OTA 决策**（`boot_main.c:399-405`）：`Boot_Ota_Boot()`，见下方分支表。
14. **重新判定应用**（`boot_main.c:407-408`）：搬运可能刚换了固件，重算 `Boot_App_Valid()` 并更新自检第 6 项。
15. **`g_boot_stage = 7`：三条收尾分支**（`boot_main.c:410-454`）：
    - 文件系统不可用**或**应用无效 → 画自检表与提示，停在维护模式（新设备第一次上电就停在这里等刷固件）。
    - 六项自检**全部通过** → 立刻 `Boot_App_Jump()`，**不出图、不等待**，这就是"开机一闪就进系统"的原因。
    - 有项目未通过 → 画自检表并开始**8 秒倒计时**（`boot_main.c:428-450`）：每秒刷新提示，每秒内 10 次 × 100ms 检查按键，**任意时刻按任意键即停在维护模式**；走完 8 秒仍无按键则 `Boot_App_Jump()`。

### OTA 分支表（`boot_ota.c:148-236`）

| 顺序 | 条件 | 动作 |
|---|---|---|
| 1 | 存在且校验通过的 `REQ.BIN` | 先 `f_unlink` 删掉（"消费"语义），再按 op 执行：ROLLBACK 从 `PREV.BIN` 回刷；UPGRADE 从 `FW.BIN` 刷入，失败则退回 `PREV.BIN` |
| 2 | 状态为 `WAIT_BOOTOK` | 有版本号匹配的 `BOOTOK.BIN` → 转 `IDLE`、清失败计数、删签收单；否则失败计数加一，**达到 3 次**即从 `PREV.BIN` 强制回滚 |
| 3 | 应用区无效 | 先试升级包，再试 `PREV.BIN`；都不行则什么都不做，回到 main 停在维护模式 |

## 四、维护模式与恢复手段

进入方式（三条，任一即可）：

| 方式 | 触发条件 | 代码位置 |
|---|---|---|
| 上电按住任意键 | 五个按键（PB12~15、PE4）任一为低，30ms 去抖后仍按住 | `boot_main.c:326-338` |
| 8 秒倒计时内按键 | 自检存在失败项时的倒计时窗口 | `boot_main.c:361-386` |
| 自动停留 | 文件系统不可用或应用无效 | `boot_main.c:353-359` |

维护模式里能做什么（`Stay_Forever`，`boot_main.c:146-182`）：启动 USB CDC，主循环每 1ms 轮询 `Boot_Proto_Poll()`；上位机可读设备信息（`SYS_INFO`）、列文件与删文件（`FS_*`）、发起一键升级（`OTA_APPLY`，只有 bootloader 处理）；LED 每 400ms 翻转表示后台活着。**它永远不出来**，只能断电重启——这是刻意的，避免操作员正在传文件时被超时踢出去。

典型故障的恢复路径：

| 现象 | 原因 | 恢复 |
|---|---|---|
| 白屏或黑屏、不进系统 | 应用崩溃，或字库丢失 | 断电后按住任意键再上电进维护模式，看自检表，用上位机重刷固件 |
| 升级后反复进不了应用 | 新固件启动失败 | **无需人工干预**：自第 2 次上电起累计失败次数，3 次后自动回滚到 `PREV.BIN` |
| 卡在暗红屏并闪灯 | `Boot_Panic`：某阶段 HardFault，或时钟、USB 初始化失败 | 无自动恢复，只能断电；数闪灯次数判断卡在哪一阶段（`boot_it.c:27`） |
| 文件系统损坏、挂载失败 | 掉电发生在写 FAT 时 | 只有「卷里没有文件系统」才自动格式化（`boot_main.c:281-291`）；I/O 错误停在「外部 Flash 读取失败」页（`boot_main.c:292-328`），按住任意键 3 秒才强制格式化，届时会丢失 `uparam.bin` 用户校准与全部字库/图片 |
| 用户参数被写坏 | 应用写坏 `uparam.bin` | bootloader **不会**覆盖已存在的 `uparam.bin`，需手动删文件后重启重建默认值 |

## 五、与主固件的交接点

| 交接面 | bootloader 侧 | 应用侧 | 约束 |
|---|---|---|---|
| 分区边界 | `Inc/boot.h:16-19`：应用自 `0x08010000` 起、448KB | 链接脚本必须从同址起且不超过 448KB | 改动需两侧同步，见 [boot_h](boot_h.md) |
| 状态记录 | `0x0800C000` 上的 `boot_record_t` | 读它决定是否发签收 | 结构体任何字段变动都会让 CRC 失配，见 [boot_state](boot_state.md) |
| 文件：请求 | 消费后立刻删除 `REQ.BIN` | 写 `REQ.BIN` 后复位 | 8 字节，CRC 覆盖前 6 字节 |
| 文件：签收 | 读到版本匹配的 `BOOTOK.BIN` 才认定启动成功 | 启动完成后写 `BOOTOK.BIN` | 44 字节，CRC 覆盖前 40 字节 |
| 文件：参数 | 只在缺失时创建 `uparam.bin` | 62 个参数的权威读写方 | 248 字节布局，见 [boot_param_default](boot_param_default.md) |
| 文件：字库 | 写 `0:/font/bootloader/boot.bin` | 使用同一份字库 | 大小不符会被 bootloader 重写 |
| 协议 | 特性位 `0x001D`（含 bit4 维护模式） | 特性位 `0x000F` | 帧格式共用 `SerialCoreTask.h`，见 [boot_proto](boot_proto.md) |
| 跳转 | 清 NVIC、置 `VTOR` 后跳转，不恢复中断 | 自己的 `SystemInit` 重配时钟并重建向量表 | 见 [boot_app](boot_app.md) |

## 六、模块地图

| 层次 | 模块 | 说明 |
|---|---|---|
| 流程 | [boot_main](boot_main.md) · [boot_ota](boot_ota.md) | 上电顺序与版本裁决 |
| 数据 | [boot_state](boot_state.md) · [boot_img](boot_img.md) · [boot_storage](boot_storage.md) · [boot_crc](boot_crc.md) | 状态、包解析、出厂文件、校验 |
| 存储 | [boot_flash](boot_flash.md) · [boot_fs](boot_fs.md) | SPI Flash 原语与 FATFS 挂载 |
| 外设 | [boot_lcd](boot_lcd.md) · [boot_font](boot_font.md) · [boot_ui](boot_ui.md) · [boot_i2c](boot_i2c.md) · [boot_usb](boot_usb.md) | 显示与通信 |
| 支撑 | [boot_app](boot_app.md) · [boot_selftest](boot_selftest.md) · [boot_it](boot_it.md) · [boot_h](boot_h.md) · [boot_param_default](boot_param_default.md) | 跳转、自检、异常、全局定义 |

## 七、内存与体积的现状

- **bss 39388 字节**几乎全是静态缓冲：16KB 字库缓冲 `s_buf`、约 4KB 的 FATFS 工作区 `s_fs`、2KB 字模画布 `s_pix`、1KB USB 接收环 `s_rx`；CRC 表 1KB 在 rodata。
- **text 43564 + data 468** 对上 48KB 上限只剩约 5.5KB。任何新增功能都要先算这笔账；`Inc/boot.h:196` 附近的注释（"GPIO 直写，省掉 HAL_GPIO_Init 的约 430 字节"）就是为此做的取舍。
- 分配 RAM 或加功能之前，先读 [_constraints_bootloader](../_constraints_bootloader.md)。
