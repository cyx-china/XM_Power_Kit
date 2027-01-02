/**
******************************************************************************
  * @file           : SerialCoreTask.h
  * @brief          : 上位机通信协议（v2）与任务接口
  * @date           : 2026/11/08
  * @license        : CC-BY-NC-SA 4.0
  ******************************************************************************
  * 帧格式（小端）：
  *   A5 5A | LEN_L LEN_H | CMD | SEQ | DATA[LEN] | CRC_L CRC_H
  *
  *   LEN   : 负载长度，0 ~ PROTO_MAX_PAYLOAD
  *   CRC16 : CCITT-FALSE（poly 0x1021，初值 0xFFFF），覆盖 LEN_H ... DATA 末尾
  *   应答  : CMD 与 SEQ 原样返回；DATA[0] = 状态码（ProtoStatus_t），DATA[1..] 为数据
  *
  * 链路  : USB CDC 与 USART3 蓝牙，两条链路共用同一套帧与命令，
  *         应答总是从请求进来的那条链路发出。
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 雪萌_Xuemeng
  * All rights reserved.
  ******************************************************************************
  */
#ifndef XM_POWER_KIT_SERIAL_H
#define XM_POWER_KIT_SERIAL_H

#include <stdint.h>
#include <stdbool.h>

/* ============================== 链路 ============================== */
typedef enum {
    LINK_USB = 0,       // USB CDC 虚拟串口
    LINK_BT  = 1,       // USART3 蓝牙串口
    LINK_NUM = 2
} LinkId_t;

/* ============================== 帧 ============================== */
#define PROTO_SOF0              0xA5U
#define PROTO_SOF1              0x5AU
#define PROTO_VER               2U

#define PROTO_HDR_SIZE          6U      // A5 5A LEN(2) CMD SEQ
#define PROTO_CRC_SIZE          2U
#define PROTO_MAX_PAYLOAD       512U
#define PROTO_FRAME_MAX         (PROTO_HDR_SIZE + PROTO_MAX_PAYLOAD + PROTO_CRC_SIZE)

/* SYS_INFO 特性位：应用固件支持 DPS 遥测与远程操作命令 */
#define PROTO_FEATURE_DPS       0x0020U
/* SYS_INFO 特性位：应用固件支持 DSO/AWG/DMM/PD 遥测与远程控制命令（0x44-0x4D） */
#define PROTO_FEATURE_APPS      0x0040U
/* SYS_INFO 特性位：支持 DSO 设置/运行控制、暂停帧快照与分段波形读取（0x4E-0x51） */
#define PROTO_FEATURE_REMOTE_EXT 0x0080U

/* DPS 遥测负载（CMD_DPS_TELEM 应答数据，不含状态字节），小端：
 *   [0] version=1  [1] app(AppListType)  [2] mode(0=CV,1=CC)  [3] output_on
 *   [4] fault(DpsFault_t 锁存值)  [5] alert(0 无 / 1..3 保护提示 / 4 DAC 提示)
 *   [6..7] reserved
 *   [8..11] voltage_mv (i32)  [12..15] current_ma (i32)  [16..19] power_mw (i32)
 *   [20..21] target_voltage_mv (u16)  [22..23] target_current_ma (u16)
 *   [24..25] reserved */
#define DPS_TELEM_VERSION       1U
#define DPS_TELEM_SIZE          26U

/* 其余 APP 遥测负载（CMD_*_TELEM 应答数据，不含状态字节），小端：
 * DSO 64B: [0]ver [1]app [2]time_base [3]v_div [4]couple(0DC/1AC)
 *          [5]edge(0上升/1下降) [6]trig_mode(0自动/1单次)
 *          [7]flags(bit0暂停 bit1测量有效 bit2触轨 bit3叠层显示)
 *          [8]timing_valid(bit0 TR bit1 TF bit2 +PW bit3 -PW) [9..11]reserved
 *          [12]freq_hz u32 [16]duty_pct_x100 u32 [20]vpp_mv i32 [24]vmax_mv i32
 *          [28]vmin_mv i32 [32]vavg_mv i32 [36]vrms_mv i32
 *          [40]rise_ns u32 [44]fall_ns u32 [48]pos_width_ns u32 [52]neg_width_ns u32
 *          [56]sample_rate_hz u32 [60..63]reserved
 * AWG 24B: [0]ver [1]app [2]wave(0..13) [3]output_on [4]freq_hz u32
 *          [8]duty_pct u32 [12]amp_mv i32 [16]bias_mv i32 [20..23]reserved
 * DMM 20B: [0]ver [1]app [2]page(0V/1A/2R/3二极管) [3]hold [4]rel_on
 *          [5]res_range(0=2K/1=30K) [6]ol [7]shorted [8..11]value f32 [12..19]reserved
 * PD 24B:  [0]ver [1]app [2]online [3]sel [4]pending [5]status_raw [6..7]reserved
 *          [8]cur_limit_ma u16 [10]pending_mv u16 [12]input_mv i32 [16]input_ma i32
 *          [20]input_mw i32 */
#define DSO_TELEM_VERSION       1U
#define DSO_TELEM_SIZE          64U
#define AWG_TELEM_VERSION       1U
#define AWG_TELEM_SIZE          24U
#define DMM_TELEM_VERSION       1U
#define DMM_TELEM_SIZE          20U
#define PD_TELEM_VERSION        1U
#define PD_TELEM_SIZE           24U

/* 单次文件读写的数据量上限（主机必须遵守） */
#define FS_CHUNK_MAX            432U

/* ============================== 命令 ============================== */
typedef enum {
    CMD_SYS_INFO        = 0x01,     // 设备信息
    CMD_SYS_REBOOT      = 0x02,     // 重启设备
    CMD_SYS_BT_BAUD     = 0x03,     // 设置蓝牙波特率 [u32]
    CMD_APP_SWITCH      = 0x04,     // 切换设备 APP [app: AppListType，不允许 APP_CAL]

    CMD_PARAM_GET       = 0x10,     // 读参数 [kind: 0=当前值 1=默认值]
    CMD_PARAM_SET       = 0x11,     // 写参数 [PARAM_TOTAL_BYTES]

    CMD_FS_LIST         = 0x20,     // 列目录 [len][path][start u16][max u8]
    CMD_FS_READ         = 0x21,     // 读文件 [len][path][offset u32][len u16]
    CMD_FS_WRITE        = 0x22,     // 写文件 [len][path][offset u32][len u16][data]
    CMD_FS_DELETE       = 0x23,     // 删除文件/空目录 [len][path]
    CMD_FS_RENAME       = 0x24,     // 重命名 [len][old][len][new]
    CMD_FS_INFO         = 0x25,     // 容量信息
    CMD_FS_MKDIR        = 0x26,     // 新建目录 [len][path]
    CMD_FS_STAT         = 0x27,     // 文件属性 [len][path]
    CMD_FS_SYNC         = 0x28,     // 刷新图形层文件/字模缓存

    CMD_OTA_INFO        = 0x30,     // 升级状态（包信息、快照、失败计数）
    CMD_OTA_BEGIN       = 0x31,     // 开始上传 [80 字节包头]
    CMD_OTA_DATA        = 0x32,     // 上传一块 [offset u32][data]
    CMD_OTA_COMMIT      = 0x33,     // 校验 + 生成快照 + 写升级请求
    CMD_OTA_ABORT       = 0x34,     // 放弃本次上传
    CMD_OTA_ROLLBACK    = 0x35,     // 回滚到 PREV.BIN
    CMD_OTA_APPLY       = 0x36,     // 维护模式：立刻把 0:/ota/FW.BIN 写进内部 Flash

    CMD_DPS_TELEM       = 0x40,     // 读 DPS 遥测（固定 26 字节，布局见上）
    CMD_DPS_SET_TARGET  = 0x41,     // 设目标 [u16 voltage_mv][u16 current_ma]
    CMD_DPS_SET_OUTPUT  = 0x42,     // 开/关输出 [u8: 0=关 1=开]
    CMD_DPS_CLEAR_ALERT = 0x43,     // 清除保护/DAC 提示（不打开输出）

    CMD_DSO_TELEM       = 0x44,     // 读 DSO 遥测（固定 64 字节，布局见上）
    CMD_AWG_TELEM       = 0x45,     // 读 AWG 遥测（固定 24 字节）
    CMD_AWG_APPLY       = 0x46,     // 应用 AWG 波形与参数 [u8 wave][u16 freq_hz][u8 duty][i16 amp_mv][i16 bias_mv]
    CMD_AWG_OUTPUT      = 0x47,     // 开/关 AWG 输出 [u8 0=关 1=开]
    CMD_DMM_TELEM       = 0x48,     // 读 DMM 遥测（固定 20 字节）
    CMD_DMM_SET         = 0x49,     // 切换 DMM 测量页 [u8 0=V 1=A 2=R 3=二极管]
    CMD_DMM_HOLD        = 0x4A,     // 设置 DMM HOLD [u8 0=关 1=开]
    CMD_DMM_REL         = 0x4B,     // 切换 DMM REL（空负载）
    CMD_PD_TELEM        = 0x4C,     // 读 PD 遥测（固定 24 字节）
    CMD_PD_REQUEST      = 0x4D,     // 请求 PD 电压档 [u8 0=5V 1=9V 2=12V 3=15V 4=20V 5=28V]

    CMD_DSO_SET         = 0x4E,     // 远程设置 DSO [u8 time_base][u8 v_div][u8 couple][u8 edge][u8 trigger_mode]
    CMD_DSO_PAUSE       = 0x4F,     // 暂停/继续 DSO 采样 [u8 0=暂停 1=继续]
    CMD_DSO_SNAP        = 0x50,     // 抓取暂停帧快照（需 DSO 处于暂停/单次完成态），返回 16 字节元数据
    CMD_DSO_WAVE        = 0x51      // 读快照波形 [u16 offset][u16 count]；返回 [u16 total][u16 offset][u16 count][data]
} ProtoCmd_t;

/* ============================== 状态码 ============================== */
typedef enum {
    ST_OK           = 0,
    ST_E_PARAM      = 1,    // 参数错误
    ST_E_FS         = 2,    // 文件系统错误（DATA[1] 为 FRESULT）
    ST_E_NOTFOUND   = 3,    // 文件不存在
    ST_E_TOOBIG     = 4,    // 数据过长
    ST_E_BUSY       = 5,    // 忙
    ST_E_UNSUPPORTED= 6,    // 不支持
    ST_E_CRC        = 7,    // 校验失败
    ST_E_STATE      = 8     // 设备当前 APP 不允许该操作（文件传输/OTA 需在主界面）
} ProtoStatus_t;

/* ============================== 请求帧 ============================== */
typedef struct {
    uint8_t  link;                      // 来源链路 LinkId_t
    uint8_t  cmd;                       // 命令
    uint8_t  seq;                       // 序号（原样返回）
    uint16_t len;                       // 负载长度
    uint8_t  data[PROTO_MAX_PAYLOAD];   // 负载
} ProtoFrame_t;

/* ============================== 小端辅助 ============================== */
static inline uint16_t ser_get_u16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t ser_get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t ser_put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)(v >> 8);
    return 2;
}

static inline uint16_t ser_put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
    return 4;
}

/* ============================== 协议层 SerialProto.c ============================== */
void SerialProto_Feed(LinkId_t link, const uint8_t *data, uint32_t len);   // 可在中断中调用
void SerialProto_Send(LinkId_t link, uint8_t cmd, uint8_t seq,
                      const uint8_t *data, uint16_t len);                  // 仅任务上下文

/* ============================== 链路层 SerialLink.c ============================== */
void     SerialLink_Init(void);
uint16_t SerialLink_Send(LinkId_t link, const uint8_t *data, uint16_t len);
void     SerialLink_UsbRx(const uint8_t *data, uint32_t len);              // USB 中断中调用
uint32_t SerialLink_GetBtBaud(void);
void     SerialLink_SetBtBaud(uint32_t baud);

/* ============================== 文件服务 FileService.c ============================== */
uint8_t  FileService_Handle(const ProtoFrame_t *req, uint8_t *out, uint16_t *out_len);
bool     FileService_GetCapacity(uint32_t *total_kb, uint32_t *free_kb);
void     FileService_InvalidateGfx(void);

/* ============================== 任务 SerialCoreTask.c ============================== */
void Serial_Init(void);

#endif //XM_POWER_KIT_SERIAL_H
