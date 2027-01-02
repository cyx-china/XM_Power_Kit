/**
******************************************************************************
  * @file           : DsoCoreTask.c
  * @brief          : 数字示波器（DSO）系统核心任务，包括ADC采样数据处理、触发逻辑控制、
  *                   波形拉伸插值、LCD波形绘制、硬件中断回调及示波器参数管理
  * @date           : 2026/2/21
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  *
  * This DSO core task module is independently developed by the author.
  * It is released under the CC-BY-NC-SA 4.0 open source license.
  * And the author's right of attribution is reserved.
  ******************************************************************************
  */

/* ============================ 头文件包含 ============================ */
#include "DsoCoreTask.h"
#include "format.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fft.h"
#include "lcd_draw_api.h"
#include "main.h"
#include "UserTask.h"
#include "WdtTask.h"
#include "os_handles.h"
#include "SwitchManager.h"
#include "tim.h"
#include "UserDefineManage.h"
#include "ff.h"
#include "gui_anim.h"

/* ============================ 静态全局缓冲区定义 ============================ */
// ADC环形缓冲区：存储ADC采样的原始数据，采用环形结构循环存储
// DMA 目标缓冲：强制 4 字节对齐，半字/字宽传输都安全
static uint8_t DSO_ADC_BUFFER[DSO_Buffer_Size] __attribute__((aligned(4))) = {0};

// 帧内临时缓冲：raw_sorted_buf 与 grid_buffer 在同一帧内是先后使用、生命周期不重叠的
// （排序→插值/FFT 用 raw_sorted_buf；之后刷新波形用 grid_buffer），合并进同一个 union 省 2881 字节 RAM
typedef union {
    uint8_t  raw[SORTED_BUF_SIZE];      // 排序后的原始采样点，供插值与 FFT 使用
    uint16_t grid[1608];                // 波形刷新贴图（每列 8 像素 × 201 行）
} DsoFrameScratch_t;

static DsoFrameScratch_t dso_scratch;

// 排序后的原始采样点缓冲区
// [0..1439] 触发点前的1440个采样点 | [1440] 触发点 | [1441..2880] 触发点后的1440个采样点
#define raw_sorted_buf  (dso_scratch.raw)

// 时基拉伸/缩放处理后的缓冲区（高时基下通过插值扩展数据）
static uint8_t stretched_buf[SORTED_BUF_SIZE];

// 显示点缓冲区：存储最终用于LCD绘制的波形数据（经过峰值抽取处理）
static uint8_t DSO_SAMPLE_SHOW_BUFFER[DSO_ShowBuffer_Deep] = {0};

// 网格/波形刷新缓冲区（与 raw_sorted_buf 共用同一块内存，见上方 union 定义）
#define grid_buffer     (dso_scratch.grid)

/* ============================ 全局变量定义 ============================ */
// ---------------- 触发相关状态标志位 ----------------
volatile bool Is_Trig = false;                          // 触发标志：是否已触发
volatile bool Is_conv_finish = false;                   // ADC转换完成标志
volatile bool post_trigger_counting = false;            // 后触发计数标志

volatile bool Is_Pause = false;                         // 暂停标志：是否处于暂停状态

// 采集启动失败标记：HAL_ADC_Start_DMA 失败时置位，由主循环定期重试（避免静默定格）
static bool     capture_fault = false;
static bool     capture_force_reinit = false;   // 下一次启动采集前强制完整重配 ADC/DMA
static uint32_t ovr_seen_count = 0;              // 累计清掉的 ADC 溢出次数（调试用，不显示）
static uint32_t capture_retry_tick = 0;

// ---------------- 触发相关参数 ----------------
volatile uint32_t   trigger_ndtr_at_capture = 0;        // 捕获时刻的DMA剩余计数
volatile uint32_t   trigger_pos = 0;                    // 触发点在ADC缓冲区中的位置
volatile int8_t     trigger_offset = 0;                 // 触发电压偏移量
volatile int16_t    software_offset = 0;                // 软件触发微调偏移量

// ---------------- 示波器核心配置参数 ----------------
TimeBase_e           TimeBase = time_200us;             // 时基档位（默认200us/格）
Vdiv_e               V_div = div_500mv;                 // 电压档位（默认500mV/格）
CoupleTypeDef        CoupleType = Couple_DC;            // 耦合方式（默认直流）
AttenuationTypeDef   AttenuationType = Attenuation_1;   // 硬件衰减倍数
EdgeType_e           EdgeType = EDGE_RISING;            // 触发边沿类型（默认上升沿）
TriggerMode_e        TriggerMode = TrigMode_Auto;       // 触发模式（默认自动）

// ---------------- 显示偏移参数 ----------------
int16_t offset_h = 0;       // 水平偏移量
int8_t offset_w = 0;        // 垂直偏移量
int8_t offset_v = 0;        // 触发电压偏移量

// ---------------- 波形特征参数 ----------------
float Wave_Freq = 0.0f;     // 波形频率 (KHz)
float Wave_Duty = 0.0f;     // 波形占空比 (%)
float Wave_Vpp  = 0.0f;     // 波形峰峰值 (V)

// ---------------- 格式化字符缓冲区 ----------------
char Freq_buf[10] = {0};    // 频率显示字符串缓冲区
char Duty_buf[10] = {0};    // 占空比显示字符串缓冲区
char Vpp_buf[10]  = {0};    // 峰峰值显示字符串缓冲区

// ---------------- 参数字符串"影子"缓存 ----------------
// 记录上一次真正画到屏幕上的字符串，只有内容变化才重绘；清零表示下次必须刷新
static char Freq_buf_last[10] = {0};
static char Duty_buf_last[10] = {0};
static char Vpp_buf_last[10]  = {0};

// ---------------- 按键响应区 ----------------
KeyEventMsg_t DSO_Keymsg;                                   // 示波器按键事件消息
DSO_AppPage_t dso_current_page = DSO_PAGE_MAIN;             // 当前激活的功能页面
uint8_t Bias_triangle = 0;                                  // 偏移三角选中：0-左右偏移；1-上下偏移;2-调节触发
DSO_SettingMenu_t dso_current_setting = Setting_TimeBase;   // 当前激活的设置选项
DSO_SettingMenu_t dso_past_setting = -1;                    // 上一个激活的设置选项

// 设置项选中高亮淡出/淡入（只重画顶部栏对应的一个文字/标识区域）
#define DSO_SEL_ANIM_MS         120U
#define DSO_SEL_ANIM_STEP_MS    20U
#define DSO_SEL_COLOR           0xf3c0
#define DSO_UNSEL_COLOR         0xffff
#define DSO_TOP_BG_COLOR        0x1082
static GuiAnim_t s_dso_sel_anim;
static int s_dso_sel_from = -1;
static int s_dso_sel_to = -1;

// ---------------- 长按 SET 显示的电压/时间参数叠层 ----------------
// 波形区 19..219，参数栏 221..239；叠层固定在波形区底部，显示时只画叠层以上的波形。
// 字体使用 DPS 曲线当前值小标签的 Mono5x7（5x7），两行各四项：第一行电压，第二行时间。
#define DSO_MEAS_X0             9U
#define DSO_MEAS_Y0             188U
#define DSO_MEAS_X1             309U
#define DSO_MEAS_Y1             219U
#define DSO_MEAS_TEXT_Y         192U
#define DSO_MEAS_ROW_H          16U
#define DSO_MEAS_ROWS           2U
#define DSO_MEAS_COLS           4U
#define DSO_MEAS_VALUE_W        49U
#define DSO_MEAS_SLOT_W         74U
#define DSO_MEAS_VALUE_X_OFF    25U
#define DSO_WAVE_Y0             19U
#define DSO_WAVE_ROWS           201U
#define DSO_MEAS_REFRESH_MS     200U      // 数值文字最多 5 Hz 刷新，避免每帧刷小字
#define DSO_MEAS_BG_COLOR       0x1082
#define DSO_MEAS_BORDER_COLOR   0x52AA
#define DSO_MEAS_LABEL_COLOR    0x9CF3
#define DSO_MEAS_VALUE_COLOR    0xFFFF
#define DSO_TIME_MIN_AMP_CODES  8U        // 峰值差低于 8 码时不做边沿时间测量
#define DSO_TIME_MAX_EDGES      32U       // 时间参数最多统计帧内前 32 个完整边沿
#define DSO_TIME_RISE_VALID     0x01U
#define DSO_TIME_FALL_VALID     0x02U
#define DSO_TIME_POSPW_VALID    0x04U
#define DSO_TIME_NEGPW_VALID    0x08U

typedef struct {
    float   vmax;        // 相对输入 0 V 的最大值 (V)
    float   vmin;        // 相对输入 0 V 的最小值 (V)
    float   vavg;        // 同一帧原始采样的算术平均 (V)
    float   vrms;        // 同一帧原始采样的有效值 (V)，含直流分量
    float   rise_time;   // 上升时间 (s)，10%～90% 幅度阈值
    float   fall_time;   // 下降时间 (s)，90%～10% 幅度阈值
    float   pos_width;   // 正脉宽 (s)，50% 阈值的上升沿到下降沿
    float   neg_width;   // 负脉宽 (s)，50% 阈值的下降沿到上升沿
    uint8_t timing_valid; // DSO_TIME_*_VALID 位图，单独标示四种时间参数
    bool    valid;       // 当前设置下是否已有有效帧
    bool    clipped;     // 原始 ADC 触到 0 或 255，数值按近似值显示
} DsoMeasurements_t;

static DsoMeasurements_t s_dso_meas;
static bool s_dso_meas_show = false;
static uint32_t s_dso_meas_tick = 0;
static char s_dso_meas_last[8][12];
static const char *const s_dso_meas_labels[8] = {"VMAX", "VMIN", "VAVG", "VRMS", "TR", "TF", "+PW", "-PW"};
static const uint16_t s_dso_meas_label_x[4] = {12U, 86U, 160U, 234U};

/* 当前暂停帧实际采集时使用的设置（远程快照元数据必须与采样点同源；
 * 暂停期间用户/上位机改设置不会改写这组值，直到下一帧生成）。 */
static uint8_t s_dso_frame_time_base = (uint8_t) time_200us;
static uint8_t s_dso_frame_v_div = (uint8_t) div_500mv;
static uint8_t s_dso_frame_couple = (uint8_t) Couple_DC;
static uint8_t s_dso_frame_edge = (uint8_t) EDGE_RISING;
static uint8_t s_dso_frame_trigger_mode = (uint8_t) TrigMode_Auto;

/* ============================ 函数声明 ============================ */
// 界面绘制与刷新函数
static void Refresh_DSO_Waveform(const uint8_t* sample_data, int16_t h_offset, int8_t v_offset);
static void DrawDsoMainBasicElement(void);
void Refresh_WaveInfo(void);
static void dso_sel_anim_stop(void);
static void dso_sel_anim_finish(void);
static void dso_sel_anim_start(int from, int to, uint32_t now_ms);
static void dso_sel_anim_tick(uint32_t now_ms);
static uint16_t Dso_WaveVisibleRows(void);
static uint16_t Dso_Mono5x7Width(const char *text, int8_t spacing);
static void Dso_DrawMeasurePanel(void);
static void Dso_ToggleMeasureOverlay(void);
static void Dso_InvalidateMeasurements(void);
static void Refresh_DsoMeasureOverlay(bool force);
static void DSO_Remote_Service(void);
static void DSO_Remote_Abort(void);

// 触发相关函数
static void TriggerHandler(void);
static int16_t Software_Trigger_FineTune(const uint8_t* buffer, uint16_t len, EdgeType_e edge_type);
void TriggerVoltage_Set(int8_t offset);

// 数据处理函数
static void SortRawSamplesToBuffer(uint32_t trigger_pos);
static void ApplyStretchToBuffer(void);
static int16_t Current_Original_Offset(void);
static uint8_t CatmullRomInterp(uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3, float t);
void DSO_BuildShowBuffer(void);
static void Calculat_ZoomFactors(void);

// ADC / DMA 配置（定义在文件末尾，Dso_StartCapture 的失败恢复要用）
void DSO_ADC_Init(void);
void DSO_ADC_DeInit(void);
void Div_Set(Vdiv_e div_mode);
void TimeBase_Set(TimeBase_e base);

// 波形参数计算与格式化函数
static void Calculate_WaveParas(void);
static void format_frequency(float freq_khz, char *buffer, size_t buffer_size);
static void format_percentage(float value, char *buffer, size_t buffer_size);
static void format_voltage(float voltage_v, char *buffer, size_t buffer_size);
static void format_time(float seconds, char *buffer, size_t buffer_size);

// 中断回调函数
void CB_Trigger_CaptureCallback(TIM_HandleTypeDef *htim);
void CB_DSO_TIM11_UpdateCallback(TIM_HandleTypeDef *htim);
void CB_ADC_HalfConvCplt(ADC_HandleTypeDef *hadc);
void CB_DSO_ADC_ConvCplt(ADC_HandleTypeDef *hadc);

// 核心任务函数
void Start_DsoCoreTask(void *argument);
static void (*page_handlers[DSO_PAGE_NUM])(KeyEventMsg_t);

/* ============================ 中断回调函数 ============================ */
/**
 * @brief  TIM3触发捕获中断回调函数（硬件边沿触发）
 * @param  htim: 定时器句柄
* @retval None
 */
void CB_Trigger_CaptureCallback(TIM_HandleTypeDef *htim) {
    if (htim->Instance != TIM3) return;
    /* 由硬件触发时，需要极快的速度读取到DMA的NDTR值，这样才能算到尽量准的触发点。
     * 因此我将此处的读取函数放在了 stm32f4xx_it.c 中，尽量避免函数层层调用带来的延时
     */

    //trigger_ndtr_at_capture = __HAL_DMA_GET_COUNTER(&hdma_adc1);
    TriggerHandler();
}

/**
 * @brief  TIM11更新中断回调函数（定时触发）
 * @param  htim: 定时器句柄
 * @retval None
 */
void CB_DSO_TIM11_UpdateCallback(TIM_HandleTypeDef *htim) {
    if (htim->Instance != TIM11) return;
    trigger_ndtr_at_capture = __HAL_DMA_GET_COUNTER(&hdma_adc1);
    TriggerHandler();
}

/**
 * @brief  ADC半转换完成回调函数
 * @param  hadc: ADC句柄
 * @retval None
 */
void CB_ADC_HalfConvCplt(ADC_HandleTypeDef *hadc) {
    if (!post_trigger_counting) return;     // 如果没进入后触发状态，直接返回

    uint32_t current_ndtr = __HAL_DMA_GET_COUNTER(&hdma_adc1);      // 读取当DMA的NDTR值
    uint32_t post = (trigger_ndtr_at_capture - current_ndtr + DSO_Buffer_Size) % DSO_Buffer_Size;  // 计算后触发已经采集的点数

    // 后触发采样达到 POST_TRIGGER_POINTS 点，停止采样并标记完成
    if (post >= POST_TRIGGER_POINTS) {
        AdcTim_OFF();
        Is_conv_finish = true;
        post_trigger_counting = false;
    }
}

/**
 * @brief  ADC全转换完成回调函数
 * @param  hadc: ADC句柄
 * @retval None
 */
void CB_DSO_ADC_ConvCplt(ADC_HandleTypeDef *hadc) {
    if (!post_trigger_counting) return;

    uint32_t current_ndtr = __HAL_DMA_GET_COUNTER(&hdma_adc1);
    uint32_t post = (trigger_ndtr_at_capture - current_ndtr + DSO_Buffer_Size) % DSO_Buffer_Size;

    if (post >= POST_TRIGGER_POINTS) {
        AdcTim_OFF();
        Is_conv_finish = true;
        post_trigger_counting = false;
    }
}

/* ============================ 采集启动/重启 ============================ */
/*
 * 三重交替必须走 HAL_ADCEx_MultiModeStart_DMA，而它会把 DMA 的三个回调换成 HAL
 * 内部的 ADC_MultiModeDMAConvCplt / ADC_MultiModeDMAHalfConvCplt，这两个函数只直接
 * 调用**弱符号** HAL_ADC_ConvCpltCallback()，不会分派到 hadc->ConvCpltCallback
 * （应用用 HAL_ADC_RegisterCallback 注册的那个）。于是 CB_DSO_ADC_ConvCplt 永远收不到，
 * Is_conv_finish 一直为假，一帧都不会画（连网格都没有）。
 * 这里在每次启动之后把回调改回自己的，绕开 HAL 的这套分派。
 */
static void dso_dma_cplt_cb(DMA_HandleTypeDef *hdma) {
    (void) hdma;
    CB_DSO_ADC_ConvCplt(&hadc1);
}

static void dso_dma_half_cb(DMA_HandleTypeDef *hdma) {
    (void) hdma;
    CB_ADC_HalfConvCplt(&hadc1);
}

static void dso_dma_error_cb(DMA_HandleTypeDef *hdma) {
    (void) hdma;
    capture_fault = true;                                       // 交给主循环看门狗重启采集
}

static void dso_dma_bind_callbacks(void) {
    hdma_adc1.XferCpltCallback     = dso_dma_cplt_cb;
    hdma_adc1.XferHalfCpltCallback = dso_dma_half_cb;
    hdma_adc1.XferErrorCallback    = dso_dma_error_cb;
}

/**
 * @brief  启动 ADC + DMA 采集（先停再启，保证状态机与 NDTR 都确定）
 * @retval true: 启动成功；false: 两次尝试都失败
 * @note   HAL_ADC_Start_DMA 在 ADC 不是 READY 状态时直接返回 HAL_BUSY 且什么都不做，
 *         原来不判返回值，一旦流/状态机出错就会静默定格在最后一帧，看起来像死机。
 */
static bool Dso_StartCapture(void) {
    if (capture_force_reinit) {                                // 上电/出错后从干净状态重来
        capture_force_reinit = false;
        DSO_ADC_DeInit();
        DSO_ADC_Init();
    }
    (void)HAL_ADCEx_MultiModeStop_DMA(&hadc1);                 // 本来没在采也允许，返回值忽略
    __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_EOC | ADC_FLAG_OVR); // 清掉上一次可能残留的标志
    if (HAL_ADCEx_MultiModeStart_DMA(&hadc1, (uint32_t *)DSO_ADC_BUFFER, DSO_Buffer_Size) == HAL_OK) {
        dso_dma_bind_callbacks();
        return true;
    }
    (void)HAL_ADCEx_MultiModeStop_DMA(&hadc1);                 // 再兜一次：先停干净再重试
    if (HAL_ADCEx_MultiModeStart_DMA(&hadc1, (uint32_t *)DSO_ADC_BUFFER, DSO_Buffer_Size) == HAL_OK) {
        dso_dma_bind_callbacks();
        return true;
    }

    // 两次都失败：多半是 ADC 进入了 OVR/错误状态，只重试 DMA 永远起不来。
    // 这里把 ADC + DMA 完整重配一遍再试最后一次。
    DSO_ADC_DeInit();
    DSO_ADC_Init();
    if (HAL_ADCEx_MultiModeStart_DMA(&hadc1, (uint32_t *)DSO_ADC_BUFFER, DSO_Buffer_Size) == HAL_OK) {
        dso_dma_bind_callbacks();
        return true;
    }
    return false;
}

/**
 * @brief  重新武装一整轮采集（ADC/DMA + TIM8 触发 + 触发中断）
 * @param  wait_half_period: 是否等待半个刷新周期让缓冲区先填满
 * @retval true: 成功；false: ADC 启动失败（调用方置 capture_fault，主循环重试）
 */
static bool Dso_RestartAcquisition(bool wait_half_period) {
    if (!Dso_StartCapture()) {
        return false;
    }
    Is_Trig = false;                                            // 新一轮采集：清掉上一次的触发标志
    AdcTim_ON();
    if (wait_half_period) {
        osDelay(time_base[TimeBase].refresh_time / 2);          // 先让ADC采集满半个周期
    }
    if (TriggerMode != TrigMode_Single) {
        HAL_TIM_Base_Start_IT(&htim11);                         // 重启定时触发
    }
    __HAL_TIM_ENABLE_IT(&htim3, TIM_IT_CC3);                    // 重启硬件边沿捕获
    post_trigger_counting = false;
    return true;
}

/**
 * @brief  从"暂停"回到"运行"时重新武装采集
 * @note   暂停期间 ADC、定时触发、边沿捕获都已停下（最后一帧的回调里 AdcTim_OFF 且触发中断被关），
 *         如果只把 Is_Pause 清零，界面会一直定格在最后一帧。
 *         这里丢掉暂停期间残留的那一帧，重新启动采集；
 *         单次触发模式下再补一次定时触发，相当于"按一次恢复键采一帧"。
 */
static void Dso_ResumeRunning(void) {
    Is_conv_finish = false;                                     // 丢掉暂停期间残留的帧
    if (!Dso_RestartAcquisition(false)) {
        capture_fault = true;                                   // 交给主循环看门狗重试
        return;
    }
    if (TriggerMode == TrigMode_Single) {
        HAL_TIM_Base_Start_IT(&htim11);                         // 单次模式：补一次触发
    }
}

/* ============================ 核心任务入口函数 ============================ */
/**
 * @brief  DSO核心任务主循环
 * @param  argument: 任务入参（未使用）
 * @retval None
 */
void Start_DsoCoreTask(void *argument) {
    osThreadSuspend(DsoCoreTaskHandle); // 初始挂起任务，等待Resume

    for (;;) {
        // 处理按键消息
        if (osMessageQueueGet(KeyEventQueueHandle, &DSO_Keymsg, NULL, 0) == osOK) {
            page_handlers[dso_current_page](DSO_Keymsg);    // 按键操作映射
        }
        DSO_Remote_Service();                               // 上位机远程设置/暂停/暂停帧快照
        // ADC转换完成后处理波形数据
        if (Is_conv_finish && !Is_Pause) { // 波形转换完成且未暂停

            if (TriggerMode == TrigMode_Single) {   // 如果是单次触发模式，那么直接暂停函数
                Is_Pause = true;                    // 这里必然处于运行态，直接置暂停（原来写成取反，容易误读）
                lcd_draw_rect(130,0,190,17,0x1082,1);
                lcd_draw_string(135,0,"STOP",&JetBrainsMono14x18,0xf000,0x1082,-2);
            }

            // 按触发点排序原始采样数据
            SortRawSamplesToBuffer(trigger_pos);
            // 应用时基拉伸/插值处理
            ApplyStretchToBuffer();
            // 构建显示缓冲区
            DSO_BuildShowBuffer();
            // 记录这一帧实际使用的设置，供暂停帧快照返回同源元数据
            s_dso_frame_time_base = (uint8_t) TimeBase;
            s_dso_frame_v_div = (uint8_t) V_div;
            s_dso_frame_couple = (uint8_t) CoupleType;
            s_dso_frame_edge = (uint8_t) EdgeType;
            s_dso_frame_trigger_mode = (uint8_t) TriggerMode;
            // 波形参数统计必须放在刷新波形之前：网格缓冲与原始缓冲共用一块内存，
            // Refresh_DSO_Waveform 会把 raw_sorted_buf 覆盖掉，之后再做 FFT 就没有数据了
            Calculate_WaveParas();
            // 软件触发微调
            software_offset = Software_Trigger_FineTune(DSO_SAMPLE_SHOW_BUFFER, DSO_ShowBuffer_Deep, EdgeType);
            // 刷新LCD波形显示
            Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);
            // 参数一变就更新（Refresh_WaveInfo 内部按字符串比较，没变化不会重画）
            Refresh_WaveInfo();
            // 两行八项参数叠层按 5 Hz 更新，隐藏时不产生文字刷新
            Refresh_DsoMeasureOverlay(false);

            // 重置状态标志
            Is_conv_finish = false;
            Is_Trig = false;

            // 重置定时器计数器
            __HAL_TIM_SET_COUNTER(&htim11, 0);
            __HAL_TIM_SET_COUNTER(&htim8, 0);

            // 重启ADC采样与触发中断
            if (!Dso_RestartAcquisition(true)) {
                capture_fault = true;                           // 交给主循环看门狗重试
            }
        }
        // 静默停采看门狗：运行中如果 DMA 计数器长时间不动，说明 ADC 已经不转换了
        // （OVR/错误态不会报错，只会让缓冲停在原地，画出来就是一条直线）。
        // 这里主动置 capture_fault，让下面的重启逻辑（含完整重配）把它救回来。
        {
            static uint32_t last_ndtr = 0;
            static uint16_t still_count = 0;
            if (!Is_Pause && !capture_fault) {
                uint32_t ndtr_now = __HAL_DMA_GET_COUNTER(&hdma_adc1);
                if (ndtr_now == last_ndtr) {
                    still_count++;
                    if (still_count >= 50U) {                   // 约 500ms 没搬过数据
                        still_count = 0;
                        capture_fault = true;                   // 快速重启一次
                        capture_force_reinit = true;            // 还不行就完整重配（从机可能卡住）
                    }
                } else {
                    still_count = 0;
                    last_ndtr = ndtr_now;
                }
            }
        }
        // 溢出（OVR）巡检：F4 的 ADC 一旦置位 OVR 就会卡住后续转换直至软件清零，
        // 而本工程没有开 ADC 中断，没人清它 —— 表现出来就是"采着采着不动了"。
        // 快档（1MHz 触发）最容易踩到，这里每轮主动清一次，清完 ADC 自己继续。
        if (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_OVR)) {
            __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_OVR);
            ovr_seen_count++;
        }
        // 采集看门狗：启动失败（或运行中出错）时每 200ms 重新武装一次，不再静默定格
        if (capture_fault && !Is_Pause && (osKernelGetTickCount() - capture_retry_tick >= 200U)) {
            capture_retry_tick = osKernelGetTickCount();
            if (Dso_RestartAcquisition(false)) {
                capture_fault = false;
            }
        }

        if (dso_current_page == DSO_PAGE_SETTING) {
            dso_sel_anim_tick(osKernelGetTickCount());
        }

        Wdt_Kick(WDT_DSO);      // 心跳：采集/绘制主循环
        osDelay(10); // 任务延时
    }
}

/* ============================ 界面绘制与刷新函数 ============================ */
/**
 * @brief  绘制触发边沿标识（上升沿/下降沿）
 * @param  x: 标识X坐标
 * @param  y: 标识Y坐标
 * @param  edge_type: 边沿类型（0-上升沿，1-下降沿）
 * @param  color: 标识颜色
 * @retval None
 */
void Draw_TrigEdge(uint16_t x, uint16_t y, uint8_t edge_type,uint16_t color) {
    if (edge_type == EDGE_RISING) {
        lcd_draw_line(x, y+13, x+4, y+13, color);
        lcd_draw_line(x+4, y, x+4, y+13, color);
        lcd_draw_line(x+4, y, x+8, y, color);
        lcd_draw_IsoscelesTriangle(x+4, y+4, Triangle_UP, 5, color);
    } else if (edge_type == EDGE_FALLING) {
        lcd_draw_line(x, y, x+4, y, color);
        lcd_draw_line(x+4, y, x+4, y+13, color);
        lcd_draw_line(x+4, y+13, x+8, y+13, color);
        lcd_draw_IsoscelesTriangle(x+4, y+9, Triangle_DOWN, 5, color);
    }
}

/**
 * @brief  按指定颜色重画一个设置项的顶部栏文字/标识
 * @note   只画该项自身占用的区域，动画帧不重画整个顶部栏
 */
static void dso_sel_draw_setting(int idx, uint16_t color) {
    switch ((DSO_SettingMenu_t) idx) {
        case Setting_TimeBase:
            lcd_draw_rect(7, 2, 57, 16, DSO_TOP_BG_COLOR, 1);
            lcd_draw_string(7, 2, time_base[TimeBase].TimeBase_msg, &JetBrainsMono10x14, color, DSO_TOP_BG_COLOR, 0);
            break;
        case Setting_VoltageDiv:
            lcd_draw_rect(70, 2, 120, 16, DSO_TOP_BG_COLOR, 1);
            lcd_draw_string(70, 2, div_base[V_div].DivBase_msg, &JetBrainsMono10x14, color, DSO_TOP_BG_COLOR, 0);
            break;
        case Setting_TriggerEdge:
            lcd_draw_rect(195, 0, 210, 16, DSO_TOP_BG_COLOR, 1);
            Draw_TrigEdge(199, 2, EdgeType, color);
            break;
        case Setting_TriggerMode:
            lcd_draw_string(243, 0, TriggerMode_Msg[TriggerMode], &yahei16x16, color, DSO_TOP_BG_COLOR, 1);
            break;
        case Setting_CoupleMode:
            lcd_draw_string(290, 2, CoupleType_Msg[CoupleType], &JetBrainsMono10x14, color, DSO_TOP_BG_COLOR, 1);
            break;
        default:
            break;
    }
}

static void dso_sel_anim_stop(void) {
    Gui_Anim_Stop(&s_dso_sel_anim);
    s_dso_sel_from = -1;
    s_dso_sel_to = -1;
}

static void dso_sel_anim_finish(void) {
    if (!Gui_Anim_Active(&s_dso_sel_anim)) {
        return;
    }
    Gui_Anim_Stop(&s_dso_sel_anim);
    if (s_dso_sel_from >= 0 && s_dso_sel_from != s_dso_sel_to) {
        dso_sel_draw_setting(s_dso_sel_from, DSO_UNSEL_COLOR);
    }
    if (s_dso_sel_to >= 0) {
        dso_sel_draw_setting(s_dso_sel_to, DSO_SEL_COLOR);
    }
    s_dso_sel_from = -1;
    s_dso_sel_to = -1;
}

static void dso_sel_anim_start(int from, int to, uint32_t now_ms) {
    dso_sel_anim_finish();
    s_dso_sel_from = from;
    s_dso_sel_to = to;
    if (to < 0) {
        return;
    }
    if (from < 0 || from == to) {
        dso_sel_draw_setting(to, DSO_SEL_COLOR);
        s_dso_sel_from = -1;
        s_dso_sel_to = -1;
        return;
    }
    Gui_Anim_Start(&s_dso_sel_anim, now_ms, DSO_SEL_ANIM_MS, DSO_SEL_ANIM_STEP_MS);
}

static void dso_sel_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0;
    bool finished = false;
    if (!Gui_Anim_Poll(&s_dso_sel_anim, now_ms, &progress, &finished)) {
        return;
    }
    if (s_dso_sel_from >= 0) {
        dso_sel_draw_setting(s_dso_sel_from,
                             Gui_Anim_LerpColor565(DSO_SEL_COLOR, DSO_UNSEL_COLOR, progress));
    }
    if (s_dso_sel_to >= 0) {
        dso_sel_draw_setting(s_dso_sel_to,
                             Gui_Anim_LerpColor565(DSO_UNSEL_COLOR, DSO_SEL_COLOR, progress));
    }
    if (finished) {
        s_dso_sel_from = -1;
        s_dso_sel_to = -1;
    }
}

/**
 * @brief  绘制示波器主界面基础元素（边框、文字、触发标识等）
 * @retval None
 */
static void DrawDsoMainBasicElement(void) {
    dso_sel_anim_stop();

    // 绘制顶部状态栏背景
    lcd_draw_rect(0, 0, 319, 18, 0x1082, 1);
    // 绘制波形显示区域背景
    lcd_draw_rect(0, 18, 319, 221, 0x0000, 1);
    // 绘制底部参数栏背景
    lcd_draw_rect(0, 221, 319, 239, 0x1082, 1);

    // 绘制顶部状态栏文字/标识
    lcd_draw_string(141, 0, "RUN", &JetBrainsMono14x18, 0x07c4, 0x1082, -2);
    lcd_draw_string(7, 2, time_base[TimeBase].TimeBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
    lcd_draw_string(70, 2, div_base[V_div].DivBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
    Draw_TrigEdge(199, 2, EdgeType,0xffff);
    lcd_draw_IsoscelesTriangle(226, 12, Triangle_DOWN, 6, 0xfe60);
    lcd_draw_string(243, 0, TriggerMode_Msg[TriggerMode], &yahei16x16, 0xffff, 0x1082, 1);
    lcd_draw_string(290, 2, CoupleType_Msg[CoupleType], &JetBrainsMono10x14, 0xffff, 0x1082, 1);

    // 绘制底部参数栏文字
    lcd_draw_string(8, 224, "频率:", &yahei12x12, 0xffff, 0x1082, 1);
    lcd_draw_string(121, 224, "占空:", &yahei12x12, 0xffff, 0x1082, 1);
    lcd_draw_string(208, 224, "峰峰值:", &yahei12x12, 0xffff, 0x1082, 1);

    // 刷新波形参数显示
    Refresh_WaveInfo();

    // 绘制垂直参考三角
    lcd_draw_IsoscelesTriangle(7, 119, Triangle_RIGHT, 6, 0x057f);
    // 初始化触发电压
    TriggerVoltage_Set(0);
}

/**
 * @brief  刷新LCD上的波形显示
 * @param  sample_data: 显示缓冲区数据指针
 * @param  h_offset: 水平偏移量
 * @param  v_offset: 垂直偏移量
 * @note   当然可以先画完背景网格，再连线成波形，这样确实方便，但是会导致严重的屏闪。
 *         所以这里创建一个缓冲区，同时绘制背景和波形，随后刷到屏幕上，即可避免屏闪，但是复杂度很高。
 */
static void Refresh_DSO_Waveform(const uint8_t* sample_data, int16_t h_offset, int8_t v_offset) {
    static int16_t last_group_y = -1;
    const uint16_t rows = Dso_WaveVisibleRows();
    const int16_t last_row = (int16_t) rows - 1;
    int16_t final_h_offset = software_offset - h_offset;
    int16_t start_sample_idx = 150 + final_h_offset;
    if (start_sample_idx < 0) start_sample_idx = 0;
    if (start_sample_idx > 300) start_sample_idx = 300;

    const int16_t tri_wave_x0 = (159 + h_offset) - 9;
    const int16_t tri_wave_y0 = 24 - 19;
    const uint16_t tri_color = 0xfe60;
    const uint8_t tri_height = 6;

    // 绘制主波形区域（37列，每列8个像素）
    for (uint8_t col_block = 0; col_block < 37; col_block++) {
        uint16_t* dst = grid_buffer;
        // 填充网格背景
        for (uint16_t row = 0; row < rows; row++) {
            uint8_t byte = grid_data[row][col_block];
            *dst++ = (byte & 0x80) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x40) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x20) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x10) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x08) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x04) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x02) ? GRID_COLOR : BG_COLOR;
            *dst++ = (byte & 0x01) ? GRID_COLOR : BG_COLOR;
        }

        // 计算当前列的波形Y坐标
        int16_t y_cols[8] = {0};
        uint32_t idx = start_sample_idx + col_block * 8;
        for (uint8_t i = 0; i < 8; i++) {
            int32_t raw_y = y_lookup[sample_data[idx++]];
            y_cols[i] = (int16_t)CLAMP(raw_y - v_offset, 0, 200);
        }

        // 绘制波形线段（连接上一列最后一个点）
        if (last_group_y != -1) {
            int16_t min_y = (last_group_y < y_cols[0]) ? last_group_y : y_cols[0];
            int16_t max_y = (last_group_y > y_cols[0]) ? last_group_y : y_cols[0];
            if (max_y > last_row) max_y = last_row;
            for (int16_t y = min_y; y <= max_y; y++) grid_buffer[y * 8 + 0] = WAVE_COLOR;
        } else if (y_cols[0] <= last_row) {
            grid_buffer[y_cols[0] * 8 + 0] = WAVE_COLOR;
        }
        // 绘制当前列内部的波形线段
        for (uint8_t i = 0; i < 7; i++) {
            int16_t min_y = (y_cols[i] < y_cols[i+1]) ? y_cols[i] : y_cols[i+1];
            int16_t max_y = (y_cols[i] > y_cols[i+1]) ? y_cols[i] : y_cols[i+1];
            if (max_y > last_row) max_y = last_row;
            for (int16_t y = min_y; y <= max_y; y++) grid_buffer[y * 8 + (i+1)] = WAVE_COLOR;
        }

        // 绘制触发三角标识
        const int16_t blk_x_start = col_block * 8;
        const int16_t blk_x_end = blk_x_start + 7;
        for (uint8_t i = 0; i < tri_height; i++) {
            const int16_t tx1 = tri_wave_x0 - i;
            const int16_t tx2 = tri_wave_x0 + i;
            const int16_t ty = tri_wave_y0 - i;
            if (ty < 0 || ty > last_row) continue;

            const int16_t dx1 = (tx1 > blk_x_start) ? tx1 : blk_x_start;
            const int16_t dx2 = (tx2 < blk_x_end) ? tx2 : blk_x_end;
            if (dx1 > dx2) continue;

            for (int16_t x = dx1; x <= dx2; x++) {
                grid_buffer[ty * 8 + (x - blk_x_start)] = tri_color;
            }
        }

        // 输出到LCD
        lcd_draw_data(9 + col_block * 8, DSO_WAVE_Y0, 9 + col_block * 8 + 7,
                      (uint16_t) (DSO_WAVE_Y0 + rows - 1U), grid_buffer, (uint16_t) (rows * 8U));
        last_group_y = y_cols[7];
    }

    // 绘制最后5列(301 // 8 = 5)
    uint8_t last_col_block = 37;
    uint16_t* dst_last = grid_buffer;
    // 填充网格背景
    for (uint16_t row = 0; row < rows; row++) {
        uint8_t byte = grid_data[row][last_col_block];
        *dst_last++ = (byte & 0x80) ? GRID_COLOR : BG_COLOR;
        *dst_last++ = (byte & 0x40) ? GRID_COLOR : BG_COLOR;
        *dst_last++ = (byte & 0x20) ? GRID_COLOR : BG_COLOR;
        *dst_last++ = (byte & 0x10) ? GRID_COLOR : BG_COLOR;
        *dst_last++ = (byte & 0x08) ? GRID_COLOR : BG_COLOR;
    }

    // 计算最后列的波形Y坐标
    int16_t y_cols_last[5] = {0};
    uint32_t idx_last = start_sample_idx + last_col_block * 8;
    for (uint8_t i = 0; i < 5; i++) {
        int32_t raw_y = y_lookup[sample_data[idx_last++]];
        y_cols_last[i] = (int16_t)CLAMP(raw_y - v_offset, 0, 200);
    }

    // 绘制最后列的波形线段
    if (last_group_y != -1) {
        int16_t min_y = (last_group_y < y_cols_last[0]) ? last_group_y : y_cols_last[0];
        int16_t max_y = (last_group_y > y_cols_last[0]) ? last_group_y : y_cols_last[0];
        if (max_y > last_row) max_y = last_row;
        for (int16_t y = min_y; y <= max_y; y++) grid_buffer[y * 5 + 0] = WAVE_COLOR;
    }
    for (uint8_t i = 0; i < 4; i++) {
        int16_t min_y = (y_cols_last[i] < y_cols_last[i+1]) ? y_cols_last[i] : y_cols_last[i+1];
        int16_t max_y = (y_cols_last[i] > y_cols_last[i+1]) ? y_cols_last[i] : y_cols_last[i+1];
        if (max_y > last_row) max_y = last_row;
        for (int16_t y = min_y; y <= max_y; y++) grid_buffer[y * 5 + (i+1)] = WAVE_COLOR;
    }

    // 绘制最后列的触发三角标识
    const int16_t blk_x_start_last = last_col_block * 8;
    const int16_t blk_x_end_last = 300;
    for (uint8_t i = 0; i < tri_height; i++) {
        const int16_t tx1 = tri_wave_x0 - i;
        const int16_t tx2 = tri_wave_x0 + i;
        const int16_t ty = tri_wave_y0 - i;
        if (ty < 0 || ty > last_row) continue;

        const int16_t dx1 = (tx1 > blk_x_start_last) ? tx1 : blk_x_start_last;
        const int16_t dx2 = (tx2 < blk_x_end_last) ? tx2 : blk_x_end_last;
        if (dx1 > dx2) continue;

        for (int16_t x = dx1; x <= dx2; x++) {
            grid_buffer[ty * 5 + (x - blk_x_start_last)] = tri_color;
        }
    }

    // 输出最后列到LCD
    lcd_draw_data(9 + last_col_block * 8, DSO_WAVE_Y0, 9 + last_col_block * 8 + 4,
                  (uint16_t) (DSO_WAVE_Y0 + rows - 1U), grid_buffer, (uint16_t) (rows * 5U));
}

/**
 * @brief  刷新LCD上的波形参数（频率、占空比、峰峰值）
 * @retval None
 */
void Refresh_WaveInfo(void) {
    // 只有内容变化才重绘：三个参数都是慢变量，原来每 110ms 无条件刷屏一次
    // （影子缓存 Freq_buf_last 等在 Resume_DsoCoreTask 里清零，表示"必须刷新"）
    format_frequency(Wave_Freq, Freq_buf, sizeof(Freq_buf));
    format_percentage(Wave_Duty, Duty_buf, sizeof(Duty_buf));
    format_voltage(Wave_Vpp, Vpp_buf, sizeof(Vpp_buf));

    if (strcmp(Freq_buf, Freq_buf_last) != 0) {
        memcpy(Freq_buf_last, Freq_buf, sizeof(Freq_buf));
        lcd_draw_rect(40,224,120,236,0x1082,1);
        lcd_draw_string(40, 224, Freq_buf, &MapleMono9x12, 0xffff, 0x1082, 0);
    }
    if (strcmp(Duty_buf, Duty_buf_last) != 0) {
        memcpy(Duty_buf_last, Duty_buf, sizeof(Duty_buf));
        lcd_draw_rect(153,224,195,236,0x1082,1);
        lcd_draw_string(153, 224, Duty_buf, &MapleMono9x12, 0xffff, 0x1082, 0);
    }
    if (strcmp(Vpp_buf, Vpp_buf_last) != 0) {
        memcpy(Vpp_buf_last, Vpp_buf, sizeof(Vpp_buf));
        lcd_draw_rect(253,224,319,236,0x1082,1);
        lcd_draw_string(253, 224, Vpp_buf, &MapleMono9x12, 0xffff, 0x1082, 0);
    }
}

/* ============================ 触发相关函数 ============================ */
/**
 * @brief  触发事件处理函数（硬件触发/定时触发统一处理）
 * @retval None
 */
static void TriggerHandler(void) {
    if (Is_Trig) return; // 已触发则跳过

    // 关闭触发相关中断，防止重复触发
    __HAL_TIM_DISABLE_IT(&htim3, TIM_IT_CC3);
    HAL_TIM_Base_Stop_IT(&htim11);

    // 设置触发状态
    Is_Trig = true;
    trigger_pos = (DSO_Buffer_Size - trigger_ndtr_at_capture) % DSO_Buffer_Size;
    post_trigger_counting = true;
}

/**
 * @brief  设置触发电压
 * @param  offset: 触发电压偏移量（-100 ~ 100）
 * @retval None
 */
void TriggerVoltage_Set(int8_t offset) {
    // 限制偏移量范围
    int8_t offset_safe = CLAMP(offset, -100, 100);
    // 转换为DAC值（0~4095）
    uint16_t dac_value = (uint16_t)(((int32_t)(offset_safe + 100) * 4095 + 100) / 200);
    // 写入DAC（MCP4725_OSC 挂在 I2C1 上，与 SensorTask 读 INA226/TMP102 共用总线，必须加锁）
    if (osMutexAcquire(IIC1_MutexHandle, osWaitForever) == osOK) {
        MCP4725_WriteFast(&hmcp4725_OSC, dac_value, MCP4725_MODE_NORMAL);
        osMutexRelease(IIC1_MutexHandle);
    }

    // 刷新触发电压标识
    lcd_draw_rect(311, 20, 319, 219, 0x0000, 1);
    lcd_draw_IsoscelesTriangle(311, 119 - offset_safe, Triangle_LEFT, 6, 0x07c2);

    // 转换为采样值偏移量（-127 ~ 127）
    trigger_offset = (int8_t)(((int16_t)offset_safe + 100) * 254 / 200 - 127);
}

/**
 * @brief  软件触发微调（在硬件触发基础上优化触发位置）
 * @param  buffer: 显示缓冲区指针（长度必须是 len，含触发点）
 * @param  len:    显示缓冲区实际长度（DSO_ShowBuffer_Deep）
 * @param  edge_type: 触发边沿类型
 * @retval 最优偏移量
 * @note   搜索下标 i 会访问 buffer[i-1] 与 buffer[i+1]，所以合法区间是 [1, len-2]。
 *         旧实现把上界写死成 599（假设缓冲区正好 600 点），但实际是 601 点；
 *         一旦有人按"600 点"理解去调整 DSO_ShowBuffer_Deep，这里就会越界 1 字节。
 *         现在上界由 len 推导，缓冲区长度变化后不需要再改这里（P0-15）。
 */
static int16_t Software_Trigger_FineTune(const uint8_t* buffer, uint16_t len, EdgeType_e edge_type) {
    if ((buffer == NULL) || (len < 3U)) { return 0; }

    const int16_t center = 300;          // 理想触发位置（触发点在显示缓冲第 300 点）
    const int16_t search_range = 125;    // 搜索范围(±)
    const uint8_t edge_threshold = 5;    // 边沿变化阈值
    const uint8_t voltage_window = 5;    // 电压匹配窗口

    uint8_t threshold_value = 127 + trigger_offset; // 触发阈值电压

    int16_t best_offset = 0;
    int32_t best_score = -1;

    // 可用的最大下标：还要能读 buffer[i+1]
    const int16_t last = (int16_t) (len - 2U);
    int16_t i_begin = (int16_t) (center - search_range);
    int16_t i_end   = (int16_t) (center + search_range);
    if (i_begin < 1)    { i_begin = 1; }
    if (i_end > last)   { i_end = last; }

    // 遍历搜索范围内的所有点
    for (int16_t i = i_begin; i <= i_end; i++) {

        // 计算相邻点的电压变化
        uint8_t pos1 = buffer[i-1];
        uint8_t pos2 = buffer[i+1];
        int16_t diff = (int16_t)pos2 - (int16_t)pos1;

        // 判断是否为有效边沿
        bool is_valid_edge = false;
        if (edge_type == EDGE_RISING) {
            is_valid_edge = (diff > edge_threshold) &&
                            (abs((int16_t)buffer[i] - (int16_t)threshold_value) <= voltage_window);
        } else if (edge_type == EDGE_FALLING) {
            is_valid_edge = (diff < -edge_threshold) &&
                            (abs((int16_t)buffer[i] - (int16_t)threshold_value) <= voltage_window);
        }

        // 判断是否为过阈值边沿 (专门用来判断像矩形波这种快边沿)
        bool is_rect_edge = false;
        if (edge_type == EDGE_RISING && diff > 0) {
            is_rect_edge = (pos1 <= threshold_value && threshold_value <= pos2) ||
                           (pos2 <= threshold_value && threshold_value <= pos1);
        }
        if (edge_type == EDGE_FALLING && diff < 0) {
            is_rect_edge = (pos1 <= threshold_value && threshold_value <= pos2) ||
                           (pos2 <= threshold_value && threshold_value <= pos1);
        }

        // 计算评分（越靠近中心评分越高）
        if (is_valid_edge || is_rect_edge) {
            int16_t offset = i - center;
            int32_t score = 10000 - abs(offset) * 100;
            if (score > best_score) {
                best_score = score;
                best_offset = offset;
            }
        }
    }
    return best_offset;
}

/* ============================ 数据处理函数 ============================ */
/**
 * @brief  计算电压档位缩放因子
 * @note   软件进入时计算一次缩放因子，匹配实际
 */
static void Calculat_ZoomFactors(void) {
    for (int i = 0; i < div_num; i++) {
        // 计算实际衰减倍数
        float atten = (div_base[i].attenuation == Attenuation_1) ? 1.0f : (1.0f / UserParam.OSC_Factor);
        // 计算放大倍数
        float gain = 1.0f;
        switch (div_base[i].magnify) {
            case Magnify_1:   gain = 1.0f; break;
            case Magnify_2:   gain = UserParam.OSC_AMP_X2; break;
            case Magnify_4:   gain = UserParam.OSC_AMP_X4; break;
            case Magnify_8:   gain = UserParam.OSC_AMP_X8; break;
            case Magnify_16:  gain = UserParam.OSC_AMP_X16; break;
            case Magnify_32:  gain = UserParam.OSC_AMP_X32; break;
            default: gain = 1.0f; break;
        }
        // 计算最终缩放因子
        div_base[i].zoom_factor = div_base[i].target_gain / (gain * atten);
    }
}

/**
 * @brief  设置电压档位（更新硬件衰减和放大倍数）
 * @param  div_mode: 电压档位
 * @retval None
 */
void Div_Set(Vdiv_e div_mode) {
    OSC_Attenuation_Ctrl(div_base[div_mode].attenuation); // 设置硬件衰减
    OSC_Magnify_Ctrl(div_base[div_mode].magnify);         // 设置硬件放大
}

void TimeBase_Set(TimeBase_e base) {
    AdcTim_OFF();                                       // 关闭TIM8
    HAL_TIM_Base_Stop_IT(&htim11);                      // 关闭TIM11定时中断
    HAL_TIM_IC_Stop_IT(&htim3, TIM_CHANNEL_3);   // 关闭TIM3捕获中断
    Is_Trig = false;                                    // 重置触发标志
    Is_conv_finish = false;                             // 重置ADC转换完成标志
    post_trigger_counting = false;                      // 重置后触发计数标志
    HAL_ADCEx_MultiModeStop_DMA(&hadc1);                // 关闭ADC & DMA

    // 配置TIM8（ADC采样触发源）参数
    __HAL_TIM_SET_PRESCALER(&htim8, time_base[TimeBase].trigger_timer_psc);
    __HAL_TIM_SET_AUTORELOAD(&htim8, time_base[TimeBase].trigger_timer_arr);

    // 配置TIM11（定时触发）参数
    __HAL_TIM_SET_PRESCALER(&htim11, time_base[TimeBase].refresh_timer_psc);
    __HAL_TIM_SET_AUTORELOAD(&htim11, time_base[TimeBase].refresh_timer_arr);

    // 启动ADC DMA采样（失败时置故障标记，由主循环看门狗重试）
    if (!Dso_StartCapture()) {
        capture_fault = true;
    }

    // 启动定时器和中断
    AdcTim_ON();                          // 启动TIM8
    // 自动模式：定时触发一直开着；单次模式：只有处于运行态才补一次触发。
    // 否则在单次模式下暂停着改时基，会自己触发一帧、帧处理又把 Is_Pause 置位，
    // 看起来就像"按一下下键就把波形暂停了"。
    if (TriggerMode != TrigMode_Single || !Is_Pause) {
        HAL_TIM_Base_Start_IT(&htim11);
    }
    HAL_TIM_IC_Start_IT(&htim3, TIM_CHANNEL_3); // 启动TIM3捕获中断
}


/**
 * @brief  将环形缓冲区数据按触发点排序到raw_sorted_buf
 * @param  trigger_pos: 触发点在ADC缓冲区中的位置
 * @note   环形缓冲区，触发点随机，触发点前1440 + 后1440个点，如果经过起始点，就需要根据索引重排序
 */
static void SortRawSamplesToBuffer(uint32_t trigger_pos) {
    const uint32_t pre_len = PRE_TRIGGER_POINTS;  // 触发前采样点数
    const uint32_t post_len = POST_TRIGGER_POINTS;// 触发后采样点数

    // 复制触发前数据
    if (trigger_pos >= pre_len) {
        memcpy(raw_sorted_buf, &DSO_ADC_BUFFER[trigger_pos - pre_len], pre_len);
    } else {
        // 环形缓冲区跨边界处理
        uint32_t len1 = pre_len - trigger_pos;
        memcpy(raw_sorted_buf, &DSO_ADC_BUFFER[DSO_Buffer_Size - len1], len1);
        memcpy(raw_sorted_buf + len1, DSO_ADC_BUFFER, trigger_pos);
    }

    // 复制触发点
    raw_sorted_buf[pre_len] = DSO_ADC_BUFFER[trigger_pos];

    // 复制触发后数据
    uint32_t next_pos = (trigger_pos + 1) % DSO_Buffer_Size;
    if (next_pos + post_len <= DSO_Buffer_Size) {
        memcpy(&raw_sorted_buf[pre_len + 1], &DSO_ADC_BUFFER[next_pos], post_len);
    } else {
        // 环形缓冲区跨边界处理
        uint32_t len1 = DSO_Buffer_Size - next_pos;
        memcpy(&raw_sorted_buf[pre_len + 1], &DSO_ADC_BUFFER[next_pos], len1);
        memcpy(&raw_sorted_buf[pre_len + 1 + len1], DSO_ADC_BUFFER, post_len - len1);
    }


}

/**
 * @brief  Catmull-Rom插值算法（用于波形拉伸）仅仅适用于时基很酷的情况
 * @param  p0-p3: 插值相邻四个点
 * @param  t: 插值系数（0~1）
 * @retval 插值结果
 */
static uint8_t CatmullRomInterp(uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;

    // Catmull-Rom插值公式
    float a = -0.5f * p0 + 1.5f * p1 - 1.5f * p2 + 0.5f * p3;
    float b = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    float c = -0.5f * p0 + 0.5f * p2;
    float d = p1;

    float value = a * t3 + b * t2 + c * t + d;
    // 限制输出范围
    if (value < 0.0f) return 0;
    if (value > 255.0f) return 255;
    return (uint8_t)value;
}

/**
 * @brief  取当前电压档位对应的原点偏置校正量
 * @retval 校正量（定义：UserParam.OSC_Original_Xx = 理想值128 - 实际空载ADC值）
 * @note   显示码值 = 128 + (原始码值 + 校正量 - 128) * zoom，统计波形参数时也要反算回去
 */
static int16_t Current_Original_Offset(void) {
    switch (V_div) {
        case div_10mv:  return UserParam.OSC_Original_X32;
        case div_20mv:  return UserParam.OSC_Original_X16;
        case div_50mv:  return UserParam.OSC_Original_X8;
        case div_100mv: return UserParam.OSC_Original_X4;
        case div_200mv: return UserParam.OSC_Original_X2;
        case div_500mv: return UserParam.OSC_Original_X4;
        case div_1v:    return UserParam.OSC_Original_X2;
        case div_2v:    return UserParam.OSC_Original;
        default:        return 0;
    }
}

/**
 * @brief  对采样数据应用时基拉伸/插值处理 / 原点偏移校准及电压缩放
 * @retval None
 */
static void ApplyStretchToBuffer(void) {

    // 拉伸因子直接取自时基表：三重交替把真实采样率抬到 3.2 MSa/s，
    // 同样显示窗口内的真实点变多了，原来靠插值撑出来的几档倍率相应下降
    const float stretch_factor = time_base[TimeBase].stretch;

    // 时基拉伸处理
    if (stretch_factor <= 1.1f) {
        // 拉伸因子≤1.1时直接复制（避免精度原因取1.1f）
        memcpy(stretched_buf, raw_sorted_buf, SORTED_BUF_SIZE);
    } else {
        // 拉伸因子>1.1时进行Catmull-Rom插值
        // 优化：1/stretch_factor 只算一次（原来是每个点做一次除法）；
        //       抽头由 13 个减到 5 个，覆盖范围不变（仍是 ±0.9 个样本），
        //       5µs 档每帧插值次数 37k → 14k，耗时约 8~10ms 降到 3~4ms。
        const float inv_stretch = 1.0f / stretch_factor;
        const float tap_step    = 0.45f;
        const float pos_max     = (float)(SORTED_BUF_SIZE - 2);   // 保证 idx+1 不越界
        for (int i = 0; i < SORTED_BUF_SIZE; i++) {
            float raw_pos = (float)i * inv_stretch;
            uint8_t max_val = 0;
            // 多组插值取最大值（提升波形清晰度）
            for (int k = -2; k <= 2; k++) {
                float pos = raw_pos + (float)k * tap_step;
                if (pos < 0.0f) pos = 0.0f;                     // 端点钳位，避免末尾出现黑点
                if (pos > pos_max) pos = pos_max;
                uint32_t idx = (uint32_t)pos;
                float t = pos - (float)idx;
                // 处理边界点
                uint8_t p0 = raw_sorted_buf[(idx == 0) ? 0 : idx - 1];
                uint8_t p1 = raw_sorted_buf[idx];
                uint8_t p2 = raw_sorted_buf[idx + 1];
                uint8_t p3 = raw_sorted_buf[(idx + 2 >= SORTED_BUF_SIZE) ? SORTED_BUF_SIZE - 1 : idx + 2];
                // 插值计算
                uint8_t interp_val = CatmullRomInterp(p0, p1, p2, p3, t);
                if (interp_val > max_val) max_val = interp_val;
            }
            stretched_buf[i] = max_val;
        }
    }

    // 根据电压档位获取对应的偏置校正量（统计函数里也要用，抽成公用函数）
    int16_t offset_calib = Current_Original_Offset();

    // 5. 应用偏置校正 + 围绕理想原点的电压缩放
    for (int i = 0; i < SORTED_BUF_SIZE; i++) {
        const int16_t IDEAL_ORIGIN = 128;
        float code = (float)stretched_buf[i];

        // 偏置校正
        float calibrated_code = code + (float)offset_calib;
        // 围绕理想原点(128)进行电压档位缩放
        float final_code = (float)IDEAL_ORIGIN + (calibrated_code - (float)IDEAL_ORIGIN) * div_base[V_div].zoom_factor;
        // 钳位到8bit显示范围(0-255)
        stretched_buf[i] = (uint8_t) CLAMP(final_code, 0.0f, 255.0f);
    }
}

/**
 * @brief  构建显示缓冲区（峰值抽取，将多采样点合并为单个显示点）
 * @retval None
 */
void DSO_BuildShowBuffer(void) {
    // 处理前触发区域（0~299）：PRE_TRIGGER_POINTS → 300个显示点
    for (int show_idx = 0; show_idx < 300; show_idx++) {
        uint32_t m_start = (show_idx * PRE_TRIGGER_POINTS) / 300;
        uint32_t m_end   = (((show_idx + 1) * PRE_TRIGGER_POINTS) + 299) / 300 - 1;
        uint8_t max_val = 0;
        // 抽取区间内最大值
        for (uint32_t m = m_start; m <= m_end; m++) {
            uint8_t val = stretched_buf[m];
            if (val > max_val) max_val = val;
        }
        DSO_SAMPLE_SHOW_BUFFER[show_idx] = max_val;
    }

    // 处理触发点（300）
    DSO_SAMPLE_SHOW_BUFFER[300] = stretched_buf[PRE_TRIGGER_POINTS];

    // 处理后触发区域（301~600）：POST_TRIGGER_POINTS → 300个显示点
    for (int show_idx = 301; show_idx < DSO_ShowBuffer_Deep; show_idx++) {
        int r_k = show_idx - 301;
        uint32_t b_start = (r_k * POST_TRIGGER_POINTS) / 300;
        uint32_t b_end   = (((r_k + 1) * POST_TRIGGER_POINTS) + 299) / 300 - 1;
        uint8_t max_val = 0;
        // 抽取区间内最大值
        for (uint32_t b = b_start; b <= b_end; b++) {
            uint8_t val = stretched_buf[PRE_TRIGGER_POINTS + 1 + b];
            if (val > max_val) max_val = val;
        }
        DSO_SAMPLE_SHOW_BUFFER[show_idx] = max_val;
    }
}

/* ============================ 时间参数边沿测量 ============================ */
/**
 * @brief  相邻采样点之间对阈值交点做线性插值，返回相对帧起点的时间 (s)
 * @note   调用时 i0/i1 必须相邻，且两点跨过 threshold。
 */
static float Dso_TimeCross(const uint8_t *raw, uint16_t i0, uint16_t i1, float threshold, float dt) {
    const float v0 = (float) raw[i0];
    const float v1 = (float) raw[i1];
    const float dv = v1 - v0;
    float frac = 0.0f;

    if (dv > 1e-6f || dv < -1e-6f) frac = (threshold - v0) / dv;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    return ((float) i0 + frac) * dt;
}

/**
 * @brief  从同一帧原始采样计算上升/下降时间与正/负脉宽
 * @param  raw      已按触发位置排序的 2881 点原始缓冲（未拉伸，采样间隔=1/sample_rate）
 * @param  raw_min  当前帧原始码最小值
 * @param  raw_max  当前帧原始码最大值
 * @note   50% 边沿用 10% 幅度的迟滞状态机识别，边沿时刻线性插值到 50% 幅度；
 *         上升/下降时间分别为 10%→90% 和 90%→10%；正/负脉宽分别为 50% 上升沿→下降沿、
 *         下降沿→上升沿。四项分别统计帧内最多前 32 个完整事件的平均值，无有效事件时对应位无效。
 */
static void Dso_MeasureTiming(const uint8_t *raw, uint8_t raw_min, uint8_t raw_max) {
    const float dt = 1.0f / (float) time_base[TimeBase].sample_rate;
    const float span = (float) (raw_max - raw_min);
    const float low10 = (float) raw_min + span * 0.10f;
    const float mid = (float) raw_min + span * 0.50f;
    const float high90 = (float) raw_min + span * 0.90f;
    float hyst;
    float low_hyst;
    float high_hyst;
    uint8_t state = 0U;                 // 0=未定，1=低电平，2=高电平（20% 迟滞）
    uint16_t edges = 0U;
    bool have_rise = false;             // 已记录上升沿，等待下降沿完成正脉宽
    bool have_fall = false;             // 已记录下降沿，等待上升沿完成负脉宽
    float last_rise = 0.0f;
    float last_fall = 0.0f;
    float rise_sum = 0.0f;
    float fall_sum = 0.0f;
    float pos_sum = 0.0f;
    float neg_sum = 0.0f;
    uint16_t rise_cnt = 0U;
    uint16_t fall_cnt = 0U;
    uint16_t pos_cnt = 0U;
    uint16_t neg_cnt = 0U;

    s_dso_meas.rise_time = 0.0f;
    s_dso_meas.fall_time = 0.0f;
    s_dso_meas.pos_width = 0.0f;
    s_dso_meas.neg_width = 0.0f;
    s_dso_meas.timing_valid = 0U;

    if (span < (float) DSO_TIME_MIN_AMP_CODES) return;
    hyst = span * 0.10f;
    if (hyst < 1.0f) hyst = 1.0f;
    low_hyst = mid - hyst;
    high_hyst = mid + hyst;

    if ((float) raw[0] >= high_hyst) state = 2U;
    else if ((float) raw[0] <= low_hyst) state = 1U;

    for (uint16_t i = 1U; i < SORTED_BUF_SIZE && edges < DSO_TIME_MAX_EDGES; i++) {
        const float v = (float) raw[i];

        if (state == 0U) {
            if (v >= high_hyst) state = 2U;
            else if (v <= low_hyst) state = 1U;
            continue;
        }

        if (state == 1U) {
            uint16_t j;
            uint16_t m;
            int32_t k;
            float t50;
            float t10;
            bool reached90 = false;

            if (v < high_hyst) continue;

            /* 找到本次高于 50% 的连续段起点，再插值得到真正的 50% 上升交点 */
            j = i;
            while (j > 0U && (float) raw[j - 1U] >= mid) j--;
            if (j == 0U || (float) raw[j] < mid) continue;
            t50 = Dso_TimeCross(raw, (uint16_t) (j - 1U), j, mid, dt);
            state = 2U;
            edges++;

            if (have_rise) {
                pos_sum += t50 - last_rise;
                pos_cnt++;
            }
            have_rise = true;
            last_rise = t50;
            if (have_fall) {
                neg_sum += t50 - last_fall;
                neg_cnt++;
                have_fall = false;
            }

            /* 10% 交点：从 50% 交点向后找最近一次从低到高越过 low10 的位置 */
            k = (int32_t) j - 1;
            while (k >= 0 && (float) raw[k] > low10) k--;
            if (k < 0) continue;
            t10 = Dso_TimeCross(raw, (uint16_t) k, (uint16_t) (k + 1), low10, dt);

            /* 90% 交点：只允许在本边沿内向前找，遇到回到 50% 以下即放弃 */
            m = j;
            if ((float) raw[m] >= high90) {
                reached90 = true;
            } else {
                while (m + 1U < SORTED_BUF_SIZE) {
                    m++;
                    if ((float) raw[m] >= high90) { reached90 = true; break; }
                    if ((float) raw[m] <= mid) break;
                }
            }
            if (reached90 && m > 0U && (float) raw[m - 1U] < high90) {
                const float t90 = Dso_TimeCross(raw, (uint16_t) (m - 1U), m, high90, dt);
                const float tr = t90 - t10;
                if (tr > 0.0f) {
                    rise_sum += tr;
                    rise_cnt++;
                }
            }
        } else { /* state == 2U */
            uint16_t j;
            uint16_t m;
            int32_t k;
            float t50;
            float t90;
            bool reached10 = false;

            if (v > low_hyst) continue;

            /* 找到本次不高于 50% 的连续段起点，再插值得到真正的 50% 下降交点 */
            j = i;
            while (j > 0U && (float) raw[j - 1U] <= mid) j--;
            if (j == 0U || (float) raw[j] > mid) continue;
            t50 = Dso_TimeCross(raw, (uint16_t) (j - 1U), j, mid, dt);
            state = 1U;
            edges++;

            if (have_rise) {
                pos_sum += t50 - last_rise;
                pos_cnt++;
                have_rise = false;
            }
            have_fall = true;
            last_fall = t50;

            /* 90% 交点：从 50% 交点向前找，途中回到 50% 及以下即放弃 */
            k = (int32_t) j - 1;
            while (k >= 0) {
                if ((float) raw[k] >= high90) break;
                if ((float) raw[k] <= mid) { k = -1; break; }
                k--;
            }
            if (k < 0) continue;
            t90 = Dso_TimeCross(raw, (uint16_t) k, (uint16_t) (k + 1), high90, dt);

            /* 10% 交点：只允许在本边沿内向前找，遇到回到 50% 及以上即放弃 */
            m = j;
            if ((float) raw[m] <= low10) {
                reached10 = true;
            } else {
                while (m + 1U < SORTED_BUF_SIZE) {
                    m++;
                    if ((float) raw[m] <= low10) { reached10 = true; break; }
                    if ((float) raw[m] >= mid) break;
                }
            }
            if (reached10 && m > 0U && (float) raw[m - 1U] > low10) {
                const float t10 = Dso_TimeCross(raw, (uint16_t) (m - 1U), m, low10, dt);
                const float tf = t10 - t90;
                if (tf > 0.0f) {
                    fall_sum += tf;
                    fall_cnt++;
                }
            }
        }
    }

    if (rise_cnt > 0U) {
        s_dso_meas.rise_time = rise_sum / (float) rise_cnt;
        s_dso_meas.timing_valid |= DSO_TIME_RISE_VALID;
    }
    if (fall_cnt > 0U) {
        s_dso_meas.fall_time = fall_sum / (float) fall_cnt;
        s_dso_meas.timing_valid |= DSO_TIME_FALL_VALID;
    }
    if (pos_cnt > 0U) {
        s_dso_meas.pos_width = pos_sum / (float) pos_cnt;
        s_dso_meas.timing_valid |= DSO_TIME_POSPW_VALID;
    }
    if (neg_cnt > 0U) {
        s_dso_meas.neg_width = neg_sum / (float) neg_cnt;
        s_dso_meas.timing_valid |= DSO_TIME_NEGPW_VALID;
    }
}

/* ============================ 波形参数计算与格式化函数 ============================ */
/**
 * @brief  计算波形参数（频率、占空比、峰峰值）
 * @retval None
 */
static void Calculate_WaveParas(void) {
    // 统计对象换成"原始采样"：显示缓冲 DSO_SAMPLE_SHOW_BUFFER 已经被钳位到 0~255，
    // 超量程的波形会被压平导致读数偏小；而且它只有屏幕上的 301 列（由 601 点抽取）；
    // 2881 点原始数据也才能给 FFT 用。
    // 注意：本函数必须在 Refresh_DSO_Waveform 之前调用——网格缓冲与原始缓冲共用内存，
    // 刷新波形会把 raw_sorted_buf 覆盖掉。
    const uint8_t *raw = raw_sorted_buf;
    uint8_t raw_max = raw[0];                        // 波形最大值
    uint8_t raw_min = raw[0];                        // 波形最小值
    uint32_t raw_sum = 0U;                           // 一帧原始码值之和
    uint32_t raw_sq_sum = 0U;                        // 一帧原始码值平方和，2881×255² < 2^32

    // 遍历原始缓冲区统计最大/最小值
    for (uint16_t i = 0; i < SORTED_BUF_SIZE; i++) {
        uint8_t val = raw[i];
        raw_sum += val;
        raw_sq_sum += (uint32_t) val * val;
        if (val > raw_max) raw_max = val;
        if (val < raw_min) raw_min = val;
    }

    // 峰峰值：原始码差 → 屏幕码差要乘电压档位的软件缩放因子（见 ApplyStretchToBuffer），
    // 满 256 码对应 div_value*8 伏（一屏 8 格）
    float zoom = div_base[V_div].zoom_factor;
    if (zoom < 0.01f) zoom = 0.01f;                  // 防除零（理论上不会发生）
    Wave_Vpp = (float)(raw_max - raw_min) * zoom / 256.0f * (div_base[V_div].div_value * 8.0f);

    // 四项绝对电压参数：必须先去掉各档零点误差再缩放，不能直接用 8 位显示码换算。
    const float volts_per_code = zoom / 256.0f * (div_base[V_div].div_value * 8.0f);
    const float mean_raw = (float) raw_sum / (float) SORTED_BUF_SIZE;
    const float mean_sq_raw = (float) raw_sq_sum / (float) SORTED_BUF_SIZE;
    const float zero_err = (float) Current_Original_Offset() - 128.0f;
    float mean_sq_cal = mean_sq_raw + 2.0f * zero_err * mean_raw + zero_err * zero_err;
    if (mean_sq_cal < 0.0f) mean_sq_cal = 0.0f;

    s_dso_meas.vmax = ((float) raw_max + zero_err) * volts_per_code;
    s_dso_meas.vmin = ((float) raw_min + zero_err) * volts_per_code;
    s_dso_meas.vavg = (mean_raw + zero_err) * volts_per_code;
    s_dso_meas.vrms = volts_per_code * sqrtf(mean_sq_cal);
    s_dso_meas.valid = true;
    s_dso_meas.clipped = (raw_min == 0U) || (raw_max == 255U);
    Dso_MeasureTiming(raw, raw_min, raw_max);

    // 占空比：触发阈值是"显示码值"(127+trigger_offset)，按
    // 显示 = 128 + (原始 + 校正量 - 128)*zoom 反算回原始码值，再统计高电平点数
    float raw_threshold = 128.0f + ((float)(127 + trigger_offset) - 128.0f) / zoom
                          - (float)Current_Original_Offset();
    uint16_t high_cnt = 0;                           // 高电平计数
    for (uint16_t i = 0; i < SORTED_BUF_SIZE; i++) {
        if ((float)raw[i] >= raw_threshold) high_cnt++;
    }
    Wave_Duty = (float)high_cnt / (float)SORTED_BUF_SIZE * 100.0f;                 // 占空比 (%)

    // 频率：对同一次采样的原始数据做 FFT
    Wave_Freq = Get_Main_AC_Freq(raw, time_base[TimeBase].sample_rate) / 1000.0f;  // FFT计算频率 (KHz)
}

/**
 * @brief  格式化频率字符串（适配不同量程显示）
 * @param  freq_khz: 频率值 (KHz)
 * @param  buffer: 输出缓冲区
 * @param  buffer_size: 缓冲区大小
 * @retval None
 */
static void format_frequency(float freq_khz, char *buffer, size_t buffer_size) {
    float rounded;

    // <10KHz：保留3位小数
    if (freq_khz < 10.0f) {
        rounded = roundf(freq_khz * 1000.0f) / 1000.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 3, 0, 0, "KHz");
        return;
    }

    // 10~100KHz：保留2位小数，整数补零到2位
    if (freq_khz < 100.0f) {
        rounded = roundf(freq_khz * 100.0f) / 100.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 2, 5, FMT_ZERO_PAD, "KHz");
        return;
    }

    // ≥100KHz：保留1位小数，整数补零到3位
    rounded = roundf(freq_khz * 10.0f) / 10.0f;
    fmt_fixed_unit(buffer, buffer_size, rounded, 1, 5, FMT_ZERO_PAD, "KHz");
}

/**
 * @brief  格式化百分比字符串（占空比专用）
 * @param  value: 百分比值
 * @param  buffer: 输出缓冲区
 * @param  buffer_size: 缓冲区大小
 * @retval None
 */
static void format_percentage(float value, char *buffer, size_t buffer_size) {
    float rounded;

    // <10%：保留2位小数
    if (value < 10.0f) {
        rounded = roundf(value * 100.0f) / 100.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 2, 0, 0, "%");
        return;
    }

    // ≥10%：保留1位小数，整数补零到2位
    rounded = roundf(value * 10.0f) / 10.0f;

    if (rounded >= 100.0f - 1e-6f) {
        snprintf(buffer, buffer_size, "100%%");
    } else {
        fmt_fixed_unit(buffer, buffer_size, rounded, 1, 4, FMT_ZERO_PAD, "%");
    }
}

/**
 * @brief  格式化电压字符串（Vpp 与叠层电压参数共用；按绝对值适配 mV/V 并保留正负号）
 * @param  voltage_v: 电压值 (V)
 * @param  buffer: 输出缓冲区
 * @param  buffer_size: 缓冲区大小
 * @retval None
 */
static void format_voltage(float voltage_v, char *buffer, size_t buffer_size) {
    float magnitude = fabsf(voltage_v);
    float signed_mv = voltage_v * 1000.0f;
    float rounded;

    // 按绝对值选单位，数值保留正负号（VMIN 等参数可能为负）
    if (magnitude < 1.0f) {
        float value = magnitude * 1000.0f;

        // <10mV：保留3位小数
        if (value < 10.0f) {
            rounded = roundf(signed_mv * 1000.0f) / 1000.0f;
            fmt_fixed_unit(buffer, buffer_size, rounded, 3, 0, 0, "mV");
            return;
        }

        // 10~100mV：保留2位小数，整数补零到2位
        if (value < 100.0f) {
            rounded = roundf(signed_mv * 100.0f) / 100.0f;
            fmt_fixed_unit(buffer, buffer_size, rounded, 2, 5, FMT_ZERO_PAD, "mV");
            return;
        }

        // 100~1000mV：保留1位小数，整数补零到3位
        rounded = roundf(signed_mv * 10.0f) / 10.0f;
        if (fabsf(rounded) < 1000.0f) {
            fmt_fixed_unit(buffer, buffer_size, rounded, 1, 5, FMT_ZERO_PAD, "mV");
            return;
        }

        // ≥1000mV：转换回V单位
        voltage_v = rounded / 1000.0f;
        magnitude = fabsf(voltage_v);
    }

    // ≥1V：以V为单位显示
    // 1~10V：保留3位小数
    if (magnitude < 10.0f) {
        rounded = roundf(voltage_v * 1000.0f) / 1000.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 3, 0, 0, "V");
        return;
    }

    // ≥10V：保留2位小数，整数补零到2位
    rounded = roundf(voltage_v * 100.0f) / 100.0f;
    fmt_fixed_unit(buffer, buffer_size, rounded, 2, 5, FMT_ZERO_PAD, "V");
}

/**
 * @brief  格式化时间字符串（ns/us/ms/s，最多 8 个可见字符，适配 49px 数值域）
 * @param  seconds: 时间值 (s)
 * @param  buffer: 输出缓冲区
 * @param  buffer_size: 输出缓冲区长度
 * @retval None
 */
static void format_time(float seconds, char *buffer, size_t buffer_size) {
    float magnitude = fabsf(seconds);
    float scaled;
    float rounded;
    const char *unit;

    if (magnitude < 1e-6f) {
        scaled = seconds * 1e9f;
        unit = "ns";
    } else if (magnitude < 1e-3f) {
        scaled = seconds * 1e6f;
        unit = "us";
    } else if (magnitude < 1.0f) {
        scaled = seconds * 1e3f;
        unit = "ms";
    } else {
        scaled = seconds;
        unit = "s";
    }

    magnitude = fabsf(scaled);
    if (magnitude < 10.0f) {
        rounded = roundf(scaled * 1000.0f) / 1000.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 3, 0, 0, unit);
    } else if (magnitude < 100.0f) {
        rounded = roundf(scaled * 100.0f) / 100.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 2, 5, FMT_ZERO_PAD, unit);
    } else {
        rounded = roundf(scaled * 10.0f) / 10.0f;
        fmt_fixed_unit(buffer, buffer_size, rounded, 1, 5, FMT_ZERO_PAD, unit);
    }
}

/* ============================ 长按 SET 电压参数叠层 ============================ */
/**
 * @brief  当前允许波形绘制的行数：叠层显示时让出波形区底部 32 行（两行小字面板）
 */
static uint16_t Dso_WaveVisibleRows(void) {
    return s_dso_meas_show ? (uint16_t) (DSO_MEAS_Y0 - DSO_WAVE_Y0) : DSO_WAVE_ROWS;
}

/**
 * @brief  计算 Mono5x7 在指定字间距时的可见宽度（小数点按实际步进）
 */
static uint16_t Dso_Mono5x7Width(const char *text, int8_t spacing) {
    uint16_t width = 0;
    uint16_t count = 0;
    uint16_t dot_width = (uint16_t) ((Mono5x7.font_width * 6U) / 10U + 1U);

    while (*text) {
        width = (uint16_t) (width + ((*text == '.') ? dot_width : Mono5x7.font_width));
        count++;
        text++;
    }
    if (spacing > 0 && count > 1U) width = (uint16_t) (width + (count - 1U) * (uint16_t) spacing);
    return width;
}

/**
 * @brief  格式化叠层中的一项（0-3 电压，4-7 时间）：无效显示 "--"，ADC 触轨时前面加 "~"
 */
static void dso_format_measure_value(unsigned idx, char *buffer, size_t buffer_size) {
    static const uint8_t time_valid[4] = {
        DSO_TIME_RISE_VALID, DSO_TIME_FALL_VALID,
        DSO_TIME_POSPW_VALID, DSO_TIME_NEGPW_VALID
    };
    const float voltages[4] = {s_dso_meas.vmax, s_dso_meas.vmin, s_dso_meas.vavg, s_dso_meas.vrms};
    const float times[4] = {s_dso_meas.rise_time, s_dso_meas.fall_time,
                            s_dso_meas.pos_width, s_dso_meas.neg_width};
    char raw[12];

    if (!s_dso_meas.valid) {
        snprintf(buffer, buffer_size, "--");
        return;
    }
    if (idx < 4U) {
        format_voltage(voltages[idx], raw, sizeof(raw));
    } else if (idx < 8U) {
        if ((s_dso_meas.timing_valid & time_valid[idx - 4U]) == 0U) {
            snprintf(buffer, buffer_size, "--");
            return;
        }
        format_time(times[idx - 4U], raw, sizeof(raw));
    } else {
        snprintf(buffer, buffer_size, "--");
        return;
    }
    snprintf(buffer, buffer_size, s_dso_meas.clipped ? "~%s" : "%s", raw);
}

/**
 * @brief  刷新八项参数的数值文字；标签和底板只由 Dso_DrawMeasurePanel 画一次
 */
static void Refresh_DsoMeasureOverlay(bool force) {
    uint32_t now;
    char text[12];
    int8_t spacing;
    uint16_t left;
    uint16_t y;

    if (!s_dso_meas_show) return;

    now = osKernelGetTickCount();
    if (!force && (uint32_t) (now - s_dso_meas_tick) < DSO_MEAS_REFRESH_MS) return;
    s_dso_meas_tick = now;

    for (unsigned i = 0; i < (DSO_MEAS_ROWS * DSO_MEAS_COLS); i++) {
        dso_format_measure_value(i, text, sizeof(text));
        if (strcmp(text, s_dso_meas_last[i]) == 0) continue;

        memcpy(s_dso_meas_last[i], text, sizeof(text));
        spacing = (Dso_Mono5x7Width(text, 1) <= DSO_MEAS_VALUE_W) ? 1 : 0;
        left = (uint16_t) (s_dso_meas_label_x[i % DSO_MEAS_COLS] + DSO_MEAS_VALUE_X_OFF);
        y = (uint16_t) (DSO_MEAS_TEXT_Y + (uint16_t) (i / DSO_MEAS_COLS) * DSO_MEAS_ROW_H);
        lcd_draw_rect(left, y,
                      (uint16_t) (left + DSO_MEAS_VALUE_W - 1U),
                      (uint16_t) (y + 6U), DSO_MEAS_BG_COLOR, 1);
        lcd_draw_string(left, y, text, &Mono5x7,
                        DSO_MEAS_VALUE_COLOR, DSO_MEAS_BG_COLOR, spacing);
    }
}

/**
 * @brief  画叠层的不透明底板、细边框和八个英文标签，并立即刷新当前数值
 */
static void Dso_DrawMeasurePanel(void) {
    lcd_draw_rect(DSO_MEAS_X0, DSO_MEAS_Y0, DSO_MEAS_X1, DSO_MEAS_Y1, DSO_MEAS_BG_COLOR, 1);
    lcd_draw_rect(DSO_MEAS_X0, DSO_MEAS_Y0, DSO_MEAS_X1, DSO_MEAS_Y1, DSO_MEAS_BORDER_COLOR, 0);

    for (unsigned i = 0; i < (DSO_MEAS_ROWS * DSO_MEAS_COLS); i++) {
        const uint16_t x = s_dso_meas_label_x[i % DSO_MEAS_COLS];
        const uint16_t y = (uint16_t) (DSO_MEAS_TEXT_Y + (uint16_t) (i / DSO_MEAS_COLS) * DSO_MEAS_ROW_H);
        lcd_draw_string(x, y, s_dso_meas_labels[i], &Mono5x7,
                        DSO_MEAS_LABEL_COLOR, DSO_MEAS_BG_COLOR, 1);
    }

    memset(s_dso_meas_last, 0, sizeof(s_dso_meas_last));
    Refresh_DsoMeasureOverlay(true);
}

/**
 * @brief  设置（时基/档位/耦合）变化后作废旧帧读数，暂停时也能立即显示 "--"
 */
static void Dso_InvalidateMeasurements(void) {
    s_dso_meas.valid = false;
    s_dso_meas.clipped = false;
    s_dso_meas.timing_valid = 0U;
    Refresh_DsoMeasureOverlay(true);
}

/**
 * @brief  长按 SET 切换叠层：显示时裁掉底部波形并画面板，关闭时恢复完整波形。
 * @note   用最近一帧显示缓冲立即重画，所以暂停时也能马上看到开关效果。
 */
static void Dso_ToggleMeasureOverlay(void) {
    s_dso_meas_show = !s_dso_meas_show;

    if (s_dso_meas_show) {
        Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);
        Dso_DrawMeasurePanel();
    } else {
        memset(s_dso_meas_last, 0, sizeof(s_dso_meas_last));
        Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);
    }
}

/* ============================ 三重交替采样（ADC1+ADC2+ADC3） ============================ */
/*
 * 三个 ADC 采同一个引脚 PA3（ADC123_IN3），由主机 ADC1 的外部触发（TIM8 TRGO）统一发起；
 * 采样时刻由 ADC_CCR.DELAY 错开（5 个 ADCCLK ≈ 139 ns），DMA（模式1）从公共数据寄存器 CDR
 * 逐个字节搬运。实测每来一次触发，DMA 搬回 4 个字节、且相邻样本间隔相等，所以
 * 合成采样率 = 4 × 触发率（用 1kHz 正弦反推过：一个周期 320 个样本，误差 0.03%）。
 * 单 ADC 上限约 2.4 MSa/s，快档靠三重交替做到 3.2 MSa/s（触发 800kHz）。
 */
static ADC_HandleTypeDef s_dso_hadc2;                  // 从机 ADC2
static ADC_HandleTypeDef s_dso_hadc3;                  // 从机 ADC3
static bool              s_adc_multi = true;           // true: 三重交替；false: 只用 ADC1（校准流程）

void DSO_ADC_SetMulti(bool on) {
    s_adc_multi = on;
}

/**
 * @brief  配置一个参与多模式的 ADC（主机/从机参数略有差别）
 * @param  h: ADC 句柄
 * @param  inst: ADC1/ADC2/ADC3
 * @param  is_master: 主机(ADC1)负责外部触发与 DMA 请求，从机只跟着多模式硬件走
 */
static void dso_adc_config(ADC_HandleTypeDef *h, ADC_TypeDef *inst, bool is_master) {
    ADC_ChannelConfTypeDef ch = {0};

    h->Instance = inst;
    h->Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV2;   // ADCCLK = 72/2 = 36 MHz
    h->Init.Resolution            = ADC_RESOLUTION_8B;          // 8 位（与 8 位采样缓冲一致）
    h->Init.ScanConvMode          = DISABLE;                    // 单通道
    h->Init.ContinuousConvMode    = DISABLE;                    // 不连续转换，由 TIM8 触发
    h->Init.DiscontinuousConvMode = DISABLE;
    h->Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    h->Init.NbrOfConversion       = 1;
    h->Init.EOCSelection          = ADC_EOC_SEQ_CONV;
    if (is_master) {
        h->Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_RISING;
        h->Init.ExternalTrigConv      = ADC_EXTERNALTRIGCONV_T8_TRGO;
        h->Init.DMAContinuousRequests = ENABLE;
    } else {
        // 从机的触发由多模式硬件统一调度，自己的触发源与 DMA 请求都不参与
        h->Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
        h->Init.ExternalTrigConv      = ADC_EXTERNALTRIGCONV_T8_TRGO;
        h->Init.DMAContinuousRequests = DISABLE;
    }
    if (HAL_ADC_Init(h) != HAL_OK) {
        Error_Handler();
    }

    ch.Channel      = ADC_CHANNEL_3;                 // PA3 = ADC123_IN3
    ch.Rank         = 1;
    ch.SamplingTime = ADC_SAMPLETIME_3CYCLES;        // 最短采样时间（15 个 ADCCLK ≈ 417 ns）
    if (HAL_ADC_ConfigChannel(h, &ch) != HAL_OK) {
        Error_Handler();
    }

    if (!is_master) {
        // HAL_ADCEx_MultiModeStart_DMA 只会打开主机，从机必须自己置 ADON（配置通道之后才能打开）
        SET_BIT(inst->CR2, ADC_CR2_ADON);
    }
}

/* ============================ 硬件初始化/反初始化函数 ============================ */
/**
 * @brief  回读 ADC1/2/3 寄存器，确认 DSO 的配置真的写进了硬件
 * @note   8 位分辨率、单通道、3 周期采样时间这三项一旦落空，
 *         波形会“看起来正常但幅度/带宽全错”，所以必须回读确认。
 */
static void DSO_ADC_VerifyConfiguration(void) {
    bool ok = true;

    // ---- 主机 ADC1 ----
    ok &= ((ADC1->CR1 & ADC_CR1_RES) == ADC_RESOLUTION_8B);                     // 8 位
    ok &= (((ADC1->SQR1 & ADC_SQR1_L_Msk) >> ADC_SQR1_L_Pos) == 0U);            // 单通道
    ok &= ((ADC1->SQR3 & ADC_SQR3_SQ1_Msk) == 3U);                              // ch3 (PA3)
    ok &= (((ADC1->SMPR2 & ADC_SMPR2_SMP3_Msk) >> ADC_SMPR2_SMP3_Pos) == 0U);   // 3 周期 ≈ 417ns
    ok &= ((ADC1->CR2 & ADC_CR2_EXTSEL) == ADC_EXTERNALTRIGCONV_T8_TRGO);       // TIM8_TRGO
    ok &= ((ADC1->CR2 & ADC_CR2_EXTEN) == ADC_EXTERNALTRIGCONVEDGE_RISING);     // 上升沿
    ok &= ((ADC->CCR & ADC_CCR_ADCPRE) == 0U);                                  // ADCCLK = PCLK/2 = 36MHz

    if (s_adc_multi) {
        ok &= ((ADC->CCR & ADC_CCR_MULTI) == ADC_TRIPLEMODE_INTERL);            // 三重交替
        ok &= ((ADC->CCR & ADC_CCR_DMA) == ADC_DMAACCESSMODE_1);                // DMA 模式 1
        ok &= ((ADC2->SQR3 & ADC_SQR3_SQ1_Msk) == 3U);                          // 从机也在 ch3
        ok &= ((ADC3->SQR3 & ADC_SQR3_SQ1_Msk) == 3U);
    } else {
        ok &= ((ADC->CCR & ADC_CCR_MULTI) == 0U);                               // 校准：独立模式
    }

    if (!ok) {
        Error_Handler();
    }
}

/**
 * @brief  初始化DSO的ADC采集相关硬件
 * @note   配置ADC、GPIO、DMA，设置ADC触发源为TIM8 TRGO
 * @retval None
 */
void DSO_ADC_Init(void) {
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    /* ---------- 句柄复位与时钟（顺序不能动） ---------- */
    // 三个 APP 共用 ADC1：上一个 APP 的句柄状态（State/Lock/SQR）必须先清掉，
    // HAL_ADC_Init 只有 State==RESET 才会走 MspInit。从机句柄第一次调用时 Instance 还是空，不能硬 DeInit。
    if (s_dso_hadc2.Instance != NULL) { HAL_ADC_DeInit(&s_dso_hadc2); }
    if (s_dso_hadc3.Instance != NULL) { HAL_ADC_DeInit(&s_dso_hadc3); }
    HAL_ADC_DeInit(&hadc1);
    // 时钟必须在 HAL_ADC_Init 之前打开：否则 CR1/CR2/SMPR/CCR 的写入静默落空，HAL 仍返回 HAL_OK。
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_ADC2_CLK_ENABLE();
    __HAL_RCC_ADC3_CLK_ENABLE();

    /* ---------- 三重交替采样：ADC1(主机) + ADC2/ADC3(从机) ---------- */
    dso_adc_config(&hadc1, ADC1, true);
    if (s_adc_multi) {
        dso_adc_config(&s_dso_hadc2, ADC2, false);
        dso_adc_config(&s_dso_hadc3, ADC3, false);

        // 多模式必须在三个 ADC 都配置好之后再设（HAL_ADC_Init 会清掉 CCR 的 MULTI 位）
        ADC_MultiModeTypeDef mm = {0};
        mm.Mode             = ADC_TRIPLEMODE_INTERL;          // 三重交替
        mm.DMAAccessMode    = ADC_DMAACCESSMODE_1;            // DMA 模式1：CDR 里的数据按 1→2→3 逐个搬（宽度由 DMA 决定）
        mm.TwoSamplingDelay = ADC_TWOSAMPLINGDELAY_5CYCLES;   // 错开 5 个 ADCCLK ≈ 139 ns
        if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &mm) != HAL_OK) {
            Error_Handler();
        }
    } else {
        // 校准流程要求"一个触发一个样本"：强制回到独立模式
        ADC->CCR &= ~(ADC_CCR_MULTI | ADC_CCR_DMA | ADC_CCR_DDS);
    }

    // 使能时钟（ADC1/2/3 已在函数开头打开，必须在 HAL_ADC_Init 之前）
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    // 配置PA3为模拟输入（ADC通道3）
    GPIO_InitStruct.Pin = GPIO_PIN_3;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    // 配置PB0/PB1（未使用，预留）
    GPIO_InitStruct.Pin = GPIO_PIN_0 | GPIO_PIN_1;
    HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

    // 配置DMA2 Stream4（ADC1 DMA）
    hdma_adc1.Instance = DMA2_Stream4;
    hdma_adc1.Init.Channel = DMA_CHANNEL_0;                     // 通道0
    hdma_adc1.Init.Direction = DMA_PERIPH_TO_MEMORY;            // 外设到内存
    hdma_adc1.Init.PeriphInc = DMA_PINC_DISABLE;                // 外设地址不递增
    hdma_adc1.Init.MemInc = DMA_MINC_ENABLE;                    // 内存地址递增
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;   // 外设数据宽度：字节
    hdma_adc1.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;      // 内存数据宽度：字节
    hdma_adc1.Init.Mode = DMA_CIRCULAR;                         // 环形模式
    hdma_adc1.Init.Priority = DMA_PRIORITY_HIGH;                // 高优先级
    hdma_adc1.Init.FIFOMode = DMA_FIFOMODE_DISABLE;             // 关闭FIFO
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) {
        Error_Handler();
    }

    // 关联ADC和DMA句柄
    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    DSO_ADC_VerifyConfiguration();                  // 回读寄存器，确认配置真的落进了硬件
}

/**
 * @brief  反初始化DSO的ADC采集相关硬件
 * @note   停止ADC/DMA，关闭时钟，释放GPIO
 * @retval None
 */
void DSO_ADC_DeInit(void) {
    // 停止ADC和DMA
    HAL_ADCEx_MultiModeStop_DMA(&hadc1);
    HAL_ADC_Stop(&hadc1);
    HAL_DMA_PollForTransfer(&hdma_adc1, HAL_DMA_FULL_TRANSFER, 100);

    // 退出多重模式：ADC1 恢复独立工作（DPS 等其它 APP 会重新初始化 ADC1）
    ADC->CCR &= ~(ADC_CCR_MULTI | ADC_CCR_DMA | ADC_CCR_DDS);
    __HAL_ADC_DISABLE(&s_dso_hadc2);                       // 从机 ADON 也一起关掉
    __HAL_ADC_DISABLE(&s_dso_hadc3);

    // 反初始化ADC、GPIO、DMA
    HAL_ADC_DeInit(&hadc1);
    // 这里不能关 ADC1/2/3 的时钟：ADC1 是三个 APP 共用的，ADC2/3 也由多模式硬件持有。
    // 时钟归属 CubeMX 的 MspInit/MspDeInit；APP 层关时钟会让下一个 APP 在开时钟前写的配置落空。
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_3);
    HAL_GPIO_DeInit(GPIOB, GPIO_PIN_0 | GPIO_PIN_1);
    HAL_DMA_DeInit(&hdma_adc1);
}

/**
 * @brief  读 DSO 远程遥测快照（只在任务上下文之外只读全局，不触发采集/绘制）
 * @note   数值单位：频率 Hz、占空比×100、电压 mV、时间 ns；仅当 out->app==APP_DSO 时实时有效。
 *         测量无效或未完成时仍返回设置与采样率，测量字段按 0 返回并置对应标志。
 */
void DSO_Remote_GetStatus(DsoRemoteStatus_t *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->app = (uint8_t) RunningApp;
    out->time_base = (uint8_t) TimeBase;
    out->v_div = (uint8_t) V_div;
    out->couple = (uint8_t) CoupleType;
    out->edge = (uint8_t) EdgeType;
    out->trigger_mode = (uint8_t) TriggerMode;
    out->flags = (uint8_t) ((Is_Pause ? 0x01U : 0U) |
                            (s_dso_meas.valid ? 0x02U : 0U) |
                            (s_dso_meas.clipped ? 0x04U : 0U) |
                            (s_dso_meas_show ? 0x08U : 0U));
    out->timing_valid = s_dso_meas.timing_valid;
    out->freq_hz = (uint32_t) lroundf(Wave_Freq * 1000.0f);
    out->duty_pct_x100 = (uint32_t) lroundf(Wave_Duty * 100.0f);
    out->vpp_mv = (int32_t) lroundf(Wave_Vpp * 1000.0f);
    out->vmax_mv = (int32_t) lroundf(s_dso_meas.vmax * 1000.0f);
    out->vmin_mv = (int32_t) lroundf(s_dso_meas.vmin * 1000.0f);
    out->vavg_mv = (int32_t) lroundf(s_dso_meas.vavg * 1000.0f);
    out->vrms_mv = (int32_t) lroundf(s_dso_meas.vrms * 1000.0f);
    out->rise_time_ns = (uint32_t) lroundf(s_dso_meas.rise_time * 1000000000.0f);
    out->fall_time_ns = (uint32_t) lroundf(s_dso_meas.fall_time * 1000000000.0f);
    out->pos_width_ns = (uint32_t) lroundf(s_dso_meas.pos_width * 1000000000.0f);
    out->neg_width_ns = (uint32_t) lroundf(s_dso_meas.neg_width * 1000000000.0f);
    out->sample_rate_hz = (uint32_t) time_base[TimeBase].sample_rate;
}

/* ============================ 远程控制与暂停帧快照 ============================ */
/* 单槽邮箱：所有写操作和快照都在 DSO 任务上下文执行，串口任务只提交请求并等待。
 * 这样设置变更、暂停/继续、读取显示缓冲与采集主循环互斥，避免跨上下文改状态。 */
#define DSO_REMOTE_OP_SETTINGS  1U
#define DSO_REMOTE_OP_PAUSE     2U
#define DSO_REMOTE_OP_SNAPSHOT  3U
#define DSO_REMOTE_WAIT_MS      500U
#define DSO_REMOTE_START_MS     200U

static volatile uint8_t s_dso_remote_state = 0U;
static volatile uint8_t s_dso_remote_op = 0U;
static volatile uint8_t s_dso_remote_arg[5] = {0};
static volatile uint8_t s_dso_remote_ok = 0U;
static uint8_t  s_dso_remote_wave[DSO_REMOTE_WAVE_POINTS];
static volatile uint16_t s_dso_remote_wave_len = 0U;
static DsoRemoteFrameInfo_t s_dso_remote_info;

static void DSO_Remote_Abort(void) {
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    s_dso_remote_state = 0U;
    s_dso_remote_wave_len = 0U;
    if (primask == 0U) {
        __enable_irq();
    }
}

static bool DSO_Remote_Request(uint8_t op) {
    if (RunningApp != APP_DSO) {
        return false;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_dso_remote_state != 0U) {
        if (primask == 0U) {
            __enable_irq();
        }
        return false;
    }
    s_dso_remote_op = op;
    s_dso_remote_ok = 0U;
    s_dso_remote_state = 1U;
    if (primask == 0U) {
        __enable_irq();
    }

    uint32_t start = osKernelGetTickCount();
    for (;;) {
        uint32_t elapsed = (uint32_t) (osKernelGetTickCount() - start);
        uint8_t state;
        bool ok = false;
        primask = __get_PRIMASK();
        __disable_irq();
        state = s_dso_remote_state;
        if (state == 3U) {
            ok = (s_dso_remote_ok != 0U);
            s_dso_remote_state = 0U;
        } else if (state == 1U && (elapsed > DSO_REMOTE_START_MS || RunningApp != APP_DSO)) {
            s_dso_remote_state = 0U;
        } else if (state == 2U && (elapsed > DSO_REMOTE_WAIT_MS || RunningApp != APP_DSO)) {
            s_dso_remote_state = 0U;
        }
        if (primask == 0U) {
            __enable_irq();
        }
        if (state == 3U) {
            return ok;
        }
        if (state == 0U || elapsed > DSO_REMOTE_WAIT_MS) {
            return false;
        }
        osDelay(1U);
    }
}

/**
 * @brief 远程修改 DSO 时基、垂直档位、耦合、触发沿与触发模式
 * @note 只修改设置；是否暂停/继续由 DSO_Remote_SetPaused 单独控制。
 */
bool DSO_Remote_SetSettings(uint8_t time_base_idx, uint8_t v_div_idx, uint8_t couple,
                            uint8_t edge, uint8_t trigger_mode) {
    if (RunningApp != APP_DSO || time_base_idx >= (uint8_t) timebase_num ||
        v_div_idx >= (uint8_t) div_num || couple > 1U || edge > 1U || trigger_mode > 1U) {
        return false;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_dso_remote_state != 0U) {
        if (primask == 0U) {
            __enable_irq();
        }
        return false;
    }
    s_dso_remote_arg[0] = time_base_idx;
    s_dso_remote_arg[1] = v_div_idx;
    s_dso_remote_arg[2] = couple;
    s_dso_remote_arg[3] = edge;
    s_dso_remote_arg[4] = trigger_mode;
    if (primask == 0U) {
        __enable_irq();
    }
    return DSO_Remote_Request(DSO_REMOTE_OP_SETTINGS);
}

/** @brief 远程暂停/继续采样（false=继续，true=暂停），等价设备 SET 单击 */
bool DSO_Remote_SetPaused(bool paused) {
    if (RunningApp != APP_DSO) {
        return false;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_dso_remote_state != 0U) {
        if (primask == 0U) {
            __enable_irq();
        }
        return false;
    }
    s_dso_remote_arg[0] = paused ? 1U : 0U;
    if (primask == 0U) {
        __enable_irq();
    }
    return DSO_Remote_Request(DSO_REMOTE_OP_PAUSE);
}

/**
 * @brief 抓取暂停帧快照，返回同帧元数据；未暂停（包括单次触发尚未完成）时拒绝
 */
bool DSO_Remote_CaptureFrame(DsoRemoteFrameInfo_t *out) {
    if (out == NULL || RunningApp != APP_DSO) {
        return false;
    }
    if (!DSO_Remote_Request(DSO_REMOTE_OP_SNAPSHOT)) {
        return false;
    }
    *out = s_dso_remote_info;
    return true;
}

/** @brief 从已抓取的快照中复制一段采样点；返回实际复制数，越界返回 0 */
uint16_t DSO_Remote_ReadFrame(uint16_t offset, uint8_t *out, uint16_t max_len) {
    if (out == NULL || max_len == 0U) {
        return 0U;
    }
    uint16_t total = s_dso_remote_wave_len;
    if (offset >= total) {
        return 0U;
    }
    uint16_t avail = (uint16_t) (total - offset);
    uint16_t count = (avail < max_len) ? avail : max_len;
    memcpy(out, &s_dso_remote_wave[offset], count);
    return count;
}

/* 只重画顶部状态栏，不擦除当前波形；设置变化后由下一帧按新设置重画 */
static void Dso_Remote_RedrawTop(void) {
    dso_sel_anim_stop();
    lcd_draw_rect(0, 0, 319, 18, 0x1082, 1);
    lcd_draw_string(7, 2, time_base[TimeBase].TimeBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
    lcd_draw_string(70, 2, div_base[V_div].DivBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
    Draw_TrigEdge(199, 2, EdgeType, 0xffff);
    lcd_draw_string(243, 0, TriggerMode_Msg[TriggerMode], &yahei16x16, 0xffff, 0x1082, 1);
    lcd_draw_string(290, 2, CoupleType_Msg[CoupleType], &JetBrainsMono10x14, 0xffff, 0x1082, 1);
    if (Is_Pause) {
        lcd_draw_string(135, 0, "STOP", &JetBrainsMono14x18, 0xf000, 0x1082, -2);
    } else {
        lcd_draw_string(141, 0, "RUN", &JetBrainsMono14x18, 0x07c4, 0x1082, -2);
    }
    if (dso_current_page == DSO_PAGE_SETTING) {
        dso_sel_draw_setting((int) dso_current_setting, DSO_SEL_COLOR);
    }
    Refresh_WaveInfo();
}

static void DSO_Remote_Service(void) {
    if (s_dso_remote_state != 1U) {
        return;
    }
    uint8_t op;
    uint8_t arg[5];
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    op = s_dso_remote_op;
    arg[0] = s_dso_remote_arg[0];
    arg[1] = s_dso_remote_arg[1];
    arg[2] = s_dso_remote_arg[2];
    arg[3] = s_dso_remote_arg[3];
    arg[4] = s_dso_remote_arg[4];
    s_dso_remote_state = 2U;
    if (primask == 0U) {
        __enable_irq();
    }

    bool ok = false;
    if (RunningApp == APP_DSO) {
        if (op == DSO_REMOTE_OP_SETTINGS) {
            if (arg[0] < (uint8_t) timebase_num && arg[1] < (uint8_t) div_num &&
                arg[2] <= 1U && arg[3] <= 1U && arg[4] <= 1U) {
                bool invalidate = false;
                if (TimeBase != (TimeBase_e) arg[0]) {
                    TimeBase = (TimeBase_e) arg[0];
                    TimeBase_Set(TimeBase);
                    invalidate = true;
                }
                if (V_div != (Vdiv_e) arg[1]) {
                    V_div = (Vdiv_e) arg[1];
                    Calculat_ZoomFactors();
                    Div_Set(V_div);
                    invalidate = true;
                }
                if (CoupleType != (CoupleTypeDef) arg[2]) {
                    CoupleType = (CoupleTypeDef) arg[2];
                    OSC_Couple_Ctrl(CoupleType);
                    invalidate = true;
                }
                if (EdgeType != (EdgeType_e) arg[3]) {
                    EdgeType = (EdgeType_e) arg[3];
                }
                if (TriggerMode != (TriggerMode_e) arg[4]) {
                    TriggerMode = (TriggerMode_e) arg[4];
                    if (TriggerMode == TrigMode_Auto) {
                        HAL_TIM_Base_Start_IT(&htim11);
                    } else {
                        HAL_TIM_Base_Stop_IT(&htim11);
                    }
                }
                if (invalidate) {
                    Dso_InvalidateMeasurements();
                }
                Dso_Remote_RedrawTop();
                ok = true;
            }
        } else if (op == DSO_REMOTE_OP_PAUSE) {
            if (arg[0] != 0U) {
                if (!Is_Pause) {
                    Is_Pause = true;
                    lcd_draw_rect(130, 0, 190, 17, 0x1082, 1);
                    lcd_draw_string(135, 0, "STOP", &JetBrainsMono14x18, 0xf000, 0x1082, -2);
                }
                ok = true;
            } else if (Is_Pause) {
                Is_Pause = false;
                lcd_draw_rect(130, 0, 190, 17, 0x1082, 1);
                lcd_draw_string(141, 0, "RUN", &JetBrainsMono14x18, 0x07c4, 0x1082, -2);
                Dso_ResumeRunning();
                ok = true;
            } else {
                ok = true;
            }
        } else if (op == DSO_REMOTE_OP_SNAPSHOT) {
            if (Is_Pause) {
                memset(&s_dso_remote_info, 0, sizeof(s_dso_remote_info));
                s_dso_remote_info.app = (uint8_t) RunningApp;
                s_dso_remote_info.time_base = s_dso_frame_time_base;
                s_dso_remote_info.v_div = s_dso_frame_v_div;
                s_dso_remote_info.couple = s_dso_frame_couple;
                s_dso_remote_info.edge = s_dso_frame_edge;
                s_dso_remote_info.trigger_mode = s_dso_frame_trigger_mode;
                s_dso_remote_info.flags = (uint8_t) ((Is_Pause ? 0x01U : 0U) |
                                                     (s_dso_meas.valid ? 0x02U : 0U) |
                                                     (s_dso_meas.clipped ? 0x04U : 0U) |
                                                     (s_dso_meas_show ? 0x08U : 0U));
                s_dso_remote_info.total = (uint16_t) DSO_ShowBuffer_Deep;
                s_dso_remote_info.sample_rate_hz = time_base[s_dso_frame_time_base].sample_rate;
                memcpy(s_dso_remote_wave, DSO_SAMPLE_SHOW_BUFFER, DSO_ShowBuffer_Deep);
                s_dso_remote_wave_len = (uint16_t) DSO_ShowBuffer_Deep;
                ok = true;
            }
        }
    }

    primask = __get_PRIMASK();
    __disable_irq();
    if (s_dso_remote_state == 2U) {
        s_dso_remote_ok = ok ? 1U : 0U;
        s_dso_remote_state = 3U;
    }
    if (primask == 0U) {
        __enable_irq();
    }
}

/**
 * @brief  挂起DSO核心任务
 * @note   预留函数，当前无实现
 * @retval None
 */
void Suspend_DsoCoreTask(void) {
    DSO_Remote_Abort();
    AdcTim_OFF();                                       // 关闭TIM8
    HAL_TIM_Base_Stop_IT(&htim11);                      // 关闭TIM11定时中断
    HAL_TIM_IC_Stop_IT(&htim3, TIM_CHANNEL_3);   // 关闭TIM3捕获中断
    Is_Trig = false;                                    // 重置触发标志
    Is_conv_finish = false;                             // 重置ADC转换完成标志
    post_trigger_counting = false;                      // 重置后触发计数标志
    HAL_ADCEx_MultiModeStop_DMA(&hadc1);                // 关闭ADC & DMA
    DSO_ADC_DeInit();

    OSC_Couple_Ctrl(Couple_AC);                         // 耦合方式：AC
    Div_Set(div_2v);                           // 最大化前级
    Suspend_IndevDetectTask();                          // 挂起输入设备检测任务
    osThreadSuspend(DsoCoreTaskHandle);                 // 挂起DSO核心任务
}


void Resume_DsoCoreTask(void) {
    DSO_Remote_Abort();
    DSO_ADC_SetMulti(true);        // 正常使用时都用三重交替（校准流程会临时关掉）

    /* ==================== 新增：恢复所有变量默认值并清零缓冲区 ==================== */
    // 清零各缓冲区
    memset(DSO_ADC_BUFFER,         0, DSO_Buffer_Size);
    memset(raw_sorted_buf,         0, SORTED_BUF_SIZE);
    memset(stretched_buf,          0, SORTED_BUF_SIZE);
    memset(DSO_SAMPLE_SHOW_BUFFER, 0, DSO_ShowBuffer_Deep);
    memset(grid_buffer,            0, sizeof(grid_buffer));  // 1608 * sizeof(uint16_t)
    // 触发标志位
    Is_Trig                 = false;
    Is_conv_finish          = false;
    post_trigger_counting   = false;
    Is_Pause                = false;
    // 触发参数
    trigger_ndtr_at_capture = 0;
    trigger_pos             = 0;
    trigger_offset          = 0;
    software_offset         = 0;
    // 核心配置
    TimeBase        = time_200us;
    V_div           = div_500mv;
    CoupleType      = Couple_DC;
    AttenuationType = Attenuation_1;
    EdgeType        = EDGE_RISING;
    TriggerMode     = TrigMode_Auto;
    s_dso_frame_time_base = (uint8_t) TimeBase;
    s_dso_frame_v_div = (uint8_t) V_div;
    s_dso_frame_couple = (uint8_t) CoupleType;
    s_dso_frame_edge = (uint8_t) EdgeType;
    s_dso_frame_trigger_mode = (uint8_t) TriggerMode;
    // 显示偏移
    offset_h = 0;
    offset_w = 0;
    offset_v = 0;
    // 波形特征
    Wave_Freq = 0.0f;
    Wave_Duty = 0.0f;
    Wave_Vpp  = 0.0f;
    // 字符串缓冲区清零（含影子缓存：清零后第一次刷新必定重画）
    memset(Freq_buf, 0, sizeof(Freq_buf));
    memset(Duty_buf, 0, sizeof(Duty_buf));
    memset(Vpp_buf,  0, sizeof(Vpp_buf));
    memset(Freq_buf_last, 0, sizeof(Freq_buf_last));
    memset(Duty_buf_last, 0, sizeof(Duty_buf_last));
    memset(Vpp_buf_last,  0, sizeof(Vpp_buf_last));
    // 按键与页面状态
    memset(&DSO_Keymsg,0, sizeof(DSO_Keymsg));
    dso_current_page    = DSO_PAGE_MAIN;
    Bias_triangle       = 0;
    dso_current_setting = Setting_TimeBase;
    dso_past_setting    = -1;   // 无效选中状态
    // 电压参数叠层：每次进入示波器默认关闭，旧读数作废
    s_dso_meas_show = false;
    memset(&s_dso_meas, 0, sizeof(s_dso_meas));
    memset(s_dso_meas_last, 0, sizeof(s_dso_meas_last));
    s_dso_meas_tick = 0;

    /* ========================== 初始化流程 ========================== */
    Calculat_ZoomFactors();                 // 计算缩放因子（依赖已重置的 TimeBase、V_div）
    Div_Set(div_500mv);            // 设置硬件衰减/放大组合
    OSC_Couple_Ctrl(Couple_DC);             // 耦合方式：DC


    DrawDsoMainBasicElement();              // 绘制基础界面
    osDelay(100);                      // 延时确保界面绘制完成

    // 初始化ADC
    DSO_ADC_Init();
    // 注册回调
    HAL_ADC_RegisterCallback(&hadc1, HAL_ADC_CONVERSION_HALF_CB_ID, CB_ADC_HalfConvCplt);
    HAL_ADC_RegisterCallback(&hadc1, HAL_ADC_CONVERSION_COMPLETE_CB_ID, CB_DSO_ADC_ConvCplt);
    HAL_TIM_RegisterCallback(&htim3, HAL_TIM_IC_CAPTURE_CB_ID, CB_Trigger_CaptureCallback);
    HAL_TIM_RegisterCallback(&htim11, HAL_TIM_PERIOD_ELAPSED_CB_ID, CB_DSO_TIM11_UpdateCallback);

    // 配置定时器参数
    __HAL_TIM_SET_PRESCALER(&htim8, time_base[TimeBase].trigger_timer_psc);
    __HAL_TIM_SET_AUTORELOAD(&htim8, time_base[TimeBase].trigger_timer_arr);
    __HAL_TIM_SET_PRESCALER(&htim11, time_base[TimeBase].refresh_timer_psc);
    __HAL_TIM_SET_AUTORELOAD(&htim11, time_base[TimeBase].refresh_timer_arr);

    // 启动ADC DMA采样（失败时置故障标记，由主循环看门狗重试）
    capture_fault = false;
    if (!Dso_StartCapture()) {
        capture_fault = true;
    }

    // 启动定时器和中断
    AdcTim_ON();                            // 启动TIM8
    HAL_TIM_Base_Start_IT(&htim11);         // 启动TIM11定时中断
    HAL_TIM_IC_Start_IT(&htim3, TIM_CHANNEL_3); // 启动TIM3捕获中断

    // 恢复相关任务
    Resume_IndevDetectTask();
    osThreadResume(DsoCoreTaskHandle);
}



// ================================================================================================================== //
                /* ============================ 操作响应函数 ============================ */
static void dso_main_page_handler(KeyEventMsg_t msg);
static void dso_setting_page_handler(KeyEventMsg_t msg);

// 按键事件分发
static void (*page_handlers[DSO_PAGE_NUM])(KeyEventMsg_t) = {
    [DSO_PAGE_MAIN]    = dso_main_page_handler,
    [DSO_PAGE_SETTING] = dso_setting_page_handler,
};

// 主界面响应逻辑
static void dso_main_page_handler(KeyEventMsg_t msg) {
    // 如果set键单击，则在暂停/继续中切换
    if (msg.key == KEY_SET && msg.event == KEY_EVENT_CLICK) {
        Is_Pause = !Is_Pause;
        lcd_draw_rect(130,0,190,17,0x1082,1);
        if (!Is_Pause) {
            lcd_draw_string(141, 0, "RUN", &JetBrainsMono14x18, 0x07c4, 0x1082, -2);
            Dso_ResumeRunning();    // 暂停期间采集与触发都停了，恢复时必须重新武装
        }
        else {
            lcd_draw_string(135,0,"STOP",&JetBrainsMono14x18,0xf000,0x1082,-2);
        }
    }
    // 长按 set 键：开关波形区底部的电压参数叠层，不影响短按的暂停/继续
    else if (msg.key == KEY_SET && msg.event == KEY_EVENT_LONG_PRESS) {
        Dso_ToggleMeasureOverlay();
        StartBeezer(0);
        return;
    }
    // 如果mode键单击，在“左右平移”“上下平移”“触发调节”之间切换
    else if (msg.key == KEY_MODE && msg.event == KEY_EVENT_CLICK) {
        Bias_triangle = (Bias_triangle + 1) % 3;  // 0,1,2,0 循环
        lcd_draw_rect(220,0,234,17,0x1082,1);

        if (Bias_triangle == 0) {
            lcd_draw_IsoscelesTriangle(226, 12, Triangle_DOWN, 6, 0xfe60);
        }
        else if (Bias_triangle == 1){
            lcd_draw_IsoscelesTriangle(229, 9, Triangle_RIGHT, 6, 0x057f);
        }
        else if (Bias_triangle == 2) {
            lcd_draw_IsoscelesTriangle(223, 9, Triangle_LEFT, 6, 0x07c2);
        }
    }
    // 如果编码器单击，则归零“左右平移”“上下平移”“触发调节”的值
    else if (msg.key == KEY_ENCODER && msg.event == KEY_EVENT_CLICK) {
        offset_h = 0;
        offset_w = 0;
        offset_v = 0;
        if (Is_Pause){Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);}
        lcd_draw_rect(0,25,8,210,0x0000,1);
        lcd_draw_IsoscelesTriangle(7, 119, Triangle_RIGHT, 6, 0x057f);
        TriggerVoltage_Set(0);
    }
    // 如果左转旋转编码器 或 下键单击，减少“左右平移”/“上下平移”/“触发调节”的值
    else if (msg.event == ENCODER_EVENT_LEFT || msg.key == KEY_DOWN) {

        if (Bias_triangle == 0) {
            offset_h -= 2;
            offset_h = CLAMP(offset_h,-126,126);
            if (Is_Pause){Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);}
        }
        else if (Bias_triangle == 1) {
            offset_w -= 2;
            offset_w = CLAMP(offset_w,-75,75);
            lcd_draw_rect(0,25,8,210,0x0000,1);
            lcd_draw_IsoscelesTriangle(7, 119 - offset_w, Triangle_RIGHT, 6, 0x057f);
            if (Is_Pause){Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);}
        }
        else if (Bias_triangle == 2) {
            offset_v -= 2;
            offset_v = CLAMP(offset_v,-80,80);
            TriggerVoltage_Set(offset_v);
        }
    }
    // 如果右转旋转编码器 或 上建单击，增加“左右平移”/“上下平移”/“触发调节”的值
    else if (msg.event == ENCODER_EVENT_RIGHT || msg.key == KEY_UP) {
        if (Bias_triangle == 0) {
            offset_h += 2;
            offset_h = CLAMP(offset_h,-126,126);
            if (Is_Pause){Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);}
        }
        if (Bias_triangle == 1) {
            offset_w += 2;
            offset_w = CLAMP(offset_w,-75,75);
            lcd_draw_rect(0,25,8,210,0x0000,1);
            lcd_draw_IsoscelesTriangle(7, 119 - offset_w, Triangle_RIGHT, 6, 0x057f);
            if (Is_Pause){Refresh_DSO_Waveform(DSO_SAMPLE_SHOW_BUFFER, offset_h, offset_w);}
        }
        if (Bias_triangle == 2) {
            offset_v += 2;
            offset_v = CLAMP(offset_v,-80,80);
            TriggerVoltage_Set(offset_v);
        }
    }
    // 如果mode键长按，则进入设置界面
    else if (msg.key == KEY_MODE && msg.event == KEY_EVENT_LONG_PRESS) {
        dso_current_page = DSO_PAGE_SETTING;
        dso_current_setting = Setting_TimeBase;
        dso_past_setting = -1;
        dso_sel_anim_start(-1, (int) Setting_TimeBase, osKernelGetTickCount());
    }
    // 如果长按编码器，返回LVGL界面
    else if (msg.key == KEY_ENCODER && msg.event == KEY_EVENT_LONG_PRESS) {
        AppListType APP = APP_HOME;
        StartBeezer(0);
        osMessageQueuePut(AppSwitchQueueHandle, &APP, 0, 10);
        return;
    }
    else return;
    StartBeezer(0);
}

// 设置界面响应逻辑
static void dso_setting_page_handler(KeyEventMsg_t msg) {
    bool sel_changed = false;

    // 左右旋转编码器，在参数中选择
    if (msg.event == ENCODER_EVENT_LEFT) {
        dso_past_setting = dso_current_setting;
        dso_current_setting = (dso_current_setting == 0) ? Setting_CoupleMode : (dso_current_setting - 1);
        sel_changed = true;
    }
    else if (msg.event == ENCODER_EVENT_RIGHT) {
        dso_past_setting = dso_current_setting;
        dso_current_setting = (dso_current_setting == Setting_CoupleMode) ? Setting_TimeBase : (dso_current_setting + 1);
        sel_changed = true;
    }
    // 长按mode键，回到主界面
    else if (msg.key == KEY_MODE && msg.event == KEY_EVENT_LONG_PRESS) {
        dso_sel_anim_finish();
        // 退出设置页后参数栏不再保留选中高亮，当前项恢复普通色
        dso_sel_draw_setting((int) dso_current_setting, DSO_UNSEL_COLOR);
        dso_current_page = DSO_PAGE_MAIN;
        dso_past_setting = dso_current_setting;
        StartBeezer(0);
        return;
    }
    // 单击上建，增加选中项目的值
    else if (msg.key == KEY_UP ) {
        switch (dso_current_setting) {
            case Setting_TimeBase:
                TimeBase = (TimeBase < time_100ms) ? (TimeBase + 1) : TimeBase;     // 增加时基
                TimeBase_Set(TimeBase);
                Dso_InvalidateMeasurements();
                break;
            case Setting_VoltageDiv:
                V_div = (V_div < div_2v) ? (V_div + 1) : V_div;
                Div_Set(V_div);
                Dso_InvalidateMeasurements();
                break;
            case Setting_TriggerEdge:
                EdgeType = EDGE_RISING;
                Draw_TrigEdge(199, 2, EdgeType,0xf3c0);
                break;
            case Setting_TriggerMode:
                TriggerMode = TrigMode_Auto;
                HAL_TIM_Base_Start_IT(&htim11);       // 启动TIM11定时中断(定时触发)
                break;
            case Setting_CoupleMode:
                CoupleType = Couple_DC;                 // 上键选直流（原来上下键都是取反，动作重复）
                OSC_Couple_Ctrl(CoupleType);
                Dso_InvalidateMeasurements();
                break;
        }
    }
    // 单击下键，减少选中项目的值
    else if (msg.key == KEY_DOWN) {
        switch (dso_current_setting) {
            case Setting_TimeBase:
                TimeBase = (TimeBase > time_1us) ? (TimeBase - 1) : TimeBase;     // 递减时基（最小到 1us）
                TimeBase_Set(TimeBase);
                Dso_InvalidateMeasurements();
                break;
            case Setting_VoltageDiv:
                V_div = (V_div > div_10mv) ? (V_div - 1) : V_div;
                Div_Set(V_div);
                Dso_InvalidateMeasurements();
                break;
            case Setting_TriggerEdge:
                EdgeType = EDGE_FALLING;
                Draw_TrigEdge(199, 2, EdgeType,0xf3c0);
                break;
            case Setting_TriggerMode:
                TriggerMode = TrigMode_Single;
                HAL_TIM_Base_Stop_IT(&htim11);       // 关闭TIM11定时中断(定时触发)
                break;
            case Setting_CoupleMode:
                CoupleType = Couple_AC;                 // 下键选交流
                OSC_Couple_Ctrl(CoupleType);
                Dso_InvalidateMeasurements();
                break;
        }
    }
    // 长按 set 键：设置页也使用同一套叠层开关
    else if (msg.key == KEY_SET && msg.event == KEY_EVENT_LONG_PRESS) {
        Dso_ToggleMeasureOverlay();
        StartBeezer(0);
        return;
    }
    // set键单击，暂停/继续采集波形
    else if (msg.key == KEY_SET && msg.event == KEY_EVENT_CLICK) {
        Is_Pause = !Is_Pause;
        lcd_draw_rect(130,0,190,17,0x1082,1);
        if (!Is_Pause) {
            lcd_draw_string(141, 0, "RUN", &JetBrainsMono14x18, 0x07c4, 0x1082, -2);
            Dso_ResumeRunning();    // 暂停期间采集与触发都停了，恢复时必须重新武装
        }
        else {
            lcd_draw_string(135,0,"STOP",&JetBrainsMono14x18,0xf000,0x1082,-2);
        }
    }

    else return;

    StartBeezer(0);

    if (sel_changed) {
        dso_sel_anim_start((int) dso_past_setting, (int) dso_current_setting, osKernelGetTickCount());
        return;
    }

    // 值变化或 RUN/STOP 切换：先落在当前选中态，再做静态重绘
    dso_sel_anim_stop();

    // 绘制当前项目的选中状态,或者更新值
    switch (dso_current_setting) {
        case Setting_TimeBase:
            lcd_draw_rect(7,2,57,16,0x1082,1);
            lcd_draw_string(7, 2, time_base[TimeBase].TimeBase_msg, &JetBrainsMono10x14, 0xf3c0, 0x1082, 0);
            break;
        case Setting_VoltageDiv:
            lcd_draw_rect(70,2,120,16,0x1082,1);
            lcd_draw_string(70, 2, div_base[V_div].DivBase_msg, &JetBrainsMono10x14, 0xf3c0, 0x1082, 0);
            break;
        case Setting_TriggerEdge:
            lcd_draw_rect(195,0,210,16,0x1082,1);
            Draw_TrigEdge(199, 2, EdgeType,0xf3c0);
            break;
        case Setting_TriggerMode:
            lcd_draw_string(243, 0, TriggerMode_Msg[TriggerMode], &yahei16x16, 0xf3c0, 0x1082, 1);
            break;
        case Setting_CoupleMode:
            lcd_draw_string(290, 2, CoupleType_Msg[CoupleType], &JetBrainsMono10x14, 0xf3c0, 0x1082, 1);
            break;
    }
    // 清除上一个项目的选中状态，或者更新值
    // 防御性判断：past 在异常路径下可能与 current 相同，此时不能把当前项擦成普通色
    if (dso_past_setting != dso_current_setting) switch (dso_past_setting) {
        case Setting_TimeBase:
            lcd_draw_rect(7,2,57,16,0x1082,1);
            lcd_draw_string(7, 2, time_base[TimeBase].TimeBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
            break;
        case Setting_VoltageDiv:
            lcd_draw_rect(70,2,120,16,0x1082,1);
            lcd_draw_string(70, 2, div_base[V_div].DivBase_msg, &JetBrainsMono10x14, 0xffff, 0x1082, 0);
            break;
        case Setting_TriggerEdge:
            lcd_draw_rect(195,0,210,16,0x1082,1);
            Draw_TrigEdge(199, 2, EdgeType,0xffff);
            break;
        case Setting_TriggerMode:
            lcd_draw_string(243, 0, TriggerMode_Msg[TriggerMode], &yahei16x16, 0xffff, 0x1082, 1);
            break;
        case Setting_CoupleMode:
            lcd_draw_string(290, 2, CoupleType_Msg[CoupleType], &JetBrainsMono10x14, 0xffff, 0x1082, 1);
            break;
    }
}
