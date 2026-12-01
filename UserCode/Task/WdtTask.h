/**
******************************************************************************
  * @file           : WdtTask.h
  * @brief          : 看门狗（IWDG）与任务心跳监控
  * @note           : 只有"必须持续运行"的任务登记心跳；GUI / 屏刷 / 校准任务
  *                   刻意不参与，否则界面卡死会掩盖真实的逻辑死锁。
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  */

#ifndef XM_POWER_KIT_WDTTASK_H
#define XM_POWER_KIT_WDTTASK_H

#include <stdbool.h>
#include <stdint.h>

/* 心跳源。顺序即监控表的顺序，改动必须同步 wdt_deadline_ms[] */
typedef enum {
    WDT_SENSOR = 0,   /* 传感器/风扇/休眠，125ms 周期 */
    WDT_INDEV,        /* 按键/编码器/蜂鸣，10ms 周期 */
    WDT_DPS,          /* 数控电源主任务，1ms 周期（仅 APP_POWER 要求） */
    WDT_PID,          /* 电源 PID 子任务，1ms 周期（仅 APP_POWER 要求） */
    WDT_DSO,          /* 示波器（仅 APP_DSO 要求） */
    WDT_AWG,          /* 波形发生器（仅 APP_AWG 要求） */
    WDT_DMM,          /* 万用表（仅 APP_DMM 要求） */
    WDT_PD,           /* USB PD 检测（仅 APP_PD 要求） */
    WDT_SERIAL,       /* 上位机协议：事件驱动，只记录心跳不作为喂狗条件 */
    WDT_TASK_NUM
} WdtTaskId_t;

/* 启动看门狗：建低优先级监控任务 + 使能 IWDG。只在 InitTask 末尾调一次 */
void Wdt_Init(void);

/* 任务主循环每轮调用一次 */
void Wdt_Kick(WdtTaskId_t id);

/* 已喂狗次数（调试/诊断用） */
uint32_t Wdt_GetFeedCount(void);

/* 本次启动中检测到的失联任务；0xFFFFFFFF = 没有 */
uint32_t Wdt_GetHungId(void);

/* 上一次复位前记录的失联任务；0xFFFFFFFF = 无记录（或上电冷启动） */
uint32_t Wdt_GetLastBootHungId(void);

#endif //XM_POWER_KIT_WDTTASK_H
