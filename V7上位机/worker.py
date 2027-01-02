# -*- coding: utf-8 -*-
"""后台工作线程：串口收发与文件传输都在这里执行，避免卡住界面。"""
from __future__ import annotations

import os
import queue
import threading
import time
import traceback
from collections import deque
from datetime import datetime

from PyQt5.QtCore import QThread, pyqtSignal

import filetree
import params as P
from device import Device
from protocol import (DeviceError, LinkError, FEATURE_DPS, FEATURE_APPS, APP_HOME, APP_POWER,
                      APP_DSO, APP_AWG, APP_DMM, APP_PD, APP_NAMES, ST_E_STATE,
                      ST_E_UNSUPPORTED)

APP_TAB_TO_ID = {"dso": APP_DSO, "awg": APP_AWG, "dmm": APP_DMM, "pd": APP_PD}

CSV_HEADER = ("host_time,voltage_v,current_a,power_w,target_voltage_v,target_current_a,"
              "mode,output_on,fault_code,alert_code\n")


class Worker(QThread):
    sig_status = pyqtSignal(str)              # 状态栏文字
    sig_connected = pyqtSignal(bool, str)     # 是否连接, 说明
    sig_info = pyqtSignal(dict)               # 设备信息
    sig_params = pyqtSignal(str, dict)        # kind, {id: 值}
    sig_dir = pyqtSignal(str, list)           # path, entries
    sig_capacity = pyqtSignal(int, int)       # total_kb, free_kb
    sig_progress = pyqtSignal(int, int)       # done, total
    sig_ota_info = pyqtSignal(dict)           # 升级状态
    sig_done = pyqtSignal(str, bool, str)     # tag, ok, message
    sig_log = pyqtSignal(str)
    sig_dps = pyqtSignal(object)              # DPS 遥测 dict；设备不在电源 APP 时 valid=False
    sig_dps_link = pyqtSignal(bool, str)      # DPS 轮询是否运行, 说明
    sig_record = pyqtSignal(bool, str)        # CSV 是否记录中, 路径/停止说明
    sig_app_telem = pyqtSignal(str, object)   # app key, 遥测 dict（含 valid/reason）或 None
    sig_dso_frame = pyqtSignal(object)        # DSO 暂停帧（元数据 + samples）或 None
    sig_dps_live_stopped = pyqtSignal(str)    # 连续调节因设备/链路条件停止的原因

    def __init__(self) -> None:
        super().__init__()
        self._jobs = queue.Queue()
        self._dev = Device()
        self._cancel = threading.Event()
        self._alive = True
        self._done_msg = ""          # 任务结束时附带的说明（批量操作的汇总）
        self._done_ok = True         # 批量操作是否有失败项
        self._dev.log_tx = self._log_tx
        self._dev.log_rx = self._log_rx

        # DPS 监控状态（只在工作线程内访问）
        self._monitor_on = False
        self._next_poll = 0.0
        self._last_app = None
        self._last_telem = None
        self._saved_target = None        # (voltage_mv, current_ma)：离开电源 APP 时记下
        self._restore_pending = False
        self._poll_fail = 0
        self._rate_times = deque()
        self._rec_file = None
        self._rec_path = ""
        self._rec_last_flush = 0.0

        # 其余 APP 页遥测（只轮询当前选中的页；只在工作线程内请求）
        self._active_tab = "params"
        self._app_next_poll = 0.0
        self._app_fail = 0
        self._app_unsupported = False

        # 数控电源连续设定：界面线程只更新“最新目标”，由本线程限速下发。
        self._live_lock = threading.Lock()
        self._live_enabled = False
        self._live_target = None
        self._live_next = 0.0

    # ------------------------------------------------------------ 接口
    def submit(self, tag: str, name: str, *args) -> None:
        self._jobs.put((tag, name, args))

    def set_active_tab(self, key: str) -> None:
        """通知工作线程当前显示的上位机页签；只有选中的 APP 页才轮询，切换上位机页面不切设备 APP。"""
        if key == self._active_tab:
            return
        self._active_tab = key
        self._app_fail = 0
        self._app_next_poll = 0.0

    def set_live_target(self, voltage: float, current: float, enabled: bool) -> None:
        """更新连续设定目标；实际串口下发由工作线程按 2 Hz（0.5 s）节拍执行。"""
        with self._live_lock:
            was_enabled = self._live_enabled
            self._live_enabled = bool(enabled)
            self._live_target = (float(voltage), float(current)) if enabled else None
            # 只在从关闭切到开启时立即发第一包；持续调节期间保持 0.5 s 节拍，
            # 不能因为界面每 100 ms 更新目标就把节拍重置。
            if enabled and not was_enabled:
                self._live_next = 0.0

    def _app_polling(self) -> bool:
        return (self._active_tab in APP_TAB_TO_ID and self._dev.is_open and
                not self._dev.maintenance and (self._dev.features & FEATURE_APPS) and
                not self._app_unsupported)

    def cancel_current(self) -> None:
        self._cancel.set()

    def shutdown(self) -> None:
        self._alive = False
        self._cancel.set()
        self._dev.close()
        self.wait(1500)

    @property
    def device(self) -> Device:
        return self._dev

    @property
    def cancel_flag(self):
        return self._cancel

    # ------------------------------------------------------------ 线程体
    def run(self) -> None:
        while self._alive:
            timeout = 0.01
            now = time.monotonic()
            due = []
            if self._monitor_on and self._dev.is_open:
                due.append(self._next_poll)
            if self._app_polling():
                due.append(self._app_next_poll)
            if due:
                timeout = max(0.0, min(min(due) - now, 0.01))
            try:
                tag, name, args = self._jobs.get(timeout=timeout)
            except queue.Empty:
                tag = None
            if tag is None:
                now = time.monotonic()
                self._service_live_target(now)
                if (self._monitor_on and self._dev.is_open and now >= self._next_poll):
                    self._poll_dps()
                elif self._app_polling() and now >= self._app_next_poll:
                    self._poll_app()
                continue
            self._cancel.clear()
            self._done_msg = ""
            self._done_ok = True
            try:
                handler = getattr(self, "_job_" + name)
                handler(*args)
                self.sig_done.emit(tag, self._done_ok, self._done_msg)
            except DeviceError as exc:
                self.sig_done.emit(tag, False, str(exc))
            except LinkError as exc:
                self.sig_done.emit(tag, False, str(exc))
            except Exception as exc:                      # noqa: BLE001
                traceback.print_exc()
                self.sig_done.emit(tag, False, "%s: %s" % (type(exc).__name__, exc))
        self._monitor_on = False
        self._close_record("上位机退出")

    # ------------------------------------------------------------ DPS 轮询
    def _start_monitor(self) -> None:
        self._monitor_on = True
        self._next_poll = time.monotonic()
        self._last_app = None
        self._last_telem = None
        self._saved_target = None
        self._restore_pending = False
        self._poll_fail = 0
        self._rate_times.clear()
        self.sig_dps_link.emit(True, "20 Hz 轮询")

    def _stop_monitor(self, reason: str) -> None:
        was_on = self._monitor_on
        self._monitor_on = False
        self._clear_live_target("实时调节已停止：%s" % reason)
        self._close_record(reason if was_on else "")
        self._last_app = None
        self._saved_target = None
        self._restore_pending = False
        if was_on:
            self.sig_dps_link.emit(False, reason)

    def _clear_live_target(self, reason: str = "") -> None:
        with self._live_lock:
            was = self._live_enabled
            self._live_enabled = False
            self._live_target = None
        if was and reason:
            self.sig_dps_live_stopped.emit(reason)

    def _service_live_target(self, now: float) -> bool:
        """由工作线程限速下发最新目标；同一时间只保留一个待发送值，避免队列堆积。"""
        if not (self._monitor_on and self._dev.is_open and self._last_app == APP_POWER):
            return False
        with self._live_lock:
            if not self._live_enabled or self._live_target is None or now < self._live_next:
                return False
            voltage, current = self._live_target
            self._live_target = None
            self._live_next = now + 0.50
        try:
            self._dev.set_dps_target(voltage, current)
        except ValueError as exc:
            self._clear_live_target("实时调节已停止：%s" % exc)
        except DeviceError as exc:
            self._clear_live_target("实时调节已停止：%s" % exc)
        except LinkError as exc:
            self._clear_live_target("实时调节已停止：%s" % exc)
        return True

    def _close_record(self, reason: str = "") -> None:
        f = self._rec_file
        if f is None:
            return
        path = self._rec_path
        self._rec_file = None
        self._rec_path = ""
        try:
            f.flush()
            f.close()
        except OSError:
            pass
        msg = "记录已停止"
        if reason:
            msg += "（%s）" % reason
        if path:
            msg += "：%s" % path
        self.sig_record.emit(False, msg)
        self.sig_status.emit(msg)

    def _write_csv_row(self, t: dict, ts_epoch: float) -> None:
        if self._rec_file is None:
            return
        stamp = datetime.fromtimestamp(ts_epoch).strftime("%Y-%m-%d %H:%M:%S.%f")[:-3]
        row = ("%s,%.3f,%.3f,%.3f,%.3f,%.3f,%s,%d,%d,%d\n" % (
            stamp, t["voltage_mv"] / 1000.0, t["current_ma"] / 1000.0,
            t["power_mw"] / 1000.0, t["target_voltage_mv"] / 1000.0,
            t["target_current_ma"] / 1000.0, t["mode"],
            1 if t["output_on"] else 0, t["fault"], t["alert"]))
        try:
            self._rec_file.write(row)
            now = time.monotonic()
            if now - self._rec_last_flush >= 1.0:
                self._rec_file.flush()
                self._rec_last_flush = now
        except OSError as exc:
            self._close_record("写入失败：%s" % exc)

    def _restore_saved_target(self) -> None:
        """切回电源 APP 后自动下发离开前的目标值；只设定，不打开输出。"""
        v_mv, i_ma = self._saved_target
        try:
            self._dev.set_dps_target(v_mv / 1000.0, i_ma / 1000.0)
        except (DeviceError, LinkError) as exc:
            self._restore_pending = True
            self.sig_status.emit("自动恢复原设定失败，将重试：%s" % exc)
            return
        self._saved_target = None
        self._restore_pending = False
        self.sig_status.emit("已恢复离开电源前的设定：%.3f V / %.3f A（输出保持关闭）"
                             % (v_mv / 1000.0, i_ma / 1000.0))

    def _poll_dps(self) -> None:
        now = time.monotonic()
        scheduled = self._next_poll + 0.05
        if scheduled < now:
            scheduled = now + 0.05
        self._next_poll = scheduled
        try:
            t = self._dev.get_dps_telemetry(timeout=0.3, retries=0)
        except DeviceError as exc:
            if exc.status == ST_E_UNSUPPORTED:
                self._stop_monitor("设备固件不支持 DPS 远程监控")
                self.sig_dps.emit(None)
            else:
                self._poll_fail += 1
                if self._poll_fail >= 5:
                    self._stop_monitor("设备无应答或拒绝访问")
                    self.sig_dps.emit(None)
                else:
                    self.sig_dps_link.emit(True, "采样异常，重试中（%d）" % self._poll_fail)
            return
        except LinkError as exc:
            self._poll_fail += 1
            if self._poll_fail >= 5:
                self._stop_monitor("采样超时：%s" % exc)
                self.sig_dps.emit(None)
            elif self._poll_fail == 1:
                self.sig_dps_link.emit(True, "采样超时，重试中")
            return

        ts_epoch = time.time()          # 主机收到应答的时刻（CSV 时间戳）
        self._poll_fail = 0
        self._rate_times.append(now)
        while self._rate_times and self._rate_times[0] < now - 1.0:
            self._rate_times.popleft()
        rate_hz = float(len(self._rate_times))

        app = t["app"]
        prev_app = self._last_app

        # 设备离开电源 APP（含切换中的 APP_NONE）：记下最后一份有效的目标设定
        if prev_app == APP_POWER and app != APP_POWER:
            if self._last_telem is not None:
                self._saved_target = (self._last_telem["target_voltage_mv"],
                                      self._last_telem["target_current_ma"])
                self._restore_pending = False
            self._close_record("设备已离开电源 APP")

        # 切回电源 APP：若之前从电源离开时记过设定，则自动恢复一次（不打开输出）
        if (app == APP_POWER and self._saved_target is not None and
                (prev_app != APP_POWER or self._restore_pending)):
            self._restore_saved_target()

        self._last_app = app
        if app == APP_POWER:
            self._last_telem = t

        data = dict(t)
        data["valid"] = (app == APP_POWER)
        data["rate_hz"] = rate_hz
        data["poll_fail"] = self._poll_fail
        data["ts"] = ts_epoch
        data["host_time"] = datetime.fromtimestamp(ts_epoch).strftime("%Y-%m-%d %H:%M:%S.%f")[:-3]
        if app == APP_POWER:
            self._write_csv_row(t, ts_epoch)
        self.sig_dps.emit(data)

    # ------------------------------------------------------------ 其余 APP 轮询（当前页 5Hz 目标）
    def _poll_app(self) -> None:
        key = self._active_tab
        if key not in APP_TAB_TO_ID or not self._app_polling():
            return
        now = time.monotonic()
        # DMM 曲线需要与 DPS 相近的平滑度：DMM 页 20Hz，其余 APP 页保持 5Hz
        interval = 0.05 if key == "dmm" else 0.2
        scheduled = self._app_next_poll + interval
        if scheduled < now:
            scheduled = now + interval
        self._app_next_poll = scheduled
        fail_msg = {"valid": False, "app": None, "reason": ""}
        try:
            t = getattr(self._dev, "get_%s_telemetry" % key)(timeout=0.3, retries=0)
        except DeviceError as exc:
            if exc.status == ST_E_UNSUPPORTED:
                self._app_unsupported = True
                fail_msg["reason"] = "设备固件不支持该 APP 的远程遥测，请先升级设备固件"
                self.sig_app_telem.emit(key, fail_msg)
            elif exc.status == ST_E_STATE:
                self._app_fail = 0
                fail_msg["reason"] = "设备当前界面不允许该操作，请先切换到对应设备 APP"
                self.sig_app_telem.emit(key, fail_msg)
            else:
                self._app_fail += 1
                fail_msg["reason"] = "采样异常，重试中（%d）" % self._app_fail
                self.sig_app_telem.emit(key, fail_msg)
            return
        except LinkError as exc:
            self._app_fail += 1
            fail_msg["reason"] = ("采样超时，重试中（%d）" % self._app_fail
                                  if self._app_fail < 5 else "设备无应答：%s" % exc)
            self.sig_app_telem.emit(key, fail_msg)
            return

        self._app_fail = 0
        data = dict(t)
        valid = (data.get("app") == APP_TAB_TO_ID[key])
        data["valid"] = valid
        if valid:
            data["reason"] = ""
        else:
            data["reason"] = ("设备当前运行「%s」，未在该 APP；请切换设备 APP 后再查看实时数据"
                              % data.get("app_name", "?"))
        data["ts"] = time.time()
        self.sig_app_telem.emit(key, data)

    def _log_tx(self, data: bytes) -> None:
        self.sig_log.emit("TX " + data.hex(" "))

    def _log_rx(self, data: bytes) -> None:
        self.sig_log.emit("RX " + data.hex(" "))

    def _progress(self, done: int, total: int) -> None:
        if self._cancel.is_set():
            raise LinkError("已取消")
        self.sig_progress.emit(done, total)

    # ------------------------------------------------------------ 连接与参数
    def _job_connect(self, port: str, baud: int) -> None:
        self._stop_monitor("重新连接")
        self._app_unsupported = False
        self._app_fail = 0
        self._app_next_poll = 0.0
        self.sig_status.emit("正在连接 %s ..." % port)
        self._dev.open(port, baud)
        try:
            info = self._dev.get_info()
        except Exception:
            self._dev.close()
            raise
        self.sig_info.emit(info)          # 先给信息：主窗口据此判断维护模式
        self.sig_connected.emit(True, port)
        if not self._dev.maintenance and (info.get("features", 0) & FEATURE_DPS):
            self._start_monitor()
        else:
            why = ("Bootloader 维护模式不支持 DPS 监控" if self._dev.maintenance else
                   "设备固件不支持 DPS 远程监控，请先升级设备固件")
            self.sig_dps.emit(None)
            self.sig_dps_link.emit(False, why)
        try:
            total, free = self._dev.fs_info()
            self.sig_capacity.emit(total, free)
        except (DeviceError, LinkError):
            pass
        self.sig_status.emit("已连接 %s，固件 %s" % (port, info.get("firmware", "?")))

    def _job_disconnect(self) -> None:
        self._stop_monitor("已断开")
        self._app_unsupported = False
        self._app_fail = 0
        self._dev.close()
        self.sig_connected.emit(False, "")
        self.sig_status.emit("已断开")

    def _job_info(self) -> None:
        info = self._dev.get_info()
        self.sig_info.emit(info)
        total, free = self._dev.fs_info()
        self.sig_capacity.emit(total, free)

    def _job_read_params(self, kind: str) -> None:
        raw = self._dev.get_params_raw(kind)
        self.sig_params.emit(kind, P.decode_params(raw))
        self.sig_status.emit("已读取%s参数" % ("默认" if kind == "default" else "当前"))

    def _job_write_params(self, raw: bytes) -> None:
        self._dev.set_params_raw(raw)
        self.sig_status.emit("参数写入完成（部分设置需重启设备生效）")

    # ------------------------------------------------------------ 文件浏览
    def _job_list(self, path: str) -> None:
        entries = self._dev.fs_list(path)
        entries.sort(key=lambda e: (not e["is_dir"], e["name"].lower()))
        self.sig_dir.emit(path, entries)
        try:
            total, free = self._dev.fs_info()
            self.sig_capacity.emit(total, free)
        except (DeviceError, LinkError):
            pass

    def _job_mkdir(self, path: str) -> None:
        self._dev.require_home_app()
        self._dev.fs_mkdir(path)
        self.sig_status.emit("已创建目录：%s" % path)
        self.sig_done.emit("refresh_dir", True, "")

    def _job_rename(self, old: str, new: str) -> None:
        self._dev.require_home_app()
        self._dev.fs_rename(old, new)
        self.sig_status.emit("已重命名：%s -> %s" % (old, new))
        self.sig_done.emit("refresh_dir", True, "")

    # ------------------------------------------------------------ 批量文件操作
    def _job_upload_tree(self, local_paths, remote_dir: str) -> None:
        """拖拽/多选上传：文件直接传，文件夹递归建目录后传"""
        self._dev.require_home_app()
        dirs, plan, total, skipped = filetree.build_upload_plan(local_paths, remote_dir)
        self.sig_status.emit("正在上传 %d 个文件，共 %s …"
                             % (len(plan), filetree.human_size(total)))
        for d in dirs:
            if self._cancel.is_set():
                raise LinkError("已取消")
            self._dev.ensure_dir(d)

        failed = []
        done = 0
        for i, (local, remote, size) in enumerate(plan, 1):
            if self._cancel.is_set():
                raise LinkError("已取消")
            self.sig_status.emit("上传 %d/%d：%s" % (i, len(plan), os.path.basename(local)))
            base = done
            try:
                self._dev.upload(local, remote,
                                 lambda d, t, base=base: self._progress(base + d, total),
                                 self._cancel)
            except DeviceError as exc:            # 单个文件失败不中断整批
                if exc.status == ST_E_STATE:
                    raise                       # 设备离开主界面：整批立即中止
                failed.append("%s：%s" % (remote, exc))
            done += size
            self._progress(done, total)

        self.sig_done.emit("refresh_dir", True, "")
        msg = "已上传 %d 个文件，共 %s" % (len(plan) - len(failed), filetree.human_size(total))
        if skipped:
            msg += "；跳过 %d 个（路径超过 %d 字节）" % (len(skipped), filetree.MAX_REMOTE_PATH)
        if failed:
            msg += "；%d 个失败：\n%s" % (len(failed), "\n".join(failed[:8]))
            self._done_ok = False
        self._done_msg = msg

    def _job_download_tree(self, remotes, local_dir: str) -> None:
        """批量下载：文件直接下，文件夹按远端结构镜像到本地目录"""
        self._dev.require_home_app()
        dirs, plan = filetree.build_download_plan(self._dev, remotes)
        total = sum(size for _rp, size, _rel in plan)
        for rel in dirs:
            os.makedirs(os.path.join(local_dir, *rel.split("/")), exist_ok=True)

        self.sig_status.emit("正在下载 %d 个文件，共 %s …"
                             % (len(plan), filetree.human_size(total)))
        failed = []
        done = 0
        for i, (remote, size, rel) in enumerate(plan, 1):
            if self._cancel.is_set():
                raise LinkError("已取消")
            self.sig_status.emit("下载 %d/%d：%s" % (i, len(plan), rel))
            dst = os.path.join(local_dir, *rel.split("/"))
            base = done
            try:
                self._dev.download(remote, dst, size,
                                   lambda d, t, base=base: self._progress(base + d, total),
                                   self._cancel)
            except DeviceError as exc:
                if exc.status == ST_E_STATE:
                    raise
                failed.append("%s：%s" % (rel, exc))
            done += size
            self._progress(done, total)

        msg = "已下载 %d 个文件，共 %s" % (len(plan) - len(failed), filetree.human_size(total))
        if failed:
            msg += "；%d 个失败：\n%s" % (len(failed), "\n".join(failed[:8]))
            self._done_ok = False
        self._done_msg = msg

    def _job_delete_tree(self, remotes) -> None:
        """批量删除：文件夹递归删（先文件后目录，设备端不能删非空目录）"""
        self._dev.require_home_app()
        dirs, files = filetree.build_delete_plan(self._dev, remotes)
        total = len(files) + len(dirs)
        file_set = set(files)
        ok_files = ok_dirs = 0
        failed = []
        done = 0
        for rp in files + dirs:
            if self._cancel.is_set():
                raise LinkError("已取消")
            self.sig_status.emit("删除 %s …" % rp)
            try:
                self._dev.fs_delete(rp)
                if rp in file_set:
                    ok_files += 1
                else:
                    ok_dirs += 1
            except DeviceError as exc:
                if exc.status == ST_E_STATE:
                    raise
                failed.append("%s：%s" % (rp, exc))
            done += 1
            self._progress(done, total)

        self.sig_done.emit("refresh_dir", True, "")
        msg = "已删除 %d 个文件、%d 个文件夹" % (ok_files, ok_dirs)
        if failed:
            msg += "；%d 项失败：\n%s" % (len(failed), "\n".join(failed[:8]))
            self._done_ok = False
        self._done_msg = msg

    # ------------------------------------------------------------ 其他
    def _job_bt_baud(self, baud: int) -> None:
        self._dev.set_bt_baud(baud)
        self.sig_status.emit("蓝牙波特率已设为 %d（重新连接蓝牙后生效）" % baud)

    def _job_reboot(self) -> None:
        self._stop_monitor("设备重启")
        self._dev.reboot()
        self.sig_status.emit("设备已重启")

    # ------------------------------------------------------------ DPS 操作与记录
    def _job_record_start(self, path: str) -> None:
        if not (self._monitor_on and self._last_app == APP_POWER):
            raise LinkError("设备当前不在电源 APP 或 DPS 监控未运行，无法开始记录")
        self._close_record("重新开始")
        try:
            f = open(path, "w", encoding="utf-8", newline="")
        except OSError as exc:
            raise LinkError("无法创建 CSV 文件：%s" % exc)
        f.write(CSV_HEADER)
        f.flush()
        self._rec_file = f
        self._rec_path = path
        self._rec_last_flush = time.monotonic()
        self.sig_record.emit(True, path)
        self.sig_status.emit("开始记录 DPS 数据（20 Hz 目标）到 %s" % path)

    def _job_record_stop(self) -> None:
        self._close_record("用户停止")

    def _job_dps_set(self, voltage: float, current: float) -> None:
        self._dev.set_dps_target(voltage, current)
        self.sig_status.emit("目标已设定：%.3f V / %.3f A（不改变输出开关）" % (voltage, current))

    def _job_dps_output(self, on: bool) -> None:
        self._dev.set_dps_output(on)
        self.sig_status.emit("已请求开启输出" if on else "已请求关闭输出")

    def _job_dps_clear(self) -> None:
        self._dev.clear_dps_alert()
        self.sig_status.emit("已清除设备故障/DAC 提示（输出保持关闭）")

    def _job_app_switch(self, app: int) -> None:
        if not (self._dev.features & FEATURE_DPS):
            raise LinkError("设备固件不支持远程 APP 切换，请先升级固件")
        t = self._dev.get_dps_telemetry(timeout=1.0, retries=1)
        if t["app"] == app:
            self.sig_status.emit("设备已经在「%s」" % APP_NAMES.get(app, str(app)))
            return
        if t["app"] == APP_POWER:
            # 切换前以设备当前值记录，之后回到电源 APP 时由轮询自动恢复（不打开输出）
            self._saved_target = (t["target_voltage_mv"], t["target_current_ma"])
            self._restore_pending = False
            self._last_telem = t
        self._dev.switch_app(app)
        self.sig_status.emit("已请求设备切换到「%s」" % APP_NAMES.get(app, str(app)))

    # ------------------------------------------------------------ 其余 APP 远程操作
    def _job_dso_set(self, time_base: int, v_div: int, couple: int,
                     edge: int, trigger_mode: int) -> None:
        self._dev.set_dso_settings(time_base, v_div, couple, edge, trigger_mode)
        self.sig_status.emit("DSO 设置已下发（实际值以设备遥测为准）")

    def _job_dso_pause(self, paused: bool) -> None:
        self._dev.set_dso_paused(paused)
        self.sig_status.emit("已请求暂停 DSO 采样" if paused else "已请求继续 DSO 采样")

    def _job_dso_wave(self) -> None:
        try:
            frame = self._dev.capture_dso_frame()
        except DeviceError as exc:
            if exc.status == ST_E_STATE:
                raise LinkError("设备未暂停（单次触发需等待本次触发完成）或未运行示波器，无法抓取当前帧")
            raise
        self.sig_dso_frame.emit(frame)
        self.sig_status.emit("已读取 DSO 暂停帧：%d 点，时基 %s，垂直 %s/div"
                             % (len(frame["samples"]), frame["time_base_text"], frame["v_div_text"]))

    def _job_awg_apply(self, wave: int, freq_hz: int, duty_pct: int, amp_v: float, bias_v: float) -> None:
        self._dev.awg_apply(wave, freq_hz, duty_pct, amp_v, bias_v)
        self.sig_status.emit("AWG 设置已应用：波形 %d，%d Hz，占空 %d%%，振幅 %.2f V，偏置 %.2f V"
                             % (wave, freq_hz, duty_pct, amp_v, bias_v))

    def _job_awg_output(self, on: bool) -> None:
        self._dev.set_awg_output(on)
        self.sig_status.emit("已请求开启 AWG 输出" if on else "已请求关闭 AWG 输出")

    def _job_dmm_page(self, page: int) -> None:
        self._dev.set_dmm_page(page)
        self.sig_status.emit("已请求切换万用表页面")

    def _job_dmm_hold(self, hold: bool) -> None:
        self._dev.set_dmm_hold(hold)
        self.sig_status.emit("已请求开启 HOLD" if hold else "已请求关闭 HOLD")

    def _job_dmm_rel(self) -> None:
        self._dev.toggle_dmm_rel()
        self.sig_status.emit("已请求切换 REL")

    def _job_pd_request(self, index: int) -> None:
        self._dev.request_pd_voltage(index)
        self.sig_status.emit("已请求 PD 电压档位，等待适配器协商（设备显示为准）")

    # ------------------------------------------------------------ OTA
    def _job_ota_info(self) -> None:
        self.sig_ota_info.emit(self._dev.ota_info())

    def _job_ota_upload(self, head: bytes, bin_path: str) -> None:
        if self._dev.maintenance:
            # bootloader 维护模式：上传打包好的 FW.BIN，再让设备立刻搬运安装
            self.sig_status.emit("正在上传固件（维护模式）…")
            self._dev.ota_maintenance_upgrade(head, bin_path, self._progress, self._cancel)
            self.sig_status.emit("固件已提交，设备正在写入内部 Flash…")
        else:
            self._dev.require_home_app()
            self.sig_status.emit("正在上传固件…")
            self._dev.ota_upload(head, bin_path, self._progress, self._cancel)
            self.sig_status.emit("固件已写入，设备正在重启安装…")
        self._stop_monitor("固件升级")
        self._dev.close()
        self.sig_connected.emit(False, "")

    def _job_ota_rollback(self) -> None:
        self._dev.require_home_app()
        self.sig_status.emit("正在请求回滚…")
        self._dev.ota_rollback()
        self.sig_status.emit("设备正在回滚并重启…")
        self._stop_monitor("固件回滚")
        self._dev.close()
        self.sig_connected.emit(False, "")
