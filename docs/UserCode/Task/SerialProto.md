# SerialProto（SerialProto.c）

> 组件文档 | 代码行数：220 | 最后核对：`bd51f29`

## 一、总作用

上位机协议的**编解码层**：把字节流拆成一帧帧 `ProtoFrame_t`（找帧头、查长度、CRC 校验、粘包/分帧/误码重同步），以及把命令 + 序号 + 负载组装成带 CRC 的帧交给 [SerialLink](SerialLink.md)。同一个文件被**两套固件共用**：用 `BOOTLOADER` 宏切换投递方式——应用侧投递到 `SerialReqQueueHandle` 由 [SerialCoreTask](SerialCoreTask.md) 处理，bootloader 侧直接回调 `Boot_Proto_OnFrame`（单线程，不起队列）。帧格式见 `SerialCoreTask.h:8-16`。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `SerialProto_Feed(LinkId_t, const uint8_t *, uint32_t)` | 函数 | `SerialCoreTask.h:188` | 字节流入口，**可在中断中调用**；每条链路独立重组 |
| `SerialProto_Send(LinkId_t, uint8_t cmd, uint8_t seq, const uint8_t *, uint16_t)` | 函数 | `SerialCoreTask.h:189` | 组帧并发送，**仅任务上下文**（用静态 `s_tx`） |
| `Boot_Proto_OnFrame(const ProtoFrame_t *)` | 函数（bootloader 提供） | `SerialProto.c:22` 的 extern、`Bootloader/boot_proto.c:179` 定义 | `BOOTLOADER` 编译时每帧直接回调这里 |

跨文件可见的全局变量：无。重组器 `s_asm[LINK_NUM]` 与发送缓冲 `s_tx[PROTO_FRAME_MAX]` 都是 static。

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static uint16_t proto_crc16(const uint8_t *data, uint32_t len)` | `SerialProto.c:64` | CRC16-CCITT-FALSE（poly 0x1021，初值 0xFFFF），256 项查表；覆盖 `LEN_L ... DATA` 末尾 |
| `static void proto_drop_first(ProtoAssembler_t *a)` | `SerialProto.c:83` | 丢缓冲区首个字节并 `memmove` 前移，用于帧头误判 / 长度非法 / CRC 失败后的重同步 |
| `void SerialProto_Feed(LinkId_t link, const uint8_t *data, uint32_t len)` | `SerialProto.c:93` | 追加新字节 → 循环找 `A5 5A` → 校验 LEN ≤ 512 → 等整帧到齐 → CRC 通过后填 `ProtoFrame_t` 投递（应用：`osMessageQueuePut` 超时 0；boot：`Boot_Proto_OnFrame`）→ 移除已处理帧继续循环 |
| `void SerialProto_Send(LinkId_t link, uint8_t cmd, uint8_t seq, const uint8_t *data, uint16_t len)` | `SerialProto.c:191` | 填 `s_tx`：`A5 5A LEN CMD SEQ DATA CRC`，链路非法或 `len > 512` 直接返回，最后交 `SerialLink_Send`（boot：`Boot_Usb_Send`，只支持 LINK_USB） |

## 四、依赖关系

- 依赖：`SerialCoreTask.h`（`ProtoFrame_t`、`PROTO_*`、`ser_get_u16` / `ser_put_u16`）、[SerialLink](SerialLink.md)（`SerialLink_Send`）；应用侧另有 `os_handles.h`（`SerialReqQueueHandle`）
- 被依赖：[SerialLink](SerialLink.md)（`SerialLink_UsbRx` / `bt_rx_drain` 调 `Feed`）、[SerialCoreTask](SerialCoreTask.md)（`Serial_ReplyStatus` 调 `Send`）、[boot_proto](../../Bootloader/boot_proto.md)（`Boot_Proto_Poll` 调 `Feed`、`reply` 调 `Send`）

## 五、约束与陷阱

### 5.1 帧格式

```
A5 5A | LEN_L LEN_H | CMD | SEQ | DATA[LEN] | CRC_L CRC_H        （全部小端）
```

| 偏移 | 字段 | 长度 | 说明 |
|---|---|---|---|
| 0-1 | SOF | 2 | 固定 `A5 5A`（`PROTO_SOF0` / `PROTO_SOF1`） |
| 2-3 | LEN | 2 | 负载长度，0 ~ 512；**不含** 6 字节帧头与 2 字节 CRC |
| 4 | CMD | 1 | 命令字，见 [SerialCoreTask](SerialCoreTask.md) §5.1 |
| 5 | SEQ | 1 | 序号，应答原样返回 |
| 6.. | DATA | LEN | 负载 |
| 末 2 | CRC | 2 | 小端，CRC16-CCITT-FALSE，覆盖 `LEN_L ... DATA 末尾`（即 `&buf[2]` 起 `LEN+4` 字节） |

整帧最大 `PROTO_FRAME_MAX = 520` 字节。上位机实现完全等价：`V7上位机/protocol.py` 的 `build_frame` 与 `FrameParser`。

- **应答**：CMD / SEQ 原样返回，`DATA[0]` = `ProtoStatus_t`，`DATA[1..]` 是数据；应答总是从请求进来的那条链路发出（`req->link` 字段）。
- **粘包/分帧/乱码**都是同一条代码路径：缓冲区里只要有完整合法帧就切出去，剩下的继续留着等下一批字节；任何非法（长度超限、CRC 错）只丢 1 字节重同步（`SerialProto.c:145/159`），而不是丢整帧——这样主机发坏了一个字节，后续好帧仍能被找到。
- **无帧头时**只保留末字节若是 `A5` 的那一个字节（`SerialProto.c:126-131`），其余丢弃。

### 5.2 硬约束

- **`SerialProto_Feed` 在中断上下文执行**，内部只允许 `memcpy/memmove` + `osMessageQueuePut(..., 0)`；**禁止**在里面做文件/Flash/阻塞操作。每链路的重组缓冲是 `PROTO_FRAME_MAX = 520` 字节（`s_asm[2].buf`，共约 1 KB 静态 SRAM）。
- **投递超时必须是 0**（`SerialProto.c:179`），中断里不能阻塞；队列满时帧被**丢弃且不报错**。
- **每链路独立重组器**：`s_asm[LINK_NUM]` 以 `LinkId_t` 为下标（`SerialProto.c:79`），因此 `LINK_USB=0`、`LINK_BT=1` 的顺序不能改，`LINK_NUM` 必须留在枚举最后。
- **半帧积压清空**：若 `a->len + len > 520` 直接 `a->len = 0`（`SerialProto.c:105-107`），此时即使缓冲区里有一个合法帧开头也会被一起丢掉——这是为了防溢出做的取舍。一次喂入超过 520 字节时只保留**最新的** 520 字节（`SerialProto.c:101-104`），蓝牙 DMA 一次灌入超过一条应答时要注意。
- **`SerialProto_Send` 使用静态 `s_tx`，只能任务上下文串行调用**（`SerialProto.c:80` 注释）。它依赖 [SerialLink](SerialLink.md) 的阻塞发送语义（返回前缓冲不被复用）：`SerialLink_Send` 返回后 `s_tx` 才能被下一帧覆盖。
- **bootloader 编译差异**：`BOOTLOADER` 下帧结构体是 `static ProtoFrame_t frame`（放静态区，bootloader 栈很小），且 `Send` **只支持 `LINK_USB`**，其余链路静默不发送（`SerialProto.c:212-216`）。
- `SerialProto_Send` 只做 `len > PROTO_MAX_PAYLOAD` 拦截，**不校验 `cmd`**；发什么命令全部由上层决定。

## 六、待确认

- 上位机 `FrameParser` 在缓冲超过 4096 字节时只保留最后 1024 字节（防御性丢弃），固件侧没有对应逻辑，两者在异常洪水场景下单侧行为不一致，不影响正常一问一答。
- CRC 表是硬编码 256 项常量表（`SerialProto.c:29-62`），**改多项式要同时改表和上位机 `protocol.py` 的 `_make_crc_table`**。
