# fs_guard（Utils/fs_guard.c / fs_guard.h）

> 组件文档 | 代码行数：43 / 32 | 最后核对：`bd51f29`（P0-02 新增）

## 一、总作用

它是**全工程 FATFS 访问的唯一互斥点**。`FF_FS_REENTRANT=1`（`FATFS/ffconf.h:61`）只保证单次 `f_*` 调用互斥，保证不了 `open → lseek → read/write → close` 这种多步序列，更保护不了各模块之间共享的 `FIL`/`FRESULT`/`UINT` 变量（`UINT br` 曾经就是全局的，`graphics.c` 与参数保存会互相覆盖字节计数）。

改成局部变量之后，剩下的问题只有「序列原子性」，统一由这一把**递归**互斥量串行化。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `bool FsGuard_Take(void)` | 函数 | `fs_guard.h:25` / `fs_guard.c:30` | 懒创建互斥量后 `osMutexAcquire(..., osWaitForever)`，返回 false 只在创建失败时 |
| `void FsGuard_Give(void)` | 函数 | `fs_guard.h:26` / `fs_guard.c:38` | 释放；未创建时是空操作 |

跨文件可见的全局变量：无（`s_fs_mutex` 是文件私有 static）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static bool fs_guard_ensure(void)` | `fs_guard.c:20` | 首次调用创建 `osMutexRecursive` 互斥量；首次调用发生在 InitTask 的参数加载阶段，那时只有 InitTask 在跑 |
| `bool FsGuard_Take(void)` | `fs_guard.c:30` | 取锁，`osWaitForever` 阻塞；递归锁，同一任务嵌套取不会自锁 |
| `void FsGuard_Give(void)` | `fs_guard.c:38` | 放锁 |

## 四、依赖关系

- 依赖：CMSIS-RTOS2（`osMutexNew`/`osMutexAcquire`/`osMutexRelease`）
- 被依赖（持锁方）：`UserDefineManage`（全部 `*_NoLock` 参数文件读写）、`SerialCoreTask`（`CMD_PARAM_*`/`CMD_FS_*`/`CMD_OTA_*` 分发与 `bt_cfg_load/save`）、`graphics`（`gfx_file_get`、字模读取、`GFX_DrawImage`、`GFX_ServiceCacheInvalidate`）

## 五、约束与陷阱

- **只能在任务上下文调用**：`osMutexAcquire` 在中断里使用会触发 FreeRTOS 断言。当前所有持锁点都在任务里（InitTask/SerialCoreTask/GuiTask）。
- **锁序固定 `FsGuard → Flash_Mutex`**：`FATFS/diskio.c:74/107` 每次扇区读写内部都会取非递归的 `Flash_Mutex`。若有人先拿 `Flash_Mutex` 再调 `f_*`，就会与「持 FsGuard 等 Flash_Mutex」形成死锁。
- **可以嵌套**：互斥量是 `osMutexRecursive`，`SerialCoreTask` 持锁处理命令时，内部再调 `UserParam_LoadAllValues()`（它自己也 `Param_Lock`）不会自锁。不要把它改回非递归。
- **锁的粒度是「一次完整文件操作」**：`GFX_DrawImage` 在持锁期间还会等 LCD DMA（`graphics.c:705`）。图片大时会让参数保存在 GUI 任务上排队几十毫秒，属于可接受的代价；不要为了这点延迟把锁拆细，拆细就等于回到原来的竞态。
- `Param_Lock()/Param_Unlock()`（`UserDefineManage.c:193`）只是本模块对 `FsGuard_*` 的薄包装，名字保留是为了让 `*_NoLock` 的调用约定不变。

## 六、待确认

- 「参数文件被写两次」的老问题（`SerialCoreTask.md:95` 记录的 `Write_Current_Data` + `UserParam_LoadAllValues` 组合）仍然存在，两次写入都在同一把锁内，不会互相破坏，但仍在同一命令里擦了两次 Flash；等 P0-03（双槽 + CRC）重写参数文件时一起收敛。
- 没有做「持锁超时后报错」的策略：`osWaitForever` 一旦有任务在持锁期间死掉，其它任务会永久阻塞。这一点由 P0-05（看门狗）兜底，本组件不单独处理。
