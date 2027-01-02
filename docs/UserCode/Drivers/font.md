# font（fonts/font.c / font.h / fonts/ui_fonts.c / ui_fonts.h）

> 组件文档 | 代码行数：914 | 最后核对：2027-01-01（工作区，基线 06a2962）

## 一、总作用

所有字库的**描述表**：每个 `FontInfo` 记录字宽、字高、字模个数、字模文件在外部 Flash 的路径，以及一张"UTF-8 编码 → 字模序号"的查找表。
字模本身**不在固件里**，灰度点阵以 raw 格式存放在外部 Flash 的 FATFS（`0:/font/*.bin`），由 [graphics](graphics.md) 按 `序号 × 字宽 × 字高` 偏移 seek 读取。
`font.c` 是历史字库（DIN/雅黑/JetBrainsMono 等，APP 用），`ui_fonts.c` 是自研 GUI 用的三个字库。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `FontInfo` | 结构体类型 | `font.h:9-15` | `font_width`/`font_height`(uint8) + `font_num`(uint16) + `path[48]` + `font_map`(每项 4 字节) |
| `FONT_PATH_MAX` = 48 | 宏 | `font.h:6` | 路径缓冲长度（注释写 `0:/fonts/...`，实际代码用 `0:/font/...`） |
| `font_map_xxx[][4]` | 常量数组 | `font.c` 各段 | 每项 `{UTF-8 首字节, 第2, 第3, 0x00}`，ASCII 只占首字节 |
| `DIN_Medium32x50` / `yahei16x20` / `JetBrainsMono16x22` / `ScreenMatrix20x28` / `JetBrainsMono14x18` / `KaiTi16x20` / `YPLXT18x18` / `yahei18x18` / `yahei20x20` / `yahei16x16` / `DIN_Medium32x48` / `JetBrainsMono10x14` / `yahei12x12` / `MapleMono9x12` / `yahei24x24` / `NotoMono10x14` / `Mono5x7` / `pd_text` | 全局常量 | `font.h:20-37` | 18 套字库，详见第三节 |
| `ui_text` / `ui_title` / `ui_mono` | 全局常量 | `ui_fonts.h:14-16` | 自研 GUI 的三个字库，详见第三节 |

## 三、目录（字库清单）

| 字库 | 定义位置 | 尺寸 | 字数 | 字模文件 | 用途/字符集 |
|---|---|---|---|---|---|
| `DIN_Medium32x50` | `font.c:19` | 32x50 | 11 | `0:/font/DIN_Medium32x50.bin` | 数字 1-0 + `.`，大号数值显示（恰好占满 1600 像素缓冲） |
| `yahei16x20` | `font.c:52` | 16x20 | 17 | `0:/font/yahei16x20.bin` | 数字 + `.`/`%`/`V`/`A`/`C`/`D`/`Ω`（`CE A9`） |
| `JetBrainsMono16x22` | `font.c:73` | 16x22 | 5 | `0:/font/JetBrainsMono16x22.bin` | V A W K Ω |
| `ScreenMatrix20x28` | `font.c:95` | 20x28 | 11 | `0:/font/ScreenMatrix20x28.bin` | 点阵数字 + `.` |
| `JetBrainsMono14x18` | `font.c:147` | 14x18 | 39 | `0:/font/JetBrainsMono14x18.bin` | A-Z + 数字 + `Ω▶|` |
| `KaiTi16x20` | `font.c:176` | 16x20 | 19 | `0:/font/KaiTi16x20.bin` | 少量汉字 |
| `YPLXT18x18` | `font.c:191` | 18x18 | 4 | `0:/font/YPLXT18x18.bin` | 4 个符号 |
| `yahei18x18` | `font.c:227` | 18x18 | 25 | `0:/font/yahei18x18.bin` | 数字/单位 |
| `yahei20x20` | `font.c:258` | 20x20 | 20 | `0:/font/yahei20x20.bin` | 数字/单位 |
| `yahei16x16` | `font.c:473` | 16x16 | 203 | `0:/font/yahei16x16.bin` | **含汉字**，初始化自检页等通用文字（`InitTask.c:76-100`） |
| `DIN_Medium32x48` | `font.c:501` | 32x48 | 15 | `0:/font/DIN_Medium32x48.bin` | `1234567890.+-OL`，比 32x50 矮 2 行 |
| `JetBrainsMono10x14` | `font.c:574` | 10x14 | 61 | `0:/font/JetBrainsMono10x14.bin` | ASCII 全 + 少数符号 |
| `yahei12x12` | `font.c:597` | 12x12 | 11 | `0:/font/yahei12x12.bin` | 小号数字 |
| `MapleMono9x12` | `font.c:626` | 9x12 | 17 | `0:/font/MapleMono9x12.bin` | 小号 ASCII |
| `yahei24x24` | `font.c:645` | 24x24 | 7 | `0:/font/yahei24x24.bin` | 少量汉字（标题） |
| `NotoMono10x14` | `font.c:673` | 10x14 | 16 | `0:/font/NotoMono10x14.bin` | 16 个字符 |
| `Mono5x7` | `font.c:717` | 5x7 | 32 | `0:/font/Mono5x7.bin` | `0123456789.VAWmk` + 追加 `MXINGRS-~` + `TFP+sun`；DPS 曲线当前值小标签、DSO 叠层（VMAX/VMIN/VAVG/VRMS/TR/TF/+PW/-PW，时间单位 ns/us/ms/s） |
| `pd_text` | `font.c:762` | 16x16 | 134 | `0:/font/pd_text.bin` | PD APP 专用：ASCII + 界面汉字（`PdTask.c:68`） |
| `ui_text` | `ui_fonts.c:55` | 16x20 | 200 | `0:/font/ui_text.bin` | GUI 正文：ASCII 0x20~0x7E + `‰↑、万于交京件介传余使保信入全关准出分剩动参取号含启器回图在地块堆备复失存定容小屏左已幕度开恒息感扌执换数断时显校比波流消温源满现用电百确示系统编置群岛翻自色蜂行表认设译败转输还进速部量铃长闭音风默？` |
| `ui_title` | `ui_fonts.c:62` | 16x28 | 11 | `0:/font/ui_title.bin` | 标题 "XM Power Kit" 用到的 11 个字符 |
| `ui_mono` | `ui_fonts.c:90` | 9x16 | 95 | `0:/font/ui_mono.bin` | 版本号/网址/QQ 等 ASCII |

## 四、依赖关系

- 依赖：无（只含 `stdint.h`）；实际读取在 [graphics](graphics.md) 的 `gfx_glyph_get`
- 被依赖：[graphics](graphics.md)、[lcd_draw_api](lcd_draw_api.md)（`DRAW_STRING` 命令携带 `FontInfo*`）、GUI 与各 APP（`lcd_draw_string(..., &yahei16x16, ...)` 之类）

## 五、约束与陷阱

- **字模是"外部 Flash 按需加载"，不编译进固件**：`font.c`/`ui_fonts.c` 里**只有 4 字节/项的查找表**，灰度点阵全在 `.bin` 文件里。因此：① 系统红屏/白屏没字 = FLASH 或 FATFS 坏了（`InitTask.c:74` 明确说明）；② 改字库不用改固件，换 `.bin` 文件即可；③ 升级固件时字库文件的排布不能动。
- **`font_num` 必须严格等于查找表项数**：`find_char_index` 以 `font->font_num` 为循环上限（`graphics.c:725`），写大了会越界读到相邻数组。例如 `ui_text` 声明 200（`ui_fonts.c:55`），而表格实际是 95 个 ASCII + 105 个汉字 = 200 项，刚好对齐。
- **`font_map` 每项固定 4 字节**：`{b0,b1,b2,0}`，UTF-8 最多 3 字节（本工程没有 4 字节表情符号）；`find_char_index` 用 `get_utf8_len` 得到长度后只 `memcmp len-1` 字节，**第 4 字节必须为 0**，否则 `strcmp` 风格的比较会错位。
- **字模尺寸预算**：`font_width*font_height <= 1600`（`graphics.c:833/859`），32x50 已卡满；新增更大字号必须同步调大 `GFX_FLUSH_PIXELS`（会吃掉 RAM）。
- **每个 `FontInfo.path` 都必须是编译期常量字符串**：`graphics.c:98` 的文件缓存只存指针；同时 **每个字库文件都会单独占一个常驻文件槽**（10 槽），一屏同时用超过 10 种字库+图片会把字库反复换出，性能骤降。
- **文件路径前缀是 `0:/font/`**：`font.h:6/13` 的注释写的是 `0:/fonts/`，**以 `font.c`/`ui_fonts.c` 里的实际字符串为准**；资源源文件在 `图片与字体/font/`。
- **字模文件必须按序号严格排列**：读取偏移是 `index * width * height`（`graphics.c:807`），`.bin` 中第 i 个字模必须对应查找表第 i 项；`图片与字体/font/*.txt` 是同目录的字符序列说明（如 `DIN_Medium32x48.txt` 内容 `1234567890.+-OL`，与 `font.c:501` 的 15 项一致）。
- **`Mono5x7` 追加字形必须同时更新外部 Flash 字模**：原 16 项的顺序和索引 0..15 不变；追加 `M/X/I/N/G/R/S/-/~`（索引 16..24，DSO 电压标签/负号/触轨）与 `T/F/P/+/s/u/n`（索引 25..31，时间标签/符号与 ns/us/ms/s 单位），后 `font_num=32`，`font.c:682-723`（`font_num` 在 `font.c:720`）；`图片与字体/font/Mono5x7.bin` 为 1120 B（32×35 B，旧版 875 B）。只刷应用固件而不更新设备 `0:/font/Mono5x7.bin` 时，新字形（标签字母/符号、时间单位、负号、`~`）的 `gfx_glyph_get` 会因读取不足而返回 NULL，文字缺字但不影响旧 16 项。生成器 `图片与字体/字体/Mono5x7_gen.py` 会同时写 `图片与字体/font/` 与 `图片与字体/字体/bin/`。
- **小数点特殊处理**：`.` 只画左 `width*6/10+1` 列（`graphics.c:735`），字库里的 `.` 字模应当靠左绘制。
- **`pd_text` 与 `yahei16x16` 都是 16x16 但字符集不同**，混用会导致部分汉字画不出来（未收录字符只留白不报错，见 `graphics.c:879-880`）。

## 六、待确认

- `font.c:31` 注释写"yahei字体18号"，实际字库是 16x20，注释过期。
- `图片与字体/font` 下还有 `acme_regular_24.bin`/`acme_regular_26.bin` 两个文件，固件里没有对应的 `FontInfo`，疑似废弃资源。
- `ui_fonts.h:15` 注释"标题 'XM Power Kit'"但 `ui_title` 只有 11 个字符（X M space P K e i o r t w），不含全部字母，确认为"部分字符集"。
