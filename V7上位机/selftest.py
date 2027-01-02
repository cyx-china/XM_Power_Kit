# -*- coding: utf-8 -*-
"""
无硬件自检：验证协议编解码与上位机逻辑（不需要连接设备）。

在 V7上位机 目录下运行：
    python selftest.py
"""
from __future__ import annotations

import os
import struct
import sys
import types

# ---- 未安装 pyserial 时用空壳顶替，保证本文件可以独立运行 ----
try:
    import serial  # noqa: F401
except Exception:
    ser_mod = types.ModuleType("serial")

    class SerialException(Exception):
        pass

    class _DummySerial:
        def __init__(self, *a, **k):
            raise SerialException("no serial port")

    ser_mod.SerialException = SerialException
    ser_mod.Serial = _DummySerial
    tools_mod = types.ModuleType("serial.tools")
    ports_mod = types.ModuleType("serial.tools.list_ports")
    ports_mod.comports = lambda: []
    tools_mod.list_ports = ports_mod
    ser_mod.tools = tools_mod
    sys.modules["serial"] = ser_mod
    sys.modules["serial.tools"] = tools_mod
    sys.modules["serial.tools.list_ports"] = ports_mod

import ota as OTA
import params as P
import protocol as PR
from device import Device


def PR_parse_head(head: bytes) -> dict:
    """把设备包头解析成模拟器内部结构（用上位机同一套代码校验）"""
    info = OTA.parse_head(head)
    return {"version": info["version"], "size": info["image_size"], "crc": info["image_crc"]}


# ============================================================ 模拟设备
class SimDevice:
    def __init__(self):
        self.parser = PR.FrameParser()
        self.files = {"/font/demo.bin": bytearray(bytes(range(256)) * 4)}
        self.dirs = {"/", "/font"}
        self.params = bytearray(P.PARAM_TOTAL_BYTES)
        struct.pack_into("<h", self.params, 0, 123)
        struct.pack_into("<f", self.params, 4, 1.2345)

        # OTA 状态
        self.ota_head = None
        self.ota_image = bytearray()
        self.ota_prev = None
        self.ota_state = 0
        self.ota_fail = 0
        self.ota_req = False
        self.maint = False           # True 表示模拟停在 bootloader 维护模式
        # DPS / APP 模拟状态（与固件 AppListType、DPS 遥测布局对应）
        self.app = PR.APP_HOME
        self.output_on = False
        self.mode = 0
        self.fault = 0
        self.alert = 0
        self.voltage_v = 12.0
        self.current_a = 2.0
        self.target_v = 5.0
        self.target_i = 2.0
        # 其余 APP 模拟状态
        self.awg_wave = 0
        self.awg_output = False
        self.awg_freq = 1000
        self.awg_duty = 50
        self.awg_amp_mv = 1000
        self.awg_bias_mv = 0
        self.dmm_page = 0
        self.dmm_hold = False
        self.dmm_rel = False
        self.dmm_range = 0
        self.dmm_ol = False
        self.dmm_short = False
        self.dmm_value = 1.2345
        self.pd_online = True
        self.pd_sel = 0
        self.pd_pending = False
        self.pd_status_raw = 0x3F
        self.pd_cur_limit = 3000
        self.pd_pending_mv = 0
        self.vin = 12.0
        self.iin = 1.0
        self.pin = 12.0
        self.dso_paused = False
        self.dso_meas_valid = True
        self.dso_clipped = False
        self.dso_overlay = False
        self.dso_timing_valid = 0x0F
        self.dso_time_base = 7
        self.dso_vdiv = 5
        self.dso_couple = 0
        self.dso_edge = 0
        self.dso_trigger = 0
        self.dso_snapshot = None
        self.dso_frame = bytes(((i * 7) % 256) for i in range(601))

    def feed(self, data: bytes) -> bytes:
        out = []
        for cmd, seq, payload in self.parser.feed(data):
            try:
                resp = self._handle(cmd, payload)
            except Exception as exc:                      # noqa: BLE001
                resp = bytes([PR.ST_E_FS, 0]) + str(exc).encode()
            out.append(PR.build_frame(cmd, seq, resp))
        return b"".join(out)

    def _path(self, payload, i=1, n=None):
        if n is None:
            n = payload[0]
        return payload[i:i + n].decode("utf-8")

    def _handle(self, cmd, p):
        if (not self.maint and self.app != PR.APP_HOME and cmd in (
                PR.CMD_FS_READ, PR.CMD_FS_WRITE, PR.CMD_FS_DELETE, PR.CMD_FS_RENAME,
                PR.CMD_FS_MKDIR, PR.CMD_OTA_BEGIN, PR.CMD_OTA_DATA,
                PR.CMD_OTA_COMMIT, PR.CMD_OTA_ROLLBACK)):
            return bytes([PR.ST_E_STATE])

        if cmd == PR.CMD_SYS_INFO:
            if self.maint:
                ver = b"XM Power Kit Bootloader"
                features = 0x001D          # USB|FS|OTA|维护模式
            else:
                ver = b"STM32F407VE.TEST.Rel.9999"
                features = 0x00EF          # USB|BT|FS|OTA|DPS + APPS + DSO 扩展远程命令
            body = bytes([PR.PROTO_VER, len(ver)]) + ver
            body += bytes([0 if self.maint else P.PARAM_TOTAL_COUNT])
            body += struct.pack("<HHII", 0 if self.maint else P.PARAM_TOTAL_BYTES,
                                features, 0 if self.maint else 115200, 0)
            body += struct.pack("<II", 32768, 20000)
            return b"\x00" + body

        if cmd == PR.CMD_APP_SWITCH:
            if len(p) < 1 or not (PR.APP_HOME <= p[0] <= PR.APP_PD):
                return bytes([PR.ST_E_PARAM])
            app = p[0]
            if app != self.app:
                if self.app == PR.APP_POWER:
                    self.output_on = False
                self.app = app
                if app == PR.APP_POWER:
                    # 设备每次进入电源 APP 都强制 5V/2A、输出关闭
                    self.target_v, self.target_i = 5.0, 2.0
                    self.output_on = False
                    self.fault = 0
                    self.alert = 0
            return b"\x00"

        if cmd == PR.CMD_DPS_TELEM:
            v_mv = int(round(self.voltage_v * 1000.0))
            i_ma = int(round(self.current_a * 1000.0))
            data = struct.pack("<6B2xiiiHH2x", PR.DPS_TELEM_VERSION, self.app, self.mode,
                               1 if self.output_on else 0, self.fault, self.alert,
                               v_mv, i_ma, int(round(self.voltage_v * self.current_a * 1000.0)),
                               int(round(self.target_v * 1000.0)), int(round(self.target_i * 1000.0)))
            return b"\x00" + data

        if cmd == PR.CMD_DPS_SET_TARGET:
            if self.app != PR.APP_POWER:
                return bytes([PR.ST_E_STATE])
            if len(p) < 4:
                return bytes([PR.ST_E_PARAM])
            mv, ma = struct.unpack("<HH", p[:4])
            if not (1000 <= mv <= 36000 and 100 <= ma <= 10000):
                return bytes([PR.ST_E_PARAM])
            if self.fault or self.alert:
                return bytes([PR.ST_E_BUSY])
            self.target_v, self.target_i = mv / 1000.0, ma / 1000.0
            return b"\x00"

        if cmd == PR.CMD_DPS_SET_OUTPUT:
            if self.app != PR.APP_POWER:
                return bytes([PR.ST_E_STATE])
            if len(p) < 1 or p[0] > 1:
                return bytes([PR.ST_E_PARAM])
            if p[0]:
                if self.fault or self.alert:
                    return bytes([PR.ST_E_BUSY])
                self.fault = 0
                self.alert = 0
                self.output_on = True
            else:
                self.output_on = False
            return b"\x00"

        if cmd == PR.CMD_DPS_CLEAR_ALERT:
            if self.app != PR.APP_POWER:
                return bytes([PR.ST_E_STATE])
            self.fault = 0
            self.alert = 0
            return b"\x00"

        # ---------------- DSO / AWG / DMM / PD 遥测与远程控制（模拟） ----------------
        if cmd == PR.CMD_DSO_TELEM:
            flags = ((1 if self.dso_paused else 0) | (2 if self.dso_meas_valid else 0) |
                     (4 if self.dso_clipped else 0) | (8 if self.dso_overlay else 0))
            data = bytearray(64)
            data[:9] = bytes([PR.DSO_TELEM_VERSION, self.app, self.dso_time_base,
                              self.dso_vdiv, self.dso_couple, self.dso_edge,
                              self.dso_trigger,
                              flags, self.dso_timing_valid])
            struct.pack_into("<II", data, 12, 1000, 5000)
            struct.pack_into("<5i", data, 20, 2000, 1000, -1000, 0, 707)
            struct.pack_into("<5I", data, 40, 1000000, 1000000, 500000, 500000, 600000)
            return b"\x00" + bytes(data)

        if cmd == PR.CMD_DSO_SET:
            if len(p) < 5 or p[0] > 15 or p[1] > 7 or any(v > 1 for v in p[2:5]):
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_DSO:
                return bytes([PR.ST_E_STATE])
            (self.dso_time_base, self.dso_vdiv, self.dso_couple,
             self.dso_edge, self.dso_trigger) = tuple(p[:5])
            self.dso_snapshot = None
            return b"\x00"

        if cmd == PR.CMD_DSO_PAUSE:
            if len(p) < 1 or p[0] > 1:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_DSO:
                return bytes([PR.ST_E_STATE])
            self.dso_paused = bool(p[0])
            if not self.dso_paused:
                self.dso_snapshot = None
            return b"\x00"

        if cmd == PR.CMD_DSO_SNAP:
            if self.app != PR.APP_DSO or not self.dso_paused:
                return bytes([PR.ST_E_STATE])
            self.dso_snapshot = self.dso_frame
            flags = 1 | (2 if self.dso_meas_valid else 0) | (4 if self.dso_clipped else 0) | (8 if self.dso_overlay else 0)
            meta = struct.pack("<8BHI2x", PR.DSO_FRAME_VERSION, self.dso_time_base,
                               self.dso_vdiv, self.dso_couple, self.dso_edge,
                               self.dso_trigger, flags, 0, len(self.dso_snapshot), 600000)
            return b"\x00" + meta

        if cmd == PR.CMD_DSO_WAVE:
            if len(p) < 4:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_DSO:
                return bytes([PR.ST_E_STATE])
            if self.dso_snapshot is None:
                return bytes([PR.ST_E_STATE])
            offset, count = struct.unpack_from("<HH", p, 0)
            if count == 0 or count > PR.DSO_WAVE_CHUNK or offset + count > len(self.dso_snapshot):
                return bytes([PR.ST_E_PARAM])
            data = self.dso_snapshot[offset:offset + count]
            return b"\x00" + struct.pack("<HHH", len(self.dso_snapshot), offset, len(data)) + data

        if cmd == PR.CMD_AWG_TELEM:
            data = struct.pack("<4BIIii4x", PR.AWG_TELEM_VERSION, self.app, self.awg_wave,
                               1 if self.awg_output else 0, self.awg_freq, self.awg_duty,
                               self.awg_amp_mv, self.awg_bias_mv)
            return b"\x00" + data

        if cmd == PR.CMD_AWG_APPLY:
            if len(p) < 8:
                return bytes([PR.ST_E_PARAM])
            wave, freq, duty, amp, bias = struct.unpack_from("<BHBhh", p, 0)
            if not (wave < 14 and 10 <= freq <= 50000 and 1 <= duty <= 100 and
                    0 <= amp <= 4950 and -4950 <= bias <= 4950):
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_AWG:
                return bytes([PR.ST_E_STATE])
            self.awg_wave, self.awg_freq, self.awg_duty = wave, freq, duty
            self.awg_amp_mv, self.awg_bias_mv = amp, bias
            return b"\x00"

        if cmd == PR.CMD_AWG_OUTPUT:
            if len(p) < 1 or p[0] > 1:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_AWG:
                return bytes([PR.ST_E_STATE])
            self.awg_output = bool(p[0])
            return b"\x00"

        if cmd == PR.CMD_DMM_TELEM:
            data = struct.pack("<8Bf8x", PR.DMM_TELEM_VERSION, self.app, self.dmm_page,
                               1 if self.dmm_hold else 0, 1 if self.dmm_rel else 0,
                               self.dmm_range, 1 if self.dmm_ol else 0,
                               1 if self.dmm_short else 0, self.dmm_value)
            return b"\x00" + data

        if cmd == PR.CMD_DMM_SET:
            if len(p) < 1 or p[0] >= 4:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_DMM:
                return bytes([PR.ST_E_STATE])
            if p[0] != self.dmm_page:
                self.dmm_page = p[0]
                self.dmm_hold = False
                self.dmm_rel = False
            return b"\x00"

        if cmd == PR.CMD_DMM_HOLD:
            if len(p) < 1 or p[0] > 1:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_DMM:
                return bytes([PR.ST_E_STATE])
            self.dmm_hold = bool(p[0])
            return b"\x00"

        if cmd == PR.CMD_DMM_REL:
            if self.app != PR.APP_DMM:
                return bytes([PR.ST_E_STATE])
            if self.dmm_page == 3:
                return bytes([PR.ST_E_BUSY])
            self.dmm_rel = not self.dmm_rel
            return b"\x00"

        if cmd == PR.CMD_PD_TELEM:
            data = struct.pack("<6B2xHHiii", PR.PD_TELEM_VERSION, self.app,
                               1 if self.pd_online else 0, self.pd_sel,
                               1 if self.pd_pending else 0, self.pd_status_raw,
                               self.pd_cur_limit, self.pd_pending_mv,
                               int(round(self.vin * 1000)), int(round(self.iin * 1000)),
                               int(round(self.pin * 1000)))
            return b"\x00" + data

        if cmd == PR.CMD_PD_REQUEST:
            if len(p) < 1 or p[0] >= 6:
                return bytes([PR.ST_E_PARAM])
            if self.app != PR.APP_PD:
                return bytes([PR.ST_E_STATE])
            if not self.pd_online:
                return bytes([PR.ST_E_BUSY])
            if p[0] == 5 and not (self.pd_status_raw & 0x20):
                return bytes([PR.ST_E_BUSY])
            self.pd_sel = p[0]
            self.pd_pending = True
            self.pd_pending_mv = PR.PD_VOLT_MV[p[0]]
            self.pin = self.vin * self.iin
            return b"\x00"

        if cmd == PR.CMD_PARAM_GET:
            return b"\x00" + bytes(self.params)

        if cmd == PR.CMD_PARAM_SET:
            assert len(p) == P.PARAM_TOTAL_BYTES, len(p)
            self.params = bytearray(p)
            return b"\x00"

        if cmd == PR.CMD_FS_INFO:
            return b"\x00" + struct.pack("<II", 32768, 20000)

        if cmd == PR.CMD_FS_LIST:
            plen = p[0]
            path = self._path(p, 1, plen)
            start, maxn = struct.unpack("<HB", p[1 + plen:4 + plen])
            names = []
            prefix = "/" if path == "/" else path + "/"
            for d in sorted(self.dirs):
                if d != "/" and d.rsplit("/", 1)[0] == (path.rstrip("/") or "/"):
                    names.append((d.rsplit("/", 1)[-1], 0x10, 0))
            for f, content in sorted(self.files.items()):
                if f.rsplit("/", 1)[0] == (path.rstrip("/") or "/"):
                    names.append((f.rsplit("/", 1)[-1], 0x20, len(content)))
            names = names[start:start + maxn]
            body = bytearray([len(names)])
            nxt = 0xFFFF if start + len(names) >= len(names) + start else start + len(names)
            body += struct.pack("<H", nxt if start + len(names) < len(names) + start else 0xFFFF)
            for name, attr, size in names:
                nb = name.encode()
                body += bytes([attr]) + struct.pack("<I", size) + bytes([len(nb)]) + nb
            return b"\x00" + bytes(body)

        if cmd == PR.CMD_FS_READ:
            plen = p[0]
            path = self._path(p, 1, plen)
            off, length = struct.unpack("<IH", p[1 + plen:7 + plen])
            data = self.files.get(path)
            if data is None:
                return bytes([PR.ST_E_NOTFOUND, 4])
            chunk = bytes(data[off:off + length])
            return b"\x00" + struct.pack("<H", len(chunk)) + chunk

        if cmd == PR.CMD_FS_WRITE:
            plen = p[0]
            path = self._path(p, 1, plen)
            off, length = struct.unpack("<IH", p[1 + plen:7 + plen])
            chunk = p[7 + plen:7 + plen + length]
            if off == 0:
                self.files[path] = bytearray()
            buf = self.files.setdefault(path, bytearray())
            if len(buf) < off:
                buf.extend(b"\x00" * (off - len(buf)))
            buf[off:off + len(chunk)] = chunk
            return b"\x00" + struct.pack("<H", len(chunk))

        if cmd == PR.CMD_FS_DELETE:
            path = self._path(p)
            if path in self.files:
                del self.files[path]
                return b"\x00"
            if path in self.dirs:
                # 与 FATFS 的 f_unlink 一致：非空目录不能删
                prefix = path.rstrip("/") + "/"
                if any(k.startswith(prefix) for k in list(self.files) + list(self.dirs)):
                    return bytes([PR.ST_E_FS, 0]) + "目录非空".encode()
                self.dirs.discard(path)
                return b"\x00"
            return bytes([PR.ST_E_NOTFOUND, 4])

        if cmd == PR.CMD_FS_MKDIR:
            path = self._path(p)
            if path in self.dirs:
                return bytes([PR.ST_E_FS, 0]) + "已存在".encode()
            self.dirs.add(path)
            return b"\x00"

        if cmd == PR.CMD_FS_RENAME:
            l1 = p[0]
            old = p[1:1 + l1].decode()
            l2 = p[1 + l1]
            new = p[2 + l1:2 + l1 + l2].decode()
            if old in self.files:
                self.files[new] = self.files.pop(old)
            return b"\x00"

        if cmd == PR.CMD_FS_STAT:
            path = self._path(p)
            if path in self.dirs:
                return b"\x00" + bytes([0x10]) + struct.pack("<I", 0)
            if path in self.files:
                return b"\x00" + bytes([0x20]) + struct.pack("<I", len(self.files[path]))
            return bytes([PR.ST_E_NOTFOUND, 4])

        if cmd == PR.CMD_OTA_APPLY:
            # 维护模式：校验 /ota/FW.BIN 后写升级请求（真实设备随后重启搬运）
            pkg = self.files.get("/ota/FW.BIN")
            if not pkg:
                return bytes([PR.ST_E_NOTFOUND, 4])
            head = PR_parse_head(bytes(pkg[:PR.OTA_HEAD_SIZE]))
            self.ota_head = head
            self.ota_image = bytearray(pkg[PR.OTA_HEAD_SIZE:])
            self.ota_req = True
            return b"\x00"

        if cmd in (PR.CMD_FS_SYNC, PR.CMD_SYS_REBOOT, PR.CMD_SYS_BT_BAUD):
            return b"\x00"

        # ---------------- OTA ----------------
        if cmd == PR.CMD_OTA_INFO:
            good = self.ota_prev or {}
            head = self.ota_head or {}
            flags = (0x01 if self.ota_prev else 0) | (0x02 if self.ota_head else 0) | \
                    (0x04 if self.ota_req else 0)
            body = bytes([flags, 1 if self.ota_head else 0])
            body += struct.pack("<I", 303020)
            body += (good.get("version", "") or "").encode().ljust(32, b"\0")[:32]
            body += struct.pack("<I", good.get("size", 0))
            body += (head.get("version", "") or "").encode().ljust(32, b"\0")[:32]
            body += struct.pack("<I", head.get("size", 0))
            body += struct.pack("<I", head.get("crc", 0))
            body += bytes([self.ota_fail, self.ota_state])
            return b"\x00" + body

        if cmd == PR.CMD_OTA_BEGIN:
            assert len(p) == PR.OTA_HEAD_SIZE, len(p)
            info = PR_parse_head(p)
            self.ota_head = info
            self.ota_image = bytearray()
            return b"\x00" + struct.pack("<I", 0)

        if cmd == PR.CMD_OTA_DATA:
            off = struct.unpack("<I", p[0:4])[0]
            chunk = p[4:]
            expect = PR.OTA_HEAD_SIZE + len(self.ota_image)
            if off != expect:
                return bytes([PR.ST_E_PARAM]) + struct.pack("<I", expect)
            self.ota_image.extend(chunk)
            return b"\x00" + struct.pack("<I", len(self.ota_image))

        if cmd == PR.CMD_OTA_COMMIT:
            if self.ota_head is None:
                return bytes([PR.ST_E_PARAM])
            if len(self.ota_image) != self.ota_head["size"]:
                return bytes([PR.ST_E_PARAM])
            if PR.crc32(bytes(self.ota_image)) != self.ota_head["crc"]:
                return bytes([PR.ST_E_CRC])
            self.ota_prev = self.ota_head
            self.ota_req = True
            self.ota_state = 1
            return b"\x00"

        if cmd == PR.CMD_OTA_ABORT:
            self.ota_head = None
            self.ota_image = bytearray()
            return b"\x00"

        if cmd == PR.CMD_OTA_ROLLBACK:
            if not self.ota_prev:
                return bytes([PR.ST_E_NOTFOUND])
            self.ota_req = True
            return b"\x00"

        return bytes([PR.ST_E_UNSUPPORTED])


class FakeDevice(Device):
    def __init__(self):
        super().__init__()
        self.sim = SimDevice()
        self._rx = b""

    @property
    def is_open(self):
        return True

    def _write(self, data):
        self._rx += self.sim.feed(data)

    def _read_raw(self, timeout):
        if self._rx:
            data, self._rx = self._rx, b""
            return data
        return b""


# ============================================================ 测试
def main() -> int:
    # 1) CRC16 标准校验向量
    assert PR.crc16(b"123456789") == 0x29B1, hex(PR.crc16(b"123456789"))

    # 2) 帧往返
    frame = PR.build_frame(0x10, 7, b"\x01\x02\x03")
    assert frame[:2] == bytes((0xA5, 0x5A))
    assert PR.FrameParser().feed(frame) == [(0x10, 7, b"\x01\x02\x03")]

    # 3) 分片 + 噪声 + 坏帧重同步
    bad = bytes((0xA5, 0x5A, 0x03, 0x00, 0x10, 0x08, 1, 2, 3, 0x00, 0x00))
    data = b"\x00\x11" + frame + bad + frame
    parser = PR.FrameParser()
    got = []
    for i in range(0, len(data), 5):
        got.extend(parser.feed(data[i:i + 5]))
    assert len(got) == 2, got

    # 4) 参数编解码
    vals = {0: -5, 4: 42, 1: 3.5, 49: 80}
    raw = P.encode_params(vals)
    assert len(raw) == P.PARAM_TOTAL_BYTES
    back = P.decode_params(raw)
    assert back[0] == -5 and back[4] == 42 and abs(back[1] - 3.5) < 1e-6 and back[49] == 80
    # 新增参数尾部追加，不能挤动已有编号
    assert P.PARAM_TOTAL_COUNT == 62
    assert P.PARAM_BY_NAME["Screen_Rotate180"][0] == 57
    assert P.PARAM_BY_NAME["DDS_SwapDac"][0] == 58
    assert P.PARAM_BY_NAME["Screen_FlipHorizontal"][0] == 59
    flip = P.decode_params(P.encode_params({**vals, 59: 1}))[59]
    assert flip == 1

    # 5) 设备交互
    dev = FakeDevice()
    info = dev.get_info()
    assert info["firmware"].startswith("STM32F407VE"), info
    assert info["param_count"] == P.PARAM_TOTAL_COUNT

    cur = P.decode_params(dev.get_params_raw("current"))
    assert cur[0] == 123 and abs(cur[1] - 1.2345) < 1e-4, cur[0:2]

    entries = dev.fs_list("/font")
    names = [e["name"] for e in entries]
    assert names == ["demo.bin"], names
    assert entries[0]["size"] == 1024

    total, free = dev.fs_info()
    assert (total, free) == (32768, 20000)

    # 上传 -> 下载 一致性
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "_selftest_src.bin")
    dst = src + ".down"
    payload = bytes((i * 7) & 0xFF for i in range(1500))
    with open(src, "wb") as f:
        f.write(payload)
    dev.upload(src, "/font/up.bin")
    assert dev.fs_stat("/font/up.bin")[1] == len(payload)
    dev.download("/font/up.bin", dst, len(payload))
    with open(dst, "rb") as f:
        assert f.read() == payload
    os.remove(src)
    os.remove(dst)

    dev.fs_rename("/font/up.bin", "/font/up2.bin")
    assert "/font/up2.bin" in dev.sim.files
    dev.fs_delete("/font/up2.bin")
    assert "/font/up2.bin" not in dev.sim.files

    # 错误状态码 -> DeviceError
    try:
        dev.fs_delete("/font/nothing.bin")
        raise AssertionError("应当抛出 DeviceError")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_NOTFOUND

    # 6) OTA 升级包与升级流程
    image = bytes(200) + b"STM32F407VE.261108.Rel.0007\x00" + bytes(range(256)) * 8
    bin_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "_selftest_fw.bin")
    with open(bin_path, "wb") as f:
        f.write(image)
    try:
        pkg = OTA.make_package(bin_path)
        assert pkg["version"] == "STM32F407VE.261108.Rel.0007", pkg["version"]
        assert pkg["size"] == len(image)
        assert pkg["crc"] == PR.crc32(image)
        head_info = OTA.parse_head(pkg["head"])
        assert head_info["image_size"] == len(image)
        assert head_info["load_addr"] == PR.OTA_APP_ADDR
        assert head_info["board"] == "XM_Power_Kit_V7"

        # 偏移不符 -> OtaResync
        dev.ota_begin(pkg["head"])
        try:
            dev.ota_data(PR.OTA_HEAD_SIZE + 5, b"abc")
            raise AssertionError("应当抛 OtaResync")
        except PR.OtaResync as exc:
            assert exc.offset == PR.OTA_HEAD_SIZE
        dev.ota_abort()

        # 完整上传（含多块）
        dev.ota_upload(pkg["head"], bin_path)
        assert dev.sim.ota_req is True
        assert bytes(dev.sim.ota_image) == image

        info = dev.ota_info()
        assert info["has_prev"] and info["has_fw"]
        assert info["prev_version"] == pkg["version"]
        assert info["prev_size"] == len(image)
        assert info["state"] == 1
        dev.ota_rollback()
        assert dev.sim.ota_req is True

        # 版本识别失败时要求手动填写
        plain = b"\x00" * 64
        with open(bin_path, "wb") as f:
            f.write(plain)
        try:
            OTA.make_package(bin_path)
            raise AssertionError("没有版本串应当报错")
        except ValueError:
            pass
        with open(bin_path, "wb") as f:
            f.write(b"\x00" * 8 + b"STM32F407VE.261108.Rel.0007\x00" + bytes(200) * 2000)
        try:
            OTA.make_package(bin_path)       # 401 KB 还行，下面试超限
            big = b"\x00" * 8 + b"STM32F407VE.261108.Rel.0007\x00" + bytes(PR.OTA_APP_MAX)
            with open(bin_path, "wb") as f:
                f.write(big)
            OTA.make_package(bin_path)
            raise AssertionError("超过分区上限应当报错")
        except ValueError:
            pass
        # 7) 维护模式（bootloader 常驻）一键升级
        sim_maint = FakeDevice()
        sim_maint.sim.maint = True
        minfo = sim_maint.get_info()
        assert minfo["features"] & PR.FEATURE_MAINT, minfo
        assert sim_maint.maintenance is True
        assert sim_maint.get_info()["param_count"] == 0
        image2 = bytes(64) + b"STM32F407VE.261108.Rel.0007\x00" + bytes(range(128)) * 6
        with open(bin_path, "wb") as f:
            f.write(image2)
        pkg2 = OTA.make_package(bin_path)
        head2 = OTA.build_head(pkg2["version"], pkg2["size"], pkg2["crc"], pkg2["build_time"])
        sim_maint.ota_maintenance_upgrade(head2, bin_path)
        written = bytes(sim_maint.sim.files["/ota/FW.BIN"])
        # 上传后会按“当前文件”重建包头并回读校验，所以按同一套规则再算一遍比对
        fresh = OTA.make_package(bin_path)
        assert written == fresh["head"] + image2, (len(written), len(fresh["head"]) + len(image2))
        assert sim_maint.sim.ota_req is True
        assert bytes(sim_maint.sim.ota_image) == image2
    finally:
        if os.path.exists(bin_path):
            os.remove(bin_path)

    # 8) 批量操作：递归列举 / 上传目录 / 下载目录 / 删除目录
    _test_batch()

    # 9) DPS 遥测 / 远程设定 / 输出 / 清故障 / APP 切换 / 主界面门禁
    _test_remote_dps()

    # 10) DSO/AWG/DMM/PD 遥测与远程控制（模拟设备）
    _test_remote_apps()

    print("全部自检通过：协议编解码 / 参数 / 目录 / 上传 / 下载 / 重命名 / 删除 / 错误码 / "
          "OTA 升级包 / 维护模式一键升级 / 批量上传下载删除 / DPS 远程与 APP 门禁 / "
          "DSO/AWG/DMM/PD 遥测与控制")
    print("（含 DSO 设置/暂停帧快照与分段读取）")
    return 0


def _test_batch() -> None:
    import shutil
    import tempfile

    import filetree

    dev = FakeDevice()
    dev.sim.dirs.update({"/font/sub", "/images"})
    dev.sim.files["/font/sub/deep.bin"] = bytearray(b"deep" * 10)

    # 递归列举
    tree = dev.walk("/font")
    assert ("/font/sub", True, 0) in tree, tree
    assert ("/font/sub/deep.bin", False, 40) in tree, tree
    assert ("/font/demo.bin", False, 1024) in tree, tree

    # ensure_dir 幂等；同名文件不能被当目录
    dev.ensure_dir("/images")
    dev.ensure_dir("/images/new")
    assert "/images/new" in dev.sim.dirs
    try:
        dev.ensure_dir("/font/demo.bin")
        raise AssertionError("同名文件不该被当成目录")
    except PR.DeviceError:
        pass

    work = tempfile.mkdtemp(prefix="xmk_batch_")
    try:
        # 上传一个本地目录（递归建目录 + 按字节推进度）
        src_dir = os.path.join(work, "pack")
        os.makedirs(os.path.join(src_dir, "inner"))
        with open(os.path.join(src_dir, "a.bin"), "wb") as f:
            f.write(b"A" * 300)
        with open(os.path.join(src_dir, "inner", "b.bin"), "wb") as f:
            f.write(b"B" * 120)

        dirs, plan, total, skipped = filetree.build_upload_plan([src_dir], "/font")
        assert dirs == ["/font/pack", "/font/pack/inner"], dirs
        assert [p[1] for p in plan] == ["/font/pack/a.bin", "/font/pack/inner/b.bin"], plan
        assert total == 420 and not skipped
        for d in dirs:
            dev.ensure_dir(d)
        for local, remote, _size in plan:
            dev.upload(local, remote)
        assert bytes(dev.sim.files["/font/pack/inner/b.bin"]) == b"B" * 120

        # 下载目录：按远端结构镜像到本地
        out_dir = os.path.join(work, "out")
        os.makedirs(out_dir)
        dl_dirs, dl_files = filetree.build_download_plan(dev, ["/font/pack"])
        assert "pack/inner" in dl_dirs, dl_dirs
        assert [f[2] for f in dl_files] == ["pack/a.bin", "pack/inner/b.bin"], dl_files
        for rel in dl_dirs:
            os.makedirs(os.path.join(out_dir, *rel.split("/")), exist_ok=True)
        for remote, size, rel in dl_files:
            dev.download(remote, os.path.join(out_dir, *rel.split("/")), size)
        with open(os.path.join(out_dir, "pack", "inner", "b.bin"), "rb") as f:
            assert f.read() == b"B" * 120

        # 删除目录：先文件后目录（设备端不允许删非空目录）
        del_dirs, del_files = filetree.build_delete_plan(dev, ["/font/pack"])
        assert del_files == ["/font/pack/a.bin", "/font/pack/inner/b.bin"], del_files
        assert del_dirs == ["/font/pack/inner", "/font/pack"], del_dirs
        for rp in del_files + del_dirs:
            dev.fs_delete(rp)
        assert "/font/pack" not in dev.sim.dirs
        assert not any(k.startswith("/font/pack/") for k in dev.sim.files)

        # 顺序反了必须失败（验证我们确实依赖“深的先删”）
        dev.sim.dirs.add("/font/tmpdir")
        dev.sim.files["/font/tmpdir/x.bin"] = bytearray(b"x")
        try:
            dev.fs_delete("/font/tmpdir")
            raise AssertionError("非空目录应当删不掉")
        except PR.DeviceError:
            pass
        dev.fs_delete("/font/tmpdir/x.bin")
        dev.fs_delete("/font/tmpdir")

        # 空目录也能被 walk 到（下载时只需建目录）
        dev.sim.dirs.add("/font/empty")
        assert ("/font/empty", True, 0) in dev.walk("/font")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def _test_remote_dps() -> None:
    dev = FakeDevice()
    info = dev.get_info()
    assert info["features"] & PR.FEATURE_DPS, info

    t = dev.get_dps_telemetry()
    assert t["app"] == PR.APP_HOME and not t["output_on"], t
    dev.require_home_app()

    # 切到电源 APP：设备以 5V/2A、输出关闭启动
    dev.switch_app(PR.APP_POWER)
    t = dev.get_dps_telemetry()
    assert t["app"] == PR.APP_POWER
    assert t["target_voltage_mv"] == 5000 and t["target_current_ma"] == 2000, t
    assert t["output_on"] is False

    dev.set_dps_target(12.6, 3.4)
    t = dev.get_dps_telemetry()
    assert t["target_voltage_mv"] == 12600 and t["target_current_ma"] == 3400, t
    assert t["output_on"] is False
    assert abs(t["voltage"] - 12.0) < 1e-6 and abs(t["current"] - 2.0) < 1e-6
    assert abs(t["power"] - 24.0) < 1e-6

    for bad in ((0.9, 1.0), (36.1, 1.0), (5.0, 0.05), (5.0, 10.1)):
        try:
            dev.set_dps_target(*bad)
            raise AssertionError("越界目标应当被上位机拒绝")
        except ValueError:
            pass

    dev.set_dps_output(True)
    t = dev.get_dps_telemetry()
    assert t["output_on"] is True

    # 保护锁存：故障提示存在时不允许直接开输出/改目标；清除不会打开输出
    dev.sim.fault, dev.sim.alert, dev.sim.output_on = 1, 1, False
    t = dev.get_dps_telemetry()
    assert t["fault"] == 1 and t["alert"] == 1 and "OVP" in t["alert_name"]
    try:
        dev.set_dps_output(True)
        raise AssertionError("故障未清除时不应允许开输出")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_BUSY
    dev.clear_dps_alert()
    t = dev.get_dps_telemetry()
    assert t["fault"] == 0 and t["alert"] == 0 and t["output_on"] is False

    # 切离电源 APP 后，文件传输/升级命令被固件侧拒绝
    dev.switch_app(PR.APP_AWG)
    t = dev.get_dps_telemetry()
    assert t["app"] == PR.APP_AWG and t["output_on"] is False
    try:
        dev.fs_write("/font/x.bin", 0, b"abc")
        raise AssertionError("非主界面不应允许写文件")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_STATE, exc.status
    try:
        dev.require_home_app()
        raise AssertionError("非主界面不应通过上位机门禁")
    except PR.LinkError as exc:
        assert "主界面" in str(exc)
    if not dev.sim.maint:
        assert dev.fs_list("/") is not None          # 浏览目录仍允许

    # 回到主界面后门禁放行；校准 APP 不在远程可切换范围内
    dev.switch_app(PR.APP_HOME)
    dev.require_home_app()
    status, _ = dev.request_raw(PR.CMD_APP_SWITCH, bytes([PR.APP_CAL]))
    assert status == PR.ST_E_PARAM
    dev.switch_app(PR.APP_POWER)
    assert dev.get_dps_telemetry()["target_voltage_mv"] == 5000


def _test_remote_apps() -> None:
    dev = FakeDevice()
    info = dev.get_info()
    assert info["features"] & PR.FEATURE_APPS, info

    # DSO 只读快照：任何 APP 都可读，但 app 字段标明实时归属
    d = dev.get_dso_telemetry()
    assert d["app"] == PR.APP_HOME and d["freq_hz"] == 1000, d
    assert abs(d["duty_pct"] - 50.0) < 1e-9 and abs(d["vpp"] - 2.0) < 1e-9
    assert abs(d["vmax"] - 1.0) < 1e-9 and abs(d["vmin"] + 1.0) < 1e-9
    assert d["meas_valid"] and not d["clipped"] and d["sample_rate_hz"] == 600000
    assert d["timing_ok"] == {"rise": True, "fall": True, "pos_width": True, "neg_width": True}
    assert d["time_base_text"] == "200us" and d["v_div_text"] == "500mV"
    dev.sim.dso_clipped = True
    dev.sim.dso_paused = True
    dev.sim.dso_timing_valid = 0x05
    d = dev.get_dso_telemetry()
    assert d["clipped"] and d["paused"]
    assert d["timing_ok"]["rise"] and not d["timing_ok"]["fall"]
    assert d["timing_ok"]["pos_width"] and not d["timing_ok"]["neg_width"]

    # DSO 扩展远程控制：设置、暂停与暂停帧分段读取
    dev.sim.dso_paused = False
    dev.switch_app(PR.APP_DSO)
    assert info["features"] & PR.FEATURE_REMOTE_EXT, info
    dev.set_dso_settings(3, 2, 1, 1, 1)
    d = dev.get_dso_telemetry()
    assert d["time_base"] == 3 and d["v_div"] == 2, d
    assert d["couple"] == 1 and d["edge"] == 1 and d["trigger_mode"] == 1, d
    assert d["time_base_text"] == "10us" and d["v_div_text"] == "50mV"
    try:
        dev.capture_dso_frame()
        raise AssertionError("运行中不应抓取暂停帧")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_STATE, exc.status
    dev.set_dso_paused(True)
    d = dev.get_dso_telemetry()
    assert d["paused"], d
    frame = dev.capture_dso_frame()
    assert frame["total"] == 601 and len(frame["samples"]) == 601, frame
    assert frame["samples"] == dev.sim.dso_frame
    assert frame["time_base_text"] == "10us" and frame["v_div_text"] == "50mV"
    assert frame["couple_text"] == "AC" and frame["edge_text"] == "下降沿"
    assert frame["trigger_mode_text"] == "单次" and frame["time_base_s"] == 10e-6
    assert abs(frame["time_span_s"] - 240e-6) < 1e-12
    dev.set_dso_paused(False)
    try:
        dev.capture_dso_frame()
        raise AssertionError("恢复运行后快照应失效")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_STATE, exc.status
    dev.switch_app(PR.APP_AWG)
    try:
        dev.set_dso_settings(0, 0, 0, 0, 0)
        raise AssertionError("不在 DSO 时不应允许设置")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_STATE, exc.status

    dev.switch_app(PR.APP_HOME)
    # 不在 AWG 时控制命令被设备拒绝
    try:
        dev.set_awg_output(True)
        raise AssertionError("不在 AWG 时不应允许控制")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_STATE, exc.status

    dev.switch_app(PR.APP_AWG)
    a = dev.get_awg_telemetry()
    assert a["app"] == PR.APP_AWG and not a["output_on"], a
    assert a["wave"] == 0 and a["freq_hz"] == 1000 and a["duty_pct"] == 50
    assert a["amp_mv"] == 1000 and a["bias_mv"] == 0 and a["wave_name"] == "正弦波形"
    dev.awg_apply(2, 2500, 30, 2.5, -0.5)
    a = dev.get_awg_telemetry()
    assert a["wave"] == 2 and a["freq_hz"] == 2500 and a["duty_pct"] == 30
    assert a["amp_mv"] == 2500 and a["bias_mv"] == -500, a
    dev.set_awg_output(True)
    assert dev.get_awg_telemetry()["output_on"] is True
    for bad in ((14, 1000, 50, 1.0, 0.0), (0, 9, 50, 1.0, 0.0), (0, 50001, 50, 1.0, 0.0),
                (0, 1000, 0, 1.0, 0.0), (0, 1000, 50, 5.0, 0.0), (0, 1000, 50, 1.0, -5.0)):
        try:
            dev.awg_apply(*bad)
            raise AssertionError("越界 AWG 参数应当被上位机拒绝")
        except ValueError:
            pass
    a = dev.get_awg_telemetry()
    assert a["freq_hz"] == 2500 and a["output_on"] is True

    # DMM 页面/HOLD/REL
    dev.switch_app(PR.APP_DMM)
    m = dev.get_dmm_telemetry()
    assert m["app"] == PR.APP_DMM and m["page"] == 0 and m["page_name"] == "电压"
    assert not m["hold"] and not m["rel_on"] and abs(m["value"] - 1.2345) < 1e-6
    dev.set_dmm_hold(True)
    assert dev.get_dmm_telemetry()["hold"] is True
    dev.set_dmm_page(2)
    m = dev.get_dmm_telemetry()
    assert m["page"] == 2 and m["page_name"] == "电阻" and not m["hold"] and not m["rel_on"]
    dev.toggle_dmm_rel()
    assert dev.get_dmm_telemetry()["rel_on"] is True
    dev.set_dmm_page(3)
    m = dev.get_dmm_telemetry()
    assert m["page"] == 3 and not m["hold"] and not m["rel_on"]
    try:
        dev.toggle_dmm_rel()
        raise AssertionError("二极管页 REL 应被拒绝")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_BUSY
    dev.sim.dmm_ol = True
    dev.sim.dmm_short = True
    dev.sim.dmm_value = 12.0
    m = dev.get_dmm_telemetry()
    assert m["ol"] and m["shorted"] and m["value"] == 12.0, m
    for bad_page in (-1, 4):
        try:
            dev.set_dmm_page(bad_page)
            raise AssertionError("越界 DMM 页面应当被拒绝")
        except ValueError:
            pass

    # PD 遥测/请求/EPR 与在线门禁
    dev.switch_app(PR.APP_PD)
    p = dev.get_pd_telemetry()
    assert p["app"] == PR.APP_PD and p["online"] and p["sel"] == 0, p
    assert p["bits"]["pd"] and p["bits"]["epr_exist"] and p["bits"]["epr_active"]
    assert p["input_voltage_mv"] == 12000 and p["input_current_ma"] == 1000
    assert p["input_power_mw"] == 12000 and p["cur_limit_ma"] == 3000
    dev.request_pd_voltage(5)
    p = dev.get_pd_telemetry()
    assert p["sel"] == 5 and p["sel_text"] == "28V" and p["pending"] and p["pending_mv"] == 28000
    dev.sim.pd_pending = False
    dev.sim.pd_status_raw = 0x0F
    try:
        dev.request_pd_voltage(5)
        raise AssertionError("无 EPR 时 28V 应被设备拒绝")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_BUSY
    dev.sim.pd_online = False
    try:
        dev.request_pd_voltage(0)
        raise AssertionError("芯片离线时请求应被拒绝")
    except PR.DeviceError as exc:
        assert exc.status == PR.ST_E_BUSY
    try:
        dev.request_pd_voltage(6)
        raise AssertionError("越界 PD 档位应当被上位机拒绝")
    except ValueError:
        pass

    # 离开对应 APP 后所有控制命令都被固件拒绝（遥测仍可读）
    dev.switch_app(PR.APP_HOME)
    for fn, args in ((dev.set_awg_output, (True,)), (dev.awg_apply, (0, 1000, 50, 1.0, 0.0)),
                     (dev.set_dmm_page, (0,)), (dev.set_dmm_hold, (True,)),
                     (dev.toggle_dmm_rel, ()), (dev.request_pd_voltage, (0,))):
        try:
            fn(*args)
            raise AssertionError("非目标 APP 不应允许控制")
        except PR.DeviceError as exc:
            assert exc.status == PR.ST_E_STATE, (fn.__name__, exc.status)
    assert dev.get_dso_telemetry()["app"] == PR.APP_HOME
    dev.require_home_app()

if __name__ == "__main__":
    sys.exit(main())
