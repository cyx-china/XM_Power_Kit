/**
******************************************************************************
  * @file           : InitTask.c
  * @brief          : 系统初始化任务（P0-07 起分级判定）：先起外设，再起存储层，最后起器件
  * @date           : 2026/2/21
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * @note P0-07 改动要点
  *   1) 分级判定：外部 Flash / FATFS 是"致命"（读不到字库、参数、图片，界面根本画不出来），
  *      INA226 / TMP102 / MCP4725 / 用户参数是"可降级"（缺了照样能进主界面）。
  *   2) 致命失败不再进死循环等死：每 2 秒自动重试一次 FLASH_Init + f_mount
  *      （外部 Flash 排线接触不良是最常见的现场故障，重试几次往往就回来了）。
  *   3) 错误页上"按住任意键 1.5 秒"软复位回 bootloader——上电按住的判断在 bootloader 里，
  *      复位后它自己停在 USB 维护模式，可以重新传字库/固件。**不在应用里格式化**：
  *      格式化会连 17 个应用字库一起删掉，应用自己补不回来（bootloader 只补 boot.bin）。
  *   4) 可降级项失败时继续启动，把原因记进 Init_WarnFlags，主界面右上角显示黄色 "!"，
  *      I2C 器件是否在线可在诊断页「传感器 n/3」看到，参数降级看「参数」行的 !N。
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  *
  * This system initialization task module is independently developed by the author.
  * It is released under the CC-BY-NC-SA 4.0 open source license.
  * And the author's right of attribution is reserved.
  ******************************************************************************
  */

#include "Encoder.h"
#include "os_handles.h"
#include "usart.h"
#include "usb_device.h"
#include "UserTask.h"
#include "WdtTask.h"
#include "ff.h"
#include "Flash.h"
#include "i2c.h"
#include "INA226_Driver.h"
#include "MCP4725.h"
#include "ST7789.h"
#include "graphics.h"
#include "SwitchManager.h"
#include "tim.h"
#include "TMP102.h"

#include "wave_generator.h"
#include "Manager/UserDefineManage.h"
#include "SerialCoreTask.h"
#include "OtaService.h"

FATFS fs;   // Fatfs 卷对象（共享；FIL/FRESULT/UINT 一律函数内局部，见 os_handles.h 的说明）

INA226_HandleTypeDef hina226_input;                 // INA226设备句柄，定义在InputCollectTask.h中

TMP102_HandleTypeDef htmp102_dcdc;                  // TMP102设备句柄，定义在TempDetectTask.h中

MCP4725_HandleTypeDef hmcp4725_DC;
MCP4725_HandleTypeDef hmcp4725_OSC;

/* 各级初始化结果：Flash/FATFS 致命，其余只降级（保留原变量名，状态页直接读） */
bool Flash_pass = true;
bool Fatfs_pass = true;
bool INA226_pass = true;
bool TMP102_pass = true;
bool MCP4725_DC_pass = true;
bool MCP4725_OSC_pass = true;
bool UserParam_pass = true;

/* 降级位图，供主界面黄色告警（gui_home.c）与文档/诊断使用，定义见 UserTask.h */
volatile uint32_t Init_WarnFlags = 0U;

#define INIT_RETRY_MS       2000U   /* 致命失败后重试挂载的间隔 */
#define INIT_KEY_POLL_MS    20U     /* 错误页上按键轮询周期 */
#define INIT_KEY_HOLD_MS    1500U   /* 按住多久算"要进维护模式" */

static void Init_Periph_Once(void);
static bool Init_Storage(void);
static void Init_Devices(void);
static void Init_Draw_Status(bool fatal);
static void Init_Fatal_Wait(void);

void Start_InitTask(void *argument)
{
  // 初始化USB设备驱动
  MX_USB_DEVICE_Init();

  // 报告上一次的致命错误（记录在 .noinit，见 Error_Handler_Report）：
  // 没有记录时什么都不做，不影响正常启动。
  const volatile sys_error_t *err = ErrorLog_Get();
  if ((err->magic == SYS_ERROR_MAGIC) && (err->code != 0U)) {
    char emsg[56];
    int  elen = snprintf(emsg, sizeof(emsg),
                         "Last fatal error: 0x%08lX count=%lu tick=%lu\r\n",
                         (unsigned long)err->code, (unsigned long)err->count,
                         (unsigned long)err->tick);
    if (elen > 0) {
      HAL_UART_Transmit(&huart3, (uint8_t *)emsg, (uint16_t)elen, 100U);
    }
  }

  /* 第一步：屏幕/按键/编码器/风扇——不依赖文件系统 */
  Init_Periph_Once();

  /* 第二步：存储层。致命：没有它连字库都读不到，界面就是一块黑屏 */
  while (Init_Storage() == false) {
    char msg[48];
    int  mlen = snprintf(msg, sizeof(msg), "System Init Error: %s\r\n",
                         Flash_pass ? "FATFS_ERROR" : "FLASH_ERROR");
    if (mlen > 0) {
      HAL_UART_Transmit(&huart3, (uint8_t *)msg, (uint16_t)mlen, 100);
    }
    Init_Draw_Status(true);
    Init_Fatal_Wait();          /* 2 秒窗口：重试间隔 + 按键检测 */
  }

  /* 第三步：器件与参数。缺谁降级谁，不影响进主界面 */
  Init_Devices();

  if (Init_WarnFlags != 0U) {
    /* 有降级项：把状态页停 2 秒，让现场看清是哪个器件没连上 */
    Init_Draw_Status(false);
    HAL_Delay(2000U);
  }

  Serial_Init();                              // 启动上位机通信（USB CDC + 蓝牙 USART3）
  Wdt_Init();                                 // 最后一步开狗：所有任务与参数都已就位
  osThreadResume(PageSelectTaskHandle);       // 释放 App 切换任务
  osThreadExit();                             // 任务自删除
}

/* 屏幕/按键/编码器/风扇：只做一次，失败没有恢复路径 */
static void Init_Periph_Once(void)
{
  // 初始化显示设备
  LCD_Init();
  LCD_Clear(0x0000); // 黑色清屏
  HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2); // 开启显示

  PWM_SetFanDuty(0); // 设置风扇占空比为0
  HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_3); // 开启风扇

  // 初始化按键 & 旋转编码器
  Key_Init();
  Encoder_Init();
}

/* 外部 Flash + FATFS：任一失败都算致命，返回 false 由调用方重试 */
static bool Init_Storage(void)
{
  Flash_pass = true;
  Fatfs_pass = true;

  if (FLASH_Init() != HAL_OK) {
    Flash_pass = false;
    return false;
  }

  /* 挂载文件系统。f_mount 失败时先把卷对象卸掉，
     否则下一次 f_mount 会直接返回 FR_OK（卷还挂在那儿），重试就假成功了 */
  FRESULT mount_res = f_mount(&fs, "0:", 1);
  if (mount_res != FR_OK) {
    (void)f_mount(NULL, "0:", 0);
    Fatfs_pass = false;
    return false;
  }

  // OTA：向 bootloader 确认本次启动成功，并清掉已消费的升级请求
  // 必须早于界面刷新和其它 Flash 操作，掉电重试全靠这一步
  Ota_BootConfirm();
  return true;
}

/* 器件与参数：失败只置位降级标志 */
static void Init_Devices(void)
{
  // 初始化 输入INA226  // 额定电流16A，分流电阻0.005Ω（R005，16A时压降80mV，在INA226的±81.92mV量程内）
  if (INA226_Init(&hina226_input, &hi2c1, INPUT_ADDR, 16.0f, 0.005f) != HAL_OK) {
    INA226_pass = false;
    Init_WarnFlags |= INIT_WARN_INA226;
  }

  // 初始化TMP102
  htmp102_dcdc.hi2c = &hi2c1;
  htmp102_dcdc.dev_addr   = 0x48 << 1;        // 0x90

  if (TMP102_Init(&htmp102_dcdc) != HAL_OK) {
    TMP102_pass = false;
    Init_WarnFlags |= INIT_WARN_TMP102;
  }

  // 初始化MCP4725
  if (MCP4725_Init(&hmcp4725_DC,&hi2c3,MCP4725_ADDR) != HAL_OK) {
    MCP4725_DC_pass = false;
    Init_WarnFlags |= INIT_WARN_MCP4725_DC;
  }
  if (MCP4725_Init(&hmcp4725_OSC,&hi2c1,MCP4725_ADDR) != HAL_OK) {
    MCP4725_OSC_pass = false;
    Init_WarnFlags |= INIT_WARN_MCP4725_OSC;
  }

  // 读取用户自定义数据（内部已经有多级兜底：双槽 → 旧文件 → 出厂默认值）
  if (UserParam_LoadAllValues() != HAL_OK) {
    UserParam_pass = false;
    Init_WarnFlags |= INIT_WARN_PARAM;
  }

  // 设置屏幕亮度（按 TIM1 实际 ARR 换算，见 SwitchManager.c）
  // 参数文件被写坏/清零时亮度会是 0，看起来就像"白屏/黑屏"，这里兜底到默认值
  uint8_t brightness = (uint8_t)UserParam.Screen_Brightness;

  if ((brightness < 10U) || (brightness > 100U)) {
    brightness = 100U;
  }
  PWM_SetBrightness(brightness);

  // 复位休眠计时（按系统节拍计时，见 SensorTask.c）
  Sensor_ResetIdleTimer();

  // 设置蜂鸣器音量（0 = 关闭蜂鸣；CCR 若按 (0-1)/2 计算会变成 32767，三极管常通发热）
  uint16_t volume = UserParam.Beezer_Volume;

  if (volume > 100U) {
    volume = 100U;
  }

  if (volume == 0U) {
    HAL_TIM_PWM_Stop(&htim9, TIM_CHANNEL_1);
    __HAL_TIM_SET_COMPARE(&htim9, TIM_CHANNEL_1, 0U);
  } else {
    __HAL_TIM_SET_COMPARE(&htim9, TIM_CHANNEL_1, ((volume - 1U) / 2U));
  }

  DpsRelease_ON();

  // 更新屏幕显示颜色
  if (UserParam.Screen_ShowFlip == 0) {
    LCD_WR_CMD(0x21);        // 开启颜色翻转
  } else {
    LCD_WR_CMD(0x20);        // 关闭颜色翻转
  }

  // 屏幕方向（整机倒装时旋转 180°，面板本身镜像时左右翻转）
  LCD_SetOrientation((uint8_t) (UserParam.Screen_Rotate180 & 0x01U),
                     (uint8_t) (UserParam.Screen_FlipHorizontal & 0x01U));

  WaveGen_DC(1000, 0, 0, 0);      // 生成0V
}

/* 状态页：fatal = true 时只刷红底（字库就在外部 Flash 里，画不出字） */
static void Init_Draw_Status(bool fatal)
{
  if (fatal) {
    GFX_ClearScreen(0xf806);
    return;
  }

  GFX_DrawString(75,2,"系统初始化状态",&yahei24x24,0xffff,0x0000,0);

  GFX_DrawString(20,35,"FLASH",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,63,"FATFS",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,91,"INA226",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,119,"TMP102",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,147,"MCP4725_DC",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,175,"MCP4725_OSC",&yahei16x16,0xffff,0x0000,-3);
  GFX_DrawString(20,203,"用户配置",&yahei16x16,0xffff,0x0000,1);

  if (Flash_pass) {GFX_DrawString(220,35,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (Fatfs_pass) {GFX_DrawString(220,63,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (INA226_pass) {GFX_DrawString(220,91,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (TMP102_pass) {GFX_DrawString(220,119,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (MCP4725_DC_pass) {GFX_DrawString(220,147,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (MCP4725_OSC_pass) {GFX_DrawString(220,175,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}
  if (UserParam_pass) {GFX_DrawString(220,203,"SUCCESS",&yahei16x16,0x7e0,0x0000,-3);}

  if (!Flash_pass) {GFX_DrawString(240,35,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!Fatfs_pass) {GFX_DrawString(240,63,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!INA226_pass) {GFX_DrawString(240,91,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!TMP102_pass) {GFX_DrawString(240,119,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!MCP4725_DC_pass) {GFX_DrawString(240,147,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!MCP4725_OSC_pass) {GFX_DrawString(240,175,"FAIL",&yahei16x16,0xf800,0x0000,-3);}
  if (!UserParam_pass) {GFX_DrawString(240,203,"FAIL",&yahei16x16,0xf800,0x0000,-3);}

  /* 上一次还死在致命错误里（P0-06）：把错误码和重启次数打在屏底，方便现场看 */
  const volatile sys_error_t *err = ErrorLog_Get();
  if ((err->magic == SYS_ERROR_MAGIC) && (err->code != 0U)) {
    char etext[40];
    (void)snprintf(etext, sizeof(etext), "LAST ERR 0x%08lX x%lu",
                   (unsigned long)err->code, (unsigned long)err->count);
    GFX_DrawString(20,222,etext,&yahei16x16,0xf800,0x0000,-3);
  } else {
    /* 有降级项时提示"还能用，只是缺器件" */
    GFX_DrawString(20,222,"DEGRADED - see ! on home",&yahei16x16,0xffe0,0x0000,-3);
  }
}

/* 致命失败的等待窗口：同时做"重试间隔"和"按键进维护模式"两件事 */
static void Init_Fatal_Wait(void)
{
  uint32_t waited = 0U;
  uint32_t held   = 0U;

  while (waited < INIT_RETRY_MS) {
    if (Key_AnyPressed()) {
      held += INIT_KEY_POLL_MS;
      if (held >= INIT_KEY_HOLD_MS) {
        /* 软复位回 bootloader：它上电时若检测到按键按住就停在 USB 维护模式，
           可以用上位机重新传字库/固件。应用自己格式化会把 17 个应用字库删掉，
           补不回来，所以这里只负责"交还给 bootloader"。 */
        NVIC_SystemReset();
      }
    } else {
      held = 0U;
    }
    HAL_Delay(INIT_KEY_POLL_MS);   // 占用 CPU 的延迟，不依赖任务调度
    waited += INIT_KEY_POLL_MS;
  }
}
