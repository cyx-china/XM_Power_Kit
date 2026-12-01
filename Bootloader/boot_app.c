/**
 ******************************************************************************
 * @file    boot_app.c
 * @brief   应用镜像的合法性检查与跳转。
 ******************************************************************************
 */
#include "boot.h"
#include "stm32f4xx_hal.h"

static bool read_vector(uint32_t offset, uint32_t *value)
{
    uint32_t addr = BOOT_APP_ADDR + offset;

    if ((addr + 4U) > (BOOT_APP_ADDR + BOOT_APP_SIZE))
    {
        return false;
    }
    *value = *(const volatile uint32_t *)addr;
    return true;
}

bool Boot_App_Valid(void)
{
    uint32_t sp;
    uint32_t pc;

    if (!read_vector(0U, &sp) || !read_vector(4U, &pc))
    {
        return false;
    }

    /* 初始栈指针必须落在 SRAM 区间内 */
    if (sp < BOOT_RAM_START || sp > BOOT_RAM_END)
    {
        return false;
    }

    /* 复位向量必须落在应用分区内，且是 Thumb 地址 */
    if (pc < (BOOT_APP_ADDR + 0x100U) || pc >= (BOOT_APP_ADDR + BOOT_APP_SIZE))
    {
        return false;
    }

    if ((pc & 1U) == 0U)
    {
        return false;
    }

    /* P0-12：向量表合法不等于镜像完整（部分擦写、位翻转、升级中断都可能留下
       "看起来能跳"的坏固件）。状态记录里存了上次写入时回读校验过的镜像 CRC，
       这里逐块重算比对；记录里没有（0 = 从未记录，例如刚用 ST-Link 烧过）时
       只做向量表检查，保持开发流程可用。 */
    {
        boot_record_t rec;

        if (Boot_State_Peek(&rec) &&
            (rec.app_crc != 0U) && (rec.app_crc != 0xFFFFFFFFU) &&
            (rec.app_size >= 1024U) && (rec.app_size <= BOOT_APP_SIZE))
        {
            uint32_t crc  = 0U;
            uint32_t addr = BOOT_APP_ADDR;
            uint32_t end  = BOOT_APP_ADDR + rec.app_size;

            while (addr < end)
            {
                uint32_t n = ((end - addr) > 1024U) ? 1024U : (end - addr);

                crc = Boot_Crc32_Update(crc, (const void *)addr, n);
                addr += n;
            }

            if (crc != rec.app_crc)
            {
                return false;
            }
        }
    }

    return true;
}

void Boot_App_Jump(void)
{
    uint32_t sp;
    uint32_t pc;

    if (!read_vector(0U, &sp) || !read_vector(4U, &pc))
    {
        return;
    }

    Boot_Led(false);

    /* 撤掉 bootloader 建立的现场：时基、外设中断、向量表 */
    __disable_irq();
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL  = 0U;
    SCB->ICSR     = SCB_ICSR_PENDSTCLR_Msk;

    for (uint32_t i = 0U; i < 8U; i++)
    {
        NVIC->ICER[i] = 0xFFFFFFFFU;
        NVIC->ICPR[i] = 0xFFFFFFFFU;
    }

    SCB->VTOR = BOOT_APP_ADDR;
    __DSB();
    __ISB();
    __set_MSP(sp);
    ((void (*)(void))pc)();

    /* 正常情况下不会返回 */
    while (1)
    {
    }
}
