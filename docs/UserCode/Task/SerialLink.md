# SerialLink（SerialLink.c）

> 组件文档 | 代码行数：210 | 最后核对：`bd51f29`

## 一、总作用

物理链路层：把协议层组好的字节块从 USB CDC 或 USART3（蓝牙）发出去，并把两条链路收到的字节交给 [SerialProto](SerialProto.md) 组帧。USB 侧发送是「登记 `CDC_Transmit_FS` 指针 → 轮询等 `TxState` 清零」的阻塞式；蓝牙侧是「DMA1_Stream1 循环接收 + IDLE 中断切包」收、「TXE/TC 中断逐字节」发、任务阻塞在信号量上。它还负责运行时改写 USART3 波特率（`CMD_SYS_BT_BAUD` 的落地处）。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `SerialLink_Init(void)` | 函数 | `SerialCoreTask.h:128` | 建蓝牙 TX 完成信号量 + 启动 USART3 的 DMA 循环接收与 IDLE 中断 |
| `SerialLink_Send(LinkId_t, const uint8_t *, uint16_t)` | 函数 | `SerialCoreTask.h:129` | 按链路分派发送，返回实际发出的字节数，0 表示失败 |
| `SerialLink_UsbRx(const uint8_t *, uint32_t)` | 函数 | `SerialCoreTask.h:130` | **USB 中断中调用**，转 `SerialProto_Feed(LINK_USB, ...)`；调用者是 `USB_DEVICE/App/usbd_cdc_if.c:265` 的 `CDC_Receive_FS` |
| `SerialLink_GetBtBaud(void)` | 函数 | `SerialCoreTask.h:131` | 返回当前蓝牙波特率（默认 115200） |
| `SerialLink_SetBtBaud(uint32_t baud)` | 函数 | `SerialCoreTask.h:132` | 直接写 `USART3->BRR` 改波特率，并同步 `huart3.Init.BaudRate` |
| `USART3_IRQHandler(void)` | 中断 | `SerialLink.c:250` | USART3 中断入口：IDLE/错误清标志 → `bt_rx_drain()` 收包；TXE/TC 驱动发送。另有 `DMA1_Stream1_IRQHandler`（`SerialLink.c:161`）维护 DMA 写指针，见三、

跨文件可见的全局变量：无（`s_bt_ring`、`s_bt_baud`、`s_bt_tx_*`、`s_bt_tx_sem` 全是文件私有 static）。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t link_send_usb(const uint8_t *data, uint16_t len)` | `SerialLink.c:31` | 循环等 `CDC_TransmitBusy()` 为假才提交，提交后再等 `TxState` 清零；起点与终点各 200ms 超时，超时返回 0；成功返回 len |
| `void SerialLink_UsbRx(const uint8_t *data, uint32_t len)` | `SerialLink.c:54` | 把 USB OUT 端点收到的字节喂给 `SerialProto_Feed(LINK_USB, ...)` |
| `static void bt_rx_drain_ndtr(uint32_t ndtr)` | `SerialLink.c:97` | 由 `pos = 512 - NDTR` 算出绝对写计数 `total = s_bt_base_abs + pos - (s_bt_half ? 256 : 0)`，与上次已喂的 `s_bt_rd_abs` 相减得新增长度；超过一圈时先 `s_bt_overflow += delta - 512` 再只喂最近 512 字节。真正喂数据的是 `bt_feed_abs()`（`SerialLink.c:80`，绕回时拆成「尾部+头部」两段）；`static void bt_rx_drain(void)`（`SerialLink.c:123`）只是 `bt_rx_drain_ndtr(DMA1_Stream1->NDTR)` 的包装 |
| `static void bt_rx_start(void)` | `SerialLink.c:128` | 手写寄存器配置 DMA1_Stream1：PAR = `USART3->DR`、M0AR = `s_bt_ring`、NDTR = 512、通道 4、MINC + CIRC + **HTIE + TCIE**；先清零 `s_bt_base_abs/s_bt_rd_abs/s_bt_half/s_bt_overflow` 再开 DMA；置 `CR3.DMAR`、`CR1.IDLEIE|PEIE`，USART3 与 DMA1_Stream1 的 NVIC 优先级都是 6 |
| `void DMA1_Stream1_IRQHandler(void)` | `SerialLink.c:161` | HT/TC 中断维护写指针：先读 `DMA1->LISR`，任一标志就写 `DMA1->LIFCR` 清掉 HT/TC/TE/DME/FE 全部五个；ht 事件 → `base += 256; half = 1`，tc 事件 → `base += 256; half = 0`，然后 `bt_rx_drain()` |
| `static uint16_t link_send_bt(const uint8_t *data, uint16_t len)` | `SerialLink.c:185` | 登记 `s_bt_tx_ptr/len/pos`、置 `s_bt_tx_busy=1`、开 TXEIE；阻塞等信号量 1000ms，超时关中断清 busy 返回 0 |
| `uint32_t SerialLink_GetBtBaud(void)` | `SerialLink.c:208` | 返回 `s_bt_baud` |
| `void SerialLink_SetBtBaud(uint32_t baud)` | `SerialLink.c:212` | 范围 1200~921600 校验后按 `(PCLK1 + baud/2)/baud` 算 BRR（OVER8 = 0，最小 16），直接写 `USART3->BRR` |
| `void SerialLink_Init(void)` | `SerialLink.c:229` | 只在首次创建 `s_bt_tx_sem`（计数 1、初值 0），再 `bt_rx_start()` |
| `uint16_t SerialLink_Send(LinkId_t link, const uint8_t *data, uint16_t len)` | `SerialLink.c:236` | 空指针/零长/非法链路返回 0，否则转 `link_send_usb` 或 `link_send_bt` |
| `void USART3_IRQHandler(void)` | `SerialLink.c:250` | 读 SR；有 IDLE/ORE/FE/NE/PE 就读 DR 清标志，IDLE 时 `bt_rx_drain()`；TXEIE 时逐字节写 DR，写完后切到 TCIE；TC 时关 TCIE 并 `osSemaphoreRelease(s_bt_tx_sem)` |

## 四、依赖关系

- 依赖：HAL/CMSIS（`USART3`、`DMA1_Stream1`、`huart3`、`HAL_RCC_GetPCLK1Freq`）、USB 中间件（`CDC_Transmit_FS` / `CDC_TransmitBusy`，`USB_DEVICE/App/usbd_cdc_if.c:284/322`）、CMSIS-RTOS2（信号量与 `osDelay`）、[SerialProto](SerialProto.md)（`SerialProto_Feed`）
- 被依赖：[SerialProto](SerialProto.md)（`SerialProto_Send` 的最后一步）、[SerialCoreTask](SerialCoreTask.md)（`Serial_Init`、波特率读写）

## 五、约束与陷阱

- **USART3 中断优先级必须 ≥ 5**（`SerialLink.c:62`，`USART3_IRQ_PRIO = 6`），因为中断里要调 `osSemaphoreRelease`；`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` 为 5（`Core/Inc/FreeRTOSConfig.h:154`），数值小于 5 会触发 FreeRTOS 断言。USB 侧 `CDC_Receive_FS` 同样在中断里调 `SerialProto_Feed` → `osMessageQueuePut`，其 NVIC 优先级也必须 ≥ 5。
- **USB 发送缓冲区不能复用**：`CDC_Transmit_FS` 只登记指针（`USB_DEVICE/App/usbd_cdc_if.c:292`），数据由 USB 中断异步发出，所以 `link_send_usb` 必须等到 `TxState` 清零才返回（`SerialLink.c:34-45`）。协议层的 `s_tx`（`SerialProto.c:80`）正是靠这个约定才不需要双缓冲；`SerialLink_Send` 返回前**禁止**改动入参缓冲。
- **USB 超时 200ms、蓝牙 1000ms**（`SerialLink.c:29/60`）。USB 未连接时每次应答最多空转 200ms，而 SerialCoreTask 是最高优先级线程——断线时设备会明显卡顿；好在函数内用 `osDelay(1)` 让出 CPU，不会把系统锁死。
- **`s_bt_tx_busy` 是非原子软件门**（`SerialLink.c:186-204`）：「检查 busy → 置 busy」之间如果被另一个发送者打断，两个任务会共用同一组 `s_bt_tx_*`。目前只有 SerialCoreTask 往蓝牙发，**新增任何蓝牙发送方都要自己加锁**。
- **蓝牙接收环形缓冲 512 字节**（`SerialLink.c:66`），DMA 循环模式下若消费者跑不赢写指针，最老的数据会被覆盖；现在这种情况不再静默：丢弃量计入 `s_bt_overflow`（`SerialLink.c:97-121`）。正常情况下 HT/TC 每 256 字节就会触发一次 drain，单次丢包很难发生。
- **DMA1_Stream1 被独占**：`bt_rx_start` 直接 `DMA1_Stream1->CR = 0` 后忙等 `EN` 清零、`DMA1->LIFCR = 0x00000FC0` 清 Stream1 全部标志（`SerialLink.c:133-140`），其它外设不能占用该流。
- **`SerialLink_SetBtBaud` 绕开 `HAL_UART_Init`**（`SerialLink.c:212`）：重新初始化 UART 会重配引脚并清掉 `CR3.DMAR`，蓝牙接收会停；因此只改 `BRR`。代价是 `huart3.Init.BaudRate` 要**手工同步**，否则后续任何人调 `HAL_UART_Init(&huart3, ...)` 又会按旧值覆盖。该方法假设 `OVER8 = 0`。
- **改蓝牙波特率之前必须先把三件事做完**：①这次波特率要掉电保存（`SerialCoreTask.c:162` 写入 `0:/btcfg.bin`）；②应答已发出（`osDelay(50)`）；③蓝牙模块本身也改成同一个值。`SerialLink_SetBtBaud` **只改 MCU 侧**，模块不同步就再也连不上，只能靠 USB 再改回来。
- `SerialLink_Init` 不管 USB：USB 在 `InitTask.c:66` 的 `MX_USB_DEVICE_Init()` 里已经启动，本函数只负责蓝牙。

## 六、待确认

- `USART3_IRQHandler` 里 TXE 的处理没检查 `s_bt_tx_busy`，只检查 `TXEIE` 位；`link_send_bt` 在超时分支会关 `TXEIE|TCIE` 并清 busy，但发送指针仍指向调用方缓冲，若调用方在超时后立即复用该缓冲，且 TCIE 恰好还挂起一次，存在极小概率读到脏数据。
- 「两次 drain 之间 DMA 恰好写满一圈」已由绝对计数解决（上板自检：rd=100/300/522/1034/1600，overflow=0/0/54），但 `s_bt_overflow` 目前**无任何读者**，只能用调试器看；它是判断「蓝牙链路丢包」的唯一线索，建议后续在 `CMD_SYS_INFO` 或诊断页暴露。
- `link_send_usb` 在 `CDC_Transmit_FS` 返回 `USBD_FAIL` 时也会重试到 200ms 超时，没有区分「USB 未枚举」和「暂时忙」。
