/**
******************************************************************************
  * @file           : UserTask.h
  * @brief          : Task文件夹下所有.c源文件的头文件
  * @date           : 2026/1/31
  * @license        : CC-BY-NC-SA 4.0
  * @note           : 本文件用于声明所有 freertos 任务用到的定义、变量、函数等
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  *
  * It is released under the CC-BY-NC-SA 4.0 open sourse license.
  ******************************************************************************
  */

#ifndef XM_POWER_KIT_USERTASK_H
#define XM_POWER_KIT_USERTASK_H

#include <stdbool.h>
#include <stdint.h>

#include "font.h"
#include "images.h"
#include "MCP4725.h"
#include "stm32f4xx_hal.h"
#include "cmsis_os2.h"
#include "Keys.h"

/*================ PublicExtern ================*/
extern ADC_HandleTypeDef hadc1;
extern DMA_HandleTypeDef hdma_adc1;

#define SYS_VERSION_CODE        "STM32F407VE.261219.Rel.0016"
#define VERSION_STR             "Rel.0016"  // 固件版本号

extern char Sys_Version[30];
/*==================== InitTask ===================*/

extern MCP4725_HandleTypeDef hmcp4725_DC;
extern MCP4725_HandleTypeDef hmcp4725_OSC;

/* 初始化降级位图（P0-07）：0 = 全部正常；用于主界面黄色告警 */
#define INIT_WARN_INA226        (1UL << 0)
#define INIT_WARN_TMP102        (1UL << 1)
#define INIT_WARN_MCP4725_DC    (1UL << 2)
#define INIT_WARN_MCP4725_OSC   (1UL << 3)
#define INIT_WARN_PARAM         (1UL << 4)
extern volatile uint32_t Init_WarnFlags;

/*================== SensorTask =================*/
extern volatile float Input_Voltage;    // 输入电压
extern volatile float Input_Current;    // 输入电流
extern volatile float Input_Power;      // 输入功率

extern volatile float DCDC_Temperature;    // DCDC 温度

extern volatile uint8_t Fan_Duty_Cycle;    // 风扇占空比

extern volatile bool IsSleeping;            // 是否处于睡眠状态
void WakeUp(void);                          // 有操作：重新开始休眠计时，睡眠中则唤醒屏幕
void Sensor_ResetIdleTimer(void);           // 复位休眠计时（不改变亮度）
/*================= LcdFlushTask ================*/
typedef enum {
    CLEAR_SCREEN = 0,    // 清屏
    DRAW_PIXEL,          // 绘制单个像素
    DRAW_LINE,           // 绘制直线
    DRAW_DOTTED_LINE,    // 绘制虚线
    DRAW_RECT,           // 绘制矩形
    DRAW_ROUND_RECT,     // 绘制圆角矩形
    DRAW_CIRCLE,         // 绘制圆
    DRAW_ELLIPSE,        // 绘制椭圆
    DRAW_IMAGE,          // 绘制图片
    DRAW_STRING,         // 绘制字符串
    DRAW_DATA,           // DMA刷新数据
    DRAW_IsoscelesTriangle  // 绘制等腰三角
} LcdFlushType;

// 这里扣扣索索省点内存
typedef struct {
    LcdFlushType flush_type;    // 绘制类型
    uint32_t start_point;       // 起始点坐标 (x << 16) | y
    uint32_t end_point;         // 刷新结束点, 同上
    uint16_t color;             // 颜色(清屏/画线/图形/前景色)
    uint8_t is_filled;          // 是否填充
    uint16_t param1;            // 半径r/椭圆长轴a/虚线间隔interval
    uint16_t param2;            // 椭圆短轴b/虚线点数dot_num/字符串间距spacing
    const ImageInfo* image;     // 图片信息指针
    const FontInfo* font;       // 字体信息指针
    const char* str;            // 字符串指针
} GFX_DrawCommand_t;

// 用于刷新消息的结构体
typedef struct {
    const GFX_DrawCommand_t* draw_command;  // 绘制命令指针

    // 消息的指针，方便消费端释放
    void* msg_mem;              // refresh_msg_t自身的内存指针
    void* cmd_mem;              // GFX_DrawCommand_t的内存指针
} refresh_msg_t;

typedef enum {
    Triangle_UP = 0,
    Triangle_RIGHT,
    Triangle_DOWN,
    Triangle_LEFT
}Triangle_Direction_e;

// DRAW_DATA 的完成信号：由 LCD 刷屏线程在 DMA 传输结束后释放，
// 供 lcd_draw_data() 等待"本次数据传输完成"（替代原来的忙等标志位）
extern osSemaphoreId_t DrawData_Done_SemHandle;
/*================= PageSelectTask ================*/
// 定义app列表枚举
typedef enum {
    APP_NONE = 0,   // 中间状态/错误状态
    APP_HOME,       // 主界面（自研 GUI）
    APP_POWER,      // 数控电源
    APP_DSO,        // 示波器
    APP_AWG,        // 任意波发生器
    APP_DMM,        // 万用表
    APP_PD,         // USB PD 协议检测 / 诱骗（CH224A）
    APP_CAL         // 校准（必须保持最后一个：PageSelectTask 用 TargetApp > APP_CAL 做越界校验）
}AppListType;

extern AppListType RunningApp;

/*================ IndevDetectTask ===============*/
void StartBeezer(uint16_t time_ms);

void Suspend_IndevDetectTask(void);
void Resume_IndevDetectTask(void);

/*================== GuiTask =================*/
void Start_GuiTask(void *argument);
void Suspend_GuiTask(void);
void Resume_GuiTask(void);

/*================== DpsCoreTask ==================*/
extern volatile bool PowerMode;

void Suspend_DpsCoreTask(void);
void Resume_DpsCoreTask(void);

/*================= CalibrateTask =================*/
// 任务挂起/恢复
void Suspend_CalibrateTask(void);
void Resume_CalibrateTask(void);

// 返回主界面（供校准模块调用）
void Calibrate_ReturnToMain(void);

/*=================== AwgTask =====================*/
void Suspend_AwgTask(void);
void Resume_AwgTask(void);


/*=================== PdTask ======================*/
void Start_PdTask(void *argument);
void Suspend_PdTask(void);
void Resume_PdTask(void);

/*=================== DmmTask =====================*/
void Resume_DmmTask(void);
void Suspend_DmmTask(void);

/*=================== DsoTask =====================*/
void Suspend_DsoCoreTask(void);
void Resume_DsoCoreTask(void);

#endif //XM_POWER_KIT_USERTASK_H

