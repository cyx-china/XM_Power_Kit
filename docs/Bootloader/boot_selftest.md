# boot_selftest（boot_selftest.c）

> 组件文档 | 代码行数：202 | 最后核对：`bd51f29`

## 一、总作用

维护模式下的**六项硬件自检 + 按键扫描**：时钟、外部 Flash、文件系统、配置文件、传感器、应用固件，逐项给出结论并画到屏上。它同时管理"自检结果数据"（`g_boot_items[6]`）与"按键初值"两件事。
它是操作员进入维护模式后**第一眼看到的东西**：哪一项红，就知道设备坏在哪一层，不必接调试器。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `g_boot_items[BOOT_ITEM_NUM]` | 全局数组 | `Inc/boot.h:294` | 六项自检的标签、文本值与状态，界面与协议共用 |
| `Boot_Item_Set` | 函数 | `Inc/boot.h:296` | 只改数据不刷屏 |
| `Boot_SelfTest_Begin` | 函数 | `Inc/boot.h:297` | 六项全部复位为等待状态 |
| `Boot_SelfTest_Paint` | 函数 | `Inc/boot.h:298` | 把当前六项画到屏上 |
| `Boot_SelfTest_Run` | 函数 | `Inc/boot.h:299` | 执行六项检查（参数：文件系统是否可用、是否刚格式化、出厂初始化标志），返回是否全部通过 |
| `Boot_SelfTest_AllOk` | 函数 | `Inc/boot.h:300` | 只查数据不看屏幕 |
| `Boot_Key_Init` | 函数 | `Inc/boot.h:314` | 键位配置，必须在上电早期调用 |
| `Boot_Key_Pressed` | 函数 | `Inc/boot.h:315` | 任意键是否按下（低有效） |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `static void text_copy(char *dst, const char *src)` | `boot_selftest.c:23` | 截断拷贝，最多写 19 字节加结束符 |
| `static void u32_text(char *dst, uint32_t v)` | `boot_selftest.c:35` | 无符号整数转十进制字符串 |
| `void Boot_Item_Set(uint8_t index, uint8_t state, const char *value)` | `boot_selftest.c:63` | 越界保护后写入 `g_boot_items[index]` 的状态与值，**不刷屏** |
| `void Boot_SelfTest_Begin(void)` | `boot_selftest.c:75` | 六项状态全部置 `BOOT_ITEM_PENDING`，值清空 |
| `void Boot_SelfTest_Paint(void)` | `boot_selftest.c:83` | 逐行调用 [boot_ui](boot_ui.md) 的 `Boot_Ui_Item` 绘制 |
| `bool Boot_SelfTest_Run(bool fs_ok, bool did_format, uint8_t prov_flags)` | `boot_selftest.c:98` | 见下方六项说明，返回值语义是"除应用固件外是否全部通过" |
| `bool Boot_SelfTest_AllOk(void)` | `boot_selftest.c:170` | 六项全部为 `BOOT_ITEM_OK` 才返回 true（**包含应用固件项**） |
| `void Boot_Key_Init(void)` | `boot_selftest.c:183` | PB12/PB13/PB14/PB15/PE4 配为上拉输入（必须走 `Boot_Gpio_Input`，推挽输出读不到外部电平） |
| `bool Boot_Key_Pressed(void)` | `boot_selftest.c:193` | 五个键中**任意一个**为低电平即返回 true |

### 六项检查的判定标准

| 序号 | 项目 | 通过条件 | 显示文本 |
|---|---|---|---|
| 0 | 时钟 | `SystemCoreClock / 1000000` 不小于 100 | 例如 `168 MHz` |
| 1 | 外部 Flash | `Boot_Flash_Size() / 1048576` 大于 0 | 例如 `32 MB`；否则"失败" |
| 2 | 文件系统 | 挂载或格式化成功 | "已格式化" 或"已挂载"；否则"失败" |
| 3 | 配置文件 | `f_stat(0:/uparam.bin)` 成功 | "已创建"（本次新建）或"就绪"（原本就有）；stat 失败则"失败" |
| 4 | 传感器 | `Boot_I2c_Probe()` 应答数不小于 3 | "3/3"；否则"n/3" 并标红 |
| 5 | 应用固件 | `Boot_App_Valid()` | "有效" 或"无" |

## 四、依赖关系

- 依赖：`SystemCoreClock`（[boot_main](boot_main.md)）、[boot_flash](boot_flash.md)、[boot_fs](boot_fs.md)、[boot_storage](boot_storage.md)（`uparam.bin` 的创建标志）、[boot_i2c](boot_i2c.md)、[boot_app](boot_app.md)、[boot_ui](boot_ui.md)
- 被依赖：[boot_main](boot_main.md)（维护模式主流程）、[boot_proto](boot_proto.md)（`SYS_INFO` 回报自检摘要）

## 五、约束与陷阱

- **按键必须走 `Boot_Gpio_Input` 的"上拉输入"**（`boot_selftest.c:183-192`）：[boot_main](boot_main.md) 的 `Boot_Gpio_Setup` 默认把引脚配成推挽输出，直接读会读到输出锁存值（恒高或恒低）。这决定了"按键进入维护模式"能不能用，别改成裸写 `MODER`。
- **`Boot_Key_Pressed` 是"任意键"语义**（`boot_selftest.c:193-201`）：五个键各自对应不同功能，但进入维护模式的条件是"任意一个"——这是有意的容错设计，现场不必记住按哪个键。改判据时要保持这一语义。
- **`Boot_SelfTest_AllOk` 包含"应用固件"项**（`boot_selftest.c:170-180`）：遍历六项，任何一项不是 OK 就返回假，因此**没有应用时它永远为假**。所以**不能用它决定"是否允许升级"**，只能用来显示；`Boot_SelfTest_Run` 的返回值来源于它，同样带有这个语义。
- **`Boot_Item_Set` 只改数据不刷屏**：若在 `Boot_SelfTest_Run` 之后忘了调 `Boot_SelfTest_Paint`，屏上会保留旧的"等待"状态。当前流程是"先 Paint 再 Run 再 Paint"。
- **配置项只要文件存在就算通过**：不校验内容长度、不校验 62 个参数是否可读。文件被截断或内容错乱时自检依然绿，真正的读取失败要到应用里才暴露。
- **传感器项影响"全部通过"但不影响跳转**：三个器件缺一个，界面显示红字，但设备仍会正常引导应用。二者是独立策略，见 [_OVERVIEW](_OVERVIEW.md)。
- **自检会写 Flash**：第 4 项在 `uparam.bin` 缺失时会创建文件——**自检不是只读操作**。格式化不在这里做：它由 [boot_main](boot_main.md) 第 6 段在挂载前决定（P0-08 起只有「卷里没有文件系统」才自动格式化），自检只把 `did_format` 结果画出来。
- **`0:/uparam.bin` 缺失会让每次开机都停在 8 秒倒计时**：应用自 P0-03 起改用 `0:/uparam.a` / `0:/uparam.b` 双槽，但本项仍只认这个裸文件。应用侧已把它当兼容镜像，每次落盘同步、启动时按内容补写（`param_write_mirror` / `param_mirror_sync`，见 `docs/_constraints_system.md` 第 37 条）。若设备里烧的是更老的 bootloader（还会要求 `0:/uparam.ck` CRC 旁文件、`0:/uparam.bak` 备份），本项对 P0-03 之后的应用**永远失败**——用仓库 `build/Release/Bootloader/XM_Power_Kit_Boot.hex`（P0-08 后 44844 B）重烧 `0x08000000` 即可。

## 六、待确认

- 五个按键（PB12~PB15、PE4）在原理图上的实际丝印与功能分配未在代码里注释，需查原理图确认"哪一个是恢复键"。
- 时钟项阈值 `100 MHz` 是"够快就行"的经验下界；若将来允许降频运行（例如省电模式），此阈值需要复核。
- 是否应把"应用固件"项从 `Boot_SelfTest_AllOk` 中排除，需产品侧决定（当前包含）。
