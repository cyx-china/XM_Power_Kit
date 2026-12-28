/**
  ******************************************************************************
  * @file           : gui_anim.h
  * @brief          : 轻量时间驱动缓动层（无堆分配、纯整数）
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  */

#ifndef XM_POWER_KIT_GUI_ANIM_H
#define XM_POWER_KIT_GUI_ANIM_H

#include <stdbool.h>
#include <stdint.h>

/* 一个动画只需保存时间起点与节拍，进度完全由时间戳计算；
   调用方在每个 on_tick 里 Poll，返回 true 才执行实际重绘，
   用 step_ms 限制重绘频率，避免动画帧把命令池塞满。 */
typedef struct {
    uint32_t start_ms;
    uint16_t duration_ms;
    uint16_t step_ms;
    uint32_t last_step_ms;
    bool     active;
} GuiAnim_t;

void Gui_Anim_Start(GuiAnim_t *anim, uint32_t now_ms, uint16_t duration_ms, uint16_t step_ms);
void Gui_Anim_Stop(GuiAnim_t *anim);
bool Gui_Anim_Active(const GuiAnim_t *anim);

/* 推进动画：到达重绘节拍或动画完成时返回 true。
   progress_permille 为 0..1000 的缓动后进度，finished 表示已到终态。 */
bool Gui_Anim_Poll(GuiAnim_t *anim, uint32_t now_ms,
                   uint16_t *progress_permille, bool *finished);

uint16_t Gui_Anim_EaseOutCubic(uint16_t linear_permille);
uint16_t Gui_Anim_LerpU16(uint16_t from, uint16_t to, uint16_t progress_permille);
uint16_t Gui_Anim_LerpColor565(uint16_t from, uint16_t to, uint16_t progress_permille);

#endif /* XM_POWER_KIT_GUI_ANIM_H */