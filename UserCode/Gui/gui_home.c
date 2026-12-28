/**
  ******************************************************************************
  * @file           : gui_home.c
  * @brief          : 主界面（APP 选择）：2 行 4 列图标网格 + 焦点框
  * @date           : 2026/11/13
  ******************************************************************************
  * 布局沿用原 LVGL 界面：标题栏 y=0..35，图标 56x56，卡片 60x82，
  * 第 1 行 y=50、第 2 行 y=143，列起点 10/86/162/238。
  ******************************************************************************
  */

#include "gui.h"
#include "gui_anim.h"
#include "cmsis_os2.h"
#include "os_handles.h"
#include "UserTask.h"
#include "SwitchManager.h"

#define HOME_COL_X0      10U
#define HOME_ROW_Y0      50U
#define HOME_COL_STEP    76U
#define HOME_ROW_STEP    93U
#define HOME_TILE_W      60U
#define HOME_TILE_H      82U
#define HOME_ICON_IN_X   2U
#define HOME_ICON_IN_Y   2U
#define HOME_LABEL_DY    64U
#define HOME_TILE_NUM    8U

/* 焦点框淡出/淡入：每步只改边框颜色，不重画图标与标签文字 */
#define HOME_FOCUS_ANIM_MS       200U
#define HOME_FOCUS_ANIM_STEP_MS  25U

typedef enum {
    HOME_ACTION_APP = 0,        // 切换 APP
    HOME_ACTION_SETTINGS,       // 设置页
    HOME_ACTION_ABOUT           // 关于页
} HomeAction_t;

typedef struct {
    const ImageInfo *icon;
    const char *label;
    HomeAction_t action;
    AppListType app;            // action == HOME_ACTION_APP 时有效
} HomeTile_t;

static const HomeTile_t s_tiles[HOME_TILE_NUM] = {
    { &img_dy_56x56,       "电源",   HOME_ACTION_APP,      APP_POWER },
    { &img_sbq_56x56,      "示波器", HOME_ACTION_APP,      APP_DSO   },
    { &img_bxfsq_56x56,    "信号源", HOME_ACTION_APP,      APP_AWG   },
    { &img_wyb_56x56,      "万用表", HOME_ACTION_APP,      APP_DMM   },
    { &img_pd_56x56,       "PD",     HOME_ACTION_APP,      APP_PD    },   // USB PD 协议检测 / 诱骗
    { &img_jiaozhun_56x56, "校准",   HOME_ACTION_APP,      APP_CAL   },
    { &img_sz_56x56,       "设置",   HOME_ACTION_SETTINGS, APP_NONE  },
    { &img_xinxi_56x56,    "关于",   HOME_ACTION_ABOUT,    APP_NONE  }
};

static uint8_t s_cursor = 0;

/* 焦点框过渡状态：from 淡出、to 淡入；动画中途再移动时以当前光标为起点重新开始 */
static GuiAnim_t s_focus_anim;
static bool      s_focus_anim_active = false;
static uint8_t   s_focus_anim_from = 0;
static uint8_t   s_focus_anim_to = 0;

static uint16_t home_tile_x(uint8_t index) {
    return (uint16_t) (HOME_COL_X0 + (index % 4U) * HOME_COL_STEP);
}

static uint16_t home_tile_y(uint8_t index) {
    return (uint16_t) (HOME_ROW_Y0 + (index / 4U) * HOME_ROW_STEP);
}

static void home_draw_focus_ring(uint8_t index, uint16_t color) {
    uint16_t x = home_tile_x(index);
    uint16_t y = home_tile_y(index);

    Gui_RoundFrame((uint16_t) (x - 2U), (uint16_t) (y - 2U),
                   (uint16_t) (x + HOME_TILE_W + 1U), (uint16_t) (y + HOME_TILE_H + 1U),
                   10, color, 2);
}

/* 只重画标签区域（焦点切换时避免整块卡片重新取图标图片） */
static void home_draw_label(uint8_t index, bool focused) {
    const HomeTile_t *tile = &s_tiles[index];
    uint16_t x = home_tile_x(index);
    uint16_t y = home_tile_y(index);

    Gui_Fill(x, (uint16_t) (y + HOME_LABEL_DY - 2U),
             (uint16_t) (x + HOME_TILE_W - 1U), (uint16_t) (y + HOME_TILE_H - 1U),
             GUI_COL_BG);
    Gui_TextCenter((uint16_t) (x + HOME_TILE_W / 2U), (uint16_t) (y + HOME_LABEL_DY),
                   tile->label, &ui_text,
                   focused ? GUI_COL_ACCENT : GUI_COL_TEXT_SUB, GUI_COL_BG);
}

/* 画一个卡片：先擦掉整块（含焦点框），再画图标与文字 */
static void home_draw_tile(uint8_t index, bool focused) {
    const HomeTile_t *tile = &s_tiles[index];
    uint16_t x = home_tile_x(index);
    uint16_t y = home_tile_y(index);

    Gui_Fill((uint16_t) (x - 3U), (uint16_t) (y - 3U),
             (uint16_t) (x + HOME_TILE_W + 2U), (uint16_t) (y + HOME_TILE_H + 2U), GUI_COL_BG);

    (void) lcd_draw_image((uint16_t) (x + HOME_ICON_IN_X), (uint16_t) (y + HOME_ICON_IN_Y), tile->icon);
    home_draw_label(index, focused);

    if (focused) {
        home_draw_focus_ring(index, GUI_COL_ACCENT);
    }
}

static void home_draw(void) {
    uint8_t i;

    s_focus_anim_active = false;
    Gui_Anim_Stop(&s_focus_anim);
    Gui_Clear(GUI_COL_BG);
    Gui_TextCenter(160, 5, "XM Power Kit", &ui_title, GUI_COL_TITLE, GUI_COL_BG);
    Gui_Line(0, 34, 319, 34, GUI_COL_CARD);

    /* 降级运行（P0-07）：右上角黄色 "!"；I2C 器件缺失可在诊断页「传感器 n/3」看到，参数降级看「参数」行的 !N */
    if (Init_WarnFlags != 0U) {
        Gui_Text(298, 4, "!", &ui_title, GUI_COL_WARN, GUI_COL_BG);
    }

    for (i = 0; i < HOME_TILE_NUM; i++) {
        home_draw_tile(i, i == s_cursor);
    }
}

static void home_activate(void) {
    const HomeTile_t *tile = &s_tiles[s_cursor];

    switch (tile->action) {
        case HOME_ACTION_SETTINGS:
            Gui_Navigate(&gui_screen_settings);
            break;
        case HOME_ACTION_ABOUT:
            Gui_Navigate(&gui_screen_about);
            break;
        case HOME_ACTION_APP:
        default:
            if (tile->app != APP_NONE) {
                AppListType app = tile->app;
                (void) osMessageQueuePut(AppSwitchQueueHandle, &app, 0, 10);
            }
            break;
    }
}

static void home_focus_anim_cancel(void) {
    if (!s_focus_anim_active) {
        return;
    }
    /* 边框只占卡片外圈的背景区，用背景色重画即可擦掉，不会破坏图标/文字 */
    home_draw_focus_ring(s_focus_anim_from, GUI_COL_BG);
    home_draw_focus_ring(s_focus_anim_to, GUI_COL_BG);
    Gui_Anim_Stop(&s_focus_anim);
    s_focus_anim_active = false;
}

static void home_focus_anim_start(uint8_t from, uint8_t to) {
    s_focus_anim_from = from;
    s_focus_anim_to = to;
    Gui_Anim_Start(&s_focus_anim, osKernelGetTickCount(),
                   HOME_FOCUS_ANIM_MS, HOME_FOCUS_ANIM_STEP_MS);
    s_focus_anim_active = true;
}

static void home_move(int8_t delta) {
    uint8_t old = s_cursor;
    int16_t next = (int16_t) s_cursor + delta;

    while (next < 0) {
        next = (int16_t) (next + HOME_TILE_NUM);
    }
    next = (int16_t) (next % HOME_TILE_NUM);
    if ((uint8_t) next == old) {
        return;
    }
    home_focus_anim_cancel();
    s_cursor = (uint8_t) next;
    /* 标签颜色立即切换；焦点框从旧位置淡出、新位置淡入 */
    home_draw_label(old, false);
    home_draw_label(s_cursor, true);
    home_draw_focus_ring(old, GUI_COL_ACCENT);
    home_focus_anim_start(old, s_cursor);
}

static void home_on_key(GuiKey_t key) {
    switch (key) {
        case GUI_KEY_UP:
        case GUI_KEY_LEFT:
            home_move(-1);
            break;
        case GUI_KEY_DOWN:
        case GUI_KEY_RIGHT:
            home_move(1);
            break;
        case GUI_KEY_ENTER:
            home_activate();
            break;
        case GUI_KEY_BACK:
        default:
            break;
    }
}

static void home_on_enter(void) {
    if (s_cursor >= HOME_TILE_NUM) {        // 从设置/关于返回时保留原来的焦点位置
        s_cursor = 0;
    }
    home_draw();
}

static void home_on_exit(void) {
    s_focus_anim_active = false;
    Gui_Anim_Stop(&s_focus_anim);
}

static void home_on_tick(uint32_t now_ms) {
    uint16_t progress = 0U;
    bool     finished = false;

    if (!s_focus_anim_active) {
        return;
    }
    if (!Gui_Anim_Poll(&s_focus_anim, now_ms, &progress, &finished)) {
        return;
    }
    home_draw_focus_ring(s_focus_anim_from,
                         Gui_Anim_LerpColor565(GUI_COL_ACCENT, GUI_COL_BG, progress));
    home_draw_focus_ring(s_focus_anim_to,
                         Gui_Anim_LerpColor565(GUI_COL_BG, GUI_COL_ACCENT, progress));
    if (finished) {
        s_focus_anim_active = false;
    }
}

const GuiScreen gui_screen_home = {
    .on_enter = home_on_enter,
    .on_exit  = home_on_exit,
    .on_key   = home_on_key,
    .on_tick  = home_on_tick,
    .on_draw  = home_draw
};
