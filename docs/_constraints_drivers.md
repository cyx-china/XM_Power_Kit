# Drivers 层硬约束汇总

> 约束清单 | 最后核对：2027-01-01（工作区，基线 06a2962）
> 覆盖范围：`UserCode/Drivers/` 全部组件（FLASH / TFT_LCD / INA226 / TMP102 / mcp4725 / Indev_Drivers）。
> 每条都带 文件:行号，AI 改代码前逐条核对。组件机制详见同目录下各组件文档。

## 一、总线与外设归属

| # | 约束 | 证据 |
|---|---|---|
| C1 | FLASH 独占 **SPI1（DMA2_Stream0 RX / Stream3 TX）** + PD6 片选，36MBit/s；SPI1 的 DMA 完成中断回调由 `Flash.c` 实现，其它 SPI 的完成事件不会被处理 | `Flash.h:41-43`、`Flash.c:76-93`、`XM_Power_Kit_V7.ioc:546-551` |
| C2 | LCD 独占 **FSMC Bank1 NE1**（`0x60000000`，A16=PD11 区分命令/数据）+ **DMA2_Stream6 存储器到存储器（HALFWORD/HALFWORD）** | `ST7789.h:10-12`、`Core/Src/dma.c:50-57` |
| C3 | **I2C1 上挂 3 个器件**：INA226(0x40)、TMP102(0x48)、MCP4725_OSC(0x60)，全部受 `IIC1_MutexHandle` 保护 | `InitTask.c:170`、`InitTask.c:177`、`InitTask.c:189` |
| C4 | **I2C3 上挂 2 个器件**：MCP4725_DC(0x60)、CH224A，全部受 `IIC3_MutexHandle` 保护 | `InitTask.c:185`、`CH224A.c:8` |
| C5 | INA226 与 TMP102 的周期读取必须在**同一把 IIC1 锁内**合并完成，不允许拆成两次加锁 | `SensorTask.c:67-78` |
| C6 | 编码器用 **TIM4 正交解码（TI12，PD12/PD13）**，按键 PC6 低有效；实体按键 PB12~PB15、PE4 低有效 | `Core/Src/tim.c:168-191`、`Encoder.c:60-63`、`Keys.c:12-16` |

## 二、互斥锁与信号量

| # | 约束 | 证据 |
|---|---|---|
| L1 | **FLASH 驱动自身不加锁**，所有调用必须由调用方持有 `Flash_MutexHandle`；现行唯一路径是 `diskio.c` | `Flash.c:568-579`、`diskio.c:74/82/107/115` |
| L2 | `Flash_MutexHandle` 是**非递归互斥量**，外层包了 FATFS 调用后**禁止再拿它** | `UserCode/Manager/UserDefineManage.c:187`、`Core/Src/freertos.c:288-289` |
| L3 | FLASH DMA 信号量 `FLASH_TX/RX_Cplt_SemHandle` 初值 0，只能由 `HAL_SPI_Tx/RxCpltCallback` 释放；任务上下文 Acquire，ISR 上下文改忙等 `DMA_TX/RX_Cplt_Flag` | `Flash.c:81/91/158-166/191-199`、`freertos.c:297-300` |
| L4 | `LCD_FLUSH_DMA` 内部 `osSemaphoreAcquire(LCD_DMA_Cplt_SemHandle, osWaitForever)`，**只能在任务上下文调用**，绝不能在 ISR 中调用 | `ST7789.c:84-91` |
| L5 | `lcd_draw_data` 内部等 `DrawData_Done_SemHandle` 最长 1000ms，**不能在 LcdFlushTask 自身或更高优先级任务中调用**（自等） | `lcd_draw_api.c:193-213`、`LcdFlushTask.c:104-113` |
| L6 | 所有 `lcd_draw_*` 只能在 `LcdDraw_InitPool()` 之后调用（该函数在 `osKernelStart` 之前执行） | `lcd_draw_api.c:33-46`、`Core/Src/freertos.c:332` |
| L7 | `GFX_ServiceCacheInvalidate` 只能由 LcdFlushTask 调用；其它任务只能 `GFX_RequestCacheInvalidate` 发请求 | `graphics.c:907-945`、`LcdFlushTask.c:47-51` |

## 三、RAM / Flash 预算（STM32F407VE：RAM 128K、CCM 64K、应用区 FLASH 448K）

| # | 约束 | 证据 |
|---|---|---|
| M1 | FLASH 写缓冲固定 1KB（4 页），必须同时是扇区 4KB 的约数、页 256B 的倍数（有 `#error` 保护），改大会吃掉 RAM | `Flash.c:47-56` |
| M2 | 单次刷屏缓冲 `pixel_flush_buf[1600]`（3.2KB），**单字模 `w*h` 必须 ≤1600**；32x50 已卡满 | `graphics.c:20/57/833/859` |
| M3 | 图片单行字节数 `width*2` 不得超过 3200B（宽 ≤1600），否则静默不画 | `graphics.c:666-674` |
| M4 | 字模缓存 32 项 / 8KB，按 LRU + `memmove` 紧凑淘汰 | `graphics.c:24-27/783-820` |
| M5 | 字体/图片文件句柄常驻槽 10 个，FATFS 总打开文件数 `FF_FS_LOCK=16`，留给参数文件/OTA/文件服务仅约 6 个 | `graphics.c:18`、`FATFS/ffconf.h:60` |
| M6 | 绘图命令池 16 块静态块（不再 malloc），字符串缓冲 48B / 实存 47B | `lcd_draw_api.c:17-27` |
| M7 | `GFX_DrawCommand_t` 是刻意压缩内存的结构（坐标打包成 `(x<<16)|y`、`param1/param2` 复用、`DRAW_DATA` 复用 `color` 存长度），**不要为可读性加字段** | `UserTask.h:81-92`、`lcd_draw_api.c:199-203` |
| M8 | RTOS 内存池放 CCMRAM（`0x10000000`），CCM 不能被 DMA 访问，DMA 缓冲不能放进去 | `STM32F407xx_FLASH.ld:154-161` |

## 四、语法/接口硬约定

| # | 约束 | 证据 |
|---|---|---|
| A1 | **`IndevTypeDef` 顺序即数组下标**：`KEY_MODE..KEY_PWR` 必须在 `KEY_ENCODER` 之前，新增实体键插在 `KEY_ENCODER` 前并把 `KEY_NUM` +1 | `Keys.h:4`、`Keys.h:8-15`、`Keys.c:46-49` |
| A2 | **I2C 地址约定不统一**：INA226 / MCP4725 存 7 位地址、内部左移；TMP102 存已左移的 8 位地址、不再左移 | `INA226_Driver.c:48`、`mcp4725.c:25`、`TMP102.c:7-12`、`InitTask.c:177` |
| A3 | **INA226 指针寄存器不自增**：电压与电流必须各写一次指针各读 2 字节，禁止合并成一次 6 字节读 | `INA226_Driver.c:93-123` |
| A4 | MADCTL 左右镜像只能用 **MY(0x80)**，**禁止用 MX(0x40)**（本面板 MV=1 下 MX 等价 180°） | `lcd_orientation.h:16-17/26` |
| A5 | `LCD_SET_WINDOWS` 不做坐标交换，`x1≤x2, y1≤y2` 必须由调用方保证 | `ST7789.c:216-233`、`graphics.c:162-166` |
| A6 | `LCD_FLUSH_DMA` 的长度单位是**半字（像素）**，不是字节 | `ST7789.c:84-91`、`Core/Src/dma.c:55-56` |
| A7 | `FontInfo.path` / `ImageInfo.path` 必须是编译期常量字符串（文件缓存只存指针，`strcmp` 比对） | `graphics.c:64-101` |
| A8 | 字模文件按序号严格排列，第 i 项大小 = `width*height` 字节，查找表项与文件顺序一一对应 | `graphics.c:791-810` |
| A9 | FLASH 驱动只认 Winbond 5 种 JEDEC ID（`0xEF4016/17/18/19/20`），其它一律初始化失败；3/4 字节模式由型号决定且只在 `FLASH_Init` 里使能 4B，**从不主动关闭 4B** | `Flash.c:437-501`、`Flash.h:61-62` |
| A10 | `FLASH_Write` 只在"整 4KB 扇区写入"时才允许擦除，部分覆盖需要擦除时返回 `HAL_ERROR`；依赖 `FF_MAX_SS=4096` | `Flash.c:645-648`、`FATFS/ffconf.h:42` |
| A11 | 编码器按键扫描必须 10ms 一次；`DEBOUNCE/LONG_PRESS/LONG_HOLD` 阈值单位都是扫描周期数 | `Keys.h:51-55`、`IndevDetectTask.c:70` |
| A12 | 编码器"边转边按"期间必须抑制 CLICK/LONG_PRESS/LONG_HOLD（`rotated_while_down`） | `Encoder.c:95/103/117/129` |
| A13 | `Key_Init` 强制定内部上拉（覆盖 CubeMX 的 NOPULL），禁止改回外部上拉 | `Keys.c:23-33` |
| A14 | `Mono5x7` 在原有 0..15 号字符后追加 `M/X/I/N/G/R/S/-/~`（16..24）与 `T/F/P/+/s/u/n`（25..31），共 32 项、字模文件 1120 B；改 `font_map`/`font_num` 时必须同步更新设备外部 Flash `0:/font/Mono5x7.bin`（两份生成 bin 一致），否则新字形不显示 | `font.c:682-723`、`font.c:720` |

## 五、时序与调用上下文

| # | 约束 | 证据 |
|---|---|---|
| T1 | `LCD_Init` 内部使用 `HAL_Delay`（10/5/10/120ms），必须在 `osKernelStart` 之前调用 | `ST7789.c:105-107/210`、`InitTask.c:141` |
| T2 | FLASH 超时：SPI 500ms / 扇区擦除 200ms / 整片擦除 100s / 页编程 3ms；一次整扇区写≈数十 ms，禁止在时间敏感路径同步调用 | `Flash.h:33-38`、`Flash.c:603-701` |
| T3 | `MCP4725_WriteEEPROM` 阻塞 25ms 且损耗 EEPROM，禁止高频调用；运行期只用 `MCP4725_WriteFast` | `mcp4725.c:51-73` |
| T4 | 绘图与业务解耦：业务任务只入队，真正绘制在 `LcdFlushTask`；命令池满时最多等 100ms 后丢图元 | `lcd_draw_api.c:15-19/78-80` |
| T5 | `KeyEventQueue` 深度 8、`LcdMsgQueue` 深度 48；入队均为 0 超时，满即丢 | `Core/Src/freertos.c:318/321` |
| T6 | 绘图全程只能在 LcdFlushTask 单线程执行（共享 `pixel_flush_buf`、唯一 DMA、唯一文件缓存），`InitTask` 阶段除外 | `graphics.c:15-60`、`LcdFlushTask.c:27-31` |

## 六、注释与实现不一致（以代码为准）

| # | 不一致点 | 证据 |
|---|---|---|
| D1 | 字体/图片头文件注释写路径 `0:/fonts/`，实际代码是 `0:/font/` | `font.h:6/13` vs `font.c:23`、`ui_fonts.c:55` |
| D2 | `ST7789.h:78` 注释名为 `LCD_SetCursor`，实际函数是 `LCD_SetPoint` | `ST7789.h:72-78` vs `ST7789.c:235` |
| D3 | `INA226_Driver.c:15` 宏名 `INA225_Debug_Mode`（拼写错误），置 0 时声明仍留在头文件里 | `INA226_Driver.c:15/204`、`INA226_Driver.h:48` |
| D4 | `CLICK_MAX_CYCLES` 定义但未使用；单击判定只用 `press_cnt < LONG_PRESS_CYCLES` | `Keys.h:53`、`Keys.c:119-120` |
| D5 | `lcd_draw_data` 注释称"只用 DSO"，现在 DpsGraph 也在用 | `lcd_draw_api.c:187-191` |
