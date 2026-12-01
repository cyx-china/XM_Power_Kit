/**
******************************************************************************
  * @file           : SerialLink.c
  * @brief          : 通信链路层（USB CDC / USART3 蓝牙）
  * @date           : 2026/11/08
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * USB   : CDC 虚拟串口，接收回调在 USB 中断里，发送用 CDC_Transmit_FS 轮询等待空闲。
  * 蓝牙  : USART3（PB10/PB11，115200 8N1），DMA1_Stream1 循环接收 + HT/TC 双中断维护写指针 + 空闲中断切包；
  *         发送用 TXE 中断逐字节发送，发送期间任务阻塞在信号量上，不占用 CPU。
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  ******************************************************************************
  */

#include "SerialCoreTask.h"

#include <string.h>

#include "cmsis_os2.h"
#include "stm32f4xx_hal.h"
#include "usart.h"
#include "usbd_cdc_if.h"

/* ================================ USB CDC ================================ */
#define USB_TX_TIMEOUT_MS       200U

static uint16_t link_send_usb(const uint8_t *data, uint16_t len) {
    uint32_t t0 = osKernelGetTickCount();

    /* CDC_Transmit_FS 只登记缓冲区指针，数据由 USB 中断异步发出，
       必须等发送真正结束，调用方的缓冲区才能复用 */
    for (;;) {
        if (!CDC_TransmitBusy() && CDC_Transmit_FS((uint8_t *)data, len) == USBD_OK) {
            uint32_t t1 = osKernelGetTickCount();
            while (CDC_TransmitBusy()) {
                if ((uint32_t)(osKernelGetTickCount() - t1) > USB_TX_TIMEOUT_MS) {
                    return 0U;
                }
                osDelay(1U);
            }
            return len;
        }
        if ((uint32_t)(osKernelGetTickCount() - t0) > USB_TX_TIMEOUT_MS) {
            return 0U;              // USB 未连接或一直忙
        }
        osDelay(1U);
    }
}

void SerialLink_UsbRx(const uint8_t *data, uint32_t len) {
    SerialProto_Feed(LINK_USB, data, len);
}

/* ================================ 蓝牙 USART3 ================================ */
#define BT_RX_RING_SIZE         512U
#define BT_RX_HALF_SIZE         (BT_RX_RING_SIZE / 2U)
#define BT_TX_TIMEOUT_MS        1000U

#define USART3_IRQ_PRIO         6U      // 必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)
#define BT_DMA_IRQ_PRIO         6U      // 与 USART3 同优先级：两个中断互不嵌套，drain 不会被自己打断

static uint8_t           s_bt_ring[BT_RX_RING_SIZE] __attribute__((aligned(4)));
static volatile uint32_t s_bt_base_abs;               // 当前半区起点的绝对字节计数（HT/TC 边界累加）
static volatile uint32_t s_bt_rd_abs;                 // 已交给协议层的绝对字节计数
static volatile uint8_t  s_bt_half;                   // 0 = DMA 正在写前半 [0,256)，1 = 后半
static volatile uint32_t s_bt_overflow;               // 来不及取走而丢弃的字节数（诊断用）
static volatile uint32_t s_bt_baud = 115200U;

static volatile const uint8_t *s_bt_tx_ptr;
static volatile uint16_t s_bt_tx_len;
static volatile uint16_t s_bt_tx_pos;
static volatile uint8_t  s_bt_tx_busy;
static osSemaphoreId_t   s_bt_tx_sem;

/* 从绝对位置 start_abs 开始把 len 字节交给协议层（可跨环回点） */
static void bt_feed_abs(uint32_t start_abs, uint32_t len) {
    uint32_t start = start_abs % BT_RX_RING_SIZE;
    uint32_t first = BT_RX_RING_SIZE - start;

    if (first > len) {
        first = len;
    }
    SerialProto_Feed(LINK_BT, &s_bt_ring[start], first);
    if (len > first) {
        SerialProto_Feed(LINK_BT, &s_bt_ring[0], len - first);
    }
}

/* 把 DMA 环形缓冲里新增的字节交给协议层（中断上下文）
    绝对计数 = 半区起点 + 半区内偏移，半区靠 HT/TC 中断推进，所以“正好写满一整圈”
   （NDTR 回到初值、位置与上次相同）也能识别成 512 字节而不是 0 字节；
   真丢数据时计入 s_bt_overflow，不再静默丢弃。 */
static void bt_rx_drain_ndtr(uint32_t ndtr) {
    uint32_t pos = BT_RX_RING_SIZE - ndtr;
    uint32_t total;
    uint32_t delta;
    uint32_t start;

    if (pos >= BT_RX_RING_SIZE) {       // 环回瞬间的残值，归零处理
        pos = 0U;
    }
    total = s_bt_base_abs + pos - (s_bt_half ? BT_RX_HALF_SIZE : 0U);
    delta = total - s_bt_rd_abs;
    if (delta == 0U) {
        return;
    }

    if (delta > BT_RX_RING_SIZE) {      // 取走速度跟不上：丢最老的，保留最近一整圈
        s_bt_overflow += delta - BT_RX_RING_SIZE;
        start = total - BT_RX_RING_SIZE;
        delta = BT_RX_RING_SIZE;
    } else {
        start = s_bt_rd_abs;
    }
    bt_feed_abs(start, delta);
    s_bt_rd_abs = total;
}

static void bt_rx_drain(void) {
    bt_rx_drain_ndtr(DMA1_Stream1->NDTR);
}

/* 启动 USART3 的 DMA 循环接收（HT+TC 双中断 + 空闲中断切包） */
static void bt_rx_start(void) {
    __HAL_RCC_USART3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    DMA1_Stream1->CR = 0U;
    while ((DMA1_Stream1->CR & DMA_SxCR_EN) != 0U) {
        /* 等待 DMA 真正关闭 */
    }
    DMA1->LIFCR = 0x00000FC0U;                      // 清 Stream1 全部标志

    s_bt_base_abs = 0U;                             // 计数必须在开 DMA 之前清零
    s_bt_rd_abs   = 0U;
    s_bt_half     = 0U;
    s_bt_overflow = 0U;

    DMA1_Stream1->PAR  = (uint32_t)(&USART3->DR);
    DMA1_Stream1->M0AR = (uint32_t)s_bt_ring;
    DMA1_Stream1->NDTR = BT_RX_RING_SIZE;
    DMA1_Stream1->FCR  = 0U;
    DMA1_Stream1->CR   = (4U << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MINC | DMA_SxCR_CIRC |
                         DMA_SxCR_HTIE | DMA_SxCR_TCIE;
    DMA1_Stream1->CR  |= DMA_SxCR_EN;

    USART3->CR3 |= USART_CR3_DMAR;
    USART3->CR1 |= USART_CR1_IDLEIE | USART_CR1_PEIE;

    HAL_NVIC_SetPriority(USART3_IRQn, USART3_IRQ_PRIO, 0U);
    HAL_NVIC_EnableIRQ(USART3_IRQn);
    HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, BT_DMA_IRQ_PRIO, 0U);
    HAL_NVIC_EnableIRQ(DMA1_Stream1_IRQn);
}

/* HT / TC：DMA 正好写完一个半区，把半区起点往前推，顺便把已完成的部分交给协议层 */
void DMA1_Stream1_IRQHandler(void) {
    uint32_t lisr = DMA1->LISR;
    bool ht = (lisr & DMA_LISR_HTIF1) != 0U;
    bool tc = (lisr & DMA_LISR_TCIF1) != 0U;

    if ((lisr & (DMA_LISR_HTIF1 | DMA_LISR_TCIF1 | DMA_LISR_TEIF1 | DMA_LISR_DMEIF1 | DMA_LISR_FEIF1)) != 0U) {
        DMA1->LIFCR = DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTCIF1 | DMA_LIFCR_CTEIF1 |
                      DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1;
    }

    if (ht) {
        s_bt_base_abs += BT_RX_HALF_SIZE;
        s_bt_half = 1U;
    }
    if (tc) {
        s_bt_base_abs += BT_RX_HALF_SIZE;
        s_bt_half = 0U;
    }
    if (ht || tc) {
        bt_rx_drain();
    }
}

/* 发送：TXE 中断逐字节送出，完成后释放信号量 */
static uint16_t link_send_bt(const uint8_t *data, uint16_t len) {
    if (s_bt_tx_sem == NULL || s_bt_tx_busy != 0U) {
        return 0U;
    }

    (void)osSemaphoreAcquire(s_bt_tx_sem, 0U);      // 清掉可能残留的完成信号
    s_bt_tx_ptr = data;
    s_bt_tx_len = len;
    s_bt_tx_pos = 0U;
    s_bt_tx_busy = 1U;

    USART3->CR1 &= ~USART_CR1_TCIE;
    USART3->CR1 |= USART_CR1_TXEIE;                 // 触发第一个 TXE

    if (osSemaphoreAcquire(s_bt_tx_sem, BT_TX_TIMEOUT_MS) != osOK) {
        USART3->CR1 &= ~(USART_CR1_TXEIE | USART_CR1_TCIE);
        s_bt_tx_busy = 0U;
        return 0U;
    }
    s_bt_tx_busy = 0U;
    return len;
}

uint32_t SerialLink_GetBtBaud(void) {
    return s_bt_baud;
}

void SerialLink_SetBtBaud(uint32_t baud) {
    if (baud < 1200U || baud > 921600U) {
        return;
    }
    s_bt_baud = baud;

    /* 直接写 BRR（OVER8 = 0），避免 HAL_UART_Init 重新配置引脚并清掉 DMAR */
    uint32_t pclk = HAL_RCC_GetPCLK1Freq();
    uint32_t div  = (pclk + (baud / 2U)) / baud;
    if (div < 16U) {
        div = 16U;
    }
    USART3->BRR = (uint16_t)div;
    huart3.Init.BaudRate = baud;
}

/* ================================ 对外接口 ================================ */
void SerialLink_Init(void) {
    if (s_bt_tx_sem == NULL) {
        s_bt_tx_sem = osSemaphoreNew(1U, 0U, NULL);
    }
    bt_rx_start();
}

uint16_t SerialLink_Send(LinkId_t link, const uint8_t *data, uint16_t len) {
    if (data == NULL || len == 0U) {
        return 0U;
    }
    if (link == LINK_USB) {
        return link_send_usb(data, len);
    }
    if (link == LINK_BT) {
        return link_send_bt(data, len);
    }
    return 0U;
}

/* ================================ USART3 中断 ================================ */
void USART3_IRQHandler(void) {
    uint32_t sr = USART3->SR;

    /* ---- 接收：空闲 / 溢出 / 噪声 / 帧错误 ---- */
    if ((sr & (USART_SR_IDLE | USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) != 0U) {
        (void)USART3->DR;                           // 先读 SR 再读 DR，清 IDLE 与错误标志
        if ((sr & USART_SR_IDLE) != 0U) {
            bt_rx_drain();
        }
    }

    /* ---- 发送 ---- */
    if (((sr & USART_SR_TXE) != 0U) && ((USART3->CR1 & USART_CR1_TXEIE) != 0U)) {
        if (s_bt_tx_pos < s_bt_tx_len) {
            USART3->DR = s_bt_tx_ptr[s_bt_tx_pos];
            s_bt_tx_pos++;
        } else {
            USART3->CR1 &= ~USART_CR1_TXEIE;
            USART3->CR1 |= USART_CR1_TCIE;
        }
    }
    if (((sr & USART_SR_TC) != 0U) && ((USART3->CR1 & USART_CR1_TCIE) != 0U)) {
        USART3->CR1 &= ~USART_CR1_TCIE;
        if (s_bt_tx_sem != NULL) {
            (void)osSemaphoreRelease(s_bt_tx_sem);
        }
    }
}
