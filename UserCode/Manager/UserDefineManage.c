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

/**
 * @brief  从配置文件加载所有参数到UserParam结构体
 * @note   加载失败时会自动重置为默认值并写入文件
 * @return HAL_OK = 加载成功，HAL_ERROR = 加载失败
 */
static HAL_StatusTypeDef UserParam_LoadAllValues_NoLock(void)
{
    FIL     fil;
    FRESULT res;
    UINT    br;
    // 先赋值默认值，防止加载失败后参数为空
    UserParam = UserParamDefault;

    // 第二步：尝试打开配置文件
    res = f_open(&fil, PARAM_PATH, FA_READ);
    if (res != FR_OK) {
        f_close(&fil);
        return UserParam_ResetToDefault_NoLock(); // 打开失败则重置默认值并写入文件
    }

    // 分配缓冲区
    uint8_t *buffer = (uint8_t *)pvPortMalloc(PARAM_TOTAL_BYTES);
    if (buffer == NULL) {
        f_close(&fil);
        return HAL_ERROR;
    }

    // 读取文件内容到缓冲区。文件可能是旧版本（参数项比现在少），
    // 此时只读文件里实际存在的项，其余项保留上面填的默认值，读完再把文件补齐到新长度。
    FSIZE_t fsize = f_size(&fil);
    UINT want = (fsize >= (FSIZE_t) PARAM_TOTAL_BYTES) ? (UINT) PARAM_TOTAL_BYTES : (UINT) fsize;

    want -= want % 4U;
    br = 0;
    res = f_read(&fil, buffer, want, &br);
    f_close(&fil); // 立即关闭文件，减少资源占用

    // 校验读取结果
    if (res != FR_OK || br != want || want == 0U) {
        vPortFree(buffer); // 释放缓冲区
        return HAL_ERROR;
    }

    // 查表更新UserParam结构体（只覆盖文件里存在的项）
    for (uint32_t i = 0; i < (uint32_t) (br / 4U); i++) {
        uint8_t *src = &buffer[i * 4];                  // 缓冲区中当前参数的起始地址
        const ParamDesc_t *desc = &param_desc_table[i]; // 当前参数的描述信息

        // 根据参数长度拷贝数据（2字节/4字节）
        if (desc->data_len == 2) {
            // 2字节类型（int16_t/uint16_t）：仅拷贝低2字节
            memcpy(desc->current_ptr, src, 2);
        } else if (desc->data_len == 4) {
            // 4字节类型（float）：完整拷贝4字节
            memcpy(desc->current_ptr, src, 4);
        }
    }

    // 释放缓冲区
    vPortFree(buffer);

    // 旧版本文件项数不足：把缺的默认值补写回去，避免下次仍按旧长度读取
    if (br != (UINT) PARAM_TOTAL_BYTES) {
        (void) UserParam_SaveAllValues_NoLock();
    }
    return HAL_OK;
}

/**
 * @brief  修改单个参数的值并写入文件
 * @param  id: 参数ID（UserParamType_e枚举）
 * @param  value: 要写入的参数值指针
 * @return HAL_OK = 修改成功，HAL_ERROR = 修改失败
 */
static HAL_StatusTypeDef UserParam_UpdateSingle_NoLock(UserParamType_e id, const void *value)
{
    FIL     fil;
    FRESULT res;
    UINT    bw;
    //校验参数ID合法性
    if (id >= Param_Number) {
        return HAL_ERROR;
    }

    // 打开配置文件
    res = f_open(&fil, PARAM_PATH, FA_OPEN_EXISTING | FA_WRITE);
    if (res != FR_OK) {
        return HAL_ERROR;
    }

    // 计算参数在文件中的偏移位置（每个参数占4字节）
    FSIZE_t offset = (FSIZE_t)id * 4UL;
    res = f_lseek(&fil, offset); // 移动文件指针到目标位置
    if (res != FR_OK) {
        f_close(&fil);
        return HAL_ERROR;
    }

    // 准备4字节写入缓冲区（默认清零）
    uint8_t buf[4] = {0};
    const ParamDesc_t *desc = &param_desc_table[id];

    // 根据参数长度拷贝值到缓冲区
    if (desc->data_len == 2) {
        memcpy(buf, value, 2); // 2字节类型：仅拷贝低2字节
    } else if (desc->data_len == 4) {
        memcpy(buf, value, 4); // 4字节类型：完整拷贝
    }

    // 写入文件并校验结果
    bw = 0;
    res = f_write(&fil, buf, 4, &bw);
    f_close(&fil); // 关闭文件

    // 返回操作结果
    if (res != FR_OK || bw != 4) {
        return HAL_ERROR;
    }
    return HAL_OK;
}

/**
 * @brief  重置配置文件为默认值（覆盖原有内容）
 * @note   内存中的UserParam保持原样，仅修改文件中的默认值
 * @return HAL_OK = 重置成功，HAL_ERROR = 写入失败
 */
static HAL_StatusTypeDef UserParam_ResetToDefault_NoLock(void)
{
    FIL     fil;
    FRESULT res;
    UINT    bw;
    // 打开/创建配置文件（覆盖模式）
    res = f_open(&fil, PARAM_PATH, FA_CREATE_ALWAYS | FA_WRITE);
    if (res != FR_OK) {
        return HAL_ERROR;
    }

    // 分配缓冲区（FreeRTOS内存管理）
    uint8_t *pBuf = (uint8_t *)pvPortMalloc(PARAM_TOTAL_BYTES);
    if (pBuf == NULL) {
        f_close(&fil);
        return HAL_ERROR;
    }
    memset(pBuf, 0, PARAM_TOTAL_BYTES); // 缓冲区初始化为0

    // 查表填充默认值到缓冲区
    for (uint32_t i = 0; i < Param_Number; i++) {
        uint8_t *pParam = &pBuf[i * 4];                // 缓冲区中当前参数的起始地址
        const ParamDesc_t *desc = &param_desc_table[i];// 当前参数的描述信息

        // 根据参数长度拷贝默认值
        if (desc->data_len == 2) {
            memcpy(pParam, desc->default_ptr, 2); // 2字节类型：仅拷贝低2字节
        } else if (desc->data_len == 4) {
            memcpy(pParam, desc->default_ptr, 4); // 4字节类型：完整拷贝
        }
    }

    // 一次性写入缓冲区到文件
    bw = 0;
    res = f_write(&fil, pBuf, PARAM_TOTAL_BYTES, &bw);

    // 释放资源并校验结果
    vPortFree(pBuf); // 释放缓冲区
    f_close(&fil);   // 关闭文件

    // 返回结果：写入字节数等于总长度且无错误则成功
    return ((res == FR_OK) && (bw == PARAM_TOTAL_BYTES)) ? HAL_OK : HAL_ERROR;
}

/**
 * @brief  将内存中UserParam所有参数写入配置文件（覆盖原有内容）
 * @note   与ResetToDefault逻辑一致，但填充的是当前参数值
 * @return HAL_OK = 写入成功，HAL_ERROR = 操作失败
 */
static HAL_StatusTypeDef UserParam_SaveAllValues_NoLock(void)
{
    FIL     fil;
    FRESULT res;
    UINT    bw;
    // 打开/创建配置文件（覆盖模式）
    res = f_open(&fil, PARAM_PATH, FA_CREATE_ALWAYS | FA_WRITE);
    if (res != FR_OK) {
        return HAL_ERROR;
    }

    // 分配缓冲区
    uint8_t *pBuf = (uint8_t *)pvPortMalloc(PARAM_TOTAL_BYTES);
    if (pBuf == NULL) {
        f_close(&fil);
        return HAL_ERROR;
    }
    memset(pBuf, 0, PARAM_TOTAL_BYTES); // 缓冲区初始化为0

    // 查表填充当前参数值到缓冲区（替代原switch-case）
    for (uint32_t i = 0; i < Param_Number; i++) {
        uint8_t *pParam = &pBuf[i * 4];                // 缓冲区中当前参数的起始地址
        const ParamDesc_t *desc = &param_desc_table[i];// 当前参数的描述信息

        // 根据参数长度拷贝当前值
        if (desc->data_len == 2) {
            memcpy(pParam, desc->current_ptr, 2); // 2字节类型：仅拷贝低2字节
        } else if (desc->data_len == 4) {
            memcpy(pParam, desc->current_ptr, 4); // 4字节类型：完整拷贝
        }
    }

    // 一次性写入缓冲区到文件
    bw = 0;
    res = f_write(&fil, pBuf, PARAM_TOTAL_BYTES, &bw);

    // 释放资源并校验结果
    vPortFree(pBuf); // 释放缓冲区
    f_close(&fil);   // 关闭文件

    // 写入字节数等于总长度且无错误则成功
    return ((res == FR_OK) && (bw == PARAM_TOTAL_BYTES)) ? HAL_OK : HAL_ERROR;
}


/**
 * @brief  将所有参数的默认值按顺序填充到缓冲区（每个参数占4字节）
 * @param  buf: 指向目标缓冲区的指针（缓冲区长度需至少为PARAM_TOTAL_BYTES）
 * @return HAL_StatusTypeDef: HAL_OK=填充成功，HAL_ERROR=参数无效/填充失败
 * @note   缓冲区需由调用者提前分配，长度需≥PARAM_TOTAL_BYTES
 */
HAL_StatusTypeDef Process_Default_Data(uint8_t *buf)
{
    // 校验缓冲区指针有效性
    if (buf == NULL) {
        return HAL_ERROR;
    }

    // 初始化缓冲区（清零，确保4字节对齐的空余位为0）
    memset(buf, 0, PARAM_TOTAL_BYTES);

    // 遍历参数描述表，按顺序填充默认值到缓冲区
    for (uint32_t i = 0; i < Param_Number; i++) {
        uint8_t *pParam = &buf[i * 4];                // 当前参数在缓冲区的起始位置（每个参数占4字节）
        const ParamDesc_t *desc = &param_desc_table[i];// 当前参数的描述信息

        // 根据参数实际长度拷贝默认值（2字节/4字节）
        if (desc->data_len == 2) {
            // 2字节类型（int16_t/uint16_t）：仅拷贝低2字节，高2字节保持0
            memcpy(pParam, desc->default_ptr, 2);
        } else if (desc->data_len == 4) {
            // 4字节类型（float）：完整拷贝4字节
            memcpy(pParam, desc->default_ptr, 4);
        }
    }

    return HAL_OK;
}

/**
 * @brief  从Flash配置文件中完整读取所有参数到缓冲区
 * @param  buf: 指向目标缓冲区的指针（缓冲区长度需至少为PARAM_TOTAL_BYTES）
 * @return HAL_StatusTypeDef: HAL_OK=读取成功，HAL_ERROR=参数无效/文件操作失败
 * @note   1. 缓冲区需由调用者提前分配，长度需≥PARAM_TOTAL_BYTES
 *         2. 读取失败时缓冲区内容不保证有效性
 */
static HAL_StatusTypeDef Process_Current_Data_NoLock(uint8_t* buf)
{
    FIL     fil;
    FRESULT res;
    UINT    br;
    // 1. 校验缓冲区指针有效性
    if (buf == NULL) {
        return HAL_ERROR;
    }

    // 2. 打开配置文件（只读模式）
    res = f_open(&fil, PARAM_PATH, FA_READ);
    if (res != FR_OK) {
        return HAL_ERROR; // 文件打开失败
    }

    // 3. 清空缓冲区（避免残留数据干扰）
    memset(buf, 0, PARAM_TOTAL_BYTES);

    // 4. 从文件起始位置读取完整配置数据到缓冲区
    res = f_read(&fil, buf, PARAM_TOTAL_BYTES, &br);

    // 5. 立即关闭文件（释放资源）
    f_close(&fil);

    // 6. 校验读取结果：必须无错误且读取字节数等于总长度
    if (res != FR_OK || br != PARAM_TOTAL_BYTES) {
        return HAL_ERROR;
    }

    return HAL_OK;
}


/**
 * @brief  以覆盖模式将指定长度的数据写入配置文件（uparam.bin）
 * @param  buf: 待写入数据的缓冲区指针（非空）
 * @param  len: 待写入数据的长度（需≤PARAM_TOTAL_BYTES且＞0）
 * @return HAL_StatusTypeDef: HAL_OK=写入成功，HAL_ERROR=参数无效/文件操作失败
 * @note   1. 函数会覆盖配置文件原有全部内容，需确保buf数据完整性
 *         2. 写入长度建议等于PARAM_TOTAL_BYTES（参数总字节数），避免文件数据不完整
 *         3. 依赖FATFS驱动和外部Flash初始化完成
 */
static HAL_StatusTypeDef Write_Current_Data_NoLock(uint8_t *buf, uint32_t len)
{
    FIL     fil;
    FRESULT res;
    UINT    bw;
    // 输入参数有效性校验
    // - 缓冲区指针非空
    // - 写入长度大于0且不超过参数总字节数（避免文件数据溢出/不完整）
    if (buf == NULL || len == 0 || len > PARAM_TOTAL_BYTES) {
        return HAL_ERROR;
    }

    // 以「覆盖创建+可写」模式打开配置文件
    // - FA_CREATE_ALWAYS：文件存在则清空原有内容，不存在则创建
    res = f_open(&fil, PARAM_PATH, FA_CREATE_ALWAYS | FA_WRITE);
    if (res != FR_OK) {
        return HAL_ERROR; // 文件打开失败
    }

    // 将缓冲区数据写入文件
    res = f_write(&fil, buf, len, &bw);

    // 立即关闭文件（无论写入成功/失败，释放文件资源）
    f_close(&fil);

    // 校验写入结果：无文件错误且实际写入字节数等于指定长度
    if (res != FR_OK || bw != len) {
        return HAL_ERROR;
    }

    return HAL_OK;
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