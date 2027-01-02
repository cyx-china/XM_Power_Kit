# SensorTask（SensorTask.c / UserTask.h）

> 组件文档 | 代码行数：164 | 最后核对：`bd51f29`

## 一、总作用

它是以 125 ms 为节拍常驻运行的采集任务：每个节拍在 I2C1 互斥锁保护下读一次 INA226 的输入电压/电流、读一次 TMP102 的 DCDC 温度；每 8 个节拍（1 s）顺带做两件事——按温度调风扇占空比、按系统节拍判断是否该把屏幕压到 10% 亮度进入休眠。

它还对外提供两个"用户有操作"的钩子 `WakeUp()` / `Sensor_ResetIdleTimer()`，按键、编码器、GUI 都靠它们续命休眠计时。

任务在 `Core/Src/freertos.c:70`（句柄）/ `Core/Src/freertos.c:71`（属性：`192*4` = 768 byte 栈，`osPriorityRealtime`，仅次于 InitTask 的 `Realtime7`）定义，`Core/Src/freertos.c:340` 创建。

## 二、对外接口

| 符号 | 类型 | 声明位置 | 说明 |
|---|---|---|---|
| `Start_SensorTask` | 函数 | `SensorTask.c:55` | 任务主体，永不退出 |
| `WakeUp` | 函数 | `SensorTask.c:155` / `UserTask.h:62` | 先复位休眠计时；若在休眠则关休眠并把亮度恢复到 `UserParam.Screen_Brightness` |
| `Sensor_ResetIdleTimer` | 函数 | `SensorTask.c:151` / `UserTask.h:63` | 只把 `s_idle_start_tick` 拉到"现在"，**不改亮度** |
| `Input_Voltage` | `volatile float` | `SensorTask.c:43` / `UserTask.h:53` | 输入电压 V，DPS/首页显示用 |
| `Input_Current` | `volatile float` | `SensorTask.c:44` / `UserTask.h:54` | 输入电流 A |
| `Input_Power` | `volatile float` | `SensorTask.c:45` / `UserTask.h:55` | 输入功率 W = U×I，软件相乘得到 |
| `DCDC_Temperature` | `volatile float` | `SensorTask.c:41` / `UserTask.h:57` | DCDC 模块温度 ℃，单位换算由 `TMP102_ReadTemperature` 负责 |
| `Fan_Duty_Cycle` | `volatile uint8_t` | `SensorTask.c:47` / `UserTask.h:59` | 当前风扇占空比 0~100，界面显示用 |
| `IsSleeping` | `volatile bool` | `SensorTask.c:49` / `UserTask.h:61` | 休眠标志；注意 `gui_settings.c:214` 也会直接写它 |

## 三、函数表

| 函数 | 位置 | 作用 |
|---|---|---|
| `Start_SensorTask(void*)` | `SensorTask.c:55` | 主循环：`counter++`，>8 时跑 `FAN_Regulation` + `SleepingProcess`；然后加 `IIC1_MutexHandle` 读 INA226（电压、电流各一次事务）与 TMP102，解锁后 `osDelay(125)` |
| `static uint8_t Fan_GetDutyCycle(float current_temp)` | `SensorTask.c:92` | 纯计算：按回差判断风扇开关，再按温度线性插值出 20~100 的占空比；会修改静态变量 `s_fan_on` |
| `static void FAN_Regulation(void)` | `SensorTask.c:133` | 把 `Fan_GetDutyCycle(DCDC_Temperature)` 写进 `Fan_Duty_Cycle`，再调 `PWM_SetFanDuty()` 写 TIM1 CH3 的 CCR |
| `static void SleepingProcess(void)` | `SensorTask.c:138` | 由 `Screen_Sleeptime` 算出超时毫秒数，与 `osKernelGetTickCount() - s_idle_start_tick` 比较，超时则置 `IsSleeping = true` 并把亮度压到 10% |
| `Sensor_ResetIdleTimer(void)` | `SensorTask.c:151` | `s_idle_start_tick = osKernelGetTickCount()` |
| `WakeUp(void)` | `SensorTask.c:155` | 复位计时 → 若未休眠直接返回 → 否则 `IsSleeping = false` 并恢复 `Screen_Brightness` |

### 风扇调速曲线（`Fan_GetDutyCycle`）

| 条件 | 输出 |
|---|---|
| `Fan_Enable == 0` | 清 `s_fan_on`，返回 0 |
| 未启动且 `T < start_temp` | 0 |
| 已启动且 `T <= start_temp - 2.0` | 关闭（`s_fan_on = false`），返回 0 |
| 回差带内 `start_temp-2 < T <= start_temp` | `DUTY_MIN` = 20 |
| `T >= full_temp` | `DUTY_MAX` = 100 |
| 其余 | `20 + 80 × (T - start) / (full - start)`，四舍五入后夹在 20~100 |

常量：`DUTY_MIN = 20`（`SensorTask.c:86`）、`DUTY_MAX = 100`（`SensorTask.c:87`）、`FAN_HYSTERESIS_C = 2.0f`（`SensorTask.c:89`）、`FAN_FULL_GAP_C = 5.0f`（`SensorTask.c:90`）。

## 四、依赖关系

- 依赖：`INA226_Driver`、`TMP102`（都走 I2C1）、[SwitchManager](../Manager/SwitchManager.md)（`PWM_SetFanDuty` / `PWM_SetBrightness`）、[UserDefineManage](../Manager/UserDefineManage.md)（`Fan_Enable`、`Fan_StartTemperature`、`Fan_FullTemperature`、`Screen_Sleeptime`、`Screen_Brightness`）、`os_handles`、`tim`。
- 被依赖：`Keys.c:92/109/125`、`Encoder.c:228`、`gui_task.c:83` 调 `WakeUp()`；`gui_settings.c:216` 改休眠时间后调 `Sensor_ResetIdleTimer()`；InitTask 启动时调 `Sensor_ResetIdleTimer()`。

## 五、约束与陷阱

- **INA226 的电压和电流必须是两次独立事务**（`SensorTask.c:69`–`72`）：`INA226_ReadBusVoltageAndCurrent` 的指针不会自增，合并成一次长读会读到错误寄存器。
- **I2C1 互斥锁粒度**：INA226 与 TMP102 合并为一次 `osMutexAcquire`/`osMutexRelease`（`SensorTask.c:67`、`78`），中间不要插入其它走 I2C1 的操作（例如 MCP4725_OSC、EEPROM），否则会在持锁期间访问另一条总线。
- 采样周期 125 ms × 8 = **1 s** 才是风扇与休眠的判定周期（`SensorTask.c:60`）；只看 `osDelay(125)` 会误以为风扇每秒更新 8 次。
- 风扇满速温度必须至少比启转温度高 **5 ℃**（`FAN_FULL_GAP_C`）：`SensorTask.c:101`–`103` 在参数不合理时把 `full_temp` 拉开到 `start + 5`，否则除零。GUI 虽然限制 `Fan_Start` 20~50 / `Fan_Full` 45~80（`UserDefineManage.h:84`–`85`），但 50/45 这种组合是合法输入，靠这里兜底。
- **关断回差 2 ℃**：不写回差就会在启转温度附近每秒启停一次。回差带内最低转速是 20%，不会直接停转。
- 休眠计时用 `configTICK_RATE_HZ = 1000`（`Core/Inc/FreeRTOSConfig.h:74`）保证 tick 就是毫秒；改时基会让 `SleepingProcess` 的 `* 1000U` 换算失效。
- `Screen_Sleeptime == 0` 表示**关闭休眠**（`SensorTask.c:141`）。
- `WakeUp()` 只恢复亮度，**不**在这里改 `Screen_Sleeptime`；改完休眠时间必须自己调 `Sensor_ResetIdleTimer()`（`gui_settings.c:215`），否则新值会立刻以"早已超时"的旧计时为准直接进入休眠。
- `s_idle_start_tick` 是普通 `static`（非 volatile），只在 SensorTask 与按键/GUI 上下文里写——按键在 `Keys.c` 里调用 `WakeUp()`，因此这个变量存在跨任务读写，理论上应加 `volatile`。
- 任务栈 768 字节：本函数只用了几个 float 局部量，不要再加缓冲区。
- 所有对外量都是 `volatile float`，**没有**做多写者保护：读者拿到的是可能被撕裂的 32 位值（M4 上单字读写是原子的，实际不会撕裂，但也没有一致性保证）。

## 六、待确认

- `UserParam.DPS_Fan_Start`（`UserDefineManage.h:36`，`uint16_t`，默认 40）已经没有任何消费者了——`grep` 全工程只在 `UserDefineManage.c/.h` 里出现。风扇实际只用 `Fan_StartTemperature`/`Fan_FullTemperature`。是遗留参数还是待接线，需要作者确认。
- `IsSleeping` 被 `gui_settings.c:214` 直接置 `false` 而不恢复亮度，只有 `WakeUp()` 才恢复亮度；如果设置页在睡眠状态下被打开，亮度恢复依赖 GUI 任务里的 `WakeUp()` 调用顺序。
- `DCDC_Temperature` 在第一次 `TMP102_ReadTemperature` 之前是 0.00f，而首个 1 s 前不会调风扇，因此不会误开机。
