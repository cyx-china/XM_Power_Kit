# Bootloader 硬约束汇总

> 覆盖组件：Bootloader/ 全部 17 个 .c + Inc/boot.h + Inc/boot_param_default.h | 最后核对：`bd51f29`
>
> 每条都是"改错了会出故障"的约束，不是风格建议。行号指向约束的**出处**（定义处或判定处）。

## 一、体积与内存

- [ ] **48KB 只剩 5.5KB**：实测 text 43564 + data 468 对上 48KB 上限，余量约 5.5KB；新功能必须先算账，否则链接直接失败 —— `Inc/boot.h:16`
- [ ] **bss 39388 字节几乎全是静态缓冲**：16KB 字库 `s_buf`、FATFS 工作区 `s_fs`、2KB 字模画布 `s_pix`、1KB USB 环 `s_rx`；再加缓冲会挤压 128KB SRAM —— `boot_font.c:23`
- [ ] **字库缓冲上限 16KB**：文件超过 `FONT_BUF_MAX` 会读失败并静默回落内嵌字库，文案加生僻字后要复查 —— `boot_font.c:23`
- [ ] **GPIO 直写是为省空间而做的**：注释明写"绕开 HAL_GPIO_Init 省约 430 字节"，不要为了"规范"换回 HAL —— `Inc/boot.h:196`

## 二、分区与地址

- [ ] **应用必须从 0x08010000 起且不超过 448KB**：bootloader 按这两个常量判定应用是否可跳转，应用链接脚本必须与之一致 —— `Inc/boot.h:18`、`Inc/boot.h:19`
- [ ] **OTA 状态固定在 0x0800C000 的 sector3**：擦写它绝不能越界到应用区（应用起点是 0x08010000） —— `Inc/boot.h:17`
- [ ] **头文件分区注释与代码不符**：注释写"sector0/1/2 起"和"sector2~7 共 480KB"，实际是状态放 sector3、应用放 sector4~7；以代码常量为准，别照着注释改 —— `Inc/boot.h:16-19`
- [ ] **应用向量表合法性判据写死区间**：SP 必须在 `0x20000000..0x20020000`，PC 必须在 `BOOT_APP_ADDR+0x100` 到应用末尾之间且 bit0 为 1；换芯片或改栈位置必须同步改 —— `boot_app.c:22`、`Inc/boot.h:30-31`

## 三、跳转与中断

- [ ] **跳转前必须清 SysTick、清 NVIC 的 ICER/ICPR、置 VTOR**：漏掉任一项，应用还没跑 `HAL_Init` 就会被 bootloader 遗留的中断打断 —— `boot_app.c:47`
- [ ] **`VTOR` 必须在 `__set_MSP` 之前设置**：顺序颠倒时两条指令之间来的异常会按旧向量表取地址 —— `boot_app.c:70`
- [ ] **跳转后不重新开中断**：应用必须自己在 `SystemInit` 之后使能中断；若应用早期依赖 `HAL_Delay` 等 tick 而中断未开，会死等 —— `boot_app.c:60`
- [ ] **`Boot_App_Valid` 只查向量表不查 CRC**：残留的半截镜像也可能"看着合法"；完整性靠 OTA 状态机与包 CRC，不靠这里 —— `boot_app.c:22`

## 四、外部 Flash 与文件系统

- [ ] **上电必须先给 SPI Flash 发软复位**：应用可能已把芯片切到 4 字节地址模式，不复位会读到垃圾 —— `boot_flash.c:167`
- [ ] **`Boot_Flash_Write` 不擦除**：往未擦区域写只把 1 变 0 且返回成功；写文件必须走先擦后写的 `disk_write` —— `boot_flash.c:223`
- [ ] **`disk_write` 是"整扇区擦后整扇区写"**：成立的前提是 `FF_FS_TINY=1`（FATFS 总是整扇区回写）；改成 0 必须同时改成读-改-写，否则文件系统被静默破坏 —— `boot_fs.c:52`、`FATFS/ffconf.h:50`
- [ ] **扇区大小三处必须一致**：`BOOT_SECTOR_SIZE`、`FF_MIN_SS`、`FF_MAX_SS` 都是 4096；任一不一致会让卷内容整体错位 —— `boot_fs.c:12`、`FATFS/ffconf.h:41`
- [ ] **`Boot_Flash_Read` 无超时**：引脚复用配错（PB3/4/5 的 AF5）会卡在等 RXNE 的轮询里，且 bootloader 没有看门狗兜底 —— `boot_flash.c:194`
- [ ] **`wait_ready` 依赖 `HAL_GetTick`**：任何 Flash 操作都不能早于 `HAL_Init` —— `boot_flash.c:89`

## 五、用户数据保护

- [ ] **`uparam.bin` 存在即绝不覆盖**：里面有 62 个参数的整机标定值；bootloader 只在文件缺失时才用默认值创建 —— `boot_storage.c:69`
- [ ] **字库只在缺失或大小不符时重写**：它是只读资源可以覆盖，但判定条件是"大小"而非内容，换字体而总字数不变时不会生效 —— `boot_storage.c:60`
- [ ] **格式化会抹掉全部文件**：包括 `uparam.bin`、21 个应用字库、29 张图片与 `0:/ota` 下的记录 —— `boot_main.c:281`、`Inc/boot.h:27`
- [ ] **自动格式化只能由 `Boot_Fs_MountEx() == BOOT_FS_RESULT_NO_FILESYSTEM` 触发**：`FR_DISK_ERR`/`FR_NOT_READY`/`FR_TIMEOUT` 一律进错误页，等人按住按键 3 秒；只判 `!fs_ok` 就格式化会在 SPI 抖动时清空整卷（HOTFIX-01 事故） —— `boot_main.c:281-328`、`boot_fs.c:165-188`
- [ ] **`Boot_Fs_MountEx` 失败必须先 `f_mount(NULL, "0:", 0)` 卸卷**再返回：半挂载的卷对象会让下一次 `f_mount` 假成功 —— `boot_fs.c:182`
- [ ] **参数文件必须是 248 字节、62 个参数**：与 `UserParamType_t` 逐字段对齐；结构体加字段会让 bootloader 读到的屏参错位 —— `Inc/boot_param_default.h:19`

## 六、显示与字库

- [ ] **改任何中文文案都必须重跑字库生成脚本并重新编译**：字库字符集由脚本扫描 .c 源码生成，漏跑则新字显示空白 —— `boot_ui.c:48`
- [ ] **FSMC 时序与主固件 `MX_FSMC_Init` 必须逐位一致**：应用跳转后不重置 FSMC，两侧不同会出现应用界面雪花 —— `boot_lcd.c:89`
- [ ] **面板硬复位后必须补发反显设置**：面板默认不反显而应用默认反显，漏发会得到白底青字 —— `boot_main.c:235`、`boot_lcd.c:260`
- [ ] **`Boot_Ui_Status` / `Boot_Ui_Error` 之前必须先调用 `Boot_Ui_Screen`**：状态行与错误行的行号由它按页面模式设定 —— `boot_ui.c:190`
- [ ] **`Boot_Lcd_Init` 恒返回 true**：不能拿它判断屏是否真的在，`g_boot_lcd_ready` 也只代表"跑完了流程" —— `boot_lcd.c:273`

## 七、USB 与协议

- [ ] **接收环形缓冲与驱动缓冲必须是两个数组**：合并会让小于 64 字节的帧被下一个包覆盖，表现为大文件传输卡住 —— `boot_usb.c:24`
- [ ] **OTG 中断向量必须由 boot_usb.c 提供**：bootloader 不含 `stm32f4xx_it.c`，删掉后链接不报错但 USB 永不工作 —— `boot_usb.c:131`
- [ ] **擦 Flash 期间也要持续轮询协议**：USB 接收缓冲只有 1024 字节，主循环久不取数据会静默丢字节 —— `boot_usb.c:17`、`boot_main.c:146`
- [ ] **`OTA_APPLY` 只在 bootloader 处理**：特性位 `0x001D` 与主固件的 `0x000F` 不同，上位机靠它区分当前在哪个固件里 —— `boot_proto.c:154`

## 八、按键与维护模式

- [ ] **按键必须走 `Boot_Gpio_Input`（上拉输入）**：`Boot_Gpio_Setup` 的默认分支配的是推挽输出，直接读会恒为"按下" —— `boot_selftest.c:183`、`boot_main.c:73`
- [ ] **上电按住任意键必须能进维护模式**：这是应用起不来时唯一的自救入口，五键中任一为低即触发 —— `boot_main.c:326`、`boot_selftest.c:193`
- [ ] **8 秒倒计时内按键同样必须能停住**：窗口内每 100ms 检查一次 —— `boot_main.c:361`
- [ ] **维护模式永不自动退出**：只能断电重启，避免传文件时被超时踢出 —— `boot_main.c:146`

## 九、OTA 状态机

- [ ] **`REQ.BIN` 读完立刻删除**：靠"消费"而非令牌比对判断是否处理过，否则令牌不一致时请求会被静默忽略 —— `boot_ota.c:166`
- [ ] **失败计数达 3 次强制回滚**：`ROLLBACK_FAIL_LIMIT` 决定了坏固件最多让设备重启 3 次就必须换回 `PREV.BIN` —— `boot_ota.c:11`、`boot_ota.c:212`
- [ ] **只有版本号匹配的 `BOOTOK.BIN` 才清零失败计数**：版本不匹配视为"新固件没起来" —— `boot_ota.c:197`
- [ ] **状态记录带 CRC，覆盖 60 字节**：结构体改字段必须同步改覆盖长度（`offsetof(boot_record_t, crc)`），否则老记录一律判为无效 —— `boot_state.c:41`、`Inc/boot.h:81`
- [ ] **状态区是 256 槽追加日志，只有槽满才擦扇区**（P0-11）：每次保存写下一个空白槽、`serial` 强制递增；改回「每次擦整扇区」会让掉电丢状态的概率大幅上升 —— `Inc/boot.h:66-67`、`boot_state.c:148`
- [ ] **记录布局 64 字节，应用侧 `ota_record_t` 必须同序**：`boot_record_t` 加字段（P0-12 的 `app_crc/app_size`）后应用不跟改，状态扫描会取到错位数据 —— `Inc/boot.h:69-80`、`OtaService.c:33-45`
- [ ] **应用镜像 CRC 只在 `program` 搬运成功后写入**（P0-12）：`Boot_App_Valid` 用它挡坏镜像；**用 ST-Link 直接烧应用不会更新它**，烧完必须 `flash erase_address 0x0800C000 0x4000` 擦状态区，否则新镜像被判无效、应用起不来 —— `Bootloader/boot_app.c:22`、`boot_ota.c:94`
- [ ] **`Boot_Crc32_Update` 首次必须传 0**：内部先取反，`Legacy` 变体是为兼容早期错误初值而保留的，不能删 —— `boot_crc.c:27`、`boot_crc.c:50`

## 十、异常处理

- [ ] **`panic_wait` 不能用 `HAL_Delay`**：异常可能发生在时基建立之前，会死等 —— `boot_it.c:14`
- [ ] **写屏前必须判 `g_boot_lcd_ready`**：FSMC 被踩时再写屏会二次 Fault —— `boot_it.c:27`
- [ ] **闪灯次数等于 `g_boot_stage + 1`（最多 8 次）**：阶段号是现场排障的唯一线索，不要随意重排阶段 —— `boot_it.c:27`、`boot_main.c:26`
- [ ] **Panic 不返回、不复位**：设备会停在暗红屏状态直到断电，这是"保留现场"的刻意设计 —— `boot_it.c:27`
