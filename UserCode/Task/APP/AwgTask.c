/**
******************************************************************************
  * @file           : AwgTask.c
  * @brief          : 任意波形发生器（AWG）系统核心任务，包括波形生成控制、UI显示管理、按键事件处理，
  *                   以及波形参数（频率/占空比/幅值/偏置）的编辑。
  * @date           : 2026/3/14
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  *
  * This AWG core task module is independently developed by the author.
  * It is released under the CC-BY-NC-SA 4.0 open source license.
  * And the author's right of attribution is reserved.
  ******************************************************************************
  */

#include <inttypes.h>
#include "format.h"
#include <stdio.h>
#include "lcd_draw_api.h"
#include "UserTask.h"
#include "WdtTask.h"
#include "os_handles.h"
#include "ST7789.h"
#include "wave_generator.h"
#include "gui_anim.h"

/************************ 全局宏定义 ************************/
// 波形总数、左侧栏每页显示数
#define WAVE_TOTAL_COUNT        14  // 总波形数
#define WAVE_COLUMN_PAGE_COUNT  6   // 左侧栏每页显示波形数
#define WAVE_COLUMN_MAX_PAGE    (WAVE_TOTAL_COUNT - WAVE_COLUMN_PAGE_COUNT) // 左侧栏最大起始索引（14 - 6 = 8）

// 屏幕尺寸与区域坐标定义
#define SCREEN_WIDTH            320 // 屏幕宽度
#define TOP_BAR_HEIGHT          31  // 顶部状态栏高度
// 左侧波形选择栏坐标
#define LEFT_COLUMN_X_START     6
#define LEFT_COLUMN_Y_START     38
#define LEFT_COLUMN_X_END       83
#define LEFT_COLUMN_Y_END       233
// 波形预览区坐标
#define WAVE_PREVIEW_X_START    90
#define WAVE_PREVIEW_Y_START    38
#define WAVE_PREVIEW_X_END      313
#define WAVE_PREVIEW_Y_END      107
// 参数编辑区坐标
#define PARAM_AREA_X_START      90
#define PARAM_AREA_Y_START      112
#define PARAM_AREA_X_END        313
#define PARAM_AREA_Y_END        232

// 颜色定义（16位RGB565格式）
#define COLOR_TOP_BAR_BG        0x1908 // 顶部栏背景色
#define COLOR_TOP_BAR_LINE      0x11ac // 顶部栏分割线颜色
#define COLOR_MAIN_BG           0x18c6 // 主界面背景色
#define COLOR_WAVE_PREVIEW_BG   0x1908 // 波形预览区背景色
#define COLOR_WAVE_BORDER_OFF   0x528a // 输出关闭时边框色
#define COLOR_WAVE_BORDER_ON    0x9fec // 输出开启时边框色
#define COLOR_PARAM_BG          0x18c6 // 参数项背景色
#define COLOR_TEXT_NORMAL       0x632c // 普通文本颜色
#define COLOR_TEXT_HIGHLIGHT    0xef7d // 高亮文本颜色
#define COLOR_COLUMN_BG         0x1908 // 左侧栏背景色
#define COLOR_COLUMN_SELECT_BG  0x11ac // 左侧栏选中项背景色
#define COLOR_COLUMN_FONT       0xef7d // 左侧栏文本颜色
#define COLOR_TITLE_TEXT        0x24be // 标题文本颜色

// 左侧栏元素尺寸
#define COLUMN_ITEM_HEIGHT      32     // 左侧栏每个波形项高度
#define COLUMN_ITEM_SELECT_H    28     // 左侧栏选中项高亮高度
#define COLUMN_ITEM_Y_OFFSET    42     // 左侧栏第一项Y轴偏移
#define COLUMN_ITEM_TEXT_Y      48     // 左侧栏文本Y轴起始位置
// 参数区元素尺寸
#define PARAM_TEXT_X_OFFSET     105    // 参数名称X轴偏移
#define PARAM_UNIT_X_OFFSET     270    // 参数单位X轴偏移
#define PARAM_VALUE_X_OFFSET    177    // 参数值X轴偏移
#define PARAM_ROW_HEIGHT        29     // 参数项行高
#define PARAM_ROW_START_Y       120    // 参数项起始Y轴

// 参数编辑相关宏
#define TOTAL_PARAMS    14      // 总参数数量
#define SHOW_SIZE       6       // 参数列表单页显示数量
#define MAX_TOP         (TOTAL_PARAMS - SHOW_SIZE)  // 参数列表top最大合法值（14 - 6 = 8）

/************************ 枚举定义 ************************/
/**
 * @brief 波形类型枚举
 * @note  每个枚举值对应一种波形，与WaveAttrTable表项一一对应
 */
typedef enum {
    Wave_Sine = 0,            // 正弦波形
    Wave_Rect,                // 矩形波形
    Wave_Triangle,            // 三角波形
    Wave_DC,                  // 直流信号
    Wave_Half,                // 半波信号
    Wave_Full,                // 全波信号
    Wave_UpStair,             // 正阶梯波
    Wave_DownStair,           // 反阶梯波
    Wave_Exponential,         // 指数上升
    Wave_ExponentialD,        // 指数下降
    Wave_MultiTone,           // 多音信号
    Wave_Sinc,                // 辛克脉冲
    Wave_Lorenz,              // 洛伦兹波
    Wave_Noise,               // 随机噪声
    Wave_Max_Count            // 标记枚举总数
} WaveCursor_e;

/**
 * @brief 参数类型枚举
 * @note  对应频率、占空比、振幅、偏置四个可编辑参数
 */
typedef enum {
    Param_Freq = 0,           // 频率参数
    Param_DutyCycle,          // 占空比参数
    Param_Amplitude,          // 振幅参数
    Param_Bias,               // 偏置参数
    Param_Max_Count           // 枚举总数
} ParamCursor_e;

/**
 * @brief 频率参数编辑位数枚举
 * @note  对应频率值的数位：个位、十位、百位、千位、万位
 */
typedef enum {
    freq_unit = 0,            // 个位（10^0）
    freq_decade,              // 十位（10^1）
    freq_hundredth,           // 百位（10^2）
    freq_thousand,            // 千位（10^3）
    freq_ten_thousand         // 万位（10^4）
} Freq_Digit_e;

/**
 * @brief 占空比参数编辑位数枚举
 * @note  对应占空比值的数位：个位、十位、百位
 */
typedef enum {
    duty_unit = 0,            // 个位（10^0）
    duty_decade,              // 十位（10^1）
    duty_hundredth            // 百位（10^2）
} Duty_Digit_e;

/**
 * @brief 振幅参数编辑位数枚举
 * @note  对应振幅值的数位：百分位、十分位、个位
 */
typedef enum {
    amp_hundredth = 0,        // 百分位（0.01）
    amp_tenth,                // 十分位（0.1）
    amp_unit,                 // 个位（1）
} Amp_digit_e;

/**
 * @brief 偏置参数编辑位数枚举
 * @note  对应偏置值的数位：百分位、十分位、个位
 */
typedef enum {
    bias_hundredth = 0,       // 百分位（0.01）
    bias_tenth,               // 十分位（0.1）
    bias_unit,                // 个位（1）
} Bias_digit_e;

/**
 * @brief 页面状态枚举
 * @note  对应不同的操作页面，用于分发按键事件
 */
typedef enum {
    PAGE_MAIN = 0,            // 主界面_波形选择
    PAGE_PARAM_SELECT,        // 次界面_参数选择
    PAGE_FREQ_DIGIT,          // 频率参数编辑页
    PAGE_DUTY_DIGIT,          // 占空比参数编辑页
    PAGE_AMP_DIGIT,           // 振幅参数编辑页
    PAGE_BIAS_DIGIT,          // 偏置参数编辑页
    PAGE_NUM                  // 页面总数
} AWG_AppPage_t;

/************************ 类型定义 ************************/
/**
 * @brief 波形生成函数指针类型
 * @param freq: 频率值
 * @param amplitude: 振幅值
 * @param bias: 偏置值
 * @param duty_cycle: 占空比值
 * @retval HAL_StatusTypeDef: HAL库状态（成功 /失败）
 * @note  要用本方案，所有的波形发生函数都必须跟下面的定义相同（入参、返回值类型都得一样）
 */
typedef HAL_StatusTypeDef (*WaveGenFunc_t)(float freq, float amplitude, float bias, float duty_cycle);

/**
 * @brief 波形属性结构体
 * @note  聚合波形的枚举索引、名称、预览图、生成函数，统一管理波形属性
 */
typedef struct {
    WaveCursor_e idx;         // 波形枚举索引
    const char *name;         // 波形显示名称
    const void *preview_img;  // 波形预览图片资源指针
    WaveGenFunc_t gen_func;   // 波形生成函数指针
} WaveAttribute_t;

/************************ 全局变量定义 ************************/
// 波形选择相关
WaveCursor_e current_wave = Wave_Sine;  // 当前选中的波形（初始为正弦波）
WaveCursor_e previous_wave = Wave_Sine; // 上一个选中的波形（用于对比更新）
uint8_t ColumnPageIndex = 0;            // 左侧栏当前页起始索引（0 ~ 8）
uint8_t ColumnPageSelectIndex = 0;      // 左侧栏当前页选中项索引（0 ~ 5）
uint8_t last_idx = 0;                   // 左侧栏上一次选中项索引（用于擦除旧高亮）

// 参数选择相关
ParamCursor_e current_param = Param_Freq;  // 当前选中的参数（初始为频率）
ParamCursor_e previous_param = Param_Freq; // 上一个选中的参数（用于对比更新）

// 参数编辑相关
uint8_t freq_digit_current = freq_unit;             // 频率当前编辑数位   （Freq_Digit_e，初始为个位）
char freq_str[6] = "01000";                         // 频率显示字符串     （初始值1000Hz）
uint8_t duty_digit_current = duty_unit;             // 占空比当前编辑数位 （Duty_Digit_e，初始为个位）
char duty_str[4] = "050";                           // 占空比显示字符串   （初始值50%）
uint8_t amp_digit_current = amp_hundredth;          // 振幅当前编辑数位   （Amp_digit_e，初始为百分位）
char amp_str[5] = "1.00";                           // 振幅显示字符串     （初始值1.00V）
uint8_t bias_digit_current = bias_hundredth;        // 偏置当前编辑数位   （Bias_digit_e，初始为百分位）
char bias_str[6] = "+0.00";                         // 偏置显示字符串     （初始值+0.00V）

// 参数数值（实际运算用）
static float FreqValue = 1000.0f;  // 频率值（Hz）
static float DutyValue = 50.0f;    // 占空比值（%）
static float AmpValue = 1.0f;      // 振幅值（V）
static float BiasValue = 0.0f;     // 偏置值（V）

// 数位权重表（用于参数编辑时的数值增减）
const float awg_pow10_table[] = {1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f};

// 页面状态相关
AWG_AppPage_t awg_current_page = PAGE_MAIN;     // 当前激活页面  （初始为主界面）
AWG_AppPage_t awg_previous_page = PAGE_MAIN;    // 上一个页面    （用于返回）
bool IsOutputOn = false;                        // 波形输出使能  （默认关闭）
static int last_top = 0;                        // 参数列表上一次的top值（用于懒滚动）

/************************ 波形属性表 ************************/
/**
 * @brief 全局波形属性表
 * @note  枚举、名称、预览图、生成函数一一绑定，唯一数据源
 */
static const WaveAttribute_t WaveAttrTable[WAVE_TOTAL_COUNT] = {
    {Wave_Sine,            "正弦波形",   &img_wave1_212x57, WaveGen_Sin},
    {Wave_Rect,            "矩形波形",   &img_wave2_212x57, WaveGen_Square},
    {Wave_Triangle,        "三角波形",   &img_wave3_212x57, WaveGen_Sawtooth},
    {Wave_DC,              "直流信号",   &img_wave4_212x57, WaveGen_DC},
    {Wave_Half,            "半波信号",   &img_wave5_212x57, WaveGen_HalfWaveRect},
    {Wave_Full,            "全波信号",   &img_wave6_212x57, WaveGen_FullWaveRect},
    {Wave_UpStair,         "正阶梯波",   &img_wave7_212x57, WaveGen_UpStep},
    {Wave_DownStair,       "反阶梯波",   &img_wave8_212x57, WaveGen_DownStep},
    {Wave_Exponential,     "指数上升",   &img_wave9_212x57, WaveGen_ExpRise},
    {Wave_ExponentialD,    "指数下降",   &img_wave10_212x57, WaveGen_ExpDecay},
    {Wave_MultiTone,       "多音信号",   &img_wave11_212x57, WaveGen_MultiTone},
    {Wave_Sinc,            "辛克脉冲",   &img_wave12_212x57, WaveGen_Sinc},
    {Wave_Lorenz,          "洛伦兹波",   &img_wave13_212x57, WaveGen_Lorenz},
    {Wave_Noise,           "随机噪声",   &img_wave14_212x57, WaveGen_Noise}
};

/************************ 静态函数声明 ************************/
static void DrawAwgMainBasicElement(void);                                                 // 绘制基础界面元素
static void DrawLeftColumn(uint8_t page_start_idx, uint8_t select_idx);             // 绘制左侧波形选择栏
static void DrawWavePreview(WaveCursor_e wave_idx);                                 // 绘制波形预览图
static void DrawIndiccateBox(bool is_output);                                       // 绘制输出状态提示框
static HAL_StatusTypeDef GenerateWave(WaveCursor_e wave_idx);                       // 生成指定波形
static void calc_render_params(WaveCursor_e p, uint8_t *out_top, uint8_t *out_rel); // 计算列表渲染参数

/* 参数选择页焦点框：旧框淡回参数底色，新框淡入标题色 */
#define AWG_FOCUS_MS        150U
#define AWG_FOCUS_STEP_MS   20U
static GuiAnim_t s_awg_focus_anim;
static bool s_awg_focus_anim_active = false;
static uint8_t s_awg_focus_from = 0U;
static uint8_t s_awg_focus_to = 0U;

static void awg_focus_draw(uint8_t index, uint16_t color) {
    uint16_t y_start = (uint16_t) (PARAM_ROW_START_Y + index * PARAM_ROW_HEIGHT - 3);

    lcd_draw_round_rect(100, y_start, 303, (uint16_t) (y_start + 23U), 12, color, 0);
}

static void awg_focus_anim_stop(void) {
    s_awg_focus_anim_active = false;
    Gui_Anim_Stop(&s_awg_focus_anim);
}

static void awg_focus_anim_finish(void) {
    if (!s_awg_focus_anim_active) {
        return;
    }
    awg_focus_draw(s_awg_focus_from, COLOR_PARAM_BG);
    awg_focus_draw(s_awg_focus_to, COLOR_TITLE_TEXT);
    awg_focus_anim_stop();
}

static void awg_focus_anim_start(uint8_t from, uint8_t to) {
    if (from == to) {
        return;
    }
    if (s_awg_focus_anim_active) {
        awg_focus_anim_finish();
    }
    s_awg_focus_from = from;
    s_awg_focus_to = to;
    Gui_Anim_Start(&s_awg_focus_anim, osKernelGetTickCount(),
                   AWG_FOCUS_MS, AWG_FOCUS_STEP_MS);
    s_awg_focus_anim_active = true;
}

static void awg_focus_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;

    if (!s_awg_focus_anim_active ||
        !Gui_Anim_Poll(&s_awg_focus_anim, now_ms, &progress, &finished)) {
        return;
    }
    awg_focus_draw(s_awg_focus_from,
                   Gui_Anim_LerpColor565(COLOR_TITLE_TEXT, COLOR_PARAM_BG, progress));
    awg_focus_draw(s_awg_focus_to,
                   Gui_Anim_LerpColor565(COLOR_PARAM_BG, COLOR_TITLE_TEXT, progress));
    if (finished) {
        s_awg_focus_anim_active = false;
    }
}

/* 波形预览切换：新图立即上屏，只在预览框外圈做一次高亮边线淡出（图不被遮挡） */
#define AWG_PREVIEW_ANIM_MS        180U
#define AWG_PREVIEW_ANIM_STEP_MS   20U
#define AWG_PREVIEW_HI             0xef7dU
static GuiAnim_t s_awg_preview_anim;
static bool s_awg_preview_anim_active = false;

static void awg_preview_draw(uint16_t color) {
    lcd_draw_round_rect((uint16_t) (WAVE_PREVIEW_X_START + 1U), (uint16_t) (WAVE_PREVIEW_Y_START + 1U),
                        (uint16_t) (WAVE_PREVIEW_X_END - 1U), (uint16_t) (WAVE_PREVIEW_Y_END - 1U),
                        8U, color, 0);
    lcd_draw_round_rect((uint16_t) (WAVE_PREVIEW_X_START + 2U), (uint16_t) (WAVE_PREVIEW_Y_START + 2U),
                        (uint16_t) (WAVE_PREVIEW_X_END - 2U), (uint16_t) (WAVE_PREVIEW_Y_END - 2U),
                        8U, color, 0);
}

static void awg_preview_anim_stop(void) {
    s_awg_preview_anim_active = false;
    Gui_Anim_Stop(&s_awg_preview_anim);
}

static void awg_preview_anim_start(void) {
    if (s_awg_preview_anim_active) {
        awg_preview_draw(COLOR_WAVE_PREVIEW_BG);
    }
    s_awg_preview_anim_active = true;
    Gui_Anim_Start(&s_awg_preview_anim, osKernelGetTickCount(),
                   AWG_PREVIEW_ANIM_MS, AWG_PREVIEW_ANIM_STEP_MS);
    awg_preview_draw(AWG_PREVIEW_HI);
}

static void awg_preview_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;
    if (!s_awg_preview_anim_active ||
        !Gui_Anim_Poll(&s_awg_preview_anim, now_ms, &progress, &finished)) {
        return;
    }
    awg_preview_draw(Gui_Anim_LerpColor565(AWG_PREVIEW_HI, COLOR_WAVE_PREVIEW_BG, progress));
    if (finished) {
        s_awg_preview_anim_active = false;
    }
}

/************************ 页面处理函数声明 ************************/
void awg_main_page_handler(KeyEventMsg_t msg);      // 主界面按键处理
void param_select_handler(KeyEventMsg_t msg);       // 参数选择页按键处理
void freq_digit_handler(KeyEventMsg_t msg);         // 频率编辑页按键处理
void duty_digit_handler(KeyEventMsg_t msg);         // 占空比编辑页按键处理
void amp_digit_handler(KeyEventMsg_t msg);          // 振幅编辑页按键处理
void bias_digit_handler(KeyEventMsg_t msg);         // 偏置编辑页按键处理

/************************ 核心绘制函数 ************************/
/**
 * @brief 绘制基础界面元素
 * @note  包括顶栏、背景、左侧栏、预览区、参数区等基础布局
 */
static void DrawAwgMainBasicElement(void) {
    awg_focus_anim_stop();
    awg_preview_anim_stop();
    //绘制顶部状态栏
    lcd_draw_rect(0, 0, SCREEN_WIDTH - 1, TOP_BAR_HEIGHT, COLOR_TOP_BAR_BG, 1);
    lcd_draw_line(0, TOP_BAR_HEIGHT, SCREEN_WIDTH - 1, TOP_BAR_HEIGHT, COLOR_TOP_BAR_LINE);
    lcd_draw_string(106, 6, "波形发生器", &yahei20x20, COLOR_TITLE_TEXT, COLOR_TOP_BAR_BG, 3);

    // 绘制主背景
    lcd_draw_rect(0, TOP_BAR_HEIGHT + 1, SCREEN_WIDTH - 1, 239, COLOR_MAIN_BG, 1);
    // 绘制左侧栏背景
    lcd_draw_round_rect(LEFT_COLUMN_X_START, LEFT_COLUMN_Y_START,
                        LEFT_COLUMN_X_END, LEFT_COLUMN_Y_END, 8,
                        COLOR_COLUMN_BG, 1);
    // 绘制左侧波形选择栏
    DrawLeftColumn(ColumnPageIndex, ColumnPageSelectIndex);

    // 3. 绘制波形预览区背景
    lcd_draw_round_rect(WAVE_PREVIEW_X_START, WAVE_PREVIEW_Y_START,
                        WAVE_PREVIEW_X_END, WAVE_PREVIEW_Y_END, 8,
                        COLOR_WAVE_PREVIEW_BG, 1);
    // 绘制当前选中波形的预览图
    DrawWavePreview(current_wave);

    // 绘制输出状态提示框（按当前真实输出状态，恢复时不能一律画成关闭）
    DrawIndiccateBox(IsOutputOn);

    // 绘制参数区背景
    lcd_draw_round_rect(PARAM_AREA_X_START, PARAM_AREA_Y_START,
                        PARAM_AREA_X_END, PARAM_AREA_Y_END, 8,
                        COLOR_WAVE_PREVIEW_BG, 1);

    // 绘制参数项基础布局
    typedef struct {
        const char *name;    // 参数名称
        const char *unit;    // 参数单位
        const char *value;   // 参数初始值
        uint8_t x_val;       // 参数值X轴偏移
    } ParamItem_t;
    // 值必须取当前的字符串缓冲，不能写死初值：
    // 否则从别的 APP 回来时界面会显示 1000Hz/50%，和实际参数对不上
    const ParamItem_t param_items[] = {
        {"频率", "Hz", freq_str, 177},  // 频率参数
        {"占空", "%", duty_str, 190},   // 占空比参数
        {"幅值", "V", amp_str, 188},    // 振幅参数
        {"偏置", "V", bias_str, 175}    // 偏置参数
    };

    // 遍历绘制每个参数项
    for (uint8_t i = 0; i < sizeof(param_items) / sizeof(ParamItem_t); i++) {
        uint16_t y_start = PARAM_ROW_START_Y + i * PARAM_ROW_HEIGHT - 3;
        uint16_t y_end = y_start + 23;
        // 绘制参数项背景
        lcd_draw_round_rect(100, y_start, 303, y_end, 12, COLOR_PARAM_BG, 1);
        // 绘制参数名称
        lcd_draw_string(PARAM_TEXT_X_OFFSET, PARAM_ROW_START_Y + i * PARAM_ROW_HEIGHT,
                        param_items[i].name, &yahei16x16,
                        COLOR_TEXT_NORMAL, COLOR_PARAM_BG, 2);
        // 绘制参数单位
        lcd_draw_string(PARAM_UNIT_X_OFFSET + (i == 1 ? 6 : (i >= 2 ? 8 : 0)),
                        PARAM_ROW_START_Y + i * PARAM_ROW_HEIGHT,
                        param_items[i].unit, &yahei16x16,
                        COLOR_TEXT_NORMAL, COLOR_PARAM_BG, (int8_t)(i == 0 ? -2 : 0));
        // 绘制参数值
        lcd_draw_string(param_items[i].x_val, PARAM_ROW_START_Y + i * PARAM_ROW_HEIGHT,
                        param_items[i].value, &yahei16x16,
                        COLOR_TEXT_HIGHLIGHT, COLOR_PARAM_BG, -3);
    }
}

/**
 * @brief 绘制左侧波形选择栏
 * @param page_start_idx: 左侧栏当前页起始波形索引（0 ~ 8）
 * @param select_idx: 当前页选中的波形项索引（0 ~ 5）
 * @note  会先擦除上一次选中项的高亮，再绘制新选中项和当前页波形列表
 */
static void DrawLeftColumn(uint8_t page_start_idx, uint8_t select_idx) {
    // 参数合法性校验
    if (page_start_idx > WAVE_COLUMN_MAX_PAGE || select_idx >= WAVE_COLUMN_PAGE_COUNT) {
        return;
    }

    // 擦除上一个选中项的高亮背景
    lcd_draw_round_rect(LEFT_COLUMN_X_START + 4, COLUMN_ITEM_Y_OFFSET + last_idx * COLUMN_ITEM_HEIGHT,
                        LEFT_COLUMN_X_END - 4,
                        COLUMN_ITEM_Y_OFFSET + last_idx * COLUMN_ITEM_HEIGHT + COLUMN_ITEM_SELECT_H, 8,
                        COLOR_COLUMN_BG, 1);
    last_idx = select_idx; // 更新上一次选中索引

    // 绘制当前选中项的高亮背景
    lcd_draw_round_rect(LEFT_COLUMN_X_START + 4, COLUMN_ITEM_Y_OFFSET + select_idx * COLUMN_ITEM_HEIGHT,
                        LEFT_COLUMN_X_END - 4,
                        COLUMN_ITEM_Y_OFFSET + select_idx * COLUMN_ITEM_HEIGHT + COLUMN_ITEM_SELECT_H, 8,
                        COLOR_COLUMN_SELECT_BG, 1);

    // 绘制当前页的波形名称列表
    for (uint8_t i = 0; i < WAVE_COLUMN_PAGE_COUNT; i++) {
        uint8_t wave_table_idx = page_start_idx + i;
        if (wave_table_idx >= WAVE_TOTAL_COUNT) {break;}    // 超出总波形数则停止
        // 从属性表获取波形名称
        const char *wave_name = WaveAttrTable[wave_table_idx].name;
        // 选中项用高亮背景，其他用默认背景
        uint16_t text_bg = (i == select_idx) ? COLOR_COLUMN_SELECT_BG : COLOR_COLUMN_BG;

        // 绘制波形名称
        lcd_draw_string(LEFT_COLUMN_X_START + 7, COLUMN_ITEM_TEXT_Y + i * COLUMN_ITEM_HEIGHT,
                        wave_name, &yahei16x16,
                        COLOR_COLUMN_FONT, text_bg, 0);
    }
}

/**
 * @brief 绘制波形预览图
 * @param wave_idx: 波形枚举索引（0 ~ 13）
 * @note  从WaveAttrTable获取对应预览图资源并绘制
 */
static void DrawWavePreview(WaveCursor_e wave_idx) {
    // 参数合法性校验
    if (wave_idx >= Wave_Max_Count) {
        return;
    }

    // 从属性表获取预览图资源并绘制
    const void *preview_img = WaveAttrTable[wave_idx].preview_img;
    lcd_draw_image(WAVE_PREVIEW_X_START + 6, WAVE_PREVIEW_Y_START + 6, preview_img);
}

/**
 * @brief 绘制输出状态提示框
 * @param is_output: 是否开启输出（true-开启，false-关闭）
 * @note  通过边框颜色区分输出状态，双层边框增强视觉效果
 */
static void DrawIndiccateBox(bool is_output) {
    uint16_t box_color = is_output ? COLOR_WAVE_BORDER_ON : COLOR_WAVE_BORDER_OFF;
    // 绘制外层边框
    lcd_draw_rect(WAVE_PREVIEW_X_START + 5, WAVE_PREVIEW_Y_START + 5,
                  WAVE_PREVIEW_X_END - 5, WAVE_PREVIEW_Y_END - 5, box_color, 0);
    // 绘制内层边框
    lcd_draw_rect(WAVE_PREVIEW_X_START + 4, WAVE_PREVIEW_Y_START + 4,
                  WAVE_PREVIEW_X_END - 4, WAVE_PREVIEW_Y_END - 4, box_color, 0);
}

/**
 * @brief 生成指定波形
 * @param wave_idx: 波形枚举索引（0 ~ 13）
 * @note  从 WaveAttrTable获取对应生成函数，传入参数并执行
 */
static HAL_StatusTypeDef GenerateWave(WaveCursor_e wave_idx) {
    // 参数合法性校验
    if (wave_idx >= Wave_Max_Count) {return HAL_ERROR;}

    // 从属性表获取生成函数并执行
    return WaveAttrTable[wave_idx].gen_func(FreqValue, AmpValue, BiasValue, DutyValue / 100);
}

/**
 * @brief 计算列表渲染参数（懒滚动逻辑）
 * @param p: 当前选中的波形索引
 * @param out_top: 输出当前页起始索引
 * @param out_rel: 输出当前选中项在页面内的相对索引
 * @note  仅当last_top超出合法区间时调整，减少不必要的刷新
 */
static void calc_render_params(WaveCursor_e p, uint8_t *out_top, uint8_t *out_rel) {
    // 计算top的合法区间（保证选中项在显示区内）
    int low = p - (SHOW_SIZE - 1);      // 下界：选中项为最后一个
    int high = p;                       // 上界：选中项为第一个

    // 边界钳位：low不能小于0，high不能大于MAX_TOP
    low = (low < 0) ? 0 : low;
    high = (high > MAX_TOP) ? MAX_TOP : high;

    // 懒滚动：仅当last_top超出合法区间时调整
    if (last_top < low) {
        last_top = low;
    } else if (last_top > high) {
        last_top = high;
    }

    // 输出计算结果
    *out_top = last_top;
    *out_rel = p - last_top;
}

/************************ 远程遥测与远程控制（串口任务通过单槽邮箱请求，本任务执行） ************************/
/* 单槽邮箱：0 空闲，1 待本任务取走，2 执行中，3 已执行待提交方取结果。
 * 只在 RunningApp==APP_AWG 时由 AWG 任务上下文执行，保证波形生成与 UI 操作不重入。 */
#define AWG_REMOTE_OP_APPLY   1U
#define AWG_REMOTE_OP_OUTPUT  2U
#define AWG_REMOTE_WAIT_MS    800U
#define AWG_REMOTE_START_MS   300U

static volatile uint8_t s_awg_remote_state = 0U;
static volatile uint8_t s_awg_remote_op = 0U;
static volatile uint8_t s_awg_remote_ok = 0U;
static volatile uint8_t s_awg_remote_wave = 0U;
static volatile uint8_t s_awg_remote_duty = 0U;
static volatile uint8_t s_awg_remote_on = 0U;
static volatile uint16_t s_awg_remote_freq = 0U;
static volatile int16_t s_awg_remote_amp_mv = 0;
static volatile int16_t s_awg_remote_bias_mv = 0;

static void Awg_Remote_Abort(void) {
    __disable_irq();
    s_awg_remote_state = 0U;
    __enable_irq();
}

static bool Awg_Remote_Request(uint8_t op) {
    if (RunningApp != APP_AWG) {
        return false;
    }

    uint32_t start = osKernelGetTickCount();
    __disable_irq();
    if (s_awg_remote_state != 0U) {
        __enable_irq();
        return false;
    }
    s_awg_remote_op = op;
    s_awg_remote_state = 1U;
    __enable_irq();

    for (;;) {
        uint8_t state = s_awg_remote_state;
        uint32_t elapsed = osKernelGetTickCount() - start;
        if (state == 3U) {
            bool ok = (s_awg_remote_ok != 0U);
            __disable_irq();
            if (s_awg_remote_state == 3U) {
                s_awg_remote_state = 0U;
            }
            __enable_irq();
            return ok;
        }
        if (RunningApp != APP_AWG || state == 0U ||
            (state == 1U && elapsed > AWG_REMOTE_START_MS) || elapsed > AWG_REMOTE_WAIT_MS) {
            __disable_irq();
            if (s_awg_remote_state == state) {
                s_awg_remote_state = 0U;
            }
            __enable_irq();
            return false;
        }
        osDelay(1U);
    }
}

/**
 * @brief 读 AWG 当前参数与输出状态（只读快照，不触发任何生成/UI操作）
 */
void AWG_Remote_GetStatus(AwgRemoteStatus_t *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->app = (uint8_t) RunningApp;
    out->wave = (uint8_t) current_wave;
    out->output_on = IsOutputOn ? 1U : 0U;
    out->freq_hz = (uint32_t) lroundf(FreqValue);
    out->duty_pct = (uint32_t) lroundf(DutyValue);
    out->amp_mv = (int32_t) lroundf(AmpValue * 1000.0f);
    out->bias_mv = (int32_t) lroundf(BiasValue * 1000.0f);
}

/**
 * @brief 远程应用 AWG 波形与参数；输出开启时立即按新参数重生成，失败则停输出返回 false
 */
bool AWG_Remote_Apply(uint8_t wave, uint16_t freq_hz, uint8_t duty_pct,
                      int16_t amp_mv, int16_t bias_mv) {
    if (wave >= (uint8_t) Wave_Max_Count || freq_hz < 10U || freq_hz > 50000U ||
        duty_pct < 1U || duty_pct > 100U || amp_mv < 0 || amp_mv > 4950 ||
        bias_mv < -4950 || bias_mv > 4950 || RunningApp != APP_AWG) {
        return false;
    }
    __disable_irq();
    if (s_awg_remote_state != 0U) {
        __enable_irq();
        return false;
    }
    s_awg_remote_wave = wave;
    s_awg_remote_freq = freq_hz;
    s_awg_remote_duty = duty_pct;
    s_awg_remote_amp_mv = amp_mv;
    s_awg_remote_bias_mv = bias_mv;
    __enable_irq();
    return Awg_Remote_Request(AWG_REMOTE_OP_APPLY);
}

/**
 * @brief 远程开/关 AWG 输出；开输出需波形生成成功，关输出立即停止发生器
 */
bool AWG_Remote_SetOutput(bool on) {
    if (RunningApp != APP_AWG) {
        return false;
    }
    __disable_irq();
    if (s_awg_remote_state != 0U) {
        __enable_irq();
        return false;
    }
    s_awg_remote_on = on ? 1U : 0U;
    __enable_irq();
    return Awg_Remote_Request(AWG_REMOTE_OP_OUTPUT);
}

static void Awg_Remote_Service(void) {
    uint8_t op;
    uint8_t wave, duty, on;
    uint16_t freq;
    int16_t amp_mv, bias_mv;

    if (s_awg_remote_state != 1U) {
        return;
    }
    __disable_irq();
    op = s_awg_remote_op;
    wave = s_awg_remote_wave;
    freq = s_awg_remote_freq;
    duty = s_awg_remote_duty;
    amp_mv = s_awg_remote_amp_mv;
    bias_mv = s_awg_remote_bias_mv;
    on = s_awg_remote_on;
    s_awg_remote_state = 2U;
    __enable_irq();

    bool ok = false;
    if (RunningApp == APP_AWG) {
        if (op == AWG_REMOTE_OP_APPLY) {
            if (wave < (uint8_t) Wave_Max_Count && freq >= 10U && freq <= 50000U &&
                duty >= 1U && duty <= 100U && amp_mv >= 0 && amp_mv <= 4950 &&
                bias_mv >= -4950 && bias_mv <= 4950) {
                FreqValue = (float) freq;
                DutyValue = (float) duty;
                AmpValue = (float) amp_mv / 1000.0f;
                BiasValue = (float) bias_mv / 1000.0f;
                fmt_u32_padded(freq_str, sizeof(freq_str), (uint32_t) freq, 5U);
                fmt_u32_padded(duty_str, sizeof(duty_str), (uint32_t) duty, 3U);
                fmt_fixed(amp_str, sizeof(amp_str), AmpValue, 2U, 0U, 0U);
                fmt_fixed(bias_str, sizeof(bias_str), BiasValue, 2U, 0U, FMT_SIGN);

                current_wave = (WaveCursor_e) wave;
                previous_wave = current_wave;
                current_param = Param_Freq;
                previous_param = Param_Freq;
                awg_current_page = PAGE_MAIN;
                awg_previous_page = PAGE_MAIN;
                last_top = 0;
                uint8_t column_top = 0U;
                uint8_t column_rel = 0U;
                calc_render_params(current_wave, &column_top, &column_rel);
                ColumnPageIndex = column_top;
                ColumnPageSelectIndex = column_rel;
                last_idx = column_rel;

                ok = true;
                if (IsOutputOn) {
                    if (GenerateWave(current_wave) != HAL_OK) {
                        WaveGen_Stop();
                        IsOutputOn = false;
                        ok = false;
                    }
                }
                DrawAwgMainBasicElement();
                StartBeezer(0);
            }
        } else if (op == AWG_REMOTE_OP_OUTPUT) {
            if (on != 0U) {
                if (GenerateWave(current_wave) == HAL_OK) {
                    IsOutputOn = true;
                    ok = true;
                } else {
                    WaveGen_Stop();
                    IsOutputOn = false;
                    ok = false;
                }
            } else {
                IsOutputOn = false;
                WaveGen_Stop();
                ok = true;
            }
            DrawIndiccateBox(IsOutputOn);
            StartBeezer(0);
        }
    }

    __disable_irq();
    if (s_awg_remote_state == 2U) {
        s_awg_remote_ok = ok ? 1U : 0U;
        s_awg_remote_state = 3U;
    }
    __enable_irq();
}

/************************ 页面处理函数 ************************/
/**
 * @brief 主界面按键处理函数
 * @param msg: 按键事件消息
 * @note  处理波形选择、输出开关、页面切换等操作
 */
void awg_main_page_handler(KeyEventMsg_t msg) {
    // 编码器右转/下键：选中波形向下切换
    if (msg.key == KEY_DOWN || msg.event == ENCODER_EVENT_RIGHT || msg.event == ENCODER_EVENT_PRESS_RIGHT) {
        previous_wave = current_wave;
        // 边界处理：不超过最大波形索引
        current_wave = (current_wave < Wave_Max_Count - 1) ? (current_wave + 1) : Wave_Max_Count - 1;

        // 输出开启时，实时更新波形
        if (IsOutputOn == true) {GenerateWave(current_wave);}
    }
    // 编码器左转/上键：选中波形向上切换
    else if (msg.key == KEY_UP || msg.event == ENCODER_EVENT_LEFT || msg.event == ENCODER_EVENT_PRESS_LEFT) {
        previous_wave = current_wave;
        // 边界处理：不小于最小波形索引
        current_wave = (current_wave > Wave_Sine) ? (current_wave - 1) : Wave_Sine;

        // 输出开启时，实时更新波形
        if (IsOutputOn == true) {GenerateWave(current_wave);}
    }
    // 确认键（短按）：进入参数选择页面
    else if ((msg.key == KEY_SET || msg.key == KEY_ENCODER) && msg.event == KEY_EVENT_CLICK) {
        awg_current_page = PAGE_PARAM_SELECT;
        awg_previous_page = PAGE_MAIN;

        // 绘制参数选择页默认焦点框
        lcd_draw_round_rect(100, 117, 303, 140, 12, COLOR_TITLE_TEXT, 0);
        // 重置参数选中状态
        current_param = Param_Freq;
        previous_param = Param_Freq;
        StartBeezer(0); // 蜂鸣器反馈
    }
    // SET键（长按）：翻转输出状态
    else if (msg.key == KEY_SET && msg.event == KEY_EVENT_LONG_PRESS) {
        IsOutputOn = !IsOutputOn;       // 翻转输出状态
        DrawIndiccateBox(IsOutputOn);   // 更新输出提示框

        // 输出开启则生成波形，关闭则停止
        if (IsOutputOn) {GenerateWave(current_wave);}
        else {WaveGen_Stop();}

        StartBeezer(0); // 蜂鸣器反馈
        return;
    }
    // 编码器按键（长按）：返回LVGL主页面
    else if (msg.key == KEY_ENCODER && msg.event == KEY_EVENT_LONG_PRESS) {
        AppListType APP = APP_HOME;
        StartBeezer(0); // 蜂鸣器反馈
        osMessageQueuePut(AppSwitchQueueHandle, &APP, 0, 10);
        return;
    } else {
        return; // 其他按键不处理
    }

    // 蜂鸣器反馈
    StartBeezer(0);

    // 波形切换后，更新左侧栏和预览图
    if (current_wave != previous_wave) {
        uint8_t wave_idx, select_idx;
        // 计算列表渲染参数
        calc_render_params(current_wave, &wave_idx, &select_idx);
        // 更新左侧栏显示
        DrawLeftColumn(wave_idx, select_idx);
        // 更新波形预览图
        DrawWavePreview(current_wave);
        awg_preview_anim_start();
    }
}

/**
 * @brief 参数选择页按键处理函数
 * @param msg: 按键事件消息
 * @note  处理参数选择、页面返回、进入参数编辑页等操作
 */
void param_select_handler(KeyEventMsg_t msg) {
    // 编码器右转/下键：选中参数向下切换
    if (msg.key == KEY_DOWN || msg.event == ENCODER_EVENT_RIGHT || msg.event == ENCODER_EVENT_PRESS_RIGHT) {
        previous_param = current_param;
        // 循环切换：到最后一个参数后回到第一个
        current_param = (current_param < Param_Bias) ? (current_param + 1) : Param_Freq;
    }
    // 编码器左转/上键：选中参数向上切换
    else if (msg.key == KEY_UP || msg.event == ENCODER_EVENT_LEFT || msg.event == ENCODER_EVENT_PRESS_LEFT) {
        previous_param = current_param;
        // 循环切换：到第一个参数后回到最后一个
        current_param = (current_param > Param_Freq) ? (current_param - 1) : Param_Bias;
    }
    // 确认键（长按）：返回主界面
    else if ((msg.key == KEY_SET || msg.key == KEY_ENCODER) && msg.event == KEY_EVENT_LONG_PRESS) {
        awg_focus_anim_finish();
        // 擦除当前参数的焦点框
        lcd_draw_round_rect(100, PARAM_ROW_START_Y + current_param * PARAM_ROW_HEIGHT - 3, 303,
                            PARAM_ROW_START_Y + current_param * PARAM_ROW_HEIGHT + 20, 12, COLOR_PARAM_BG, 0);
        StartBeezer(0); // 蜂鸣器反馈

        // 切换回主界面
        awg_current_page = PAGE_MAIN;
        awg_previous_page = PAGE_PARAM_SELECT;
        return;
    }
    // 确认键（短按）：进入对应参数编辑页
    else if ((msg.key == KEY_SET || msg.key == KEY_ENCODER) && msg.event == KEY_EVENT_CLICK) {
        // 切换到对应参数编辑页
        awg_current_page = current_param + PAGE_FREQ_DIGIT;
        awg_previous_page = PAGE_PARAM_SELECT;

        StartBeezer(0); // 蜂鸣器反馈

        // 绘制参数编辑页初始焦点条
        switch (awg_current_page) {
            case PAGE_FREQ_DIGIT: // 频率编辑页
                freq_digit_current = freq_unit;
                lcd_draw_line(177 + 13 * 4, 137, 177 + 13 * 4 + 10, 137, 0x87d3);
                break;
            case PAGE_DUTY_DIGIT: // 占空比编辑页
                duty_digit_current = duty_unit;
                lcd_draw_line(177 + 13 * 3, 166, 177 + 13 * 3 + 10, 166, 0x87d3);
                break;
            case PAGE_AMP_DIGIT: // 振幅编辑页
                amp_digit_current = amp_hundredth;
                lcd_draw_line(182 + 13 * 3, 195, 182 + 13 * 3 + 10, 195, 0x87d3);
                break;
            case PAGE_BIAS_DIGIT: // 偏置编辑页
                bias_digit_current = bias_hundredth;
                lcd_draw_line(182 + 13 * 3, 224, 182 + 13 * 3 + 10, 224, 0x87d3);
                break;
            default:
                break;
        }
        return;
    } else {
        return; // 其他按键不处理
    }

    // 蜂鸣器反馈
    StartBeezer(0);

    // 参数选择焦点：旧框淡出、新框淡入
    awg_focus_anim_start((uint8_t) previous_param, (uint8_t) current_param);
}

/**
 * @brief 数位编辑上下文（频率/占空比/振幅/偏置四个编辑页共用同一套按键逻辑）
 * @note  四个页面的差异只体现在：绑定的参数、数位范围、步进、上下限、显示位置与
 *        数位示意条的位置，因此统一由 awg_digit_handler() 处理
 */
typedef struct {
    float    *value;          // 关联的参数值
    uint8_t  *digit;          // 当前编辑数位
    uint8_t   digit_min;      // 最低数位
    uint8_t   digit_max;      // 最高数位
    float     step;           // 数位步进（个位对应一个步进，十位为 step*10 ...）
    float     value_min;      // 参数下限
    float     value_max;      // 参数上限
    uint16_t  text_x;         // 数值显示位置
    uint16_t  text_y;
    char     *text;           // 数值显示字符串缓冲
    uint16_t  text_size;
    uint8_t   text_width;     // 整数显示的最小位数（is_int 时有效）
    uint8_t   decimals;       // 小数位数（浮点显示时有效）
    uint8_t   text_flags;     // fmt_fixed 的标志位
    uint8_t   is_int;         // 1：按整数显示（频率/占空比）
    uint8_t   prev_page;      // 返回参数选择页时记录的"上一个页面"
    uint16_t  bar_x1;         // 数位示意条的擦除范围
    uint16_t  bar_x2;
    uint16_t  bar_y;
    const uint8_t *bar_pos;   // 各数位对应示意条的 X 坐标表
} AwgDigitCtx_t;

// 各页面数位示意条的 X 坐标表（下标即数位）
static const uint8_t freq_bar_pos[] = {229, 216, 203, 190, 177};   // 个位 ~ 万位
static const uint8_t duty_bar_pos[] = {216, 203, 190};             // 个位 ~ 百位
static const uint8_t amp_bar_pos[]  = {221, 208, 187};             // 百分位 ~ 个位
static const uint8_t bias_bar_pos[] = {221, 208, 187};             // 百分位 ~ 个位

static const AwgDigitCtx_t freq_ctx = {
    .value = &FreqValue, .digit = &freq_digit_current,
    .digit_min = freq_unit, .digit_max = freq_ten_thousand,
    .step = 1.0f, .value_min = 10.0f, .value_max = 50000.0f,
    .text_x = 177, .text_y = PARAM_ROW_START_Y,
    .text = freq_str, .text_size = sizeof(freq_str), .text_width = 5,
    .decimals = 0, .text_flags = 0, .is_int = 1,
    .prev_page = PAGE_FREQ_DIGIT,
    .bar_x1 = 177, .bar_x2 = 257, .bar_y = 137, .bar_pos = freq_bar_pos,
};

static const AwgDigitCtx_t duty_ctx = {
    .value = &DutyValue, .digit = &duty_digit_current,
    .digit_min = duty_unit, .digit_max = duty_hundredth,
    .step = 1.0f, .value_min = 1.0f, .value_max = 100.0f,
    .text_x = 190, .text_y = PARAM_ROW_START_Y + 1 * PARAM_ROW_HEIGHT,
    .text = duty_str, .text_size = sizeof(duty_str), .text_width = 3,
    .decimals = 0, .text_flags = 0, .is_int = 1,
    .prev_page = PAGE_DUTY_DIGIT,
    .bar_x1 = 177, .bar_x2 = 257, .bar_y = 166, .bar_pos = duty_bar_pos,
};

static const AwgDigitCtx_t amp_ctx = {
    .value = &AmpValue, .digit = &amp_digit_current,
    .digit_min = amp_hundredth, .digit_max = amp_unit,
    // 上下限必须和 wave_generator.h 的 MAX_AMPLITUDE 一致，否则设到 4.96~5.00
    // 时波形函数会直接返回错误，界面上显示新值但输出还是旧波形
    .step = 0.01f, .value_min = MIN_AMPLITUDE, .value_max = MAX_AMPLITUDE,
    .text_x = 188, .text_y = PARAM_ROW_START_Y + 2 * PARAM_ROW_HEIGHT,
    .text = amp_str, .text_size = sizeof(amp_str), .text_width = 0,
    .decimals = 2, .text_flags = 0, .is_int = 0,
    .prev_page = PAGE_AMP_DIGIT,
    .bar_x1 = 177, .bar_x2 = 257, .bar_y = 195, .bar_pos = amp_bar_pos,
};

static const AwgDigitCtx_t bias_ctx = {
    .value = &BiasValue, .digit = &bias_digit_current,
    .digit_min = bias_hundredth, .digit_max = bias_unit,
    .step = 0.01f, .value_min = MIN_BIAS, .value_max = MAX_BIAS,
    .text_x = 175, .text_y = PARAM_ROW_START_Y + 3 * PARAM_ROW_HEIGHT,
    .text = bias_str, .text_size = sizeof(bias_str), .text_width = 0,
    .decimals = 2, .text_flags = FMT_SIGN, .is_int = 0,
    .prev_page = PAGE_BIAS_DIGIT,
    .bar_x1 = 177, .bar_x2 = 257, .bar_y = 224, .bar_pos = bias_bar_pos,
};

/* 数位编辑光标：当前数位下方的 10px 横条以 500ms 周期闪烁 */
#define AWG_DIGIT_BLINK_MS 250U
static const AwgDigitCtx_t *s_awg_digit_blink_ctx = NULL;
static uint8_t  s_awg_digit_blink_digit = 0xFFU;
static bool     s_awg_digit_blink_visible = true;
static uint32_t s_awg_digit_blink_next = 0U;

static const AwgDigitCtx_t *awg_digit_active_ctx(void) {
    switch (awg_current_page) {
        case PAGE_FREQ_DIGIT: return &freq_ctx;
        case PAGE_DUTY_DIGIT: return &duty_ctx;
        case PAGE_AMP_DIGIT:  return &amp_ctx;
        case PAGE_BIAS_DIGIT: return &bias_ctx;
        default:              return NULL;
    }
}

static void awg_digit_cursor_tick(uint32_t now_ms) {
    const AwgDigitCtx_t *ctx = awg_digit_active_ctx();
    uint8_t digit;

    if (ctx == NULL) {
        s_awg_digit_blink_ctx = NULL;
        s_awg_digit_blink_digit = 0xFFU;
        return;
    }
    digit = *ctx->digit;
    if ((ctx != s_awg_digit_blink_ctx) || (digit != s_awg_digit_blink_digit)) {
        s_awg_digit_blink_ctx = ctx;
        s_awg_digit_blink_digit = digit;
        s_awg_digit_blink_visible = true;
        s_awg_digit_blink_next = now_ms + AWG_DIGIT_BLINK_MS;
        return;
    }
    if ((int32_t) (now_ms - s_awg_digit_blink_next) >= 0) {
        uint16_t bar_x = ctx->bar_pos[digit];

        s_awg_digit_blink_visible = !s_awg_digit_blink_visible;
        s_awg_digit_blink_next = now_ms + AWG_DIGIT_BLINK_MS;
        lcd_draw_line(bar_x, ctx->bar_y, (uint16_t) (bar_x + 10U), ctx->bar_y,
                      s_awg_digit_blink_visible ? 0x87d3 : COLOR_PARAM_BG);
    }
}

/**
 * @brief 数位编辑页通用按键处理（频率/占空比/振幅/偏置共用）
 * @param msg: 按键事件消息
 * @param ctx: 该参数对应的编辑上下文
 * @note  上/下键与编码器按下左右切换数位，编码器旋转按数位步进增减数值，
 *        确认键返回参数选择页；数值变化且输出开启时实时重绘波形
 */
static void awg_digit_handler(KeyEventMsg_t msg, const AwgDigitCtx_t *ctx) {
    uint8_t digit = *ctx->digit;

    // 切换到更高数位
    if (msg.key == KEY_UP || msg.event == ENCODER_EVENT_PRESS_LEFT) {
        *ctx->digit = (digit < ctx->digit_max) ? (uint8_t)(digit + 1) : ctx->digit_min;
    }
    // 切换到更低数位
    else if (msg.key == KEY_DOWN || msg.event == ENCODER_EVENT_PRESS_RIGHT) {
        *ctx->digit = (digit > ctx->digit_min) ? (uint8_t)(digit - 1) : ctx->digit_max;
    }
    // 编码器旋转：按当前数位增减数值
    else if (msg.event == ENCODER_EVENT_LEFT || msg.event == ENCODER_EVENT_RIGHT) {
        const int8_t dir = (msg.event == ENCODER_EVENT_LEFT) ? -1 : 1;
        float new_value = *ctx->value + (float)dir * ctx->step * awg_pow10_table[digit];
        if (new_value < ctx->value_min) { new_value = ctx->value_min; }
        if (new_value > ctx->value_max) { new_value = ctx->value_max; }
        *ctx->value = new_value;

        // 更新数值显示字符串
        if (ctx->is_int) {
            fmt_u32_padded(ctx->text, ctx->text_size, (uint32_t)new_value, ctx->text_width);
        } else {
            fmt_fixed(ctx->text, ctx->text_size, new_value, ctx->decimals, 0, ctx->text_flags);
        }
        lcd_draw_string(ctx->text_x, ctx->text_y, ctx->text, &yahei16x16,
                        COLOR_TEXT_HIGHLIGHT, COLOR_PARAM_BG, -3);

        StartBeezer(0);
        // 输出开启时，实时更新波形
        if (IsOutputOn == true) {
            GenerateWave(current_wave);
        }
        return;
    }
    // 确认键：返回参数选择页
    else if (msg.key == KEY_SET || msg.key == KEY_ENCODER) {
        awg_current_page = PAGE_PARAM_SELECT;
        awg_previous_page = (AWG_AppPage_t)ctx->prev_page;
        // 清空数位选择示意条
        lcd_draw_line(ctx->bar_x1, ctx->bar_y, ctx->bar_x2, ctx->bar_y, COLOR_PARAM_BG);
        StartBeezer(0);
        return;
    } else {
        return; // 其他按键不处理
    }

    // 蜂鸣器反馈
    StartBeezer(0);

    // 清空旧的数位选择示意条，再按新的数位绘制
    lcd_draw_line(ctx->bar_x1, ctx->bar_y, ctx->bar_x2, ctx->bar_y, COLOR_PARAM_BG);
    const uint16_t bar_x = ctx->bar_pos[*ctx->digit];
    lcd_draw_line(bar_x, ctx->bar_y, bar_x + 10, ctx->bar_y, 0x87d3);
}

/**
 * @brief 频率参数编辑页按键处理函数
 */
void freq_digit_handler(KeyEventMsg_t msg) { awg_digit_handler(msg, &freq_ctx); }

/**
 * @brief 占空比参数编辑页按键处理函数
 */
void duty_digit_handler(KeyEventMsg_t msg) { awg_digit_handler(msg, &duty_ctx); }

/**
 * @brief 振幅参数编辑页按键处理函数
 */
void amp_digit_handler(KeyEventMsg_t msg) { awg_digit_handler(msg, &amp_ctx); }

/**
 * @brief 偏置参数编辑页按键处理函数
 */
void bias_digit_handler(KeyEventMsg_t msg) { awg_digit_handler(msg, &bias_ctx); }

/************************ 页面处理函数映射表 ************************/
static void (*page_handlers[PAGE_NUM])(KeyEventMsg_t) = {
    [PAGE_MAIN] = awg_main_page_handler,
    [PAGE_PARAM_SELECT] = param_select_handler,
    [PAGE_FREQ_DIGIT] = freq_digit_handler,
    [PAGE_DUTY_DIGIT] = duty_digit_handler,
    [PAGE_AMP_DIGIT] = amp_digit_handler,
    [PAGE_BIAS_DIGIT] = bias_digit_handler,
};

/************************ 任务入口函数 ************************/
KeyEventMsg_t AWG_Keymsg; // 按键事件消息缓存

/**
 * @brief AWG任务入口函数
 * @param argument: 任务参数（未使用）
 * @note  循环读取按键消息，并分发到当前页面的处理函数
 */
void Start_AwgTask(void *argument) {
    // 任务启动时先挂起，等待外部唤醒
    osThreadSuspend(AwgTaskHandle);

    for (;;) {
        // 读取按键事件消息；20ms 超时用于驱动数位编辑光标闪烁。
        // 原来超时给 0，取不到就立刻返回，等于 100% 占着 CPU 空转。
        if (osMessageQueueGet(KeyEventQueueHandle, &AWG_Keymsg, NULL, 20U) == osOK) {
            Wdt_Kick(WDT_AWG);  // 只记录不判定：本任务无按键时长期阻塞在队列上
            // 分发到当前页面的处理函数
            page_handlers[awg_current_page](AWG_Keymsg);
        }
        Awg_Remote_Service();
        {
            uint32_t ui_now = osKernelGetTickCount();

            awg_digit_cursor_tick(ui_now);
            awg_focus_anim_tick(ui_now);
            awg_preview_anim_tick(ui_now);
        }
    }
}

/************************ 任务控制函数 ************************/
/**
 * @brief 挂起AWG任务
 * @note  波形输出保持运行（切到示波器可以直接观察本机信号源），只挂起输入检测与AWG任务
 */
void Suspend_AwgTask(void) {
    Awg_Remote_Abort();
    // 这里故意不停波形：切到示波器/万用表时可以继续观察本机信号源的输出
    Suspend_IndevDetectTask(); // 挂起输入设备检测任务
    osThreadSuspend(AwgTaskHandle); // 挂起AWG任务
}

/**
 * @brief 恢复AWG任务
 * @note  重置页面状态，重新绘制界面，恢复输入设备检测任务和AWG任务
 */
void Resume_AwgTask(void) {
    Awg_Remote_Abort();
    // 恢复离开时的输出状态。原来的实现不管之前开没开都强行停掉输出，
    // 但 IsOutputOn 没跟着复位，于是指示灯显示关、变量还是 true，要按两次才能开
    if (IsOutputOn) {
        GenerateWave(current_wave);
    } else {
        WaveGen_Stop();
        WaveGen_DC(1000, 0, 0, 0); // 输出0V
    }

    // 重置页面状态
    awg_current_page = PAGE_MAIN;
    awg_previous_page = PAGE_MAIN;

    // 左侧栏按当前波形定位
    last_top = 0;
    uint8_t column_top = 0;
    uint8_t column_rel = 0;
    calc_render_params(current_wave, &column_top, &column_rel);
    ColumnPageIndex = column_top;
    ColumnPageSelectIndex = column_rel;
    last_idx = column_rel;
    previous_wave = current_wave;

    // 重新绘制基础界面
    DrawAwgMainBasicElement();

    // 恢复任务运行
    osThreadResume(AwgTaskHandle);
    Resume_IndevDetectTask(); // 恢复输入设备检测任务
}
