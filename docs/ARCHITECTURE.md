# XM_POWER KIT 架构总览

> 交接用总览文档。版本 Rel.0016（`STM32F407VE.261219.Rel.0016`），架构基线 `bd51f29`（Rel.0015），P0 修复说明见 FIXLOG。
> 组件级细节见 [docs/UserCode/](../docs/UserCode/) 与 [docs/Bootloader/](Bootloader/_OVERVIEW.md)。

## 一、这是什么

STM32F407**VE**（Flash 512KB / SRAM 128KB + 64KB CCM）+ W25Q256/W25Q128 外部 Flash（FATFS 挂成 `0:`）
+ ST7789 320×240 屏的一体化实验电源/仪器平台。FreeRTOS 多任务，界面是自研轻量图形库（已移除 LVGL），
带 bootloader 与 OTA。功能上分六个 APP：数控电源、示波器、信号源、万用表、PD 检测、校准。

## 二、目录划分（谁该看哪份文档）

| 目录 | 作用 | 关键文档 |
|---|---|---|
| `UserCode/Task/` | 全部 FreeRTOS 任务主体 | [InitTask](UserCode/Task/InitTask.md)、[PageSelectTask](UserCode/Task/PageSelectTask.md)、[LcdFlushTask](UserCode/Task/LcdFlushTask.md) |
| `UserCode/Task/APP/` | 六个 APP 的任务与业务逻辑 | [DpsCoreTask](UserCode/Task/DpsCoreTask.md)、[DsoCoreTask](UserCode/Task/DsoCoreTask.md)、[AwgTask](UserCode/Task/AwgTask.md)、[DmmCoreTask](UserCode/Task/DmmCoreTask.md)、[PdTask](UserCode/Task/PdTask.md) |
| `UserCode/Task/APP/SerialCoreTask/` | 上位机通信：链路、协议、文件、OTA | [SerialProto](UserCode/Task/SerialProto.md)、[FileService](UserCode/Task/FileService.md)、[OtaService](UserCode/Task/OtaService.md) |
| `UserCode/Algorithm/` | 与硬件无关的算法 | [PID](UserCode/Algorithm/PID.md)、[wave_generator](UserCode/Algorithm/wave_generator.md)、[fft](UserCode/Algorithm/fft.md) |
| `UserCode/Algorithm/calibrate/` | 六个模块的标定流程 | [DPS_Calibrate](UserCode/Algorithm/DPS_Calibrate.md)、[CalCommon](UserCode/Algorithm/CalCommon.md) |
| `UserCode/Drivers/` | 片外器件驱动 + 屏幕绘图 | [Flash](UserCode/Drivers/Flash.md)、[lcd_draw_api](UserCode/Drivers/lcd_draw_api.md)、[graphics](UserCode/Drivers/graphics.md) |
| `UserCode/Gui/` | 自研 GUI 框架与页面 | [gui](UserCode/Gui/gui.md)、[gui_core](UserCode/Gui/gui_core.md) |
| `UserCode/Manager/` | 参数持久化、通道切换 | [UserDefineManage](UserCode/Manager/UserDefineManage.md)、[SwitchManager](UserCode/Manager/SwitchManager.md) |
| `UserCode/Utils/` | 定点格式化、FATFS 序列互斥等工具 | [format](UserCode/Utils/format.md)、[fs_guard](UserCode/Utils/fs_guard.md) |
| `UserCode/os_handles.h` | 全局 RTOS 句柄声明 | [os_handles](UserCode/os_handles.md) |
| `Bootloader/` | 0x08000000 处的裸机启动层 | [Bootloader 总览](Bootloader/_OVERVIEW.md) |
| `Core/`、`Drivers/STM32F4xx_HAL_Driver`、`Middlewares/`、`FATFS/`、`USB_DEVICE/` | CubeMX 生成 / 第三方，**不写文档** | —— |

CubeMX 生成的 `Core/Src/*.c` 会被 `XM_Power_Kit_V7.ioc` 重新生成覆盖，**用户代码只能写在 `USER CODE BEGIN/END` 之间**；
`UserCode/` 下的所有内容都受 `CMakeLists.txt` 的 `file(GLOB_RECURSE)` 自动收集，新增子目录无需改 CMake，但要重跑一次 `cmake -S . -B ...`。

## 三、上电与启动流程

1. **Bootloader**（`0x08000000`）上电：读 JEDEC 容量 → 挂载/格式化外部 Flash → 建目录 → 缺文件时生成 `uparam.bin` → 跑 6 项自检
   → 检查 `0:/ota` 下的 `FW.BIN`/`PREV.BIN`/`REQ.BIN`/`BOOTOK.BIN` 状态机 → 跳转应用。详见 [Bootloader 总览](Bootloader/_OVERVIEW.md)。
   上电时**按住任意键**停在维护模式（只走 USB CDC），8 秒倒计时后仍会尝试进入。
2. **应用**（`0x08010000`）：`main.c` 第一句 `SCB->VTOR = 0x08010000U`（必须在 `HAL_Init()` 前）→ HAL/时钟/外设 →
   `MX_FREERTOS_Init()` 在 `osKernelStart()` 前创建全部 14 个任务（第 15 个 wdtMonitor 在 InitTask 末尾由 Wdt_Init() 建，P0-05） → `InitTask` 分级初始化（P0-07）：
   LCD/按键/编码器 → **致命**的 Flash+FATFS（失败每 2 s 重试，错误页按住任意键 1.5 s 复位回 bootloader 维护模式）→ **可降级的** INA226/TMP102/MCP4725×2/参数（只置 `Init_WarnFlags` 位，主界面黄色 `!`）→ `Ota_BootConfirm()` → `Serial_Init()` → `Wdt_Init()` 后放行 PageSelectTask 并自删。详见 [InitTask](UserCode/Task/InitTask.md)。
3. `PageSelectTask` 接替 `InitTask` 成为调度中枢，按 `AppSwitchQueue` 切换当前 APP。

## 四、任务与唤醒关系（15 个，栈单位是 word）

完整数值见 [数据速查 §三](_DATA.md)。要点：

- `InitTask`(Realtime7) → 初始化后自删；
- `SensorTask`(Realtime)：INA226/TMP102 采集、风扇、休眠计时；
- `LcdFlushTask`(High1)：唯一真正写屏的任务，消费 `LcdMsgQueue` 48 深队列；
- `PageSelectTask`(High)：APP 调度；
- `SerialCoreTask`(Realtime1)：上位机链路 + 协议 + 文件 + OTA；
- 六个 APP 任务（含 `GuiTask`）全部 `osPriorityNormal`，互不抢占，**只能靠挂起/恢复 + 队列唤醒协作**；
- `PIDTask`(Normal1) 由 `DpsCoreTask` 管理，1ms 跑一次 `PID_Calculate`；
- `IndevDetectTask`(Normal4)：每 10ms 扫按键/编码器，兼任蜂鸣器服务；
- wdtMonitor(Low)：100ms 检查 9 个任务心跳，全活才喂 IWDG（1.5s），任一失联就停喂并把失联任务号记进 .noinit，详见 [WdtTask](UserCode/Task/WdtTask.md)。

**所有任务都是 `osThreadNew` 静态创建、栈来自 `configTOTAL_HEAP_SIZE = 32768` 的 `ucHeap`（在 CCM 段 `.ccmram_rtos`）**。
栈合计约 23 KB，剩余约 9 KB 供队列/互斥锁/动态分配——加任务前先算这笔账。

## 五、数据流主干

### 5.1 按键 → 界面/APP

```
Keys 扫描(IndevDetectTask, 10ms) → KeyEventQueue(8)
  → 运行中 APP 或 GuiTask → Gui_Dispatch(GuiKey_t) / APP 自己的按键处理
  → 绘制助手 → lcd_draw_* 入队(LcdMsgQueue, 48, 命令块池 16) → LcdFlushTask → ST7789 DMA
```

细节见 [GuiTask](UserCode/Task/GuiTask.md)、[IndevDetectTask](UserCode/Task/IndevDetectTask.md)、[lcd_draw_api](UserCode/Drivers/lcd_draw_api.md)。

### 5.2 数控电源闭环

```
DpsCoreTask(UI/设定值) ──写──> Target_Voltage / Target_Current
PIDTask(1ms) → PID_Calculate(实测 I/V) → 目标 DAC 码 → IIC3 写 MCP4725_DC
DpsSafety(1ms) → OVP/OCP/短路判定 → 切断输出（阈值必须比 PID 软回退更宽）
DpsGraph → 10 秒电压/电流/功率曲线
```

细节见 [DpsCoreTask](UserCode/Task/DpsCoreTask.md)、[PID](UserCode/Algorithm/PID.md)、[DpsSafety](UserCode/Task/DpsSafety.md)。

### 5.3 采集 → 波形

示波器/万用表共用 ADC1（DMA），但由各自任务在挂起/恢复时接管；示波器的三重交替配置见
[DsoCoreTask](UserCode/Task/DsoCoreTask.md) 与 [DsoSources](UserCode/Task/DsoSources.md)。

### 5.4 上位机通信

```
USB CDC / USART3(蓝牙) → SerialLink → SerialProto(帧解析, ProtoFrame_t) → SerialReqQueue(3)
  → SerialCoreTask 分发：参数(0x10/0x11) / 文件(0x20~0x28) / OTA(0x30~0x36)
```

21 个命令字、帧格式 `A5 5A | LEN | CMD | SEQ | DATA | CRC16`，与 `V7上位机/protocol.py` 已核对一致，
见 [SerialProto](UserCode/Task/SerialProto.md)。

## 六、内存与外设分配

- **Flash 内部分区**：bootloader `0x08000000`/48KB、OTA 状态 `0x0800C000`/16KB、应用 `0x08010000`/448KB。
  分区常量在三处写死，改一处必须同步改其余两处（见 [Serial 约束](_constraints_serial.md)）。
- **实测占用**：应用 text 172992 / data 33540 / bss 72568（201KB / 448KB）；bootloader 仅剩约 5.5KB 余量。见 [数据速查](_DATA.md)。
- **I2C**：IIC1 = INA226(0x40) + TMP102(0x48) + MCP4725_OSC(0x60)；IIC3 = MCP4725_DC(0x60) + CH224A。见 [Drivers 约束](_constraints_drivers.md)。
- **外部 Flash**：W25Qxx，DMA + 信号量，FATFS 扇区读写内部自动加 `Flash_Mutex`（非递归，外层勿重复加锁）。
- **字库/图标**：不放固件，运行时从 `0:/font`、`0:/images` 按需加载，带 8KB LRU 字模缓存。见 [font](UserCode/Drivers/font.md)。

## 七、参数持久化

62 项参数 / 19 分组 / 248 字节，存在 `0:/uparam.bin`。参数布局有 **4 份副本**必须逐项一致：
枚举（`UserDefineManage.h:8`）、结构体（`:98`）、`param_desc_table[]`（`UserDefineManage.c:105`，位置初始化）、
`boot_param_default[248]`（`Bootloader/Inc/boot_param_default.h:16`）。文件无魔数/无版本/无 CRC，
**中间插项会静默错位**，新参数只能追加尾部。改完要重跑 `python Bootloader/tools/gen_param_default.py`。
详见 [UserDefineManage](UserCode/Manager/UserDefineManage.md) 与 [System 约束](_constraints_system.md)。

## 八、只读文件，改动前必须回头核对

| 规则 | 出处摘要 |
|---|---|
| DAC 与输出电压负相关（系数 −102.09），CC 模式 DAC 有下限 | [PID 约束](UserCode/Algorithm/PID.md) |
| 保护阈值三层：软回退 < 硬切断，且硬保护用快值 | [DpsSafety](UserCode/Task/DpsSafety.md) |
| `APP_CAL` 必须留在 `AppListType` 最后 | [PageSelectTask](UserCode/Task/PageSelectTask.md) |
| 全工程禁用 `printf("%f")`，走 `format.h` 定点格式化 | [format](UserCode/Utils/format.md) |
| `Flash_Mutex` 非递归，禁止嵌套加锁 | [System 约束](_constraints_system.md) |
| CubeMX 文件只能改 `USER CODE` 区间 | [InitTask](UserCode/Task/InitTask.md) |

## 九、组件文档清单

每个组件 md 都有「总作用 / 对外接口 / 函数表 / 依赖关系 / 约束与陷阱 / 待确认」六节。
其余九份 `_constraints_*.md` 是按模块汇总的 425 条硬约束（每条带 `文件:行号`）：
dps / dso / dmm_awg_pd / serial / drivers / gui / system / calibrate / bootloader。
