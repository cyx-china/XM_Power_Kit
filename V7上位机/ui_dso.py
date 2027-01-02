# -*- coding: utf-8 -*-
"""示波器页面：遥测、远程设置、暂停/继续、暂停帧读取与保存。"""
from __future__ import annotations

import time

from PyQt5.QtCore import Qt, pyqtSignal
from PyQt5.QtWidgets import (
    QComboBox, QFileDialog, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
    QMessageBox, QPushButton, QVBoxLayout,
)

from protocol import APP_DSO, DSO_TIME_BASE_LABELS, DSO_VDIV_LABELS
from ui_apps import _AppBase, _fmt_hz, _fmt_time_ns, _fmt_voltage_mv, _style_value
from ui_plots import DsoWavePlot


class DsoView(_AppBase):
    sig_dso_settings = pyqtSignal(int, int, int, int, int)
    sig_dso_pause = pyqtSignal(bool)          # True=暂停，False=继续
    sig_dso_wave = pyqtSignal()

    _MEAS_ITEMS = [
        ("freq", "频率"), ("duty", "占空比"), ("vpp", "峰峰值"), ("vmax", "VMAX"),
        ("vmin", "VMIN"), ("vavg", "VAVG"), ("vrms", "VRMS"), ("rise", "上升时间"),
        ("fall", "下降时间"), ("posw", "正脉宽"), ("negw", "负脉宽"),
    ]
    _SET_ITEMS = [
        ("time_base", "时基"), ("v_div", "垂直档位"), ("couple", "耦合"),
        ("edge", "触发沿"), ("trigger", "触发模式"), ("rate", "采样率"),
        ("run", "运行状态"), ("overlay", "参数叠层"),
    ]

    def __init__(self) -> None:
        super().__init__(APP_DSO, "示波器", "切换设备 APP 前会二次确认。")
        self._meas_labels = {}
        self._set_labels = {}
        self._remote_ext = False
        self._paused = False
        self._settings_dirty = False
        self._updating = False
        self._frame = None
        self._frame_loading = False

        meas_box = QGroupBox("测量值（设备当前帧）")
        mg = QGridLayout(meas_box)
        mg.setHorizontalSpacing(8)
        mg.setVerticalSpacing(8)
        for idx, (key, title) in enumerate(self._MEAS_ITEMS):
            row = idx // 4
            col = (idx % 4) * 2
            mg.addWidget(QLabel(title + "："), row, col)
            value = QLabel("--")
            value.setTextInteractionFlags(Qt.TextSelectableByMouse)
            value.setStyleSheet(_style_value("#a6e3a1", 14))
            mg.addWidget(value, row, col + 1)
            self._meas_labels[key] = value

        set_box = QGroupBox("设置与状态（设备快照）")
        sg = QGridLayout(set_box)
        sg.setHorizontalSpacing(8)
        sg.setVerticalSpacing(8)
        for idx, (key, title) in enumerate(self._SET_ITEMS):
            row = idx // 2
            col = (idx % 2) * 2
            sg.addWidget(QLabel(title + "："), row, col)
            value = QLabel("--")
            value.setStyleSheet(_style_value("#cdd6f4", 13, False))
            sg.addWidget(value, row, col + 1)
            self._set_labels[key] = value

        row = QHBoxLayout()
        row.setSpacing(8)
        row.addWidget(meas_box, 3)
        row.addWidget(set_box, 2)
        self.root_layout.addLayout(row)

        self.ctl_box = QGroupBox("远程设置与采样控制（扩展固件 0x0080）")
        cg = QGridLayout(self.ctl_box)
        cg.setHorizontalSpacing(8)
        cg.setVerticalSpacing(6)

        def make_combo(items):
            box = QComboBox()
            for label, value in items:
                box.addItem(label, value)
            return box

        self.combo_tb = make_combo([(s, i) for i, s in enumerate(DSO_TIME_BASE_LABELS)])
        self.combo_vdiv = make_combo([(s, i) for i, s in enumerate(DSO_VDIV_LABELS)])
        self.combo_couple = make_combo([("DC", 0), ("AC", 1)])
        self.combo_edge = make_combo([("上升沿", 0), ("下降沿", 1)])
        self.combo_trigger = make_combo([("自动", 0), ("单次", 1)])
        cg.addWidget(QLabel("时基："), 0, 0)
        cg.addWidget(self.combo_tb, 0, 1)
        cg.addWidget(QLabel("垂直档位："), 0, 2)
        cg.addWidget(self.combo_vdiv, 0, 3)
        cg.addWidget(QLabel("耦合："), 0, 4)
        cg.addWidget(self.combo_couple, 0, 5)
        cg.addWidget(QLabel("触发沿："), 1, 0)
        cg.addWidget(self.combo_edge, 1, 1)
        cg.addWidget(QLabel("触发模式："), 1, 2)
        cg.addWidget(self.combo_trigger, 1, 3)
        self.btn_dso_apply = QPushButton("应用示波器设置")
        self.btn_dso_apply.setObjectName("PrimaryButton")
        self.btn_dso_apply.clicked.connect(self._on_apply_settings)
        cg.addWidget(self.btn_dso_apply, 1, 4, 1, 2)
        self.btn_dso_pause = QPushButton("暂停采样")
        self.btn_dso_pause.clicked.connect(self._on_pause)
        self.btn_dso_wave = QPushButton("读取当前帧")
        self.btn_dso_wave.clicked.connect(self._on_read_frame)
        self.btn_dso_save = QPushButton("保存当前帧 CSV…")
        self.btn_dso_save.clicked.connect(self._on_save_frame)
        cg.addWidget(self.btn_dso_pause, 2, 0, 1, 2)
        cg.addWidget(self.btn_dso_wave, 2, 2, 1, 2)
        cg.addWidget(self.btn_dso_save, 2, 4, 1, 2)

        self.root_layout.addWidget(self.ctl_box)

        self.wave_box = QGroupBox("当前帧波形（暂停后由设备传回上位机）")
        wl = QVBoxLayout(self.wave_box)
        self.wave_plot = DsoWavePlot()
        wl.addWidget(self.wave_plot)
        self.wave_box.setToolTip("只有设备暂停或单次触发完成后才能抓帧；纵轴为设备显示码 0~255，横轴按该帧时基换算。CSV 保存当前快照。")
        self.root_layout.addWidget(self.wave_box, 1)

        for box in (self.combo_tb, self.combo_vdiv, self.combo_couple,
                    self.combo_edge, self.combo_trigger):
            box.currentIndexChanged.connect(self._on_settings_edited)
        self._refresh_remote_controls()

    def set_remote_ext_supported(self, supported: bool) -> None:
        self._remote_ext = bool(supported)
        self._refresh_remote_controls()

    def _on_settings_edited(self, *args) -> None:
        if self._updating:
            return
        self._settings_dirty = True
        self._refresh_remote_controls()

    def _sync_combo(self, box: QComboBox, value: int) -> None:
        idx = box.findData(int(value))
        if idx >= 0:
            box.setCurrentIndex(idx)

    def _refresh_remote_controls(self) -> None:
        enabled = bool(self._valid and self._remote_ext)
        for box in (self.combo_tb, self.combo_vdiv, self.combo_couple,
                    self.combo_edge, self.combo_trigger):
            box.setEnabled(enabled)
        self.btn_dso_apply.setEnabled(bool(enabled and self._settings_dirty))
        self.btn_dso_pause.setEnabled(enabled)
        self.btn_dso_wave.setEnabled(bool(enabled and self._paused and not self._frame_loading))
        self.btn_dso_save.setEnabled(self._frame is not None)
        self.btn_dso_pause.setText("继续采样" if self._paused else "暂停采样")
        if not self._remote_ext:
            self.ctl_box.setTitle("远程设置与采样控制（设备固件缺少 0x0080 特性位，请先升级）")
        else:
            self.ctl_box.setTitle("远程设置与采样控制（扩展固件 0x0080）")
        self._update_frame_label()

    def _update_frame_label(self) -> None:
        if self._frame_loading:
            self.wave_box.setTitle("当前帧波形 · 正在从设备读取…")
        elif self._frame is not None:
            self.wave_box.setTitle("当前帧波形 · 已读取 %d 点（时基 %s，垂直 %s/div）" % (len(self._frame["samples"]), self._frame["time_base_text"], self._frame["v_div_text"]))
        elif self._paused:
            self.wave_box.setTitle("当前帧波形 · 设备已暂停，可点击「读取当前帧」")
        else:
            self.wave_box.setTitle("当前帧波形 · 设备运行中，暂停或单次触发完成后再读取")

    def _clear_data(self) -> None:
        for lbl in self._meas_labels.values():
            lbl.setText("--")
        for lbl in self._set_labels.values():
            lbl.setText("--")
        self._paused = False
        self._frame = None
        self._frame_loading = False
        self.wave_plot.clear_frame()
        self._refresh_remote_controls()

    def _apply_telemetry(self, data: dict, valid: bool) -> None:
        if not valid:
            self._clear_data()
            return
        meas_valid = bool(data.get("meas_valid"))
        clipped = bool(data.get("clipped"))
        timing_ok = data.get("timing_ok", {})
        if not meas_valid:
            for key in ("freq", "duty", "vpp", "vmax", "vmin", "vavg", "vrms"):
                self._meas_labels[key].setText("--")
        else:
            self._meas_labels["freq"].setText(_fmt_hz(data.get("freq_hz", 0)))
            self._meas_labels["duty"].setText("%.2f %%" % data.get("duty_pct", 0.0))
            self._meas_labels["vpp"].setText(_fmt_voltage_mv(data.get("vpp_mv", 0), clipped))
            self._meas_labels["vmax"].setText(_fmt_voltage_mv(data.get("vmax_mv", 0), clipped))
            self._meas_labels["vmin"].setText(_fmt_voltage_mv(data.get("vmin_mv", 0), clipped))
            self._meas_labels["vavg"].setText(_fmt_voltage_mv(data.get("vavg_mv", 0), clipped))
            self._meas_labels["vrms"].setText(_fmt_voltage_mv(data.get("vrms_mv", 0), clipped))
        time_map = (("rise", "rise_time_ns", "rise"), ("fall", "fall_time_ns", "fall"),
                    ("posw", "pos_width_ns", "pos_width"), ("negw", "neg_width_ns", "neg_width"))
        for label_key, data_key, bit_key in time_map:
            if meas_valid and timing_ok.get(bit_key):
                self._meas_labels[label_key].setText(_fmt_time_ns(int(data.get(data_key, 0))))
            else:
                self._meas_labels[label_key].setText("--")
        self._set_labels["time_base"].setText(data.get("time_base_text", "--"))
        self._set_labels["v_div"].setText(data.get("v_div_text", "--"))
        self._set_labels["couple"].setText(data.get("couple_text", "--"))
        self._set_labels["edge"].setText(data.get("edge_text", "--"))
        self._set_labels["trigger"].setText(data.get("trigger_mode_text", "--"))
        self._set_labels["rate"].setText(_fmt_hz(data.get("sample_rate_hz", 0)))
        self._set_labels["run"].setText("暂停（保留末帧）" if data.get("paused") else "运行中")
        self._set_labels["overlay"].setText("显示" if data.get("overlay_on") else "隐藏")

        if not self._settings_dirty:
            self._updating = True
            try:
                self._sync_combo(self.combo_tb, data.get("time_base", 0))
                self._sync_combo(self.combo_vdiv, data.get("v_div", 0))
                self._sync_combo(self.combo_couple, data.get("couple", 0))
                self._sync_combo(self.combo_edge, data.get("edge", 0))
                self._sync_combo(self.combo_trigger, data.get("trigger_mode", 0))
            finally:
                self._updating = False

        paused = bool(data.get("paused"))
        if self._frame is not None and not paused:
            self._frame = None
            self.wave_plot.clear_frame("设备已开始新采样；暂停后可重新读取当前帧")
        self._paused = paused
        self._refresh_remote_controls()

    def _apply_valid(self, valid: bool) -> None:
        self._valid = valid
        self._refresh_remote_controls()

    def mark_settings_applied(self) -> None:
        self._settings_dirty = False
        self._refresh_remote_controls()

    def set_frame_loading(self, loading: bool) -> None:
        self._frame_loading = loading
        self._refresh_remote_controls()

    def set_frame(self, frame) -> None:
        self._frame = frame
        self._frame_loading = False
        self.wave_plot.set_frame(frame)
        self._refresh_remote_controls()

    def _on_apply_settings(self) -> None:
        if not (self._valid and self._remote_ext):
            return
        values = (int(self.combo_tb.currentData()), int(self.combo_vdiv.currentData()),
                  int(self.combo_couple.currentData()), int(self.combo_edge.currentData()),
                  int(self.combo_trigger.currentData()))
        self.sig_dso_settings.emit(*values)

    def _on_pause(self) -> None:
        if not (self._valid and self._remote_ext):
            return
        self.sig_dso_pause.emit(not self._paused)

    def _on_read_frame(self) -> None:
        if not (self._valid and self._remote_ext and self._paused) or self._frame_loading:
            return
        self._frame_loading = True
        self._refresh_remote_controls()
        self.sig_dso_wave.emit()

    def _on_save_frame(self) -> None:
        frame = self._frame
        if not frame:
            return
        default = "dso_frame_%s.csv" % time.strftime("%Y%m%d_%H%M%S")
        path, _ = QFileDialog.getSaveFileName(self, "保存 DSO 当前帧", default, "CSV 文件 (*.csv)")
        if not path:
            return
        if not path.lower().endswith(".csv"):
            path += ".csv"
        samples = frame["samples"]
        total = len(samples)
        center = total // 2
        span = float(frame.get("time_span_s", 0.0))
        try:
            with open(path, "w", encoding="utf-8-sig", newline="") as f:
                f.write("# XM Power Kit V7 DSO paused frame\n")
                f.write("# time_base=%s, v_div=%s, couple=%s, edge=%s, trigger_mode=%s\n" % (
                    frame.get("time_base_text", "?"), frame.get("v_div_text", "?"),
                    frame.get("couple_text", "?"), frame.get("edge_text", "?"),
                    frame.get("trigger_mode_text", "?")))
                f.write("# samples=%d, sample_rate_hz=%d, time_span_s=%.12g\n"
                        % (total, int(frame.get("sample_rate_hz", 0)), span))
                f.write("# y values are device display codes (0..255), not calibrated ADC counts\n")
                f.write("sample_index,time_s,display_code\n")
                for i, code in enumerate(samples):
                    t = (i - center) * span / max(1, total - 1)
                    f.write("%d,%.9f,%d\n" % (i, t, int(code)))
        except OSError as exc:
            QMessageBox.warning(self, "保存失败", "无法写入 CSV：%s" % exc)
            return
        QMessageBox.information(self, "保存完成", "当前 DSO 帧已保存到：\n%s" % path)
