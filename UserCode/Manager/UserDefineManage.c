/*
 * 这个文件很重要，它专门用来管理用户自定义的项目
 * 实际的值会存储在外置的flash中，所以请务必确保您使用的是W25Q256或着更大容量的设备，以免寻址异常而无法正常存储自定义数据
 * 同时配套有修改指定参数的函数
 */
#include "UserDefineManage.h"
#include "stm32f4xx_hal.h"
#include "UserTask.h"
#include "os_handles.h"
#include "freertos_os2.h"
#include "ff.h"  // FATFS核心头文件
#include "cmsis_os2.h"
#include <math.h>
#include "Utils/fs_guard.h"

// -------------------------- 全局变量定义 --------------------------
// 用户自定义参数默认值表
const UserParamType_t UserParamDefault = {
    // 数控电源APP - 校准参数
    .DPS_Voltage_Original        = 0,          // 电压原点
    .DPS_Voltage_Factor          = 12.00f,     // 电阻分压比，默认是12
    .DPS_Voltage_DAC_Coefficient = -102.09f,   // DAC系数默认值
    .DPS_Voltage_DAC_Constant    = 4072.2f,    // DAC常数项默认值
    .DPS_Current_Original        = 0,          // 电流原点
    .DPS_Current_Factor          = 4.0f,       // 用于确定I = U * K中K的值;K = 1 / 电阻R / TP181放大倍率
    // 数控电源APP - PID参数
    .DPS_Loop_P                  = 40.0f,      // CC模式下，PID的P参数
    .DPS_Loop_I                  = 30.0f,      // I参数
    .DPS_Loop_D                  = 2.0f,       // D参数
    // 数控电源APP - 快速设置
    .DPS_Fs_Voltage_1            = 4.2f,       // 快捷设置1的电压
    .DPS_Fs_Current_1            = 1.0f,       // 电流1
    .DPS_Fs_Voltage_2            = 5.0f,       // 快捷设置2的电压
    .DPS_Fs_Current_2            = 2.0f,       // 电流2
    .DPS_Fs_Voltage_3            = 12.0f,      // 快捷设置3的电压
    .DPS_Fs_Current_3            = 3.0f,       // 电流3
    .DPS_Fs_Voltage_4            = 24.0f,      // 快捷设置4的电压
    .DPS_Fs_Current_4            = 3.0f,       // 电流4
    .DPS_Fs_Voltage_5            = 36.0f,      // 快捷设置5的电压
    .DPS_Fs_Current_5            = 10.0f,      // 电流5
    // 数控电源APP - 杂项
    .DPS_Fan_Start               = 40,         // 风扇启转温度，只支持整数
    // 示波器APP - 校准参数
    .OSC_Original                = 0,          // 示波器电压原点，正常是1.65V，这里表值的偏移
    .OSC_Original_X2             = 0,          // 示波器X2档电压原点 新增
    .OSC_Original_X4             = 0,          // 示波器X4档电压原点 新增
    .OSC_Original_X8             = 0,          // 示波器X8档电压原点 新增
    .OSC_Original_X16            = 0,          // 示波器X16档电压原点 新增
    .OSC_Original_X32            = 0,          // 示波器X32档电压原点 新增
    .OSC_Original_X64            = 0,          // 示波器X64档电压原点 新增
    .OSC_Original_X128           = 0,          // 示波器X128档电压原点 新增
    .OSC_Factor                  = 5.0f,       // 示波器5倍降压的降压比例
    .OSC_AMP_X2                  = 2.0f,       // 程控放大器倍率
    .OSC_AMP_X4                  = 4.0f,       // 程控放大器倍率
    .OSC_AMP_X8                  = 8.0f,       // 程控放大器倍率
    .OSC_AMP_X16                 = 16.0f,      // 程控放大器倍率
    .OSC_AMP_X32                 = 32.0f,      // 程控放大器倍率
    .OSC_AMP_X64                 = 64.0f,      // 程控放大器倍率
    .OSC_AMP_X128                = 128.0f,     // 程控放大器倍率   // 暂不开放
    // 信号发生器APP - 校准参数
    .DDS_Original                = 0,          // 波形发生器电压原点
    .DDS_Factor                  = 3.0f,       // 波形发生器放大倍数
    // 万用表APP - 电压表校准参数
    .DMM_Voltage_Original        = 0,          // 万用表电压档电压原点
    .DMM_Voltage_Factor_B        = 22.36f,     // 差分放大器黑表笔的分压倍率，即实际电压 = ADC电压 * DMM_Voltage_Factor_B (47K+2.2k分压)
    .DMM_Voltage_Factor_R        = 22.36f,     // 红表笔的分压倍率
    // 万用表APP - 电流表校准参数
    .DMM_Current_Original        = 0,          // 电流表电流零点
    .DMM_Current_Factor          = 1.33f,      // 用于确定I = U * K中K的值;K = 1 / 电阻R / TP181放大倍率
    // 万用表APP - 电阻表校准参数
    .DMM_Res_R200_Original       = 0,          // 200Ω输出零点
    .DMM_Res_R200_Voltage        = 3.3f,       // 200Ω空载电压
    .DMM_Res_R200                = 200.0f,     // 200Ω基准电阻
    .DMM_Res_R2K_Original        = 0,          // 2KΩ输出零点
    .DMM_Res_R2K_Voltage         = 2.7f,       // 2KΩ空载电压
    .DMM_Res_R2K                 = 2000.0f,    // 2KΩ基准电阻
    // 其他配置
    .Screen_Brightness    = 100,        // 屏幕启动亮度亮度，值10~100，免得有呆子搞个0下去屏幕都看不清
    .Screen_Sleeptime     = 0,          // 休眠时间           (uint16_t)  0~3600 s
    .Screen_ShowFlip      = 0,          // 显示翻转           (uint16_t)  0/1
    .Beezer_Volume        = 100,        // 蜂鸣器音量，这个基本不用改，蜂鸣器又不吵
    .Beezer_Time          = 1,          // 蜂鸣时常，注意，实际时常是10 * 此值 ms，也不必改太，10ms足够了
    .Fan_Enable           = 1,          // 是否启用风扇        (uint16_t)  0/1
    .Fan_StartTemperature  = 40,         // 风扇启转温度        (uint16_t)  20~50
    .Fan_FullTemperature  = 60,         // 风扇满速温度        (uint16_t)  45~80
    .Screen_Rotate180     = 0,          // 屏幕旋转 180°       (uint16_t)  0/1
    .DDS_SwapDac          = 0,          // DAC 输出交换，山寨 MCU 下波形反相时打开  (uint16_t)  0/1
    .Screen_FlipHorizontal = 0,         // 屏幕左右翻转，面板本身左右镜像时打开      (uint16_t)  0/1
    .DPS_Current_Zero_K   = 0.0f,       // 电流零点-电压斜率，0 表示不做补偿（需跑一次校准）
    .DPS_Current_Zero_B   = 0.0f,       // 电流零点-电压截距
};

// 实际参数值结构体
UserParamType_t UserParam = {0};


// -------------------------- 参数描述表 --------------------------
// 参数描述结构体：存储每个参数的长度、默认值指针、当前值指针
typedef struct {
    uint8_t data_len;          // 数据长度：2字节(int16_t/uint16_t) 或 4字节(float)
    const void *default_ptr;   // 指向默认值结构体成员的指针
    void *current_ptr;         // 指向当前值结构体成员的指针
} ParamDesc_t;

// 按UserParamType_e枚举顺序排列的参数描述表（严格同步枚举，移除旧项，添加新项）
static const ParamDesc_t param_desc_table[Param_Number] = {
    // 数控电源APP - 校准参数
    {2, &UserParamDefault.DPS_Voltage_Original,        &UserParam.DPS_Voltage_Original},
    {4, &UserParamDefault.DPS_Voltage_Factor,          &UserParam.DPS_Voltage_Factor},
    {4, &UserParamDefault.DPS_Voltage_DAC_Coefficient, &UserParam.DPS_Voltage_DAC_Coefficient},
    {4, &UserParamDefault.DPS_Voltage_DAC_Constant,    &UserParam.DPS_Voltage_DAC_Constant},
    {2, &UserParamDefault.DPS_Current_Original,        &UserParam.DPS_Current_Original},
    {4, &UserParamDefault.DPS_Current_Factor,          &UserParam.DPS_Current_Factor},
    {4, &UserParamDefault.DPS_Loop_P,                  &UserParam.DPS_Loop_P},
    {4, &UserParamDefault.DPS_Loop_I,                  &UserParam.DPS_Loop_I},
    {4, &UserParamDefault.DPS_Loop_D,                  &UserParam.DPS_Loop_D},
    {4, &UserParamDefault.DPS_Fs_Voltage_1,            &UserParam.DPS_Fs_Voltage_1},
    {4, &UserParamDefault.DPS_Fs_Current_1,            &UserParam.DPS_Fs_Current_1},
    {4, &UserParamDefault.DPS_Fs_Voltage_2,            &UserParam.DPS_Fs_Voltage_2},
    {4, &UserParamDefault.DPS_Fs_Current_2,            &UserParam.DPS_Fs_Current_2},
    {4, &UserParamDefault.DPS_Fs_Voltage_3,            &UserParam.DPS_Fs_Voltage_3},
    {4, &UserParamDefault.DPS_Fs_Current_3,            &UserParam.DPS_Fs_Current_3},
    {4, &UserParamDefault.DPS_Fs_Voltage_4,            &UserParam.DPS_Fs_Voltage_4},
    {4, &UserParamDefault.DPS_Fs_Current_4,            &UserParam.DPS_Fs_Current_4},
    {4, &UserParamDefault.DPS_Fs_Voltage_5,            &UserParam.DPS_Fs_Voltage_5},
    {4, &UserParamDefault.DPS_Fs_Current_5,            &UserParam.DPS_Fs_Current_5},
    {2, &UserParamDefault.DPS_Fan_Start,               &UserParam.DPS_Fan_Start},
    // 示波器APP - 校准参数
    {2, &UserParamDefault.OSC_Original,                &UserParam.OSC_Original},
    {2, &UserParamDefault.OSC_Original_X2,             &UserParam.OSC_Original_X2},    
    {2, &UserParamDefault.OSC_Original_X4,             &UserParam.OSC_Original_X4},    
    {2, &UserParamDefault.OSC_Original_X8,             &UserParam.OSC_Original_X8},    
    {2, &UserParamDefault.OSC_Original_X16,            &UserParam.OSC_Original_X16},   
    {2, &UserParamDefault.OSC_Original_X32,            &UserParam.OSC_Original_X32},   
    {2, &UserParamDefault.OSC_Original_X64,            &UserParam.OSC_Original_X64},   
    {2, &UserParamDefault.OSC_Original_X128,           &UserParam.OSC_Original_X128},  
    {4, &UserParamDefault.OSC_Factor,                  &UserParam.OSC_Factor},
    {4, &UserParamDefault.OSC_AMP_X2,                  &UserParam.OSC_AMP_X2},
    {4, &UserParamDefault.OSC_AMP_X4,                  &UserParam.OSC_AMP_X4},
    {4, &UserParamDefault.OSC_AMP_X8,                  &UserParam.OSC_AMP_X8},
    {4, &UserParamDefault.OSC_AMP_X16,                 &UserParam.OSC_AMP_X16},
    {4, &UserParamDefault.OSC_AMP_X32,                 &UserParam.OSC_AMP_X32},
    {4, &UserParamDefault.OSC_AMP_X64,                 &UserParam.OSC_AMP_X64},
    {4, &UserParamDefault.OSC_AMP_X128,                &UserParam.OSC_AMP_X128},
    // 信号发生器APP - 校准参数
    {2, &UserParamDefault.DDS_Original,                &UserParam.DDS_Original},
    {4, &UserParamDefault.DDS_Factor,                  &UserParam.DDS_Factor},
    // 万用表APP - 电压表校准参数
    {2, &UserParamDefault.DMM_Voltage_Original,        &UserParam.DMM_Voltage_Original},
    {4, &UserParamDefault.DMM_Voltage_Factor_B,        &UserParam.DMM_Voltage_Factor_B},
    {4, &UserParamDefault.DMM_Voltage_Factor_R,        &UserParam.DMM_Voltage_Factor_R},
    // 万用表APP - 电流表校准参数
    {2, &UserParamDefault.DMM_Current_Original,        &UserParam.DMM_Current_Original},
    {4, &UserParamDefault.DMM_Current_Factor,          &UserParam.DMM_Current_Factor},
    // 万用表APP - 电阻表校准参数
    {2, &UserParamDefault.DMM_Res_R200_Original,       &UserParam.DMM_Res_R200_Original},
    {4, &UserParamDefault.DMM_Res_R200_Voltage,        &UserParam.DMM_Res_R200_Voltage},
    {4, &UserParamDefault.DMM_Res_R200,                &UserParam.DMM_Res_R200},
    {2, &UserParamDefault.DMM_Res_R2K_Original,        &UserParam.DMM_Res_R2K_Original},
    {4, &UserParamDefault.DMM_Res_R2K_Voltage,         &UserParam.DMM_Res_R2K_Voltage},
    {4, &UserParamDefault.DMM_Res_R2K,                 &UserParam.DMM_Res_R2K},
    // 其他配置
    {2, &UserParamDefault.Screen_Brightness,           &UserParam.Screen_Brightness},
    {2, &UserParamDefault.Screen_Sleeptime,            &UserParam.Screen_Sleeptime},
    {2, &UserParamDefault.Screen_ShowFlip,             &UserParam.Screen_ShowFlip},
    {2, &UserParamDefault.Beezer_Volume,               &UserParam.Beezer_Volume},
    {2, &UserParamDefault.Beezer_Time,                 &UserParam.Beezer_Time},
    {2, &UserParamDefault.Fan_Enable,                  &UserParam.Fan_Enable},
    {2, &UserParamDefault.Fan_StartTemperature,         &UserParam.Fan_StartTemperature},
    {2, &UserParamDefault.Fan_FullTemperature,          &UserParam.Fan_FullTemperature},
    {2, &UserParamDefault.Screen_Rotate180,             &UserParam.Screen_Rotate180},
    {2, &UserParamDefault.DDS_SwapDac,                  &UserParam.DDS_SwapDac},
    {2, &UserParamDefault.Screen_FlipHorizontal,        &UserParam.Screen_FlipHorizontal},
    {4, &UserParamDefault.DPS_Current_Zero_K,           &UserParam.DPS_Current_Zero_K},
    {4, &UserParamDefault.DPS_Current_Zero_B,           &UserParam.DPS_Current_Zero_B},
};

// 最后一个校准类参数（含它在内的 0..该值 都算校准参数，恢复默认校准时只重置这一段）
#define PARAM_LAST_CALIBRATION      ((uint32_t) DMM_Res_R2K)

// -------------------------- 核心函数实现 --------------------------
/*
 * 参数备份文件 uparam.bin 的访问保护（P0-02）
 *
 * "open -> lseek -> write -> close" 这一整段必须原子完成，否则其它模块的 f_open
 * 会插进来把 FIL 对象与共享的字节计数改掉。FATFS 的 FF_FS_REENTRANT 只保证单次
 * f_* 调用互斥，保证不了多步序列，所以这里统一走 FsGuard（递归互斥量，与图形层、
 * 串口文件服务共用同一把锁，见 Utils/fs_guard.h）。
 *
 * 注意：不能用 Flash_Mutex 来保护——FATFS/diskio.c 的底层读写内部也会获取 Flash_Mutex
 *      （非递归互斥量），在外层再获取会立刻自锁。
 * 因此这里用一个专门的递归互斥量，内部实现统一走 *_NoLock 版本，加锁只发生在公开包装里。
 */
static void Param_Lock(void)
{
    (void) FsGuard_Take();
}

static void Param_Unlock(void)
{
    FsGuard_Give();
}

static HAL_StatusTypeDef UserParam_ResetToDefault_NoLock(void);   // 前置声明：LoadAllValues 内部会调用
static HAL_StatusTypeDef UserParam_SaveAllValues_NoLock(void);    // 前置声明：LoadAllValues 补齐旧文件时会调用
HAL_StatusTypeDef Process_Default_Data(uint8_t *buf);            // 前置声明：旧格式迁移要用默认值打底

/* ============================================================================
 * P0-03：参数文件的双槽 + 头 + CRC
 *
 * 布局（16 字节头 + 248 字节负载，小端）：
 *   0..3   magic "XPAR"
 *   4..5   layout_version (u16)   负载布局版本，改参数表结构时递增
 *   6..7   payload_len    (u16)   必须等于 PARAM_TOTAL_BYTES
 *   8..11  seq            (u32)   A/B 两槽比较新旧用，写入方自增
 *  12..15  payload_crc32  (u32)   覆盖 248 字节负载
 *
 * 两个槽各存一份完整副本（0:/uparam.a、0:/uparam.b）。写入永远落在"非当前
 * 有效槽"上，写完回读校验通过才算成功；失败的槽保留旧内容，所以写到一半
 * 掉电最多丢掉最新一次修改，不会出现整文件损坏。
 * ========================================================================== */
#define PARAM_MAGIC             0x58504152U     /* 'X','P','A','R' */
#define PARAM_LAYOUT_VERSION    1U
#define PARAM_HDR_BYTES         16U
#define PARAM_SLOT_COUNT        2U

static const char *const param_slot_path[PARAM_SLOT_COUNT] = {
    "0:/uparam.a",
    "0:/uparam.b",
};

/* 回读校验用的暂存区：所有访问都在 Param_Lock() 内，单线程使用安全 */
static uint8_t s_param_scratch[PARAM_TOTAL_BYTES];

static uint16_t p_rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t p_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void p_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)(v >> 8);
}

static void p_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

/* CRC-32（IEEE 802.3，多项式 0xEDB88320，初值/结果取反） */
static uint32_t param_crc32(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFU;

    while (len-- > 0U) {
        crc ^= (uint32_t)(*p++);
        for (uint8_t bit = 0; bit < 8U; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320U & (uint32_t)(-(int32_t)(crc & 1U)));
        }
    }
    return ~crc;
}

/**
 * @brief  读取并校验一个槽位
 * @param  slot: 0 = uparam.a，1 = uparam.b
 * @param  payload: 输出缓冲区（≥PARAM_TOTAL_BYTES），调用者保证非空
 * @param  seq_out: 可空，输出该槽的写入序号
 * @return true = 头部合法、长度正确、CRC 通过
 */
static bool param_read_slot(uint8_t slot, uint8_t *payload, uint32_t *seq_out)
{
    FIL     fil;
    UINT    br = 0U;
    uint8_t hdr[PARAM_HDR_BYTES];
    bool    ok = false;

    if (f_open(&fil, param_slot_path[slot], FA_READ) != FR_OK) {
        return false;
    }

    if (f_read(&fil, hdr, PARAM_HDR_BYTES, &br) == FR_OK
        && br == PARAM_HDR_BYTES
        && p_rd32(&hdr[0]) == PARAM_MAGIC
        && p_rd16(&hdr[4]) == (uint16_t)PARAM_LAYOUT_VERSION
        && p_rd16(&hdr[6]) == (uint16_t)PARAM_TOTAL_BYTES
        && f_read(&fil, payload, PARAM_TOTAL_BYTES, &br) == FR_OK
        && br == PARAM_TOTAL_BYTES
        && param_crc32(payload, PARAM_TOTAL_BYTES) == p_rd32(&hdr[12])) {
        ok = true;
        if (seq_out != NULL) {
            *seq_out = p_rd32(&hdr[8]);
        }
    }

    (void) f_close(&fil);
    return ok;
}

/**
 * @brief  把一个槽写满并回读校验（含 f_close 严格检查）
 * @return true = 写入 + 关闭 + 回读逐字节一致
 */
static bool param_write_slot(uint8_t slot, const uint8_t *payload, uint32_t seq)
{
    FIL      fil;
    UINT     bw = 0U;
    uint8_t  hdr[PARAM_HDR_BYTES];
    uint32_t read_back_seq = 0U;
    bool     ok;

    p_wr32(&hdr[0], PARAM_MAGIC);
    p_wr16(&hdr[4], (uint16_t)PARAM_LAYOUT_VERSION);
    p_wr16(&hdr[6], (uint16_t)PARAM_TOTAL_BYTES);
    p_wr32(&hdr[8], seq);
    p_wr32(&hdr[12], param_crc32(payload, PARAM_TOTAL_BYTES));

    if (f_open(&fil, param_slot_path[slot], FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
        return false;
    }

    ok = (f_write(&fil, hdr, PARAM_HDR_BYTES, &bw) == FR_OK) && (bw == PARAM_HDR_BYTES);
    if (ok) {
        ok = (f_write(&fil, payload, PARAM_TOTAL_BYTES, &bw) == FR_OK) && (bw == PARAM_TOTAL_BYTES);
    }

    /* f_close 才把目录项真正落盘，它的失败必须算写入失败 */
    if (f_close(&fil) != FR_OK) {
        ok = false;
    }
    if (!ok) {
        return false;
    }

    if (!param_read_slot(slot, s_param_scratch, &read_back_seq)) {
        return false;
    }
    if (read_back_seq != seq) {
        return false;
    }
    if (memcmp(s_param_scratch, payload, PARAM_TOTAL_BYTES) != 0) {
        return false;
    }
    return true;
}

/**
 * @brief  写 bootloader 兼容镜像 0:/uparam.bin（裸 248 字节，无头无 CRC）
 * @note   bootloader 的自检项「配置文件」、开机屏幕方向/反色/亮度参数仍然只读这个文件
 *         （Bootloader/boot_selftest.c:138、Bootloader/boot_storage.c:100）。
 *         A/B 双槽才是权威数据；镜像写失败不影响本次保存结果，也不回滚已写好的槽。
 */
static void param_write_mirror(const uint8_t *payload)
{
    FIL  fil;
    UINT bw = 0U;

    if (f_open(&fil, PARAM_PATH, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
        return;
    }
    if ((f_write(&fil, payload, PARAM_TOTAL_BYTES, &bw) != FR_OK) || (bw != PARAM_TOTAL_BYTES)) {
        (void) f_close(&fil);
        return;
    }
    (void) f_close(&fil);
}

/* 镜像丢失、长度不对或内容与权威负载不一致时补写一次
   （启动时 bootloader 可能刚用编译期默认值创建过它，所以不能只看长度） */
static void param_mirror_sync(const uint8_t *payload)
{
    FILINFO info;
    FIL     fil;
    UINT    br = 0U;
    bool    same = false;

    if ((f_stat(PARAM_PATH, &info) == FR_OK) && (info.fsize == (FSIZE_t)PARAM_TOTAL_BYTES)) {
        if (f_open(&fil, PARAM_PATH, FA_READ | FA_OPEN_EXISTING) == FR_OK) {
            if ((f_read(&fil, s_param_scratch, PARAM_TOTAL_BYTES, &br) == FR_OK) &&
                (br == PARAM_TOTAL_BYTES)) {
                same = (memcmp(s_param_scratch, payload, PARAM_TOTAL_BYTES) == 0);
            }
            (void) f_close(&fil);
        }
    }

    if (!same) {
        param_write_mirror(payload);
    }
}

/**
 * @brief  选出一个有效槽并把负载读进 payload
 * @return 槽号（0/1），-1 = 两个槽都不可用
 */
static int32_t param_load_slot(uint8_t *payload, uint32_t *seq_out)
{
    uint32_t seq[PARAM_SLOT_COUNT] = {0U, 0U};
    bool     ok[PARAM_SLOT_COUNT];
    int32_t  best = -1;

    for (uint8_t i = 0U; i < PARAM_SLOT_COUNT; i++) {
        ok[i] = param_read_slot(i, s_param_scratch, &seq[i]);
    }
    if (ok[0] && ok[1]) {
        best = ((int32_t)(seq[0] - seq[1]) > 0) ? 0 : 1;   /* 序号大的更新，有符号差处理回绕 */
    } else if (ok[0]) {
        best = 0;
    } else if (ok[1]) {
        best = 1;
    }

    if (best < 0) {
        return -1;
    }
    if (!param_read_slot((uint8_t)best, payload, seq_out)) {
        return -1;
    }
    return best;
}

/**
 * @brief  读取旧格式文件 0:/uparam.bin（升级前的唯一副本）
 * @note   先填默认值再覆盖，保持"旧文件里有几项就用几项"的语义
 */
static bool param_read_legacy(uint8_t *payload)
{
    FIL     fil;
    UINT    br = 0U;
    FSIZE_t fsize;
    bool    ok = false;

    if (f_open(&fil, PARAM_PATH, FA_READ) != FR_OK) {
        return false;
    }

    (void) Process_Default_Data(payload);
    fsize = f_size(&fil);
    if (fsize >= 4) {
        /* 旧固件的参数表可能比现在长（多出来的项直接截断）或更短（缺的项用默认值） */
        UINT want = (fsize > (FSIZE_t)PARAM_TOTAL_BYTES) ? (UINT)PARAM_TOTAL_BYTES : (UINT)fsize;
        want -= want % 4U;
        if (want == 0U) {
            want = 4U;
        }
        if (f_read(&fil, payload, want, &br) == FR_OK && br == want) {
            ok = true;
        }
    }

    (void) f_close(&fil);
    return ok;
}

/* 读当前生效的参数负载：优先双槽，其次旧格式文件 */
static bool param_read_payload(uint8_t *payload)
{
    if (param_load_slot(payload, NULL) >= 0) {
        return true;
    }
    return param_read_legacy(payload);
}

/**
 * @brief  把一份完整负载写进非当前槽
 * @note   目标槽 = 当前有效槽的对侧；两个都坏时从 0 号槽开始
 */
static bool param_store(const uint8_t *payload)
{
    uint32_t seq[PARAM_SLOT_COUNT] = {0U, 0U};
    bool     ok[PARAM_SLOT_COUNT];
    uint8_t  target;
    uint32_t next_seq;

    for (uint8_t i = 0U; i < PARAM_SLOT_COUNT; i++) {
        ok[i] = param_read_slot(i, s_param_scratch, &seq[i]);
    }

    if (ok[0] && ok[1]) {
        uint8_t active = ((int32_t)(seq[0] - seq[1]) > 0) ? 0U : 1U;
        target = (uint8_t)(1U - active);
        next_seq = seq[active] + 1U;
    } else if (ok[0]) {
        target = 1U;
        next_seq = seq[0] + 1U;
    } else if (ok[1]) {
        target = 0U;
        next_seq = seq[1] + 1U;
    } else {
        target = 0U;
        next_seq = 1U;
    }

    bool written = param_write_slot(target, payload, next_seq);

    /* 槽写成功才更新兼容镜像：写失败时镜像仍是上一份有效数据 */
    if (written) {
        param_write_mirror(payload);
    }
    return written;
}

/* 按参数描述表把 UserParam 打包成 248 字节负载 */
static void param_pack_current(uint8_t *buf)
{
    memset(buf, 0, PARAM_TOTAL_BYTES);
    for (uint32_t i = 0; i < Param_Number; i++) {
        const ParamDesc_t *desc = &param_desc_table[i];
        memcpy(&buf[i * 4], desc->current_ptr, desc->data_len);
    }
}

/* 把 248 字节负载应用回 UserParam */
static void param_apply_payload(const uint8_t *buf)
{
    for (uint32_t i = 0; i < Param_Number; i++) {
        const ParamDesc_t *desc = &param_desc_table[i];
        memcpy(desc->current_ptr, &buf[i * 4], desc->data_len);
    }
}

/*=========================== P0-04：参数合法性校验 ===========================*/
/* 从 Flash/串口拿到的负载一律不可信：NaN、Inf、越界、交叉字段矛盾都会让
   PID 发散或 DAC 打到满量程，所以应用负载后必须过一遍这张表。
   修复策略是「整项回默认值」而不是夹紧（clamp）：夹紧到边界值仍然是错的
   （例如 DAC 系数被夹到 0 就等于没有输出），回默认至少保证设备能用。
   刻意不做「关键系数为 0 就拒绝进入 APP」：0 同样在这张表里被判越界并修复，
   因此不存在「系数为 0 仍进入 APP」的路径，拒绝分支永远不可达。 */

typedef struct {
    uint8_t id;
    float   lo;
    float   hi;
} ParamRule_t;

/* 只给「已知物理量程」的项设规则；2 字节项按 int16 解释。
   没有规则项的 4 字节参数仍会走 isfinite 检查（NaN/Inf 一律回默认）。 */
static const ParamRule_t param_rules[] = {
    /* 数控电源：校准与 PID */
    { DPS_Voltage_Factor,           0.1f,      1000.0f },
    { DPS_Voltage_DAC_Coefficient, -100000.0f, -0.001f }, /* 必须为负，0 会让输出电压无解 */
    { DPS_Voltage_DAC_Constant,   -100000.0f, 100000.0f },
    { DPS_Current_Factor,           0.001f,    1000.0f },
    { DPS_Loop_P,                   0.0f,     10000.0f },
    { DPS_Loop_I,                   0.0f,     10000.0f },
    { DPS_Loop_D,                   0.0f,      1000.0f },
    /* 数控电源：快速设置（输出上限 40V/12A，留一点余量） */
    { DPS_Fs_Voltage_1,             0.0f,        40.0f },
    { DPS_Fs_Current_1,             0.0f,        12.0f },
    { DPS_Fs_Voltage_2,             0.0f,        40.0f },
    { DPS_Fs_Current_2,             0.0f,        12.0f },
    { DPS_Fs_Voltage_3,             0.0f,        40.0f },
    { DPS_Fs_Current_3,             0.0f,        12.0f },
    { DPS_Fs_Voltage_4,             0.0f,        40.0f },
    { DPS_Fs_Current_4,             0.0f,        12.0f },
    { DPS_Fs_Voltage_5,             0.0f,        40.0f },
    { DPS_Fs_Current_5,             0.0f,        12.0f },
    { DPS_Fan_Start,                0.0f,       125.0f },
    { DPS_Current_Zero_K,         -1000.0f,     1000.0f },
    { DPS_Current_Zero_B,         -1000.0f,     1000.0f },
    /* 示波器：分压与程控放大 */
    { OSC_Factor,                   0.1f,      1000.0f },
    { OSC_AMP_X2,                   0.5f,      1000.0f },
    { OSC_AMP_X4,                   0.5f,      1000.0f },
    { OSC_AMP_X8,                   0.5f,      1000.0f },
    { OSC_AMP_X16,                  0.5f,      1000.0f },
    { OSC_AMP_X32,                  0.5f,      1000.0f },
    { OSC_AMP_X64,                  0.5f,      1000.0f },
    { OSC_AMP_X128,                 0.5f,      1000.0f },
    /* 信号发生器 */
    { DDS_Factor,                   0.1f,      1000.0f },
    /* 万用表 */
    { DMM_Voltage_Factor_B,         0.1f,     10000.0f },
    { DMM_Voltage_Factor_R,         0.1f,     10000.0f },
    { DMM_Current_Factor,           0.001f,    1000.0f },
    { DMM_Res_R200_Voltage,         0.1f,        12.0f },
    { DMM_Res_R200,                 1.0f,   1000000.0f },
    { DMM_Res_R2K_Voltage,          0.1f,        12.0f },
    { DMM_Res_R2K,                  1.0f,  10000000.0f },
    /* 其他配置（2 字节项，按 int16 解释） */
    { Screen_Brightness,           10.0f,       100.0f },
    { Screen_Sleeptime,             0.0f,      3600.0f },
    { Screen_ShowFlip,              0.0f,         1.0f },
    { Screen_Rotate180,             0.0f,         1.0f },
    { Screen_FlipHorizontal,        0.0f,         1.0f },
    { Beezer_Volume,                0.0f,       100.0f },
    { Beezer_Time,                  1.0f,         8.0f },
    { Fan_Enable,                   0.0f,         1.0f },
    { Fan_StartTemperature,        20.0f,        50.0f },
    { Fan_FullTemperature,         45.0f,        80.0f },
    { DDS_SwapDac,                  0.0f,         1.0f },
};

/* 本轮修复的项数，供诊断页显示 */
static uint32_t s_param_repair_count;

/* 按描述表取当前值（4 字节 float / 2 字节 int16） */
static float param_rule_value(const ParamDesc_t *desc)
{
    if (desc->data_len == 4U) {
        float v;

        memcpy(&v, desc->current_ptr, sizeof(v));
        return v;
    }

    int16_t s;

    memcpy(&s, desc->current_ptr, sizeof(s));
    return (float) s;
}

/**
 * @brief  校验 UserParam 里的每一项，越界/非有限值整项回默认值
 * @note   结果同时存在 s_param_repair_count，供 UserParam_GetRepairCount 读取
 * @return 被修复的项数（0 = 全部合法）
 */
static uint32_t param_validate(void)
{
    uint32_t repaired = 0U;

    for (uint32_t i = 0U; i < (uint32_t) Param_Number; i++) {
        const ParamDesc_t *desc = &param_desc_table[i];

        /* 第一步：4 字节参数必须是有限浮点，NaN/Inf 直接回默认 */
        if (desc->data_len == 4U) {
            float v;

            memcpy(&v, desc->current_ptr, sizeof(v));
            if (!isfinite(v)) {
                memcpy(desc->current_ptr, desc->default_ptr, desc->data_len);
                repaired++;
                continue;
            }
        }

        /* 第二步：命中规则表就查量程；!(v >= lo) 的写法同时挡掉 NaN */
        for (uint32_t r = 0U; r < (uint32_t) (sizeof(param_rules) / sizeof(param_rules[0])); r++) {
            if (param_rules[r].id != (uint8_t) i) {
                continue;
            }

            float v = param_rule_value(desc);

            if (!(v >= param_rules[r].lo) || !(v <= param_rules[r].hi)) {
                memcpy(desc->current_ptr, desc->default_ptr, desc->data_len);
                repaired++;
            }
            break;
        }
    }

    /* 第三步：交叉字段。满速温度必须不低于启转温度，否则风扇曲线反了 */
    if (UserParam.Fan_FullTemperature < UserParam.Fan_StartTemperature) {
        UserParam.Fan_StartTemperature = UserParamDefault.Fan_StartTemperature;
        UserParam.Fan_FullTemperature  = UserParamDefault.Fan_FullTemperature;
        repaired += 2U;
    }

    s_param_repair_count = repaired;
    return repaired;
}

/**
 * @brief  取最近一次参数加载时被修复的项数
 * @return 修复项数（0 = 上次加载全部合法）
 */
uint32_t UserParam_GetRepairCount(void)
{
    return s_param_repair_count;
}

/**
 * @brief  从配置文件加载所有参数到UserParam结构体
 * @note   双槽都坏 → 尝试旧格式文件并迁移 → 都没有就写默认值
 * @return HAL_OK = 加载成功（含迁移/重置），HAL_ERROR = 内存不足
 */
static HAL_StatusTypeDef UserParam_LoadAllValues_NoLock(void)
{
    uint8_t *buffer = (uint8_t *) pvPortMalloc(PARAM_TOTAL_BYTES);
    int32_t  slot;

    /* 先赋值默认值，防止加载失败后参数为空 */
    UserParam = UserParamDefault;

    if (buffer == NULL) {
        return HAL_ERROR;
    }

    slot = param_load_slot(buffer, NULL);
    if (slot >= 0) {
        param_apply_payload(buffer);
        if (param_validate() > 0U) {
            /* 修复过就立刻写回干净值，否则每次上电都要重复修复一次 */
            param_pack_current(buffer);
            (void) param_store(buffer);
        } else {
            /* 镜像被删（格式化/上位机清理）时补一份，bootloader 自检才不会失败 */
            param_mirror_sync(buffer);
        }
        vPortFree(buffer);
        return HAL_OK;
    }

    if (param_read_legacy(buffer)) {
        param_apply_payload(buffer);
        /* 旧文件是裸 248B，没有任何校验，迁移前先过一遍校验表 */
        (void) param_validate();
        param_pack_current(buffer);
        /* param_store 会把同一份负载同步成 0:/uparam.bin 兼容镜像，旧文件不再单独删除：
           它现在是有意保留的 bootloader 读取源，内容与双槽保持一致 */
        (void) param_store(buffer);
        vPortFree(buffer);
        return HAL_OK;
    }

    vPortFree(buffer);
    return UserParam_ResetToDefault_NoLock();
}

/**
 * @brief  修改单个参数的值并写入文件
 * @param  id: 参数ID（UserParamType_e枚举）
 * @param  value: 要写入的参数值指针
 * @return HAL_OK = 修改成功，HAL_ERROR = 修改失败
 */
static HAL_StatusTypeDef UserParam_UpdateSingle_NoLock(UserParamType_e id, const void *value)
{
    const ParamDesc_t *desc;
    uint8_t *buf;
    HAL_StatusTypeDef status = HAL_ERROR;

    if (id >= Param_Number) {
        return HAL_ERROR;
    }

    buf = (uint8_t *) pvPortMalloc(PARAM_TOTAL_BYTES);
    if (buf == NULL) {
        return HAL_ERROR;
    }

    if (param_read_payload(buf)) {
        memset(&buf[id * 4], 0, 4);
        desc = &param_desc_table[id];
        memcpy(&buf[id * 4], value, desc->data_len);
        if (param_store(buf)) {
            status = HAL_OK;
        }
    }

    vPortFree(buf);
    return status;
}

/**
 * @brief  重置配置文件为默认值（写入非当前槽）
 * @note   内存中的UserParam保持原样，仅修改文件中的默认值
 * @return HAL_OK = 重置成功，HAL_ERROR = 写入失败
 */
static HAL_StatusTypeDef UserParam_ResetToDefault_NoLock(void)
{
    uint8_t *pBuf = (uint8_t *) pvPortMalloc(PARAM_TOTAL_BYTES);
    HAL_StatusTypeDef status;

    if (pBuf == NULL) {
        return HAL_ERROR;
    }

    status = Process_Default_Data(pBuf);
    if (status == HAL_OK && !param_store(pBuf)) {
        status = HAL_ERROR;
    }

    vPortFree(pBuf);
    return status;
}

/**
 * @brief  将内存中UserParam所有参数写入配置文件（写入非当前槽）
 * @return HAL_OK = 写入成功，HAL_ERROR = 操作失败
 */
static HAL_StatusTypeDef UserParam_SaveAllValues_NoLock(void)
{
    uint8_t *pBuf = (uint8_t *) pvPortMalloc(PARAM_TOTAL_BYTES);
    HAL_StatusTypeDef status;

    if (pBuf == NULL) {
        return HAL_ERROR;
    }

    param_pack_current(pBuf);
    status = param_store(pBuf) ? HAL_OK : HAL_ERROR;

    vPortFree(pBuf);
    return status;
}

/**
 * @brief  将所有参数的默认值按顺序填充到缓冲区（每个参数占4字节）
 * @param  buf: 指向目标缓冲区的指针（长度需≥PARAM_TOTAL_BYTES）
 * @return HAL_OK = 填充成功，HAL_ERROR = 参数无效
 */
HAL_StatusTypeDef Process_Default_Data(uint8_t *buf)
{
    if (buf == NULL) {
        return HAL_ERROR;
    }

    memset(buf, 0, PARAM_TOTAL_BYTES);
    for (uint32_t i = 0; i < Param_Number; i++) {
        const ParamDesc_t *desc = &param_desc_table[i];
        memcpy(&buf[i * 4], desc->default_ptr, desc->data_len);
    }
    return HAL_OK;
}

/**
 * @brief  从参数文件读出一份完整负载到缓冲区
 * @return HAL_OK = 读取成功（双槽或旧文件）
 */
static HAL_StatusTypeDef Process_Current_Data_NoLock(uint8_t* buf)
{
    if (buf == NULL) {
        return HAL_ERROR;
    }
    return param_read_payload(buf) ? HAL_OK : HAL_ERROR;
}

/**
 * @brief  以覆盖方式把一段参数负载写进参数文件
 * @param  len: 有效字节数（≤PARAM_TOTAL_BYTES），不足部分补 0
 * @note   写入永远落在非当前槽，失败时旧数据仍然可用
 */
static HAL_StatusTypeDef Write_Current_Data_NoLock(uint8_t *buf, uint32_t len)
{
    uint8_t *pBuf;
    HAL_StatusTypeDef status;

    if (buf == NULL || len == 0U || len > PARAM_TOTAL_BYTES) {
        return HAL_ERROR;
    }

    pBuf = (uint8_t *) pvPortMalloc(PARAM_TOTAL_BYTES);
    if (pBuf == NULL) {
        return HAL_ERROR;
    }

    memset(pBuf, 0, PARAM_TOTAL_BYTES);
    memcpy(pBuf, buf, len);
    status = param_store(pBuf) ? HAL_OK : HAL_ERROR;

    vPortFree(pBuf);
    return status;
}

// -------------------------- 对外接口（带互斥锁） --------------------------
HAL_StatusTypeDef UserParam_LoadAllValues(void)
{
    Param_Lock();
    HAL_StatusTypeDef status = UserParam_LoadAllValues_NoLock();
    Param_Unlock();
    return status;
}

HAL_StatusTypeDef UserParam_UpdateSingle(UserParamType_e id, const void *value)
{
    Param_Lock();
    HAL_StatusTypeDef status = UserParam_UpdateSingle_NoLock(id, value);
    Param_Unlock();
    return status;
}

HAL_StatusTypeDef UserParam_ResetToDefault(void)
{
    Param_Lock();
    HAL_StatusTypeDef status = UserParam_ResetToDefault_NoLock();
    Param_Unlock();
    return status;
}

HAL_StatusTypeDef UserParam_SaveAllValues(void)
{
    Param_Lock();
    HAL_StatusTypeDef status = UserParam_SaveAllValues_NoLock();
    Param_Unlock();
    return status;
}

/* 把 [first, last] 区间参数的默认值写回内存，并整体落盘 */
static HAL_StatusTypeDef Param_RestoreRange(uint32_t first, uint32_t last)
{
    HAL_StatusTypeDef status;
    uint32_t i;

    Param_Lock();
    for (i = first; i <= last; i++) {
        const ParamDesc_t *desc = &param_desc_table[i];

        memcpy(desc->current_ptr, desc->default_ptr, desc->data_len);
    }
    status = UserParam_SaveAllValues_NoLock();
    Param_Unlock();
    return status;
}

/* 只恢复校准参数（0..PARAM_LAST_CALIBRATION），屏幕/风扇/蜂鸣器等设置保持不动 */
HAL_StatusTypeDef UserParam_ResetCalibrationDefaults(void)
{
    return Param_RestoreRange(0U, PARAM_LAST_CALIBRATION);
}

/* 全部参数恢复默认（出厂设置） */
HAL_StatusTypeDef UserParam_ResetAllDefaults(void)
{
    return Param_RestoreRange(0U, (uint32_t) Param_Number - 1U);
}

/* 判断某个参数是否仍是默认值（设备信息页用来显示校准状态） */
bool UserParam_IsDefault(UserParamType_e id)
{
    const ParamDesc_t *desc = &param_desc_table[id];

    return memcmp(desc->current_ptr, desc->default_ptr, desc->data_len) == 0;
}

HAL_StatusTypeDef Process_Current_Data(uint8_t *buf)
{
    Param_Lock();
    HAL_StatusTypeDef status = Process_Current_Data_NoLock(buf);
    Param_Unlock();
    return status;
}

HAL_StatusTypeDef Write_Current_Data(uint8_t *buf, uint32_t len)
{
    Param_Lock();
    HAL_StatusTypeDef status = Write_Current_Data_NoLock(buf, len);
    Param_Unlock();
    return status;
}