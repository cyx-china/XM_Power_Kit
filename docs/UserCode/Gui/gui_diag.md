# gui_diag（gui_diag.c）

> 组件文档 | 代码行数：171 | 最后核对：`bd51f29`

## 一、总作用

设备信息页：8 行只读诊断信息（固件版本、编译日期、MCU UID、外部 Flash 用量、已校准项数、
I2C 传感器在线数、参数表大小、剩余堆），从"关于"页按 下键 / 编码器右转 进入，按 SET/MODE/上键返回。
进入页面时一次性采集全部数据并缓存到静态数组 `s_items`，绘制时只读缓存——**不实现 `on_tick`，
所以数据不会自动刷新**，离开再进入才会重新采样。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `gui_screen_diag` | `const GuiScreen` | `gui.h:96`，定义 `gui_diag.c:165` | 页面单例：`on_enter`/`on_key`/`on_draw`，`on_exit`、`on_tick` 显式 NULL |
| `s_items[8]` | **static** `DiagItem_t` | `gui_diag.c:38` | 缓存 8 行的标签指针与 24 字节值字符串 |

跨文件可见全局：**无**。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint8_t diag_probe_i2c(void)` | `gui_diag.c:42` | 三颗 I2C 器件的在线探测，返回在线数 0~3。I2C1 上加锁后依次探测地址 0x80（INA226）与 0x90（TMP102），解锁；I2C3 上加锁探测 0xC0（MCP4725）。每颗最多重试 2 次、超时 20ms |
| `static uint8_t diag_cal_count(void)` | `gui_diag.c:64` | 用 `UserParam_IsDefault()` 判断 4 组校准（`DPS_Voltage_Original` / `OSC_Original` / `DDS_Original` / `DMM_Voltage_Original`）是否仍是默认值，返回"被动过"的组数 0~4 |
| `static void diag_build(void)` | `gui_diag.c:82` | 采集 8 行数据并用 `snprintf` 格式化进 `s_items[i].value`，见 3.1 |
| `static void diag_draw(void)` | `gui_diag.c:127` | 整屏重绘：清屏 → 标题"设 备 信 息" → 分隔线 y=35 → 8 行 `标签(x=12, DIM) + 值(x=112, 等宽白)` → 底部提示 "SET / MODE 返回" |
| `static void diag_on_key(GuiKey_t key)` | `gui_diag.c:147` | SET / MODE / UP / LEFT 都 `Gui_Back()`；DOWN/RIGHT 无响应 |
| `static void diag_on_enter(void)` | `gui_diag.c:160` | `diag_build()` 后 `diag_draw()` |

### 3.1 数据来源（`gui_diag.c:88-123`）

| 行 | 标签 | 内容 | 来源 |
|---|---|---|---|
| 0 | 固件 | `VERSION_STR`（"Rel.0016"） | `UserTask.h:36` |
| 1 | 编译 | `__DATE__` | 编译器宏 |
| 2 | UID | `%08lX%08lX` 的 `HAL_GetUIDw1()` + `HAL_GetUIDw2()` | MCU 96 位唯一 ID 的后两组字 |
| 3 | Flash | `已用.MB/总量.MB 百分比%` | `FileService_GetCapacity(&total_kb, &free_kb)`（SerialCoreTask.h:136）；取不到容量时全 0 |
| 4 | 校准 | `N/4 SET` | `diag_cal_count()` |
| 5 | 传感器 | `N/3` | `diag_probe_i2c()` |
| 6 | 参数 | `N/MB`（实为 `Param_Number` 个 / `PARAM_TOTAL_BYTES` 字节） | `UserDefineManage.h:95` 的宏 |
| 7 | 堆 | `N.NKB` 剩余 | `xPortGetFreeHeapSize()` |

## 四、依赖关系

- 依赖：[gui_core](gui_core.md)（绘制助手、`Gui_Back`）、`i2c.h`（`hi2c1`/`hi2c3` 与 `IIC1_MutexHandle`/`IIC3_MutexHandle`）、
  `UserDefineManage`（`UserParam_IsDefault`、`Param_Number`、`PARAM_TOTAL_BYTES`）、`Flash`、`SerialCoreTask.h`（`FileService_GetCapacity`）、
  FreeRTOS（`xPortGetFreeHeapSize`）、`UserTask.h`（`VERSION_STR`）
- 被依赖：[gui_about](gui_about.md)（下键进入本页）

## 五、约束与陷阱

- **探测 I2C 必须拿总线锁**（`gui_diag.c:45,52,54,58`）：`hi2c1` 上有 INA226/TMP102 被 SensorTask 周期访问，
  `hi2c3` 上有 MCP4725 被电源 APP 访问；不加锁会与其它任务抢总线。加锁用 `osWaitForever`，
  若其它任务长时间占用总线，GUI 任务会卡在这里。
- **一次进页最多阻塞 3×(2 次重试 × 20ms + 开销) ≈ 150ms 以上**（`gui_diag.c:46,49,55`），再加 `FileService_GetCapacity`
  的文件系统访问。数据缓冲只有 24 字节/行（`gui_diag.c:35`），`snprintf` 都带长度，超长会被截断而不是溢出。
- **页面不刷新**：没有 `on_tick`，`s_items` 只在 `on_enter` 时填充一次。想看到最新堆/温度必须退出再进。
- **UID 只显示后 64 位**（`HAL_GetUIDw1`/`w2`），每个 32 位字**全部打印为 32 个十六进制位**，合计 64 字符，
  但缓冲只有 24 字节，实际显示会被截断到 23 字符（见第六节）。
- 行布局固定 8 行 × 22px，从 y=42 到 y=196；再增加一行会压到底部提示线（y=216）。
- 本页只读，**不改任何参数**（`gui_diag.c:8`），新增项不要在这里写 `UserParam`。

## 六、待确认

- `diag_build` 第 4 行 `"%u/%uB"` 的注释写的是"参数个数 / 总字节数"，但 `PARAM_TOTAL_BYTES` 本身已经等于
  `Param_Number * 4`，实际显示形如 `86/344B`，容易被读成"86 字节 / 344 字节"。
- UID 行格式串 `"%08lX%08lX"` 输出 16 字符，24 字节缓冲足够；若将来把 `UIDw0` 也加进来会超长。
- `diag_probe_i2c` 设备地址用的是 8 位形式（0x80/0x90/0xC0），与 `HAL_I2C_IsDeviceReady` 期望的
  "7 位地址左移 1 位"一致，但与 `InitTask.c:177` 里 `0x48 << 1 = 0x90` 的写法风格不同，修改时注意不要混用。
