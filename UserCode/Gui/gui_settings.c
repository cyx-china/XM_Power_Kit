/**
  ******************************************************************************
  * @file           : gui_settings.c
  * @brief          : 系统设置界面（自研 GUI）：分组列表 + 滑条/开关/下拉选择 + 返回
  * @date           : 2026/11/13
  ******************************************************************************
  * 交互沿用原 LVGL 手感：
  *   · 编码器旋转 / 上下键 —— 在行之间移动焦点
  *   · SET / 编码器单击    —— 滑条进入编辑态、开关直接切换、下拉项展开列表、返回按钮退出
  *   · 编辑态旋转          —— 调整数值，再按一次 SET 退出编辑
  *   · MODE                —— 退出编辑 / 保存并返回首页
  ******************************************************************************
  */

#include "gui.h"
#include "gui_anim.h"
#include "cmsis_os2.h"
#include "os_handles.h"
#include "UserTask.h"
#include "UserDefineManage.h"
#include "SwitchManager.h"
#include "ST7789.h"
#include "tim.h"
#include "wave_generator.h"

#include <stdio.h>
#include <string.h>

/*=============================== 布局参数 ===============================*/
#define SET_HEAD_H        36U
#define SET_BODY_Y0       36U
#define SET_BODY_Y1       239U
#define SET_ROW_X0        8U
#define SET_ROW_X1        311U
#define SET_ROW_W         (SET_ROW_X1 - SET_ROW_X0 + 1U)
#define SET_ROW_H         44U
#define SET_TITLE_H       26U
#define SET_ROW_GAP       4U
#define SET_TEXT_DX       14U

/* 左侧焦点指示条（不再用包围整行的焦点框，避免焦点切换时重画整行内容） */
#define SET_FOCUS_BAR_X        2U
#define SET_FOCUS_BAR_W        4U
#define SET_FOCUS_BAR_Y_OFF    6U
#define SET_FOCUS_BAR_H        32U
#define SET_FOCUS_ANIM_MS      120U
#define SET_FOCUS_ANIM_STEP_MS 20U

/* 控件值变化动画：滑条填充/开关滑块 */
#define SET_CTRL_ANIM_MS       140U
#define SET_CTRL_ANIM_STEP_MS  20U
#define SET_PANEL_ANIM_MS      200U
#define SET_PANEL_ANIM_STEP_MS 20U
#define SET_TOAST_ANIM_MS      150U
#define SET_TOAST_ANIM_STEP_MS 20U
#define SET_SCROLL_ANIM_MS     160U
#define SET_SCROLL_ANIM_STEP_MS 40U
#define SET_VALUE_CLEAR_W      84U

/*=============================== 行定义 ===============================*/
typedef enum {
    ROW_TITLE = 0,
    ROW_SLIDER,
    ROW_SWITCH,
    ROW_CHOICE,
    ROW_BUTTON
} SetRowKind_t;

typedef enum {
    SK_SLEEP = 0,
    SK_BRIGHT,
    SK_FLIP,
    SK_ROTATE,
    SK_FLIP_HORIZONTAL,
    SK_BEEP_VOL,
    SK_BEEP_TIME,
    SK_DAC_SWAP,
    SK_FAN_EN,
    SK_FAN_TEMP,
    SK_FAN_FULL,
    SK_RST_CAL,
    SK_RST_ALL,
    SK_BACK,
    SK_NONE = 0xFF
} SetKey_t;

typedef struct {
    SetRowKind_t kind;
    SetKey_t key;
    const char *label;
    int16_t min;
    int16_t max;
} SetRow_t;

static const SetRow_t s_rows[] = {
    { ROW_TITLE,  SK_NONE,      "显示设置",     0,   0 },
    { ROW_CHOICE, SK_SLEEP,     "自动休眠",     0,   5 },
    { ROW_SLIDER, SK_BRIGHT,    "屏幕亮度",     10, 100 },
    { ROW_SWITCH, SK_FLIP,      "颜色翻转",     0,   1 },
    { ROW_SWITCH, SK_ROTATE,    "屏幕旋转",     0,   1 },
    { ROW_SWITCH, SK_FLIP_HORIZONTAL, "左右翻转", 0,   1 },
    { ROW_TITLE,  SK_NONE,      "蜂鸣器设置",   0,   0 },
    { ROW_SLIDER, SK_BEEP_VOL,  "蜂鸣音量",     0,  100 },
    { ROW_SLIDER, SK_BEEP_TIME, "蜂鸣时长",     1,   8 },
    { ROW_TITLE,  SK_NONE,      "信号源设置",   0,   0 },
    { ROW_SWITCH, SK_DAC_SWAP,  "DAC 输出交换", 0,   1 },
    { ROW_TITLE,  SK_NONE,      "风扇设置",     0,   0 },
    { ROW_SWITCH, SK_FAN_EN,    "风扇使能",     0,   1 },
    { ROW_SLIDER, SK_FAN_TEMP,  "启转温度",     20,  50 },
    { ROW_SLIDER, SK_FAN_FULL,  "满速温度",     45,  80 },
    { ROW_TITLE,  SK_NONE,      "恢复设置",     0,   0 },
    { ROW_BUTTON, SK_RST_CAL,   "恢复默认校准", 0,   0 },
    { ROW_BUTTON, SK_RST_ALL,   "恢复全部参数", 0,   0 },
    { ROW_BUTTON, SK_BACK,      "返回",         0,   0 }
};

#define SET_ROW_NUM   ((uint8_t) (sizeof(s_rows) / sizeof(s_rows[0])))

/* 休眠时间档位（秒），与原实现一致 */
static const uint16_t s_sleep_seconds[6] = { 0, 60, 300, 600, 1800, 3600 };
static const char *const s_sleep_labels[6] = { "关闭", "1分钟", "5分钟", "10分钟", "30分钟", "1小时" };

/*=============================== 状态 ===============================*/
static uint8_t s_focus = 1;        // 当前焦点行
static bool s_edit = false;        // 是否处于编辑态
static uint16_t s_offset = 0;      // 列表滚动偏移（内容坐标）
static bool s_popup = false;       // 下拉选择面板是否展开
static uint8_t s_popup_sel = 0;    // 面板里选中的项
static uint8_t s_confirm = 0;      // 确认框：0 关 / 1 恢复默认校准 / 2 恢复全部参数
static uint8_t s_confirm_sel = 1;  // 确认框选择：0 取消 / 1 确定

/* 保存去抖：改完参数等 600ms 没人再动才落盘，避免转编码器时反复擦写文件 */
#define SET_SAVE_DELAY_MS   600U
#define SET_SAVE_RETRY_MS   3000U
#define SET_TOAST_MS        1200U

static bool s_dirty = false;            // 有未落盘的改动
static uint32_t s_save_due = 0;         // 到点保存（系统节拍）
static bool s_toast_on = false;         // 提示条是否显示
static uint32_t s_toast_until = 0;      // 提示条消失时刻
static const char *s_toast_text = "";   // 提示文本（只指向常量字符串）
static uint16_t s_toast_color = GUI_COL_TEXT;

/* 焦点条滑动动画状态 */
static GuiAnim_t s_focus_anim;
static bool      s_focus_anim_active = false;
static uint16_t  s_bar_cur_y = 0U;      // 当前实际画出的焦点条顶边
static uint16_t  s_bar_from_y = 0U;
static uint16_t  s_bar_to_y = 0U;

/* 控件动画（滑条/开关）：状态统一用 0~1000，滑条 = 百分比×10，开关 0/1000 */
typedef enum {
    SET_CTRL_NONE = 0,
    SET_CTRL_SLIDER,
    SET_CTRL_SWITCH
} SetCtrlAnimKind_t;

static GuiAnim_t s_ctrl_anim;
static bool      s_ctrl_anim_active = false;
static uint8_t   s_ctrl_anim_row = 0U;
static uint8_t   s_ctrl_anim_kind = SET_CTRL_NONE;
static uint16_t  s_ctrl_from = 0U;
static uint16_t  s_ctrl_to = 0U;
static uint16_t  s_ctrl_cur = 0U;

/* 下拉面板 / 确认框的淡入动画 */
static GuiAnim_t s_popup_anim;
static bool      s_popup_anim_active = false;
static bool      s_popup_closing = false;
static bool      s_popup_close_apply = false;
static uint16_t  s_popup_progress = 0U;
static uint16_t  s_popup_from = 0U;
static uint16_t  s_popup_to = 1000U;
static GuiAnim_t s_confirm_anim;
static bool      s_confirm_anim_active = false;
static bool      s_confirm_closing = false;
static bool      s_confirm_close_apply = false;
static uint16_t  s_confirm_progress = 0U;
static uint16_t  s_confirm_from = 0U;
static uint16_t  s_confirm_to = 1000U;

/* 提示条淡入/淡出动画 */
static GuiAnim_t s_toast_anim;
static bool      s_toast_anim_active = false;
static bool      s_toast_closing = false;
static uint16_t  s_toast_progress = 1000U;
static uint16_t  s_toast_from = 1000U;
static uint16_t  s_toast_to = 1000U;

/* 列表滚动动画 */
static GuiAnim_t s_scroll_anim;
static bool      s_scroll_anim_active = false;
static uint16_t  s_scroll_from = 0U;
static uint16_t  s_scroll_to = 0U;

static void set_draw_all(void);
static void set_draw_body(void);
static void set_draw_confirm(void);
static void set_draw_confirm_at(uint16_t progress);
static void set_confirm_anim_stop(void);
static void set_confirm_anim_start(void);
static void set_confirm_close_start(bool apply);
static void set_draw_toast(void);
static void set_draw_toast_at(uint16_t progress);
static void set_draw_popup_at(uint16_t progress);
static void set_popup_anim_stop(void);
static void set_popup_anim_start(void);
static void set_popup_close_start(bool apply);
static void set_scroll_finish(void);
static void set_repaint(void);
static void set_mark_dirty(void);
static void set_toast_show(const char *text, uint16_t color);
static void set_apply_hardware(void);

/*=============================== 工具函数 ===============================*/
static uint16_t set_row_top(uint8_t index) {
    uint16_t top = 0;
    uint8_t i;

    for (i = 0; i < index; i++) {
        top = (uint16_t) (top + ((s_rows[i].kind == ROW_TITLE) ? SET_TITLE_H : SET_ROW_H) + SET_ROW_GAP);
    }
    return top;
}

static uint16_t set_row_height(uint8_t index) {
    return (s_rows[index].kind == ROW_TITLE) ? SET_TITLE_H : SET_ROW_H;
}

static uint16_t set_content_height(void) {
    uint16_t total = 0;
    uint8_t i;

    for (i = 0; i < SET_ROW_NUM; i++) {
        total = (uint16_t) (total + set_row_height(i) + SET_ROW_GAP);
    }
    return total;
}

static bool set_row_visible(uint8_t index) {
    int32_t y = (int32_t) SET_BODY_Y0 + (int32_t) set_row_top(index) - (int32_t) s_offset;
    int32_t bottom = y + (int32_t) set_row_height(index);

    return (bottom > (int32_t) SET_BODY_Y0) && (y < (int32_t) (SET_BODY_Y1 + 1U));
}

static uint16_t set_row_card_bg(uint8_t index) {
    return (s_edit && index == s_focus) ? GUI_RGB( 30,  43,  77) : GUI_COL_CARD;
}

/* 取行的屏幕 y；顶部被裁掉的行不画控件，返回 false */
static bool set_row_y(uint8_t index, uint16_t *y) {
    int32_t y32;

    if (!set_row_visible(index)) {
        return false;
    }
    y32 = (int32_t) SET_BODY_Y0 + (int32_t) set_row_top(index) - (int32_t) s_offset;
    if (y32 < (int32_t) SET_BODY_Y0) {
        return false;
    }
    *y = (uint16_t) y32;
    return true;
}

/* 焦点条只画在卡片左侧的纯色背景区，不会盖住行内文字/控件 */
static uint16_t set_focus_bar_top(uint8_t index) {
    int32_t row_y = (int32_t) SET_BODY_Y0 + (int32_t) set_row_top(index) - (int32_t) s_offset;
    int32_t top = row_y + (int32_t) SET_FOCUS_BAR_Y_OFF;
    int32_t max_top = (int32_t) SET_BODY_Y1 - (int32_t) SET_FOCUS_BAR_H + 1;

    if (top < (int32_t) SET_BODY_Y0) {
        top = (int32_t) SET_BODY_Y0;
    }
    if (top > max_top) {
        top = max_top;
    }
    return (uint16_t) top;
}

static void set_draw_focus_bar(uint16_t top) {
    Gui_RoundFill(SET_FOCUS_BAR_X, top,
                  (uint16_t) (SET_FOCUS_BAR_X + SET_FOCUS_BAR_W - 1U),
                  (uint16_t) (top + SET_FOCUS_BAR_H - 1U),
                  2U, GUI_COL_ACCENT);
}

static void set_clear_focus_bar(uint16_t top) {
    Gui_Fill(SET_FOCUS_BAR_X, top,
             (uint16_t) (SET_FOCUS_BAR_X + SET_FOCUS_BAR_W - 1U),
             (uint16_t) (top + SET_FOCUS_BAR_H - 1U), GUI_COL_BG);
}

static void set_focus_anim_stop(void) {
    s_focus_anim_active = false;
    Gui_Anim_Stop(&s_focus_anim);
}

static void set_focus_bar_animate(uint16_t from_y, uint16_t to_y) {
    s_bar_from_y = from_y;
    s_bar_to_y = to_y;
    Gui_Anim_Start(&s_focus_anim, osKernelGetTickCount(),
                   SET_FOCUS_ANIM_MS, SET_FOCUS_ANIM_STEP_MS);
    s_focus_anim_active = true;
}

/* 读取某行的当前值 */
static int16_t set_get(uint8_t index) {
    int16_t value = 0;
    uint8_t i;

    switch (s_rows[index].key) {
        case SK_SLEEP:
            value = 0;
            for (i = 0; i < 6; i++) {
                if (UserParam.Screen_Sleeptime == s_sleep_seconds[i]) {
                    value = (int16_t) i;
                    break;
                }
            }
            break;
        case SK_BRIGHT:    value = (int16_t) UserParam.Screen_Brightness;     break;
        case SK_FLIP:      value = (UserParam.Screen_ShowFlip == 0U) ? 1 : 0; break;  // 开关 ON = 反色开启
        case SK_BEEP_VOL:  value = (int16_t) UserParam.Beezer_Volume;         break;
        case SK_BEEP_TIME: value = (int16_t) UserParam.Beezer_Time;           break;
        case SK_FAN_EN:    value = (int16_t) UserParam.Fan_Enable;            break;
        case SK_FAN_TEMP:  value = (int16_t) UserParam.Fan_StartTemperature;  break;
        case SK_FAN_FULL:  value = (int16_t) UserParam.Fan_FullTemperature;   break;
        case SK_ROTATE:    value = (int16_t) (UserParam.Screen_Rotate180 & 0x01U); break;
        case SK_FLIP_HORIZONTAL: value = (int16_t) (UserParam.Screen_FlipHorizontal & 0x01U); break;
        case SK_DAC_SWAP:  value = (int16_t) (UserParam.DDS_SwapDac & 0x01U);  break;
        default:           value = 0;                                        break;
    }

    if (value < s_rows[index].min) {
        value = s_rows[index].min;
    }
    if (value > s_rows[index].max) {
        value = s_rows[index].max;
    }
    return value;
}

/* 滑条值 → 0~1000（避免滑条动画只按整数百分比跳变） */
static uint16_t set_slider_permille(uint8_t index, int16_t value) {
    const SetRow_t *row = &s_rows[index];
    int32_t range = (int32_t) row->max - (int32_t) row->min;

    if (range <= 0) {
        return 0U;
    }
    if (value < row->min) {
        value = row->min;
    }
    if (value > row->max) {
        value = row->max;
    }
    return (uint16_t) ((int32_t) (value - row->min) * 1000 / range);
}

/* 写入某行的值，并立刻作用到硬件 / 参数 */
static void set_apply(uint8_t index, int16_t value) {
    if (value < s_rows[index].min) {
        value = s_rows[index].min;
    }
    if (value > s_rows[index].max) {
        value = s_rows[index].max;
    }

    switch (s_rows[index].key) {
        case SK_SLEEP:
            UserParam.Screen_Sleeptime = s_sleep_seconds[value];
            IsSleeping = false;
            Sensor_ResetIdleTimer();        // 从"现在"重新计时
            if (UserParam.Screen_Sleeptime == 0U) {
                PWM_SetBrightness((uint8_t) UserParam.Screen_Brightness);
            }
            break;
        case SK_BRIGHT:
            UserParam.Screen_Brightness = (uint16_t) value;
            PWM_SetBrightness((uint8_t) value);
            break;
        case SK_FLIP:
            UserParam.Screen_ShowFlip = (value != 0) ? 0U : 1U;   // 0 = 反色（默认）
            if (value != 0) {
                LCD_WR_CMD(0x21);           // 开启颜色翻转
            } else {
                LCD_WR_CMD(0x20);           // 关闭颜色翻转
            }
            break;
        case SK_BEEP_VOL:
            UserParam.Beezer_Volume = (uint16_t) value;
            if (value > 0) {
                __HAL_TIM_SET_COMPARE(&htim9, TIM_CHANNEL_1, (uint32_t) ((value - 1) / 2));
                StartBeezer(0);             // 试听一下新音量
            } else {
                HAL_TIM_PWM_Stop(&htim9, TIM_CHANNEL_1);   // 音量为 0：直接静音
            }
            break;
        case SK_BEEP_TIME:
            UserParam.Beezer_Time = (uint16_t) value;
            break;
        case SK_DAC_SWAP:
            // 山寨 MCU 会把两个 DAC 通道对调，打开后波形改走 DAC2、偏置走 DAC1
            if ((uint16_t) value != UserParam.DDS_SwapDac) {
                UserParam.DDS_SwapDac = (uint16_t) value;
                WaveGen_ApplyDacSwap();     // 正在输出时立刻换通道
            }
            break;
        case SK_FAN_EN:
            UserParam.Fan_Enable = (uint16_t) value;
            break;
        case SK_FAN_TEMP:
            UserParam.Fan_StartTemperature = (uint16_t) value;
            break;
        case SK_FAN_FULL:
            UserParam.Fan_FullTemperature = (uint16_t) value;
            break;
        case SK_ROTATE:
            UserParam.Screen_Rotate180 = (uint16_t) value;
            LCD_SetOrientation((uint8_t) (value & 0x01),
                               (uint8_t) (UserParam.Screen_FlipHorizontal & 0x01U));
            Gui_Redraw();                   // 只改地址映射，接着必须整屏重绘
            break;
        case SK_FLIP_HORIZONTAL:
            UserParam.Screen_FlipHorizontal = (uint16_t) value;
            LCD_SetOrientation((uint8_t) (UserParam.Screen_Rotate180 & 0x01U),
                               (uint8_t) (value & 0x01));
            Gui_Redraw();
            break;
        default:
            break;
    }
    set_mark_dirty();
}

/* 行内显示值的文本 */
static void set_value_text(uint8_t index, char *buf, uint16_t size) {
    int16_t value = set_get(index);

    switch (s_rows[index].key) {
        case SK_SLEEP:
            (void) snprintf(buf, size, "%s", s_sleep_labels[value]);
            break;
        case SK_BRIGHT:
            (void) snprintf(buf, size, "%d%%", (int) value);
            break;
        case SK_BEEP_VOL:
            if (value == 0) {
                (void) snprintf(buf, size, "%s", "关闭");
            } else {
                (void) snprintf(buf, size, "%d%%", (int) value);
            }
            break;
        case SK_BEEP_TIME:
            (void) snprintf(buf, size, "%dms", (int) value * 10);
            break;
        case SK_FAN_TEMP:
            (void) snprintf(buf, size, "%d℃", (int) value);
            break;
        case SK_FAN_FULL:
            (void) snprintf(buf, size, "%d℃", (int) value);
            break;
        default:
            buf[0] = 0;
            break;
    }
}

/*=============================== 控件动画 ===============================*/
static void set_draw_slider_value_text(uint8_t index) {
    char value_text[12];
    uint16_t y;
    uint16_t x_right;
    uint16_t card_bg;

    if (!set_row_y(index, &y) || ((uint16_t) (y + 26U) > 239U)) {
        return;
    }
    set_value_text(index, value_text, sizeof(value_text));
    x_right = (uint16_t) (SET_ROW_X1 - SET_TEXT_DX);
    card_bg = set_row_card_bg(index);
    Gui_Fill((uint16_t) (x_right - SET_VALUE_CLEAR_W), (uint16_t) (y + 4U),
             (uint16_t) (x_right + 4U), (uint16_t) (y + 28U), card_bg);
    Gui_TextRight(x_right, (uint16_t) (y + 6U), value_text, &ui_text,
                  GUI_COL_ACCENT, card_bg);
}

static void set_draw_slider_state(uint8_t index, uint16_t state_permille) {
    uint16_t y;

    if (!set_row_y(index, &y) || ((uint16_t) (y + 38U) > 239U)) {
        return;
    }
    Gui_SliderState((uint16_t) (SET_ROW_X0 + SET_TEXT_DX), (uint16_t) (y + 30U),
                    (uint16_t) (SET_ROW_W - 2U * SET_TEXT_DX), 8U, state_permille,
                    GUI_COL_ACCENT_DARK, GUI_COL_ACCENT);
}

static void set_draw_switch_state(uint8_t index, uint16_t state_permille) {
    uint16_t y;

    if (!set_row_y(index, &y) || ((uint16_t) (y + 31U) > 239U)) {
        return;
    }
    Gui_SwitchState((uint16_t) (SET_ROW_X1 - SET_TEXT_DX - 44U), (uint16_t) (y + 13U),
                    44U, 18U, state_permille);
}

static void set_ctrl_anim_stop(void) {
    s_ctrl_anim_active = false;
    s_ctrl_anim_kind = SET_CTRL_NONE;
    Gui_Anim_Stop(&s_ctrl_anim);
}

static void set_ctrl_anim_finish(void) {
    uint8_t  row;
    uint8_t  kind;
    uint16_t to_state;

    if (!s_ctrl_anim_active) {
        return;
    }
    row = s_ctrl_anim_row;
    kind = s_ctrl_anim_kind;
    to_state = s_ctrl_to;
    set_ctrl_anim_stop();
    if (kind == SET_CTRL_SLIDER) {
        set_draw_slider_state(row, to_state);
    } else if (kind == SET_CTRL_SWITCH) {
        set_draw_switch_state(row, to_state);
    }
    s_ctrl_cur = to_state;
}

static void set_ctrl_anim_begin(uint8_t row, uint8_t kind,
                                uint16_t from_state, uint16_t to_state) {
    if (s_ctrl_anim_active) {
        if (s_ctrl_anim_row == row && s_ctrl_anim_kind == kind) {
            from_state = s_ctrl_cur;            // 快速连按：从当前画面位置继续
        } else {
            set_ctrl_anim_finish();
        }
    }
    s_ctrl_anim_row = row;
    s_ctrl_anim_kind = kind;
    s_ctrl_from = from_state;
    s_ctrl_to = to_state;
    s_ctrl_cur = from_state;
    Gui_Anim_Start(&s_ctrl_anim, osKernelGetTickCount(),
                   SET_CTRL_ANIM_MS, SET_CTRL_ANIM_STEP_MS);
    s_ctrl_anim_active = true;
}

static void set_ctrl_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;
    uint16_t state;

    if (!s_ctrl_anim_active ||
        !Gui_Anim_Poll(&s_ctrl_anim, now_ms, &progress, &finished)) {
        return;
    }
    state = Gui_Anim_LerpU16(s_ctrl_from, s_ctrl_to, progress);
    if (s_ctrl_anim_kind == SET_CTRL_SLIDER) {
        set_draw_slider_state(s_ctrl_anim_row, state);
    } else if (s_ctrl_anim_kind == SET_CTRL_SWITCH) {
        set_draw_switch_state(s_ctrl_anim_row, state);
    }
    s_ctrl_cur = state;
    if (finished) {
        s_ctrl_anim_active = false;
    }
}

/*=============================== 绘制 ===============================*/
static void set_draw_row(uint8_t index) {
    const SetRow_t *row = &s_rows[index];
    int32_t y32 = (int32_t) SET_BODY_Y0 + (int32_t) set_row_top(index) - (int32_t) s_offset;
    uint16_t y;
    uint16_t card_bg;
    bool fits;
    uint16_t row_h;

    if (!set_row_visible(index)) {
        return;
    }
    row_h = set_row_height(index);
    if (y32 < (int32_t) SET_BODY_Y0) {          // 顶部被窗口裁掉的行：只画露出来的残块
        uint16_t clip_end = (uint16_t) (y32 + (int32_t) row_h - 1);

        if (clip_end > 239U) {
            clip_end = 239U;
        }
        /* 标题行没有卡片底，只留页面底色；普通行补卡片残块 */
        if (row->kind == ROW_TITLE) {
            Gui_Fill((uint16_t) (SET_ROW_X0 - 2U), SET_BODY_Y0,
                     (uint16_t) (SET_ROW_X1 + 2U), clip_end, GUI_COL_BG);
        } else {
            Gui_Fill(SET_ROW_X0, SET_BODY_Y0, SET_ROW_X1, clip_end,
                     set_row_card_bg(index));
        }
        return;
    }
    y = (uint16_t) y32;
    card_bg = set_row_card_bg(index);
    fits = ((uint16_t) (y + SET_ROW_H)) <= 240U;

    if (row->kind == ROW_TITLE) {
        uint16_t clear_top = (y > (uint16_t) (SET_BODY_Y0 + 3U))
                             ? (uint16_t) (y - 4U) : SET_BODY_Y0;
        uint16_t clear_end = (uint16_t) (y + SET_TITLE_H - 1U);

        if (clear_end > SET_BODY_Y1) {
            clear_end = SET_BODY_Y1;
        }
        /* 清掉标题条及其上方 4px 缝隙（滚动时标题行也必须清，不能只画字） */
        Gui_Fill((uint16_t) (SET_ROW_X0 - 2U), clear_top,
                 (uint16_t) (SET_ROW_X1 + 2U), clear_end, GUI_COL_BG);
        if ((uint16_t) (y + 24U) <= 239U) {     // 底部被裁掉的标题行不画字
            Gui_Text(SET_ROW_X0 + 6U, (uint16_t) (y + 4U), row->label, &ui_text,
                     GUI_COL_TEXT_DIM, GUI_COL_BG);
        }
        return;
    }

    /* 卡片行：只清上方 4px 缝隙，卡片本身直接覆盖旧内容（不先整行刷底色，
       避免滚动时每一帧都出现整行闪暗）；最后一行可能被屏幕底部裁掉。 */
    {
        uint16_t y_end = (uint16_t) (y + SET_ROW_H - 1U);
        uint16_t gap_top;

        if (y_end > 239U) {
            y_end = 239U;
        }
        if (y > SET_BODY_Y0) {
            gap_top = (y >= (uint16_t) (SET_BODY_Y0 + 4U))
                      ? (uint16_t) (y - 4U) : SET_BODY_Y0;
            Gui_Fill((uint16_t) (SET_ROW_X0 - 2U), gap_top,
                     (uint16_t) (SET_ROW_X1 + 2U), (uint16_t) (y - 1U), GUI_COL_BG);
        }
        Gui_RoundFill(SET_ROW_X0, y, SET_ROW_X1, y_end, fits ? 7U : 3U, card_bg);
    }

    if ((uint16_t) (y + 26U) <= 239U) {         // 被窗口底部裁掉大半的行不画文字
        Gui_Text((uint16_t) (SET_ROW_X0 + SET_TEXT_DX), (uint16_t) (y + 6U), row->label, &ui_text,
                 GUI_COL_TEXT, card_bg);
    }

    /* 右侧内容（裁剪行里超出可见区的部分不画，避免溢出屏外） */
    switch (row->kind) {
        case ROW_SLIDER: {
            int16_t v = set_get(index);
            uint16_t permille = set_slider_permille(index, v);
            char value_text[12];

            set_value_text(index, value_text, sizeof(value_text));
            if ((uint16_t) (y + 26U) <= 239U) {
                Gui_TextRight(SET_ROW_X1 - SET_TEXT_DX, (uint16_t) (y + 6U), value_text, &ui_text,
                              GUI_COL_ACCENT, card_bg);
            }
            if ((uint16_t) (y + 38U) <= 239U) {
                Gui_SliderState((uint16_t) (SET_ROW_X0 + SET_TEXT_DX), (uint16_t) (y + 30U),
                                (uint16_t) (SET_ROW_W - 2U * SET_TEXT_DX), 8U, permille,
                                GUI_COL_ACCENT_DARK, GUI_COL_ACCENT);
            }
            break;
        }
        case ROW_SWITCH:
            if ((uint16_t) (y + 31U) <= 239U) {
                Gui_SwitchState((uint16_t) (SET_ROW_X1 - SET_TEXT_DX - 44U), (uint16_t) (y + 13U),
                                44U, 18U, (set_get(index) != 0) ? 1000U : 0U);
            }
            break;
        case ROW_CHOICE: {
            char value_text[12];

            set_value_text(index, value_text, sizeof(value_text));
            if ((uint16_t) (y + 33U) <= 239U) {
                Gui_TextRight(SET_ROW_X1 - SET_TEXT_DX, (uint16_t) (y + 13U), value_text, &ui_text,
                              GUI_COL_ACCENT, card_bg);
            }
            break;
        }
        case ROW_BUTTON:
            if ((uint16_t) (y + 33U) <= 239U) {
                Gui_TextRight(SET_ROW_X1 - SET_TEXT_DX, (uint16_t) (y + 13U),
                              (row->key == SK_BACK) ? "确定" : "执行", &ui_text, GUI_COL_ACCENT, card_bg);
            }
            break;
        default:
            break;
    }

}

static void set_draw_body_impl(bool full_clear) {
    uint8_t i;

    if (full_clear) {
        Gui_Fill(0, SET_BODY_Y0, 319, SET_BODY_Y1, GUI_COL_BG);
    } else {
        /* 滚动帧：不清整块 body（整块刷底色会明显闪一下），
           只清左侧焦点条列 + 顶部/底部各 4px；各行自己负责自己的区域。 */
        Gui_Fill(0, SET_BODY_Y0, (uint16_t) (SET_ROW_X0 - 1U), SET_BODY_Y1, GUI_COL_BG);
        Gui_Fill(0, SET_BODY_Y0, 319, (uint16_t) (SET_BODY_Y0 + 3U), GUI_COL_BG);
        Gui_Fill(0, (uint16_t) (SET_BODY_Y1 - 3U), 319, SET_BODY_Y1, GUI_COL_BG);
    }
    for (i = 0; i < SET_ROW_NUM; i++) {
        if (set_row_visible(i)) {
            set_draw_row(i);
        }
    }
    set_focus_anim_stop();
    set_ctrl_anim_stop();
    s_bar_cur_y = set_focus_bar_top(s_focus);
    set_draw_focus_bar(s_bar_cur_y);
}

static void set_draw_body(void) {
    set_draw_body_impl(true);
}

static void set_draw_body_scroll(void) {
    set_draw_body_impl(false);
}

static void set_draw_popup_at(uint16_t progress) {
    const uint16_t x0 = 78, x1 = 242, y0 = 46, item_h = 24, pad = 10;
    uint16_t y = (uint16_t) (y0 + pad);
    uint8_t i;
    uint16_t panel_h = (uint16_t) (pad * 2U + item_h * 6U);
    uint16_t panel_bg;
    uint16_t border;
    uint16_t sel_bg;

    if (progress > 1000U) {
        progress = 1000U;
    }
    panel_bg = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_CARD, progress);
    border   = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_ACCENT, progress);
    sel_bg   = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_ACCENT_DARK, progress);

    Gui_RoundFill(x0, y0, x1, (uint16_t) (y0 + panel_h), 10, panel_bg);
    Gui_RoundFrame(x0, y0, x1, (uint16_t) (y0 + panel_h), 10, border, 2);

    for (i = 0; i < 6; i++) {
        uint16_t text_bg = panel_bg;
        uint16_t target_fg;
        uint16_t fg;

        if (i == s_popup_sel) {
            Gui_RoundFill((uint16_t) (x0 + 6U), y, (uint16_t) (x1 - 6U), (uint16_t) (y + item_h - 2U), 6,
                          sel_bg);
            text_bg = sel_bg;
        }
        target_fg = (i == s_popup_sel) ? GUI_COL_TEXT : GUI_COL_TEXT_SUB;
        fg = Gui_Anim_LerpColor565(text_bg, target_fg, progress);
        Gui_TextCenter((uint16_t) ((x0 + x1) / 2U), (uint16_t) (y + 4U), s_sleep_labels[i], &ui_text,
                       fg, text_bg);
        y = (uint16_t) (y + item_h);
    }
}

static void set_draw_popup(void) {
    s_popup_anim_active = false;
    s_popup_closing = false;
    s_popup_progress = 1000U;
    s_popup_from = 1000U;
    s_popup_to = 1000U;
    Gui_Anim_Stop(&s_popup_anim);
    set_draw_popup_at(1000U);
}

static void set_popup_anim_stop(void) {
    s_popup_anim_active = false;
    Gui_Anim_Stop(&s_popup_anim);
}

static void set_popup_anim_start(void) {
    s_popup_closing = false;
    s_popup_close_apply = false;
    s_popup_from = 0U;
    s_popup_to = 1000U;
    s_popup_progress = 0U;
    Gui_Anim_Start(&s_popup_anim, osKernelGetTickCount(),
                   SET_PANEL_ANIM_MS, SET_PANEL_ANIM_STEP_MS);
    s_popup_anim_active = true;
}

static void set_popup_close_start(bool apply) {
    s_popup_close_apply = apply;
    s_popup_closing = true;
    s_popup_from = s_popup_progress;
    s_popup_to = 0U;
    Gui_Anim_Start(&s_popup_anim, osKernelGetTickCount(),
                   SET_PANEL_ANIM_MS, SET_PANEL_ANIM_STEP_MS);
    s_popup_anim_active = true;
}

/*=============================== 提示条 ===============================*/
static void set_draw_toast_at(uint16_t progress) {
    const uint16_t x0 = 76, y0 = 194, x1 = 244, y1 = 222;
    uint16_t panel_bg;
    uint16_t border;
    uint16_t fg;

    if (!s_toast_on) {
        return;
    }
    if (progress > 1000U) {
        progress = 1000U;
    }
    panel_bg = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_CARD, progress);
    border   = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_ACCENT, progress);
    fg       = Gui_Anim_LerpColor565(panel_bg, s_toast_color, progress);
    Gui_RoundFill(x0, y0, x1, y1, 8, panel_bg);
    Gui_RoundFrame(x0, y0, x1, y1, 8, border, 1);
    Gui_TextCenter(160, (uint16_t) (y0 + 4U), s_toast_text, &ui_text, fg, panel_bg);
}

static void set_draw_toast(void) {
    if (!s_toast_on) {
        return;
    }
    set_draw_toast_at(s_toast_progress);
}

static void set_repaint(void) {
    set_popup_anim_stop();
    set_confirm_anim_stop();
    set_draw_body();
    set_draw_toast();
    if (s_popup) {
        set_draw_popup_at(1000U);
    } else if (s_confirm != 0U) {
        set_draw_confirm_at(1000U);
    }
}

/*=============================== 确认框 ===============================*/
static void set_draw_confirm_at(uint16_t progress) {
    const uint16_t x0 = 30, x1 = 289, y0 = 66, y1 = 174;
    const uint16_t btn_y0 = 132, btn_y1 = 162;
    uint16_t panel_bg;
    uint16_t border;
    uint16_t title_fg;
    uint16_t sub_fg;
    uint16_t cancel_bg;
    uint16_t ok_bg;
    uint16_t cancel_fg;
    uint16_t ok_fg;

    if (progress > 1000U) {
        progress = 1000U;
    }
    panel_bg = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_CARD, progress);
    border   = Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_ACCENT, progress);
    title_fg = Gui_Anim_LerpColor565(panel_bg, GUI_COL_TEXT, progress);
    sub_fg   = Gui_Anim_LerpColor565(panel_bg, GUI_COL_TEXT_SUB, progress);
    cancel_bg = Gui_Anim_LerpColor565(panel_bg,
                  (s_confirm_sel == 0U) ? GUI_COL_ACCENT : GUI_COL_ACCENT_DARK, progress);
    ok_bg = Gui_Anim_LerpColor565(panel_bg,
                  (s_confirm_sel == 1U) ? GUI_COL_ACCENT : GUI_COL_ACCENT_DARK, progress);
    cancel_fg = Gui_Anim_LerpColor565(cancel_bg, GUI_COL_TEXT, progress);
    ok_fg     = Gui_Anim_LerpColor565(ok_bg, GUI_COL_TEXT, progress);

    Gui_RoundFill(x0, y0, x1, y1, 10, panel_bg);
    Gui_RoundFrame(x0, y0, x1, y1, 10, border, 2);
    Gui_TextCenter(160, 82, (s_confirm == 1U) ? "恢复默认校准？" : "恢复全部参数？", &ui_text,
                   title_fg, panel_bg);
    Gui_TextCenter(160, 108, (s_confirm == 1U) ? "电源 / 示波器 / 万用表 / 信号源"
                                               : "含屏幕、蜂鸣器、风扇设置", &ui_text,
                   sub_fg, panel_bg);

    Gui_RoundFill(46, btn_y0, 148, btn_y1, 8, cancel_bg);
    Gui_TextCenter(97, (uint16_t) (btn_y0 + 6U), "取消", &ui_text, cancel_fg, cancel_bg);

    Gui_RoundFill(172, btn_y0, 274, btn_y1, 8, ok_bg);
    Gui_TextCenter(223, (uint16_t) (btn_y0 + 6U), "确定", &ui_text, ok_fg, ok_bg);
}

static void set_draw_confirm(void) {
    s_confirm_anim_active = false;
    s_confirm_closing = false;
    s_confirm_progress = 1000U;
    s_confirm_from = 1000U;
    s_confirm_to = 1000U;
    Gui_Anim_Stop(&s_confirm_anim);
    set_draw_confirm_at(1000U);
}

static void set_confirm_anim_stop(void) {
    s_confirm_anim_active = false;
    Gui_Anim_Stop(&s_confirm_anim);
}

static void set_confirm_anim_start(void) {
    s_confirm_closing = false;
    s_confirm_close_apply = false;
    s_confirm_from = 0U;
    s_confirm_to = 1000U;
    s_confirm_progress = 0U;
    Gui_Anim_Start(&s_confirm_anim, osKernelGetTickCount(),
                   SET_PANEL_ANIM_MS, SET_PANEL_ANIM_STEP_MS);
    s_confirm_anim_active = true;
}

static void set_confirm_close_start(bool apply) {
    s_confirm_close_apply = apply;
    s_confirm_closing = true;
    s_confirm_from = s_confirm_progress;
    s_confirm_to = 0U;
    Gui_Anim_Start(&s_confirm_anim, osKernelGetTickCount(),
                   SET_PANEL_ANIM_MS, SET_PANEL_ANIM_STEP_MS);
    s_confirm_anim_active = true;
}

/* 把参数里的硬件相关项重新作用一遍（恢复默认后调用） */
static void set_apply_hardware(void) {
    uint8_t brightness = (uint8_t) UserParam.Screen_Brightness;
    uint16_t volume = UserParam.Beezer_Volume;

    if ((brightness < 10U) || (brightness > 100U)) {
        brightness = 100U;
    }
    PWM_SetBrightness(brightness);
    LCD_WR_CMD((UserParam.Screen_ShowFlip == 0U) ? 0x21 : 0x20);
    LCD_SetOrientation((uint8_t) (UserParam.Screen_Rotate180 & 0x01U),
                       (uint8_t) (UserParam.Screen_FlipHorizontal & 0x01U));

    if ((volume < 1U) || (volume > 100U)) {
        volume = 100U;
    }
    __HAL_TIM_SET_COMPARE(&htim9, TIM_CHANNEL_1, (uint32_t) ((volume - 1U) / 2U));

    Sensor_ResetIdleTimer();
}

static void set_confirm_do_apply(void) {
    uint8_t type = s_confirm;
    HAL_StatusTypeDef status;

    s_confirm = 0;
    status = (type == 1U) ? UserParam_ResetCalibrationDefaults() : UserParam_ResetAllDefaults();
    if (status != HAL_OK) {
        set_toast_show("保存失败", GUI_RGB(248, 113, 113));
    } else {
        set_apply_hardware();
        s_dirty = false;
        set_toast_show("已恢复默认", GUI_COL_TEXT);
    }
}

static void set_confirm_key(GuiKey_t key) {
    switch (key) {
        case GUI_KEY_LEFT:
        case GUI_KEY_UP:
            s_confirm_sel = 0;
            set_draw_confirm();
            break;
        case GUI_KEY_RIGHT:
        case GUI_KEY_DOWN:
            s_confirm_sel = 1;
            set_draw_confirm();
            break;
        case GUI_KEY_ENTER:
            if (s_confirm_sel == 1U) {
                set_confirm_close_start(true);
            } else {
                set_confirm_close_start(false);
            }
            break;
        case GUI_KEY_BACK:
        default:
            set_confirm_close_start(false);
            break;
    }
}

/*=============================== 保存去抖 ===============================*/
static void set_toast_show(const char *text, uint16_t color) {
    uint32_t now = osKernelGetTickCount();
    bool was_on = s_toast_on;

    s_toast_text = text;
    s_toast_color = color;
    s_toast_on = true;
    s_toast_until = now + SET_TOAST_MS;
    s_toast_closing = false;
    if (was_on) {
        /* 旧提示还在（或正在淡出）：直接以终态换文字，不重新闪一次 */
        s_toast_progress = 1000U;
        s_toast_from = 1000U;
        s_toast_to = 1000U;
        s_toast_anim_active = false;
        Gui_Anim_Stop(&s_toast_anim);
    } else {
        s_toast_progress = 0U;
        s_toast_from = 0U;
        s_toast_to = 1000U;
        Gui_Anim_Start(&s_toast_anim, now, SET_TOAST_ANIM_MS, SET_TOAST_ANIM_STEP_MS);
        s_toast_anim_active = true;
    }
}

/* 提示条淡入/淡出：每帧只重画提示条区域；淡出结束才整屏恢复底层 */
static void set_toast_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;

    if (!s_toast_anim_active ||
        !Gui_Anim_Poll(&s_toast_anim, now_ms, &progress, &finished)) {
        return;
    }
    s_toast_progress = Gui_Anim_LerpU16(s_toast_from, s_toast_to, progress);
    if (finished) {
        s_toast_progress = s_toast_to;
    }
    if (s_toast_on) {
        set_draw_toast_at(s_toast_progress);
        if (s_popup && !s_popup_anim_active) {
            set_draw_popup_at(1000U);
        } else if (s_confirm != 0U && !s_confirm_anim_active) {
            set_draw_confirm_at(1000U);
        }
    }
    if (finished) {
        s_toast_anim_active = false;
        if (s_toast_closing) {
            s_toast_closing = false;
            s_toast_on = false;
            s_toast_progress = 0U;
            set_repaint();
        }
    }
}

static void set_mark_dirty(void) {
    s_dirty = true;
    s_save_due = osKernelGetTickCount() + SET_SAVE_DELAY_MS;
}

static void set_save_pending(void) {
    HAL_StatusTypeDef status;

    if (!s_dirty) {
        return;
    }
    status = UserParam_SaveAllValues();
    if (status == HAL_OK) {
        s_dirty = false;
        set_toast_show("已保存", GUI_COL_TEXT);
    } else {                                    // 落盘失败：红字提示，过几秒再试
        s_save_due = osKernelGetTickCount() + SET_SAVE_RETRY_MS;
        set_toast_show("保存失败", GUI_RGB(248, 113, 113));
    }
    set_repaint();
}

static void set_draw_all(void) {
    set_popup_anim_stop();
    set_confirm_anim_stop();
    Gui_Fill(0, 0, 319, SET_HEAD_H - 1U, GUI_COL_BG);
    Gui_TextCenter(160, 8, "系 统 设 置", &ui_text, GUI_COL_TITLE, GUI_COL_BG);
    Gui_Line(0, SET_HEAD_H - 1U, 319, SET_HEAD_H - 1U, GUI_COL_CARD);
    set_draw_body();
    set_draw_toast();
    if (s_popup) {
        set_draw_popup_at(1000U);
    } else if (s_confirm != 0U) {
        set_draw_confirm_at(1000U);
    }
}

/*=============================== 滚动 ===============================*/
/* 把偏移对齐到行首；末尾不足一页时直接停到最大偏移，保证最后一行完整可见 */
static uint16_t set_align_offset(uint16_t desired) {
    uint16_t view_h = (uint16_t) (SET_BODY_Y1 - SET_BODY_Y0 + 1U);
    uint16_t content = set_content_height();
    uint8_t i;

    if (content <= view_h) {
        return 0;
    }
    if (desired > (uint16_t) (content - view_h)) {
        desired = (uint16_t) (content - view_h);
    }
    for (i = 0; i < SET_ROW_NUM; i++) {                     // 不小于 desired 的最小行首
        uint16_t aligned = set_row_top(i);

        if (aligned >= desired) {
            if ((uint32_t) aligned + view_h <= (uint32_t) content) {
                return aligned;
            }
            break;                                          // 该行首放不下整屏，退回最大偏移
        }
    }
    return desired;
}

/* 让焦点行完整可见，返回偏移是否变化 */
static bool set_ensure_visible(uint8_t index) {
    uint16_t top = set_row_top(index);
    uint16_t bottom = (uint16_t) (top + set_row_height(index));
    uint16_t view_h = (uint16_t) (SET_BODY_Y1 - SET_BODY_Y0 + 1U);
    uint16_t old = s_offset;
    uint16_t desired = s_offset;

    if (top < (uint16_t) (s_offset + 4U)) {
        desired = (top > 4U) ? (uint16_t) (top - 4U) : 0U;
    } else if ((uint16_t) (bottom + 4U) > (uint16_t) (s_offset + view_h)) {
        desired = (uint16_t) (bottom + 4U - view_h);
    }
    s_offset = set_align_offset(desired);
    return old != s_offset;
}

/*=============================== 滚动动画 ===============================*/
static void set_scroll_finish(void) {
    if (!s_scroll_anim_active) {
        return;
    }
    s_offset = s_scroll_to;
    s_scroll_anim_active = false;
    Gui_Anim_Stop(&s_scroll_anim);
    set_repaint();                      // 落到终态并重画整块 body（含 toast/覆盖层）
}

static void set_scroll_begin(uint16_t from_offset, uint16_t to_offset) {
    s_scroll_from = from_offset;
    s_scroll_to = to_offset;
    Gui_Anim_Start(&s_scroll_anim, osKernelGetTickCount(),
                   SET_SCROLL_ANIM_MS, SET_SCROLL_ANIM_STEP_MS);
    s_scroll_anim_active = true;
}

static void set_scroll_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;
    uint16_t offset;

    if (!s_scroll_anim_active ||
        !Gui_Anim_Poll(&s_scroll_anim, now_ms, &progress, &finished)) {
        return;
    }
    if (finished) {
        s_offset = s_scroll_to;
        s_scroll_anim_active = false;
        set_repaint();
        return;
    }
    offset = Gui_Anim_LerpU16(s_scroll_from, s_scroll_to, progress);
    if (offset != s_offset) {
        s_offset = offset;
        set_draw_body_scroll();
        set_draw_toast();
        if (s_popup && !s_popup_anim_active) {
            set_draw_popup_at(1000U);
        } else if (s_confirm != 0U && !s_confirm_anim_active) {
            set_draw_confirm_at(1000U);
        }
    }
}

/*=============================== 交互 ===============================*/
static uint8_t set_next_focus(uint8_t from, int8_t dir) {
    int16_t index = (int16_t) from;

    do {
        index = (int16_t) (index + dir);
        if (index < 0) {
            index = (int16_t) (SET_ROW_NUM - 1U);
        } else if (index >= (int16_t) SET_ROW_NUM) {
            index = 0;
        }
    } while (s_rows[index].kind == ROW_TITLE);

    return (uint8_t) index;
}

static void set_focus_move(int8_t dir) {
    uint8_t old = s_focus;
    uint16_t from_y;
    uint16_t to_y;
    uint16_t old_offset;

    if (s_edit) {
        return;
    }
    set_ctrl_anim_finish();             // 上一个控件动画未完成时先落到终态
    if (s_scroll_anim_active) {
        set_scroll_finish();
    }
    old_offset = s_offset;
    s_focus = set_next_focus(s_focus, dir);
    if (set_ensure_visible(s_focus)) {
        uint16_t target_offset = s_offset;

        s_offset = old_offset;          // 从当前可见位置开始平滑滚动
        set_scroll_begin(old_offset, target_offset);
    } else if (s_toast_on) {
        set_repaint();
    } else {
        from_y = s_focus_anim_active ? s_bar_cur_y : set_focus_bar_top(old);
        to_y = set_focus_bar_top(s_focus);
        if (from_y != to_y) {
            set_focus_bar_animate(from_y, to_y);
        }
    }
}

static void set_step(int8_t dir) {
    int16_t old_value = set_get(s_focus);
    int16_t value;

    if (s_rows[s_focus].kind != ROW_SLIDER && s_rows[s_focus].kind != ROW_SWITCH) {
        return;
    }
    value = old_value;
    value = (int16_t) (value + dir);
    if (value < s_rows[s_focus].min) {
        value = s_rows[s_focus].min;
    }
    if (value > s_rows[s_focus].max) {
        value = s_rows[s_focus].max;
    }
    if (value == old_value) {
        return;
    }
    set_apply(s_focus, value);
    if (s_toast_on) {
        set_repaint();
    } else if (s_rows[s_focus].kind == ROW_SLIDER) {
        set_draw_slider_value_text(s_focus);
        set_ctrl_anim_begin(s_focus, SET_CTRL_SLIDER,
                            set_slider_permille(s_focus, old_value),
                            set_slider_permille(s_focus, value));
    } else {
        set_ctrl_anim_begin(s_focus, SET_CTRL_SWITCH,
                            (old_value != 0) ? 1000U : 0U,
                            (value != 0) ? 1000U : 0U);
    }
}

static void set_enter(void) {
    switch (s_rows[s_focus].kind) {
        case ROW_SLIDER:
            set_ctrl_anim_stop();
            s_edit = true;
            set_draw_row(s_focus);
            break;
        case ROW_SWITCH: {
            int16_t old_value = set_get(s_focus);
            int16_t target = (old_value != 0) ? 0 : 1;

            set_apply(s_focus, target);
            if (s_rows[s_focus].key == SK_ROTATE ||
                s_rows[s_focus].key == SK_FLIP_HORIZONTAL) {
                break;                  // set_apply 内部已 Gui_Redraw 整屏重绘
            }
            if (s_toast_on) {
                set_repaint();
            } else {
                set_ctrl_anim_begin(s_focus, SET_CTRL_SWITCH,
                                    (old_value != 0) ? 1000U : 0U,
                                    (target != 0) ? 1000U : 0U);
            }
            break;
        }
        case ROW_CHOICE:
            s_popup = true;
            s_popup_sel = (uint8_t) set_get(s_focus);
            set_popup_anim_start();
            break;
        case ROW_BUTTON:
            if (s_rows[s_focus].key == SK_BACK) {
                Gui_Back();
            } else {
                s_confirm = (s_rows[s_focus].key == SK_RST_CAL) ? 1U : 2U;
                s_confirm_sel = 1;          // 默认停在"确定"上，转一格就能取消
                set_confirm_anim_start();
            }
            break;
        default:
            break;
    }
}

static void set_popup_key(GuiKey_t key) {
    switch (key) {
        case GUI_KEY_UP:
        case GUI_KEY_LEFT:
            s_popup_sel = (uint8_t) ((s_popup_sel + 5U) % 6U);
            set_draw_popup();
            break;
        case GUI_KEY_DOWN:
        case GUI_KEY_RIGHT:
            s_popup_sel = (uint8_t) ((s_popup_sel + 1U) % 6U);
            set_draw_popup();
            break;
        case GUI_KEY_ENTER:
            set_popup_close_start(true);
            break;
        case GUI_KEY_BACK:
        default:
            set_popup_close_start(false);
            break;
    }
}

static void set_on_key(GuiKey_t key) {
    if (s_popup_closing || s_confirm_closing) {
        return;                         /* 退场动画期间忽略按键，避免重入 */
    }
    if (s_scroll_anim_active) {
        set_scroll_finish();            /* 新输入打断滚动：先落到终态再处理 */
    }
    if (s_confirm != 0U) {
        set_confirm_key(key);
        return;
    }

    if (s_popup) {
        set_popup_key(key);
        return;
    }

    if (s_edit) {
        switch (key) {
            case GUI_KEY_LEFT:
            case GUI_KEY_UP:
                set_step(-1);
                break;
            case GUI_KEY_RIGHT:
            case GUI_KEY_DOWN:
                set_step(1);
                break;
            case GUI_KEY_ENTER:
            case GUI_KEY_BACK:
                set_ctrl_anim_stop();
                s_edit = false;
                set_draw_row(s_focus);
                break;
            default:
                break;
        }
        return;
    }

    switch (key) {
        case GUI_KEY_UP:
        case GUI_KEY_LEFT:
            set_focus_move(-1);
            break;
        case GUI_KEY_DOWN:
        case GUI_KEY_RIGHT:
            set_focus_move(1);
            break;
        case GUI_KEY_ENTER:
            set_enter();
            break;
        case GUI_KEY_BACK:
            Gui_Back();
            break;
        default:
            break;
    }
}

static void set_on_enter(void) {
    s_focus = 1;
    s_edit = false;
    s_offset = 0;
    s_popup = false;
    s_confirm = 0;
    s_popup_closing = false;
    s_popup_close_apply = false;
    s_confirm_closing = false;
    s_confirm_close_apply = false;
    s_popup_progress = 1000U;
    s_confirm_progress = 1000U;
    s_dirty = false;
    s_toast_on = false;
    s_toast_closing = false;
    s_toast_anim_active = false;
    s_toast_progress = 1000U;
    Gui_Anim_Stop(&s_toast_anim);
    s_scroll_anim_active = false;
    Gui_Anim_Stop(&s_scroll_anim);
    set_ensure_visible(s_focus);
    set_draw_all();
}

static void set_on_exit(void) {
    s_popup = false;
    s_confirm = 0;
    s_popup_closing = false;
    s_confirm_closing = false;
    s_edit = false;
    s_toast_on = false;
    s_toast_closing = false;
    s_toast_anim_active = false;
    Gui_Anim_Stop(&s_toast_anim);
    s_scroll_anim_active = false;
    Gui_Anim_Stop(&s_scroll_anim);
    set_focus_anim_stop();
    set_ctrl_anim_stop();
    set_popup_anim_stop();
    set_confirm_anim_stop();
    if (s_dirty) {
        (void) UserParam_SaveAllValues();       // 离开时把没落盘的改动立刻写掉
        s_dirty = false;
    }
}

/* 周期回调：保存去抖到期就落盘，提示条到期就擦掉 */
static void set_on_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool     finished = false;

    /* 面板退场动画期间只推进退场，忽略保存/提示条/焦点等其它刷新 */
    if (s_popup_closing) {
        if (Gui_Anim_Poll(&s_popup_anim, now_ms, &progress, &finished)) {
            uint16_t p = Gui_Anim_LerpU16(s_popup_from, s_popup_to, progress);

            if (finished) p = s_popup_to;
            s_popup_progress = p;
            set_draw_popup_at(p);
            if (finished) {
                bool apply = s_popup_close_apply;

                s_popup_anim_active = false;
                s_popup_closing = false;
                s_popup_close_apply = false;
                s_popup_progress = 0U;
                s_popup = false;
                if (apply) {
                    set_apply(s_focus, (int16_t) s_popup_sel);
                }
                set_draw_all();
            }
        }
        return;
    }
    if (s_confirm_closing) {
        if (Gui_Anim_Poll(&s_confirm_anim, now_ms, &progress, &finished)) {
            uint16_t p = Gui_Anim_LerpU16(s_confirm_from, s_confirm_to, progress);

            if (finished) p = s_confirm_to;
            s_confirm_progress = p;
            set_draw_confirm_at(p);
            if (finished) {
                bool apply = s_confirm_close_apply;

                s_confirm_anim_active = false;
                s_confirm_closing = false;
                s_confirm_close_apply = false;
                s_confirm_progress = 0U;
                if (apply) {
                    set_confirm_do_apply();
                    set_draw_all();
                } else {
                    s_confirm = 0;
                    set_repaint();
                }
            }
        }
        return;
    }

    if (s_dirty && ((int32_t) (now_ms - s_save_due) >= 0)) {
        set_save_pending();
    }
    if (s_toast_on && !s_toast_closing &&
        ((int32_t) (now_ms - s_toast_until) >= 0)) {
        s_toast_closing = true;
        s_toast_from = s_toast_progress;
        s_toast_to = 0U;
        Gui_Anim_Start(&s_toast_anim, now_ms,
                       SET_TOAST_ANIM_MS, SET_TOAST_ANIM_STEP_MS);
        s_toast_anim_active = true;
    }
    if (s_focus_anim_active &&
        Gui_Anim_Poll(&s_focus_anim, now_ms, &progress, &finished)) {
        uint16_t y = Gui_Anim_LerpU16(s_bar_from_y, s_bar_to_y, progress);

        set_clear_focus_bar(s_bar_cur_y);
        set_draw_focus_bar(y);
        s_bar_cur_y = y;
        if (finished) {
            s_focus_anim_active = false;
        }
    }
    set_ctrl_anim_tick(now_ms);
    set_scroll_anim_tick(now_ms);
    set_toast_anim_tick(now_ms);
    if (s_popup_anim_active &&
        Gui_Anim_Poll(&s_popup_anim, now_ms, &progress, &finished)) {
        uint16_t p = Gui_Anim_LerpU16(s_popup_from, s_popup_to, progress);

        if (finished) p = s_popup_to;
        s_popup_progress = p;
        set_draw_popup_at(p);
        if (finished) {
            s_popup_anim_active = false;
        }
    }
    if (s_confirm_anim_active &&
        Gui_Anim_Poll(&s_confirm_anim, now_ms, &progress, &finished)) {
        uint16_t p = Gui_Anim_LerpU16(s_confirm_from, s_confirm_to, progress);

        if (finished) p = s_confirm_to;
        s_confirm_progress = p;
        set_draw_confirm_at(p);
        if (finished) {
            s_confirm_anim_active = false;
        }
    }
}

const GuiScreen gui_screen_settings = {
    .on_enter = set_on_enter,
    .on_exit  = set_on_exit,
    .on_key   = set_on_key,
    .on_tick  = set_on_tick,
    .on_draw  = set_draw_all
};
