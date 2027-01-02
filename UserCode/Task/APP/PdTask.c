/**
  ******************************************************************************
  * @file           : PdTask.c
  * @brief          : USB PD 协议检测 + PD 诱骗（CH224A）APP
  * @date           : 2026/11/14
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * @attention
  *
  * 界面分四块：
  *   · 顶栏    ：标题 + CH224A 在线状态
  *   · 协议区  ：BC1.2 / QC2 / QC3 / PD / EPR / AVS 六个指示灯（来自 0x09）
  *   · 实测区  ：INA226 测到的输入电压 / 电流 / 功率
  *   · 请求区  ：5V / 9V / 12V / 15V / 20V / 28V 六档，编码器选择、SET 下发（0x0A）
  *
  * 按键：旋转/上下 = 选择档位，SET = 请求该档位，MODE 或长按编码器 = 返回主界面。
  ******************************************************************************
  */

#include <stdio.h>
#include <string.h>
#include <math.h>

#include "cmsis_os2.h"
#include "lcd_draw_api.h"
#include "font.h"
#include "format.h"
#include "UserTask.h"
#include "WdtTask.h"
#include "os_handles.h"
#include "CH224A.h"
#include "UserDefineManage.h"
#include "gui_anim.h"

/*=============================== 配色 ===============================*/
#define PD_COL_BG        0x18C5     /* 深蓝底（与自研 GUI 一致） */
#define PD_COL_HEAD      0x2126     /* 顶栏 */
#define PD_COL_CARD      0x2124     /* 卡片 */
#define PD_COL_CHIP      0x2946     /* 未选中的档位块 */
#define PD_COL_TEXT      0xFFFF
#define PD_COL_SUB       0xAD55
#define PD_COL_DIM       0x6B4D
#define PD_COL_ACC       0x2A9F     /* 强调蓝 */
#define PD_COL_OK        0x07E0     /* 协议握手成功 */
#define PD_COL_OK_BG     0x0320
#define PD_COL_OFF       0x4208     /* 未握手 */
#define PD_COL_WARN      0xFD20

/*=============================== 布局 ===============================*/
#define PD_BADGE_X0      6U
#define PD_BADGE_STEP    52U
#define PD_BADGE_W       48U
#define PD_BADGE_Y       38U
#define PD_BADGE_H       22U

#define PD_CHIP_X0       6U
#define PD_CHIP_STEP     52U
#define PD_CHIP_W        48U
#define PD_CHIP_Y        160U
#define PD_CHIP_H        30U

#define PD_VOLT_NUM      6U
#define PD_REFRESH_LOOPS 10U        /* 20ms × 10 = 200ms 刷新一次 */
#define PD_REPROBE_MS    1000U      /* 掉线后每秒重探一次 */
#define PD_PENDING_MS    1000U      /* 请求后等协商的最长时间（实测电压到位就提前结束） */
#define PD_NOTICE_MS     1600U      /* 临时提示（如"不支持 EPR"）的停留时间，期间不许被状态行刷掉 */

/* 界面统一使用 pd_text（16x16，ASCII + 本 APP 用到的汉字，字库 0:/font/pd_text.bin） */
#define PD_FONT_W        16U        /* 汉字/数字的固定宽度 */

#define PD_CHIP_ANIM_MS        120U
#define PD_CHIP_ANIM_STEP_MS   20U
#define PD_STATUS_ANIM_MS      120U
#define PD_STATUS_ANIM_STEP_MS 20U

/*=============================== 静态状态 ===============================*/
typedef struct {
    const char *badge;              /* 指示灯文字 */
    uint8_t mask;                   /* 对应的 0x09 状态位 */
} PdBadge_t;

static const PdBadge_t s_badges[6] = {
    { "BC",  CH224A_ST_BC12 },
    { "QC2", CH224A_ST_QC2  },
    { "QC3", CH224A_ST_QC3  },
    { "PD",  CH224A_ST_PD   },
    { "EPR", CH224A_ST_EPR_ACTIVE },
    { "AVS", CH224A_ST_AVS_EXIST  }
};

static const CH224A_VoltTypeDef s_volts[PD_VOLT_NUM] = {
    CH224A_VOLT_5V, CH224A_VOLT_9V, CH224A_VOLT_12V,
    CH224A_VOLT_15V, CH224A_VOLT_20V, CH224A_VOLT_28V
};

static uint8_t  s_sel = 0;              /* 当前选中的档位下标 */
static uint8_t  s_online = 0;           /* CH224A 是否在线 */
static uint8_t  s_status_raw = 0;       /* 上一次的 0x09 原始值（0 = 尚未读到/未握手） */
static uint16_t s_cur_limit_ma = 0;     /* 当前档位最大电流（mA，0 = 未知） */
static uint8_t  s_pending = 0;          /* 正在等待协商 */
static uint32_t s_pending_tick = 0;
static uint16_t s_pending_mv = 0;       /* 本次请求的目标电压（mV），用实测电压判断是否已到位 */
static uint32_t s_reprobe_tick = 0;

/* 临时提示：显示期间不受 pd_update_status_text() 覆盖，避免一闪就被"握手成功"刷掉 */
static uint8_t  s_notice_on = 0;
static uint32_t s_notice_until = 0;
static char     s_notice[40] = "";

/* 影子字符串：值没变就不重画，减少刷屏命令与字模读取 */
static char s_txt_volt[12] = "", s_txt_curr[12] = "", s_txt_power[12] = "";
static char s_txt_status[48] = "";

static GuiAnim_t s_pd_chip_anim;
static int s_pd_chip_from = -1;
static int s_pd_chip_to = -1;

static GuiAnim_t s_pd_status_anim;
static uint16_t s_pd_status_from = 0;
static uint16_t s_pd_status_to = 0;
static uint16_t s_pd_status_shown = 0;
static uint8_t s_pd_status_have = 0;

/*=============================== 绘制 ===============================*/
static void pd_draw_badges(void) {
    for (uint8_t i = 0; i < 6; i++) {
        uint16_t x = (uint16_t) (PD_BADGE_X0 + i * PD_BADGE_STEP);
        uint8_t on = (s_online && ((s_status_raw & s_badges[i].mask) != 0U)) ? 1U : 0U;

        lcd_draw_round_rect(x, PD_BADGE_Y, (uint16_t) (x + PD_BADGE_W), (uint16_t) (PD_BADGE_Y + PD_BADGE_H),
                            6, on ? PD_COL_OK_BG : PD_COL_CARD, 1);
        lcd_draw_round_rect(x, PD_BADGE_Y, (uint16_t) (x + PD_BADGE_W), (uint16_t) (PD_BADGE_Y + PD_BADGE_H),
                            6, on ? PD_COL_OK : PD_COL_OFF, 0);

        uint8_t n = (uint8_t) strlen(s_badges[i].badge);
        uint16_t text_w = (uint16_t) (n * PD_FONT_W) - (uint16_t) (2U * (n - 1U));
        uint16_t tx = (uint16_t) (x + (PD_BADGE_W - text_w) / 2U);
        lcd_draw_string(tx, (uint16_t) (PD_BADGE_Y + 3U), s_badges[i].badge, &pd_text,
                        on ? PD_COL_OK : PD_COL_DIM, on ? PD_COL_OK_BG : PD_COL_CARD, -2);
    }
}

static void pd_draw_chip_colors(uint8_t index, uint16_t border_color, uint16_t text_color) {
    uint16_t x = (uint16_t) (PD_CHIP_X0 + index * PD_CHIP_STEP);
    const char *text = CH224A_VoltText(s_volts[index]);

    lcd_draw_round_rect(x, PD_CHIP_Y, (uint16_t) (x + PD_CHIP_W), (uint16_t) (PD_CHIP_Y + PD_CHIP_H),
                        8, PD_COL_CHIP, 1);
    lcd_draw_round_rect(x, PD_CHIP_Y, (uint16_t) (x + PD_CHIP_W), (uint16_t) (PD_CHIP_Y + PD_CHIP_H),
                        8, border_color, 0);

    uint8_t n = (uint8_t) strlen(text);
    uint16_t text_w = (uint16_t) (n * PD_FONT_W) - (uint16_t) (2U * (n - 1U));
    uint16_t tx = (uint16_t) (x + (PD_CHIP_W - text_w) / 2U);
    lcd_draw_string(tx, (uint16_t) (PD_CHIP_Y + 7U), text, &pd_text, text_color, PD_COL_CHIP, -2);
}

static uint16_t pd_chip_unsel_text_color(uint8_t index) {
    uint8_t dim = (index == (PD_VOLT_NUM - 1U) && !(s_status_raw & CH224A_ST_EPR_EXIST)) ? 1U : 0U;
    return dim ? PD_COL_DIM : PD_COL_TEXT;
}

static void pd_draw_chip(uint8_t index) {
    if (index == s_sel) {
        pd_draw_chip_colors(index, PD_COL_ACC, PD_COL_ACC);
    } else {
        pd_draw_chip_colors(index, PD_COL_CHIP, pd_chip_unsel_text_color(index));
    }
}

static void pd_chip_anim_stop(void) {
    Gui_Anim_Stop(&s_pd_chip_anim);
    s_pd_chip_from = -1;
    s_pd_chip_to = -1;
}

static void pd_chip_anim_finish(void) {
    if (!Gui_Anim_Active(&s_pd_chip_anim)) {
        return;
    }
    Gui_Anim_Stop(&s_pd_chip_anim);
    if (s_pd_chip_from >= 0 && s_pd_chip_from != s_pd_chip_to) {
        pd_draw_chip_colors((uint8_t) s_pd_chip_from, PD_COL_CHIP,
                            pd_chip_unsel_text_color((uint8_t) s_pd_chip_from));
    }
    if (s_pd_chip_to >= 0) {
        pd_draw_chip_colors((uint8_t) s_pd_chip_to, PD_COL_ACC, PD_COL_ACC);
    }
    s_pd_chip_from = -1;
    s_pd_chip_to = -1;
}

static void pd_chip_anim_start(int from, int to, uint32_t now_ms) {
    pd_chip_anim_finish();
    s_pd_chip_from = from;
    s_pd_chip_to = to;
    if (to < 0) {
        return;
    }
    if (from < 0 || from == to) {
        pd_draw_chip_colors((uint8_t) to, PD_COL_ACC, PD_COL_ACC);
        s_pd_chip_from = -1;
        s_pd_chip_to = -1;
        return;
    }
    Gui_Anim_Start(&s_pd_chip_anim, now_ms, PD_CHIP_ANIM_MS, PD_CHIP_ANIM_STEP_MS);
}

static void pd_chip_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0;
    bool finished = false;
    if (!Gui_Anim_Poll(&s_pd_chip_anim, now_ms, &progress, &finished)) {
        return;
    }
    if (s_pd_chip_from >= 0) {
        uint16_t unsel = pd_chip_unsel_text_color((uint8_t) s_pd_chip_from);
        pd_draw_chip_colors((uint8_t) s_pd_chip_from,
                            Gui_Anim_LerpColor565(PD_COL_ACC, PD_COL_CHIP, progress),
                            Gui_Anim_LerpColor565(PD_COL_ACC, unsel, progress));
    }
    if (s_pd_chip_to >= 0) {
        uint16_t unsel = pd_chip_unsel_text_color((uint8_t) s_pd_chip_to);
        pd_draw_chip_colors((uint8_t) s_pd_chip_to,
                            Gui_Anim_LerpColor565(PD_COL_CHIP, PD_COL_ACC, progress),
                            Gui_Anim_LerpColor565(unsel, PD_COL_ACC, progress));
    }
    if (finished) {
        s_pd_chip_from = -1;
        s_pd_chip_to = -1;
    }
}

static void pd_draw_page(void) {
    pd_chip_anim_stop();
    Gui_Anim_Stop(&s_pd_status_anim);
    s_pd_status_have = 0;
    lcd_draw_rect(0, 0, 319, 239, PD_COL_BG, 1);

    /* 顶栏 */
    lcd_draw_rect(0, 0, 319, 31, PD_COL_HEAD, 1);
    lcd_draw_string(8, 7, "USB PD 检测", &pd_text, PD_COL_TEXT, PD_COL_HEAD, 0);
    lcd_draw_string(252, 8, s_online ? "在线" : "离线", &pd_text,
                    s_online ? PD_COL_OK : PD_COL_WARN, PD_COL_HEAD, 0);

    pd_draw_badges();

    /* 实测区卡片 */
    lcd_draw_round_rect(6, 66, 313, 136, 8, PD_COL_CARD, 1);
    lcd_draw_string(16, 72, "电压", &pd_text, PD_COL_SUB, PD_COL_CARD, 0);
    lcd_draw_string(16, 96, "电流", &pd_text, PD_COL_SUB, PD_COL_CARD, 0);
    lcd_draw_string(16, 120, "功率", &pd_text, PD_COL_SUB, PD_COL_CARD, 0);

    /* 请求区 */
    lcd_draw_string(10, 142, "请求电压", &pd_text, PD_COL_SUB, PD_COL_BG, 0);
    for (uint8_t i = 0; i < PD_VOLT_NUM; i++) {
        pd_draw_chip(i);
    }

    /* 底部提示 */
    lcd_draw_string(32, 222, "SET 请求    MODE 返回", &pd_text, PD_COL_DIM, PD_COL_BG, 0);

    /* 影子串置空，强制下一次刷新全部重画 */
    s_txt_volt[0] = 0;
    s_txt_curr[0] = 0;
    s_txt_power[0] = 0;
    s_txt_status[0] = 0;
}

/* 值变化才重画，避免每 200ms 无脑刷屏 */
static void pd_draw_value(uint16_t x, uint16_t y, const char *text, char *shadow, size_t shadow_size,
                          uint16_t color, uint16_t bg) {
    if (strncmp(shadow, text, shadow_size) == 0) {
        return;
    }
    (void) snprintf(shadow, shadow_size, "%s", text);
    lcd_draw_string(x, y, text, &pd_text, color, bg, -2);
}

static void pd_status_redraw(const char *text, uint16_t color) {
    lcd_draw_rect(6, 196, 313, 218, PD_COL_BG, 1);
    lcd_draw_string(12, 198, text, &pd_text, color, PD_COL_BG, 0);
    s_pd_status_shown = color;
}

static void pd_draw_status(const char *text, uint16_t color) {
    bool text_same = (strncmp(s_txt_status, text, sizeof(s_txt_status)) == 0);
    uint16_t from_color;

    if (text_same && s_pd_status_have && color == s_pd_status_to) {
        return;
    }

    from_color = s_pd_status_shown;
    (void) snprintf(s_txt_status, sizeof(s_txt_status), "%s", text);
    s_pd_status_to = color;

    if (!s_pd_status_have) {
        s_pd_status_have = 1;
        Gui_Anim_Stop(&s_pd_status_anim);
        pd_status_redraw(text, color);
        return;
    }

    /* 文本立即换成新状态，只有文字颜色做旧色→新色过渡，避免延迟可见信息 */
    Gui_Anim_Stop(&s_pd_status_anim);
    pd_status_redraw(text, from_color);
    if (from_color != color) {
        s_pd_status_from = from_color;
        Gui_Anim_Start(&s_pd_status_anim, osKernelGetTickCount(),
                       PD_STATUS_ANIM_MS, PD_STATUS_ANIM_STEP_MS);
    }
}

static void pd_status_anim_tick(uint32_t now_ms) {
    uint16_t progress = 0;
    bool finished = false;
    if (!Gui_Anim_Poll(&s_pd_status_anim, now_ms, &progress, &finished)) {
        return;
    }
    pd_status_redraw(s_txt_status,
                     Gui_Anim_LerpColor565(s_pd_status_from, s_pd_status_to, progress));
    if (finished) {
        s_pd_status_shown = s_pd_status_to;
    }
}

/*=============================== 状态文本 ===============================*/
static void pd_update_status_text(void) {
    char buf[48];
    uint32_t now = osKernelGetTickCount();

    /* 临时提示优先：期间不改状态行，等它自己到期 */
    if (s_notice_on) {
        if ((int32_t) (now - s_notice_until) < 0) {
            pd_draw_status(s_notice, PD_COL_WARN);
            return;
        }
        s_notice_on = 0;
    }

    if (!s_online) {
        pd_draw_status("未检测到 CH224A", PD_COL_WARN);
        return;
    }

    if (s_status_raw == 0U) {
        pd_draw_status("未握手，请接快充适配器", PD_COL_WARN);
        return;
    }

    if (s_pending && ((uint32_t) (now - s_pending_tick) < PD_PENDING_MS)) {
        (void) snprintf(buf, sizeof(buf), "协商中 %s ...", CH224A_VoltText(s_volts[s_sel]));
        pd_draw_status(buf, PD_COL_ACC);
        return;
    }
    s_pending = 0;

    if (s_status_raw & CH224A_ST_PD) {
        if (s_cur_limit_ma > 0U) {
            (void) snprintf(buf, sizeof(buf), "PD 握手成功  %u.%uA", (unsigned) (s_cur_limit_ma / 1000U),
                            (unsigned) ((s_cur_limit_ma % 1000U) / 100U));
        } else {
            (void) snprintf(buf, sizeof(buf), "PD 握手成功");
        }
        pd_draw_status(buf, PD_COL_OK);
    } else if (s_status_raw & CH224A_ST_QC3) {
        pd_draw_status("QC3.0 握手成功", PD_COL_OK);
    } else if (s_status_raw & CH224A_ST_QC2) {
        pd_draw_status("QC2.0 握手成功", PD_COL_OK);
    } else {
        pd_draw_status("BC1.2 握手成功", PD_COL_OK);
    }
}

/*=============================== 刷新 ===============================*/
static void pd_refresh(void) {
    uint32_t now = osKernelGetTickCount();
    char buf[12];

    /* 掉线后每秒重新探测一次，插拔适配器/换板子都能自愈 */
    if (!s_online && (uint32_t) (now - s_reprobe_tick) >= PD_REPROBE_MS) {
        s_reprobe_tick = now;
        s_online = CH224A_Probe();
        if (s_online) {
            lcd_draw_string(252, 8, "在线", &pd_text, PD_COL_OK, PD_COL_HEAD, 0);
            s_status_raw = 0;
        }
    }

    if (s_online) {
        CH224A_Status_t st;
        if (CH224A_ReadStatus(&st) == HAL_OK) {
            if (st.raw != s_status_raw) {
                s_status_raw = st.raw;
                pd_draw_badges();
            }
        } else {
            s_online = 0;
            s_status_raw = 0;
            lcd_draw_string(252, 8, "离线", &pd_text, PD_COL_WARN, PD_COL_HEAD, 0);
            pd_draw_badges();
        }

        uint16_t ma = 0;
        if (CH224A_ReadMaxCurrentMa(&ma) == HAL_OK) {
            s_cur_limit_ma = ma;
        } else {
            s_cur_limit_ma = 0;
        }
    } else {
        s_status_raw = 0;
    }

    /* 协商是否已经完成：实测输入电压到位就立刻结束"协商中"，不必死等超时 */
    if (s_pending) {
        float target = (float) s_pending_mv / 1000.0f;
        float tol = target * 0.05f;
        float diff = Input_Voltage - target;

        if (tol < 0.5f) {
            tol = 0.5f;
        }
        if ((diff <= tol) && (diff >= -tol)) {
            s_pending = 0;
        } else if ((uint32_t) (now - s_pending_tick) >= PD_PENDING_MS) {
            s_pending = 0;
        } else {
            /* 还在协商 */
        }
    }

    /* 实测值：直接取传感器任务算好的结果 */
    (void) fmt_fixed_unit(buf, sizeof(buf), Input_Voltage, 2, 0, 0, "V");
    pd_draw_value(120, 68, buf, s_txt_volt, sizeof(s_txt_volt), PD_COL_TEXT, PD_COL_CARD);

    (void) fmt_fixed_unit(buf, sizeof(buf), Input_Current, 2, 0, 0, "A");
    pd_draw_value(120, 92, buf, s_txt_curr, sizeof(s_txt_curr), PD_COL_TEXT, PD_COL_CARD);

    (void) fmt_fixed_unit(buf, sizeof(buf), Input_Power, 2, 0, 0, "W");
    pd_draw_value(120, 116, buf, s_txt_power, sizeof(s_txt_power), PD_COL_TEXT, PD_COL_CARD);

    pd_update_status_text();
}

/*=============================== 按键 ===============================*/
static void pd_go_home(void) {
    AppListType app = APP_HOME;
    StartBeezer(0);
    osMessageQueuePut(AppSwitchQueueHandle, &app, 0, 10);
}

static void pd_select(int8_t dir) {
    int8_t next = (int8_t) s_sel + dir;
    if (next < 0) {
        next = (int8_t) (PD_VOLT_NUM - 1U);
    }
    if (next >= (int8_t) PD_VOLT_NUM) {
        next = 0;
    }
    if (next == (int8_t) s_sel) {
        return;
    }
    uint8_t old_sel = s_sel;
    s_sel = (uint8_t) next;
    pd_chip_anim_start((int) old_sel, (int) s_sel, osKernelGetTickCount());
    StartBeezer(0);
}

/* 静态电压表（mV），用于判断实测电压是否已经到达请求值 */
static const uint16_t s_volt_mv[PD_VOLT_NUM] = { 5000U, 9000U, 12000U, 15000U, 20000U, 28000U };

/* 显示一条限时提示，期间状态行不会被刷新覆盖 */
static void pd_show_notice(const char *text) {
    (void) snprintf(s_notice, sizeof(s_notice), "%s", text);
    s_notice_on = 1;
    s_notice_until = osKernelGetTickCount() + PD_NOTICE_MS;
    s_txt_status[0] = 0;
    pd_update_status_text();
}

static bool pd_apply(void) {
    CH224A_VoltTypeDef volt = s_volts[s_sel];

    if (!s_online) {
        pd_show_notice("未检测到 CH224A");
        StartBeezer(0);
        return false;
    }

    if ((volt == CH224A_VOLT_28V) && ((s_status_raw & CH224A_ST_EPR_EXIST) == 0U)) {
        pd_show_notice("适配器不支持 EPR 28V");
        StartBeezer(0);
        return false;
    }

    if (CH224A_RequestVoltage(volt) != HAL_OK) {
        pd_show_notice("请求失败，检查连接");
        StartBeezer(0);
        return false;
    }

    s_pending = 1;
    s_pending_tick = osKernelGetTickCount();
    s_pending_mv = s_volt_mv[s_sel];
    s_txt_status[0] = 0;            /* 强制重画状态行 */
    pd_update_status_text();
    StartBeezer(0);
    return true;
}

/************************ 远程遥测与远程控制 ************************/
/* 单槽邮箱：0 空闲，1 待本任务取走，2 执行中，3 已执行待提交方取结果。
 * 请求电压会真实改变 CH224A 诱骗档位，且退出 APP 后仍保持；只在 RunningApp==APP_PD 的本任务执行。 */
#define PD_REMOTE_WAIT_MS   800U
#define PD_REMOTE_START_MS  200U

static volatile uint8_t s_pd_remote_state = 0U;
static volatile uint8_t s_pd_remote_idx = 0U;
static volatile uint8_t s_pd_remote_ok = 0U;

static void Pd_Remote_Abort(void) {
    __disable_irq();
    s_pd_remote_state = 0U;
    __enable_irq();
}

/**
 * @brief 读 PD APP 当前状态与输入测量值（只读快照，不发起/改变电压请求）
 */
void PD_Remote_GetStatus(PdRemoteStatus_t *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->app = (uint8_t) RunningApp;
    out->online = s_online ? 1U : 0U;
    out->sel = s_sel;
    out->pending = s_pending ? 1U : 0U;
    out->status_raw = s_status_raw;
    out->cur_limit_ma = s_cur_limit_ma;
    out->pending_mv = s_pending_mv;
    out->input_voltage_mv = (int32_t) lroundf(Input_Voltage * 1000.0f);
    out->input_current_ma = (int32_t) lroundf(Input_Current * 1000.0f);
    out->input_power_mw = (int32_t) lroundf(Input_Power * 1000.0f);
}

/** @brief 远程请求 PD 档位（0=5V 1=9V 2=12V 3=15V 4=20V 5=28V），等价设备面板 SET */
bool PD_Remote_Request(uint8_t volt_index) {
    if (volt_index >= PD_VOLT_NUM || RunningApp != APP_PD) {
        return false;
    }
    uint32_t start = osKernelGetTickCount();
    __disable_irq();
    if (s_pd_remote_state != 0U) {
        __enable_irq();
        return false;
    }
    s_pd_remote_idx = volt_index;
    s_pd_remote_state = 1U;
    __enable_irq();
    for (;;) {
        uint8_t state = s_pd_remote_state;
        uint32_t elapsed = osKernelGetTickCount() - start;
        if (state == 3U) {
            bool ok = (s_pd_remote_ok != 0U);
            __disable_irq();
            if (s_pd_remote_state == 3U) {
                s_pd_remote_state = 0U;
            }
            __enable_irq();
            return ok;
        }
        if (RunningApp != APP_PD || state == 0U ||
            (state == 1U && elapsed > PD_REMOTE_START_MS) || elapsed > PD_REMOTE_WAIT_MS) {
            __disable_irq();
            if (s_pd_remote_state == state) {
                s_pd_remote_state = 0U;
            }
            __enable_irq();
            return false;
        }
        osDelay(1U);
    }
}

static void Pd_Remote_Service(void) {
    uint8_t idx;
    if (s_pd_remote_state != 1U) {
        return;
    }
    __disable_irq();
    idx = s_pd_remote_idx;
    s_pd_remote_state = 2U;
    __enable_irq();

    bool ok = false;
    if (RunningApp == APP_PD && idx < PD_VOLT_NUM) {
        if (s_sel != idx) {
            uint8_t old_sel = s_sel;
            s_sel = idx;
            pd_chip_anim_start((int) old_sel, (int) idx, osKernelGetTickCount());
        }
        ok = pd_apply();
    }

    __disable_irq();
    if (s_pd_remote_state == 2U) {
        s_pd_remote_ok = ok ? 1U : 0U;
        s_pd_remote_state = 3U;
    }
    __enable_irq();
}

static void pd_key_handler(KeyEventMsg_t msg) {
    if ((msg.key == KEY_DOWN) || (msg.event == ENCODER_EVENT_RIGHT) || (msg.event == ENCODER_EVENT_PRESS_RIGHT)) {
        pd_select(1);
    } else if ((msg.key == KEY_UP) || (msg.event == ENCODER_EVENT_LEFT) || (msg.event == ENCODER_EVENT_PRESS_LEFT)) {
        pd_select(-1);
    } else if (((msg.key == KEY_SET) || (msg.key == KEY_ENCODER)) && (msg.event == KEY_EVENT_CLICK)) {
        (void) pd_apply();
    } else if ((msg.key == KEY_MODE) && (msg.event == KEY_EVENT_CLICK || msg.event == KEY_EVENT_LONG_PRESS)) {
        pd_go_home();
    } else if ((msg.key == KEY_ENCODER) && (msg.event == KEY_EVENT_LONG_PRESS)) {
        pd_go_home();
    } else {
        /* 其它事件忽略 */
    }
}

/*=============================== 任务 ===============================*/
void Start_PdTask(void *argument) {
    (void) argument;

    /* 与其它 APP 一样：入口先自挂起，由 PageSelectTask 恢复 */
    osThreadSuspend(PdTaskHandle);

    s_sel = 0;
    s_pending = 0;
    s_pending_mv = 0;
    s_notice_on = 0;
    s_cur_limit_ma = 0;
    s_status_raw = 0;
    s_online = CH224A_Probe();
    s_reprobe_tick = osKernelGetTickCount();

    pd_draw_page();

    KeyEventMsg_t msg;
    uint8_t loops = 0;

    for (;;) {
        Wdt_Kick(WDT_PD);       // 心跳：PD 轮询带 20ms 超时，天然周期
        if (osMessageQueueGet(KeyEventQueueHandle, &msg, NULL, 20U) == osOK) {
            pd_key_handler(msg);
        }
        Pd_Remote_Service();

        pd_chip_anim_tick(osKernelGetTickCount());
        pd_status_anim_tick(osKernelGetTickCount());

        if (++loops >= PD_REFRESH_LOOPS) {
            loops = 0;
            pd_refresh();
        }
    }
}

void Suspend_PdTask(void) {
    Pd_Remote_Abort();
    Suspend_IndevDetectTask();
    osThreadSuspend(PdTaskHandle);
}

void Resume_PdTask(void) {
    Pd_Remote_Abort();
    /* 重新进 APP：重探一次芯片（拔插过适配器也能刷到新状态），整页重画 */
    s_pending = 0;
    s_pending_mv = 0;
    s_notice_on = 0;
    s_cur_limit_ma = 0;
    s_online = CH224A_Probe();
    s_status_raw = 0;
    s_reprobe_tick = osKernelGetTickCount();

    pd_draw_page();

    osThreadResume(PdTaskHandle);
    Resume_IndevDetectTask();
}
