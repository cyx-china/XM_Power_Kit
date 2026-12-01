/**
******************************************************************************
  * @file           : os_handles.h
  * @brief          : freertos.c 的头文件
  * @date           : 2026/1/31
  * @license        : CC-BY-NC-SA 4.0
  * @note           : 本文件用于声明 freertos 任务/互斥锁/二进制量/消息队列 等句柄
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  *
  * It is released under the CC-BY-NC-SA 4.0 open sourse license.
  ******************************************************************************
  */
#ifndef XM_POWER_KIT_OS_HANDLES_H
#define XM_POWER_KIT_OS_HANDLES_H

#include "cmsis_os2.h"
#include "ff.h"

// ============================= Task_Handles =============================//
// 底层任务（上电即运行）
extern osThreadId_t InitTaskHandle;               // 系统初始化任务句柄
extern osThreadId_t SensorTaskHandle;             // 传感器采集任务句柄
extern osThreadId_t PageSelectTaskHandle;         // 应用切换任务句柄
extern osThreadId_t LcdFlushTaskHandle;           // LCD刷新任务句柄

// 输入设备检测任务（主界面 GUI 与各 APP 运行期间生效）
extern osThreadId_t IndevDetectTaskHandle;        // 输入设备监测任务句柄

// APP任务（由PageSelectTask管理）
extern osThreadId_t GuiTaskHandle;           // LVGL核心任务句柄
extern osThreadId_t DpsCoreTaskHandle;            // 数控电源APP任务句柄
    extern osThreadId_t PIDTaskHandle;            // PID计算任务句柄 （由DpsCoreTask管理）
extern osThreadId_t AwgTaskHandle;                // 任意波形发生器APP任务句柄
extern osThreadId_t CalibrateTaskHandle;          // 校准任务句柄
extern osThreadId_t DmmCoreTaskHandle;            // 数字万用表APP任务句柄
extern osThreadId_t PdTaskHandle;                 // USB PD 协议检测APP任务句柄
extern osThreadId_t DsoCoreTaskHandle;            // 示波器APP任务句柄
extern osThreadId_t SerialCoreTaskHandle;         // 串口通信APP任务句柄
// ============================= Mutex_Handles =============================//
extern osMutexId_t IIC1_MutexHandle;              // IIC1总线互斥锁句柄
extern osMutexId_t IIC3_MutexHandle;              // IIC3总线互斥锁句柄
extern osMutexId_t Flash_MutexHandle;             // FLASH使用互斥锁句柄

// ============================= Semaphore_Handles =============================//
extern osSemaphoreId_t FLASH_TX_Cplt_SemHandle;   // FLASH发送完成信号量句柄
extern osSemaphoreId_t FLASH_RX_Cplt_SemHandle;   // FLASH接收完成信号量句柄
extern osSemaphoreId_t LCD_DMA_Cplt_SemHandle;    // LCD DMA传输完成信号量句柄

// ============================= Queue_Handles =============================//
extern osMessageQueueId_t LcdMsgQueueHandle;      // LCD刷新消息队列句柄 (LVGL)
extern osMessageQueueId_t AppSwitchQueueHandle;   // APP切换消息队列
extern osMessageQueueId_t KeyEventQueueHandle;    // 按键事件消息队列 (APP)
extern osMessageQueueId_t BeezerQueueHandle;      // 蜂鸣器消息队列
extern osMessageQueueId_t SerialReqQueueHandle;   // 上位机请求队列（ProtoFrame_t）
// ============================= FileSystem_Handles =============================//
/* P0-02：只保留卷对象 fs。FIL/FRESULT/UINT 一律用函数内局部变量，
 * 全局共享会被并发任务互相覆盖（FATFS 的 FF_FS_REENTRANT 只保护单次调用）。 */
extern FATFS fs;


#endif //XM_POWER_KIT_OS_HANDLES_H