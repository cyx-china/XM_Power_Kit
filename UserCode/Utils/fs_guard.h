#ifndef FS_GUARD_H
#define FS_GUARD_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * FATFS 序列互斥（P0-02）
 *
 * FF_FS_REENTRANT=1 只保证单次 f_* 调用互斥，保证不了
 * "open -> lseek -> read/write -> close" 这种多步序列，也保护不了各模块之间
 * 共享的 FIL/FRESULT/UINT 变量。任何跨多步的 FATFS 操作都必须用这对函数把整段包起来。
 *
 * 互斥量是递归的：同一任务内嵌套获取不会自锁（例如串口任务持锁处理命令时，
 * 内部再调 UserParam_LoadAllValues）。
 *
 * 约束：
 *  1. 禁止在中断里调用（osMutexAcquire 只能在任务上下文使用）。
 *  2. 不要和 Flash_Mutex 反序获取：FATFS/diskio.c 内部会拿 Flash_Mutex，
 *     所以正确的顺序永远是 FsGuard -> Flash_Mutex，不能反过来。
 */
bool FsGuard_Take(void);
void FsGuard_Give(void);

#ifdef __cplusplus
}
#endif

#endif /* FS_GUARD_H */
