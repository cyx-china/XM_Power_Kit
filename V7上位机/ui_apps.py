# -*- coding: utf-8 -*-
"""
XM Power Kit V7 上位机：示波器/任意波/万用表/USB PD 四个 APP 页面。

设计原则：
  * 上位机页面切换不改变设备 APP；每个页面有专用按钮请求设备切换，并二次确认。
  * 遥测只读快照，控制命令都要求设备当前运行对应 APP（固件侧同样检查）。
  * 只有当前选中的页面才由工作线程轮询（5 Hz 目标）；DPS 20 Hz 监控独立运行。
  * 控件与设备的同步用 dirty 标志隔离，避免遥测覆盖用户正在编辑的值。
"""
from __future__ import annotations

import time

from PyQt5.QtCore import Qt, pyqtSignal
from PyQt5.QtWidgets import (
    QComboBox, QDoubleSpinBox, QFileDialog, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
    QMessageBox, QPushButton, QSpinBox, QVBoxLayout, QWidget,
)

from protocol import (
    APP_AWG, APP_DMM, APP_DSO, APP_HOME, APP_NAMES, APP_PD,
    AWG_WAVE_NAMES, DMM_PAGE_CHOICES, DMM_PAGE_NAMES, PD_VOLT_MV, PD_VOLT_TEXT,
)
from ui_plots import AwgPreview, DsoWavePlot, TimeSeriesPlot


def _fmt_hz(hz: float) -> str:
    if hz >= 1e6:
        return "%.3f MHz" % (hz / 1e6)
    if hz >= 1e3:
        return "%.3f kHz" % (hz / 1e3)
    return "%d Hz" % int(round(hz))


def _fmt_time_ns(ns: int) -> str:
    if ns < 1000:
        return "%d ns" % ns
    if ns < 1000000:
        return "%.2f us" % (ns / 1000.0)
    if ns < 1000000000:
        return "%.3f ms" % (ns / 1000000.0)
    return "%.3f s" % (ns / 1000000000.0)


def _fmt_voltage_mv(mv: int, clipped: bool = False) -> str:
    prefix = "~" if clipped else ""
    v = mv / 1000.0
    if abs(v) < 1.0:
        return "%s%.1f mV" % (prefix, v * 1000.0)
    return "%s%.3f V" % (prefix, v)


def _style_value(color: str = "#cdd6f4", size: int = 14, bold: bool = True) -> str:
    weight = "bold" if bold else "normal"
    return "color:%s; font-size:%dpx; font-weight:%s;" % (color, size, weight)


class _AppBase(QWidget):
    """公共页头：显示设备当前 APP/遥测状态，并提供设备 APP 切换（二次确认）。"""

    sig_switch_app = pyqtSignal(int)

    def __init__(self, app_id: int, app_name: str, switch_note: str) -> None:
        super().__init__()
        self._app_id = app_id
        self._app_name = app_name
        self._switch_note = switch_note
        self._connected = False
        self._maintenance = False
        self._supported = False
        self._available = False
        self._valid = False
        self._device_app_id = None
        self._last = None

        self.root_layout = QVBoxLayout(self)
        self.root_layout.setContentsMargins(8, 8, 8, 8)
        self.root_layout.setSpacing(8)

        box = QGroupBox("设备 APP（本页专用控制；切换上位机页面不会改变设备 APP）")
        grid = QGridLayout(box)
        grid.setHorizontalSpacing(10)
        grid.setVerticalSpacing(6)
        grid.addWidget(QLabel("设备当前 APP："), 0, 0)
        self.lbl_device_app = QLabel("—")
        self.lbl_device_app.setStyleSheet(_style_value("#89b4fa", 14))
        grid.addWidget(self.lbl_device_app, 0, 1)
        grid.addWidget(QLabel("遥测状态："), 0, 2)
        self.lbl_status = QLabel("未连接")
        self.lbl_status.setWordWrap(True)
        grid.addWidget(self.lbl_status, 0, 3)
        grid.setColumnStretch(3, 1)

        self.btn_switch_app = QPushButton("切换到设备%s…" % app_name)
        self.btn_switch_app.setObjectName("PrimaryButton")
        self.btn_switch_app.clicked.connect(lambda: self._confirm_switch(self._app_id))
        grid.addWidget(self.btn_switch_app, 1, 0, 1, 2)
        self.btn_home_app = QPushButton("返回设备主界面…")
        self.btn_home_app.clicked.connect(lambda: self._confirm_switch(APP_HOME))
        grid.addWidget(self.btn_home_app, 1, 2)
        hint = QLabel("每个 APP 页面都有自己的切换按钮；切换前会二次确认。")
        hint.setStyleSheet("color:#a6adc8;")
        grid.addWidget(hint, 1, 3)
        self.root_layout.addWidget(box)
        self._refresh_header_buttons()

    # ------------------------------------------------------------ 公共状态
    def _set_status(self, text: str, kind: str = "neutral") -> None:
        colors = {"ok": "#a6e3a1", "warn": "#f9e2af", "bad": "#f38ba8",
                  "neutral": "#a6adc8"}
        self.lbl_status.setText(text)
        self.lbl_status.setStyleSheet("color:%s;" % colors.get(kind, "#a6adc8"))

    def _refresh_header_buttons(self) -> None:
        if not self._available:
            self.btn_switch_app.setEnabled(False)
            self.btn_home_app.setEnabled(False)
            return
        self.btn_switch_app.setEnabled(self._device_app_id != self._app_id)
        self.btn_home_app.setEnabled(self._device_app_id != APP_HOME)

    def _confirm_switch(self, target: int) -> None:
        if not self._available:
            return
        name = APP_NAMES.get(target, str(target))
        if target == self._app_id:
            body = "请求设备切换到「%s」？\n\n%s\n\n上位机页面切换本身不会改变设备 APP。" % (
                name, self._switch_note)
        else:
            body = ("请求设备切换到「%s」？\n\n"
                    "若设备正在运行电源 APP 并输出，切换 APP 将关闭输出；"
                    "离开任意波发生器 APP 不会停止已开启的 AWG 输出。\n"
                    "上位机页面切换本身不会改变设备 APP。") % name
        if QMessageBox.question(self, "切换设备 APP", body,
                                QMessageBox.Yes | QMessageBox.No,
                                QMessageBox.No) == QMessageBox.Yes:
            self.sig_switch_app.emit(target)

    def set_connected(self, ok: bool, maintenance: bool = False,
                      supported: bool = True, reason: str = "") -> None:
        self._connected = ok
        self._maintenance = maintenance
        self._supported = supported
        self._available = bool(ok and not maintenance and supported)
        self._device_app_id = None
        self._last = None
        self.lbl_device_app.setText("—")
        if not ok:
            self._set_status("未连接", "neutral")
        elif maintenance:
            self._set_status("Bootloader 维护模式不支持 APP 遥测", "warn")
        elif not supported:
            self._set_status(reason or "设备固件不支持该页远程功能，请先升级设备固件", "warn")
        else:
            self._set_status(reason or "已连接，等待设备遥测（需要设备运行本 APP）", "neutral")
        self._clear_data()
        self._apply_valid(False)
        self._refresh_header_buttons()

    def update_telemetry(self, data) -> None:
        """工作线程轮询结果：dict（含 valid/reason/app/app_name）；None 表示监控停止。"""
        if data is None:
            self._device_app_id = None
            self._last = None
            self.lbl_device_app.setText("—")
            self._set_status("未连接或遥测不可用", "neutral")
            self._clear_data()
            self._apply_valid(False)
            self._refresh_header_buttons()
            return
        app = data.get("app")
        self._device_app_id = app
        self.lbl_device_app.setText(data.get("app_name") or APP_NAMES.get(app, "—"))
        valid = bool(data.get("valid")) and self._available
        if valid:
            self._last = data
            self._set_status("实时遥测（设备正在运行本 APP）", "ok")
        else:
            self._set_status(data.get("reason") or "设备未运行本 APP，无法显示实时数据", "warn")
        self._apply_telemetry(data, valid)
        self._apply_valid(valid)
        self._refresh_header_buttons()

    # 子类覆盖
    def _clear_data(self) -> None:
        pass

    def _apply_telemetry(self, data: dict, valid: bool) -> None:
        pass

    def _apply_valid(self, valid: bool) -> None:
        self._valid = valid


class AwgView(_AppBase):
    """任意波页面：读状态；编辑后点“应用设置”下发；输出开/关单独控制。"""

    sig_awg_apply = pyqtSignal(int, int, int, float, float)
    sig_awg_output = pyqtSignal(bool)

    def __init__(self) -> None:
        super().__init__(APP_AWG, "任意波发生器",
                         "注意：离开任意波发生器 APP 不会停止已开启的 AWG 输出。")
        self._state_labels = {}
        self._output_on = False
        self._dirty = False
        self._updating = False
        self._valid = False

        top = QHBoxLayout()
        top.setSpacing(8)
        state_box = QGroupBox("当前状态（设备）")
        sg = QGridLayout(state_box)
        sg.setHorizontalSpacing(10)
        sg.setVerticalSpacing(6)
        for idx, (key, title) in enumerate((("wave", "波形"), ("output", "输出"),
                                           ("freq", "频率"), ("duty", "占空比"),
                                           ("amp", "振幅"), ("bias", "偏置"))):
            row = idx // 2
            col = (idx % 2) * 2
            sg.addWidget(QLabel(title + "："), row, col)
            value = QLabel("--")
            value.setStyleSheet(_style_value("#cdd6f4", 13))
            sg.addWidget(value, row, col + 1)
            self._state_labels[key] = value
        top.addWidget(state_box, 3)

        out_box = QGroupBox("输出控制")
        og = QGridLayout(out_box)
        self.lbl_output = QLabel("—")
        self.lbl_output.setStyleSheet(_style_value("#a6adc8", 22))
        og.addWidget(self.lbl_output, 0, 0, 1, 2)
        self.btn_awg_on = QPushButton("开启输出…")
        self.btn_awg_on.setObjectName("PrimaryButton")
        self.btn_awg_on.clicked.connect(self._on_output_on)
        og.addWidget(self.btn_awg_on, 1, 0)
        self.btn_awg_off = QPushButton("关闭输出")
        self.btn_awg_off.clicked.connect(lambda: self.sig_awg_output.emit(False))
        og.addWidget(self.btn_awg_off, 1, 1)
        note = QLabel("开启前二次确认；关闭立即停止发生器。\n离开本 APP 不会停止已开启的输出。")
        note.setStyleSheet("color:#a6adc8;")
        note.setWordWrap(True)
        og.addWidget(note, 2, 0, 1, 2)
        top.addWidget(out_box, 2)
        self.root_layout.addLayout(top)

        edit_box = QGroupBox("波形与参数（编辑后点「应用设置」才下发）")
        eg = QGridLayout(edit_box)
        eg.setHorizontalSpacing(10)
        eg.setVerticalSpacing(6)
        eg.addWidget(QLabel("波形："), 0, 0)
        self.combo_wave = QComboBox()
        for i, name in enumerate(AWG_WAVE_NAMES):
            self.combo_wave.addItem(name, i)
        eg.addWidget(self.combo_wave, 0, 1, 1, 3)
        self.spin_freq = QSpinBox()
        self.spin_freq.setRange(10, 50000)
        self.spin_freq.setSingleStep(1)
        self.spin_freq.setSuffix(" Hz")
        eg.addWidget(QLabel("频率："), 1, 0)
        eg.addWidget(self.spin_freq, 1, 1)
        self.spin_duty = QSpinBox()
        self.spin_duty.setRange(1, 100)
        self.spin_duty.setSuffix(" %")
        eg.addWidget(QLabel("占空比："), 1, 2)
        eg.addWidget(self.spin_duty, 1, 3)
        self.spin_amp = QDoubleSpinBox()
        self.spin_amp.setRange(0.0, 4.95)
        self.spin_amp.setDecimals(2)
        self.spin_amp.setSingleStep(0.01)
        self.spin_amp.setSuffix(" V")
        eg.addWidget(QLabel("振幅："), 2, 0)
        eg.addWidget(self.spin_amp, 2, 1)
        self.spin_bias = QDoubleSpinBox()
        self.spin_bias.setRange(-4.95, 4.95)
        self.spin_bias.setDecimals(2)
        self.spin_bias.setSingleStep(0.01)
        self.spin_bias.setSuffix(" V")
        eg.addWidget(QLabel("偏置："), 2, 2)
        eg.addWidget(self.spin_bias, 2, 3)
        self.btn_awg_apply = QPushButton("应用设置")
        self.btn_awg_apply.setObjectName("PrimaryButton")
        self.btn_awg_apply.clicked.connect(self._on_apply)
        eg.addWidget(self.btn_awg_apply, 3, 0, 1, 2)
        self.lbl_awg_dirty = QLabel("")
        self.lbl_awg_dirty.setStyleSheet("color:#f9e2af;")
        eg.addWidget(self.lbl_awg_dirty, 3, 2, 1, 2)
        self.preview = AwgPreview()
        box_preview = QGroupBox("波形示意图（按当前编辑参数计算）")
        pv = QVBoxLayout(box_preview)
        pv.setContentsMargins(8, 8, 8, 8)
        pv.addWidget(self.preview)
        row2 = QHBoxLayout()
        row2.setSpacing(8)
        row2.addWidget(edit_box, 2)
        row2.addWidget(box_preview, 3)
        self.root_layout.addLayout(row2)

        note2 = QLabel("说明：设备输出开启时应用会立即按新参数重生成，生成失败会停止输出；"
                       "输出关闭时只保存参数。\n振幅范围 0 ~ 4.95 V、偏置 -4.95 ~ 4.95 V、"
                       "频率 10 ~ 50000 Hz、占空比 1 ~ 100 %（与设备面板一致）。\n"
                       "上方有未应用的修改时不能开启输出，请先点「应用设置」。")
        note2.setWordWrap(True)
        note2.setStyleSheet("color:#a6adc8;")
        self.root_layout.addWidget(note2)
        self.root_layout.addStretch(1)

        self.combo_wave.currentIndexChanged.connect(self._mark_dirty)
        self.spin_freq.valueChanged.connect(self._mark_dirty)
        self.spin_duty.valueChanged.connect(self._mark_dirty)
        self.spin_amp.valueChanged.connect(self._mark_dirty)
        self.spin_bias.valueChanged.connect(self._mark_dirty)
        self._update_preview()
        self._apply_valid(False)

    def _mark_dirty(self, *args) -> None:
        if self._updating:
            return
        self._dirty = True
        self.lbl_awg_dirty.setText("有未应用的修改（点「应用设置」下发）")
        self._update_preview()
        self._apply_valid(self._valid)

    def _update_preview(self) -> None:
        self.preview.set_params(
            int(self.combo_wave.currentData() or 0), int(self.spin_freq.value()),
            int(self.spin_duty.value()), float(self.spin_amp.value()), float(self.spin_bias.value()))

    def _sync_inputs(self, data: dict) -> None:
        self._updating = True
        self.combo_wave.setCurrentIndex(max(0, min(self.combo_wave.count() - 1, int(data.get("wave", 0)))))
        self.spin_freq.setValue(int(data.get("freq_hz", 1000)))
        self.spin_duty.setValue(int(data.get("duty_pct", 50)))
        self.spin_amp.setValue(float(data.get("amp_v", 1.0)))
        self.spin_bias.setValue(float(data.get("bias_v", 0.0)))
        self._updating = False
        self._dirty = False
        self.lbl_awg_dirty.setText("")
        self._update_preview()

    def _clear_data(self) -> None:
        for lbl in self._state_labels.values():
            lbl.setText("--")
        self.lbl_output.setText("—")
        self.lbl_output.setStyleSheet(_style_value("#a6adc8", 22))
        self._output_on = False

    def _apply_telemetry(self, data: dict, valid: bool) -> None:
        if not valid:
            self._clear_data()
            return
        self._output_on = bool(data.get("output_on"))
        self._state_labels["wave"].setText(data.get("wave_name", "--"))
        self._state_labels["output"].setText("开启" if self._output_on else "关闭")
        self._state_labels["freq"].setText("%d Hz" % int(data.get("freq_hz", 0)))
        self._state_labels["duty"].setText("%d %%" % int(data.get("duty_pct", 0)))
        self._state_labels["amp"].setText("%.2f V" % float(data.get("amp_v", 0.0)))
        self._state_labels["bias"].setText("%.2f V" % float(data.get("bias_v", 0.0)))
        if self._output_on:
            self.lbl_output.setText("输出开启")
            self.lbl_output.setStyleSheet(_style_value("#f9e2af", 22))
        else:
            self.lbl_output.setText("输出关闭")
            self.lbl_output.setStyleSheet(_style_value("#a6adc8", 22))
        if not self._dirty:
            self._sync_inputs(data)

    def _apply_valid(self, valid: bool) -> None:
        self._valid = valid
        for w in (self.combo_wave, self.spin_freq, self.spin_duty, self.spin_amp, self.spin_bias):
            w.setEnabled(valid)
        self.btn_awg_apply.setEnabled(valid)
        self.btn_awg_on.setEnabled(valid and not self._output_on and not self._dirty)
        self.btn_awg_off.setEnabled(valid and self._output_on)

    def mark_applied(self) -> None:
        self._dirty = False
        self.lbl_awg_dirty.setText("已应用，等待设备遥测确认")
        self._apply_valid(self._valid)

    def _on_apply(self) -> None:
        if not self._valid:
            return
        wave = int(self.combo_wave.currentData())
        freq = int(self.spin_freq.value())
        duty = int(self.spin_duty.value())
        amp = round(float(self.spin_amp.value()), 2)
        bias = round(float(self.spin_bias.value()), 2)
        if self._output_on:
            text = ("设备 AWG 正在输出，应用新参数会立即改变输出波形。\n\n"
                    "新设置：%s，%d Hz，占空 %d%%，振幅 %.2f V，偏置 %.2f V。\n"
                    "如果波形生成失败，设备会停止输出。\n\n确认应用？") % (
                        self.combo_wave.currentText(), freq, duty, amp, bias)
            if QMessageBox.question(self, "确认应用", text,
                                    QMessageBox.Yes | QMessageBox.No,
                                    QMessageBox.No) != QMessageBox.Yes:
                return
        self.sig_awg_apply.emit(wave, freq, duty, amp, bias)

    def _on_output_on(self) -> None:
        if not self._valid or self._output_on or self._dirty:
            return
        data = self._last or {}
        text = ("确认开启 AWG 输出？\n\n"
                "设备当前参数：%s，%d Hz，占空 %d%%，振幅 %.2f V，偏置 %.2f V。\n"
                "开启将按设备现有波形生成流程执行；失败时保持关闭。\n\n确认开启？") % (
                    data.get("wave_name", "?"), int(data.get("freq_hz", 0)),
                    int(data.get("duty_pct", 0)), float(data.get("amp_v", 0.0)),
                    float(data.get("bias_v", 0.0)))
        if QMessageBox.question(self, "确认开启 AWG 输出", text,
                                QMessageBox.Yes | QMessageBox.No,
                                QMessageBox.No) == QMessageBox.Yes:
            self.sig_awg_output.emit(True)


class DmmView(_AppBase):
    """万用表页面：显示读数/状态；页面、HOLD、REL 远程控制。"""

    sig_dmm_page = pyqtSignal(int)
    sig_dmm_hold = pyqtSignal(bool)
    sig_dmm_rel = pyqtSignal()

    def __init__(self) -> None:
        super().__init__(APP_DMM, "万用表",
                         "切换页面会改变设备测量模式；换页会关闭 HOLD 并清除 REL。")
        self._page = None
        self._hold = False
        self._rel = False
        self._curve_key = None
        self._dirty = False
        self._updating = False
        self._valid = False

        read_box = QGroupBox("当前读数（设备）")
        rg = QGridLayout(read_box)
        self.lbl_value = QLabel("--")
        self.lbl_value.setTextInteractionFlags(Qt.TextSelectableByMouse)
        self.lbl_value.setStyleSheet(_style_value("#a6e3a1", 30))
        rg.addWidget(self.lbl_value, 0, 0, 1, 4)
        self.lbl_state = QLabel("—")
        self.lbl_state.setWordWrap(True)
        rg.addWidget(self.lbl_state, 1, 0, 1, 4)
        self.root_layout.addWidget(read_box)

        curve_box = QGroupBox("测量曲线（最近 8 秒；设备端另显示最近 5 秒）")
        cv = QVBoxLayout(curve_box)
        self.curve = TimeSeriesPlot(8.0, "测量值", "#a6e3a1")
        cv.addWidget(self.curve)
        self.root_layout.addWidget(curve_box)

        row = QHBoxLayout()
        row.setSpacing(8)
        mode_box = QGroupBox("测量页面")
        mg = QGridLayout(mode_box)
        mg.addWidget(QLabel("目标页面："), 0, 0)
        self.combo_page = QComboBox()
        for p in DMM_PAGE_CHOICES:
            self.combo_page.addItem(DMM_PAGE_NAMES[p], p)
        mg.addWidget(self.combo_page, 0, 1)
        self.btn_dmm_page = QPushButton("切换页面…")
        self.btn_dmm_page.setObjectName("PrimaryButton")
        self.btn_dmm_page.clicked.connect(self._on_page)
        mg.addWidget(self.btn_dmm_page, 1, 0, 1, 2)
        self.lbl_dmm_dirty = QLabel("")
        self.lbl_dmm_dirty.setStyleSheet("color:#f9e2af;")
        mg.addWidget(self.lbl_dmm_dirty, 2, 0, 1, 2)
        row.addWidget(mode_box, 1)

        hold_box = QGroupBox("HOLD / REL")
        hg = QGridLayout(hold_box)
        self.btn_dmm_hold = QPushButton("开启 HOLD")
        self.btn_dmm_hold.clicked.connect(self._on_hold)
        hg.addWidget(self.btn_dmm_hold, 0, 0)
        self.btn_dmm_rel = QPushButton("切换 REL（以当前读数归零）")
        self.btn_dmm_rel.clicked.connect(self._on_rel)
        hg.addWidget(self.btn_dmm_rel, 0, 1)
        self.lbl_hold = QLabel("HOLD：—")
        self.lbl_rel = QLabel("REL：—")
        hg.addWidget(self.lbl_hold, 1, 0)
        hg.addWidget(self.lbl_rel, 1, 1)
        row.addWidget(hold_box, 2)
        self.root_layout.addLayout(row)

        note = QLabel("说明：HOLD 只冻结设备显示刷新，模拟前端仍在采集；本页遥测显示的是最近一次测量值，"
                      "并非冻结瞬间的显示值。\nREL 把当前读数作为相对基准（二极管/通断页不可用）；"
                      "换页会关闭 HOLD 并清除 REL。\n“OL”表示超量程/开路/无效读数；"
                      "电阻量程由设备自动切换（2KΩ 或 30KΩ 档）。")
        note.setWordWrap(True)
        note.setStyleSheet("color:#a6adc8;")
        self.root_layout.addWidget(note)
        self.root_layout.addStretch(1)

        self.combo_page.currentIndexChanged.connect(self._on_combo_changed)
        self._apply_valid(False)

    def _on_combo_changed(self, *args) -> None:
        if self._updating:
            return
        self._dirty = True
        self.lbl_dmm_dirty.setText("有未应用的页面选择")

    def _sync_combo(self, page: int) -> None:
        self._updating = True
        idx = self.combo_page.findData(int(page))
        if idx >= 0:
            self.combo_page.setCurrentIndex(idx)
        self._updating = False
        self._dirty = False
        self.lbl_dmm_dirty.setText("")

    def _clear_data(self) -> None:
        self.lbl_value.setText("--")
        self.lbl_state.setText("—")
        self.lbl_hold.setText("HOLD：—")
        self.lbl_rel.setText("REL：—")
        self._page = None
        self._hold = False
        self._rel = False
        self._curve_key = None
        self.curve.clear_data("等待有效测量值")

    def _format_value(self, data: dict) -> str:
        if data.get("ol"):
            return "OL"
        page = int(data.get("page", 0))
        value = float(data.get("value", 0.0))
        if page == 0:
            return "%.4f V" % value
        if page == 1:
            return "%.4f A" % value
        if page == 2:
            if abs(value) >= 1000.0:
                return "%.3f kΩ" % (value / 1000.0)
            return "%.2f Ω" % value
        if data.get("shorted"):
            return "%.2f Ω（通断）" % value
        return "%.4f V（正向压降）" % value

    def _apply_telemetry(self, data: dict, valid: bool) -> None:
        if not valid:
            self._clear_data()
            return
        page = int(data.get("page", 0))
        self._page = page
        self._hold = bool(data.get("hold"))
        self._rel = bool(data.get("rel_on"))
        self.lbl_value.setText(self._format_value(data))
        page = int(data.get("page", 0))
        range_id = int(data.get("res_range", 0))
        shorted = bool(data.get("shorted"))
        key = (page, range_id, shorted, bool(data.get("rel_on")))
        if key != self._curve_key:
            self._curve_key = key
            self.curve.clear_data("等待有效测量值")
            if page == 0:
                unit = "电压 (V)"
            elif page == 1:
                unit = "电流 (A)"
            elif page == 2:
                unit = "电阻 (Ω)"
            else:
                unit = "通断等效电阻 (Ω)" if shorted else "二极管压降 (V)"
            self.curve.set_y_label(unit)
        self.curve.append_point(data.get("ts", time.time()),
                                None if data.get("ol") else float(data.get("value", 0.0)))
        parts = ["页面：%s" % data.get("page_name", "?"),
                 "HOLD：%s" % ("开" if self._hold else "关"),
                 "REL：%s" % ("开" if self._rel else "关")]
        if page == 2:
            parts.append("量程：%s" % data.get("range_text", "?"))
        if page == 3 and not data.get("ol"):
            parts.append("通断/短路" if data.get("shorted") else "二极管正向压降")
        if data.get("ol"):
            parts.append("超量程 / 开路 / 无效")
        self.lbl_state.setText(" · ".join(parts))
        self.lbl_hold.setText("HOLD：%s" % ("开（仅冻结设备显示）" if self._hold else "关"))
        self.lbl_rel.setText("REL：%s" % ("开（相对基准）" if self._rel else "关"))
        self.btn_dmm_hold.setText("关闭 HOLD" if self._hold else "开启 HOLD")
        if not self._dirty:
            self._sync_combo(page)

    def _apply_valid(self, valid: bool) -> None:
        self._valid = valid
        self.combo_page.setEnabled(valid)
        self.btn_dmm_page.setEnabled(valid)
        self.btn_dmm_hold.setEnabled(valid)
        self.btn_dmm_rel.setEnabled(valid and self._page != 3)

    def mark_page_applied(self) -> None:
        self._dirty = False
        self.lbl_dmm_dirty.setText("已应用，等待设备遥测确认")

    def _on_page(self) -> None:
        if not self._valid:
            return
        target = int(self.combo_page.currentData())
        if target == self._page:
            self._dirty = False
            self._sync_combo(target)
            return
        name = DMM_PAGE_NAMES.get(target, str(target))
        if QMessageBox.question(self, "确认切换万用表页面",
                                "确认把设备万用表切换到「%s」？\n\n"
                                "换页会关闭 HOLD 并清除 REL，设备将切换输入测量模式/量程。" % name,
                                QMessageBox.Yes | QMessageBox.No,
                                QMessageBox.No) == QMessageBox.Yes:
            self.sig_dmm_page.emit(target)

    def _on_hold(self) -> None:
        if not self._valid:
            return
        self.sig_dmm_hold.emit(not self._hold)

    def _on_rel(self) -> None:
        if not self._valid or self._page == 3:
            return
        self.sig_dmm_rel.emit()


class PdView(_AppBase):
    """USB PD 页面：只读状态/输入测量；请求电压档位需强确认（会影响输入供电）。"""

    sig_pd_request = pyqtSignal(int)

    def __init__(self) -> None:
        super().__init__(APP_PD, "USB PD",
                         "注意：请求电压会通过 CH224A 改变设备输入供电档位（诱骗），退出本 APP 后仍保持。")
        self._online = False
        self._pending = False
        self._sel = 0
        self._bits = {}
        self._valid = False
        self._updating = False
        self._combo_dirty = False

        top = QHBoxLayout()
        top.setSpacing(8)
        st_box = QGroupBox("CH224A 状态")
        sg = QGridLayout(st_box)
        sg.addWidget(QLabel("芯片："), 0, 0)
        self.lbl_pd_online = QLabel("—")
        sg.addWidget(self.lbl_pd_online, 0, 1)
        sg.addWidget(QLabel("协议/能力："), 1, 0)
        self.lbl_pd_badges = QLabel("—")
        self.lbl_pd_badges.setWordWrap(True)
        self.lbl_pd_badges.setStyleSheet(_style_value("#a6e3a1", 13))
        sg.addWidget(self.lbl_pd_badges, 1, 1)
        sg.addWidget(QLabel("当前档位："), 2, 0)
        self.lbl_pd_sel = QLabel("—")
        sg.addWidget(self.lbl_pd_sel, 2, 1)
        sg.addWidget(QLabel("协商状态："), 3, 0)
        self.lbl_pd_pending = QLabel("—")
        sg.addWidget(self.lbl_pd_pending, 3, 1)
        sg.setColumnStretch(1, 1)
        top.addWidget(st_box, 1)

        in_box = QGroupBox("输入测量（INA226，设备实时值）")
        ig = QGridLayout(in_box)
        self.lbl_pd_v = QLabel("—")
        self.lbl_pd_i = QLabel("—")
        self.lbl_pd_p = QLabel("—")
        for i, (title, lbl) in enumerate((("输入电压", self.lbl_pd_v), ("输入电流", self.lbl_pd_i),
                                          ("输入功率", self.lbl_pd_p))):
            ig.addWidget(QLabel(title + "："), i, 0)
            lbl.setStyleSheet(_style_value("#89b4fa", 18))
            ig.addWidget(lbl, i, 1)
        ig.setColumnStretch(1, 1)
        top.addWidget(in_box, 1)
        self.root_layout.addLayout(top)

        curve_box = QGroupBox("输入电压曲线（最近 8 秒）")
        cv = QVBoxLayout(curve_box)
        self.pd_curve = TimeSeriesPlot(8.0, "输入电压 (V)", "#89b4fa")
        cv.addWidget(self.pd_curve)
        self.root_layout.addWidget(curve_box)

        req_box = QGroupBox("请求输入电压档位（CH224A 诱骗，影响输入供电）")
        rg = QGridLayout(req_box)
        rg.addWidget(QLabel("目标档位："), 0, 0)
        self.combo_pd = QComboBox()
        for i, text in enumerate(PD_VOLT_TEXT):
            label = text + ("（需 EPR）" if i == 5 else "")
            self.combo_pd.addItem(label, i)
        rg.addWidget(self.combo_pd, 0, 1)
        self.btn_pd_request = QPushButton("请求该电压…")
        self.btn_pd_request.setObjectName("PrimaryButton")
        self.btn_pd_request.clicked.connect(self._on_request)
        rg.addWidget(self.btn_pd_request, 0, 2)
        self.lbl_pd_limit = QLabel("")
        rg.addWidget(self.lbl_pd_limit, 1, 0, 1, 3)
        warning = QLabel("警告：请求会真实改变设备的输入供电电压，可能影响适配器、后级负载与当前测量；"
                         "退出本 APP 后档位仍保持，且不会自动恢复。\n"
                         "28V 需要适配器支持 EPR；只有设备当前运行 USB PD APP 时才能请求。"
                         "此操作不会打开 DPS 输出。")
        warning.setWordWrap(True)
        warning.setStyleSheet("color:#f9e2af;")
        rg.addWidget(warning, 2, 0, 1, 3)
        self.root_layout.addWidget(req_box)
        self.root_layout.addStretch(1)

        self.combo_pd.currentIndexChanged.connect(self._on_combo_changed)
        self._apply_valid(False)

    def _on_combo_changed(self, *args) -> None:
        if self._updating:
            return
        self._combo_dirty = True
        self._apply_valid(self._valid)

    def _sync_combo(self, sel: int) -> None:
        self._updating = True
        idx = self.combo_pd.findData(int(sel))
        if idx >= 0:
            self.combo_pd.setCurrentIndex(idx)
        self._updating = False
        self._combo_dirty = False

    def _clear_data(self) -> None:
        self.lbl_pd_online.setText("—")
        self.lbl_pd_badges.setText("—")
        self.lbl_pd_sel.setText("—")
        self.lbl_pd_pending.setText("—")
        self.lbl_pd_v.setText("—")
        self.lbl_pd_i.setText("—")
        self.lbl_pd_p.setText("—")
        self.lbl_pd_limit.setText("")
        self._online = False
        self._pending = False
        self._bits = {}
        self.pd_curve.clear_data("等待有效输入测量")

    def _apply_telemetry(self, data: dict, valid: bool) -> None:
        if not valid:
            self._clear_data()
            return
        self._online = bool(data.get("online"))
        self._pending = bool(data.get("pending"))
        self._sel = int(data.get("sel", 0))
        self._bits = dict(data.get("bits", {}))
        self.lbl_pd_online.setText("在线" if self._online else "未检测到 CH224A")
        if self._online:
            badges = []
            for key, name in (("bc12", "BC1.2"), ("qc2", "QC2"), ("qc3", "QC3"),
                              ("pd", "PD"), ("epr_active", "EPR 激活"),
                              ("epr_exist", "EPR 可用"), ("avs", "AVS")):
                if self._bits.get(key):
                    badges.append(name)
            self.lbl_pd_badges.setText(" · ".join(badges) if badges else "未握手/无状态位")
        else:
            self.lbl_pd_badges.setText("—")
        self.lbl_pd_sel.setText(data.get("sel_text", "?"))
        if self._pending:
            self.lbl_pd_pending.setText("协商中，目标 %d mV" % int(data.get("pending_mv", 0)))
        else:
            self.lbl_pd_pending.setText("空闲")
        self.lbl_pd_v.setText("%.3f V" % float(data.get("input_voltage", 0.0)))
        self.lbl_pd_i.setText("%.3f A" % float(data.get("input_current", 0.0)))
        self.lbl_pd_p.setText("%.3f W" % float(data.get("input_power", 0.0)))
        self.pd_curve.append_point(data.get("ts", time.time()), float(data.get("input_voltage", 0.0)))
        limit = int(data.get("cur_limit_ma", 0))
        self.lbl_pd_limit.setText("当前档位电流上限：%s" % ("%d mA" % limit if limit else "未知"))
        if not self._combo_dirty:
            self._sync_combo(self._sel)

    def _apply_valid(self, valid: bool) -> None:
        self._valid = valid
        can_request = bool(valid and self._online and not self._pending)
        self.combo_pd.setEnabled(can_request)
        target = int(self.combo_pd.currentData() or 0)
        need_epr = (target == 5 and not self._bits.get("epr_exist"))
        self.btn_pd_request.setEnabled(can_request and not need_epr)
        if can_request and need_epr:
            self.btn_pd_request.setToolTip("适配器未声明 EPR，28V 档不可用")
        else:
            self.btn_pd_request.setToolTip("")

    def mark_requested(self) -> None:
        self._combo_dirty = False

    def _on_request(self) -> None:
        if not self._valid or not self._online or self._pending:
            return
        idx = int(self.combo_pd.currentData() or 0)
        if idx == 5 and not self._bits.get("epr_exist"):
            QMessageBox.warning(self, "不可请求", "适配器未声明 EPR 支持，不能请求 28V。")
            return
        text = ("确认请求 PD 输入电压 %s？\n\n"
                "此操作会真实改变设备的输入供电档位（CH224A 诱骗），可能影响适配器、"
                "后级负载和当前测量；退出本 APP 后档位仍保持且不会自动恢复。\n"
                "只有设备当前运行 USB PD APP 且适配器支持该档位时才会成功。\n\n"
                "确认请求？") % PD_VOLT_TEXT[idx]
        if QMessageBox.question(self, "确认请求 PD 电压", text,
                                QMessageBox.Yes | QMessageBox.No,
                                QMessageBox.No) == QMessageBox.Yes:
            self.sig_pd_request.emit(idx)
