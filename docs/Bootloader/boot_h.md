# boot.h（Inc/boot.h）

> 目录型文档 | 代码行数：317 | 最后核对：`bd51f29`

## 一、总作用

它是 Bootloader 所有模块共用的唯一头文件，承担三件事：**定义内部 Flash 分区与外部 Flash 文件路径**、**定义 OTA 状态记录 / 升级包头 / 请求 / 确认标记四套跨固件二进制结构**、**声明全部模块 API 与全局变量**。
它与主固件之间没有链接级耦合，只靠这里的**地址常量**与**结构布局**对齐——所以本文件的任何改动都是"跨固件协议变更"。
字段布局必须与主固件的 `UserCode/Task/APP/SerialCoreTask/OtaService.h` / `OtaService.c` 逐字节一致（见 [OtaService](../UserCode/Task/OtaService.md)）。

## 二、对外接口 / 目录

### 2.1 内部 Flash 分区（`Inc/boot.h:16-19`）

| 宏 | 值 | 行号 | 说明 |
|---|---|---|---|
| `BOOT_SIZE` | `(48U * 1024U)` | `16` | bootloader 自身：STM32F407**VE** sector 0~2（16+16+16KB）。**链接脚本 `Boot.ld:17` 的 `FLASH LENGTH = 48K` 必须与之一致** |
| `BOOT_STATE_ADDR` | `0x0800C000U` | `17` | OTA 状态记录，**sector 3（16KB）** |
| `BOOT_APP_ADDR` | `0x08010000U` | `18` | 应用起始，sector 4 |
| `BOOT_APP_SIZE` | `(448U * 1024U)` | `19` | 应用区 sector 4~7（128+128+128+64=448KB）。**注释写"sector2~7 共 480KB"是错的**，实际 sector 2 归 bootloader |

实测应用镜像 448KB = 458752 B = 0x70000，即 `0x08010000 + 0x70000 = 0x08080000`，正好吃满 sector 4~7。

### 2.2 其它地址与板级常量（`Inc/boot.h:26-42`）

| 宏 | 值 | 行号 | 说明 |
|---|---|---|---|
| `BOOT_FORCE_FORMAT` | 默认 `0` | `26-28` | 一次性工具固件开关，见 [boot_main](boot_main.md) |
| `BOOT_RAM_START` / `BOOT_RAM_END` | `0x20000000` / `0x20020000` | `30-31` | 128KB SRAM（无 CCM 计入）；`Boot_App_Valid` 用它校验应用的初始 SP |
| `BOOT_LED_PORT` / `BOOT_LED_PIN` | `GPIOC` / `GPIO_PIN_0` | `34-35` | 板载 LED，与应用同一颗 PC0 |
| `BOOT_DIR_OTA` | `"0:/ota"` | `38` | 外部 Flash 的 OTA 目录 |
| `BOOT_FILE_FW` | `"0:/ota/FW.BIN"` | `39` | 待安装新固件包（80 字节头 + 镜像） |
| `BOOT_FILE_PREV` | `"0:/ota/PREV.BIN"` | `40` | 升级前快照，回滚源；**bootloader 从不删除它** |
| `BOOT_FILE_BOOTOK` | `"0:/ota/BOOTOK.BIN"` | `41` | 应用启动成功标记，bootloader 确认后删除 |
| `BOOT_FILE_REQ` | `"0:/ota/REQ.BIN"` | `42` | 应用写、bootloader **读到即删** |

### 2.3 跨固件二进制结构

| 符号 | 类型 | 行号 | 说明 |
|---|---|---|---|
| `BOOT_REC_MAGIC` | `0x374B4D58U`（'XMK7'） | `45` | 状态记录魔数，主固件 `OtaService.c:29` 同值 |
| `boot_state_e` | 枚举 | `47-51` | `BOOT_ST_IDLE=0`（稳定，可直接启动）、`BOOT_ST_WAIT_BOOTOK=1`（刚升级，等确认）。**数字与主固件 `OTA_ST_WAIT_BOOTOK=1` 对齐** |
| `boot_record_t` | 结构体 **64 字节** | `69-80` | `magic`/`serial`/`state`/`fail_count`/`version[32]`/`token`/`app_crc`/`app_size`/`crc`。CRC 覆盖 `offsetof(crc)` 之前的 60 字节。主固件同名镜像 `ota_record_t`（`OtaService.c:33-45`）字段顺序完全一致；`BOOT_STATE_SLOT_BYTES=64`、`BOOT_STATE_SLOT_COUNT=256`（P0-11 追加日志）、`app_crc/app_size` 供 `Boot_App_Valid` 校验镜像（P0-12） |
| `BOOT_PKG_MAGIC` | `"XMK7OTA1"` | `65` | 升级包魔数 |
| `BOOT_PKG_HEAD_SIZE` | `80U` | `66` | 包头长度；结构体自然对齐正好 80 字节，**无填充** |
| `boot_pkg_head_t` | 结构体 80 字节 | `68-78` | `magic[8]`/`version[32]`/`image_size`/`image_crc`/`head_crc`/`load_addr`/`build_time[8]`/`board[16]`；`head_crc` 只覆盖前 48 字节。主固件 `ota_head_t`（`OtaService.h:44-53`）逐字段一致 |
| `BOOT_PKG_BOARD` | `"XM_Power_Kit_V7"` | `80` | 机型串，长度 15 + '\0'，正好塞进 `board[16]` |
| `BOOT_OP_UPGRADE` / `BOOT_OP_ROLLBACK` | `1U` / `2U` | `83-84` | 请求操作码，主固件 `OTA_OP_*` 同值 |
| `boot_req_t` | 结构体 8 字节 | `86-91` | `token`/`op`/`crc`（CRC32 低 16 位，覆盖前 6 字节）。**注意 `boot.h:90` 注释写"CRC32 低 16 位"，而主固件的 `crc_update` 算法与 `Boot_Crc32` 完全相同，所以两边结算一致** |
| `BOOT_BOOTOK_MAGIC` | `0x314B4F42U`（'BOK1'） | `94` | 启动确认标记魔数 |
| `boot_bootok_t` | 结构体 44 字节 | `96-102` | `magic`/`version[32]`/`token`/`crc`（覆盖前 40 字节） |
| `BOOT_PKG_OK` … `BOOT_PKG_E_EMPTY` | 宏 0~5 | `105-110` | 包头/镜像校验失败原因码：`OPEN`/`HEAD`/`CRC`/`READ`/`EMPTY`。**会原样回给上位机**（`boot_proto.c:98`），改数值即改协议 |
| `boot_pkg_info_t` | 结构体 | `112-122` | `Boot_Pkg_Load` 的输出：`file_size`/`data_offset`/`image_size`/`want_crc`/`got_crc`/`has_head`/`reason`/`version[32]` |
| `boot_progress_t` | 函数指针 | `125` | `(stage, percent)`：0=擦除、1=写入、2=回读校验 |

### 2.4 出厂文件与参数（`Inc/boot.h:147-164`）

| 宏 | 值 | 行号 | 说明 |
|---|---|---|---|
| `BOOT_DIR_FONT` / `BOOT_DIR_FONT_BOOT` / `BOOT_DIR_IMAGES` | `0:/font` / `0:/font/bootloader` / `0:/images` | `147-149` | 出厂初始化时创建的目录 |
| `BOOT_FILE_FONT` | `"0:/font/bootloader/boot.bin"` | `150` | bootloader 用的 BFNT 点阵字库 |
| `BOOT_FILE_PARAM` | `"0:/uparam.bin"` | `151` | 62 参数 × 4 字节 = 248 字节 |
| `BOOT_PROV_DIRS` / `_FONT` / `_PARAM` | `0x01` / `0x02` / `0x04` | `153-155` | `Boot_Storage_Provision()` 的"本次做了什么"位图 |
| `BOOT_PARAM_SCREEN_BRIGHT` | `49U` | `160` | 亮度参数下标（**bootloader 当前未读取**） |
| `BOOT_PARAM_SCREEN_FLIP` | `51U` | `161` | `0`=开反色（发 0x21）、`1`=关反色 |
| `BOOT_PARAM_SCREEN_ROTATE` | `57U` | `162` | 180° 旋转 |
| `BOOT_PARAM_SCREEN_MIRROR` | `59U` | `163` | 左右镜像 |

### 2.5 自检项（`Inc/boot.h:271-300`）

| 符号 | 值 | 行号 | 说明 |
|---|---|---|---|
| `BOOT_ITEM_CLOCK`…`BOOT_ITEM_APP` / `BOOT_ITEM_NUM` | `0..5` / `6` | `272-278` | 自检项下标，**与 `g_boot_items[]` 初始化顺序强耦合**（`boot_selftest.c:11-19`） |
| `boot_item_state_e` | 枚举 | `280-285` | `PENDING=0`/`OK=1`/`FAIL=2`，同时决定 [boot_ui](boot_ui.md) 那一行的文字颜色 |
| `boot_item_t` | 结构体 | `287-292` | `label`（常量指针）/`value[20]`/`state` |
| `g_boot_items` | 全局数组 `[BOOT_ITEM_NUM]` | `294` | 6 项自检结果，`Boot_SelfTest_Paint()` 一次性画完 |

### 2.6 模块 API 索引

| 头文件区段 | 行号 | 模块文档 |
|---|---|---|
| 升级包解析 / 搬运 / 开机决策 | `149-151` | [boot_img](boot_img.md)、[boot_ota](boot_ota.md) |
| SPI Flash | `136-140` | [boot_flash](boot_flash.md) |
| FATFS 挂载 / 格式化 | `174-175` | [boot_fs](boot_fs.md) |
| 出厂初始化 / 读参数 | `157`、`164` | [boot_storage](boot_storage.md) |
| CRC32 | `199-202` | [boot_crc](boot_crc.md) |
| 状态记录 | `83`、`205-206` | [boot_state](boot_state.md) |
| 应用校验 / 跳转 | `209-210` | [boot_app](boot_app.md) |
| LED / GPIO 直写 | `181`、`199-201` | [boot_main](boot_main.md) |
| 自检/故障 | `186-195` | [boot_it](boot_it.md) |
| 内部 Flash 擦扇区 | `236` | [boot_state](boot_state.md) |
| 屏幕 / 背光 | `193-195`、`207-214` | [boot_lcd](boot_lcd.md) |
| 字库 | `217-222` | [boot_font](boot_font.md) |
| 界面 / 全部文案 | `225-269` | [boot_ui](boot_ui.md) |
| 自检 / 按键 | `296-300`、`314-315` | [boot_selftest](boot_selftest.md) |
| USB / 协议 | `303-307` | [boot_usb](boot_usb.md)、[boot_proto](boot_proto.md) |
| I2C 探测 | `310-311` | [boot_i2c](boot_i2c.md) |

## 三、函数表

目录型文档，无函数定义；见 2.6 的分发表。

## 四、依赖关系

- 依赖：`<stdint.h>`、`<stdbool.h>`、`stm32f4xx_hal.h`
- 被依赖：`Bootloader/*.c` 全部；**主固件不 include 本文件**，只通过 `OtaService.h` 里的等价常量"手工同步"

## 五、约束与陷阱

- **`BOOT_APP_ADDR=0x08010000` 与 `BOOT_APP_SIZE=448KB` 在四处写死**：`Inc/boot.h:18-19`、`STM32F407xx_FLASH.ld:61`（应用链接脚本）、`OtaService.h:37-38`（主固件判包）、`Boot.ld:17`（间接决定上界）。**改分区必须同时改这四处并重烧 bootloader 与应用**。
- **`BOOT_STATE_ADDR` 所在的 sector 3 只能由 bootloader 写**（`boot_state.c:63-65`）：应用只读，因为写前必须擦掉整个 16KB 扇区。
- **`boot_record_t`（56B）/`boot_pkg_head_t`（80B）/`boot_req_t`（8B）/`boot_bootok_t`（44B）是本工程最硬的 ABI**：主固件在 `OtaService.c` 里复制了一份等价结构。**在中间插入字段、改字段类型、加 `__packed` 都会让两边错位**，而错位不会在编译期报错，表现是"升级后必回滚"或"点了升级直接进主程序"。
- **`boot.h:19` 的注释"sector2~7 共 480KB"与实际不符**：sector 2 在 `boot_flash` 语义下属于 bootloader（`BOOT_SIZE=48KB` = sector 0~2）。以宏为准，别按注释算。
- **`BOOT_PARAM_*` 下标是 `UserParamType_e` 的枚举值**，不是数组下标（`boot_storage.c` 里按 `index*4` 定位）。枚举里插入新参数会让 49/51/57/59 全部错位，见 [boot_param_default](boot_param_default.md)。
- **`boot_pkg_info_t.reason` 的数值会原样回给上位机**（`boot_proto.c:98`）：上位机按 0~5 解释失败原因，改值等于改协议。
- **`BOOT_ITEM_*` 的顺序就是屏幕上的行序**（`ITEM_Y0 + index*ITEM_DY`），调整枚举要让 `g_boot_items[]` 同步调整。

## 六、待确认

- `Inc/boot.h:19` 注释"sector2~7 共 480KB"与 `BOOT_SIZE` 的 48KB（sector 0~2）自相矛盾，实际有效应用区只有 448KB。
- `Inc/boot.h:135` 分区段的小标题写"SPI Flash（轮询方式）"，而 `boot_flash` 驱动的是**外部 W25Qxx SPI 条闪**（这里的 "SPI" 不是指片内 SPI，但容易与内部 Flash 混淆）；同一文件的 `204` 行另有内部 Flash 擦扇区 API。
- `Inc/boot.h:160` 定义了 `BOOT_PARAM_SCREEN_BRIGHT`，但全 bootloader 没有任何调用点读取它。
