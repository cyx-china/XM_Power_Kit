# -*- coding: utf-8 -*-
"""
上位机协议层：帧格式、CRC16、命令码、状态码。

与固件 UserCode/Task/APP/SerialCoreTask/SerialProto.c 一一对应：

    A5 5A | LEN_L LEN_H | CMD | SEQ | DATA[LEN] | CRC_L CRC_H

    LEN   : 负载长度（0 ~ 512，小端）
    CRC16 : CCITT-FALSE（poly 0x1021，初值 0xFFFF），覆盖 LEN ... DATA 末尾
    应答  : CMD / SEQ 原样返回，DATA[0] = 状态码，DATA[1..] = 数据
"""
from __future__ import annotations

import struct
import zlib

# ---------------------------------------------------------------- 帧常量
SOF0 = 0xA5
SOF1 = 0x5A
PROTO_VER = 2

# SYS_INFO 里的特性位（与 SerialCoreTask.c 一致）
FEATURE_USB = 0x0001
FEATURE_BT = 0x0002
FEATURE_FS = 0x0004
FEATURE_OTA = 0x0008
FEATURE_MAINT = 0x0010      # 处于 bootloader 维护模式：无参数、无蓝牙
FEATURE_DPS = 0x0020        # 支持 DPS 遥测/远程操作/APP 切换与主界面门禁（固件新增）
FEATURE_APPS = 0x0040       # 支持 DSO/AWG/DMM/PD 遥测与远程控制（固件 0x44-0x4D）
FEATURE_REMOTE_EXT = 0x0080 # 支持 DSO 设置/运行控制与暂停帧读取（固件 0x4E-0x51）

HDR_SIZE = 6
MAX_PAYLOAD = 512
FS_CHUNK = 432          # 单次文件读写数据量（固件 FS_CHUNK_MAX）
OTA_CHUNK = 432         # 单次升级数据传输量（与 FS 相同，留足帧头空间）

# ---------------------------------------------------------------- 升级包格式（与固件 boot.h 一致）
OTA_HEAD_SIZE = 80
OTA_MAGIC = b"XMK7OTA1"
OTA_BOARD = "XM_Power_Kit_V7"
OTA_APP_ADDR = 0x08010000
OTA_APP_MAX = 448 * 1024

# 偏移不一致时设备回 ST_E_PARAM + 期望偏移，从这里续传
class OtaResync(Exception):
    def __init__(self, offset: int):
        self.offset = offset
        super().__init__("设备要求从偏移 %d 续传" % offset)

# ---------------------------------------------------------------- 命令码
CMD_SYS_INFO = 0x01
CMD_SYS_REBOOT = 0x02
CMD_SYS_BT_BAUD = 0x03
CMD_APP_SWITCH = 0x04       # [app] 请求切换设备 APP（APP_CAL 不允许）

CMD_PARAM_GET = 0x10
CMD_PARAM_SET = 0x11

CMD_FS_LIST = 0x20
CMD_FS_READ = 0x21
CMD_FS_WRITE = 0x22
CMD_FS_DELETE = 0x23
CMD_FS_RENAME = 0x24
CMD_FS_INFO = 0x25
CMD_FS_MKDIR = 0x26
CMD_FS_STAT = 0x27
CMD_FS_SYNC = 0x28

CMD_OTA_INFO = 0x30
CMD_OTA_BEGIN = 0x31
CMD_OTA_DATA = 0x32
CMD_OTA_COMMIT = 0x33
CMD_OTA_ABORT = 0x34
CMD_OTA_ROLLBACK = 0x35
CMD_OTA_APPLY = 0x36    # 维护模式：把 /ota/FW.BIN 写进内部 Flash 并重启

CMD_DPS_TELEM = 0x40        # 读 DPS 遥测（固定 26 字节）
CMD_DPS_SET_TARGET = 0x41   # 设目标 [u16 voltage_mv][u16 current_ma]
CMD_DPS_SET_OUTPUT = 0x42   # 开/关输出 [u8 0=关 1=开]
CMD_DPS_CLEAR_ALERT = 0x43  # 清除保护/DAC 提示（不打开输出）

CMD_DSO_TELEM = 0x44        # 读 DSO 遥测（固定 64 字节）
CMD_AWG_TELEM = 0x45        # 读 AWG 遥测（固定 24 字节）
CMD_AWG_APPLY = 0x46        # 应用 AWG 波形与参数 [u8 wave][u16 freq_hz][u8 duty][i16 amp_mv][i16 bias_mv]
CMD_AWG_OUTPUT = 0x47       # 开/关 AWG 输出 [u8 0=关 1=开]
CMD_DMM_TELEM = 0x48        # 读 DMM 遥测（固定 20 字节）
CMD_DMM_SET = 0x49          # 切换 DMM 页 [u8 0=V 1=A 2=R 3=二极管]
CMD_DMM_HOLD = 0x4A         # 设置 DMM HOLD [u8 0=关 1=开]
CMD_DMM_REL = 0x4B          # 切换 DMM REL（空负载）
CMD_PD_TELEM = 0x4C         # 读 PD 遥测（固定 24 字节）
CMD_PD_REQUEST = 0x4D       # 请求 PD 电压档 [u8 0=5V 1=9V 2=12V 3=15V 4=20V 5=28V]
CMD_DSO_SET = 0x4E          # DSO 远程设置 [u8 time_base][u8 v_div][u8 couple][u8 edge][u8 trigger_mode]
CMD_DSO_PAUSE = 0x4F        # 暂停/继续 DSO 采样 [u8 0=暂停 1=继续]
CMD_DSO_SNAP = 0x50         # 抓取暂停帧快照（16 字节元数据）
CMD_DSO_WAVE = 0x51         # 读快照 [u16 offset][u16 count] -> [u16 total][u16 offset][u16 count][data]

# DPS 遥测负载布局版本与长度（与固件 SerialCoreTask.h 一致）
DPS_TELEM_VERSION = 1
DPS_TELEM_SIZE = 26
DSO_TELEM_VERSION = 1
DSO_TELEM_SIZE = 64
AWG_TELEM_VERSION = 1
AWG_TELEM_SIZE = 24
DMM_TELEM_VERSION = 1
DMM_TELEM_SIZE = 20
PD_TELEM_VERSION = 1
PD_TELEM_SIZE = 24
DSO_FRAME_VERSION = 1
DSO_FRAME_META_SIZE = 16
DSO_WAVE_CHUNK = 400

# 设备 APP 枚举（与 UserTask.h AppListType 一致）
APP_NONE = 0
APP_HOME = 1
APP_POWER = 2
APP_DSO = 3
APP_AWG = 4
APP_DMM = 5
APP_PD = 6
APP_CAL = 7
APP_NAMES = {
    APP_NONE: "切换中",
    APP_HOME: "主界面（APP 选择）",
    APP_POWER: "电源",
    APP_DSO: "示波器",
    APP_AWG: "任意波发生器",
    APP_DMM: "万用表",
    APP_PD: "USB PD",
    APP_CAL: "校准",
}
# 上位机允许切换到的 APP（不含校准）
APP_SWITCH_CHOICES = [APP_HOME, APP_POWER, APP_DSO, APP_AWG, APP_DMM, APP_PD]

CMD_NAMES = {
    CMD_SYS_INFO: "SYS_INFO",
    CMD_SYS_REBOOT: "SYS_REBOOT",
    CMD_SYS_BT_BAUD: "SYS_BT_BAUD",
    CMD_APP_SWITCH: "APP_SWITCH",
    CMD_PARAM_GET: "PARAM_GET",
    CMD_PARAM_SET: "PARAM_SET",
    CMD_FS_LIST: "FS_LIST",
    CMD_FS_READ: "FS_READ",
    CMD_FS_WRITE: "FS_WRITE",
    CMD_FS_DELETE: "FS_DELETE",
    CMD_FS_RENAME: "FS_RENAME",
    CMD_FS_INFO: "FS_INFO",
    CMD_FS_MKDIR: "FS_MKDIR",
    CMD_FS_STAT: "FS_STAT",
    CMD_FS_SYNC: "FS_SYNC",
    CMD_OTA_INFO: "OTA_INFO",
    CMD_OTA_BEGIN: "OTA_BEGIN",
    CMD_OTA_DATA: "OTA_DATA",
    CMD_OTA_COMMIT: "OTA_COMMIT",
    CMD_OTA_ABORT: "OTA_ABORT",
    CMD_OTA_ROLLBACK: "OTA_ROLLBACK",
    CMD_OTA_APPLY: "OTA_APPLY",
    CMD_DPS_TELEM: "DPS_TELEM",
    CMD_DPS_SET_TARGET: "DPS_SET_TARGET",
    CMD_DPS_SET_OUTPUT: "DPS_SET_OUTPUT",
    CMD_DPS_CLEAR_ALERT: "DPS_CLEAR_ALERT",
    CMD_DSO_TELEM: "DSO_TELEM",
    CMD_AWG_TELEM: "AWG_TELEM",
    CMD_AWG_APPLY: "AWG_APPLY",
    CMD_AWG_OUTPUT: "AWG_OUTPUT",
    CMD_DMM_TELEM: "DMM_TELEM",
    CMD_DMM_SET: "DMM_SET",
    CMD_DMM_HOLD: "DMM_HOLD",
    CMD_DMM_REL: "DMM_REL",
    CMD_PD_TELEM: "PD_TELEM",
    CMD_PD_REQUEST: "PD_REQUEST",
    CMD_DSO_SET: "DSO_SET",
    CMD_DSO_PAUSE: "DSO_PAUSE",
    CMD_DSO_SNAP: "DSO_SNAP",
    CMD_DSO_WAVE: "DSO_WAVE",
}

# ---------------------------------------------------------------- 状态码
ST_OK = 0
ST_E_PARAM = 1
ST_E_FS = 2
ST_E_NOTFOUND = 3
ST_E_TOOBIG = 4
ST_E_BUSY = 5
ST_E_UNSUPPORTED = 6
ST_E_CRC = 7
ST_E_STATE = 8

STATUS_TEXT = {
    ST_OK: "成功",
    ST_E_PARAM: "参数错误",
    ST_E_FS: "文件系统错误",
    ST_E_NOTFOUND: "文件不存在",
    ST_E_TOOBIG: "数据过长",
    ST_E_BUSY: "设备忙",
    ST_E_UNSUPPORTED: "不支持的命令",
    ST_E_CRC: "校验失败",
    ST_E_STATE: "设备当前界面不允许该操作（APP 控制需设备运行该 APP；文件传输/升级需切到主界面）",
}

FAULT_NAMES = {0: "正常", 1: "OVP（过压）", 2: "OCP（过流）", 3: "SCP（短路）"}
ALERT_NAMES = {0: "正常", 1: "OVP（过压）", 2: "OCP（过流）", 3: "SCP（短路）", 4: "DAC 未就绪"}

# 只用于界面文字；下标与固件枚举/表顺序一致（协议仍只传数值下标）
DSO_TIME_BASE_LABELS = ["1us", "2us", "5us", "10us", "20us", "50us", "100us", "200us",
                        "500us", "1ms", "2ms", "5ms", "10ms", "20ms", "50ms", "100ms"]
DSO_VDIV_LABELS = ["10mV", "20mV", "50mV", "100mV", "200mV", "500mV", "1V", "2V"]
DSO_TIME_BASE_SECONDS = [1e-6, 2e-6, 5e-6, 10e-6, 20e-6, 50e-6, 100e-6, 200e-6,
                         500e-6, 1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3]
AWG_WAVE_NAMES = ["正弦波形", "矩形波形", "锯形波形", "直流信号", "半波信号", "全波信号",
                  "正阶梯波", "反阶梯波", "指数上升", "指数下降", "多音信号", "辛克脉冲",
                  "洛伦兹波", "随机噪声"]
DMM_PAGE_NAMES = {0: "电压", 1: "电流", 2: "电阻", 3: "二极管/通断"}
DMM_PAGE_CHOICES = [0, 1, 2, 3]
PD_VOLT_TEXT = ["5V", "9V", "12V", "15V", "20V", "28V"]
PD_VOLT_MV = [5000, 9000, 12000, 15000, 20000, 28000]


def parse_dps_telemetry(data: bytes) -> dict:
    """解析 CMD_DPS_TELEM 的 26 字节负载；数值统一给出整型毫单位与换算后的浮点。"""
    if len(data) < DPS_TELEM_SIZE:
        raise ValueError("DPS 遥测长度不足（%d/%d）" % (len(data), DPS_TELEM_SIZE))
    ver, app, mode, out, fault, alert = struct.unpack_from("<6B", data, 0)
    v_mv, i_ma, p_mw = struct.unpack_from("<iii", data, 8)
    tv_mv, ti_ma = struct.unpack_from("<HH", data, 20)
    return {
        "version": ver, "app": app, "app_name": APP_NAMES.get(app, "未知(%d)" % app),
        "mode": "CC" if mode else "CV", "mode_id": mode,
        "output_on": bool(out), "fault": fault, "fault_name": FAULT_NAMES.get(fault, "未知(%d)" % fault),
        "alert": alert, "alert_name": ALERT_NAMES.get(alert, "未知(%d)" % alert),
        "voltage_mv": v_mv, "current_ma": i_ma, "power_mw": p_mw,
        "target_voltage_mv": tv_mv, "target_current_ma": ti_ma,
        "voltage": v_mv / 1000.0, "current": i_ma / 1000.0, "power": p_mw / 1000.0,
        "target_voltage": tv_mv / 1000.0, "target_current": ti_ma / 1000.0,
    }

def _app_head(data: bytes, size: int, name: str):
    if len(data) < size:
        raise ValueError("%s 遥测长度不足（%d/%d）" % (name, len(data), size))
    return data[0], data[1]


def parse_dso_telemetry(data: bytes) -> dict:
    """解析 CMD_DSO_TELEM（64 字节）：只读测量/设置快照，不包含波形采样点。"""
    ver, app = _app_head(data, DSO_TELEM_SIZE, "DSO")
    tb, vdiv, couple, edge, trig, flags, tvalid = struct.unpack_from("<7B", data, 2)
    freq_hz, duty_x100 = struct.unpack_from("<II", data, 12)
    vpp, vmax, vmin, vavg, vrms = struct.unpack_from("<5i", data, 20)
    rise, fall, posw, negw, sr = struct.unpack_from("<5I", data, 40)
    return {
        "version": ver, "app": app, "app_name": APP_NAMES.get(app, "未知(%d)" % app),
        "time_base": tb, "time_base_text": DSO_TIME_BASE_LABELS[tb] if tb < len(DSO_TIME_BASE_LABELS) else str(tb),
        "v_div": vdiv, "v_div_text": DSO_VDIV_LABELS[vdiv] if vdiv < len(DSO_VDIV_LABELS) else str(vdiv),
        "couple": couple, "couple_text": "AC" if couple else "DC",
        "edge": edge, "edge_text": "下降沿" if edge else "上升沿",
        "trigger_mode": trig, "trigger_mode_text": "单次" if trig else "自动",
        "paused": bool(flags & 0x01), "meas_valid": bool(flags & 0x02),
        "clipped": bool(flags & 0x04), "overlay_on": bool(flags & 0x08),
        "timing_valid": tvalid,
        "timing_ok": {"rise": bool(tvalid & 0x01), "fall": bool(tvalid & 0x02),
                       "pos_width": bool(tvalid & 0x04), "neg_width": bool(tvalid & 0x08)},
        "freq_hz": freq_hz, "duty_pct_x100": duty_x100, "duty_pct": duty_x100 / 100.0,
        "vpp_mv": vpp, "vmax_mv": vmax, "vmin_mv": vmin, "vavg_mv": vavg, "vrms_mv": vrms,
        "vpp": vpp / 1000.0, "vmax": vmax / 1000.0, "vmin": vmin / 1000.0,
        "vavg": vavg / 1000.0, "vrms": vrms / 1000.0,
        "rise_time_ns": rise, "fall_time_ns": fall,
        "pos_width_ns": posw, "neg_width_ns": negw,
        "sample_rate_hz": sr,
    }


def parse_dso_frame_meta(data: bytes) -> dict:
    """解析 CMD_DSO_SNAP 的 16 字节元数据；采样点与这些设置来自同一暂停帧。"""
    if len(data) < DSO_FRAME_META_SIZE:
        raise ValueError("DSO 快照元数据长度不足（%d/%d）" % (len(data), DSO_FRAME_META_SIZE))
    ver, tb, vdiv, couple, edge, trig, flags, _reserved = struct.unpack_from("<8B", data, 0)
    total = struct.unpack_from("<H", data, 8)[0]
    sample_rate = struct.unpack_from("<I", data, 10)[0]
    if ver != DSO_FRAME_VERSION:
        raise ValueError("不支持的 DSO 快照布局版本 %d" % ver)
    if tb >= len(DSO_TIME_BASE_LABELS) or vdiv >= len(DSO_VDIV_LABELS):
        raise ValueError("DSO 快照包含未知档位")
    return {
        "version": ver, "time_base": tb, "time_base_text": DSO_TIME_BASE_LABELS[tb],
        "time_base_s": DSO_TIME_BASE_SECONDS[tb], "time_span_s": 24.0 * DSO_TIME_BASE_SECONDS[tb],
        "v_div": vdiv, "v_div_text": DSO_VDIV_LABELS[vdiv],
        "couple": couple, "couple_text": "AC" if couple else "DC",
        "edge": edge, "edge_text": "下降沿" if edge else "上升沿",
        "trigger_mode": trig, "trigger_mode_text": "单次" if trig else "自动",
        "paused": bool(flags & 0x01), "meas_valid": bool(flags & 0x02),
        "clipped": bool(flags & 0x04), "overlay_on": bool(flags & 0x08),
        "total": total, "sample_rate_hz": sample_rate,
    }


def parse_awg_telemetry(data: bytes) -> dict:
    """解析 CMD_AWG_TELEM（24 字节）：当前波形、参数与输出状态。"""
    ver, app = _app_head(data, AWG_TELEM_SIZE, "AWG")
    wave, out = data[2], data[3]
    freq, duty, amp_mv, bias_mv = struct.unpack_from("<IIii", data, 4)
    return {
        "version": ver, "app": app, "app_name": APP_NAMES.get(app, "未知(%d)" % app),
        "wave": wave, "wave_name": AWG_WAVE_NAMES[wave] if wave < len(AWG_WAVE_NAMES) else "未知(%d)" % wave,
        "output_on": bool(out), "freq_hz": freq, "duty_pct": duty,
        "amp_mv": amp_mv, "bias_mv": bias_mv,
        "amp_v": amp_mv / 1000.0, "bias_v": bias_mv / 1000.0,
    }


def parse_dmm_telemetry(data: bytes) -> dict:
    """解析 CMD_DMM_TELEM（20 字节）：主读数单位随页面变化，value 为 IEEE754 小端 float。"""
    ver, app = _app_head(data, DMM_TELEM_SIZE, "DMM")
    page, hold, rel, rng, ol, shorted = struct.unpack_from("<6B", data, 2)
    value = struct.unpack_from("<f", data, 8)[0]
    return {
        "version": ver, "app": app, "app_name": APP_NAMES.get(app, "未知(%d)" % app),
        "page": page, "page_name": DMM_PAGE_NAMES.get(page, "未知(%d)" % page),
        "hold": bool(hold), "rel_on": bool(rel), "res_range": rng,
        "range_text": "30KΩ档" if rng else "2KΩ档",
        "ol": bool(ol), "shorted": bool(shorted), "value": value,
    }


def parse_pd_telemetry(data: bytes) -> dict:
    """解析 CMD_PD_TELEM（24 字节）：CH224A 状态位、待协商档位与 INA226 输入测量。"""
    ver, app = _app_head(data, PD_TELEM_SIZE, "PD")
    online, sel, pending, status_raw = struct.unpack_from("<4B", data, 2)
    cur_ma, pend_mv = struct.unpack_from("<HH", data, 8)
    vin, iin, pin = struct.unpack_from("<iii", data, 12)
    return {
        "version": ver, "app": app, "app_name": APP_NAMES.get(app, "未知(%d)" % app),
        "online": bool(online), "sel": sel, "sel_text": PD_VOLT_TEXT[sel] if sel < len(PD_VOLT_TEXT) else str(sel),
        "pending": bool(pending), "pending_mv": pend_mv,
        "status_raw": status_raw,
        "bits": {"bc12": bool(status_raw & 0x01), "qc2": bool(status_raw & 0x02),
                 "qc3": bool(status_raw & 0x04), "pd": bool(status_raw & 0x08),
                 "epr_active": bool(status_raw & 0x10), "epr_exist": bool(status_raw & 0x20),
                 "avs": bool(status_raw & 0x40)},
        "cur_limit_ma": cur_ma, "input_voltage_mv": vin, "input_current_ma": iin, "input_power_mw": pin,
        "input_voltage": vin / 1000.0, "input_current": iin / 1000.0, "input_power": pin / 1000.0,
    }

# FRESULT -> 文本（FRESULT 为固件 FATFS 返回值）
FRESULT_TEXT = {
    0: "OK",
    1: "磁盘错误",
    2: "内部错误",
    3: "未就绪",
    4: "文件不存在",
    5: "路径不存在",
    6: "路径无效",
    7: "名称无效",
    8: "写保护",
    9: "介质无效",
    10: "无空闲簇",
    11: "根目录已满",
    12: "格式化未完成",
    13: "卷已挂载",
    14: "卷未挂载",
    15: "打开文件过多",
    16: "文件已存在",
    17: "文件被占用",
    18: "名称为空",
    19: "文件过大",
}

# ---------------------------------------------------------------- CRC16
def _make_crc_table():
    table = []
    for i in range(256):
        crc = i << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else ((crc << 1) & 0xFFFF)
        table.append(crc)
    return table


_CRC_TABLE = _make_crc_table()


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ _CRC_TABLE[((crc >> 8) ^ b) & 0xFF]
    return crc


def build_frame(cmd: int, seq: int, payload: bytes = b"") -> bytes:
    """组一帧：A5 5A LEN(2) CMD SEQ PAYLOAD CRC(2)"""
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload 过长")
    body = struct.pack("<HBB", len(payload), cmd & 0xFF, seq & 0xFF) + payload
    return bytes((SOF0, SOF1)) + body + struct.pack("<H", crc16(body))


class FrameParser:
    """字节流 -> 完整帧。与固件里的重组算法等价：逐字节找帧头，长度/校验非法就丢 1 字节重同步。"""

    def __init__(self) -> None:
        self._buf = bytearray()

    def reset(self) -> None:
        self._buf.clear()

    def feed(self, data: bytes):
        """喂入原始字节，返回本次解析出的完整帧列表 [(cmd, seq, payload), ...]"""
        frames = []
        if not data:
            return frames
        self._buf.extend(data)
        if len(self._buf) > 4096:          # 防御：异常流不要无限增长
            del self._buf[:-1024]

        while True:
            if len(self._buf) < 2:
                return frames
            i = 0
            while i + 1 < len(self._buf):
                if self._buf[i] == SOF0 and self._buf[i + 1] == SOF1:
                    break
                i += 1
            if i + 1 >= len(self._buf):
                if self._buf[-1] == SOF0:
                    self._buf = bytearray([SOF0])
                else:
                    self._buf.clear()
                return frames
            if i:
                del self._buf[:i]

            if len(self._buf) < HDR_SIZE:
                return frames
            length = self._buf[2] | (self._buf[3] << 8)
            if length > MAX_PAYLOAD:
                del self._buf[:1]
                continue
            total = HDR_SIZE + length + 2
            if len(self._buf) < total:
                return frames
            calc = crc16(bytes(self._buf[2:2 + 4 + length]))
            recv = self._buf[total - 2] | (self._buf[total - 1] << 8)
            if calc != recv:
                del self._buf[:1]
                continue
            cmd = self._buf[4]
            seq = self._buf[5]
            payload = bytes(self._buf[HDR_SIZE:HDR_SIZE + length])
            del self._buf[:total]
            frames.append((cmd, seq, payload))


# ---------------------------------------------------------------- CRC32（升级包用）
def crc32(data: bytes, crc: int = 0) -> int:
    """标准 CRC-32（poly 0xEDB88320，初值 0xFFFFFFFF，结果取反），与固件 Boot_Crc32 一致。
    支持增量：crc32(b, crc32(a)) == crc32(a + b)。"""
    return zlib.crc32(data, crc) & 0xFFFFFFFF


class DeviceError(Exception):
    """设备返回了非 OK 状态码"""

    def __init__(self, status: int, detail: str = ""):
        self.status = status
        text = STATUS_TEXT.get(status, "未知错误(0x%02X)" % status)
        if detail:
            text = "%s：%s" % (text, detail)
        super().__init__(text)


class LinkError(Exception):
    """链路异常：未连接、超时、USB 断开等"""
