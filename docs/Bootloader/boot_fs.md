# boot_fs（boot_fs.c）

> 组件文档 | 代码行数：189 | 最后核对：`bd51f29`

## 一、总作用

它把外部 SPI Flash 包装成 FATFS 可用的块设备，并在此之上提供三个高层动作：**格式化**（`Boot_Fs_Format`）、**挂载校验**（`Boot_Fs_Mount`）与**三档挂载结果**（`Boot_Fs_MountEx`，P0-08 起）。bootloader 与主固件共用同一份 FATFS 源码，但块设备驱动各自实现；这里的版本是最小实现：无 DMA、无 RTOS 互斥、"写即擦"。
它是 [boot_storage](boot_storage.md)（出厂文件）、[boot_ota](boot_ota.md)（FW/PREV/REQ/BOOTOK）、[boot_img](boot_img.md)（读升级包）、[boot_font](boot_font.md)（读字库）共同的底座。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Boot_Fs_Format` | 函数 | `Inc/boot.h:163` | 卸载卷 → 调 FATFS 的 `f_mkfs` → 重新挂载；返回是否成功 |
| `Boot_Fs_MountEx` | 函数 | `Inc/boot.h:161` | `f_mount` 后 `f_opendir` 双重确认；把失败分成 `OK` / `NO_FILESYSTEM` / `IO_ERROR` 三档 |
| `boot_fs_result_e` | 枚举 | `Inc/boot.h:153` | 三档挂载结果，定义在 `boot.h` 里所以不必引入 `ff.h` |
| `Boot_Fs_Mount` | 函数 | `Inc/boot.h:162` | `Boot_Fs_MountEx() == BOOT_FS_RESULT_OK` 的薄包装，供不关心失败原因的调用方 |
| `disk_status` / `disk_initialize` / `disk_read` / `disk_write` / `disk_ioctl` | diskio 回调 | `ff.h` 要求 | FATFS 的块设备接口，上层不要直接调 |
| `ff_mutex_create` 等四个 | 回调 | `ffconf.h` 的 `FF_FS_REENTRANT=1` | 裸机空实现，恒返回 1（成功） |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `DSTATUS disk_status(BYTE pdrv)` | `boot_fs.c:18` | 只认 `pdrv == 0`，其余返回 `STA_NOINIT`；已初始化返回 0 |
| `DSTATUS disk_initialize(BYTE pdrv)` | `boot_fs.c:24` | 直接调 `Boot_Flash_Init()`，失败返回 `STA_NOINIT`。**每次挂载都会重跑一次 Flash 初始化**（含软复位与地址模式重选） |
| `DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)` | `boot_fs.c:39` | `Boot_Flash_Read(sector * BOOT_SECTOR_SIZE, buff, count * BOOT_SECTOR_SIZE)`，整块一次读完 |
| `DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)` | `boot_fs.c:52` | 逐扇区迭代：先 `Boot_Flash_EraseSector`，再 `Boot_Flash_Write`；任一步失败返回 `RES_ERROR` |
| `DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)` | `boot_fs.c:76` | 支持 `CTRL_SYNC`（空操作）、`GET_SECTOR_COUNT`（容量 / 4096）、`GET_SECTOR_SIZE`（4096）、`GET_BLOCK_SIZE`（1）；其余返回 `RES_PARERR` |
| `int ff_mutex_create/delete/take/give(BYTE vol)` | `boot_fs.c:109/115/120/126` | 全部恒返回 1；单线程裸机下 FATFS 的重入保护不需要真实信号量 |
| `bool Boot_Fs_Format(void)` | `boot_fs.c:137` | 先 `f_mount(NULL)` 卸载 → 组 `MKFS_PARM`（`fmt=FM_FAT`、两份 FAT、`n_root=512`、簇大小与对齐都交给 FATFS 自动选）→ `f_mkfs` → 调 `Boot_Fs_Mount` |
| `boot_fs_result_e Boot_Fs_MountEx(void)` | `boot_fs.c:165` | `f_mount(&s_fs, "0:", 1)` 后用 `f_opendir("0:/")` 再确认根目录能打开（成功则关目录返回 `OK`）；任一失败先 `f_mount(NULL, "0:", 0)` 卸卷，再按 `FRESULT` 分类：**只有 `FR_NO_FILESYSTEM` 返回 `BOOT_FS_RESULT_NO_FILESYSTEM`，其余一律 `BOOT_FS_RESULT_IO_ERROR`** |
| `bool Boot_Fs_Mount(void)` | `boot_fs.c:186` | 一行包装：`Boot_Fs_MountEx() == BOOT_FS_RESULT_OK` |

关于 `FM_FAT`：`f_mkfs` 在该选项下只在 FAT12/FAT16 中挑，32MB 卷按上述参数会得到 FAT16；16MB 及更小的卷可能落到 FAT12。上层用长文件名路径访问，不受 FAT 类型影响。

## 四、依赖关系

- 依赖：FATFS 源码（`ff.c`、`ff.h`、`diskio.h`、`ffconf.h`）、[boot_flash](boot_flash.md) 的四个原语、`Inc/boot.h` 的 `BOOT_SECTOR_SIZE` 与文件/目录路径宏
- 被依赖：[boot_storage](boot_storage.md)、[boot_ota](boot_ota.md)、[boot_img](boot_img.md)、[boot_font](boot_font.md)、[boot_selftest](boot_selftest.md)（第 3、4 项）、[boot_main](boot_main.md)（挂载/格式化分支）

## 五、约束与陷阱

- **`disk_write` 是"擦 + 写"，不能当"读改写"用**（`boot_fs.c:52-74`）：它每次都先把整个 4KB 扇区擦成 0xFF 再整块写，因此**对同一扇区写两次、第二次只覆盖后半部分，会把前半部分抹掉**。之所以安全，是因为 `ffconf.h` 里 `FF_FS_TINY=1`：FATFS 在该模式下的强制回写整扇区。**若把 `FF_FS_TINY` 改成 0，必须同步把 `disk_write` 改成读-改-写**，否则文件系统会被静默破坏。
- **每次 `f_mount` 都会重新初始化 Flash**（`boot_fs.c:24`）：`disk_initialize` 直接调 `Boot_Flash_Init`，内含软复位与地址模式重选。频繁卸载/挂载会重复这几毫秒；这是有意为之（每次挂载都是干净状态），不要优化成"只初始化一次"。
- **`BOOT_SECTOR_SIZE` 必须等于 FF_MIN_SS 与 FF_MAX_SS**：当前都是 4096。`disk_ioctl` 的 `GET_SECTOR_SIZE` 也硬编码返 4096，三处不一致会让 FATFS 按错误扇区大小算偏移，表现为整个卷全是乱码。
- **格式化会抹掉一切**（含 `uparam.bin` 用户校准、21 个应用字库、29 张图片与 `0:/ota` 下的记录文件）。因此 P0-08 起把「能不能格式化」收窄成一条硬规则：
  **只有 `Boot_Fs_MountEx()` 返回 `BOOT_FS_RESULT_NO_FILESYSTEM` 才允许自动格式化**（新片 / 整片擦除过的真空白卷）；`IO_ERROR`（`FR_DISK_ERR`、`FR_NOT_READY`、`FR_TIMEOUT` 等）一律不格式化，进错误页等人按住按键 3 秒才手动放行。以前「挂载失败就格式化」的写法在 SPI 接触不良时会静默清空整卷，别改回去。
- **`Boot_Fs_MountEx` 失败时必须先卸卷**（`boot_fs.c:182`）：不卸卷，FATFS 里留着半挂载的卷对象，后面重试 `f_mount` 会返回 `FR_OK` 但卷其实是坏的。
- **`ff_mutex_*` 恒成功，但并非线程安全**：bootloader 是纯裸机单线程所以成立；若将来在中断回调里操作 FATFS（例如 USB 回调里读写文件），这套空实现会直接失效。
- **`disk_write` 没有对齐检查**：传入非 4096 对齐的 `sector` 或长度不是扇区整数倍都不报错，只会写到错的地方。正确性依赖 FATFS 传参，别绕过 FATFS 直接调。
- **返回 `RES_ERROR` 后 FATFS 内部状态可能不一致**：写一半掉电或擦除超时后，文件系统结构可能已部分更新；恢复手段只有重新格式化，见 [_OVERVIEW](_OVERVIEW.md)。

## 六、待确认

- 32MB 卷实际被格式化成 FAT16 还是 FAT12，需在样机上用 PC 读一次确认。
- `Boot_Fs_Format` 未设置卷标，若上位机靠卷标识别设备需要补。
- `disk_ioctl` 未实现 `GET_BLOCK_SIZE` 之外的扩展命令；换更大容量 Flash 或改 exFAT 时要复查。
