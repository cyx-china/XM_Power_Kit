# UserDefineManage（UserDefineManage.c / UserDefineManage.h）

> 组件文档 | 代码行数：621 / 189 | 最后核对：`bd51f29`

## 一、总作用

它是全机唯一的用户参数系统：定义 62 个可保存参数（19 个功能分组）的**枚举顺序**、**内存结构体 `UserParamType_t UserParam`**、**默认值表 `UserParamDefault`** 与 **描述表 `param_desc_table[]`**，并负责把它们以固定 4 字节/项 的格式落盘到外部 Flash（62 × 4 = **248 字节**）：权威数据是 `0:/uparam.a` / `0:/uparam.b` 双槽（各 16 字节头 + 248 字节负载），另外同步一份 `0:/uparam.bin` 裸负载给 bootloader 读。

所有标定系数、PID 参数、快捷设置、屏幕/蜂鸣器/风扇配置都住在这里；校准、GUI 设置页、上位机协议全部通过本文件的 API 读写。**这三张表（枚举 / 结构体 / 描述表）加 bootloader 的默认值镜像四者必须逐项对齐**，是本工程最容易踩的坑。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `UserParamType_e` | 枚举 | `UserDefineManage.h:8`–`92` | 62 个参数 ID + `Param_Number` 哨兵；**顺序 = 文件偏移顺序** |
| `PARAM_PATH` | 宏 | `UserDefineManage.h:94` | `"0:/uparam.bin"` |
| `PARAM_TOTAL_BYTES` | 宏 | `UserDefineManage.h:95` | `Param_Number * 4` = 248 |
| `UserParamType_t` | 结构体 | `UserDefineManage.h:98`–`175` | 内存中的参数联合体，字段顺序与枚举一致 |
| `UserParam` | 全局变量 | `UserDefineManage.c:92` / `.h:177` | 当前参数值；**全工程直接读写字段**，不走 getter |
| `UserParamDefault` | `const UserParamType_t` | `UserDefineManage.c:16` | 默认值表（指定初始化），是 `gen_param_default.py` 的数据源 |
| `UserParam_LoadAllValues` | 函数 | `UserDefineManage.c:815` | 加锁加载，见下表 |
| `UserParam_UpdateSingle` | 函数 | `UserDefineManage.c:823` | 加锁写单项 |
| `UserParam_ResetToDefault` | 函数 | `UserDefineManage.c:831` | 加锁把**文件**重置为默认值 |
| `UserParam_SaveAllValues` | 函数 | `UserDefineManage.c:839` | 加锁整体落盘 |
| `UserParam_ResetCalibrationDefaults` | 函数 | `UserDefineManage.c:865` | 只恢复 0..`DMM_Res_R2K` 段并落盘 |
| `UserParam_ResetAllDefaults` | 函数 | `UserDefineManage.c:871` | 全部恢复默认并落盘 |
| `UserParam_IsDefault` | 函数 | `UserDefineManage.c:877` | `memcmp` 比较当前值与默认值 |
| `Process_Default_Data` | 函数 | `UserDefineManage.c:761` | 把默认值打包到 248 字节缓冲（给上位机） |
| `Process_Current_Data` | 函数 | `UserDefineManage.c:884` | 把文件内容原样读进 248 字节缓冲 |
| `Write_Current_Data` | 函数 | `UserDefineManage.c:892` | 用调用者给的缓冲覆盖整个文件 |

## 三、函数表

### 公开 API

| 函数 | 位置 | 作用 |
|---|---|---|
| `UserParam_LoadAllValues(void)` | `UserDefineManage.c:867` | `Param_Lock` → `_NoLock` 版 → `Param_Unlock` |
| `UserParam_UpdateSingle(UserParamType_e id, const void *value)` | `UserDefineManage.c:875` | 加锁版单项写；**只写文件，不回写 `UserParam`** |
| `UserParam_ResetToDefault(void)` | `UserDefineManage.c:883` | 加锁版"文件 = 默认值"；**不改内存里的 `UserParam`**（`.c:336` 注释） |
| `UserParam_SaveAllValues(void)` | `UserDefineManage.c:891` | 加锁版整体落盘（`FA_CREATE_ALWAYS` 覆盖） |
| `UserParam_ResetCalibrationDefaults(void)` | `UserDefineManage.c:917` | `Param_RestoreRange(0, DMM_Res_R2K)`：内存+文件同时恢复校准段 |
| `UserParam_ResetAllDefaults(void)` | `UserDefineManage.c:923` | `Param_RestoreRange(0, Param_Number-1)` |
| `UserParam_IsDefault(UserParamType_e id)` | `UserDefineManage.c:929` | 该参数是否仍为默认；GUI 设备信息页用来显示"未校准" |
| `Process_Default_Data(uint8_t *buf)` | `UserDefineManage.c:813` | 清零缓冲后按表填默认值，**不加锁**（只读常量） |
| `Process_Current_Data(uint8_t *buf)` | `UserDefineManage.c:936` | 从文件读满 248 字节，读不满即返回 `HAL_ERROR` |
| `Write_Current_Data(uint8_t *buf, uint32_t len)` | `UserDefineManage.c:944` | `len` 必须 ∈ (0, 248]，`FA_CREATE_ALWAYS` 整体覆盖 |

### 内部实现（`*_NoLock` 均假定调用者已持锁）

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void Param_Lock(void)` | `UserDefineManage.c:194` | 转调 `FsGuard_Take()`（递归互斥量，全工程 FATFS 序列共用一把锁） |
| `static void Param_Unlock(void)` | `UserDefineManage.c:199` | 转调 `FsGuard_Give()` |
| `static uint16_t p_rd16(const uint8_t *)` / `static uint32_t p_rd32(const uint8_t *)` | `UserDefineManage.c:235` / `:240` | 小端读头字段 |
| `static void p_wr16(...)` / `static void p_wr32(...)` | `UserDefineManage.c:245` / `:251` | 小端写头字段 |
| `static uint32_t param_crc32(const void *data, uint32_t len)` | `UserDefineManage.c:260` | CRC-32/IEEE 802.3（多项式 0xEDB88320，初值/结果取反），只覆盖 248 字节负载 |
| `static bool param_read_slot(uint8_t slot, uint8_t *payload, uint32_t *seq_out)` | `UserDefineManage.c:281` | 读 16 字节头 → 校验 magic/版本/长度 → 读 248 字节 → 校验 CRC；任一不符返回 `false` |
| `static bool param_write_slot(uint8_t slot, const uint8_t *payload, uint32_t seq)` | `UserDefineManage.c:314` | `FA_CREATE_ALWAYS` 写头+负载；f_close 失败即判失败；再回读比对 seq 与逐字节内容，全过才 `true` |
| `static int32_t param_load_slot(uint8_t *payload, uint32_t *seq_out)` | `UserDefineManage.c:406` | 读两个槽，都有效时取 seq 较大者（有符号差处理回绕）；返回槽号或 -1 |
| `static bool param_read_legacy(uint8_t *payload)` | `UserDefineManage.c:436` | 读旧格式 `0:/uparam.bin`：先 `Process_Default_Data` 打底再覆盖前 N×4 字节（旧文件比现在长则截断，短则缺的项用默认值） |
| `static bool param_read_payload(uint8_t *payload)` | `UserDefineManage.c:466` | 先双槽，失败再回落旧文件 |
| `static bool param_store(const uint8_t *payload)` | `UserDefineManage.c:478` | 写非当前有效槽，seq = 有效槽 +1；两槽都坏时写 0 号槽、seq=1；写成功后再同步 bootloader 兼容镜像（见下两行） |
| `static void param_write_mirror(const uint8_t *payload)` | `UserDefineManage.c:363` | 写 `0:/uparam.bin` 兼容镜像（裸 248 字节、无头无 CRC），供 bootloader 自检与开机屏幕设置读取；写失败只丢镜像，不影响双槽 |
| `static void param_mirror_sync(const uint8_t *payload)` | `UserDefineManage.c:380` | 启动时核对镜像：缺失、长度不对或**内容**与权威负载不一致就重写（bootloader 可能刚用编译期默认值建过它） |
| `static void param_pack_current(uint8_t *buf)` / `static void param_apply_payload(const uint8_t *)` | `UserDefineManage.c:514` / `:524` | 按 `param_desc_table` 在 UserParam ↔ 248 字节负载之间打包/应用 |
| `static float param_rule_value(const ParamDesc_t *desc)` | `UserDefineManage.c:608` | 按 `data_len` 取当前值：4 字节当 float、2 字节当 int16 |
| `static uint32_t param_validate(void)` | `UserDefineManage.c:628` | 加载后逐项校验：NaN/Inf → 回默认；命中 `param_rules[]` 的越界 → 回默认；风扇两个温度倒挂 → 两者都回默认。结果存 `s_param_repair_count` |
| `uint32_t UserParam_GetRepairCount(void)` | `UserDefineManage.c:678` | 取上一次加载被修复的项数（诊断页 `gui_diag.c:118` 显示） |
| `static const ParamRule_t param_rules[]` | `UserDefineManage.c:497` | 44 条 `{id, lo, hi}` 量程规则，**按枚举 id 显式列出**（不是位置初始化，避免成为第 5 份副本） |
| `static HAL_StatusTypeDef UserParam_LoadAllValues_NoLock(void)` | `UserDefineManage.c:688` | `UserParam = UserParamDefault` → 读双槽 → 失败则迁移旧文件（迁移时同步镜像，旧文件保留）→ 都没有则写默认值；双槽有效时用 `param_mirror_sync` 补镜像 |
| `static HAL_StatusTypeDef UserParam_UpdateSingle_NoLock(id, value)` | `UserDefineManage.c:737` | 读负载 → 改 4 字节（2 字节类型高 2 字节清零）→ `param_store` 整份写另一槽 |
| `static HAL_StatusTypeDef UserParam_ResetToDefault_NoLock(void)` | `UserDefineManage.c:770` | 生成默认值负载 → `param_store` |
| `static HAL_StatusTypeDef UserParam_SaveAllValues_NoLock(void)` | `UserDefineManage.c:792` | 打包 UserParam → `param_store` |
| `static HAL_StatusTypeDef Process_Current_Data_NoLock(uint8_t*)` | `UserDefineManage.c:831` | 读一份完整负载（双槽或旧文件） |
| `static HAL_StatusTypeDef Write_Current_Data_NoLock(uint8_t*, uint32_t)` | `UserDefineManage.c:844` | 长度校验后补 0 到 248 字节，再 `param_store` |
| `static HAL_StatusTypeDef Param_RestoreRange(uint32_t first, uint32_t last)` | `UserDefineManage.c:900` | 持锁把 [first,last] 的默认值 memcpy 进 `current_ptr`，再整体落盘 |

## 四、数据布局与读写（62 项 / 19 组 / 248 字节）

> 本节是模板「函数表」节的内容扩展：按功能分组把 62 项拆开的表格比一张 62 行的大表更好查。

### 4.0 磁盘布局：A/B 双槽 + 16 字节头（P0-03 起）

`0:/uparam.bin` 是升级前的旧格式（裸 248 字节，无头无校验），只在两个槽都不可用时读一次并迁移。
现在真正生效的是两个槽，每个槽 = 16 字节头 + 248 字节负载（小端）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | magic | `0x58504152`（ASCII `XPAR`） |
| 4 | 2 | layout_version | 当前 `1`；参数表结构变了必须递增，否则旧文件会被当成有效负载读进来 |
| 6 | 2 | payload_len | 必须等于 `PARAM_TOTAL_BYTES`（248） |
| 8 | 4 | seq | 写入序号，A/B 比较新旧用；每次写非当前槽时 +1 |
| 12 | 4 | payload_crc32 | 覆盖 248 字节负载的 CRC-32/IEEE |

| 文件 | 作用 |
|---|---|
| `0:/uparam.a` | 槽 0 |
| `0:/uparam.b` | 槽 1 |
| `0:/uparam.bin` | **bootloader 兼容镜像**：应用每次落盘（`param_store`）都会同步写一份裸 248 字节负载，启动时 `param_mirror_sync` 再核对一次。bootloader 的自检项「配置文件」(`Bootloader/boot_selftest.c:138`) 与开机屏幕方向/反色/亮度 (`Bootloader/boot_storage.c:100`) 只认这个文件，**不能删除** |

写入规则：永远写「非当前有效槽」，写完 f_close → 回读 → 校验 seq 与逐字节内容，全过才认为成功。
因此掉电打断最多丢掉最新一次修改，另一个槽仍是完整的旧值；两个槽都损坏时才回落到旧格式文件，再不行就是默认值。

读取规则：两槽都尝试，都有效取 seq 大的；只有一个有效就用它；都无效才走旧格式/默认值。
### 4.1 分组与枚举范围

| # | 分组 | 枚举范围 | 项数 | 文件字节 |
|---|---|---|---|---|
| 1 | DPS 校准（顶点/系数/DAC 拟合） | `DPS_Voltage_Original` … `DPS_Current_Factor` | 6 | 24 |
| 2 | DPS PID | `DPS_Loop_P` … `DPS_Loop_D` | 3 | 12 |
| 3 | DPS 快捷设置 5 组 | `DPS_Fs_Voltage_1` … `DPS_Fs_Current_5` | 10 | 40 |
| 4 | DPS 杂项 | `DPS_Fan_Start` | 1 | 4 |
| 5 | OSC 零点 X1~X128 | `OSC_Original` … `OSC_Original_X128` | 8 | 32 |
| 6 | OSC 分压比 | `OSC_Factor` | 1 | 4 |
| 7 | OSC 程控放大 X2~X128 | `OSC_AMP_X2` … `OSC_AMP_X128` | 7 | 28 |
| 8 | DDS 校准 | `DDS_Original`、`DDS_Factor` | 2 | 8 |
| 9 | DMM 电压 | `DMM_Voltage_Original`、`DMM_Voltage_Factor_B/_R` | 3 | 12 |
| 10 | DMM 电流 | `DMM_Current_original`、`DMM_Current_Factor` | 2 | 8 |
| 11 | DMM 电阻 200Ω | `DMM_Res_R200_Original/_Voltage/_R200` | 3 | 12 |
| 12 | DMM 电阻 2KΩ | `DMM_Res_R2K_Original/_Voltage/_R2K` | 3 | 12 |
| 13 | 屏幕亮度 | `Screen_Brightness` | 1 | 4 |
| 14 | 休眠时间 | `Screen_Sleeptime` | 1 | 4 |
| 15 | 显示反色 | `Screen_ShowFlip` | 1 | 4 |
| 16 | 蜂鸣器 | `Beezer_Volume`、`Beezer_Time` | 2 | 8 |
| 17 | 风扇 | `Fan_Enable`、`Fan_StartTemperature`、`Fan_FullTemperature` | 3 | 12 |
| 18 | 屏幕旋转/镜像 + DAC 交换 | `Screen_Rotate180`、`DDS_SwapDac`、`Screen_FlipHorizontal` | 3 | 12 |
| 19 | DPS 电流零点拟合 | `DPS_Current_Zero_K`、`DPS_Current_Zero_B` | 2 | 8 |
| — | **合计** | `0` … `Param_Number-1` | **62** | **248** |

> "文件字节"一律按 4 × 项数计：每个参数在文件里固定占 4 字节，`int16_t`/`uint16_t` 只占低 2 字节、高 2 字节恒 0，故文件大小恒为 62 × 4 = 248。代码里 `data_len` 之和是 194（27 项 2 字节 + 35 项 4 字节），只用来决定拷贝几个字节。

### 4.2 结构体字段表（`UserDefineManage.h:98`–`175`，顺序 = 枚举顺序）

> 下表中的下标已逐项与源码核对：枚举、结构体、`param_desc_table` 三者**顺序一致**（62 项）。仅两处**大小写**不一致——枚举下标写 `DPS_Current_original`（`UserDefineManage.h:18`）、`DMM_Current_original`（`UserDefineManage.h:65`），结构体与描述表写 `DPS_Current_Original` / `DMM_Current_Original`（`UserDefineManage.h:105`、`:152`、`UserDefineManage.c:111`、`:152`），详见第八节。

| 枚举下标 | 字段 | 类型 | 默认值（`UserDefineManage.c`） | 行 |
|---|---|---|---|---|
| 0 | `DPS_Voltage_Original` | `int16_t` | 0 | `.c:18` |
| 1 | `DPS_Voltage_Factor` | `float` | 12.00f | `.c:19` |
| 2 | `DPS_Voltage_DAC_Coefficient` | `float` | -102.09f | `.c:20` |
| 3 | `DPS_Voltage_DAC_Constant` | `float` | 4072.2f | `.c:21` |
| 4 | `DPS_Current_Original` | `int16_t` | 0 | `.c:22` |
| 5 | `DPS_Current_Factor` | `float` | 4.0f | `.c:23` |
| 6 | `DPS_Loop_P` | `float` | 40.0f | `.c:25` |
| 7 | `DPS_Loop_I` | `float` | 30.0f | `.c:26` |
| 8 | `DPS_Loop_D` | `float` | 2.0f | `.c:27` |
| 9 | `DPS_Fs_Voltage_1` | `float` | 4.2f | `.c:29` |
| 10 | `DPS_Fs_Current_1` | `float` | 1.0f | `.c:30` |
| 11 | `DPS_Fs_Voltage_2` | `float` | 5.0f | `.c:31` |
| 12 | `DPS_Fs_Current_2` | `float` | 2.0f | `.c:32` |
| 13 | `DPS_Fs_Voltage_3` | `float` | 12.0f | `.c:33` |
| 14 | `DPS_Fs_Current_3` | `float` | 3.0f | `.c:34` |
| 15 | `DPS_Fs_Voltage_4` | `float` | 24.0f | `.c:35` |
| 16 | `DPS_Fs_Current_4` | `float` | 3.0f | `.c:36` |
| 17 | `DPS_Fs_Voltage_5` | `float` | 36.0f | `.c:37` |
| 18 | `DPS_Fs_Current_5` | `float` | 10.0f | `.c:38` |
| 19 | `DPS_Fan_Start` | `uint16_t` | 40 | `.c:40` |
| 20 | `OSC_Original` | `int16_t` | 0 | `.c:42` |
| 21–27 | `OSC_Original_X2` … `OSC_Original_X128` | `int16_t` | 全 0 | `.c:43`–`49` |
| 28 | `OSC_Factor` | `float` | 5.0f | `.c:50` |
| 29 | `OSC_AMP_X2` | `float` | 2.0f | `.c:51` |
| 30 | `OSC_AMP_X4` | `float` | 4.0f | `.c:52` |
| 31 | `OSC_AMP_X8` | `float` | 8.0f | `.c:53` |
| 32 | `OSC_AMP_X16` | `float` | 16.0f | `.c:54` |
| 33 | `OSC_AMP_X32` | `float` | 32.0f | `.c:55` |
| 34 | `OSC_AMP_X64` | `float` | 64.0f | `.c:56` |
| 35 | `OSC_AMP_X128` | `float` | 128.0f（"暂不开放"） | `.c:57` |
| 36 | `DDS_Original` | `int16_t` | 0 | `.c:59` |
| 37 | `DDS_Factor` | `float` | 3.0f | `.c:60` |
| 38 | `DMM_Voltage_Original` | `int16_t` | 0 | `.c:62` |
| 39 | `DMM_Voltage_Factor_B` | `float` | 22.36f | `.c:63` |
| 40 | `DMM_Voltage_Factor_R` | `float` | 22.36f | `.c:64` |
| 41 | `DMM_Current_original` | `int16_t` | 0 | `.c:66` |
| 42 | `DMM_Current_Factor` | `float` | 1.33f | `.c:67` |
| 43 | `DMM_Res_R200_Original` | `int16_t` | 0 | `.c:69` |
| 44 | `DMM_Res_R200_Voltage` | `float` | 3.3f | `.c:70` |
| 45 | `DMM_Res_R200` | `float` | 200.0f | `.c:71` |
| 46 | `DMM_Res_R2K_Original` | `int16_t` | 0 | `.c:72` |
| 47 | `DMM_Res_R2K_Voltage` | `float` | 2.7f | `.c:73` |
| 48 | `DMM_Res_R2K` | `float` | 2000.0f | `.c:74` |
| 49 | `Screen_Brightness` | `uint16_t` | 100（10~100） | `.c:76` |
| 50 | `Screen_Sleeptime` | `uint16_t` | 0（秒，0=不休眠） | `.c:77` |
| 51 | `Screen_ShowFlip` | `uint16_t` | 0（0=开反色） | `.c:78` |
| 52 | `Beezer_Volume` | `uint16_t` | 100 | `.c:79` |
| 53 | `Beezer_Time` | `uint16_t` | 1（单位 10 ms） | `.c:80` |
| 54 | `Fan_Enable` | `uint16_t` | 1 | `.c:81` |
| 55 | `Fan_StartTemperature` | `uint16_t` | 40（20~50） | `.c:82` |
| 56 | `Fan_FullTemperature` | `uint16_t` | 60（45~80） | `.c:83` |
| 57 | `Screen_Rotate180` | `uint16_t` | 0 | `.c:84` |
| 58 | `DDS_SwapDac` | `uint16_t` | 0 | `.c:85` |
| 59 | `Screen_FlipHorizontal` | `uint16_t` | 0 | `.c:86` |
| 60 | `DPS_Current_Zero_K` | `float` | 0.0f（0=不补偿） | `.c:87` |
| 61 | `DPS_Current_Zero_B` | `float` | 0.0f | `.c:88` |

> **注意丢包风险最高的四个下标是 49/51/57/59**——bootloader 只认这四个（见第五节）。

### 4.3 读写与落盘时机

#### 文件格式

- 生效路径是 `0:/uparam.a` / `0:/uparam.b` 两个槽，每槽 = 16 字节头 + 248 字节负载（布局见 4.0 节）。
- **负载**每项 4 字节小端；`int16_t`/`uint16_t` 只写低 2 字节，高 2 字节恒 0（`UserDefineManage.c:466` `param_pack_current`、`:475` `param_apply_payload`）。
- 负载内偏移 = `id * 4`；文件内偏移 = 16 + `id * 4`。
- `0:/uparam.bin`（裸 248 字节，无头无 CRC）现在是**双向使用**的兼容文件：
  - 应用侧：两槽都坏时作为旧格式数据读一次（`param_read_legacy`），迁移时不删除；
  - bootloader 侧：自检「配置文件」要求它存在，开机画面方向/反色/亮度也从它读（`Boot_Storage_Param16`）。
  - 因此 `param_store` 每次写槽成功后都会用同一份负载覆写它（`param_write_mirror`），启动时 `param_mirror_sync` 按内容补写。删掉它 → 下次开机 bootloader 会重新用编译期默认值创建，应用启动后立刻覆盖成真实值。

#### 谁在什么时候写

| 时机 | 调用点 | 行为 |
|---|---|---|
| 上电加载 | `InitTask.c:195` → `UserParam_LoadAllValues` | 读文件；**文件短于 248 字节时**（旧版本）保留读到的项、其余用默认值，并立刻 `SaveAllValues_NoLock` 补齐（`.c:278`–`280`） |
| 文件打不开 | `UserDefineManage.c:231`–`234` | `ResetToDefault_NoLock` 重建文件（内存里已是默认值） |
| GUI 设置页改动 | `gui_settings.c:572`（去抖到期）、`gui_settings.c:813`（离开页面） | `UserParam_SaveAllValues` 整体落盘 |
| 校准完成 | `CalCommon.c:13`、`DPS_Calibrate.c:404` | `UserParam_SaveAllValues` 整体落盘，失败时 GUI 提示"参数保存失败！" |
| 恢复默认 | `gui_settings.c:514` | `UserParam_ResetCalibrationDefaults` 或 `UserParam_ResetAllDefaults`，内存+文件一起改 |
| 上位机写参数 | `SerialCoreTask.c:129` → `Write_Current_Data`，随后 `SerialCoreTask.c:133` `UserParam_LoadAllValues` | 整包覆盖 248 字节再重新加载 |
| 上位机读参数 | `SerialCoreTask.c:114`–`115` → `Process_Default_Data` / `Process_Current_Data` | 打包 248 字节返回 |
| bootloader 出厂 | `Bootloader/boot_storage.c:69`–`76` | **仅当 `uparam.bin` 不存在时**用 `boot_param_default` 创建，已存在绝不覆盖；应用启动后 `param_mirror_sync` 会用双槽里的真实值把它纠正回来 |
| 应用每次落盘 | `UserDefineManage.c:490`（`param_store` 内） | 槽写成功后同步覆写 `0:/uparam.bin` 镜像，保证 bootloader 读到的是最新参数 |

#### 版本兼容策略（"无版本号的软兼容"）

1. **文件变长**：加载时只覆盖 `br/4` 项，其余保留默认值，然后写回补齐（`UserDefineManage.c:243`–`280`）。新增参数只能**追加到末尾**，否则旧文件的第 N 项会被新定义的第 N 个字段误读。
2. **文件变短**：`Process_Current_Data_NoLock` 要求读满 248 字节，否则报 `HAL_ERROR`（`.c:491`）——上位机读旧文件会失败，而"是否补齐"只在 `LoadAllValues` 里做。
3. **默认值改了**：旧设备的文件不会自动更新，只对"文件缺失/新机/恢复默认"生效。修改默认值后**必须**重跑 `python Bootloader/tools/gen_param_default.py`。

### 4.4 加载后校验（P0-04 起）

磁盘/串口来的 248 字节一律当作不可信输入。`UserParam_LoadAllValues_NoLock` 在
`param_apply_payload` 之后调用 `param_validate()`（`UserDefineManage.c:577`），三步：

1. **非有限值**：任何 `data_len == 4` 的项，`isfinite()` 不过（NaN/±Inf）→ 整项回默认值。
   这是最要命的一类：`DPS_Voltage_DAC_Coefficient = NaN` 会让 `voltage_to_dac()` 全返回 NaN，
   强转成 uint16 就是随机的 DAC 码；`DPS_Voltage_Factor = NaN` 会让电压/电流读数为 NaN 并污染 PID 积分。
2. **量程**：命中 `param_rules[]`（`UserDefineManage.c:497`）的项按 `lo ≤ v ≤ hi` 检查，越界整项回默认。
   2 字节项按 `int16_t` 解释——uint16 的 40000 读成 int16 是负数，正好被判越界，符合"比量程大"的直觉。
3. **交叉字段**：`Fan_FullTemperature < Fan_StartTemperature` 时两个温度都回默认
   （只修一个会得到 70/60 这种反曲线，风扇行为不可预测）。

**修复策略是"整项回默认值"而不是 clamp**：夹紧到边界仍是错值（DAC 系数被夹到 0 等于没输出），
回默认至少保证设备可用，且默认值一定在量程内（规则边界就是围着默认值放的）。

修复过（返回值 > 0）就立刻 `param_pack_current` + `param_store` 写回干净值，避免每次上电重复修复；
旧格式 `0:/uparam.bin` 迁移前也走同一套校验，写回的是校验后的负载。

**刻意不做"关键系数为 0 就拒绝进入对应 APP"**：0 同样在量程外（DAC 系数规则是 `-100000 … -0.001`），
会被同一条规则修成默认值，因此不存在"系数为 0 仍进入 APP"的路径，拒绝分支永远不可达。
可见提示改为诊断页的「参数」行：修复过就显示 `62/248B !N`。

**加规则的前提**：`param_rules[]` 只收"物理量程明确"的项，未收录的项只做 NaN/Inf 检查。
新增参数时若量程明确，应同时加一条规则；边界要围着默认值放宽，不能窄到把合法校准值判掉。

上板验收（2026-12-02，`build/tools/p004_sweep.py`）：
20 组非法值（NaN/Inf/负数/超量程/亮度 0/风扇倒挂）经 `CMD_PARAM_SET` 注入后 20/20 回默认；
20 组合法非默认值 20/20 原样保留（不误修）；复位后读回仍是修复值（已落盘）。

## 五、依赖关系

- 依赖：`ff`（FATFS）、`cmsis_os2`（私有互斥量）、`freertos_os2`（`pvPortMalloc`/`vPortFree`）、`os_handles`（全局 `fil`/`res`/`br`）。
- 被依赖：[InitTask](../Task/InitTask.md)、[SensorTask](../Task/SensorTask.md)（风扇/亮度/休眠）、`gui_settings`、`gui_diag`、`SerialCoreTask`、`DPS_Calibrate`/`DSO_Calibrate`/`AWG_Calibrate`/`DMM_*`_`Calibrate`、`DpsCoreTask`/`DsoCoreTask` 等（直接读 `UserParam.xxx`）。

## 六、约束与陷阱

- **枚举、结构体、`param_desc_table`、bootloader 默认值镜像四处必须逐项对齐**。`param_desc_table`（`UserDefineManage.c:105`）按枚举顺序**位置初始化**，没有指定下标；插一项在中间 = 之后所有参数错位且不报警。
- **`PARAM_LAST_CALIBRATION` 固定为 `DMM_Res_R2K`**（`UserDefineManage.c:178`）：`UserParam_ResetCalibrationDefaults` 只重置 0..48，屏幕/风扇/蜂鸣器等设置在"恢复校准参数"时保持不变。**新增校准参数必须放在 48 之前**，否则"只恢复校准"会漏掉它。
- **不要用 `Flash_MutexHandle` 保护参数文件**（`UserDefineManage.c:187`–`189`）：`diskio.c` 内部会获取 `Flash_Mutex`，且它是非递归互斥量，外层再拿会立刻自锁。本文件走全局的 `FsGuard`（递归锁，其它模块也用它，见 docs/UserCode/Utils/fs_guard.md）。同理，**所有公开接口内部已是"加锁 + `_NoLock`"结构，禁止在持锁区间里调用其它公开接口**。
- 所有接口共享同一个全局 `fil`（`InitTask.c:41`）：`open → lseek → write → close` 必须整体原子，`FF_FS_REENTRANT` 只保证单次 `f_*` 互斥，保证不了序列（`.c:181`–`190` 注释）。
- `UserParam_UpdateSingle` **只写文件不改 `UserParam`**（`.c:290`–`332` 全函数没有 `current_ptr` 写入）。要"改了就生效"必须同时改 `UserParam.xxx`，或走 `UserParam_LoadAllValues`。
- `UserParam_ResetToDefault` 同理：注释明说"内存中的 `UserParam` 保持原样，仅修改文件"（`.c:336`）。GUI 用的是 `ResetCalibrationDefaults`/`ResetAllDefaults`（这两个才同时改内存）。
- `Process_Current_Data` 读的是**磁盘上的文件**，不是为了内存里的 `UserParam`；GUI 上刚改还没落盘的项，上位机读不到。
- `UserParam_IsDefault(id)` 没有 `id >= Param_Number` 校验（`UserDefineManage.c:717`），越界会读越界的表项。
- `pvPortMalloc(248)` 在每次加载/保存里分配（`.c:237`、`348`、`394`）：**只能在没有长时间持锁阻塞的上下文调用**，且堆在 `configTOTAL_HEAP_SIZE = 32768`（`Core/Inc/FreeRTOSConfig.h:77`）的 `ucHeap` 里。
- **口径不一致的销毁性风险**：`UserParam_ResetToDefault_NoLock` 只在内存里填默认值、文件里写默认值，但**不**改 `UserParam`——若在 `InitTask` 之前被调用（那时 `UserParam` 全 0），随后有人调 `SaveAllValues` 就会把用户校准清掉。`OtaService.c:240`–`243` 的注释就是踩过这个坑的记录。
- 上位机 `CMD_PARAM_SET` 要求长度**严格等于** 248（`SerialCoreTask.c:125`），协议版本变化时必须同步改 PC 端。
- 2 字节类型写入时高 2 字节恒 0（`.c:312`、`317`）；解析缓冲区时必须只读低 2 字节，不能按 `uint32_t` 读。

- **`param_rules[]`（`UserDefineManage.c:497`）是"第五份副本"的弱耦合点**：它按枚举 id 显式列出（不是位置初始化），
  所以插项/调序**不会**让校验错位，只会让新参数漏掉校验。新增参数且量程明确时应补一条规则；
  规则的 `lo`/`hi` 要围着默认值放宽，窄了会把合法校准值判成非法并悄悄改回默认。
- **校验是静默的**：`param_validate()`（`.c:577`）把 NaN/Inf/越界值直接换成默认值，不弹窗不打日志。
  唯一线索是诊断页「参数」行的 `!N` 与 `UserParam_GetRepairCount()`（`.c:627`）。
  该计数只在 `UserParam_LoadAllValues` 里更新：GUI 改参数不经过加载，不会刷新它。

## 七、待确认

- `gen_param_default.py` 的文档字符串仍写"224 字节"（`Bootloader/tools/gen_param_default.py:6`、`:13`），与实际 248 字节不符，是升级到 62 项后未更新的注释。
- `DPS_Fan_Start`（`UserDefineManage.h:36`）在 `UserDefineManage.h:36` 注释为 float、结构体里却是 `uint16_t`，且全工程没有消费者。
- `DDS_SwapDac` 排在 `Screen_Rotate180` 与 `Screen_FlipHorizontal` 中间（下标 57/58/59），打乱了"屏幕设置"分组；不改它是因为改了会让 bootloader 下标全错。
- **枚举符号大小写不一致**：`param_desc_table` 里下标 4、41 写的是 `&UserParamDefault.DPS_Current_Original` / `&UserParam.DPS_Current_Original`、`&UserParamDefault.DMM_Current_Original` / `&UserParam.DMM_Current_Original`（`UserDefineManage.c:111`、`:152`），而**枚举**下标 4/41 是小写 `DPS_Current_original`（`UserDefineManage.h:18`）、`DMM_Current_original`（`UserDefineManage.h:65`），**结构体**字段却是大写 `DPS_Current_Original`（`UserDefineManage.h:105`）、`DMM_Current_Original`（`UserDefineManage.h:152`）。描述表与结构体一致（大写、能编译），但与枚举不一致：枚举下标的**大小写**与描述表/结构体不同。目前没有任何代码按枚举符号取值（全工程只用 `UserParam.xxx` 字段与裸下标表），所以不影响运行；但一旦有人写 `param_desc_table[DPS_Current_original]` 或 `UserParam_IsDefault(DMM_Current_original)`，就会因符号不存在而编译失败。建议统一为一种写法。
