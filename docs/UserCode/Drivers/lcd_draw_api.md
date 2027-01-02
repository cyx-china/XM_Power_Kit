# lcd_draw_api（lcd_draw_api.c / lcd_draw_api.h）

> 组件文档 | 代码行数：337 | 最后核对：`bd51f29`

## 一、总作用

GUI 与各 APP 的唯一绘图层接口：把每个"画什么"打包成一条 `GFX_DrawCommand_t` 命令丢进 `LcdMsgQueue`，
由 LcdFlushTask 按入队顺序调用 [graphics](graphics.md) 真正绘制。它解决两个问题：
① 绘制与业务任务解耦（业务任务不等 DMA）；② 用**16 块静态命令池**替代原来的双重 `pvPortMalloc`，避免堆碎片。
唯一的同步接口是 `lcd_draw_data`——它阻塞到本轮 DMA 完成，让调用者可以安全复用数据缓冲。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `lcd_draw_clear_screen(uint16_t color)` | 函数 | `lcd_draw_api.h:15` | 入队 `CLEAR_SCREEN` |
| `lcd_draw_pixel(uint16_t x, uint16_t y, uint16_t color)` | 函数 | `lcd_draw_api.h:23` | 入队 `DRAW_PIXEL` |
| `lcd_draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)` | 函数 | `lcd_draw_api.h:30` | 入队 `DRAW_LINE` |
| `lcd_draw_dotted_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint16_t interval, uint16_t dot_num)` | 函数 | `lcd_draw_api.h:37` | 入队 `DRAW_DOTTED_LINE`（interval/dot_num → param1/param2，单位像素） |
| `lcd_draw_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint8_t is_filled)` | 函数 | `lcd_draw_api.h:45` | 入队 `DRAW_RECT` |
| `lcd_draw_round_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t r, uint16_t color, uint8_t is_filled)` | 函数 | `lcd_draw_api.h:53` | 入队 `DRAW_ROUND_RECT`（r → param1） |
| `lcd_draw_circle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color, uint8_t is_filled)` | 函数 | `lcd_draw_api.h:61` | 入队 `DRAW_CIRCLE`（r → param1） |
| `lcd_draw_ellipse(uint16_t x0, uint16_t y0, uint16_t a, uint16_t b, uint16_t color, uint8_t is_filled)` | 函数 | `lcd_draw_api.h:68` | 入队 `DRAW_ELLIPSE`（a/b → param1/param2） |
| `lcd_draw_image(uint16_t x, uint16_t y, const ImageInfo* image)` | 函数 | `lcd_draw_api.h:76` | 入队 `DRAW_IMAGE`，只存 `ImageInfo*` 指针 |
| `lcd_draw_string(uint16_t x, uint16_t y, const char* str, const FontInfo* font, uint16_t ft_color, uint16_t bg_color, int8_t spacing)` | 函数 | `lcd_draw_api.h:83` | 入队 `DRAW_STRING`，字符串**拷贝**进命令块；ft/bg/spacing → color/param1/param2 |
| `lcd_draw_data(uint16_t x0,uint16_t y0,uint16_t x1,uint16_t y1,uint16_t *data,uint16_t len)` | 函数 | `lcd_draw_api.h:87` | 入队 `DRAW_DATA` 并**阻塞等待本次 DMA 完成**（≤1s），`len` 为像素数 |
| `lcd_draw_IsoscelesTriangle(uint16_t x,uint16_t y,Triangle_Direction_e direction,uint16_t hight,uint16_t color)` | 函数 | `lcd_draw_api.h:89` | 入队 `DRAW_IsoscelesTriangle`（hight → param1，direction → param2） |
| `LcdDraw_InitPool(void)` | 函数 | `lcd_draw_api.h:94` | 建空闲队列并把 16 块全部放入，**必须在 `osKernelStart()` 之前调用**（`Core/Src/freertos.c:332`） |
| `LcdDraw_ReleaseMsg(refresh_msg_t* msg)` | 函数 | `lcd_draw_api.h:100` | 把静态池块还回空闲队列，只由 LcdFlushTask 调用 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `LcdDraw_InitPool(void)` | `lcd_draw_api.c:33` | 幂等：`lcd_cmd_free_queue` 已存在则直接返回；否则 `osMessageQueueNew(16, sizeof(LcdCmdBlock_t*))` 并塞入 16 个块地址 |
| `LcdDraw_ReleaseMsg(refresh_msg_t* msg)` | `lcd_draw_api.c:52` | 用 `offsetof(LcdCmdBlock_t,msg)` 从成员反推出块首地址，put 回空闲队列 |
| `static lcd_draw_send_cmd(LcdFlushType flush_type, uint32_t start_point, uint32_t end_point,` `uint16_t color, uint8_t is_filled, uint16_t param1, uint16_t param2,` `const ImageInfo* image, const FontInfo* font, const char* str)` | `lcd_draw_api.c:61` | 取池块（最多等 `LCD_CMD_WAIT_MS`=100ms）→ 填 `GFX_DrawCommand_t` → `DRAW_STRING` 时把字符串截断到 47 字节拷进块内 → 填 `refresh_msg_t`（`msg_mem/cmd_mem` 置 NULL 表示静态块）→ `osMessageQueuePut(LcdMsgQueueHandle)`；入队失败把块退回池 |
| `lcd_draw_clear_screen(uint16_t color)` | `lcd_draw_api.c:129` | `send_cmd(CLEAR_SCREEN, 0, 0, color, ...)` |
| `lcd_draw_pixel(uint16_t x, uint16_t y, uint16_t color)` | `lcd_draw_api.c:134` | `COORD(x,y)` 打包进 `start_point` |
| `lcd_draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)` | `lcd_draw_api.c:139` | 起终点各打包成 `(x<<16) | y` |
| `lcd_draw_dotted_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,` `uint16_t color, uint16_t interval, uint16_t dot_num)` | `lcd_draw_api.c:144` | interval → param1、dot_num → param2 |
| `lcd_draw_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,` `uint16_t color, uint8_t is_filled)` | `lcd_draw_api.c:151` | is_filled 直接映射 |
| `lcd_draw_round_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,` `uint16_t r, uint16_t color, uint8_t is_filled)` | `lcd_draw_api.c:158` | r → param1 |
| `lcd_draw_circle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color, uint8_t is_filled)` | `lcd_draw_api.c:165` | r → param1 |
| `lcd_draw_ellipse(uint16_t x0, uint16_t y0, uint16_t a, uint16_t b,` `uint16_t color, uint8_t is_filled)` | `lcd_draw_api.c:170` | a → param1、b → param2 |
| `lcd_draw_image(uint16_t x, uint16_t y, const ImageInfo* image)` | `lcd_draw_api.c:176` | 只保存指针，不拷贝图片数据 |
| `lcd_draw_string(uint16_t x, uint16_t y, const char* str,` `const FontInfo* font, uint16_t ft_color,uint16_t bg_color, int8_t spacing)` | `lcd_draw_api.c:181` | ft_color → color、bg_color → param1、spacing → param2（int8 → uint16 有符号扩展，负数间距合法） |
| `lcd_draw_data(uint16_t x0,uint16_t y0,uint16_t x1,uint16_t y1,uint16_t *data,uint16_t len)` | `lcd_draw_api.c:193` | 先空读一次 `DrawData_Done_SemHandle` 清残留 → 把 `data` 指针拆成 param1(高 16 位)/param2(低 16 位)、`len` 放 color → 入队 → `osSemaphoreAcquire(DrawData_Done_SemHandle, 1000)` |
| `lcd_draw_IsoscelesTriangle(uint16_t x,uint16_t y,Triangle_Direction_e direction,uint16_t hight,uint16_t color)` | `lcd_draw_api.c:215` | hight → param1、direction → param2 |

### `GFX_DrawCommand_t` 字段的实际用法（对照 `UserTask.h:81-92` 与 `LcdFlushTask.c` 的分发）

| 字段 | 类型 | 含义 | 各 `flush_type` 下的实际取值 |
|---|---|---|---|
| `flush_type` | `LcdFlushType` | 图元种类 | `CLEAR_SCREEN/DRAW_PIXEL/DRAW_LINE/DRAW_DOTTED_LINE/DRAW_RECT/DRAW_ROUND_RECT/DRAW_CIRCLE/DRAW_ELLIPSE/DRAW_IMAGE/DRAW_STRING/DRAW_DATA/DRAW_IsoscelesTriangle`（`UserTask.h:65-78`，`LcdFlushTask.c:59-118` 按它 switch） |
| `start_point` | `uint32_t` | `(x<<16)|y` 打包的起点 | 所有图元；`DRAW_DATA` 时是窗口左上角 |
| `end_point` | `uint32_t` | 同格式的终点 | `DRAW_LINE/DOTTED_LINE/RECT/ROUND_RECT/DRAW_DATA`；其余为 0 |
| `color` | `uint16_t` | RGB565 前景色 | 图元颜色；`DRAW_STRING` 是字色；**`DRAW_DATA` 里是像素个数 `len`**（`lcd_draw_api.c:203` → `LcdFlushTask.c:108`） |
| `is_filled` | `uint8_t` | 是否实心 | `RECT/ROUND_RECT/CIRCLE/ELLIPSE` |
| `param1` | `uint16_t` | 可变参数 1 | `DOTTED_LINE`=interval、`ROUND_RECT/CIRCLE`=r、`ELLIPSE`=a、`STRING`=背景色、`DATA`=数据指针高 16 位、`IsoscelesTriangle`=hight |
| `param2` | `uint16_t` | 可变参数 2 | `DOTTED_LINE`=dot_num、`ELLIPSE`=b、`STRING`=spacing、`DATA`=数据指针低 16 位、`IsoscelesTriangle`=direction |
| `image` | `const ImageInfo*` | 图片描述 | 仅 `DRAW_IMAGE` |
| `font` | `const FontInfo*` | 字库描述 | 仅 `DRAW_STRING` |
| `str` | `const char*` | 字符串 | 仅 `DRAW_STRING`，指向**命令块自带的 48 字节缓冲** |

## 四、依赖关系

- 依赖：`LcdMsgQueueHandle`（深度 48，`Core/Src/freertos.c:318`）、`refresh_msg_t`/`GFX_DrawCommand_t`/`LcdFlushType`（`UserCode/Task/UserTask.h:65-101`）、`DrawData_Done_SemHandle`（由 `LcdFlushTask.c:42` 在任务启动时创建）
- 被依赖：GUI（`UserCode/Gui/gui_*.c`）与全部 APP（`DpsCoreTask`/`DpsGraph`/`DsoCoreTask`/`AwgTask`/`DmmCoreTask`/`PdTask`/`CalibrateTask` 及 `Algorithm/calibrate/*`）

## 五、约束与陷阱

- **`lcd_draw_data` 是唯一同步接口**：它等的是"本次 DMA 传输完成的确认"，最长 1s（`lcd_draw_api.c:210`），返回时数据缓冲才能复用；`DpsGraph.c:480` 与 `DsoCoreTask.c:746-747` 都靠这个保证。**不能在 `LcdFlushTask` 自身或更高优先级的任务里调用**（会自等）。
- **`lcd_draw_data` 的 `len` 上限是 16 位**：`len` 存在 `color` 字段里，最大 65535 像素；`data` 指针被拆成两个 16 位字段，地址必须 < 4GB（F407 满足）。
- **命令池只有 16 块、每块 48 字节字符串缓冲**：池耗尽时等待 100ms 后返回 `osErrorNoMemory` 并**丢弃该图元**（`lcd_draw_api.c:78-80`）。字符串超过 47 字节会被静默截断（`lcd_draw_api.c:101-105`）。
- **调用方必须检查返回值**：所有 `lcd_draw_*` 返回 `osStatus_t`，失败表示"这次没画"，界面会出现残影。
- **`DRAW_IMAGE` 只保存 `ImageInfo*` 指针**：传入的 `ImageInfo` 必须是常量（`images.c` 里的 `const`）或至少活到绘制完成，栈上临时对象是错的。
- **`spacing` 的类型**：`lcd_draw_string` 的 `int8_t spacing` 被强转进 `uint16_t`，`LcdFlushTask.c:101` 再作为 `int8_t` 传回 `GFX_DrawString`，负间距（字符重叠）是支持的用法。
- **队列深度关系**：`LcdMsgQueue` 48 ≥ 池块 16，所以"put 队列"永远成功，失败只可能来自"取不到空闲块"这个方向，代码里的回滚分支（`lcd_draw_api.c:119-121`）实际是保险丝。
- **`LcdDraw_InitPool` 必须先于任意 `lcd_draw_*`**：未初始化时 `lcd_cmd_free_queue==NULL`，所有调用直接返回 `osError`（`lcd_draw_api.c:73-75`）。工程里在 `freertos.c:332`（`MX_FREERTOS_Init` 内、`osKernelStart` 之前）调用。

## 六、待确认

- `refresh_msg_t` 仍保留 `msg_mem`/`cmd_mem` 两个字段，是动态分配的遗留（现恒为 NULL）；`LcdFlushTask.c:54` 的 `draw_command == NULL` 分支同理已成死代码。
- `lcd_draw_IsoscelesTriangle` 的参数名 `hight` 拼写有误（应为 height），头文件与实现一致，改名字要两边同改。
- `lcd_draw_api.c:187-191` 的注释说明"只用于 DSO 刷波形"，但现在 `DpsGraph` 也在用，注释已过时。
