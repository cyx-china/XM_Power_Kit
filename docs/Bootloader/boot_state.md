# boot_state（boot_state.c）

> 组件文档 | 代码行数：207 | 最后核对：本次 P0-11 提交

## 一、总作用

它负责维护**内部 Flash `0x0800C000`（sector 3，16KB）上的 OTA 状态记录**，P0-11 起这块区域是**追加式日志**：最多 256 条、每条 64 字节，写入时顺延到下一个空白槽，只有 256 槽全部写满才擦一次扇区。
加载时线性扫描全扇区，取 `serial` 最大且 CRC 正确的记录；保存时保证 `serial` 单调递增，写完整条后回读比对。
同时提供整块 bootloader 唯一的「直写寄存器擦扇区」原语 `Boot_IntFlash_EraseSector`，[boot_img](boot_img.md) 搬应用镜像时也复用它。
主固件**只读不写**这块区域（`OtaService.c` 的 `read_record` 同样按日志扫描），所以这里的写入时机决定了两个固件对「当前状态」的共识。

### 1.1 为什么要改成日志（P0-11 的取舍）

旧实现每次保存都 `Boot_IntFlash_EraseSector(3)` 再写 56 字节：**一次保存有一个 26ms 的擦除窗口**，掉电就整条记录丢失（回落成 IDLE + fail_count=0），升级状态机被重置。
状态区只有一个扇区，不能做真正意义的 A/B 双记录（两个副本还在同一扇区，擦除会一起没）；因此改成**扇区内的追加日志**：一次保存只有 64 字节的写窗口，坏一条也只影响这一条，扫描会跳过它取上一条合法的。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `BOOT_STATE_ADDR` | 宏 `0x0800C000U` | `Inc/boot.h:17` | 记录基址 = sector 3 基址 |
| `BOOT_STATE_SLOT_BYTES` | 宏 `64U` | `Inc/boot.h:66` | 单条记录槽大小 |
| `BOOT_STATE_SLOT_COUNT` | 宏 `256U` | `Inc/boot.h:67` | 槽数量，`256*64 = 16KB` 正好占满扇区 |
| `BOOT_REC_MAGIC` | 宏 `0x374B4D58U` | `Inc/boot.h:54` | 'XMK7'，主固件 `OtaService.c` 同值 |
| `boot_record_t` | 结构体 64 字节 | `Inc/boot.h:69-80` | 布局即 Flash 布局，**无填充**：`magic@0 serial@4 state@8 fail_count@12 version@16[32] token@48 app_crc@52 app_size@56 crc@60` |
| `Boot_State_Peek` | 函数 | `Inc/boot.h:176` | **只读**扫描，不写 Flash、不回落默认值；`Boot_App_Valid` 每次启动调用 |
| `Boot_State_Load` | 函数 | `Inc/boot.h:173` | 读并校验，找不到合法记录则重置+回写 |
| `Boot_State_Save` | 函数 | `Inc/boot.h:206` | 算 CRC、写到下一个空白槽、回读校验；仅槽满时擦扇区 |
| `Boot_IntFlash_EraseSector` | 函数 | `Inc/boot.h:236` | 直写 `FLASH->CR` 擦除指定扇区 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `bool Boot_IntFlash_EraseSector(uint32_t sector)` | `boot_state.c:16` | 设 `PSIZE=x32` → `SER=1` + `SNB=sector` → `STRT=1`，忙等 `BSY` 清零，读 `SR` 的错误位判断成败，最后清 `SER/SNB/STRT` 并写 `SR` 清所有错误标志。**不负责 `HAL_FLASH_Unlock/Lock`**，由调用方保证 |
| `static uint32_t record_crc(const boot_record_t *rec)` | `boot_state.c:41` | `Boot_Crc32(rec, offsetof(boot_record_t, crc))`，即只覆盖 `crc` 之前的 60 字节 |
| `static bool record_ok(const boot_record_t *rec)` | `boot_state.c:47` | 标准 CRC 或 `Boot_Crc32_Legacy` 任一匹配即认为记录有效（兼容早期「初值传错」固件写下的记录） |
| `static const boot_record_t *slot_ptr(uint32_t index)` | `boot_state.c:56` | 槽下标 → `BOOT_STATE_ADDR + index*64` |
| `static bool slot_blank(uint32_t index)` | `boot_state.c:61` | 64 字节全 `0xFFFFFFFF` 才算空白 |
| `static bool state_scan(boot_record_t *rec, uint32_t *free_idx, uint32_t *max_ser)` | `boot_state.c:83` | 线性扫 256 槽：跳过空白与 magic/CRC 不合法者，取 `serial` 最大的记录（相等时取下标大的，即后写的）；同时输出第一个空白槽下标与最大 `serial`。**只读** |
| `bool Boot_State_Peek(boot_record_t *rec)` | `boot_state.c:125` | `state_scan(rec, NULL, NULL)` 的薄包装；`rec==NULL` 返回 false |
| `void Boot_State_Load(boot_record_t *rec)` | `boot_state.c:134` | 扫描取最新记录；**找不到**时 `memset` 清零 + `magic` + `state=IDLE` + 立刻 `Boot_State_Save` 回写一份合法记录 |
| `bool Boot_State_Save(const boot_record_t *rec)` | `boot_state.c:148` | 先 `state_scan` 取 `free_idx/max_ser`；`serial <= max_ser` 时强制 `max_ser+1`（调用方不必维护单调性）；重算 `crc`；`HAL_FLASH_Unlock` + 清标志；槽满（`free_idx>=256`）才 `Boot_IntFlash_EraseSector(3)` 并把 `free_idx` 归 0；按 16 个字 `HAL_FLASH_Program(WORD)` 写入；**回读 `state_scan` 校验 magic/serial/crc**；`HAL_FLASH_Lock`。返回 false 表示擦除/编程/回读任一失败 |

## 四、依赖关系

- 依赖：[boot_crc](boot_crc.md)（`Boot_Crc32`/`Boot_Crc32_Update`/`Boot_Crc32_Legacy`）、`stm32f4xx_hal_flash`（`HAL_FLASH_Unlock/Lock/Program`）、`string.h`
- 被依赖：[boot_ota](boot_ota.md)（`Boot_State_Load/Save`）、[boot_app](boot_app.md)（`Boot_State_Peek` 取 `app_crc/app_size` 做镜像校验）、[boot_img](boot_img.md)（`Boot_IntFlash_EraseSector`）、[boot_proto](boot_proto.md)（`Boot_State_Load` 给 `OTA_APPLY` 取 `token`）
- 对端：[OtaService](../UserCode/Task/OtaService.md) 只读同址日志，按同样规则扫 `serial` 最大者，**同样不校验 CRC 之外的语义**

## 五、约束与陷阱

- **sector 3 只能由 bootloader 写**：应用侧任何时刻都不能写 `0x0800C000`（要擦整扇区，会把日志全清掉）。见 `_constraints_bootloader.md`。
- **`Boot_State_Load` 在记录非法时必须立刻写回**：主固件靠 `token` 算升级令牌，记录非法会让令牌算错、请求被当成「已消费」→ 表现为「点了升级却直接进主程序」。
- **每条记录的 `serial` 必须严格递增**（`Boot_State_Save` 内部强制）：日志扫描靠 `serial` 定新旧，不用扇区地址，所以「擦掉重写」之后 `serial` 仍要继续涨；这也是 P0-11 压测里看到擦除后第一条记录 `serial = 257` 的原因。
- **只有 256 槽全满才擦扇区**：擦除窗口约 26ms 且会一次性丢掉全部历史，属于「最坏情况」路径；平时一次保存只写 64 字节。**不要为了「整理日志」而主动擦除**。
- **`Boot_IntFlash_EraseSector` 不包含 Unlock/Lock**：调用前必须 `HAL_FLASH_Unlock()`，之后 `HAL_FLASH_Lock()`。
- **`SNB` 只有 4 位**（`SNB_SHIFT=3`）：`sector` 传 0~11 之外的值会静默出错。`BOOT_STATE_ADDR=0x0800C000` 是 sector 3。
- **`PSIZE` 被强制为 x32**：若板子 `VBAT < 2.7V` 需要改成 x8/x16。
- **记录布局变了就必须同步主固件**：`boot_record_t` 从 56 字节扩到 64 字节（P0-12 加 `app_crc/app_size`），应用侧 `ota_record_t` 必须逐字段同序。**两边字段顺序不一致会让状态读取全错**。
- **ST-Link 直接烧应用不会更新 `app_crc`**：状态记录里还留着旧镜像的 CRC，`Boot_App_Valid` 会判「CRC 不符」→ 不跳转。开发时烧完应用必须同时擦状态区（`flash erase_address 0x0800C000 0x4000`），或让 bootloader 通过 OTA 搬运（会自己写 `app_crc`）。

## 六、待确认

- `Inc/boot.h` 顶部注释把 bootloader 记作 sector0、状态记录记作 sector1，而代码按 0/1/2/3 计（`0x0800C000` = sector 3）。**以代码和地址为准**，注释待统一。
- `Boot_State_Save` 失败时调用方（`boot_ota.c` 的 `program`）会画「写入失败」，但此时应用镜像其实已经写进内部 Flash，只是记录没更新——下次上电 `WAIT_BOOTOK` 丢失，新固件被当成「稳定版本」直接运行，不会再自动回滚。
- 日志没有「压实/整理」：256 条用完后靠一次整扇区擦除重置，历史记录全丢（当前只有 `fail_count` 计数在用，影响可接受）。