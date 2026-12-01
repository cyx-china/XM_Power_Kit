#include "Keys.h"

#include "cmsis_os2.h"
#include "os_handles.h"
#include "UserTask.h"

KeyStruct_t keys[KEY_NUM];
static KeyEventMsg_t msg;

static uint8_t Key_ReadLevel(IndevTypeDef key){
    switch(key) {
        case KEY_MODE:      return HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_RESET ? 1 : 0;
        case KEY_UP:        return HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_13) == GPIO_PIN_RESET ? 1 : 0;
        case KEY_DOWN:      return HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_14) == GPIO_PIN_RESET ? 1 : 0;
        case KEY_SET:       return HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_15) == GPIO_PIN_RESET ? 1 : 0;
        case KEY_PWR:       return HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_4)  == GPIO_PIN_RESET ? 1 : 0;
        default: return 0;
    }
}
/* 是否有任意按键处于按下状态：只读电平，不做消抖，给 InitTask 的错误页用 */
uint8_t Key_AnyPressed(void)
{
    for (uint8_t i = 0; i < (uint8_t) KEY_NUM; i++) {
        if (Key_ReadLevel((IndevTypeDef) i) != 0U) {
            return 1U;
        }
    }
    return 0U;
}

void Key_Init(void)
{
    // 按键引脚统一配成"带上拉的输入"。
    // CubeMX 里这 5 个脚是 GPIO_NOPULL，完全靠板上外部上拉；一旦外部上拉偏弱、走线又长，
    // 相邻的两个按键（PB14 下键 / PB15 SET）就可能互相串扰，表现为"按下键却触发了一次 SET"。
    // bootloader 里按键一直用的是内部上拉，这里与它保持一致。
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    gpio.Pin  = GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;   // MODE / UP / DOWN / SET
    HAL_GPIO_Init(GPIOB, &gpio);
    gpio.Pin  = GPIO_PIN_4;                                             // KEY_PWR
    HAL_GPIO_Init(GPIOE, &gpio);

    for (int i = 0; i < KEY_NUM; i++) {
        keys[i].state         = KEY_STATE_IDLE;
        keys[i].level         = 0;
        keys[i].last_level    = 0;
        keys[i].press_cnt     = 0;
        keys[i].long_hold_cnt = 0;
    }
}

void Key_Scan(void)
{
    for (uint8_t i = 0; i < KEY_NUM; i++)
    {
        KeyStruct_t *k = &keys[i];
        uint8_t raw = Key_ReadLevel((IndevTypeDef)i);

        // 消抖
        if (raw == k->last_level)
        {
            if (raw == 1)   // 按下方向
            {
                if (k->press_cnt < 0xFFFF) k->press_cnt++;
            }
            else            // 释放方向
            {
                k->press_cnt = 0;
                k->long_hold_cnt = 0;
            }
        }
        else
        {
            k->press_cnt = 0;
            k->long_hold_cnt = 0;
        }
        k->last_level = raw;

        // 稳定则进入状态机
        if (k->press_cnt >= DEBOUNCE_CYCLES)
        {
            k->level = 1;

            if (k->state == KEY_STATE_IDLE)
            {
                k->state = KEY_STATE_PRESSED;
                k->press_cnt = 0;           // 重置计数，准备计数长按时间
            }

            if (k->state == KEY_STATE_PRESSED)
            {
                k->press_cnt++;

                // 到长按阈值的时候 -> 触发长按事件
                if (k->press_cnt >= LONG_PRESS_CYCLES)
                {
                    msg.key   = (IndevTypeDef)i;
                    msg.event = KEY_EVENT_LONG_PRESS;
                    osMessageQueuePut(KeyEventQueueHandle, &msg, 0, 0);
                    WakeUp();   // 唤醒设备

                    k->state = KEY_STATE_LONG_HOLD;
                    k->long_hold_cnt = 0;
                }
            }

            if (k->state == KEY_STATE_LONG_HOLD)
            {
                k->long_hold_cnt++;

                // 长按连续事件触发
                if (k->long_hold_cnt >= LONG_HOLD_INTERVAL)
                {
                    msg.key   = (IndevTypeDef)i;
                    msg.event = KEY_EVENT_LONG_HOLD;
                    osMessageQueuePut(KeyEventQueueHandle, &msg, 0, 0);
                    WakeUp();   // 唤醒设备

                    k->long_hold_cnt = 0;
                }
            }
        }
        // 按键释放
        else if (k->level == 1 && raw == 0)
        {
            // 短按释放 -> 单击事件
            if (k->state == KEY_STATE_PRESSED &&
                k->press_cnt < LONG_PRESS_CYCLES)
            {
                msg.key   = (IndevTypeDef)i;
                msg.event = KEY_EVENT_CLICK;
                osMessageQueuePut(KeyEventQueueHandle, &msg, 0, 0);
                WakeUp();   // 唤醒设备
            }

            // 回到空闲状态
            k->state = KEY_STATE_IDLE;
            k->level = 0;
            k->press_cnt = 0;
            k->long_hold_cnt = 0;
        }
    }
}

void Key_Reset(void)
{
    Key_Init();
}