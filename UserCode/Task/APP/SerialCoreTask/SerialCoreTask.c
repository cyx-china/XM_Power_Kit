/**
******************************************************************************
  * @file           : SerialCoreTask.c
  * @brief          : 上位机通信任务（命令分发）
  * @date           : 2026/11/08
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * 链路无关：USB CDC 与 USART3 蓝牙共用同一套帧格式，应答从请求进来的链路返回。
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  ******************************************************************************
  */

#include "SerialCoreTask.h"

#include <math.h>
#include <string.h>

#include "cmsis_os2.h"
#include "ff.h"
#include "os_handles.h"
#include "OtaService.h"
#include "stm32f4xx_hal.h"
#include "UserDefineManage.h"
#include "UserTask.h"
#include "WdtTask.h"
#include "Utils/fs_guard.h"
#include "PID.h"

#define BT_CFG_PATH     "0:/btcfg.bin"
#define BT_CFG_DEFAULT  115200U

/* s_rsp[0] = 状态码，数据从 s_rsp[1] 开始，正好一帧的负载长度 */
static uint8_t s_rsp[PROTO_MAX_PAYLOAD];

/* ============================ 应答辅助 ============================ */
static void Serial_ReplyStatus(const ProtoFrame_t *req, uint8_t status, uint16_t data_len) {
    s_rsp[0] = status;
    SerialProto_Send((LinkId_t)req->link, req->cmd, req->seq, s_rsp, (uint16_t)(data_len + 1U));
}

/* ============================ 蓝牙波特率配置 ============================ */
static void bt_cfg_load(void) {
    FIL   fil;
    UINT  br = 0U;
    uint8_t buf[4];

    (void) FsGuard_Take();
    if (f_open(&fil, BT_CFG_PATH, FA_READ) != FR_OK) {
        FsGuard_Give();
        return;
    }
    FRESULT fr = f_read(&fil, buf, 4U, &br);
    (void)f_close(&fil);
    FsGuard_Give();
    if (fr != FR_OK || br != 4U) {
        return;
    }
    uint32_t baud = ser_get_u32(buf);
    if (baud >= 1200U && baud <= 921600U) {
        SerialLink_SetBtBaud(baud);
    }
}

static void bt_cfg_save(uint32_t baud) {
    FIL   fil;
    UINT  bw = 0U;
    uint8_t buf[4];

    (void) FsGuard_Take();
    if (f_open(&fil, BT_CFG_PATH, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
        FsGuard_Give();
        return;
    }
    (void)ser_put_u32(buf, baud);
    (void)f_write(&fil, buf, 4U, &bw);
    (void)f_close(&fil);
    FsGuard_Give();
}

/* ============================ 命令：设备信息 ============================ */
static void Serial_HandleSysInfo(const ProtoFrame_t *req) {
    uint8_t *p = &s_rsp[1];
    uint16_t i = 0U;

    const char *ver = SYS_VERSION_CODE;
    uint16_t    vl  = (uint16_t)strlen(ver);
    if (vl > 40U) {
        vl = 40U;
    }

    p[i++] = (uint8_t)PROTO_VER;
    p[i++] = (uint8_t)vl;
    memcpy(&p[i], ver, vl);
    i = (uint16_t)(i + vl);

    p[i++] = (uint8_t)Param_Number;
    i = (uint16_t)(i + ser_put_u16(&p[i], (uint16_t)PARAM_TOTAL_BYTES));
    i = (uint16_t)(i + ser_put_u16(&p[i], 0x000FU | PROTO_FEATURE_DPS | PROTO_FEATURE_APPS |
                                     PROTO_FEATURE_REMOTE_EXT)); // USB/BT/FS/OTA + DPS/APP/DSO 扩展远程命令
    i = (uint16_t)(i + ser_put_u32(&p[i], SerialLink_GetBtBaud()));

    uint32_t total_kb = 0U;
    uint32_t free_kb  = 0U;
    (void)FileService_GetCapacity(&total_kb, &free_kb);
    i = (uint16_t)(i + ser_put_u32(&p[i], total_kb));
    i = (uint16_t)(i + ser_put_u32(&p[i], free_kb));

    Serial_ReplyStatus(req, ST_OK, i);
}

/* ============================ 命令：参数读写 ============================ */
static void Serial_HandleParam(const ProtoFrame_t *req) {
    uint8_t *p = &s_rsp[1];

    if (req->cmd == CMD_PARAM_GET) {
        if (req->len < 1U) {
            Serial_ReplyStatus(req, ST_E_PARAM, 0U);
            return;
        }
        HAL_StatusTypeDef ret = (req->data[0] == 1U)
                                ? Process_Default_Data(p)
                                : Process_Current_Data(p);
        if (ret != HAL_OK) {
            Serial_ReplyStatus(req, ST_E_FS, 0U);
            return;
        }
        Serial_ReplyStatus(req, ST_OK, (uint16_t)PARAM_TOTAL_BYTES);
        return;
    }

    /* CMD_PARAM_SET */
    if (req->len != (uint16_t)PARAM_TOTAL_BYTES) {
        Serial_ReplyStatus(req, ST_E_PARAM, 0U);
        return;
    }
    if (Write_Current_Data((uint8_t *)req->data, PARAM_TOTAL_BYTES) != HAL_OK) {
        Serial_ReplyStatus(req, ST_E_FS, 0U);
        return;
    }
    (void)UserParam_LoadAllValues();
    Serial_ReplyStatus(req, ST_OK, 0U);
}

/* ============================ 命令：设备 APP 切换 ============================ */
static void Serial_HandleAppSwitch(const ProtoFrame_t *req) {
    if (req->len < 1U) {
        Serial_ReplyStatus(req, ST_E_PARAM, 0U);
        return;
    }
    uint8_t app = req->data[0];
    /* 只允许首页与五个用户 APP；校准 APP 不在远程可切换范围内 */
    if (app < (uint8_t)APP_HOME || app > (uint8_t)APP_PD) {
        Serial_ReplyStatus(req, ST_E_PARAM, 0U);
        return;
    }
    if (RunningApp == (AppListType)app) {
        Serial_ReplyStatus(req, ST_OK, 0U);     // 已在目标 APP：不重复投递，避免 APP 被复位
        return;
    }
    if (RunningApp == APP_NONE) {
        Serial_ReplyStatus(req, ST_E_BUSY, 0U);
        return;
    }
    AppListType target = (AppListType)app;
    if (osMessageQueuePut(AppSwitchQueueHandle, &target, 0U, 10U) != osOK) {
        Serial_ReplyStatus(req, ST_E_BUSY, 0U);
        return;
    }
    Serial_ReplyStatus(req, ST_OK, 0U);
}

/* ============================ 命令：DPS 遥测与远程操作 ============================ */
static int32_t Serial_Milli(float value) {
    return (int32_t)lroundf(value * 1000.0f);
}

static uint16_t Serial_TargetMilli(float value) {
    float m = value * 1000.0f;
    if (m < 0.0f) {
        return 0U;
    }
    if (m > 65535.0f) {
        return 65535U;
    }
    return (uint16_t)lroundf(m);
}

static void Serial_HandleDps(const ProtoFrame_t *req) {
    uint8_t *p = &s_rsp[1];

    switch (req->cmd) {
        case CMD_DPS_TELEM: {
            DpsRemoteStatus_t st;
            DPS_Remote_GetStatus(&st);
            memset(p, 0, DPS_TELEM_SIZE);
            p[0] = (uint8_t)DPS_TELEM_VERSION;
            p[1] = st.app;
            p[2] = st.mode;
            p[3] = st.output_on;
            p[4] = st.fault;
            p[5] = st.alert;
            (void)ser_put_u32(&p[8],  (uint32_t)Serial_Milli(st.voltage));
            (void)ser_put_u32(&p[12], (uint32_t)Serial_Milli(st.current));
            (void)ser_put_u32(&p[16], (uint32_t)Serial_Milli(st.power));
            (void)ser_put_u16(&p[20], Serial_TargetMilli(st.target_voltage));
            (void)ser_put_u16(&p[22], Serial_TargetMilli(st.target_current));
            Serial_ReplyStatus(req, ST_OK, DPS_TELEM_SIZE);
            break;
        }

        case CMD_DPS_SET_TARGET: {
            if (req->len < 4U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            uint16_t mv = ser_get_u16(&req->data[0]);
            uint16_t ma = ser_get_u16(&req->data[2]);
            if (mv < 1000U || mv > 36000U || ma < 100U || ma > 10000U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_POWER) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            bool ok = DPS_Remote_SetTarget((float)mv / 1000.0f, (float)ma / 1000.0f);
            Serial_ReplyStatus(req, ok ? ST_OK : ST_E_BUSY, 0U);
            break;
        }

        case CMD_DPS_SET_OUTPUT: {
            if (req->len < 1U || req->data[0] > 1U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_POWER) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            bool ok = DPS_Remote_SetOutput(req->data[0] != 0U);
            Serial_ReplyStatus(req, ok ? ST_OK : ST_E_BUSY, 0U);
            break;
        }

        case CMD_DPS_CLEAR_ALERT:
            if (RunningApp != APP_POWER) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DPS_Remote_ClearAlert() ? ST_OK : ST_E_BUSY, 0U);
            break;

        default:
            Serial_ReplyStatus(req, ST_E_UNSUPPORTED, 0U);
            break;
    }
}

/* ============================ 命令：DSO/AWG/DMM/PD 遥测与远程控制 ============================ */
static void Serial_HandleApps(const ProtoFrame_t *req) {
    uint8_t *p = &s_rsp[1];

    switch (req->cmd) {
        case CMD_DSO_TELEM: {
            DsoRemoteStatus_t st;
            DSO_Remote_GetStatus(&st);
            memset(p, 0, DSO_TELEM_SIZE);
            p[0] = (uint8_t) DSO_TELEM_VERSION;
            p[1] = st.app;
            p[2] = st.time_base;
            p[3] = st.v_div;
            p[4] = st.couple;
            p[5] = st.edge;
            p[6] = st.trigger_mode;
            p[7] = st.flags;
            p[8] = st.timing_valid;
            (void) ser_put_u32(&p[12], st.freq_hz);
            (void) ser_put_u32(&p[16], st.duty_pct_x100);
            (void) ser_put_u32(&p[20], (uint32_t) st.vpp_mv);
            (void) ser_put_u32(&p[24], (uint32_t) st.vmax_mv);
            (void) ser_put_u32(&p[28], (uint32_t) st.vmin_mv);
            (void) ser_put_u32(&p[32], (uint32_t) st.vavg_mv);
            (void) ser_put_u32(&p[36], (uint32_t) st.vrms_mv);
            (void) ser_put_u32(&p[40], st.rise_time_ns);
            (void) ser_put_u32(&p[44], st.fall_time_ns);
            (void) ser_put_u32(&p[48], st.pos_width_ns);
            (void) ser_put_u32(&p[52], st.neg_width_ns);
            (void) ser_put_u32(&p[56], st.sample_rate_hz);
            Serial_ReplyStatus(req, ST_OK, DSO_TELEM_SIZE);
            break;
        }

        case CMD_AWG_TELEM: {
            AwgRemoteStatus_t st;
            AWG_Remote_GetStatus(&st);
            memset(p, 0, AWG_TELEM_SIZE);
            p[0] = (uint8_t) AWG_TELEM_VERSION;
            p[1] = st.app;
            p[2] = st.wave;
            p[3] = st.output_on;
            (void) ser_put_u32(&p[4], st.freq_hz);
            (void) ser_put_u32(&p[8], st.duty_pct);
            (void) ser_put_u32(&p[12], (uint32_t) st.amp_mv);
            (void) ser_put_u32(&p[16], (uint32_t) st.bias_mv);
            Serial_ReplyStatus(req, ST_OK, AWG_TELEM_SIZE);
            break;
        }

        case CMD_AWG_APPLY: {
            if (req->len < 8U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            uint8_t wave = req->data[0];
            uint16_t freq = ser_get_u16(&req->data[1]);
            uint8_t duty = req->data[3];
            int16_t amp_mv = (int16_t) ser_get_u16(&req->data[4]);
            int16_t bias_mv = (int16_t) ser_get_u16(&req->data[6]);
            if (wave >= 14U || freq < 10U || freq > 50000U || duty < 1U || duty > 100U ||
                amp_mv < 0 || amp_mv > 4950 || bias_mv < -4950 || bias_mv > 4950) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_AWG) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            bool ok = AWG_Remote_Apply(wave, freq, duty, amp_mv, bias_mv);
            Serial_ReplyStatus(req, ok ? ST_OK : ST_E_BUSY, 0U);
            break;
        }

        case CMD_AWG_OUTPUT:
            if (req->len < 1U || req->data[0] > 1U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_AWG) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, AWG_Remote_SetOutput(req->data[0] != 0U) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DMM_TELEM: {
            DmmRemoteStatus_t st;
            DMM_Remote_GetStatus(&st);
            memset(p, 0, DMM_TELEM_SIZE);
            p[0] = (uint8_t) DMM_TELEM_VERSION;
            p[1] = st.app;
            p[2] = st.page;
            p[3] = st.hold;
            p[4] = st.rel_on;
            p[5] = st.res_range;
            p[6] = st.ol;
            p[7] = st.shorted;
            memcpy(&p[8], &st.value, sizeof(float));
            Serial_ReplyStatus(req, ST_OK, DMM_TELEM_SIZE);
            break;
        }

        case CMD_DMM_SET:
            if (req->len < 1U || req->data[0] >= 4U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_DMM) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DMM_Remote_SetPage(req->data[0]) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DMM_HOLD:
            if (req->len < 1U || req->data[0] > 1U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_DMM) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DMM_Remote_SetHold(req->data[0] != 0U) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DMM_REL:
            if (RunningApp != APP_DMM) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DMM_Remote_ToggleRel() ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_PD_TELEM: {
            PdRemoteStatus_t st;
            PD_Remote_GetStatus(&st);
            memset(p, 0, PD_TELEM_SIZE);
            p[0] = (uint8_t) PD_TELEM_VERSION;
            p[1] = st.app;
            p[2] = st.online;
            p[3] = st.sel;
            p[4] = st.pending;
            p[5] = st.status_raw;
            (void) ser_put_u16(&p[8], st.cur_limit_ma);
            (void) ser_put_u16(&p[10], st.pending_mv);
            (void) ser_put_u32(&p[12], (uint32_t) st.input_voltage_mv);
            (void) ser_put_u32(&p[16], (uint32_t) st.input_current_ma);
            (void) ser_put_u32(&p[20], (uint32_t) st.input_power_mw);
            Serial_ReplyStatus(req, ST_OK, PD_TELEM_SIZE);
            break;
        }

        case CMD_PD_REQUEST:
            if (req->len < 1U || req->data[0] >= 6U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_PD) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, PD_Remote_Request(req->data[0]) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DSO_SET:
            if (req->len < 5U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_DSO) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DSO_Remote_SetSettings(req->data[0], req->data[1],
                                                           req->data[2], req->data[3],
                                                           req->data[4]) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DSO_PAUSE:
            if (req->len < 1U || req->data[0] > 1U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_DSO) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            Serial_ReplyStatus(req, DSO_Remote_SetPaused(req->data[0] != 0U) ? ST_OK : ST_E_BUSY, 0U);
            break;

        case CMD_DSO_SNAP: {
            DsoRemoteFrameInfo_t fi;
            DsoRemoteStatus_t st;
            if (RunningApp != APP_DSO) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            DSO_Remote_GetStatus(&st);
            if ((st.flags & 0x01U) == 0U) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);       // 运行中不允许抓帧
                break;
            }
            if (!DSO_Remote_CaptureFrame(&fi)) {
                Serial_ReplyStatus(req, ST_E_BUSY, 0U);
                break;
            }
            memset(p, 0, 16);
            p[0] = 1U;                                  // 快照布局版本
            p[1] = fi.time_base;
            p[2] = fi.v_div;
            p[3] = fi.couple;
            p[4] = fi.edge;
            p[5] = fi.trigger_mode;
            p[6] = fi.flags;
            (void) ser_put_u16(&p[8], fi.total);
            (void) ser_put_u32(&p[10], fi.sample_rate_hz);
            Serial_ReplyStatus(req, ST_OK, 16U);
            break;
        }

        case CMD_DSO_WAVE: {
            if (req->len < 4U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            if (RunningApp != APP_DSO) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            uint16_t offset = ser_get_u16(&req->data[0]);
            uint16_t count = ser_get_u16(&req->data[2]);
            if (count == 0U || count > 400U || offset >= DSO_REMOTE_WAVE_POINTS ||
                (uint32_t) offset + count > DSO_REMOTE_WAVE_POINTS) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            uint16_t got = DSO_Remote_ReadFrame(offset, &p[4], count);
            if (got == 0U) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);   // 尚未抓取暂停帧快照
                break;
            }
            (void) ser_put_u16(&p[0], (uint16_t) DSO_REMOTE_WAVE_POINTS);
            (void) ser_put_u16(&p[2], offset);
            // p[4..] 已是采样点；总长 = total/offset/count 6 字节 + 数据
            // 布局：p[4..5] 需要放 count，所以先移动数据 2 字节。
            memmove(&p[6], &p[4], got);
            (void) ser_put_u16(&p[4], got);
            Serial_ReplyStatus(req, ST_OK, (uint16_t) (6U + got));
            break;
        }
        default:
            Serial_ReplyStatus(req, ST_E_UNSUPPORTED, 0U);
            break;
    }
}

/* 文件传输与固件更新只允许在设备主界面发起（固件侧兜底，上位机也会先行提示）。 */
static bool Serial_NeedsHomeApp(uint8_t cmd) {
    switch (cmd) {
        case CMD_FS_READ:
        case CMD_FS_WRITE:
        case CMD_FS_DELETE:
        case CMD_FS_RENAME:
        case CMD_FS_MKDIR:
        case CMD_OTA_BEGIN:
        case CMD_OTA_DATA:
        case CMD_OTA_COMMIT:
        case CMD_OTA_ROLLBACK:
            return true;
        default:
            return false;
    }
}

/* ============================ 命令分发 ============================ */
static void Serial_Handle(const ProtoFrame_t *req) {
    switch (req->cmd) {
        case CMD_SYS_INFO:
            Serial_HandleSysInfo(req);
            break;

        case CMD_APP_SWITCH:
            Serial_HandleAppSwitch(req);
            break;

        case CMD_SYS_REBOOT:
            Serial_ReplyStatus(req, ST_OK, 0U);
            osDelay(100U);
            NVIC_SystemReset();
            break;

        case CMD_SYS_BT_BAUD: {
            if (req->len < 4U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            uint32_t baud = ser_get_u32(req->data);
            if (baud < 1200U || baud > 921600U) {
                Serial_ReplyStatus(req, ST_E_PARAM, 0U);
                break;
            }
            Serial_ReplyStatus(req, ST_OK, 0U);       // 先应答，再切换波特率
            osDelay(50U);
            bt_cfg_save(baud);
            SerialLink_SetBtBaud(baud);
            break;
        }

        case CMD_PARAM_GET:
        case CMD_PARAM_SET:
            (void) FsGuard_Take();      /* 参数读写会碰 uparam.bin (P0-02) */
            Serial_HandleParam(req);
            FsGuard_Give();
            break;

        case CMD_FS_LIST:
        case CMD_FS_READ:
        case CMD_FS_WRITE:
        case CMD_FS_DELETE:
        case CMD_FS_RENAME:
        case CMD_FS_MKDIR:
        case CMD_FS_STAT:
        case CMD_FS_INFO:
        case CMD_FS_SYNC: {
            uint16_t dlen = 0U;
            uint8_t  st;
            if (Serial_NeedsHomeApp(req->cmd) && RunningApp != APP_HOME) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            /* 文件服务的 "open -> read/write -> close" 序列与参数、图形层共用一把锁 (P0-02) */
            (void) FsGuard_Take();
            st = FileService_Handle(req, &s_rsp[1], &dlen);
            FsGuard_Give();
            Serial_ReplyStatus(req, st, dlen);
            break;
        }

        case CMD_OTA_INFO:
        case CMD_OTA_BEGIN:
        case CMD_OTA_DATA:
        case CMD_OTA_COMMIT:
        case CMD_OTA_ABORT:
        case CMD_OTA_ROLLBACK: {
            uint16_t dlen = 0U;
            uint8_t  st;
            if (Serial_NeedsHomeApp(req->cmd) && RunningApp != APP_HOME) {
                Serial_ReplyStatus(req, ST_E_STATE, 0U);
                break;
            }
            /* OTA 读写固件文件期间不能被别的任务的 f_* 插进来 (P0-02) */
            (void) FsGuard_Take();
            st = Ota_Handle(req, &s_rsp[1], &dlen);
            FsGuard_Give();
            Serial_ReplyStatus(req, st, dlen);
            break;
        }

        case CMD_DPS_TELEM:
        case CMD_DPS_SET_TARGET:
        case CMD_DPS_SET_OUTPUT:
        case CMD_DPS_CLEAR_ALERT:
            Serial_HandleDps(req);
            break;

        case CMD_DSO_TELEM:
        case CMD_AWG_TELEM:
        case CMD_AWG_APPLY:
        case CMD_AWG_OUTPUT:
        case CMD_DMM_TELEM:
        case CMD_DMM_SET:
        case CMD_DMM_HOLD:
        case CMD_DMM_REL:
        case CMD_PD_TELEM:
        case CMD_PD_REQUEST:
        case CMD_DSO_SET:
        case CMD_DSO_PAUSE:
        case CMD_DSO_SNAP:
        case CMD_DSO_WAVE:
            Serial_HandleApps(req);
            break;

        default:
            Serial_ReplyStatus(req, ST_E_UNSUPPORTED, 0U);
            break;
    }
}

/* 应答发完再复位，保证主机能收到 COMMIT / ROLLBACK 的 OK */
static void Serial_RebootIfPending(void) {
    if (!Ota_RebootPending()) {
        return;
    }
    osDelay(500U);
    NVIC_SystemReset();
}

/* ============================ 初始化 / 任务 ============================ */
void Serial_Init(void) {
    bt_cfg_load();              // 需在 f_mount 之后调用
    SerialLink_Init();
}

void Start_SerialCoreTask(void const * argument) {
    (void)argument;
    static ProtoFrame_t s_req;      // 519 字节，放静态区，省任务栈

    for (;;) {
        if (osMessageQueueGet(SerialReqQueueHandle, &s_req, NULL, osWaitForever) != osOK) {
            continue;
        }
        Wdt_Kick(WDT_SERIAL);   // 只记录不判定：事件驱动，空闲时阻塞在队列上
        Serial_Handle(&s_req);
        Serial_RebootIfPending();
    }
}
