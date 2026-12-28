#ifndef XM_POWER_KIT_CAL_COMMON_H
#define XM_POWER_KIT_CAL_COMMON_H

#include <stdbool.h>
#include <stdint.h>

// 校准页面共用的提示框（y=158..188，与各模块原来的提示位置一致）
void Cal_ShowMessage(const char *text, uint16_t ft_color);

// 校准忙碌指示：右上角旋转点 + 提示框底部进度条。
// 只在任务上下文调用；Start/Stop 成对，长等待用 Cal_BusyDelay 以持续驱动动画。
void Cal_BusyStart(uint16_t total_steps);
void Cal_BusyProgress(uint16_t step, uint16_t total_steps);
void Cal_BusyTick(uint32_t now_ms);
void Cal_BusyDelay(uint32_t ms);
void Cal_BusyStop(void);

// 校准三步进度条：切换步骤时给当前激活的步骤框做一次高亮描边淡出。
void Cal_ProgressPulse(uint8_t chip_index);
void Cal_ProgressTick(uint32_t now_ms);
void Cal_ProgressStop(void);

// 保存全部用户参数到外部 Flash。
// 成功返回 true；失败时显示红色提示 + 蜂鸣并停留 1.5 秒，再返回 false
// （就算保存失败调用方也照常返回上级页面，避免卡死在校准界面）。
bool Cal_SaveParamsChecked(void);

#endif
