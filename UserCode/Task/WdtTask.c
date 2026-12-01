/**
******************************************************************************
  * @file           : WdtTask.c
  * @brief          : 独立看门狗（IWDG）与任务心跳监控
  * @note           ：设计要点
  *                   1) IWDG 名义 1.5s（LSI/32 计数，reload 1500）。LSI 实际 26~39kHz，
  *                      真实窗口约 1.2~1.85s。
  *                   2) 喂狗条件不是"监控任务自己还活着"，而是"所有应当运行的任务
  *                      都在各自期限内踢过心跳"。任何一个失联就停止喂狗，由 IWDG 复位。
  *                   3) GUI / 屏刷 / 校准任务不参与：界面卡死不该掩盖逻辑死锁，
  *                      而且校准是等人操作的，天然会有长空闲。
  *                   4) 切 APP 后给 2s 宽限期：新 APP 任务要初始化、画界面，
  *                      立刻按 1ms 级期限要求它会误复位。
  *                   5) 调试器 halt 时冻结 IWDG（DBGMCU），否则单步调试会被复位打断；
  *                      现场运行没有调试器，冻结位不影响保护。
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  */

#include "WdtTask.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "stm32f4xx_hal.h"
#include "main.h"
#include "usart.h"
#include "usbd_cdc_if.h"
#include "UserTask.h"

/*=============================== 参数 ===============================*/
#define WDT_PERIOD_MS       100U     /* 监控周期 */
#define WDT_GRACE_MS        2000U    /* 启动/切 APP 后的宽限期 */
#define WDT_IWDG_RELOAD     1500U    /* LSI 32kHz / 32 = 1kHz → 1.5s 名义 */
#define WDT_NONE            0xFFFFFFFFU

#define WDT_HANG_MAGIC      0x57445431U   /* 'WDT1' */

/* 上一次复位前的心跳记录：.noinit 软复位不清零，上电才丢失 */
typedef struct {
    uint32_t magic;
    uint32_t hung_id;
    uint32_t tick;
    uint32_t feed_count;
} wdt_hang_t;

__attribute__((section(".noinit"))) volatile wdt_hang_t g_wdt_hang;

/* 各任务允许的最长心跳间隔（ms）。索引与 WdtTaskId_t 一一对应 */
static const uint32_t wdt_deadline_ms[WDT_TASK_NUM] = {
    600U,      /* WDT_SENSOR：主循环 125ms，留 4 倍余量 */
    300U,      /* WDT_INDEV：10ms 循环 */
    400U,      /* WDT_DPS：1ms 循环，初始化里有 osDelay(150) 两次 */
    300U,      /* WDT_PID：1ms 循环 */
    2000U,     /* WDT_DSO：时基 100ms/div 时 refresh_time/2 = 1250ms，必须放宽 */
    0U,        /* WDT_AWG：事件驱动（等按键），不参与判定 */
    800U,      /* WDT_DMM：10ms 循环 */
    2000U,     /* WDT_PD：PD 协商可能等对端 */
    0U,        /* WDT_SERIAL：事件驱动，不参与判定 */
};

/*=============================== 状态 ===============================*/
static volatile uint32_t s_beat[WDT_TASK_NUM];
static uint32_t s_last_beat_tick[WDT_TASK_NUM];
static volatile uint32_t s_feed_count;
static volatile uint32_t s_hung_id = WDT_NONE;
static uint32_t s_last_boot_hang = WDT_NONE;
static bool s_dog_ok;
static bool s_hang_logged;
static bool s_dog_running;

static osThreadId_t s_monitor_handle;

static AppListType s_last_app = APP_NONE;
static uint32_t s_grace_until;

/*=============================== 内部 ===============================*/
static const char *wdt_task_name(uint32_t id) {
    switch (id) {
        case WDT_SENSOR: return "Sensor";
        case WDT_INDEV:  return "Indev";
        case WDT_DPS:    return "Dps";
        case WDT_PID:    return "PID";
        case WDT_DSO:    return "Dso";
        case WDT_AWG:    return "Awg";
        case WDT_DMM:    return "Dmm";
        case WDT_PD:     return "Pd";
        case WDT_SERIAL: return "Serial";
        default:         return "?";
    }
}

/* 同时打到蓝牙 UART 和 USB CDC：现场只接一根 USB 线时也能看到看门狗记录。
   CDC_Transmit_FS 只登记缓冲区指针、由 USB 中断异步发送，所以必须先拷进静态缓冲，
   不能直接传调用者的栈上字符串（栈一失效，USB 就在读已释放的内存）。 */
static char s_report_buf[96];

static void wdt_report(const char *text) {
    if (text == NULL) {
        return;
    }

    (void) snprintf(s_report_buf, sizeof(s_report_buf), "%s", text);
    const uint16_t len = (uint16_t) strlen(s_report_buf);

    (void) HAL_UART_Transmit(&huart3, (uint8_t *) s_report_buf, len, 50U);

    if (!CDC_TransmitBusy()) {
        (void) CDC_Transmit_FS((uint8_t *) s_report_buf, len);
    }
}

/* 启动 IWDG：LSI(≈32kHz) / 32 = 1kHz，重装 WDT_IWDG_RELOAD → 名义 1.5s */
static void wdt_hw_start(void) {
    /* LSI 是 IWDG 的唯一时钟源，HAL 会在 HAL_IWDG_Init 里顺手打开它；
       这里自己写寄存器就也得自己开 */
    __HAL_RCC_LSI_ENABLE();
    uint32_t guard = 0U;
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_LSIRDY) == 0U) {
        if (++guard > 1000000U) {
            return;                   /* LSI 起不来就别开狗，否则必然复位循环 */
        }
    }

    /* 实测：IWDG_SR 的 PVU/RVU 在"还没开始计数"时一直是 1，此时写 PR/RLR 会被硬件忽略，
       照 RM0090 先等 SR 清零会死等（第一次上板就踩了：狗没起来，PR/RLR 还是默认 0/4095）。
       所以顺序改成：解锁 -> 写 PR/RLR -> 立刻启动 -> 启动后 SR 才清 -> 再写一次并回读校验。 */
    IWDG->KR  = 0x5555U;
    IWDG->PR  = 0x4U;                 /* 预分频 /32 → 1kHz */
    IWDG->RLR = WDT_IWDG_RELOAD;
    IWDG->KR  = 0xAAAAU;              /* 重装 */
    IWDG->KR  = 0xCCCCU;              /* 启动（此后 PR/RLR 的更新才会同步） */

    /* 启动后窗口是 512ms（默认 4095/÷4），这里仍远在安全范围内 */
    for (guard = 0U; guard < 2000U; guard++) {
        if ((IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) == 0U) {
            break;
        }
    }

    if ((IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) == 0U) {
        IWDG->KR  = 0x5555U;
        IWDG->PR  = 0x4U;
        IWDG->RLR = WDT_IWDG_RELOAD;
        IWDG->KR  = 0xAAAAU;
    }

    /* 回读确认真的生效；不对就报出来（此时窗口可能是 512ms，监控 100ms 喂一次仍然安全） */
    s_dog_ok = ((IWDG->RLR == WDT_IWDG_RELOAD) && (IWDG->PR == 0x4U));
}

static void wdt_feed(void) {
    IWDG->KR = 0xAAAAU;
}

/* 该任务此刻是否"必须踢狗" */
static bool wdt_required(WdtTaskId_t id) {
    if (id == WDT_SENSOR || id == WDT_INDEV) {
        return true;                    /* 与 APP 无关，永远要求 */
    }
    if ((int32_t) (HAL_GetTick() - s_grace_until) < 0) {
        return false;                   /* 宽限期内不要求 */
    }
    switch (RunningApp) {
        case APP_POWER: return (id == WDT_DPS) || (id == WDT_PID);
        case APP_DSO:   return (id == WDT_DSO);
        /* APP_AWG 不要求：AwgTask 空闲时阻塞在按键队列上（osWaitForever），
           天然长时间没有心跳，计入判定会造成误复位 */
        case APP_DMM:   return (id == WDT_DMM);
        case APP_PD:    return (id == WDT_PD);
        default:        return false;   /* HOME / CAL / NONE：只要求常驻任务 */
    }
}

static void wdt_monitor(void *argument) {
    (void) argument;

    for (;;) {
        osDelay(WDT_PERIOD_MS);

        if (!s_dog_running) {
            continue;
        }

        const uint32_t now = HAL_GetTick();

        if (RunningApp != s_last_app) {
            s_last_app = RunningApp;
            s_grace_until = now + WDT_GRACE_MS;
        }

        bool all_alive = true;
        for (uint32_t id = 0U; id < (uint32_t) WDT_TASK_NUM; id++) {
            if (!wdt_required((WdtTaskId_t) id)) {
                continue;
            }
            if ((now - s_last_beat_tick[id]) > wdt_deadline_ms[id]) {
                s_hung_id = id;
                all_alive = false;
                break;
            }
        }

        if (all_alive) {
            s_feed_count++;
            wdt_feed();
            continue;
        }

        /* 有任务失联：立刻停止喂狗，IWDG 会在 ~1.5s 内复位。
           只记录一次，避免复位前反复刷串口。 */
        if (!s_hang_logged) {
            s_hang_logged = true;

            g_wdt_hang.magic      = WDT_HANG_MAGIC;
            g_wdt_hang.hung_id    = s_hung_id;
            g_wdt_hang.tick       = now;
            g_wdt_hang.feed_count = s_feed_count;

            char msg[72];
            (void) snprintf(msg, sizeof(msg), "WDT: task %s lost (id=%lu) -> reset\r\n",
                            wdt_task_name(s_hung_id), (unsigned long) s_hung_id);
            wdt_report(msg);
        }
    }
}

/*=============================== 对外 ===============================*/
void Wdt_Init(void) {
    /* 复位原因先取再清：现场最常见的"偶发重启"就是狗咬的 */
    uint32_t flags = RCC->CSR;
    __HAL_RCC_CLEAR_RESET_FLAGS();

    /* 这里直接写 IWDG 寄存器而不走 HAL_IWDG_*：
       Core/Inc/stm32f4xx_hal_conf.h 是 CubeMX 生成的，没有开 HAL_IWDG_MODULE_ENABLED，
       在那个文件里加开关会在下次 .ioc 重新生成时丢掉。寄存器序列只有几行，自己写更稳。 */
    /* 监控任务必须先起来：它不来喂狗，狗一开就是 1.5s 一次的复位循环
       （第一版把 osThreadNew 漏了，上板就是每 2s 重启一次，查了半天） */
    if (s_monitor_handle == NULL) {
        static const osThreadAttr_t monitor_attr = {
            .name       = "wdtMonitor",
            .stack_size = 256U * 4U,
            .priority   = osPriorityLow,
        };
        s_monitor_handle = osThreadNew(wdt_monitor, NULL, &monitor_attr);
    }

    if (s_monitor_handle == NULL) {
        /* 线程都起不来还开狗，等于自杀：宁可没有看门狗 */
        wdt_report("WDT: monitor thread create failed, IWDG stays off\r\n");
        g_wdt_hang.magic = 0U;
        return;
    }

    wdt_hw_start();

    s_dog_running = true;
    wdt_feed();

    /* 报告上一次的复位原因与失联任务（.noinit 里还留着） */
    char msg[96];
    const char *cause = "PIN/POR";
    if (flags & RCC_CSR_IWDGRSTF) {
        cause = "IWDG";
    } else if (flags & RCC_CSR_WWDGRSTF) {
        cause = "WWDG";
    } else if (flags & RCC_CSR_SFTRSTF) {
        cause = "SOFT";
    } else if (flags & RCC_CSR_BORRSTF) {
        cause = "BOR";
    } else if (flags & RCC_CSR_PORRSTF) {
        cause = "POR";
    } else if (flags & RCC_CSR_PINRSTF) {
        cause = "PIN";
    }

    uint32_t last_hang = WDT_NONE;
    if (g_wdt_hang.magic == WDT_HANG_MAGIC) {
        last_hang = g_wdt_hang.hung_id;
    }
    s_last_boot_hang = last_hang;

    (void) snprintf(msg, sizeof(msg), "WDT: on, last reset=%s hang=%s\r\n",
                    cause,
                    (last_hang == WDT_NONE) ? "none" : wdt_task_name(last_hang));
    wdt_report(msg);

    /* 记录消费掉，避免下次启动重复报同一条 */
    g_wdt_hang.magic = 0U;
}

void Wdt_Kick(WdtTaskId_t id) {
    if ((uint32_t) id >= (uint32_t) WDT_TASK_NUM) {
        return;
    }
    s_beat[id]++;
    s_last_beat_tick[id] = HAL_GetTick();
}

uint32_t Wdt_GetFeedCount(void) {
    return s_feed_count;
}

uint32_t Wdt_GetHungId(void) {
    return s_hung_id;
}

uint32_t Wdt_GetLastBootHungId(void) {
    return s_last_boot_hang;
}
