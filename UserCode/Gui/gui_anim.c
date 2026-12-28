/**
  ******************************************************************************
  * @file           : gui_anim.c
  * @brief          : 轻量时间驱动缓动层（无堆分配、纯整数）
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  */

#include "gui_anim.h"

static uint16_t clamp_permille(uint16_t value)
{
    return (value > 1000U) ? 1000U : value;
}

void Gui_Anim_Start(GuiAnim_t *anim, uint32_t now_ms, uint16_t duration_ms, uint16_t step_ms)
{
    if (anim == 0) {
        return;
    }
    if (duration_ms == 0U) {
        duration_ms = 1U;
    }
    if (step_ms == 0U) {
        step_ms = 1U;
    }
    anim->start_ms     = now_ms;
    anim->duration_ms  = duration_ms;
    anim->step_ms      = step_ms;
    /* 让第一次 Poll 立刻有机会出帧（start 之后的下一拍） */
    anim->last_step_ms = now_ms - step_ms;
    anim->active       = true;
}

void Gui_Anim_Stop(GuiAnim_t *anim)
{
    if (anim != 0) {
        anim->active = false;
    }
}

bool Gui_Anim_Active(const GuiAnim_t *anim)
{
    return (anim != 0) && anim->active;
}

bool Gui_Anim_Poll(GuiAnim_t *anim, uint32_t now_ms,
                   uint16_t *progress_permille, bool *finished)
{
    uint32_t elapsed;
    uint32_t linear;
    uint16_t eased;
    bool     done;

    if (anim == 0 || !anim->active) {
        if (progress_permille != 0) *progress_permille = 1000U;
        if (finished != 0)          *finished = false;
        return false;
    }

    elapsed = now_ms - anim->start_ms;
    if (elapsed >= (uint32_t) anim->duration_ms) {
        linear = 1000U;
        done   = true;
    } else {
        linear = (elapsed * 1000U) / (uint32_t) anim->duration_ms;
        done   = false;
        if ((uint32_t) (now_ms - anim->last_step_ms) < (uint32_t) anim->step_ms) {
            return false;
        }
    }

    anim->last_step_ms = now_ms;
    eased = Gui_Anim_EaseOutCubic((uint16_t) linear);
    if (progress_permille != 0) *progress_permille = eased;
    if (finished != 0)          *finished = done;
    if (done) {
        anim->active = false;
    }
    return true;
}

uint16_t Gui_Anim_EaseOutCubic(uint16_t linear_permille)
{
    uint32_t inv;
    uint32_t inv3;

    linear_permille = clamp_permille(linear_permille);
    inv  = 1000U - (uint32_t) linear_permille;
    inv3 = inv * inv * inv;
    return (uint16_t) (1000U - inv3 / 1000000U);
}

uint16_t Gui_Anim_LerpU16(uint16_t from, uint16_t to, uint16_t progress_permille)
{
    int32_t value;

    progress_permille = clamp_permille(progress_permille);
    value = (int32_t) from +
            ((int32_t) to - (int32_t) from) * (int32_t) progress_permille / 1000;
    if (value < 0)            value = 0;
    if (value > 0xFFFF)       value = 0xFFFF;
    return (uint16_t) value;
}

uint16_t Gui_Anim_LerpColor565(uint16_t from, uint16_t to, uint16_t progress_permille)
{
    int32_t r0, g0, b0, r1, g1, b1, r, g, b;

    progress_permille = clamp_permille(progress_permille);
    r0 = (int32_t) ((from >> 11) & 0x1FU);
    g0 = (int32_t) ((from >> 5)  & 0x3FU);
    b0 = (int32_t) (from & 0x1FU);
    r1 = (int32_t) ((to >> 11) & 0x1FU);
    g1 = (int32_t) ((to >> 5)  & 0x3FU);
    b1 = (int32_t) (to & 0x1FU);
    r = r0 + (r1 - r0) * (int32_t) progress_permille / 1000;
    g = g0 + (g1 - g0) * (int32_t) progress_permille / 1000;
    b = b0 + (b1 - b0) * (int32_t) progress_permille / 1000;
    return (uint16_t) (((uint16_t) r << 11) | ((uint16_t) g << 5) | (uint16_t) b);
}