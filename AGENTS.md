# AGENTS.md —— 给接手本项目的 AI 的入口文件

> 项目：XM_POWER KIT（STM32F407**VE** 一体化电源/仪器平台），版本 `STM32F407VE.261219.Rel.0016`。
> 本文档体系核对提交 `bd51f29`（2026-11-28）。

## 0. 三步上手

1. 读 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)：目录划分、上电流程、15 个任务、四条数据流主干。
2. 要改某个文件 → 在下表找到它的组件文档 → 读「一、总作用」和「五、约束与陷阱」。
3. 改之前 grep [docs/_constraints_*.md](docs/)：每个模块一份，426 条带 `文件:行号` 的硬约束。

按函数名反查定义位置：`docs/INDEX.json` 的 `functions` 字段（789 条 → `文件:行号`，覆盖 `UserCode/` 与 `Bootloader/` 全部函数定义）。
例如 `PID_Calculate` → `PID.c:129`。机器可读的组件清单在 `INDEX.json` 的 `groups` 字段。

## 1. 先记住这 10 条（违反会出硬件事故 / 静默数据损坏）

1. **DAC 与输出电压负相关**（系数 −102.09、常数 4072.2）。CC 模式下 DAC 有下限 `voltage_to_dac(Target_Voltage)`，删掉它卸负载时电压会飙到 30V+。
2. **保护阈值三层，必须逐级放宽**：PID 软回退 `max(0.2V, 5%)` < DpsSafety 硬切断 OVP `max(0.4V, 8%)`；硬保护用 α=0.2 的快值而非 α=0.02 的显示值。
3. **`Flash_Mutex` 是非递归互斥锁**，`diskio.c` 每次扇区读写都会自己加锁，外层再拿立刻自锁。
4. **参数布局有 4 份副本**（枚举 / 结构体 / `param_desc_table[]` 位置初始化 / `boot_param_default[248]`），**只能追加到尾部**，改完重跑 `python Bootloader/tools/gen_param_default.py`。参数文件自 P0-03 起是 `0:/uparam.a` / `0:/uparam.b` 双槽 + 16 字节头（magic `XPAR` / `layout_version` / `payload_len` / `seq` / `payload_crc32`）；**参数表结构变了必须递增 `PARAM_LAYOUT_VERSION`**，否则旧负载会被当成有效数据读进来。
5. **Flash 分区常量在三处写死**：bootloader `0x08000000`/48KB、OTA 状态 `0x0800C000`/16KB、应用 `0x08010000`/448KB。应用绝不写 `0x0800C000`。
6. **`SCB->VTOR = 0x08010000U` 必须在 `HAL_Init()` 之前**；`Ota_BootConfirm()` 必须在 `f_mount` 成功之后、任何其它 Flash 写之前。
7. **`APP_CAL` 必须留在 `AppListType` 最后**（`PageSelectTask` 用 `> APP_CAL` 做越界校验），新增 APP 只能插在它前面。
8. **全工程禁用 `printf("%f")`**，浮点格式化走 `UserCode/Utils/format.h` 的定点实现（省约 4KB Flash）。
9. **内部 Flash 只有 512KB，应用区 448KB，实测已用约 201KB；SRAM 128KB，静态占用就 103.6KB，FreeRTOS 堆 32KB 在 CCM。** 加大缓冲前先 `arm-none-eabi-size`，现状见 [docs/_DATA.md](docs/_DATA.md)。
10. **`osThreadAttr_t.stack_size` 单位是 word（4 字节）**，写成"512"是 2048 字节，不是 512。

## 2. 组件索引（70 个组件文档 + 6 个总览）


### Bootloader（0x08000000）

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| Bootloader 总览 | [Bootloader/_OVERVIEW.md](docs/Bootloader/_OVERVIEW.md) | 115 | 0 |
| boot_app | [Bootloader/boot_app.md](docs/Bootloader/boot_app.md) | 47 | 3 |
| boot_crc | [Bootloader/boot_crc.md](docs/Bootloader/boot_crc.md) | 48 | 4 |
| boot_flash | [Bootloader/boot_flash.md](docs/Bootloader/boot_flash.md) | 61 | 11 |
| boot_font | [Bootloader/boot_font.md](docs/Bootloader/boot_font.md) | 57 | 9 |
| boot_fs | [Bootloader/boot_fs.md](docs/Bootloader/boot_fs.md) | 54 | 2 |
| boot.h | [Bootloader/boot_h.md](docs/Bootloader/boot_h.md) | 123 | 0 |
| boot_i2c | [Bootloader/boot_i2c.md](docs/Bootloader/boot_i2c.md) | 47 | 3 |
| boot_img | [Bootloader/boot_img.md](docs/Bootloader/boot_img.md) | 94 | 9 |
| boot_it | [Bootloader/boot_it.md](docs/Bootloader/boot_it.md) | 51 | 7 |
| boot_lcd | [Bootloader/boot_lcd.md](docs/Bootloader/boot_lcd.md) | 62 | 13 |
| boot_main | [Bootloader/boot_main.md](docs/Bootloader/boot_main.md) | 75 | 9 |
| boot_ota | [Bootloader/boot_ota.md](docs/Bootloader/boot_ota.md) | 74 | 5 |
| boot_param_default | [Bootloader/boot_param_default.md](docs/Bootloader/boot_param_default.md) | 74 | 0 |
| boot_proto | [Bootloader/boot_proto.md](docs/Bootloader/boot_proto.md) | 87 | 6 |
| boot_selftest | [Bootloader/boot_selftest.md](docs/Bootloader/boot_selftest.md) | 68 | 9 |
| boot_state | [Bootloader/boot_state.md](docs/Bootloader/boot_state.md) | 53 | 5 |
| boot_storage | [Bootloader/boot_storage.md](docs/Bootloader/boot_storage.md) | 54 | 3 |
| boot_ui | [Bootloader/boot_ui.md](docs/Bootloader/boot_ui.md) | 66 | 10 |
| boot_usb | [Bootloader/boot_usb.md](docs/Bootloader/boot_usb.md) | 62 | 11 |

### 算法（PID / 波形 / FFT / 六类校准）

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| AWG_Calibrate | [UserCode/Algorithm/AWG_Calibrate.md](docs/UserCode/Algorithm/AWG_Calibrate.md) | 68 | 7 |
| CalCommon | [UserCode/Algorithm/CalCommon.md](docs/UserCode/Algorithm/CalCommon.md) | 65 | 4 |
| DMM_A_Calibrate | [UserCode/Algorithm/DMM_A_Calibrate.md](docs/UserCode/Algorithm/DMM_A_Calibrate.md) | 100 | 8 |
| DMM_R_Calibrate | [UserCode/Algorithm/DMM_R_Calibrate.md](docs/UserCode/Algorithm/DMM_R_Calibrate.md) | 123 | 13 |
| DMM_V_Calibrate | [UserCode/Algorithm/DMM_V_Calibrate.md](docs/UserCode/Algorithm/DMM_V_Calibrate.md) | 111 | 10 |
| DPS_Calibrate | [UserCode/Algorithm/DPS_Calibrate.md](docs/UserCode/Algorithm/DPS_Calibrate.md) | 180 | 22 |
| DSO_Calibrate | [UserCode/Algorithm/DSO_Calibrate.md](docs/UserCode/Algorithm/DSO_Calibrate.md) | 110 | 12 |
| fft | [UserCode/Algorithm/fft.md](docs/UserCode/Algorithm/fft.md) | 120 | 4 |
| PID | [UserCode/Algorithm/PID.md](docs/UserCode/Algorithm/PID.md) | 98 | 9 |
| 波形发生算法库 | [UserCode/Algorithm/wave_generator.md](docs/UserCode/Algorithm/wave_generator.md) | 117 | 24 |

### 驱动（片外器件 + 屏幕绘图）

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| CH224A USB PD 协议芯片驱动 | [UserCode/Drivers/CH224A.md](docs/UserCode/Drivers/CH224A.md) | 76 | 11 |
| Encoder | [UserCode/Drivers/Encoder.md](docs/UserCode/Drivers/Encoder.md) | 53 | 7 |
| FLASH | [UserCode/Drivers/Flash.md](docs/UserCode/Drivers/Flash.md) | 85 | 27 |
| font | [UserCode/Drivers/font.md](docs/UserCode/Drivers/font.md) | 69 | 21 |
| graphics | [UserCode/Drivers/graphics.md](docs/UserCode/Drivers/graphics.md) | 85 | 19 |
| images | [UserCode/Drivers/images.md](docs/UserCode/Drivers/images.md) | 58 | 15 |
| INA226 | [UserCode/Drivers/INA226.md](docs/UserCode/Drivers/INA226.md) | 65 | 10 |
| Keys | [UserCode/Drivers/Keys.md](docs/UserCode/Drivers/Keys.md) | 60 | 4 |
| lcd_draw_api | [UserCode/Drivers/lcd_draw_api.md](docs/UserCode/Drivers/lcd_draw_api.md) | 87 | 17 |
| lcd_orientation | [UserCode/Drivers/lcd_orientation.md](docs/UserCode/Drivers/lcd_orientation.md) | 52 | 0 |
| MCP4725 | [UserCode/Drivers/MCP4725.md](docs/UserCode/Drivers/MCP4725.md) | 51 | 3 |
| ST7789 | [UserCode/Drivers/ST7789.md](docs/UserCode/Drivers/ST7789.md) | 68 | 10 |
| TMP102 | [UserCode/Drivers/TMP102.md](docs/UserCode/Drivers/TMP102.md) | 50 | 5 |

### 自研 GUI

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| gui_about | [UserCode/Gui/gui_about.md](docs/UserCode/Gui/gui_about.md) | 48 | 3 |
| gui_core | [UserCode/Gui/gui_core.md](docs/UserCode/Gui/gui_core.md) | 116 | 18 |
| gui_diag | [UserCode/Gui/gui_diag.md](docs/UserCode/Gui/gui_diag.md) | 72 | 6 |
| gui_home | [UserCode/Gui/gui_home.md](docs/UserCode/Gui/gui_home.md) | 73 | 8 |
| gui_settings | [UserCode/Gui/gui_settings.md](docs/UserCode/Gui/gui_settings.md) | 165 | 31 |
| gui | [UserCode/Gui/gui.md](docs/UserCode/Gui/gui.md) | 144 | 0 |

### 参数与通道管理

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| SwitchManager | [UserCode/Manager/SwitchManager.md](docs/UserCode/Manager/SwitchManager.md) | 112 | 9 |
| UserDefineManage | [UserCode/Manager/UserDefineManage.md](docs/UserCode/Manager/UserDefineManage.md) | 213 | 20 |

### 任务层（含六个 APP 与串口通信）

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| 波形发生器任务 | [UserCode/Task/AwgTask.md](docs/UserCode/Task/AwgTask.md) | 106 | 16 |
| CalibrateTask | [UserCode/Task/CalibrateTask.md](docs/UserCode/Task/CalibrateTask.md) | 75 | 6 |
| 万用表核心任务 | [UserCode/Task/DmmCoreTask.md](docs/UserCode/Task/DmmCoreTask.md) | 139 | 28 |
| DpsCoreTask | [UserCode/Task/DpsCoreTask.md](docs/UserCode/Task/DpsCoreTask.md) | 232 | 35 |
| DpsGraph | [UserCode/Task/DpsGraph.md](docs/UserCode/Task/DpsGraph.md) | 80 | 15 |
| DpsSafety | [UserCode/Task/DpsSafety.md](docs/UserCode/Task/DpsSafety.md) | 106 | 8 |
| DsoCoreTask | [UserCode/Task/DsoCoreTask.md](docs/UserCode/Task/DsoCoreTask.md) | 229 | 38 |
| DsoSources | [UserCode/Task/DsoSources.md](docs/UserCode/Task/DsoSources.md) | 140 | 0 |
| FileService | [UserCode/Task/FileService.md](docs/UserCode/Task/FileService.md) | 80 | 13 |
| GuiTask | [UserCode/Task/GuiTask.md](docs/UserCode/Task/GuiTask.md) | 88 | 4 |
| IndevDetectTask | [UserCode/Task/IndevDetectTask.md](docs/UserCode/Task/IndevDetectTask.md) | 80 | 4 |
| InitTask | [UserCode/Task/InitTask.md](docs/UserCode/Task/InitTask.md) | 73 | 6 |
| LcdFlushTask | [UserCode/Task/LcdFlushTask.md](docs/UserCode/Task/LcdFlushTask.md) | 66 | 14 |
| OtaService | [UserCode/Task/OtaService.md](docs/UserCode/Task/OtaService.md) | 109 | 18 |
| PageSelectTask | [UserCode/Task/PageSelectTask.md](docs/UserCode/Task/PageSelectTask.md) | 69 | 3 |
| USB PD 检测与诱骗任务 | [UserCode/Task/PdTask.md](docs/UserCode/Task/PdTask.md) | 80 | 15 |
| SensorTask | [UserCode/Task/SensorTask.md](docs/UserCode/Task/SensorTask.md) | 75 | 6 |
| SerialCoreTask | [UserCode/Task/SerialCoreTask.md](docs/UserCode/Task/SerialCoreTask.md) | 97 | 9 |
| SerialLink | [UserCode/Task/SerialLink.md](docs/UserCode/Task/SerialLink.md) | 59 | 10 |
| SerialProto | [UserCode/Task/SerialProto.md](docs/UserCode/Task/SerialProto.md) | 70 | 4 |
| UserTask.h | [UserCode/Task/UserTask.h.md](docs/UserCode/Task/UserTask.h.md) | 91 | 5 |
| 看门狗监控任务 | [UserCode/Task/WdtTask.md](docs/UserCode/Task/WdtTask.md) | 79 | 11 |

### 工具

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| format | [UserCode/Utils/format.md](docs/UserCode/Utils/format.md) | 71 | 6 |
| fs_guard | [UserCode/Utils/fs_guard.md](docs/UserCode/Utils/fs_guard.md) | 47 | 3 |

### 全局头文件

| 组件 | 文档 | 行数 | 函数 |
|---|---|---|---|
| os_handles | [UserCode/os_handles.md](docs/UserCode/os_handles.md) | 88 | 0 |

## 3. 约定

- `Core/`、`Drivers/STM32F4xx_HAL_Driver/`、`Middlewares/`、`FATFS/`、`USB_DEVICE/` 是 CubeMX 生成或第三方代码：
  `Core/Src/*.c` **只能改 `USER CODE BEGIN/END` 区间**，其余会被 `XM_Power_Kit_V7.ioc` 重新生成覆盖。
- `UserCode/` 下的 .c 由 `CMakeLists.txt` 的 `file(GLOB_RECURSE)` 自动收集：新增子目录不用改 CMake，但要重跑一次 `cmake -S . -B build/Release`。
- 每个组件文档的「六、待确认」节记录了读码时发现的**疑点与不一致**（注释与实现矛盾、无消费者的参数、越界隐患等）。
  这些**没有改动源码**，是需要人判断的未决问题，动手前先看。
- 文档规范见 [docs/_STYLE.md](docs/_STYLE.md)，模板见 [docs/_TEMPLATE.md](docs/_TEMPLATE.md)。新增组件按模板六节写。

## 4. 构建

```bash
cmake -S . -B build/Release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/Release
```

产物：`build/Release/XM_Power_Kit.hex/.bin`（应用，烧 `0x08010000`）、`build/Release/Bootloader/XM_Power_Kit_Boot.hex`（烧 `0x08000000`）。
