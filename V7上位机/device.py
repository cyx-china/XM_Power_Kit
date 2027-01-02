# -*- coding: utf-8 -*-
"""设备访问层：串口收发 + 请求/应答 + 高层操作（参数、文件）。"""
from __future__ import annotations

import os
import struct
import time

import serial
import serial.tools.list_ports

import params as P
from protocol import (
    CMD_FS_DELETE, CMD_FS_INFO, CMD_FS_LIST, CMD_FS_MKDIR, CMD_FS_READ,
    CMD_FS_RENAME, CMD_FS_STAT, CMD_FS_SYNC, CMD_FS_WRITE, CMD_PARAM_GET,
    CMD_PARAM_SET, CMD_SYS_BT_BAUD, CMD_SYS_INFO, CMD_SYS_REBOOT, CMD_NAMES,
    CMD_OTA_ABORT, CMD_OTA_APPLY, CMD_OTA_BEGIN, CMD_OTA_COMMIT, CMD_OTA_DATA,
    CMD_OTA_INFO, CMD_OTA_ROLLBACK,
    CMD_APP_SWITCH, CMD_DPS_TELEM, CMD_DPS_SET_TARGET, CMD_DPS_SET_OUTPUT,
    CMD_DPS_CLEAR_ALERT, FEATURE_MAINT, FEATURE_DPS,
    CMD_DSO_TELEM, CMD_AWG_TELEM, CMD_AWG_APPLY, CMD_AWG_OUTPUT,
    CMD_DSO_SET, CMD_DSO_PAUSE, CMD_DSO_SNAP, CMD_DSO_WAVE, DSO_WAVE_CHUNK,
    CMD_DMM_TELEM, CMD_DMM_SET, CMD_DMM_HOLD, CMD_DMM_REL,
    CMD_PD_TELEM, CMD_PD_REQUEST,
    parse_dso_telemetry, parse_dso_frame_meta, parse_awg_telemetry, parse_dmm_telemetry, parse_pd_telemetry,
    APP_HOME, APP_POWER, parse_dps_telemetry,
    FS_CHUNK, OTA_CHUNK, OTA_HEAD_SIZE, OtaResync,
    FrameParser, DeviceError, LinkError, build_frame, STATUS_TEXT,
    ST_E_CRC, ST_E_FS, ST_E_NOTFOUND,
)

FS_ATTR_DIR = 0x10


def list_ports():
    """返回 [(设备名, 描述), ...]，USB CDC 与蓝牙 SPP 在这里都表现成 COM 口"""
    out = []
    for p in serial.tools.list_ports.comports():
        desc = (p.description or "").strip()
        if len(desc) > 34:
            desc = desc[:34] + "…"
        out.append((p.device, desc))
    return out


_APPLY_REASON = {
    1: "打不开升级包文件",
    2: "升级包包头非法（长度/地址/机型不符）",
    3: "升级包镜像 CRC 与包头不符",
    4: "升级包文件比包头声明的短（上传不完整）",
    5: "升级包文件太小",
}


def _apply_detail(status: int, data: bytes) -> str:
    """解析设备对 OTA_APPLY 的失败说明"""
    if status == ST_E_NOTFOUND:
        return "设备 /ota 目录里没有找到升级包"
    if status == ST_E_CRC and len(data) >= 13:
        reason = data[0]
        size = struct.unpack("<I", data[1:5])[0]
        want = struct.unpack("<I", data[5:9])[0]
        got = struct.unpack("<I", data[9:13])[0]
        return "%s（文件 %d 字节，期望 CRC 0x%08X，实际 0x%08X）" % (
            _APPLY_REASON.get(reason, "原因码 %d" % reason), size, want, got)
    return ""


class Device:
    def __init__(self) -> None:
        self._ser = None
        self._parser = FrameParser()
        self._seq = 0
        self._pending_frames = []
        self.features = 0            # 最近一次 SYS_INFO 的特性位
        self.log_tx = None
        self.log_rx = None

    @property
    def maintenance(self) -> bool:
        """设备停在 bootloader 维护模式（只有 USB、文件与安装，没有参数/蓝牙）"""
        return bool(self.features & FEATURE_MAINT)

    # ------------------------------------------------------------ 链路
    @property
    def is_open(self) -> bool:
        return self._ser is not None and self._ser.is_open

    def open(self, port: str, baud: int = 115200) -> None:
        self.close()
        try:
            self._ser = serial.Serial(port=port, baudrate=baud, timeout=0.02, write_timeout=2.0)
        except Exception as exc:
            raise LinkError("打开 %s 失败：%s" % (port, exc))
        self._ser.reset_input_buffer()
        self._parser.reset()
        self._seq = 0

    def close(self) -> None:
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass
        self._ser = None
        self._parser.reset()
        self.features = 0

    def _write(self, data: bytes) -> None:
        if not self.is_open:
            raise LinkError("串口未连接")
        try:
            self._ser.write(data)
            self._ser.flush()
        except Exception as exc:
            raise LinkError("发送失败：%s" % exc)
        if self.log_tx:
            self.log_tx(data)

    def _read_raw(self, timeout: float):
        deadline = time.monotonic() + timeout
        while True:
            if not self.is_open:
                raise LinkError("串口已断开")
            try:
                n = self._ser.in_waiting
                data = self._ser.read(n if n else 1)
            except Exception as exc:
                raise LinkError("接收失败：%s" % exc)
            if data:
                if self.log_rx:
                    self.log_rx(data)
                return data
            if time.monotonic() >= deadline:
                return b""

    def _wait_frame(self, cmd: int, seq: int, timeout: float):
        """在超时时间内找到匹配 (cmd, seq) 的应答，返回 payload（含状态字节）"""
        deadline = time.monotonic() + timeout
        while True:
            while self._pending_frames:
                rcmd, rseq, payload = self._pending_frames.pop(0)
                if rcmd == cmd and rseq == seq:
                    return payload        # 其它帧（迟到的应答）直接丢掉
            remain = deadline - time.monotonic()
            if remain <= 0:
                return None
            data = self._read_raw(min(0.05, remain))
            if data:
                self._pending_frames.extend(self._parser.feed(data))

    # ------------------------------------------------------------ 请求
    def request_raw(self, cmd: int, payload: bytes = b"", timeout: float = 3.0,
                    retries: int = 2):
        """发命令并返回 (status, data)，非 0 状态码不抛异常（OTA 续传要用到错误里的偏移）。"""
        if not self.is_open:
            raise LinkError("串口未连接")
        self._seq = (self._seq + 1) & 0xFF
        seq = self._seq
        frame = build_frame(cmd, seq, payload)
        last = "超时"
        for _ in range(retries + 1):
            self._pending_frames.clear()
            self._write(frame)
            deadline = time.monotonic() + timeout
            while True:
                rsp = self._wait_frame(cmd, seq, max(0.0, deadline - time.monotonic()))
                if rsp is None:
                    break
                status = rsp[0] if rsp else 0xFF
                return status, rsp[1:]
            last = "命令 %s 无应答" % CMD_NAMES.get(cmd, hex(cmd))
        raise LinkError(last)

    def request(self, cmd: int, payload: bytes = b"", timeout: float = 3.0, retries: int = 2) -> bytes:
        """发命令并等待应答数据（不含状态字节）。非 OK 状态码抛 DeviceError。"""
        status, data = self.request_raw(cmd, payload, timeout, retries)
        if status != 0:
            detail = ""
            if status == 2 and data:
                from protocol import FRESULT_TEXT
                detail = FRESULT_TEXT.get(data[0], "FRESULT=%d" % data[0])
            raise DeviceError(status, detail)
        return data

    # ------------------------------------------------------------ 设备信息
    def get_info(self) -> dict:
        data = self.request(CMD_SYS_INFO, timeout=3.0)
        if len(data) < 2:
            raise LinkError("设备信息长度异常")
        proto = data[0]
        ver_len = data[1]
        ver = data[2:2 + ver_len].decode("utf-8", "replace")
        i = 2 + ver_len
        info = {"proto": proto, "firmware": ver}
        if len(data) >= i + 1:
            info["param_count"] = data[i]
            i += 1
        if len(data) >= i + 2:
            info["param_bytes"] = struct.unpack("<H", data[i:i + 2])[0]
            i += 2
        if len(data) >= i + 2:
            info["features"] = struct.unpack("<H", data[i:i + 2])[0]
            i += 2
        if len(data) >= i + 4:
            info["bt_baud"] = struct.unpack("<I", data[i:i + 4])[0]
            i += 4
        if len(data) >= i + 4:
            info["total_kb"] = struct.unpack("<I", data[i:i + 4])[0]
            i += 4
        if len(data) >= i + 4:
            info["free_kb"] = struct.unpack("<I", data[i:i + 4])[0]
        self.features = info.get("features", 0)
        return info

    def set_bt_baud(self, baud: int) -> None:
        self.request(CMD_SYS_BT_BAUD, struct.pack("<I", baud), timeout=2.0)

    def reboot(self) -> None:
        try:
            self.request(CMD_SYS_REBOOT, timeout=2.0)
        except LinkError:
            # 设备重启时来不及回复属于正常现象
            pass

    # ------------------------------------------------------------ DPS 遥测与远程操作
    def get_dps_telemetry(self, timeout: float = 0.3, retries: int = 0) -> dict:
        """读一次 DPS 遥测（含当前设备 APP）；设备不在电源 APP 时数值无意义。"""
        data = self.request(CMD_DPS_TELEM, timeout=timeout, retries=retries)
        return parse_dps_telemetry(data)

    def set_dps_target(self, voltage: float, current: float) -> None:
        """只改目标电压/电流，不改变输出开关；范围与设备界面一致。"""
        if not 1.0 <= voltage <= 36.0:
            raise ValueError("目标电压超出范围 1.0 ~ 36.0 V")
        if not 0.1 <= current <= 10.0:
            raise ValueError("目标电流超出范围 0.1 ~ 10.0 A")
        mv = int(round(voltage * 1000.0))
        ma = int(round(current * 1000.0))
        self.request(CMD_DPS_SET_TARGET, struct.pack("<HH", mv, ma), timeout=2.0)

    def set_dps_output(self, on: bool) -> None:
        """请求设备开/关输出。开输出走设备完整上电与保护复位流程。"""
        self.request(CMD_DPS_SET_OUTPUT, bytes([1 if on else 0]), timeout=3.0)

    def clear_dps_alert(self) -> None:
        """清除设备上的保护/DAC 提示；输出保持关闭。"""
        self.request(CMD_DPS_CLEAR_ALERT, timeout=2.0)

    # ------------------------------------------------------------ 其余 APP 遥测与远程控制
    def get_dso_telemetry(self, timeout: float = 0.3, retries: int = 0) -> dict:
        """读 DSO 测量/设置快照；只有返回的 app == APP_DSO 时数据才是实时的。"""
        data = self.request(CMD_DSO_TELEM, timeout=timeout, retries=retries)
        return parse_dso_telemetry(data)

    def set_dso_settings(self, time_base: int, v_div: int, couple: int,
                         edge: int, trigger_mode: int) -> None:
        """修改 DSO 设置；参数均由固件再次校验，且要求设备正在运行 APP_DSO。"""
        vals = [int(time_base), int(v_div), int(couple), int(edge), int(trigger_mode)]
        if not 0 <= vals[0] <= 15 or not 0 <= vals[1] <= 7:
            raise ValueError("DSO 时基或垂直档位超出范围")
        if any(v not in (0, 1) for v in vals[2:]):
            raise ValueError("DSO 耦合/触发设置超出范围")
        self.request(CMD_DSO_SET, bytes(vals), timeout=2.0)

    def set_dso_paused(self, paused: bool) -> None:
        """暂停/继续 DSO 采样（暂停后当前帧才可抓取）。"""
        self.request(CMD_DSO_PAUSE, bytes([1 if paused else 0]), timeout=2.0)

    def capture_dso_frame(self) -> dict:
        """抓取 DSO 暂停帧：先取同帧元数据，再按 400 点分段读取完整显示缓冲。"""
        meta = parse_dso_frame_meta(self.request(CMD_DSO_SNAP, timeout=2.0))
        total = int(meta.get("total", 0))
        if not 2 <= total <= 4096:
            raise LinkError("设备返回的 DSO 帧长度异常：%d" % total)
        samples = bytearray()
        offset = 0
        while offset < total:
            count = min(DSO_WAVE_CHUNK, total - offset)
            data = self.request(CMD_DSO_WAVE, struct.pack("<HH", offset, count), timeout=2.0)
            if len(data) < 6:
                raise LinkError("DSO 波形分片应答过短")
            r_total, r_offset, r_count = struct.unpack_from("<HHH", data, 0)
            if r_total != total or r_offset != offset or r_count != count:
                raise LinkError("DSO 波形分片不连续（期望 %d/%d，收到 %d/%d，总长 %d/%d）"
                                % (offset, count, r_offset, r_count, total, r_total))
            if len(data) < 6 + r_count:
                raise LinkError("DSO 波形分片长度不足")
            samples.extend(data[6:6 + r_count])
            offset += r_count
        if len(samples) != total:
            raise LinkError("DSO 帧数据不完整（%d/%d）" % (len(samples), total))
        meta["samples"] = bytes(samples)
        return meta

    def get_awg_telemetry(self, timeout: float = 0.3, retries: int = 0) -> dict:
        data = self.request(CMD_AWG_TELEM, timeout=timeout, retries=retries)
        return parse_awg_telemetry(data)

    def get_dmm_telemetry(self, timeout: float = 0.3, retries: int = 0) -> dict:
        data = self.request(CMD_DMM_TELEM, timeout=timeout, retries=retries)
        return parse_dmm_telemetry(data)

    def get_pd_telemetry(self, timeout: float = 0.3, retries: int = 0) -> dict:
        data = self.request(CMD_PD_TELEM, timeout=timeout, retries=retries)
        return parse_pd_telemetry(data)

    def awg_apply(self, wave: int, freq_hz: int, duty_pct: int, amp_v: float, bias_v: float) -> None:
        """应用 AWG 波形与参数；设备输出开启时会立即按新参数重生成。"""
        wave = int(wave)
        freq_hz = int(round(freq_hz))
        duty_pct = int(round(duty_pct))
        amp_mv = int(round(amp_v * 1000.0))
        bias_mv = int(round(bias_v * 1000.0))
        if not 0 <= wave <= 13:
            raise ValueError("波形类型超出范围 0 ~ 13")
        if not 10 <= freq_hz <= 50000:
            raise ValueError("频率超出范围 10 ~ 50000 Hz")
        if not 1 <= duty_pct <= 100:
            raise ValueError("占空比超出范围 1 ~ 100 %")
        if not 0 <= amp_mv <= 4950:
            raise ValueError("振幅超出范围 0 ~ 4.95 V")
        if not -4950 <= bias_mv <= 4950:
            raise ValueError("偏置超出范围 -4.95 ~ 4.95 V")
        self.request(CMD_AWG_APPLY, struct.pack("<BHBhh", wave, freq_hz, duty_pct, amp_mv, bias_mv),
                     timeout=2.0)

    def set_awg_output(self, on: bool) -> None:
        """请求开/关 AWG 输出；开输出需设备生成波形成功，关输出立即停止。"""
        self.request(CMD_AWG_OUTPUT, bytes([1 if on else 0]), timeout=2.0)

    def set_dmm_page(self, page: int) -> None:
        """切换 DMM 页面 0=V 1=A 2=电阻 3=二极管（换页会关 HOLD、清 REL）。"""
        if int(page) not in (0, 1, 2, 3):
            raise ValueError("万用表页面超出范围")
        self.request(CMD_DMM_SET, bytes([int(page)]), timeout=1.5)

    def set_dmm_hold(self, hold: bool) -> None:
        self.request(CMD_DMM_HOLD, bytes([1 if hold else 0]), timeout=1.5)

    def toggle_dmm_rel(self) -> None:
        self.request(CMD_DMM_REL, timeout=1.5)

    def request_pd_voltage(self, index: int) -> None:
        """请求 CH224A 电压档位 0=5V 1=9V 2=12V 3=15V 4=20V 5=28V（影响设备输入供电）。"""
        if int(index) not in range(6):
            raise ValueError("PD 电压档位超出范围")
        self.request(CMD_PD_REQUEST, bytes([int(index)]), timeout=1.5)

    def switch_app(self, app: int) -> None:
        """请求设备切换 APP（异步生效，实际结果由后续遥测确认）。"""
        self.request(CMD_APP_SWITCH, bytes([int(app)]), timeout=2.0)

    def require_home_app(self) -> None:
        """文件传输/固件更新前确认设备在主界面；不满足时抛出可弹窗的异常。"""
        if self.maintenance:
            return                       # Bootloader 维护模式没有 APP 概念
        if not (self.features & FEATURE_DPS):
            raise LinkError("设备固件不支持界面状态查询，无法确认是否在主界面；"
                            "请先升级到带远程监控的新版固件")
        try:
            t = self.get_dps_telemetry(timeout=1.0, retries=1)
        except DeviceError as exc:
            raise LinkError("无法读取设备当前 APP：%s" % exc)
        if t["app"] != APP_HOME:
            raise LinkError("设备当前不在主界面（APP 选择页），当前为「%s」。"
                            "请先在设备上切到主界面，再进行文件传输或固件更新" % t["app_name"])

    # ------------------------------------------------------------ 参数
    def get_params_raw(self, kind: str = "current") -> bytes:
        data = self.request(CMD_PARAM_GET, bytes([1 if kind == "default" else 0]), timeout=5.0)
        if len(data) < P.PARAM_TOTAL_BYTES:
            raise LinkError("参数数据长度不足（%d/%d）" % (len(data), P.PARAM_TOTAL_BYTES))
        return data[:P.PARAM_TOTAL_BYTES]

    def set_params_raw(self, raw: bytes) -> None:
        if len(raw) != P.PARAM_TOTAL_BYTES:
            raise ValueError("参数长度必须为 %d" % P.PARAM_TOTAL_BYTES)
        self.request(CMD_PARAM_SET, raw, timeout=10.0)

    # ------------------------------------------------------------ 文件系统
    @staticmethod
    def _path_payload(path: str) -> bytes:
        b = path.encode("utf-8")
        if len(b) > 100:
            raise LinkError("路径过长")
        return bytes([len(b)]) + b

    def fs_list(self, path: str):
        entries = []
        start = 0
        while True:
            req = self._path_payload(path) + struct.pack("<HB", start, 24)
            data = self.request(CMD_FS_LIST, req, timeout=5.0)
            if len(data) < 3:
                raise LinkError("目录数据异常")
            count = data[0]
            nxt = struct.unpack("<H", data[1:3])[0]
            pos = 3
            for _ in range(count):
                if pos + 6 > len(data):
                    break
                attr = data[pos]
                size = struct.unpack("<I", data[pos + 1:pos + 5])[0]
                nlen = data[pos + 5]
                name = data[pos + 6:pos + 6 + nlen].decode("utf-8", "replace")
                pos += 6 + nlen
                entries.append({"name": name, "size": size, "attr": attr,
                                "is_dir": bool(attr & FS_ATTR_DIR)})
            if nxt == 0xFFFF or count == 0:
                break
            start = nxt
        return entries

    def fs_read(self, path: str, offset: int, length: int) -> bytes:
        req = self._path_payload(path) + struct.pack("<IH", offset, length)
        data = self.request(CMD_FS_READ, req, timeout=5.0)
        if len(data) < 2:
            raise LinkError("读文件应答异常")
        n = struct.unpack("<H", data[0:2])[0]
        return data[2:2 + n]

    def fs_write(self, path: str, offset: int, chunk: bytes) -> int:
        req = (self._path_payload(path) + struct.pack("<IH", offset, len(chunk)) + chunk)
        data = self.request(CMD_FS_WRITE, req, timeout=10.0)
        if len(data) < 2:
            raise LinkError("写文件应答异常")
        return struct.unpack("<H", data[0:2])[0]

    def fs_delete(self, path: str) -> None:
        self.request(CMD_FS_DELETE, self._path_payload(path), timeout=5.0)

    def fs_mkdir(self, path: str) -> None:
        self.request(CMD_FS_MKDIR, self._path_payload(path), timeout=5.0)

    def fs_rename(self, old: str, new: str) -> None:
        ob = old.encode("utf-8")
        nb = new.encode("utf-8")
        if len(ob) > 100 or len(nb) > 100:
            raise LinkError("路径过长")
        req = bytes([len(ob)]) + ob + bytes([len(nb)]) + nb
        self.request(CMD_FS_RENAME, req, timeout=5.0)

    def fs_stat(self, path: str):
        data = self.request(CMD_FS_STAT, self._path_payload(path), timeout=5.0)
        if len(data) < 5:
            raise LinkError("属性应答异常")
        return data[0], struct.unpack("<I", data[1:5])[0]

    def fs_info(self):
        data = self.request(CMD_FS_INFO, timeout=5.0)
        if len(data) < 8:
            raise LinkError("容量应答异常")
        return struct.unpack("<II", data[0:8])

    def fs_sync(self) -> None:
        self.request(CMD_FS_SYNC, timeout=5.0)

    def walk(self, root: str, max_depth: int = 8, max_items: int = 5000):
        """递归列举 root 下的全部条目（不含 root 本身），返回 [(路径, 是否目录, 大小)]"""
        out = []
        stack = [(root, 0)]
        while stack:
            path, depth = stack.pop()
            if depth >= max_depth:
                raise LinkError("目录层级过深（超过 %d 层）" % max_depth)
            for e in self.fs_list(path):
                rp = (path.rstrip("/") + "/" + e["name"]) if path not in ("", "/") else "/" + e["name"]
                if len(out) >= max_items:
                    raise LinkError("条目过多（超过 %d 项），请分批操作" % max_items)
                out.append((rp, e["is_dir"], e["size"]))
                if e["is_dir"]:
                    stack.append((rp, depth + 1))
        return out

    def ensure_dir(self, path: str) -> None:
        """目录不存在才创建（设备端 f_mkdir 对已存在目录会报错）"""
        try:
            attr, _ = self.fs_stat(path)
        except DeviceError as exc:
            if exc.status != ST_E_NOTFOUND:
                raise
        else:
            if attr & FS_ATTR_DIR:
                return
            raise DeviceError(ST_E_FS, "同名文件已存在，无法建立目录：%s" % path)
        try:
            self.fs_mkdir(path)
        except DeviceError as exc:
            if exc.status != ST_E_FS:        # FS 错多半是“已存在”，复查一次确认
                raise
            attr, _ = self.fs_stat(path)
            if not attr & FS_ATTR_DIR:
                raise exc


    # ------------------------------------------------------------ 文件传输
    def upload(self, local_path: str, remote_path: str, progress=None, cancel=None) -> None:
        total = os.path.getsize(local_path)
        done = 0
        if total == 0:
            self.fs_write(remote_path, 0, b"")
            if progress:
                progress(0, 0)
        else:
            with open(local_path, "rb") as f:
                while done < total:
                    if cancel is not None and cancel.is_set():
                        raise LinkError("已取消")
                    chunk = f.read(FS_CHUNK)
                    if not chunk:
                        break
                    n = self.fs_write(remote_path, done, chunk)
                    if n != len(chunk):
                        raise LinkError("写入不完整（%d/%d），可能是 Flash 空间不足" % (n, len(chunk)))
                    done += n
                    if progress:
                        progress(done, total)
        self.fs_sync()

    # ------------------------------------------------------------ OTA 升级
    def ota_info(self) -> dict:
        """升级状态：包信息、快照、失败计数、是否正在上传"""
        data = self.request(CMD_OTA_INFO, timeout=5.0)
        if len(data) < 84:
            raise LinkError("升级状态长度异常（%d）" % len(data))

        def text(off):
            return data[off:off + 32].split(b"\0")[0].decode("utf-8", "replace")

        info = {
            "has_prev": bool(data[0] & 0x01),
            "has_fw": bool(data[0] & 0x02),
            "has_req": bool(data[0] & 0x04),
            "has_bootok": bool(data[0] & 0x08),
            "uploading": bool(data[1]),
        }
        info["app_size"] = struct.unpack("<I", data[2:6])[0]
        info["prev_version"] = text(6)
        info["prev_size"] = struct.unpack("<I", data[38:42])[0]
        info["fw_version"] = text(42)
        info["fw_size"] = struct.unpack("<I", data[74:78])[0]
        info["fw_crc"] = struct.unpack("<I", data[78:82])[0]
        info["fail_count"] = data[82]
        info["state"] = data[83]
        return info

    def ota_begin(self, head: bytes) -> None:
        if len(head) != OTA_HEAD_SIZE:
            raise ValueError("包头必须 %d 字节" % OTA_HEAD_SIZE)
        self.request(CMD_OTA_BEGIN, head, timeout=10.0)

    def ota_data(self, offset: int, chunk: bytes) -> int:
        """发一块镜像数据。offset 为包内偏移（含 80 字节头）。
        返回设备累计已写入的镜像字节数（不含包头）。
        设备发现偏移不符会抛 OtaResync（带期望偏移）。"""
        req = struct.pack("<I", offset) + chunk
        status, data = self.request_raw(CMD_OTA_DATA, req, timeout=15.0)
        if status == 0:
            if len(data) < 4:
                raise LinkError("升级数据应答异常")
            return struct.unpack("<I", data[0:4])[0]
        if status == 1 and len(data) >= 4:
            raise OtaResync(struct.unpack("<I", data[0:4])[0])
        raise DeviceError(status)

    def ota_commit(self) -> None:
        """校验 CRC → 生成回滚快照 → 写升级请求，设备随后自动重启进 bootloader"""
        self.request(CMD_OTA_COMMIT, timeout=90.0, retries=0)

    def ota_abort(self) -> None:
        try:
            self.request(CMD_OTA_ABORT, timeout=10.0, retries=0)
        except (DeviceError, LinkError):
            pass

    def ota_rollback(self) -> None:
        """让设备用 PREV.BIN（升级前的版本）覆盖内部 Flash 并重启"""
        self.request(CMD_OTA_ROLLBACK, timeout=20.0, retries=0)

    def ota_apply(self) -> None:
        """维护模式（bootloader）：把外部 Flash 里的升级包写进内部 Flash 并重启"""
        status, data = self.request_raw(CMD_OTA_APPLY, b"", timeout=120.0)
        if status == 0:
            return
        raise DeviceError(status, _apply_detail(status, data))

    # ------------------------------------------------------------ 上传校验
    def verify_remote_file(self, remote_path: str, data: bytes) -> None:
        """上传后回读校验：长度、头 80 字节、尾 64 字节都要一致"""
        _attr, size = self.fs_stat(remote_path)
        if size != len(data):
            raise LinkError("设备端文件长度 %d 字节，应为 %d 字节（写入不完整）"
                            % (size, len(data)))
        head_n = min(80, len(data))
        if head_n:
            got = self.fs_read(remote_path, 0, head_n)
            if got != data[:head_n]:
                raise LinkError("设备端文件开头与本地不一致（写入出错）")
        tail_n = min(64, len(data))
        if tail_n:
            got = self.fs_read(remote_path, len(data) - tail_n, tail_n)
            if got != data[-tail_n:]:
                raise LinkError("设备端文件结尾与本地不一致（写入不完整）")

    def ota_maintenance_upgrade(self, head: bytes, bin_path: str,
                                progress=None, cancel=None) -> None:
        """维护模式一键升级：打包 → 传到 /ota/FW.BIN → 回读校验 → 请求安装。
        包头按“当前文件”重新算一次，避免界面上的包头和实际文件对不上。"""
        import tempfile

        import ota as ota_mod

        pkg = ota_mod.make_package(bin_path)     # 以磁盘上的实际文件为准
        head = pkg["head"]
        image = pkg["image"]
        total = len(head) + len(image)
        fd, tmp = tempfile.mkstemp(suffix=".xmkota")
        os.close(fd)
        try:
            with open(tmp, "wb") as f:
                f.write(head)
                f.write(image)
            try:
                self.fs_mkdir("/ota")
            except DeviceError:
                pass                       # 目录已存在
            self.upload(tmp, "/ota/FW.BIN", progress, cancel)
        finally:
            try:
                os.unlink(tmp)
            except OSError:
                pass
        if progress:
            progress(total, total)
        # 回读校验，确认设备端拿到的就是刚上传的包，再让设备搬运
        self.verify_remote_file("/ota/FW.BIN", head + image)
        self.ota_apply()

    def ota_upload(self, head: bytes, bin_path: str, progress=None, cancel=None) -> None:
        """完整升级流程：包头 → 分块传镜像（偏移不符自动续传）→ 提交"""
        total = os.path.getsize(bin_path)
        self.ota_begin(head)
        done = 0
        try:
            with open(bin_path, "rb") as f:
                while done < total:
                    if cancel is not None and cancel.is_set():
                        raise LinkError("已取消")
                    f.seek(done)
                    chunk = f.read(OTA_CHUNK)
                    if not chunk:
                        break
                    try:
                        n = self.ota_data(OTA_HEAD_SIZE + done, chunk)
                    except OtaResync as resync:
                        # 设备那边的写入量与我们不同步：按它给的偏移重来
                        done = max(0, resync.offset - OTA_HEAD_SIZE)
                        continue
                    if n != done + len(chunk):
                        raise LinkError("写入不完整（%d/%d）" % (n, done + len(chunk)))
                    done = n
                    if progress:
                        progress(done, total)
        except LinkError:
            if done < total:
                self.ota_abort()
            raise
        if done != total:
            self.ota_abort()
            raise LinkError("升级包传输不完整（%d/%d）" % (done, total))
        self.ota_commit()

    def download(self, remote_path: str, local_path: str, size: int,
                 progress=None, cancel=None) -> None:
        done = 0
        tmp_path = local_path + ".part"
        try:
            with open(tmp_path, "wb") as f:
                while done < size:
                    if cancel is not None and cancel.is_set():
                        raise LinkError("已取消")
                    chunk = self.fs_read(remote_path, done, min(FS_CHUNK, size - done))
                    if not chunk:
                        break
                    f.write(chunk)
                    done += len(chunk)
                    if progress:
                        progress(done, size)
            if done != size:
                raise LinkError("读取不完整（%d/%d）" % (done, size))
            if os.path.exists(local_path):
                os.remove(local_path)
            os.replace(tmp_path, local_path)
        except Exception:
            if os.path.exists(tmp_path):
                try:
                    os.remove(tmp_path)
                except OSError:
                    pass
            raise
