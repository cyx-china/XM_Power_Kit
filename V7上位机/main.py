# -*- coding: utf-8 -*-
"""
XM Power Kit V7 上位机

功能：
  1. 参数配置（读取当前/默认值、批量写入）
  2. 文件管理（浏览外部 Flash 上的 FATFS，上传/下载/删除/重命名/新建目录）
  3. 设备信息（固件版本、容量、蓝牙波特率、重启）

通信：USB CDC 虚拟串口 或 蓝牙串口（USART3，默认 115200）。两者在 Windows 上都表现为 COM 口。
协议：见 protocol.py（A5 5A + LEN + CMD + SEQ + DATA + CRC16）。
"""
from __future__ import annotations

import os
import sys
from datetime import datetime
from string import Template

from PyQt5.QtCore import Qt, QTimer
from PyQt5.QtGui import QGuiApplication
from PyQt5.QtWidgets import (
    QApplication, QComboBox, QFrame, QGridLayout, QGroupBox, QHBoxLayout,
    QLabel, QLineEdit, QMainWindow, QMessageBox, QProgressBar, QPushButton,
    QSpinBox, QTabWidget, QVBoxLayout, QWidget,
)

import params as P
from device import list_ports
from protocol import (PROTO_VER, FEATURE_MAINT, FEATURE_APPS, FEATURE_REMOTE_EXT,
                      ALERT_NAMES, FAULT_NAMES)
from ui_apps import AwgView, DmmView, PdView
from ui_dso import DsoView
from ui_dps import DpsView
from ui_files import FileBrowser
from ui_ota import OtaView
from ui_params import ParamView
from ui_remote import RemoteMonitorView
from worker import Worker

BAUDS = [9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600]

# 设计基准尺寸：窗口按这个尺寸显示时缩放系数为 1.0
BASE_W, BASE_H = 1180, 760
BASE_FONT = 13
SCALE_MIN, SCALE_MAX = 0.80, 2.00

_STYLE = Template("""
QWidget { background-color: #1e1e2e; color: #cdd6f4; font-size: ${fs}px; }
QMainWindow { background-color: #181825; }
QTabWidget::pane { border: 1px solid #313244; border-radius: ${r1}px; top: -1px; }
QTabBar::tab { background: #212134; padding: ${pt}px ${pt2}px; border: 1px solid #313244;
               border-bottom: none; border-top-left-radius: ${r1}px; border-top-right-radius: ${r1}px;
               margin-right: 2px; }
QTabBar::tab:selected { background: #7aa2f7; color: #1e1e2e; font-weight: bold; }
QTabBar::tab:hover:!selected { background: #313244; }
QPushButton { background-color: #2d2d3f; border: 1px solid #3b3b54; border-radius: ${r1}px;
              padding: ${b1}px ${b2}px; }
QPushButton:hover { border: 1px solid #7aa2f7; background-color: #3b3b54; }
QPushButton:pressed { background-color: #7aa2f7; color: #1e1e2e; }
QPushButton:disabled { color: #585b70; border-color: #313244; }
QPushButton#PrimaryButton { background-color: #7aa2f7; color: #1e1e2e; font-weight: bold; }
QPushButton#PrimaryButton:hover { background-color: #89b4fa; }
QPushButton#PrimaryButton:disabled { background-color: #45475a; color: #7f849c; }
QSlider::groove:horizontal { height: 6px; background: #313244; border-radius: 3px; }
QSlider::sub-page:horizontal { background: #7aa2f7; border-radius: 3px; }
QSlider::handle:horizontal { background: #cdd6f4; width: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:hover { background: #89b4fa; }
QLineEdit, QComboBox, QSpinBox { background-color: #2d2d3f; border: 1px solid #3b3b54;
                                 border-radius: ${r1}px; padding: ${i1}px ${i2}px; }
QLineEdit:focus, QComboBox:focus { border: 1px solid #7aa2f7; }
QLineEdit:read-only { background-color: #252536; color: #a6adc8; }
QTableWidget { background-color: #212134; alternate-background-color: #262638;
               gridline-color: #313244; border: 1px solid #313244; border-radius: ${r1}px; }
QHeaderView::section { background-color: #2d2d3f; color: #cdd6f4; padding: ${hp}px;
                       border: none; border-right: 1px solid #313244; }
QListWidget#NavList { background-color: #212134; border: 1px solid #313244; border-radius: ${r1}px; }
QListWidget#NavList::item { height: ${nh}px; padding-left: ${npl}px; border-radius: ${r2}px;
                            margin: ${nmv}px ${nmh}px; }
QListWidget#NavList::item:selected { background-color: #7aa2f7; color: #1e1e2e; font-weight: bold; }
QListWidget#NavList::item:hover:!selected { background-color: #313244; }
QProgressBar { border: 1px solid #313244; border-radius: ${r1}px; text-align: center;
               background-color: #2d2d3f; height: ${ph}px; }
QProgressBar::chunk { background-color: #7aa2f7; border-radius: ${r2c}px; }
QGroupBox { border: 1px solid #313244; border-radius: ${r3}px; margin-top: ${gbm}px;
            padding-top: ${gbp}px; }
QGroupBox::title { subcontrol-origin: margin; left: ${gbt}px; padding: 0 ${gbt2}px; color: #89b4fa; }
QStatusBar { background: #181825; color: #a6adc8; }
""")


def build_style(scale: float) -> str:
    """按缩放系数重建样式表（字号、内边距、控件高度一起缩放，窗口变大时整体放大）"""
    def px(base: float, minimum: int = 1) -> int:
        return max(minimum, int(round(base * scale)))

    return _STYLE.substitute(
        fs=max(10, px(BASE_FONT)),
        r1=px(6, 3), r2=px(4, 2), r3=px(8, 4), r2c=px(5, 2),
        pt=px(8), pt2=px(22),
        b1=px(6), b2=px(14),
        i1=px(5), i2=px(10),
        hp=px(6),
        nh=px(40), npl=px(14), nmv=px(3), nmh=px(6),
        ph=px(16),
        gbm=px(12), gbp=px(14), gbt=px(12), gbt2=px(6),
    )


def _res_path(name: str) -> str:
    """打包成 exe 后资源在 sys._MEIPASS，源码运行时在本文件同目录"""
    base = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(base, name)


def _app_icon():
    from PyQt5.QtGui import QIcon
    path = _res_path("icon.ico")
    if not os.path.exists(path):
        path = _res_path("icon.png")
    return QIcon(path) if os.path.exists(path) else None


def _set_app_user_model_id() -> None:
    """让任务栏用我们自己的图标而不是 python.exe 的"""
    if os.name != "nt":
        return
    try:
        import ctypes
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("Xuemeng.XMPowerKit.V7")
    except Exception:
        pass


def _log_path() -> str:
    base = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else os.path.dirname(os.path.abspath(__file__))
    return os.path.join(base, "xm_power_kit_log_%s.txt" % datetime.now().strftime("%Y%m%d"))


class MainWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("XM Power Kit V7 上位机")
        icon = _app_icon()
        if icon is not None:
            self.setWindowIcon(icon)
        self.resize(BASE_W, BASE_H)
        self.setMinimumSize(int(BASE_W * SCALE_MIN), int(BASE_H * SCALE_MIN))

        self.current_values = None          # 最近一次读取的当前参数
        self.device_info = {}
        self.connected = False
        self.maintenance = False
        self._dps_alarm = None

        self._scale = 0.0
        self._scale_timer = QTimer(self)    # 拖拽窗口时延时重算，避免每个像素都重建样式
        self._scale_timer.setSingleShot(True)
        self._scale_timer.timeout.connect(self._apply_scale)

        self.worker = Worker()
        self.worker.start()

        self.setStyleSheet(build_style(1.0))
        self._build()
        self._wire()
        self.refresh_ports()
        self._set_connected(False)
        self._apply_scale()

    # ------------------------------------------------------------ 界面
    def _build(self) -> None:
        central = QWidget()
        root = QVBoxLayout(central)
        root.setContentsMargins(10, 10, 10, 10)
        root.setSpacing(8)

        # ---- 连接栏 ----
        conn = QFrame()
        conn.setFrameShape(QFrame.StyledPanel)
        cl = QHBoxLayout(conn)
        cl.setContentsMargins(10, 8, 10, 8)
        cl.addWidget(QLabel("通信方式"))
        self.mode_combo = QComboBox()
        self.mode_combo.addItems(["USB CDC 串口", "蓝牙串口"])
        cl.addWidget(self.mode_combo)
        cl.addSpacing(10)
        cl.addWidget(QLabel("端口"))
        self.port_combo = QComboBox()       # 端口下拉框吃掉多余宽度，窗口变宽时跟着变长
        cl.addWidget(self.port_combo, 1)
        self.btn_refresh_ports = QPushButton("刷新")
        cl.addWidget(self.btn_refresh_ports)
        cl.addSpacing(10)
        cl.addWidget(QLabel("波特率"))
        self.baud_combo = QComboBox()
        self.baud_combo.addItems([str(b) for b in BAUDS])
        self.baud_combo.setCurrentText("115200")
        cl.addWidget(self.baud_combo)
        cl.addSpacing(6)
        self.btn_connect = QPushButton("连接")
        self.btn_connect.setObjectName("PrimaryButton")
        cl.addWidget(self.btn_connect)
        cl.addSpacing(12)
        self.device_label = QLabel("未连接")
        self.device_label.setStyleSheet("color:#a6adc8;")
        cl.addWidget(self.device_label)
        root.addWidget(conn)

        # ---- 页签 ----
        self.tabs = QTabWidget()
        self.view_params = ParamView()
        self.view_files = FileBrowser()
        self.view_ota = OtaView()
        self.view_info = self._build_info_tab()
        self.view_dps = DpsView()
        self.view_dso = DsoView()
        self.view_awg = AwgView()
        self.view_dmm = DmmView()
        self.view_pd = PdView()
        self.view_remote = RemoteMonitorView([
            ("dps", "数控电源", self.view_dps),
            ("dso", "示波器", self.view_dso),
            ("awg", "任意波发生器", self.view_awg),
            ("dmm", "万用表", self.view_dmm),
            ("pd", "USB PD", self.view_pd),
        ])
        self.tabs.addTab(self.view_params, "参数配置")
        self.tabs.addTab(self.view_files, "文件管理")
        self.tabs.addTab(self.view_ota, "固件升级")
        self.tabs.addTab(self.view_info, "设备信息")
        self.tabs.addTab(self.view_remote, "远程监控")
        root.addWidget(self.tabs, 1)

        self.setCentralWidget(central)

        # ---- 状态栏 ----
        sb = self.statusBar()
        self.status_label = QLabel("就绪")
        self.status_progress = QProgressBar()
        self.status_progress.setVisible(False)
        sb.addWidget(self.status_label, 1)
        sb.addPermanentWidget(self.status_progress)

        self.mode_combo.currentIndexChanged.connect(self._on_mode_changed)

    def _build_info_tab(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        lay.setContentsMargins(8, 8, 8, 8)

        box = QGroupBox("设备信息")
        grid = QGridLayout(box)
        self.info_labels = {}
        rows = [
            ("firmware", "固件版本"),
            ("proto", "协议版本"),
            ("params", "参数数量"),
            ("capacity", "外部 Flash"),
            ("bt_baud", "蓝牙波特率"),
        ]
        for r, (key, title) in enumerate(rows):
            grid.addWidget(QLabel(title), r, 0)
            value = QLabel("—")
            value.setTextInteractionFlags(Qt.TextSelectableByMouse)
            grid.addWidget(value, r, 1)
            self.info_labels[key] = value
        grid.setColumnStretch(1, 1)
        lay.addWidget(box)

        bt_box = QGroupBox("蓝牙（USART3）")
        bl = QHBoxLayout(bt_box)
        bl.addWidget(QLabel("波特率"))
        self.bt_baud_combo = QComboBox()
        self.bt_baud_combo.setEditable(True)
        self.bt_baud_combo.addItems([str(b) for b in BAUDS])
        self.bt_baud_combo.setCurrentText("115200")
        bl.addWidget(self.bt_baud_combo)
        self.btn_bt_apply = QPushButton("应用到设备")
        bl.addWidget(self.btn_bt_apply)
        bl.addStretch(1)
        hint = QLabel("需与蓝牙模块一致；修改后请重新连接蓝牙。建议先用 USB 连接修改。")
        hint.setStyleSheet("color:#a6adc8;")
        bl.addWidget(hint)
        lay.addWidget(bt_box)

        op_box = QGroupBox("操作")
        ol = QHBoxLayout(op_box)
        self.btn_reboot = QPushButton("重启设备")
        self.btn_sync_fs = QPushButton("刷新字库缓存")
        ol.addWidget(self.btn_reboot)
        ol.addWidget(self.btn_sync_fs)
        ol.addStretch(1)
        tip = QLabel("上传字库后点「刷新字库缓存」可立即生效（LVGL 界面字体需重启设备）")
        tip.setStyleSheet("color:#a6adc8;")
        ol.addWidget(tip)
        lay.addWidget(op_box)
        lay.addStretch(1)
        return page

    # ------------------------------------------------------------ 信号
    def _wire(self) -> None:
        self.worker.sig_status.connect(self.status_label.setText)
        self.worker.sig_connected.connect(self._on_connected)
        self.worker.sig_info.connect(self._on_info)
        self.worker.sig_params.connect(self._on_params)
        self.worker.sig_dir.connect(self.view_files.set_entries)
        self.worker.sig_capacity.connect(self.view_files.set_capacity)
        self.worker.sig_progress.connect(self._on_progress)
        self.worker.sig_ota_info.connect(self.view_ota.set_info)
        self.worker.sig_done.connect(self._on_done)
        self.worker.sig_dps.connect(self._on_dps_telemetry)
        self.worker.sig_dps_link.connect(self.view_dps.set_link)
        self.worker.sig_record.connect(self.view_dps.set_record_state)
        self.worker.sig_app_telem.connect(self._on_app_telem)
        self.worker.sig_dso_frame.connect(self.view_dso.set_frame)
        self.worker.sig_dps_live_stopped.connect(self.view_dps.stop_live)

        self.view_dps.sig_switch_app.connect(
            lambda app: self.worker.submit("app_switch", "app_switch", app))
        self.view_dps.sig_set_target.connect(
            lambda v, i: self.worker.submit("dps_set", "dps_set", v, i))
        self.view_dps.sig_output.connect(
            lambda on: self.worker.submit("dps_output", "dps_output", on))
        self.view_dps.sig_clear_alert.connect(
            lambda: self.worker.submit("dps_clear", "dps_clear"))
        self.view_dps.sig_record_start.connect(
            lambda path: self.worker.submit("record_start", "record_start", path))
        self.view_dps.sig_record_stop.connect(
            lambda: self.worker.submit("record_stop", "record_stop"))
        self.view_dps.sig_live_target.connect(self.worker.set_live_target)

        for view in (self.view_dso, self.view_awg, self.view_dmm, self.view_pd):
            view.sig_switch_app.connect(
                lambda app: self.worker.submit("app_switch", "app_switch", app))
        self.view_awg.sig_awg_apply.connect(
            lambda wave, freq, duty, amp, bias: self.worker.submit(
                "awg_apply", "awg_apply", wave, freq, duty, amp, bias))
        self.view_awg.sig_awg_output.connect(
            lambda on: self.worker.submit("awg_output", "awg_output", on))
        self.view_dmm.sig_dmm_page.connect(
            lambda page: self.worker.submit("dmm_page", "dmm_page", page))
        self.view_dmm.sig_dmm_hold.connect(
            lambda hold: self.worker.submit("dmm_hold", "dmm_hold", hold))
        self.view_dmm.sig_dmm_rel.connect(
            lambda: self.worker.submit("dmm_rel", "dmm_rel"))
        self.view_pd.sig_pd_request.connect(
            lambda idx: self.worker.submit("pd_request", "pd_request", idx))
        self.view_dso.sig_dso_settings.connect(
            lambda tb, vd, cp, ed, tm: self.worker.submit(
                "dso_set", "dso_set", tb, vd, cp, ed, tm))
        self.view_dso.sig_dso_pause.connect(
            lambda paused: self.worker.submit("dso_pause", "dso_pause", paused))
        self.view_dso.sig_dso_wave.connect(
            lambda: self.worker.submit("dso_wave", "dso_wave"))

        self.btn_refresh_ports.clicked.connect(self.refresh_ports)
        self.btn_connect.clicked.connect(self._toggle_connect)
        self.btn_bt_apply.clicked.connect(self._apply_bt_baud)
        self.btn_reboot.clicked.connect(self._reboot)
        self.btn_sync_fs.clicked.connect(lambda: self.worker.submit("sync", "info"))

        self.view_params.read_current.connect(lambda: self._read_params("current"))
        self.view_params.read_default.connect(lambda: self._read_params("default"))
        self.view_params.write_all.connect(self._write_params)

        self.view_files.request_list.connect(lambda p: self.worker.submit("list", "list", p))
        self.view_files.request_upload.connect(
            lambda paths, remote_dir: (self.view_files.set_progress(0, 0),
                                       self.worker.submit("upload", "upload_tree", paths, remote_dir)))
        self.view_files.request_download.connect(
            lambda remotes, local_dir: (self.view_files.set_progress(0, 0),
                                        self.worker.submit("download", "download_tree",
                                                           remotes, local_dir)))
        self.view_files.request_delete.connect(
            lambda remotes: (self.view_files.set_progress(0, 0),
                             self.worker.submit("delete", "delete_tree", remotes)))
        self.view_files.request_rename.connect(lambda a, b: self.worker.submit("rename", "rename", a, b))
        self.view_files.request_mkdir.connect(lambda p: self.worker.submit("mkdir", "mkdir", p))
        self.view_files.request_cancel.connect(self.worker.cancel_current)

        self.view_ota.request_info.connect(lambda: self.worker.submit("ota_info", "ota_info"))
        self.view_ota.request_upgrade.connect(
            lambda head, path: (self.view_ota.set_busy(True),
                                self.worker.submit("ota", "ota_upload", head, path)))
        self.view_ota.request_rollback.connect(
            lambda: (self.view_ota.set_busy(True),
                     self.worker.submit("ota_rollback", "ota_rollback")))
        self.view_ota.request_cancel.connect(self.worker.cancel_current)
        self.tabs.currentChanged.connect(self._on_tab_changed)
        self.view_remote.page_changed.connect(self._on_remote_page_changed)
        self._on_tab_changed(self.tabs.currentIndex())

    # ------------------------------------------------------------ 连接
    def _on_tab_changed(self, index: int) -> None:
        widget = self.tabs.widget(index)
        key = self.view_remote.current_key() if widget is self.view_remote else "other"
        self.worker.set_active_tab(key)

    def _on_remote_page_changed(self, key: str) -> None:
        if self.tabs.currentWidget() is self.view_remote:
            self.worker.set_active_tab(key)

    def _on_dps_telemetry(self, t) -> None:
        self.view_dps.update_telemetry(t)
        if not t or not t.get("valid"):
            self._dps_alarm = None
            return
        alert = int(t.get("alert", 0))
        fault = int(t.get("fault", 0))
        alarm = (alert, fault)
        if alert == 0 and fault == 0:
            self._dps_alarm = None
            return
        # 锁存故障优先去重：保护提示消失但故障仍锁存时不重复弹窗
        alarm_key = ("fault", fault) if fault else ("alert", alert)
        if alarm_key != self._dps_alarm:
            self._dps_alarm = alarm_key
            QTimer.singleShot(0, lambda a=alarm: self._show_dps_alarm(a))

    def _show_dps_alarm(self, alarm) -> None:
        alert, fault = alarm
        if alert:
            what = ALERT_NAMES.get(alert, "提示码 %d" % alert)
        else:
            what = FAULT_NAMES.get(fault, "故障码 %d" % fault)
        extra = ""
        if fault and alert and FAULT_NAMES.get(fault) != what:
            extra = "\n锁存故障码：%s。" % FAULT_NAMES.get(fault, "故障码 %d" % fault)
        QMessageBox.warning(
            self, "设备保护提醒",
            "设备触发保护/提示：%s。%s\n\n"
            "设备已按自身保护逻辑处理，输出不会自动恢复。请先排查负载、输入电源和设定值；"
            "确认安全后，在「远程监控 → 数控电源」点击「清除故障提示」，再单独点击「开启输出」。\n\n"
            "本次提醒只弹出一次；故障未清除期间不会重复弹出。" % (what, extra))

    def _on_app_telem(self, key: str, data) -> None:
        view = {"dso": self.view_dso, "awg": self.view_awg,
                "dmm": self.view_dmm, "pd": self.view_pd}.get(key)
        if view is not None:
            view.update_telemetry(data)

    def _update_app_views(self) -> None:
        features = int(self.device_info.get("features", 0)) if self.connected else 0
        supported = bool(self.connected and not self.maintenance and (features & FEATURE_APPS))
        reason = ""
        if self.connected and not self.maintenance and not supported:
            reason = "设备固件不支持 APP 遥测/远程控制（缺少 0x0040 特性位），请先升级设备固件"
        for view in (self.view_dso, self.view_awg, self.view_dmm, self.view_pd):
            view.set_connected(self.connected, self.maintenance, supported, reason)
        self.view_dso.set_remote_ext_supported(
            bool(self.connected and not self.maintenance and (features & FEATURE_REMOTE_EXT)))

    # ------------------------------------------------------------ 连接
    def refresh_ports(self) -> None:
        current = self.port_combo.currentData()
        self.port_combo.clear()
        for dev, desc in list_ports():
            self.port_combo.addItem("%s  %s" % (dev, desc), dev)
            self.port_combo.setItemData(self.port_combo.count() - 1, "%s — %s" % (dev, desc),
                                        Qt.ToolTipRole)
        if self.port_combo.count() == 0:
            self.port_combo.addItem("（未发现串口）", None)
        if current:
            idx = self.port_combo.findData(current)
            if idx >= 0:
                self.port_combo.setCurrentIndex(idx)

    def _on_mode_changed(self, index: int) -> None:
        # USB CDC 忽略波特率，蓝牙需要匹配
        self.baud_combo.setEnabled(index == 1)

    def _toggle_connect(self) -> None:
        if self.connected:
            self.worker.submit("disconnect", "disconnect")
            return
        port = self.port_combo.currentData()
        if not port:
            QMessageBox.warning(self, "提示", "没有可用串口，请检查 USB 连接或蓝牙配对")
            return
        baud = int(self.baud_combo.currentText())
        self.worker.submit("connect", "connect", port, baud)

    def _on_connected(self, ok: bool, port: str) -> None:
        self.connected = ok
        self._set_connected(ok)
        if ok:
            self.device_label.setText("已连接 %s" % port)
            # 连接后自动读取一次（维护模式没有参数，读会失败，跳过）
            if not self.maintenance:
                self._read_params("current")
                self.worker.submit("ota_info", "ota_info")
            self.tabs.setCurrentWidget(self.view_ota if self.maintenance else self.view_params)
            self.worker.submit("list", "list", "/")
        else:
            self.device_label.setText("未连接")
            self.maintenance = False

    def _set_connected(self, ok: bool) -> None:
        self.btn_connect.setText("断开" if ok else "连接")
        self.mode_combo.setEnabled(not ok)
        self.port_combo.setEnabled(not ok)
        self.baud_combo.setEnabled(not ok and self.mode_combo.currentIndex() == 1)
        self.btn_refresh_ports.setEnabled(not ok)
        self.view_params.set_busy(not ok)
        self.view_files.set_connected(ok)
        self.view_ota.set_connected(ok)
        self.view_dps.set_connected(ok and not self.maintenance)
        self._update_app_views()
        self.btn_bt_apply.setEnabled(ok and not self.maintenance)
        for b in (self.btn_reboot, self.btn_sync_fs):
            b.setEnabled(ok)

    # ------------------------------------------------------------ 回调
    def _on_maintenance(self, maint: bool) -> None:
        """bootloader 维护模式：参数配置不可用，升级页改成“写入并安装”"""
        self.maintenance = maint
        self.view_ota.set_mode(maint)
        self.tabs.setTabEnabled(0, not maint)
        self.tabs.setTabText(0, "参数配置（维护模式）" if maint else "参数配置")
        self.tabs.setTabEnabled(4, not maint)
        self.view_dps.set_connected(self.connected and not maint)
        self._update_app_views()
        self.btn_bt_apply.setEnabled(self.connected and not maint)
        if maint:
            self.status_label.setText("设备处于 bootloader 维护模式：可升级固件、管理文件")

    def _on_info(self, info: dict) -> None:
        self.device_info = info
        self._on_maintenance(bool(info.get("features", 0) & FEATURE_MAINT))
        self._update_app_views()
        self.info_labels["firmware"].setText(info.get("firmware", "—"))
        self.info_labels["proto"].setText("v%d (上位机 v%d)" % (info.get("proto", 0), PROTO_VER))
        if self.maintenance:
            self.info_labels["params"].setText("维护模式下不适用")
            self.info_labels["bt_baud"].setText("维护模式不支持")
        else:
            self.info_labels["params"].setText("%s 个 / %s 字节"
                                               % (info.get("param_count", "?"),
                                                  info.get("param_bytes", "?")))
            bt = info.get("bt_baud")
            if bt:
                self.info_labels["bt_baud"].setText(str(bt))
                self.bt_baud_combo.setCurrentText(str(bt))
        total = info.get("total_kb", 0)
        free = info.get("free_kb", 0)
        if total:
            self.info_labels["capacity"].setText("%.1f / %.1f MB 可用"
                                                 % (free / 1024.0, total / 1024.0))
            self.view_files.set_capacity(total, free)

    def _on_params(self, kind: str, values: dict) -> None:
        self.view_params.set_values(kind, values)
        if kind == "current":
            self.current_values = values

    def _on_progress(self, done: int, total: int) -> None:
        if self.tabs.currentWidget() is self.view_ota:
            self.view_ota.set_progress(done, total)
        else:
            self.view_files.set_progress(done, total)
        self.status_progress.setVisible(True)
        if total > 0:
            self.status_progress.setRange(0, 1000)
            self.status_progress.setValue(int(1000 * done / total))
        else:
            self.status_progress.setRange(0, 0)

    def _on_done(self, tag: str, ok: bool, message: str) -> None:
        self.status_progress.setVisible(False)
        self.status_progress.setRange(0, 100)
        if tag in ("upload", "download", "delete", "mkdir", "rename", "refresh_dir"):
            self.view_files.end_transfer()
        if tag in ("ota", "ota_rollback"):
            self.view_ota.end_transfer()
            self.view_ota.set_busy(False)
        if tag == "dps_set" and ok:
            self.view_dps.mark_target_applied()
        if tag == "dso_set" and ok:
            self.view_dso.mark_settings_applied()
        if tag == "dso_wave":
            self.view_dso.set_frame_loading(False)
        if tag == "awg_apply" and ok:
            self.view_awg.mark_applied()
        elif tag == "dmm_page" and ok:
            self.view_dmm.mark_page_applied()
        elif tag == "pd_request" and ok:
            self.view_pd.mark_requested()
        if not ok:
            self.status_label.setText("失败：%s" % message)
            if tag == "ota_info":
                # 旧固件没有 OTA 命令：静默即可，不用弹窗
                return
            title = "部分操作失败" if tag in ("upload", "download", "delete") else "操作失败"
            QMessageBox.warning(self, title, message)
            if tag == "connect" or "串口" in message or "已断开" in message:
                self.connected = False
                self._set_connected(False)
                self.device_label.setText("未连接")
            return
        if tag == "params_write":
            if self.current_values is not None:
                try:
                    self.current_values.update(self.view_params.collect_edits())
                except ValueError:
                    pass
            self.view_params.mark_written()
            QMessageBox.information(self, "完成", "参数已写入设备。\n部分设置（亮度、休眠、风扇等）需要重启设备后生效。")
        elif tag == "refresh_dir":
            if self.connected:
                self.worker.submit("list", "list", self.view_files.cwd)
        elif tag in ("upload", "download", "delete"):
            self.status_label.setText(message or "完成")
        elif tag in ("mkdir", "rename"):
            self.status_label.setText("完成")
        elif tag == "ota":
            self.view_ota.append_log("固件已提交，设备正在安装；稍后重新连接即可查看新版本")
            note = ("固件已上传到设备，bootloader 正在写入内部 Flash。\n\n"
                    if self.maintenance else
                    "固件已写入设备外部 Flash，设备正在重启。\n\n")
            QMessageBox.information(
                self, "升级已提交",
                note + "安装期间屏幕上会显示进度，完成后自动启动新固件。\n"
                       "重启完成后请重新连接，在「设备信息」里确认版本号。")
        elif tag == "ota_rollback":
            self.view_ota.append_log("回滚请求已提交，设备正在重启")
            QMessageBox.information(self, "回滚已提交", "设备正在重启并回滚到上一版本，请稍后重新连接。")
        elif tag == "ota_info" and self.connected:
            self.view_ota.append_log("已刷新升级状态")

    # ------------------------------------------------------------ 动作
    def _read_params(self, kind: str) -> None:
        if not self.connected:
            return
        self.worker.submit("params_" + kind, "read_params", kind)

    def _write_params(self) -> None:
        if not self.connected:
            QMessageBox.warning(self, "提示", "请先连接设备")
            return
        if self.current_values is None:
            QMessageBox.warning(self, "提示", "请先「读取当前参数」，写入会以读取到的值作为基础")
            return
        try:
            edits = self.view_params.collect_edits()
        except ValueError as exc:
            QMessageBox.warning(self, "输入有误", str(exc))
            return
        if not edits:
            QMessageBox.information(self, "提示", "没有需要写入的修改")
            return
        values = dict(self.current_values)
        values.update(edits)
        raw = P.encode_params(values)
        self.worker.submit("params_write", "write_params", raw)

    def _apply_bt_baud(self) -> None:
        try:
            baud = int(self.bt_baud_combo.currentText().strip())
        except ValueError:
            QMessageBox.warning(self, "输入有误", "波特率必须是数字")
            return
        if not 1200 <= baud <= 921600:
            QMessageBox.warning(self, "输入有误", "波特率范围 1200 ~ 921600")
            return
        if QMessageBox.question(self, "确认", "把设备蓝牙波特率改为 %d ？" % baud) == QMessageBox.Yes:
            self.worker.submit("bt_baud", "bt_baud", baud)

    def _reboot(self) -> None:
        if QMessageBox.question(self, "确认", "重启设备？当前连接会短暂断开。") == QMessageBox.Yes:
            self.worker.submit("reboot", "reboot")

    # ------------------------------------------------------------ 自适应缩放
    def resizeEvent(self, event) -> None:
        super().resizeEvent(event)
        self._scale_timer.start(120)        # 拖拽过程中只按最后一帧重算

    def _apply_scale(self) -> None:
        """按窗口大小等比例放大/缩小整套界面：字号、内边距、行高、列宽一起变"""
        scale = min(self.width() / float(BASE_W), self.height() / float(BASE_H))
        scale = max(SCALE_MIN, min(SCALE_MAX, scale))
        scale = round(scale * 40.0) / 40.0          # 0.025 一档，避免反复重建样式
        if abs(scale - self._scale) < 1e-6:
            return
        self._scale = scale
        self.setStyleSheet(build_style(scale))
        self._apply_widths(scale)
        self.view_params.apply_scale(scale)
        self.view_files.apply_scale(scale)
        self.view_ota.apply_scale(scale)
        self.view_remote.apply_scale(scale)

    def _apply_widths(self, scale: float) -> None:
        def px(base: float, minimum: int = 40) -> int:
            return max(minimum, int(round(base * scale)))

        self.mode_combo.setFixedWidth(px(130))
        self.btn_refresh_ports.setFixedWidth(px(60))
        self.baud_combo.setFixedWidth(px(100))
        self.status_progress.setFixedWidth(px(200))
        self.port_combo.setMinimumWidth(px(280, 160))

    def closeEvent(self, event) -> None:
        try:
            self.worker.shutdown()
        except Exception:
            pass
        event.accept()


def main() -> int:
    # 高分屏（4K / 系统缩放 150% 以上）跟随系统缩放，否则界面会小得看不清
    QApplication.setAttribute(Qt.AA_EnableHighDpiScaling, True)
    QApplication.setAttribute(Qt.AA_UseHighDpiPixmaps, True)
    QGuiApplication.setHighDpiScaleFactorRoundingPolicy(
        Qt.HighDpiScaleFactorRoundingPolicy.PassThrough)
    _set_app_user_model_id()
    app = QApplication(sys.argv)
    _icon = _app_icon()
    if _icon is not None:
        app.setWindowIcon(_icon)
    win = MainWindow()
    win.show()
    return app.exec_()


if __name__ == "__main__":
    sys.exit(main())
