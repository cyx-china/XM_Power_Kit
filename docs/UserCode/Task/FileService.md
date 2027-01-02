# FileService（FileService.c）

> 组件文档 | 代码行数：450 | 最后核对：`bd51f29`

## 一、总作用

把外部 SPI Flash 上的 FATFS（卷 `0:`）通过上位机协议暴露成一组文件命令：列目录、按偏移分块读写、删除、重命名、建目录、属性、容量。它由 [SerialCoreTask](SerialCoreTask.md) 在任务上下文调用，本身不组帧。**同一份代码也编进 bootloader**（`BOOTLOADER` 宏），所以维护模式下上位机的文件管理界面不用改代码就能用。写文件前会先让图形层释放常驻文件句柄，避免 `/font`、`/images` 下的文件被占用导致覆盖失败。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `FileService_Handle(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | 函数 | `SerialCoreTask.h:200` | 文件类 9 条命令的分发入口，返回 `ProtoStatus_t`，数据写进 `out`（不含状态码字节） |
| `FileService_GetCapacity(uint32_t *total_kb, uint32_t *free_kb)` | 函数 | `SerialCoreTask.h:201` | `f_getfree` 换算成 KB；SYS_INFO 和 FS_INFO 都用它 |
| `FileService_InvalidateGfx(void)` | 函数 | `SerialCoreTask.h:202` | 请求图形层关闭常驻文件并清字模缓存，最多等 200ms |

跨文件可见的全局变量：无；`s_path` / `s_path2`（各 128 字节）是文件私有 static。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint8_t fs_norm(const uint8_t *src, uint16_t len, char *dst)` | `FileService.c:46` | 路径规范化：剥掉 `0:` 前缀与前导 `/`、`\\` 转 `/`、拒绝 `:` 与控制字符、拒绝含 `..` 的路径、长度上限 `FS_PATH_MAX-3`，统一成 `"0:/xxx"` |
| `static uint8_t fs_map_result(FRESULT fr)` | `FileService.c:84` | FRESULT → `ProtoStatus_t`：`NO_FILE/NO_PATH/INVALID_NAME/INVALID_OBJECT`→`ST_E_NOTFOUND`；`DENIED/LOCKED/TOO_MANY_OPEN_FILES`→`ST_E_BUSY`；`NOT_ENOUGH_CORE`→`ST_E_TOOBIG`；其余→`ST_E_FS` |
| `void FileService_InvalidateGfx(void)` | `FileService.c:100` | 调 `GFX_RequestCacheInvalidate()` 后每 2ms 轮询 `GFX_CacheInvalidateDone()`，超过 200ms 放弃继续（之后的 `f_unlink` 会回 `FR_LOCKED`）；bootloader 下空实现 |
| `bool FileService_GetCapacity(uint32_t *total_kb, uint32_t *free_kb)` | `FileService.c:115` | `f_getfree` 取 `n_fatent-2` 与空闲簇数，乘 `csize` 再 `/2` 得 KB；失败时输出清零并返回 false |
| `static uint8_t fs_list(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:137` | `f_opendir/f_readdir` 分页列目录，跳过 `start` 项后最多取 `maxn`（上限 24）项，响应装不下就提前结束；返回 `next` 为下一页起点，`0xFFFF` 表示已到末尾 |
| `static uint8_t fs_read(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:214` | `f_open/f_lseek/f_read/f_close`，`want` 超过 `FS_CHUNK_MAX(432)` 自动截断，应答 `[br u16][data]` |
| `static uint8_t fs_write(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:258` | `offset == 0` 时先 `FileService_InvalidateGfx()` 且用 `FA_CREATE_ALWAYS`（整文件重写），否则 `FA_OPEN_EXISTING` + `f_lseek` 续写；**`f_close` 的错误不吞** |
| `static uint8_t fs_delete(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:313` | 拒绝删根目录 `"0:/"`，先失效图形缓存再 `f_unlink`（单条删除，非递归） |
| `static uint8_t fs_rename(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:339` | 解析两段「长度 + 路径」，都规范化后 `f_rename`，之前先失效图形缓存 |
| `static uint8_t fs_mkdir(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:369` | `f_mkdir`，不触发图形缓存失效 |
| `static uint8_t fs_stat(const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *out_len)` | `FileService.c:390` | `f_stat` 回 `[attr u8][size u32]` |
| `static uint8_t fs_info(uint8_t *out, uint16_t *out_len)` | `FileService.c:416` | 回 `[total_kb u32][free_kb u32]` |
| `uint8_t FileService_Handle(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len)` | `FileService.c:429` | 9 条 FS 命令 switch 分发，`CMD_FS_SYNC` 直接失效图形缓存，其它命令返回 `ST_E_UNSUPPORTED` |

## 四、依赖关系

- 依赖：FATFS（`ff.h`）、[SerialCoreTask](SerialCoreTask.md) 的协议定义与 `ser_put_u32`、[graphics](../Drivers/graphics.md)（`GFX_RequestCacheInvalidate` / `GFX_CacheInvalidateDone`），以及底下的 `FATFS/diskio.c`（`Flash_MutexHandle`）
- 被依赖：[SerialCoreTask](SerialCoreTask.md)（FS 9 条命令）、[boot_proto](../../Bootloader/boot_proto.md)（维护模式复用同一组命令）

## 五、约束与陷阱

### 5.1 请求/应答格式（与 `V7上位机/device.py:236-305` 核对一致）

| 命令 | 请求负载 | 应答数据 |
|---|---|---|
| `FS_LIST` | `[len][path][start u16][max u8]` | `[count u8][next u16][(attr u8)(size u32)(namelen u8)(name)]*`，`next = 0xFFFF` 结束 |
| `FS_READ` | `[len][path][offset u32][len u16]` | `[br u16][data]` |
| `FS_WRITE` | `[len][path][offset u32][len u16][data]` | `[bw u16]` |
| `FS_DELETE` | `[len][path]` | 空（失败时 `DATA[1]` = FRESULT） |
| `FS_RENAME` | `[len][old][len][new]` | 空 |
| `FS_MKDIR` | `[len][path]` | 空 |
| `FS_STAT` | `[len][path]` | `[attr u8][size u32]` |
| `FS_INFO` | 空 | `[total_kb u32][free_kb u32]` |
| `FS_SYNC` | 空 | 空 |

### 5.2 硬约束

- **单块上限 432 字节**（`FS_CHUNK_MAX`，`SerialCoreTask.h:90`）。读时超过自动截断，**写时超过直接回 `ST_E_TOOBIG`**（`FileService.c:273-275`）。上限来源：`PROTO_MAX_PAYLOAD(512)` − 1 字节路径长度 − 100 字节路径 − 6 字节 offset/len 头 = 405…实际取 432 是因为上位机限制路径 ≤ 100 字节且应答还要装 1 字节状态码；**主机必须自己按 432 分块**。
- **路径上限 100 字节**（上位机 `V7上位机/filetree.py:12` 的 `MAX_REMOTE_PATH`），固件侧 `fs_norm` 允许 `FS_PATH_MAX-3 = 125` 字节；路径长度字段是 `u8`，**最多 255**，但超过 125 会被 `ST_E_PARAM` 拒绝。
- **`..` 一律拒绝**（`FileService.c:78`），因此无法越出 `0:/` 根目录，也无法通过相对路径访问到卷外。
- **`FS_WRITE` 的 `offset == 0` 语义是「整文件重建」**：`FA_CREATE_ALWAYS` 会立刻截断文件重新写（`FileService.c:287`）。**分块上传时第一块必须带 offset 0**，否则 `FA_OPEN_EXISTING` 打不开会回 `ST_E_NOTFOUND`。
- **写入时不能断电**：FATFS 的 `f_close` 才把目录项/窗口缓冲真正落盘（`FileService.c:296` 注释），中途掉电会留下长度为 0 或半截的文件。上位机因此在上传后做回读校验（`V7上位机/device.py` 的 `verify_remote_file`：查长度 + 头 80 字节 + 尾 64 字节）。
- **图形层常驻 10 个文件句柄**（`UserCode/Drivers/TFT_LCD/graphics.c:18` 的 `GFX_FILE_CACHE_NUM=10`），`FF_FS_LOCK = 16`（`FATFS/ffconf.h:60`）。覆盖写 / 删除 / 重命名前必须 `FileService_InvalidateGfx()`，否则 `f_open(FA_CREATE_ALWAYS)` 会拿不到句柄；而且文件正在被 LcdFlushTask 的图片绘制（`graphics.c:658` 的 `static FIL image_fil`）或字模缓存读着时，关掉句柄会让正在进行的 `f_read` 使用失效对象。
- **`FileService_InvalidateGfx()` 在二进制信号量语义下是异步的**：真正关文件由 LcdFlushTask 调 `GFX_ServiceCacheInvalidate()`（`UserCode/Task/LcdFlushTask.c:49`），而它只在 `LcdMsgQueueHandle` **空闲**时（20ms 超时分支）才执行。SerialCoreTask 优先级高于 LcdFlushTask，所以只要屏幕上还在持续刷新，200ms 等待**必然超时**（`FileService.c:107-108`），随后 `f_unlink` 很可能返回 `FR_LOCKED` → `ST_E_BUSY`。**上位机批量删除时遇到 BUSY 应重试**。
- **`FileService_Handle` 的 static 路径缓冲不可重入**：`s_path` / `s_path2` 是全局的（`FileService.c:40-41`），**只能单线程调用**；如果将来多线程同时下发 FS 命令，必须加锁。
- **FATFS 底层互斥由 `Flash_MutexHandle` 提供**：`FATFS/diskio.c:74`（读）与 `FATFS/diskio.c:107`（写）在每次扇区读/写外面都 `osMutexAcquire(Flash_MutexHandle, osWaitForever)`。**这是非递归互斥量，外层再获取会自锁**（`UserCode/Manager/UserDefineManage.c:187` 的注释警告）。本文件里所有 `f_*` 调用都**没有**在外层再拿 `Flash_Mutex`——保持这一点。
- **`FF_FS_REENTRANT = 1`**（`FATFS/ffconf.h:61`）保证**单次** `f_*` 调用互斥，但**不保证**「open → lseek → write → close」整段原子；跨多次调用的序列要靠调用方自己串行。`fs_write` 用的是局部 `FIL`（`FileService.c:285`），**不碰全局 `fil`**，因此不会覆盖 `UserParam` 正在使用的文件对象。
- **`FS_LIST` 单页最多 24 项、应答最多 511 字节**（`FS_LIST_MAX` / `FS_RSP_MAX`，`FileService.c:36-37`）；名字总长放不下时提前结束本页，靠 `next` 续列。上位机 `device.py` 的 `fs_list` 已实现自动翻页。
- **目录不能递归删**：`f_unlink` 只能删空目录，非空目录会回 `FR_DENIED`→`ST_E_BUSY`。递归删除由上位机 `V7上位机/filetree.py:87` 的 `build_delete_plan` 先列出全部条目、按深度倒序逐条 `fs_delete`。
- **文件名是 LFN（`FF_MAX_LFN = 64`）**（`FATFS/ffconf.h:28-29`），`FF_USE_LFN = 2` 用栈动态缓冲——**会吃调用线程的栈**。SerialCoreTask 只有 1536 字节栈，列长文件名目录时要留意。
- 卷是外部 Flash 上的 FAT16、4KB 扇区、单卷（`FATFS/ffconf.h:39,41-42`），容量由 JEDEC 自动识别（`UserCode/Drivers/FLASH/Flash.c:436-479`）。

## 六、待确认

- `fs_list` 里若 `f_readdir` 失败会在循环 `break`，再用 `fr` 判断返回错误，但此时 `out[0]` 已被写过内容，固件只在错误分支重写 `out[0]`（`FileService.c:200-204`），逻辑正确但可读性差。
- `FS_WRITE` 应答只回 `bw u16`，不回新的文件长度；上位机若要继续续写需自己维护偏移（`device.py` 的确是自己算的）。
- `fs_stat` 返回的 `size` 对目录无意义（FATFS 对目录 `fsize` 为 0）。
