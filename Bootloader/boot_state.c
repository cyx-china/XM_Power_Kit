/**
 ******************************************************************************
 * @file    boot_state.c
 * @brief   OTA 状态记录（内部 Flash sector3 @ 0x0800C000）。
 *          只有 bootloader 会写这块扇区，应用不碰，避免两边擦除打架。
 ******************************************************************************
 */
#include "boot.h"
#include "stm32f4xx_hal.h"
#include <stddef.h>
#include <string.h>

/* ---------------------------- 擦扇区（直写 FLASH 寄存器） ---------------------------- */
#define SNB_SHIFT   3U

bool Boot_IntFlash_EraseSector(uint32_t sector)
{
    bool ok;

    FLASH->CR &= ~FLASH_CR_PSIZE;
    FLASH->CR |= FLASH_CR_PSIZE_1;                         /* x32 并行位 */
    FLASH->CR |= FLASH_CR_SER;
    FLASH->CR = (FLASH->CR & ~(0xFUL << SNB_SHIFT)) | (sector << SNB_SHIFT);
    FLASH->CR |= FLASH_CR_STRT;

    while ((FLASH->SR & FLASH_SR_BSY) != 0U)
    {
    }

    ok = (FLASH->SR & (FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR |
                       FLASH_SR_PGPERR | FLASH_SR_PGSERR)) == 0U;

    FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB | FLASH_CR_STRT);
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_OPERR | FLASH_SR_WRPERR |
                FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR;

    return ok;
}

/* 记录本身的 CRC32（覆盖 crc 之前的字节） */
static uint32_t record_crc(const boot_record_t *rec)
{
    return Boot_Crc32(rec, (uint32_t)offsetof(boot_record_t, crc));
}

/* 校验：标准写法与早期固件的写法都认 */
static bool record_ok(const boot_record_t *rec)
{
    uint32_t crc = record_crc(rec);

    return (rec->crc == crc) ||
           (rec->crc == Boot_Crc32_Legacy(rec, (uint32_t)offsetof(boot_record_t, crc)));
}

/* ---------------------------- 状态区扫描（只读） ---------------------------- */
static const boot_record_t *slot_ptr(uint32_t index)
{
    return (const boot_record_t *)(BOOT_STATE_ADDR + (index * BOOT_STATE_SLOT_BYTES));
}

static bool slot_blank(uint32_t index)
{
    const uint32_t *w = (const uint32_t *)slot_ptr(index);

    for (uint32_t i = 0U; i < (BOOT_STATE_SLOT_BYTES / 4U); i++)
    {
        if (w[i] != 0xFFFFFFFFU)
        {
            return false;
        }
    }
    return true;
}

/**
 * @brief  扫描整个状态区，找 serial 最大的合法记录
 * @param  rec      输出：找到的记录；找不到时不动
 * @param  free_idx 输出：第一个空白槽下标；无空白槽时输出 BOOT_STATE_SLOT_COUNT
 * @param  max_ser  输出：已找到的最大 serial
 * @retval true = 找到了合法记录
 * @note   只读，不写 Flash，可在 Boot_App_Valid 里反复调用
 */
static bool state_scan(boot_record_t *rec, uint32_t *free_idx, uint32_t *max_ser)
{
    bool     found = false;
    uint32_t first_free = BOOT_STATE_SLOT_COUNT;
    uint32_t best_serial = 0U;

    for (uint32_t i = 0U; i < BOOT_STATE_SLOT_COUNT; i++)
    {
        const boot_record_t *r = slot_ptr(i);

        if (slot_blank(i))
        {
            if (first_free == BOOT_STATE_SLOT_COUNT)
            {
                first_free = i;
            }
            continue;
        }

        if ((r->magic == BOOT_REC_MAGIC) && record_ok(r))
        {
            /* serial 相等时取地址更大的（后写的），保证掉电在两条之间时选新的一条 */
            if (!found || (r->serial >= best_serial))
            {
                *rec       = *r;
                best_serial = r->serial;
                found      = true;
            }
        }
    }

    if (free_idx != NULL)
    {
        *free_idx = first_free;
    }
    if (max_ser != NULL)
    {
        *max_ser = best_serial;
    }
    return found;
}

bool Boot_State_Peek(boot_record_t *rec)
{
    if (rec == NULL)
    {
        return false;
    }
    return state_scan(rec, NULL, NULL);
}

void Boot_State_Load(boot_record_t *rec)
{
    if (!state_scan(rec, NULL, NULL))
    {
        /* 空白或整区损坏：回落成“稳定、无失败”的默认记录，并立刻写回一份合法的。
           必须写回：应用侧要靠这份记录算升级请求令牌（token），记录非法会让它算错，
           请求被当成“已消费”直接忽略（表现为点了升级却直接进主程序）。 */
        memset(rec, 0, sizeof(*rec));
        rec->magic = BOOT_REC_MAGIC;
        rec->state = BOOT_ST_IDLE;
        (void)Boot_State_Save(rec);
    }
}

bool Boot_State_Save(const boot_record_t *rec)
{
    boot_record_t tmp = *rec;
    const uint32_t *words;
    uint32_t free_idx = BOOT_STATE_SLOT_COUNT;
    uint32_t max_ser  = 0U;
    bool ok = true;

    /* 先扫一遍：找下一个空白槽 + 保证 serial 单调递增（调用方不必自己维护） */
    {
        boot_record_t cur;
        (void)state_scan(&cur, &free_idx, &max_ser);
    }

    if (tmp.serial <= max_ser)
    {
        tmp.serial = max_ser + 1U;
    }

    tmp.crc = record_crc(&tmp);

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                           FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);

    if (free_idx >= BOOT_STATE_SLOT_COUNT)
    {
        /* 256 个槽全用完：这时才需要擦除整扇区（一次擦除窗口 ≈ 26ms）。
           擦完马上写第一条，把这个窗口压到最短。 */
        if (!Boot_IntFlash_EraseSector(3U))
        {
            ok = false;
        }
        free_idx = 0U;
    }

    words = (const uint32_t *)&tmp;
    for (uint32_t i = 0U; ok && i < (sizeof(tmp) / 4U); i++)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,
                              BOOT_STATE_ADDR + (free_idx * BOOT_STATE_SLOT_BYTES) + (i * 4U),
                              words[i]) != HAL_OK)
        {
            ok = false;
        }
    }

    /* 回读确认：写进去的正是这条（掉电在写入中途会得到半条记录，靠 CRC 识别） */
    if (ok)
    {
        boot_record_t back;

        (void)state_scan(&back, NULL, NULL);
        ok = (back.magic == BOOT_REC_MAGIC) && (back.serial == tmp.serial) &&
             (back.crc == tmp.crc);
    }

    HAL_FLASH_Lock();
    return ok;
}
