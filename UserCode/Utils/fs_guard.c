/**
 * @file    fs_guard.c
 * @brief   FATFS 序列互斥（P0-02）
 *
 * 所有 "open -> lseek -> read/write -> close" 序列以及各模块对 FATFS 全局对象的
 * 访问，统一由这一把递归互斥量串行化。
 */

#include "fs_guard.h"
#include "cmsis_os2.h"

static osMutexId_t s_fs_mutex = NULL;
static const osMutexAttr_t s_fs_mutex_attr = {
    .name      = "FsGuard",
    .attr_bits = osMutexRecursive,
    .cb_mem    = NULL,
    .cb_size   = 0U,
};

static bool fs_guard_ensure(void)
{
    if (s_fs_mutex != NULL) {
        return true;
    }
    /* 首次调用发生在 InitTask 的参数加载阶段，那时只有 InitTask 在跑 */
    s_fs_mutex = osMutexNew(&s_fs_mutex_attr);
    return (s_fs_mutex != NULL);
}

bool FsGuard_Take(void)
{
    if (!fs_guard_ensure()) {
        return false;
    }
    return (osMutexAcquire(s_fs_mutex, osWaitForever) == osOK);
}

void FsGuard_Give(void)
{
    if (s_fs_mutex != NULL) {
        (void) osMutexRelease(s_fs_mutex);
    }
}
