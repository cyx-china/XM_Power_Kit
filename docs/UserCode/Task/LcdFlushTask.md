# LcdFlushTask（LcdFlushTask.c / UserTask.h）

> 组件文档 | 代码行数：128 | 最后核对：`bd51f29`

## 一、总作用

它是整机唯一的"画笔"：所有界面（自研 GUI 与各 APP）都不直接碰 ST7789，而是通过 `lcd_draw_*` 把绘制命令放进 `LcdMsgQueueHandle`，由本任务按入队顺序取出、分派给 `graphics.c` 的图元函数（内部做窗口设置 + DMA）或 ST7789 的 DMA 批量刷屏，画完把静态池块还回去。

它还承担两个额外职责：为 `lcd_draw_data()` 提供"本次 DMA 已完成"的完成信号量；在队列空闲（20 ms 超时）时调用 `GFX_ServiceCacheInvalidate()` 处理字库/图片缓存失效请求。

任务句柄在 `Core/Src/freertos.c:77`，属性在 `Core/Src/freertos.c:78`（`512*4` = 2048 byte 栈，`osPriorityHigh1`——高于所有 APP 任务、低于 InitTask/SensorTask），由 `Core/Src/freertos.c:343` 创建。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_LcdFlushTask` | 函数 | `LcdFlushTask.c:36` | 任务主体，懒创建完成信号量后进入消费循环 |
| `DrawData_Done_SemHandle` | 全局 `osSemaphoreId_t` | `LcdFlushTask.c:34` / `UserTask.h:112` | `DRAW_DATA` 完成信号量；**计数上限 1，且不在 `MX_FREERTOS_Init` 里创建**，由本任务第一行懒创建 |
| `LcdMsgQueueHandle` | 队列句柄（外部定义） | `os_handles.h:54` / `freertos.c:318` | 深度 48、元素为 `refresh_msg_t*` 指针 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_LcdFlushTask(void*)` | `LcdFlushTask.c:36` | `osSemaphoreNew(1, 0, NULL)` 建完成信号量 → 循环 `osMessageQueueGet(LcdMsgQueueHandle, &msg, NULL, 20)`；超时/空指针时跑缓存失效服务；否则按 `flush_type` 分派绘制 → `LcdDraw_ReleaseMsg(msg)` 归还池块 |

### 命令分派表（`LcdFlushTask.c:59`–`120`）

| `flush_type` | 行 | 实际调用 | 坐标来源 |
|---|---|---|---|
| `CLEAR_SCREEN` | `LcdFlushTask.c:60` | `GFX_ClearScreen(cmd->color)` | 无 |
| `DRAW_PIXEL` | `LcdFlushTask.c:63` | `GFX_DrawPixel` | `start_point >> 16` / `& 0xFFFF` |
| `DRAW_LINE` | `LcdFlushTask.c:66` | `GFX_DrawLine` | 起终点 |
| `DRAW_DOTTED_LINE` | `LcdFlushTask.c:70` | `GFX_DrawDottedLine` | 额外 `param1`=间隔、`param2`=点数 |
| `DRAW_RECT` | `LcdFlushTask.c:75` | `GFX_DrawRect`，`is_filled` 决定填充 | 起终点 |
| `DRAW_ROUND_RECT` | `LcdFlushTask.c:80` | `GFX_DrawRoundRect`，`param1`=圆角半径 | 起终点 |
| `DRAW_CIRCLE` | `LcdFlushTask.c:85` | `GFX_DrawCircle`，`param1`=半径 | 起点=圆心 |
| `DRAW_ELLIPSE` | `LcdFlushTask.c:89` | `GFX_DrawEllipse`，`param1`=a、`param2`=b | 起点=圆心 |
| `DRAW_IMAGE` | `LcdFlushTask.c:93` | `GFX_DrawImage`，`image` 为空则跳过 | 起点 |
| `DRAW_STRING` | `LcdFlushTask.c:98` | `GFX_DrawString`，`param1`=前景色以外…见下 | 起点 |
| `DRAW_DATA` | `LcdFlushTask.c:104` | `LCD_SET_WINDOWS` + `LCD_FLUSH_DMA(ptr, color)`，完成后释放 `DrawData_Done_SemHandle` | 起终点 + 地址拆分 |
| `DRAW_IsoscelesTriangle` | `LcdFlushTask.c:114` | `GFX_DrawIsoscelesTriangle(x, y, param2, param1, color)`（**方向在 param2、高在 param1**） | 起点=顶点 |
| `default` | `LcdFlushTask.c:118` | 忽略，但仍会归还池块 | — |

## 四、依赖关系

- 依赖：`graphics`（全部 `GFX_*` 图元）、`ST7789`（`LCD_SET_WINDOWS` / `LCD_FLUSH_DMA`）、`lcd_draw_api`（`LcdDraw_ReleaseMsg`、`LcdDraw_InitPool`）、`os_handles`。
- 被依赖：所有 GUI 页面与 APP（通过 `lcd_draw_*` 间接依赖）；`lcd_draw_api.c:195`–`210` 的 `lcd_draw_data()` 向本任务索取完成信号。

## 五、约束与陷阱

- **`DrawData_Done_SemHandle` 是"计数上限 1、初值 0"的信号量**（`LcdFlushTask.c:42`），语义是"一次传输完成"而不是资源池。`lcd_draw_data()` 在发送前先 `osSemaphoreAcquire(..., 0)` 清残留，再等待最多 1000 ms（`lcd_draw_api.c:195`、`209`）。任何新增的 `DRAW_DATA` 生产者都必须遵守同样的"先清后等"次序。
- 信号量由本任务创建而**不是** `MX_FREERTOS_Init` 创建，所以历史上存在"任务还没跑到第一行、别人已经 `lcd_draw_data()`"的窗口；当前所有 APP 都要等 InitTask 放行 PageSelectTask 才启动，天然晚于本任务，改动启动顺序时要留意。
- 本任务**不能在绘制函数里阻塞 I2C/Flash**：它独占渲染时序，一次慢调用就会拖住整个界面（`osPriorityHigh1` 意味着它会抢占所有 APP）。
- `GFX_ServiceCacheInvalidate()` 只在 `osMessageQueueGet` 超时或空指针时调用（`LcdFlushTask.c:48`–`51`），所以**界面持续满负荷刷新时字库/图片的失效请求不会被处理**，要等队列短暂空闲。
- `msg == NULL` 与 `msg->draw_command == NULL` 都走 `MEM_FREE`（`LcdFlushTask.c:54`–`55`、`123`–`127`）；**任何提前 `goto MEM_FREE` 的分支都必须保证 `msg` 已经归还**，否则 16 块静态池会逐次漏掉，最终 `lcd_draw_*` 全部超时丢帧。
- `DRAW_DATA` 的像素地址被拆成 `(param1 << 16) | param2`（`LcdFlushTask.c:107`）：`param1`（`uint16_t`）是地址高 16 位。`param2` 是 `uint16_t` 且用作低 16 位，这是"地址高半字"而非坐标。
- `DRAW_STRING` 调用签名是 `GFX_DrawString(x, y, str, font, color, param1, param2)`（`LcdFlushTask.c:100`–`101`），即 `param1`/`param2` 复用为"背景色 / 字间距"。`lcd_draw_string()` 传的是 `bg_color` 与 `spacing`（`lcd_draw_api.c:182`–`183`），不要按 `GFX_DrawCommand_t` 头注释里"半径/间隔"的语义去理解。
- 队列深度 48（`freertos.c:318`）、静态池 16 块（`lcd_draw_api.c:15`）：池块才是真正的背压点，队列深度只是余量。生产者池耗尽时最多等 `LCD_CMD_WAIT_MS = 100` ms 然后丢帧（`lcd_draw_api.c:18`）。
- 任务栈 2048 字节：`GFX_DrawString` 等函数内部若有较大局部数组，需要复核余量（CubeMX 默认 512 字 = 2 KB 是按渲染路径预留的）。

## 六、待确认

- `DRAW_IsoscelesTriangle` 的 `param2 → 方向`、`param1 → 高` 的参数顺序与其它图元"param1 在前"的习惯相反，容易在新增命令时传反。`lcd_draw_IsoscelesTriangle` 的签名是 `(x, y, direction, hight, color)`→`send_cmd(..., hight, direction, ...)`（`lcd_draw_api.c:222`），说明是刻意的，但注释没有说明原因。
- `LcdFlushTask.c:59` 的 `switch` 缩进层级异常（`case` 比 `switch` 多一层），不影响语义，属于格式问题。
