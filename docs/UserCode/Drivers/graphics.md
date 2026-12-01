# graphics（graphics.c / graphics.h）

> 组件文档 | 代码行数：998 | 最后核对：`bd51f29`

## 一、总作用

软件绘图原语层：所有图元（点/线/矩形/圆/椭圆/三角/图片/字符串）都在这里用窗口 + DMA 的方式刷到 ST7789 上，
同时负责"外部 Flash 里的字库与图片按需读取"——字模带 LRU 缓存，字体/图片文件句柄常驻。
它**只在 LcdFlushTask 线程里执行**（见 `UserCode/Task/LcdFlushTask.c:27-31` 的说明），上层通过 [lcd_draw_api](lcd_draw_api.md) 的命令队列异步进入这里。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `GFX_ClearScreen(uint16_t color)` | 函数 | `graphics.h:12` | 全屏填充（DMA 分块） |
| `GFX_DrawPixel(uint16_t x, uint16_t y, uint16_t color)` | 函数 | `graphics.h:15` | 单点：设窗口 + 写 1 个数据字 |
| `GFX_DrawLine(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)` | 函数 | `graphics.h:18` | 水平/垂直走快速填充，斜线走 Bresenham |
| `GFX_DrawDottedLine(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint16_t interval, uint16_t dot_num)` | 函数 | `graphics.h:21` | 浮点参数化虚线 |
| `GFX_DrawRect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint8_t is_filled)` | 函数 | `graphics.h:25` | 实心 = 一次窗口填充；空心 = 四条线 |
| `GFX_DrawRoundRect(uint16_t x, uint16_t y, uint16_t x_end, uint16_t y_end, uint16_t r, uint16_t color, uint8_t is_filled)` | 函数 | `graphics.h:29` | 实心版四角带 alpha 抗锯齿（需读屏），空心版 Bresenham 圆弧 |
| `GFX_DrawCircle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color, uint8_t is_filled)` | 函数 | `graphics.h:33` | 实心按行 `sqrt` 填充，空心中点圆算法 |
| `GFX_DrawEllipse(uint16_t x0, uint16_t y0, uint16_t a, uint16_t b, uint16_t color, uint8_t is_filled)` | 函数 | `graphics.h:37` | 实心按行填，空心两段判别式 |
| `GFX_DrawIsoscelesTriangle(uint16_t x0, uint16_t y0, uint16_t direction, uint16_t height, uint16_t color)` | 函数 | `graphics.h:40` | 逐行画水平线并裁剪到屏幕 |
| `GFX_DrawImage(const ImageInfo* pic, uint16_t x, uint16_t y)` | 函数 | `graphics.h:43` | 从 `pic->path` 打开文件，按行分块 DMA 刷图 |
| `GFX_DrawString(uint16_t x, uint16_t y, const char* str, const FontInfo* font, uint16_t ftColor, uint16_t bgColor, int8_t spacing)` | 函数 | `graphics.h:45` | UTF-8 逐字取模、灰度查表混色、逐字 DMA |
| `GFX_RequestCacheInvalidate(void)` | 函数 | `graphics.h:49` | 上层（上位机改文件后）请求失效，只置标志 |
| `GFX_CacheInvalidateDone(void)` | 函数 | `graphics.h:50` | 查询失效是否已经真正执行 |
| `GFX_ServiceCacheInvalidate(void)` | 函数 | `graphics.h:51` | 真正关闭 10 个常驻文件、清空字模缓存，只能由 LcdFlushTask 调用 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static FIL *gfx_file_get(const char *path)` | `graphics.c:64` | 10 槽常驻文件缓存（LRU），命中只更新 `stamp`；未命中关最旧槽再 `f_open`；打开失败时先把全部槽关掉再重试一次（应对 FATFS `FF_FS_LOCK=16` 被占满） |
| `__STATIC_FORCEINLINE fast_fill_uint16(uint16_t *dst, uint16_t val, uint32_t count)` | `graphics.c:107` | 8 路展开填充，**只填 `count/8*8` 个**，余数由调用者负责 |
| `static LCD_FillWindow(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)` | `graphics.c:125` | 复用 `pixel_flush_buf` 填满 1600 像素 → `LCD_SET_WINDOWS` → 按 1600 像素一页 `LCD_FLUSH_DMA`，余数单独刷 |
| `GFX_ClearScreen(uint16_t color)` | `graphics.c:149` | `LCD_FillWindow(0,0,319,239,color)`（坐标写死 319x239） |
| `GFX_DrawPixel(uint16_t x, uint16_t y, uint16_t color)` | `graphics.c:155` | `LCD_SetPoint` + `LCD_WR_DATA`，同步一次 FSMC 写 |
| `GFX_DrawLine(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)` | `graphics.c:162` | `x1==x2 || y1==y2` 时走 `LCD_FillWindow`（要求传入顺序已归一），否则 Bresenham 逐点 |
| `GFX_DrawDottedLine(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint16_t interval, uint16_t dot_num)` | `graphics.c:190` | `sqrt` 求长度与单位向量，按"`dot_num` 个连续点 + `interval` 间隔"循环逐点画 |
| `GFX_DrawRect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint8_t is_filled)` | `graphics.c:233` | 实心直接填充；空心画 上/右/左/下 四条线 |
| `static inline alpha_blend_565(uint16_t fg, uint16_t bg, uint8_t alpha_0255)` | `graphics.c:244` | RGB565 三通道 8 位内插 + 四舍五入 |
| `GFX_DrawRoundRect(uint16_t x, uint16_t y, uint16_t x_end, uint16_t y_end, uint16_t r, uint16_t color, uint8_t is_filled)` | `graphics.c:264` | 半径钳到 `min(w,h)/2`，r==0 退化为矩形；实心：中竖条 + 上下横条 + 四角逐行 `dx` 递减的 `LCD_FillWindow`，圆弧外侧 1~2 像素用 `LCD_ReadPoint` 取背景做 alpha 混合；空心：4 条边 + 4 段 Bresenham 圆弧 |
| `GFX_DrawCircle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color, uint8_t is_filled)` | `graphics.c:510` | 实心：每行 `x=sqrt(r²-y²)` 填一条横线；空心：中点圆八对称 |
| `GFX_DrawEllipse(uint16_t x0, uint16_t y0, uint16_t a, uint16_t b, uint16_t color, uint8_t is_filled)` | `graphics.c:551` | 实心：每行 `a*sqrt(1-y²/b²)` 并做 `draw_y < LCD_LINE_COUNT` 检查；空心：两段椭圆判别式 |
| `GFX_DrawIsoscelesTriangle(uint16_t x0, uint16_t y0, uint16_t direction, uint16_t height, uint16_t color)` | `graphics.c:621` | direction 0 上/1 右/2 下/3 左，逐行算端点后裁剪到 320x240 再 `GFX_DrawLine` |
| `GFX_DrawImage(const ImageInfo *pic, uint16_t x, uint16_t y)` | `graphics.c:649` | `f_open(pic->path)` + 校验 `f_size == w*h*2`（RGB565 裸数据）→ 以 `pixel_flush_buf` 为缓冲按整行切块 → 每块 `LCD_SET_WINDOWS` + `LCD_FLUSH_DMA` → `f_close`；**不常驻句柄** |
| `static inline uint8_t get_utf8_len(const char *str)` | `graphics.c:706` | 按首字节判断 1~4 字节 UTF-8 |
| `static int16_t find_char_index(const FontInfo *font, const char *string)` | `graphics.c:721` | 线性查 `font->font_map`（每项 4 字节），先比首字节再 `memcmp`，返回字模序号，找不到返回 -1 |
| `static inline uint8_t get_dot_effective_width(const FontInfo *font)` | `graphics.c:735` | 小数点只占 `font_width*6/10+1` 列 |
| `static void gfx_blend_lut_prepare(uint16_t ftColor, uint16_t bgColor)` | `graphics.c:740` | 对当前前景/背景色预生成 256 项灰阶→RGB565 查表，颜色不变时直接复用 |
| `static void gfx_glyph_remove(uint8_t idx)` | `graphics.c:762` | 淘汰字模：`memmove` 前移后面的数据避免碎片，并修正其它项的 `offset` |
| `static const uint8_t *gfx_glyph_get(const FontInfo *font, uint16_t index)` | `graphics.c:783` | 32 项 / 8KB 字模 LRU：命中返回池内地址；未命中按需淘汰后 `f_lseek(index*size)` + `f_read(size)` 从外部 Flash 读入 |
| `static void gfx_draw_glyph(const FontInfo *font, uint16_t index, uint16_t x, uint16_t y, uint8_t is_dot)` | `graphics.c:823` | 灰度逐行查 `blend_lut` 写成 RGB565 进 `pixel_flush_buf`，再一次 `LCD_SET_WINDOWS`+DMA |
| `GFX_DrawString(uint16_t x, uint16_t y, const char *str, const FontInfo *font,` `uint16_t ftColor, uint16_t bgColor, int8_t spacing)` | `graphics.c:854` | 校验字模尺寸 ≤ `GFX_FLUSH_PIXELS`、字体文件可打开 → 准备混色表 → 逐 UTF-8 字符取模绘制 → 正间距时用背景色补一列 → 游标 += 字宽 + spacing；未收录字符按 0.7 倍字宽留白 |
| `GFX_RequestCacheInvalidate(void)` | `graphics.c:914` | 置 `s_gfx_invalid_req=1, s_gfx_invalid_done=0` |
| `GFX_CacheInvalidateDone(void)` | `graphics.c:919` | 返回 `s_gfx_invalid_done` |
| `GFX_ServiceCacheInvalidate(void)` | `graphics.c:923` | 关全部常驻文件、清字模缓存与混色表、复位 stamp；由 `LcdFlushTask.c:49` 在队列 20ms 空转时调用 |

## 四、依赖关系

- 依赖：[ST7789](ST7789.md)（`LCD_SET_WINDOWS`/`LCD_FLUSH_DMA`/`LCD_WR_DATA`/`LCD_SetPoint`/`LCD_ReadPoint`）、[font](font.md)（`FontInfo`）、[images](images.md)（`ImageInfo`）、[Flash](Flash.md)→FATFS（`f_open/f_read/f_lseek/f_close`）、`LCD_DMA_Cplt_SemHandle`
- 被依赖：`UserCode/Task/LcdFlushTask.c:59-117`（唯一调用方）、`UserCode/Task/InitTask.c:74-100`（初始化失败页直接调用）、`UserCode/Gui/*`（经 lcd_draw_api 间接）

## 五、约束与陷阱

- **只能在 LcdFlushTask 线程执行**：所有图元共用唯一的 `pixel_flush_buf`（`graphics.c:57`）、唯一 DMA 通道与唯一文件缓存；`InitTask` 阶段的直接调用发生在刷屏任务启动之前，是唯一例外。
- **共享静态资源清单**（改代码前必须知道）：`pixel_flush_buf[1600]`=`GFX_FLUSH_PIXELS`、文件槽 10（`GFX_FILE_CACHE_NUM`）、字模表 32 项 / 8KB（`GFX_GLYPH_CACHE_ENTRIES`/`GFX_GLYPH_CACHE_BYTES`）、混色表 256 项。
- **单字模尺寸上限**：`font_width*font_height <= GFX_FLUSH_PIXELS(1600)`，超过直接不画（`graphics.c:833/859`）——32x50=1600 是恰好卡满的最大字库。
- **图片单行字节数上限**：`pic->width*2` 不得大于 `sizeof(pixel_flush_buf)`=3200 字节，即宽 ≤1600；超过时 `GFX_DrawImage` 静默返回（`graphics.c:671-674`）。`GFX_IMAGE_MAX_BYTES`=1024 只是"优先按 1KB 切块"的目标值，实际会被抬到"至少一行"。
- **字体常驻、图片不常驻**：字库文件句柄走 `gfx_file_get` 的 10 槽 LRU 常驻（`graphics.c:805`），图片走局部 `static FIL image_fil`（`graphics.c:658`）每次开关。FATFS 总打开文件数上限 `FF_FS_LOCK=16`（`FATFS/ffconf.h:60`），图形层已占 10 个，参数文件/OTA/文件服务只能用剩下 6 个左右。
- **路径必须来自常量字符串**：`gfx_file_get` 只存指针不拷贝（`graphics.c:98`），传栈上的临时路径会导致后续 `strcmp` 读到垃圾。所有 `FontInfo/``ImageInfo` 定义在 `.c` 里用字面量初始化，符合要求。
- **文件头注释与实际加载方式对照**：`font.h:6/13`、`images.h:7/13` 注释写的是 `0:/fonts/...`，实际 `font.c`/`ui_fonts.c`/`images.c` 全部使用 `0:/font/...`（例如 `font.c:23` `"0:/font/DIN_Medium32x50.bin"`、`images.c:44` `"0:/images/dy.bin"`）。以**代码里的路径为准**，资源目录 `图片与字体/font`、`图片与字体/images` 与之对应。
- **字库是"外部 Flash 按需加载"，不是编译进固件**：`.c` 文件里只有 4 字节一组的查找表（UTF-8 首 3 字节 + 0），灰度字模全部在外部 Flash（W25Q256/128）的 FATFS 里，按 `index * width * height` 偏移 seek 读取。
- **颜色与背景**：`blend_lut` 以"每个像素都不透明"为前提做灰度插值，`bgColor` 只用于混合与字间距补色，不做"透明不画"；需要透明效果必须用图片而不是文字。
- **抗锯齿有读屏开销**：`GFX_DrawRoundRect` 实心分支每行最多 2 次 `LCD_ReadPoint`（一次读屏会改 0x3A/0x2A/0x2B 寄存器），高频重绘的界面（如 DPS 波形区）避免用它做背景。
- **`LCD_FillWindow` 不做边界裁剪**：`(x2-x1+1)*(y2-y1+1)` 与窗口地址都直接下发，坐标越界会刷到屏幕外甚至回绕。只有 `GFX_DrawIsoscelesTriangle` 自己做了裁剪。
- **`fast_fill_uint16` 会漏掉 `count % 8` 个像素**：目前只在 `LCD_FillWindow` 里以 `block=1600`（8 的倍数）调用，是安全的；改动调用方式必须补余数。

## 六、待确认

- 2026-12-01（P0-02）已修复：`br` 改为 `GFX_DrawImage` / `gfx_glyph_get` 的局部变量；所有 FATFS 序列（`gfx_file_get` 的句柄淘汰、字模 `f_lseek+f_read`、`GFX_DrawImage` 全程、`GFX_ServiceCacheInvalidate`）都包在 `FsGuard_Take/Give` 里，见 docs/UserCode/Utils/fs_guard.md。
- `GFX_DrawDottedLine` 的 `interval`/`dot_num` 单位是"像素"，`lcd_draw_dotted_line` 的注释只写了"间隔/点数"，调用方需按像素理解。
- `graphics.c:150` 的 `GFX_ClearScreen` 把坐标写死为 319/239，与 `LCD_COLUMN_COUNT/LCD_LINE_COUNT` 重复定义，换屏要同时改两处。
