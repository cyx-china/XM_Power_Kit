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

#define SYS_VERSION_CODE        "STM32F407VE.270103.Rel.0018"
#define VERSION_STR             "Rel.0018"  // 固件版本号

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

/* 上位机遥测快照：只读，不改变任何电源状态 */
typedef struct {
    uint8_t app;                // RunningApp
    uint8_t mode;               // 0=CV 1=CC
    uint8_t output_on;          // IsPowerOn
    uint8_t fault;              // DpsSafety_GetFault() 锁存故障码
    uint8_t alert;              // 当前屏幕提示：0 无 / 1..3 保护 / 4 DAC 未就绪
    float   voltage;            // 显示值 V
    float   current;            // 显示值 A
    float   power;              // W
    float   target_voltage;     // 目标 V
    float   target_current;     // 目标 A
} DpsRemoteStatus_t;

void DPS_Remote_GetStatus(DpsRemoteStatus_t *out);
bool DPS_Remote_SetTarget(float voltage, float current);
bool DPS_Remote_SetOutput(bool on);
bool DPS_Remote_ClearAlert(void);

/*================== 其余 APP 遥测快照与远程控制 ==================*/
/* 只读快照，不改变任何测量/输出状态。app 字段为 RunningApp，只有等于对应 APP 时数据才算实时。 */
typedef struct {
    uint8_t  app;
    uint8_t  time_base;       // TimeBase_e 0..15
    uint8_t  v_div;           // Vdiv_e 0..7
    uint8_t  couple;          // 0=DC 1=AC
    uint8_t  edge;            // 0=上升沿 1=下降沿
    uint8_t  trigger_mode;    // 0=自动 1=单次
    uint8_t  flags;           // bit0 暂停 bit1 测量有效 bit2 触轨 bit3 叠层显示
    uint8_t  timing_valid;    // bit0 TR bit1 TF bit2 +PW bit3 -PW
    uint32_t freq_hz;
    uint32_t duty_pct_x100;
    int32_t  vpp_mv;
    int32_t  vmax_mv;
    int32_t  vmin_mv;
    int32_t  vavg_mv;
    int32_t  vrms_mv;
    uint32_t rise_time_ns;
    uint32_t fall_time_ns;
    uint32_t pos_width_ns;
    uint32_t neg_width_ns;
    uint32_t sample_rate_hz;
} DsoRemoteStatus_t;

typedef struct {
    uint8_t  app;
    uint8_t  wave;            // WaveCursor_e 0..13
    uint8_t  output_on;
    uint8_t  reserved;
    uint32_t freq_hz;
    uint32_t duty_pct;        // 1..100
    int32_t  amp_mv;          // 0..4950
    int32_t  bias_mv;         // -4950..4950
} AwgRemoteStatus_t;

typedef struct {
    uint8_t app;
    uint8_t page;             // 0=V 1=A 2=电阻 3=二极管
    uint8_t hold;             // 1=HOLD 中（设备屏幕暂停刷新）
    uint8_t rel_on;
    uint8_t res_range;        // 0=2KΩ档 1=30KΩ档
    uint8_t ol;               // 1=超量程/无效
    uint8_t shorted;          // 二极管页通断判定状态（临时，随刷新更新）
    uint8_t reserved;
    float   value;            // 主读数：V/A/Ω；二极管短路时=等效电阻Ω，否则=正向压降V
} DmmRemoteStatus_t;

typedef struct {
    uint8_t  app;
    uint8_t  online;
    uint8_t  sel;             // 档位 0..5
    uint8_t  pending;         // 协商中
    uint8_t  status_raw;      // CH224A 0x09 原始状态位
    uint8_t  reserved[3];
    uint16_t cur_limit_ma;
    uint16_t pending_mv;
    int32_t  input_voltage_mv;
    int32_t  input_current_ma;
    int32_t  input_power_mw;
} PdRemoteStatus_t;

void DSO_Remote_GetStatus(DsoRemoteStatus_t *out);
/* 暂停帧快照：DSO_Remote_CaptureFrame 只允许暂停/单次完成态；元数据与采样点来自同一帧 */
#define DSO_REMOTE_WAVE_POINTS 601U
typedef struct {
    uint8_t  app;
    uint8_t  time_base;
    uint8_t  v_div;
    uint8_t  couple;
    uint8_t  edge;
    uint8_t  trigger_mode;
    uint8_t  flags;
    uint8_t  reserved;
    uint16_t total;
    uint32_t sample_rate_hz;
} DsoRemoteFrameInfo_t;
bool DSO_Remote_SetSettings(uint8_t time_base, uint8_t v_div, uint8_t couple,
                            uint8_t edge, uint8_t trigger_mode);
bool DSO_Remote_SetPaused(bool paused);
bool DSO_Remote_CaptureFrame(DsoRemoteFrameInfo_t *out);
uint16_t DSO_Remote_ReadFrame(uint16_t offset, uint8_t *out, uint16_t max_len);
void AWG_Remote_GetStatus(AwgRemoteStatus_t *out);
bool AWG_Remote_Apply(uint8_t wave, uint16_t freq_hz, uint8_t duty_pct,
                      int16_t amp_mv, int16_t bias_mv);
bool AWG_Remote_SetOutput(bool on);
void DMM_Remote_GetStatus(DmmRemoteStatus_t *out);
bool DMM_Remote_SetPage(uint8_t page);
bool DMM_Remote_SetHold(bool hold);
bool DMM_Remote_ToggleRel(void);
void PD_Remote_GetStatus(PdRemoteStatus_t *out);
bool PD_Remote_Request(uint8_t volt_index);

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
