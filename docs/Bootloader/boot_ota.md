# boot_ota（boot_ota.c）

> 组件文档 | 代码行数：244 | 最后核对：本次 P0-12 提交

## 一、总作用

它是 OTA 的**开机决策器**：每次上电在 `Boot_Ota_Boot()` 里依次判断"应用写了升级/回滚请求吗 → 上次升级确认过吗 → 应用区还有效吗"，必要时把外部 Flash 上的升级包搬进内部 Flash。
它本身不做擦写，搬运交给 [boot_img](boot_img.md) 的 `Boot_Pkg_Load`/`Boot_Pkg_Flash`，状态记录交给 [boot_state](boot_state.md) 的 `Boot_State_Load`/`Boot_State_Save`。
与主固件之间**没有函数调用**，只通过 `0:/ota/` 下的 4 个文件与 `0x0800C000` 的状态记录交互（协议定义见 [boot.h](boot_h.md)，应用侧见 [OtaService](../UserCode/Task/OtaService.md)）。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Boot_Ota_Boot` | 函数 | `Inc/boot.h:130` | 开机决策入口，由 [boot_main](boot_main.md) 在 `g_boot_stage=6` 调用一次；返回时应用区可能已被换成"旧版本（回滚）"或"新版本（升级）" |
| `ROLLBACK_FAIL_LIMIT` | 宏 `3U` | `boot_ota.c:11` | 升级后连续 3 次启动都没拿到 BOOTOK 就自动回滚 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `void Boot_Ota_Boot(void)` | `boot_ota.c:151` | 三段式决策，见下方时序图。无返回值，失败通过屏幕提示体现 |
| `static bool read_req(boot_req_t *req)` | `boot_ota.c:13` | 打开 `REQ.BIN` 读 8 字节并校验 `crc`（标准或 legacy 两种算法任一成立）。文件不存在/长度不对 → `false` |
| `static bool read_bootok(boot_bootok_t *ok)` | `boot_ota.c:34` | 打开 `BOOTOK.BIN` 读 44 字节，校验 `magic=='BOK1'` + 前 40 字节 CRC（两种算法任一） |
| `static void ui_progress(uint8_t stage, uint16_t percent)` | `boot_ota.c:56` | 把三阶段进度映射成总进度并刷进度条：**擦除 0~30%、写入 30~90%、回读 90~100%**；阶段切换时同时刷新状态行（`Erase/Write/Check` 文案），阶段号用 `static last_stage` 去重 |
| `static bool program(const char *path, boot_record_t *rec, uint32_t token, bool require_confirm)` | `boot_ota.c:94` | **搬运一次升级**：切到升级界面 → `Boot_Pkg_Load` → 显示版本/大小/CRC → `Boot_Pkg_Flash` → 更新记录（`version`/`serial+1`/`token`/`fail_count=0`/`state`/`app_crc=pkg.want_crc`/`app_size=pkg.image_size`）→ `Boot_State_Save` → 删 `REQ.BIN` 与 `BOOTOK.BIN` → **若 path 不是 PREV.BIN 就删掉该包** → 显示"升级完成，正在重启"。任一步失败只报错误行并返回 `false`。`app_crc/app_size` 是 P0-12 加给 `Boot_App_Valid` 的镜像指纹，**必须与镜像同一次写入** |

### `Boot_Ota_Boot` 决策链（`boot_ota.c:155` ~ `boot_ota.c:240`）

```
Boot_State_Load(&rec)                     // 空白/CRC 错 → 回落 IDLE 并立刻写回
have_pkg = Boot_FindPackage(path)         // 优先 FW.BIN，否则 /ota 下第一个 .BIN

① read_req() 成功 ──> 立刻 f_unlink(REQ.BIN)（"消费"掉）
   ├ op == BOOT_OP_ROLLBACK : program(PREV.BIN, token, require_confirm=false) → return
   │                          失败 → 画 RollbackFail → return
   └ op == UPGRADE:
       ├ have_pkg && program(path, token, require_confirm=TRUE) → return
       ├ 否则画 WriteFail → program(PREV.BIN, token, false) → return
       └ 再失败 → 画 RollbackFail → return

② rec.state == BOOT_ST_WAIT_BOOTOK?
   ├ read_bootok() && 版本串与 rec.version 全等 → state=IDLE, fail_count=0, 存盘, 删 BOOTOK
   └ 否则 fail_count++（上限 0xFF）并存盘；
        fail_count >= 3 → 画 Rollback → program(PREV.BIN, rec.token, false) → return / 失败画 RollbackFail

③ !Boot_App_Valid()?（首次安装 / 搬运中途掉电）
   ├ 画 Wait → have_pkg && program(path, rec.token, TRUE) → return
   └ PREV.BIN 存在 && program(PREV.BIN, rec.token, false) → return
```

## 四、依赖关系

- 依赖：[boot_img](boot_img.md)（`Boot_Pkg_Load`/`Boot_Pkg_Flash`/`Boot_FindPackage`）、[boot_state](boot_state.md)（`Boot_State_Load`/`Boot_State_Save`）、[boot_crc](boot_crc.md)（`Boot_Crc32`/`Boot_Crc32_Legacy`）、[boot_app](boot_app.md)（`Boot_App_Valid`）、[boot_ui](boot_ui.md)（全部提示文案）、FATFS（`f_open/f_read/f_unlink/f_stat`）
- 被依赖：[boot_main](boot_main.md) 的 `main()` 第 11 段
- 对端：[OtaService](../UserCode/Task/OtaService.md)（写 `FW.BIN`/`REQ.BIN`/`BOOTOK.BIN`，并做 `PREV.BIN` 快照）

## 五、约束与陷阱

- **REQ.BIN 被"读到即删"，不再比对令牌**（`boot_ota.c:160-166`）：这是为了修"令牌算不一致导致请求被静默忽略"的历史问题。**不要恢复成"令牌已消费就跳过"的逻辑**，除非同时确认所有已出货设备的状态记录都合法。
- **回滚与升级用的 `require_confirm` 不同**：升级传 `true`（写完置 `WAIT_BOOTOK`，等应用确认），回滚传 `false`（直接置 `IDLE`）——因为被回滚到的旧版本本来就已知可用，不应再次进入"3 次失败就回滚"的循环。
- **3 次失败判据是"启动次数"不是"运行时长"**：每次 bootloader 跑一遍 `fail_count++`。若 `PREV.BIN` 本身就坏，`program` 会失败并停在 `RollbackFail` 界面，此时**设备只能靠 ST-Link 或维护模式救**。
- **`program` 成功后删源包**（`boot_ota.c:136-140`）：`FW.BIN`（或扫描/上传时用的文件名）会被删；**`PREV.BIN` 除外**，它是下一次回滚的唯一来源。手动把文件从 `/ota` 删掉等于丢掉回滚能力。
- **`have_pkg` 在第 ③ 段被复用但可能已过期**：① 段 `program` 成功后已 `return`；但若 ① 段走的是"升级失败→回滚成功→return"，第 ③ 段不会执行。只有当 ① ② 都不 return 时才会走到 ③，此时 `path` 仍指向第 155 行找到的包，**若该包在 ② 段被删（不会发生）则会用到失效路径**。当前代码路径下安全，改动时要留意。
- **`ui_progress` 的百分比是"分段线性的"**：擦除阶段按扇区数均匀（4~7 个扇区），写入/校验按字节。擦除一个 128KB 扇区与一个 64KB 扇区耗时差异很大，所以进度条在 448KB 镜像上推进并不匀速。
- **`program` 会先切到"升级界面"**（`boot_ota.c:99`），也就会把 `Boot_Ui` 的 `s_with_bar` 置 true，此后 `Boot_SelfTest_Paint()` 不再被抑制——见 [boot_ui](boot_ui.md) 的 `Boot_Ui_HasBar`。
- **`f_unlink(BOOT_FILE_REQ)` 的返回值被忽略**（`166`、`134`）：删失败会导致下一次上电再次执行同一请求（幂等，但会浪费一次擦写）。

## 六、待确认

- `program` 若在 `Boot_Pkg_Flash` 成功、`Boot_State_Save` 失败时返回 false，内部 Flash 里已是新镜像但记录仍是旧的（`app_crc` 指向旧镜像）→ 下次启动 `Boot_App_Valid` 按旧 CRC 判定新镜像无效、拒绝跳转。此时可用 `PREV.BIN` 恢复，或擦状态区后让向量表检查兜底。
- `boot_ota.c:197` 用 `strncmp(ok.version, rec.version, sizeof(rec.version))` 比较 32 字节全串；`rec.version` 在 `program` 里已 `memset` 清零后逐字符拷贝，不会越界，但若应用写的 BOOTOK 版本串正好 32 字节无 '\0'，比较结果依赖 `strncmp` 遇到 '\0' 的行为。
- 第 ① 段 `op == UPGRADE` 但 `have_pkg == false` 时，先画 `Boot_Txt_WriteFail` 再尝试回滚；提示语义上更像是"未找到升级包"（`Boot_Txt_NoPkg` 已定义但**在本文件里没有被使用**）。
- `boot_ota.c:206-210`：`fail_count` 达到 `0xFF` 后不再增长，但每次启动仍然会 `Boot_State_Save`（擦写 sector 3）。极端情况下（`PREV.BIN` 也坏）会每次上电都擦一次内部 Flash。
