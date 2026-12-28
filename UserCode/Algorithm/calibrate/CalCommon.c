#include "CalCommon.h"

#include "lcd_draw_api.h"       // lcd_draw_* + font.h(yahei16x16) + cmsis_os2.h
#include "UserDefineManage.h"   // UserParam_SaveAllValues
#include "cmsis_os2.h"
#include "gui_anim.h"

#define CAL_BUSY_SPINNER_CX        302U
#define CAL_BUSY_SPINNER_CY        16U
#define CAL_BUSY_SPINNER_MS        80U
#define CAL_BUSY_PROGRESS_X0       25U
#define CAL_BUSY_PROGRESS_X1       295U
#define CAL_BUSY_PROGRESS_Y0       184U
#define CAL_BUSY_PROGRESS_Y1       185U
#define CAL_BUSY_PROGRESS_BG       0x18c6U
#define CAL_BUSY_PROGRESS_FG       0xdf3cU
#define CAL_BUSY_PROMPT_BG         0x29a7U
#define CAL_BUSY_TOP_BG            0x1908U
#define CAL_BUSY_SPINNER_DIM       0x3186U
#define CAL_BUSY_SPINNER_ON        0xef7dU

static bool     s_cal_busy_on = false;
static uint32_t s_cal_busy_last_spin = 0U;
static uint8_t  s_cal_busy_phase = 0U;
static uint16_t s_cal_busy_total = 0U;
static uint16_t s_cal_busy_from = 0U;
static uint16_t s_cal_busy_to = 0U;
static uint16_t s_cal_busy_shown = 0U;
static GuiAnim_t s_cal_busy_progress_anim;

static void cal_busy_draw_spinner(void) {
    static const int8_t spike_x[8] = {0, 5, 7, 5, 0, -5, -7, -5};
    static const int8_t spike_y[8] = {-7, -5, 0, 5, 7, 5, 0, -5};
    for (uint8_t i = 0U; i < 8U; i++) {
        uint16_t x = (uint16_t) ((int16_t) CAL_BUSY_SPINNER_CX + spike_x[i]);
        uint16_t y = (uint16_t) ((int16_t) CAL_BUSY_SPINNER_CY + spike_y[i]);
        uint16_t color = (i == s_cal_busy_phase) ? CAL_BUSY_SPINNER_ON : CAL_BUSY_SPINNER_DIM;
        lcd_draw_rect((uint16_t) (x - 1U), (uint16_t) (y - 1U),
                      (uint16_t) (x + 1U), (uint16_t) (y + 1U), color, 1);
    }
}

static void cal_busy_draw_progress(void) {
    if (s_cal_busy_total == 0U) {
        return;
    }
    lcd_draw_rect(CAL_BUSY_PROGRESS_X0, CAL_BUSY_PROGRESS_Y0,
                  CAL_BUSY_PROGRESS_X1, CAL_BUSY_PROGRESS_Y1, CAL_BUSY_PROGRESS_BG, 1);
    uint16_t width = (uint16_t) ((uint32_t) (CAL_BUSY_PROGRESS_X1 - CAL_BUSY_PROGRESS_X0) *
                                 s_cal_busy_shown / 1000U);
    if (width > 0U) {
        lcd_draw_rect(CAL_BUSY_PROGRESS_X0, CAL_BUSY_PROGRESS_Y0,
                      (uint16_t) (CAL_BUSY_PROGRESS_X0 + width), CAL_BUSY_PROGRESS_Y1,
                      CAL_BUSY_PROGRESS_FG, 1);
    }
}

void Cal_BusyStart(uint16_t total_steps) {
    s_cal_busy_on = true;
    s_cal_busy_total = total_steps;
    s_cal_busy_from = 0U;
    s_cal_busy_to = 0U;
    s_cal_busy_shown = 0U;
    s_cal_busy_phase = 0U;
    s_cal_busy_last_spin = osKernelGetTickCount() - CAL_BUSY_SPINNER_MS;
    Gui_Anim_Stop(&s_cal_busy_progress_anim);
    cal_busy_draw_spinner();
    cal_busy_draw_progress();
}

void Cal_BusyProgress(uint16_t step, uint16_t total_steps) {
    if (!s_cal_busy_on || total_steps == 0U) {
        return;
    }
    if (step > total_steps) {
        step = total_steps;
    }
    s_cal_busy_total = total_steps;
    s_cal_busy_from = s_cal_busy_shown;
    s_cal_busy_to = (uint16_t) ((uint32_t) step * 1000U / total_steps);
    Gui_Anim_Stop(&s_cal_busy_progress_anim);
    Gui_Anim_Start(&s_cal_busy_progress_anim, osKernelGetTickCount(), 180U, 20U);
    cal_busy_draw_progress();
}

void Cal_BusyTick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;
    if (!s_cal_busy_on) {
        return;
    }
    if (Gui_Anim_Poll(&s_cal_busy_progress_anim, now_ms, &progress, &finished)) {
        s_cal_busy_shown = Gui_Anim_LerpU16(s_cal_busy_from, s_cal_busy_to, progress);
    }
    cal_busy_draw_progress();
    if ((uint32_t) (now_ms - s_cal_busy_last_spin) >= CAL_BUSY_SPINNER_MS) {
        s_cal_busy_last_spin = now_ms;
        s_cal_busy_phase = (uint8_t) ((s_cal_busy_phase + 1U) & 7U);
        cal_busy_draw_spinner();
    }
}

void Cal_BusyDelay(uint32_t ms) {
    uint32_t start = osKernelGetTickCount();
    while ((uint32_t) (osKernelGetTickCount() - start) < ms) {
        Cal_BusyTick(osKernelGetTickCount());
        osDelay(10U);
    }
    Cal_BusyTick(osKernelGetTickCount());
}

void Cal_BusyStop(void) {
    Gui_Anim_Stop(&s_cal_busy_progress_anim);
    s_cal_busy_on = false;
    s_cal_busy_total = 0U;
    s_cal_busy_shown = 0U;
    lcd_draw_rect((uint16_t) (CAL_BUSY_SPINNER_CX - 8U), (uint16_t) (CAL_BUSY_SPINNER_CY - 8U),
                  (uint16_t) (CAL_BUSY_SPINNER_CX + 8U), (uint16_t) (CAL_BUSY_SPINNER_CY + 8U),
                  CAL_BUSY_TOP_BG, 1);
    lcd_draw_rect((uint16_t) (CAL_BUSY_PROGRESS_X0 - 1U), (uint16_t) (CAL_BUSY_PROGRESS_Y0 - 1U),
                  (uint16_t) (CAL_BUSY_PROGRESS_X1 + 1U), (uint16_t) (CAL_BUSY_PROGRESS_Y1 + 1U),
                  CAL_BUSY_PROMPT_BG, 1);
}

#define CAL_PROGRESS_ANIM_MS       150U
#define CAL_PROGRESS_ANIM_STEP_MS  20U
#define CAL_PROGRESS_HIGHLIGHT     0xef7dU
#define CAL_PROGRESS_ACTIVE_BG     0x048aU
static const uint16_t s_cal_progress_x[3][2] = {
    {18U, 108U}, {115U, 205U}, {212U, 302U}
};
static GuiAnim_t s_cal_progress_anim;
static bool s_cal_progress_on = false;
static uint8_t s_cal_progress_chip = 0U;

static void cal_progress_draw(uint8_t chip, uint16_t color) {
    if (chip > 2U) {
        return;
    }
    lcd_draw_round_rect(s_cal_progress_x[chip][0], 47U, s_cal_progress_x[chip][1], 73U, 8U, color, 0);
}

void Cal_ProgressPulse(uint8_t chip_index) {
    if (chip_index > 2U) {
        return;
    }
    Gui_Anim_Stop(&s_cal_progress_anim);
    s_cal_progress_chip = chip_index;
    s_cal_progress_on = true;
    Gui_Anim_Start(&s_cal_progress_anim, osKernelGetTickCount(),
                   CAL_PROGRESS_ANIM_MS, CAL_PROGRESS_ANIM_STEP_MS);
    cal_progress_draw(chip_index, CAL_PROGRESS_HIGHLIGHT);
}

void Cal_ProgressTick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool finished = false;
    if (!s_cal_progress_on ||
        !Gui_Anim_Poll(&s_cal_progress_anim, now_ms, &progress, &finished)) {
        return;
    }
    cal_progress_draw(s_cal_progress_chip,
                      Gui_Anim_LerpColor565(CAL_PROGRESS_HIGHLIGHT, CAL_PROGRESS_ACTIVE_BG, progress));
    if (finished) {
        s_cal_progress_on = false;
    }
}

void Cal_ProgressStop(void) {
    Gui_Anim_Stop(&s_cal_progress_anim);
    s_cal_progress_on = false;
}

void Cal_ShowMessage(const char *text, uint16_t ft_color) {
    lcd_draw_round_rect(15, 158, 305, 188, 8, 0x29a7, 1);
    lcd_draw_round_rect(15, 158, 305, 188, 8, 0x632C, 0);
    lcd_draw_string(25, 165, text, &yahei16x16, ft_color, 0x29a7, 1);
}

bool Cal_SaveParamsChecked(void) {
    Cal_BusyStart(0U);
    if (UserParam_SaveAllValues() == HAL_OK) {
        Cal_BusyStop();
        return true;
    }

    Cal_ShowMessage("参数保存失败！", 0xF800);
    StartBeezer(0);
    Cal_BusyDelay(1500U);
    Cal_BusyStop();
    return false;
}
