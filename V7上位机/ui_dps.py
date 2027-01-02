# -*- coding: utf-8 -*-
"""DPS 远程监控页面：20 Hz 遥测显示、曲线、CSV 记录、目标设定、输出控制与设备 APP 切换。"""
from __future__ import annotations

import time
from collections import deque
from datetime import datetime

from PyQt5.QtCore import Qt, QTimer, pyqtSignal, QPointF, QRectF
from PyQt5.QtGui import QColor, QFont, QPainter, QPen, QPolygonF
from PyQt5.QtWidgets import (
    QCheckBox, QDoubleSpinBox, QFileDialog, QGridLayout, QGroupBox, QHBoxLayout,
    QLabel, QMessageBox, QPushButton, QSlider, QVBoxLayout, QWidget,
)

from protocol import (APP_HOME, APP_NAMES, APP_POWER, APP_SWITCH_CHOICES,
                      ALERT_NAMES, FAULT_NAMES)

WINDOW_S = 60.0
COL_BG = QColor('#212134')
COL_GRID = QColor('#313244')
COL_TEXT = QColor('#a6adc8')
COL_V = QColor('#89b4fa')
COL_I = QColor('#f9e2af')
COL_P = QColor('#a6e3a1')


def _bounds(vals, include_zero=False):
    if not vals:
        return 0.0, 1.0
    lo, hi = min(vals), max(vals)
    if include_zero:
        lo, hi = min(lo, 0.0), max(hi, 0.0)
    if hi - lo < 1e-9:
        pad = max(abs(hi) * 0.1, 1.0)
        return lo - pad, hi + pad
    pad = (hi - lo) * 0.1
    return lo - pad, hi + pad


class HoverStepSpinBox(QDoubleSpinBox):
    """鼠标悬停即可用滚轮按固定步进调节（不要求先点中输入框）。"""

    def __init__(self, parent=None):
        super().__init__(parent)
        self.wheel_step = 0.0

    def wheelEvent(self, event):
        if self.wheel_step <= 0.0:
            super().wheelEvent(event)
            return
        delta = event.angleDelta().y()
        if delta == 0:
            event.ignore()
            return
        steps = delta / 120.0
        value = self.value() + steps * self.wheel_step
        value = min(self.maximum(), max(self.minimum(), value))
        # 对齐到设定步进，避免浮点误差累积
        value = round(value / self.wheel_step) * self.wheel_step
        self.setValue(min(self.maximum(), max(self.minimum(), value)))
        event.accept()


class DpsCurvePlot(QWidget):
    """自绘曲线：上面板电压(左轴)/电流(右轴)，下面板功率；最近 60 秒。"""

    def __init__(self, parent=None):
        super().__init__(parent)
        self._pts = deque(maxlen=4000)
        self._valid = False
        self._note = '未连接'
        self.setMinimumHeight(220)

    def clear_data(self, note='', valid=False):
        self._pts.clear()
        self._valid = valid
        self._note = note
        self.update()

    def set_points_valid(self, valid, note=''):
        if not valid:
            if self._valid or self._pts:
                self._pts.clear()
            self._valid = False
            self._note = note
            self.update()
            return
        if not self._valid:
            self._pts.clear()
            self._valid = True
            self._note = ''
            self.update()

    def append_point(self, ts, v, i, p):
        if not self._valid:
            return
        self._pts.append((ts, v, i, p))
        while self._pts and self._pts[0][0] < ts - WINDOW_S - 1.0:
            self._pts.popleft()

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.Antialiasing, True)
        w, h = self.width(), self.height()
        painter.fillRect(0, 0, w, h, COL_BG)
        painter.setPen(QPen(COL_GRID, 1))
        painter.drawRect(0, 0, w - 1, h - 1)
        font = QFont(painter.font())
        font.setPointSize(9)
        painter.setFont(font)
        if not self._valid or len(self._pts) < 2:
            painter.setPen(COL_TEXT)
            painter.drawText(self.rect(), Qt.AlignCenter,
                             self._note if not self._valid else '正在等待数据点…')
            painter.end()
            return

        ml, mr, mt, mb, gap = 54, 54, 22, 32, 30
        pw = w - ml - mr
        total_h = h - mt - mb - gap
        if pw < 60 or total_h < 90:
            painter.end()
            return
        top_h = total_h / 2.0
        top = QRectF(ml, mt, pw, top_h)
        bot = QRectF(ml, mt + top_h + gap, pw, total_h - top_h)
        now = self._pts[-1][0]
        t0 = now - WINDOW_S
        pts = [p for p in self._pts if p[0] >= t0]
        if not pts:
            pts = [self._pts[-1]]

        v_vals = [p[1] for p in pts]
        i_vals = [p[2] for p in pts]
        p_vals = [p[3] for p in pts]
        v_lo, v_hi = _bounds(v_vals)
        i_lo, i_hi = _bounds(i_vals)
        p_lo, p_hi = _bounds(p_vals, include_zero=True)
        p_lo = max(0.0, p_lo)          # 功率不为负，避免出现无意义的负刻度

        def y_of(rect, val, lo, hi):
            return rect.bottom() - (val - lo) / (hi - lo) * rect.height()

        def x_of(t):
            return ml + (t - t0) / WINDOW_S * pw

        def draw_grid(rect):
            for k in range(5):
                y = rect.top() + rect.height() * k / 4.0
                painter.setPen(QPen(COL_GRID, 1))
                painter.drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y))
            for k in range(5):
                x = rect.left() + rect.width() * k / 4.0
                painter.setPen(QPen(COL_GRID, 1))
                painter.drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()))

        def draw_labels(rect, lo, hi, color, left=True):
            painter.setPen(color)
            for k in range(5):
                y = rect.top() + rect.height() * k / 4.0
                val = hi - (hi - lo) * k / 4.0
                txt = '%.3f' % val if abs(hi - lo) < 10 else '%.2f' % val
                if left:
                    painter.drawText(QRectF(2, y - 8, ml - 8, 16), Qt.AlignRight | Qt.AlignVCenter, txt)
                else:
                    painter.drawText(QRectF(rect.right() + 6, y - 8, mr - 8, 16), Qt.AlignLeft | Qt.AlignVCenter, txt)

        def draw_series(rect, idx, lo, hi, color):
            pen = QPen(color, 1.6)
            painter.setPen(pen)
            poly = []
            last_t = None
            for p in pts:
                if last_t is not None and p[0] - last_t > 0.75:
                    if len(poly) >= 2:
                        painter.drawPolyline(QPolygonF(poly))
                    elif len(poly) == 1:
                        painter.drawPoint(poly[0])
                    poly = []
                poly.append(QPointF(x_of(p[0]), y_of(rect, p[idx], lo, hi)))
                last_t = p[0]
            if len(poly) >= 2:
                painter.drawPolyline(QPolygonF(poly))
            elif len(poly) == 1:
                painter.drawPoint(poly[0])

        draw_grid(top)
        draw_grid(bot)
        draw_labels(top, v_lo, v_hi, COL_V, True)
        draw_labels(top, i_lo, i_hi, COL_I, False)
        draw_labels(bot, p_lo, p_hi, COL_P, True)
        draw_series(top, 1, v_lo, v_hi, COL_V)
        draw_series(top, 2, i_lo, i_hi, COL_I)
        draw_series(bot, 3, p_lo, p_hi, COL_P)

        painter.setPen(COL_V)
        painter.drawText(QPointF(top.left() + 6, 15), '电压 (V)')
        painter.setPen(COL_I)
        painter.drawText(QPointF(top.right() - 62, 15), '电流 (A)')
        painter.setPen(COL_P)
        painter.drawText(QPointF(bot.left() + 6, bot.top() - 8), '功率 (W)')
        painter.setPen(COL_TEXT)
        for k in range(5):
            x = bot.left() + bot.width() * k / 4.0
            label = '现在' if k == 4 else '-%ds' % int(WINDOW_S * (4 - k) / 4.0)
            painter.drawText(QRectF(x - 26, bot.bottom() + 4, 52, 16), Qt.AlignHCenter, label)
        painter.end()


class DpsView(QWidget):
    sig_switch_app = pyqtSignal(int)
    sig_set_target = pyqtSignal(float, float)
    sig_output = pyqtSignal(bool)
    sig_clear_alert = pyqtSignal()
    sig_record_start = pyqtSignal(str)
    sig_record_stop = pyqtSignal()
    sig_live_target = pyqtSignal(float, float, bool)

    def __init__(self, parent=None):
        super().__init__(parent)
        self._connected = False
        self._link_ok = False
        self._link_text = '未连接'
        self._last = None
        self._recording = False
        self._dirty = False
        self._updating = False
        self._plot_dirty = False
        self._build()
        self._plot_timer = QTimer(self)
        self._plot_timer.timeout.connect(self._on_plot_tick)
        self._plot_timer.start(100)
        self._live_timer = QTimer(self)
        self._live_timer.setInterval(100)
        self._live_timer.timeout.connect(self._on_live_tick)
        self._last_live_sent = None
        self._refresh_controls()

    def _build(self):
        root = QVBoxLayout(self)
        root.setContentsMargins(8, 8, 8, 8)
        root.setSpacing(8)

        row1 = QHBoxLayout()
        box_state = QGroupBox('设备状态与 APP 切换')
        g = QGridLayout(box_state)
        self.lbl_app = QLabel('—')
        self.lbl_link = QLabel('未连接')
        self.lbl_output = QLabel('—')
        self.lbl_mode = QLabel('—')
        self.lbl_fault = QLabel('—')
        g.addWidget(QLabel('当前设备 APP'), 0, 0)
        g.addWidget(self.lbl_app, 0, 1)
        g.addWidget(QLabel('DPS 监控'), 0, 2)
        g.addWidget(self.lbl_link, 0, 3, 1, 2)
        g.addWidget(QLabel('输出状态'), 1, 0)
        g.addWidget(self.lbl_output, 1, 1)
        g.addWidget(QLabel('工作模式'), 1, 2)
        g.addWidget(self.lbl_mode, 1, 3)
        g.addWidget(QLabel('保护/提示'), 2, 0)
        g.addWidget(self.lbl_fault, 2, 1, 1, 4)
        g.addWidget(QLabel('切换设备 APP'), 3, 0)
        self.btn_switch_app = QPushButton('切换到数控电源…')
        self.btn_switch_app.setToolTip('切换前会二次确认；设备正在输出时切换将关闭输出。上位机页面切换不会改变设备 APP。')
        self.btn_switch_app.clicked.connect(self._on_switch_app)
        g.addWidget(self.btn_switch_app, 3, 1, 1, 4)
        g.setColumnStretch(1, 1)
        g.setColumnStretch(3, 1)
        row1.addWidget(box_state, 3)

        box_meas = QGroupBox('实时测量（设备显示值）')
        gm = QGridLayout(box_meas)
        self.lbl_v = QLabel('—')
        self.lbl_i = QLabel('—')
        self.lbl_p = QLabel('—')
        for r, (title, val) in enumerate([('电压', self.lbl_v), ('电流', self.lbl_i), ('功率', self.lbl_p)]):
            gm.addWidget(QLabel(title), r, 0)
            val.setStyleSheet('font-size: 18px; font-weight: bold;')
            gm.addWidget(val, r, 1)
        gm.setColumnStretch(1, 1)
        row1.addWidget(box_meas, 2)
        root.addLayout(row1)

        row2 = QHBoxLayout()
        box_set = QGroupBox('目标设定（手动设定，或勾选实时调节连续下发）')
        gs = QGridLayout(box_set)
        self.spin_v = HoverStepSpinBox()
        self.spin_v.setRange(1.0, 36.0)
        self.spin_v.setDecimals(3)
        self.spin_v.setSingleStep(0.05)
        self.spin_v.wheel_step = 0.05
        self.spin_v.setSuffix(' V')
        self.spin_v.setToolTip('可直接输入；鼠标停在输入框上用滚轮可按 0.05 V 步进调节')
        self.spin_i = QDoubleSpinBox()
        self.spin_i.setRange(0.1, 10.0)
        self.spin_i.setDecimals(3)
        self.spin_i.setSingleStep(0.01)
        self.spin_i.setSuffix(' A')
        self.spin_v.valueChanged.connect(self._on_voltage_changed)
        self.spin_i.valueChanged.connect(self._on_edit_changed)
        self.slider_v = QSlider(Qt.Horizontal)
        self.slider_v.setRange(20, 720)          # 0.05 V/格，20=1.00 V，720=36.00 V
        self.slider_v.setSingleStep(1)
        self.slider_v.setPageStep(20)
        self.slider_v.valueChanged.connect(self._on_slider_changed)
        self.slider_i = QSlider(Qt.Horizontal)
        self.slider_i.setRange(2, 200)            # 0.05 A/格，2=0.10 A，200=10.00 A
        self.slider_i.setSingleStep(1)
        self.slider_i.setPageStep(20)
        self.slider_i.setValue(2)
        self.slider_i.valueChanged.connect(self._on_current_slider_changed)
        self.btn_set = QPushButton('设定')
        self.btn_set.setObjectName('PrimaryButton')
        self.btn_set.clicked.connect(self._on_set_target)
        self.chk_live = QCheckBox('实时调节（连续下发）')
        self.chk_live.setToolTip('勾选后拖动滑块、滚轮或修改输入框会连续下发最新目标；只改目标，不改变输出开关')
        self.chk_live.toggled.connect(self._on_live_toggled)
        self.lbl_live = QLabel('')
        self.lbl_live.setWordWrap(True)
        self.lbl_live.setStyleSheet('color:#a6adc8;')
        gs.addWidget(QLabel('目标电压'), 0, 0)
        gs.addWidget(self.spin_v, 0, 1)
        gs.addWidget(self.btn_set, 0, 2)
        gs.addWidget(QLabel('快速调节电压'), 1, 0)
        gs.addWidget(self.slider_v, 1, 1, 1, 2)
        gs.addWidget(QLabel('目标电流'), 2, 0)
        gs.addWidget(self.spin_i, 2, 1)
        gs.addWidget(self.chk_live, 2, 2)
        gs.addWidget(QLabel('快速调节电流'), 3, 0)
        gs.addWidget(self.slider_i, 3, 1, 1, 2)
        self.lbl_target = QLabel('设备当前目标：—')
        gs.addWidget(self.lbl_live, 4, 0, 1, 3)
        gs.addWidget(self.lbl_target, 5, 0, 1, 3)
        box_set.setToolTip('范围 1.000~36.000 V / 0.100~10.000 A；只改目标，不改变输出开关。'
                            '电压滚轮步进 0.05 V；电压/电流滑块步进 0.05；实时调节约每 0.5 s 下发一次最新值。')
        row2.addWidget(box_set, 3)

        box_out = QGroupBox('输出与故障')
        go = QGridLayout(box_out)
        self.btn_on = QPushButton('开启输出')
        self.btn_on.clicked.connect(self._on_output_on)
        self.btn_off = QPushButton('关闭输出')
        self.btn_off.clicked.connect(self._on_output_off)
        self.btn_clear = QPushButton('清除故障提示')
        self.btn_clear.clicked.connect(self._on_clear_alert)
        go.addWidget(self.btn_on, 0, 0)
        go.addWidget(self.btn_off, 0, 1)
        go.addWidget(self.btn_clear, 1, 0, 1, 2)
        otip = QLabel('开输出需确认，走设备完整保护/上电流程；关输出立即执行；清除故障不会打开输出。')
        otip.setWordWrap(True)
        otip.setStyleSheet('color:#a6adc8;')
        go.addWidget(otip, 2, 0, 1, 2)
        row2.addWidget(box_out, 2)

        box_rec = QGroupBox('CSV 记录')
        gr = QGridLayout(box_rec)
        self.btn_rec_start = QPushButton('开始记录…')
        self.btn_rec_start.clicked.connect(self._on_record_start)
        self.btn_rec_stop = QPushButton('停止记录')
        self.btn_rec_stop.clicked.connect(self._on_record_stop)
        self.lbl_record = QLabel('未记录')
        self.lbl_record.setWordWrap(True)
        gr.addWidget(self.btn_rec_start, 0, 0)
        gr.addWidget(self.btn_rec_stop, 0, 1)
        gr.addWidget(self.lbl_record, 1, 0, 1, 2)
        row2.addWidget(box_rec, 3)
        root.addLayout(row2)

        box_plot = QGroupBox('实时曲线（最近 60 秒；CSV 保留全部数据点）')
        gp = QVBoxLayout(box_plot)
        self.plot = DpsCurvePlot()
        gp.addWidget(self.plot)
        root.addWidget(box_plot, 1)

    # ------------------------------------------------------------ 外部更新
    def set_connected(self, ok: bool) -> None:
        self._connected = ok
        if not ok:
            self._stop_live('已断开')
            self._link_ok = False
            self._last = None
            self._dirty = False
            self.lbl_link.setText('未连接')
            self._clear_labels()
            self.plot.clear_data('未连接')
        elif not self.chk_live.isChecked():
            self.lbl_live.setText('未开启')
            self.lbl_live.setToolTip('')
        self._refresh_controls()

    def set_link(self, ok: bool, message: str) -> None:
        self._link_ok = ok
        self._link_text = message
        self.lbl_link.setText(('运行中 · ' if ok else '已停止：') + message)
        if not ok:
            self._stop_live(message or 'DPS 监控未运行')
            self._last = None
            self._clear_labels()
            self.plot.clear_data(message or 'DPS 监控未运行')
        self._refresh_controls()

    def set_record_state(self, active: bool, text: str) -> None:
        self._recording = active
        self.lbl_record.setText(('记录中：' if active else '') + text)
        self._refresh_controls()

    def mark_target_applied(self) -> None:
        self._dirty = False
        self._refresh_controls()

    def _clear_labels(self) -> None:
        self.lbl_app.setText('—')
        for lbl in (self.lbl_output, self.lbl_mode, self.lbl_fault, self.lbl_v, self.lbl_i, self.lbl_p):
            lbl.setText('—')
        self.lbl_fault.setStyleSheet('')
        self.lbl_target.setText('设备当前目标：—')

    def _refresh_controls(self) -> None:
        t = self._last
        valid = bool(self._connected and self._link_ok and t is not None and t.get('valid'))
        self.btn_switch_app.setEnabled(bool(self._connected and self._link_ok and t is not None
                                            and t.get('app') != APP_POWER))
        live = self.chk_live.isChecked()
        self.btn_set.setEnabled(bool(valid and not live))
        self.btn_on.setEnabled(bool(valid and not t.get('output_on') and not t.get('alert') and not t.get('fault')))
        self.btn_off.setEnabled(bool(valid and t.get('output_on')))
        self.btn_clear.setEnabled(bool(valid and (t.get('alert') or t.get('fault'))))
        self.btn_rec_start.setEnabled(bool(valid and not self._recording))
        self.btn_rec_stop.setEnabled(bool(self._recording))
        self.spin_v.setEnabled(bool(self._connected and self._link_ok))
        self.spin_i.setEnabled(bool(self._connected and self._link_ok))
        self.slider_v.setEnabled(bool(self._connected and self._link_ok))
        self.slider_i.setEnabled(bool(self._connected and self._link_ok))
        self.chk_live.setEnabled(bool(self._connected and self._link_ok))

    def _on_plot_tick(self) -> None:
        if self._plot_dirty:
            self._plot_dirty = False
            self.plot.update()

    def _sync_spin(self, spin, value: float) -> None:
        self._updating = True
        try:
            spin.setValue(value)
            self.slider_i.setValue(int(round(value * 20.0)))
        finally:
            self._updating = False

    def _sync_voltage(self, value: float) -> None:
        self._updating = True
        try:
            self.spin_v.setValue(value)
            self.slider_v.setValue(int(round(value * 20.0)))
        finally:
            self._updating = False

    def _on_edit_changed(self, _value) -> None:
        if self._updating:
            return
        self._updating = True
        try:
            self.slider_i.setValue(int(round(self.spin_i.value() * 20.0)))
        finally:
            self._updating = False
        self._dirty = True

    def _on_voltage_changed(self, value) -> None:
        if self._updating:
            return
        self._updating = True
        try:
            self.slider_v.setValue(int(round(value * 20.0)))
        finally:
            self._updating = False
        self._dirty = True

    def _on_slider_changed(self, value) -> None:
        if self._updating:
            return
        self._updating = True
        try:
            self.spin_v.setValue(value / 20.0)
        finally:
            self._updating = False
        self._dirty = True

    def _on_current_slider_changed(self, value) -> None:
        if self._updating:
            return
        self._updating = True
        try:
            self.spin_i.setValue(value / 20.0)
        finally:
            self._updating = False
        self._dirty = True

    def _on_live_toggled(self, checked: bool) -> None:
        if checked:
            if not (self._connected and self._link_ok):
                self._stop_live('未连接，无法实时调节')
                return
            self._last_live_sent = None
            self.lbl_live.setText('实时调节中：约每 0.5 s 下发最新目标（不改变输出）')
            self._live_timer.start()
            self._on_live_tick(True)
        else:
            self._live_timer.stop()
            self._last_live_sent = None
            self._dirty = False
            self.lbl_live.setText('未开启')
            self.sig_live_target.emit(0.0, 0.0, False)
        self._refresh_controls()

    def _on_live_tick(self, force: bool = False) -> None:
        if not self.chk_live.isChecked():
            return
        t = self._last
        if not (self._connected and self._link_ok and t is not None and t.get('valid')):
            self._stop_live('设备不在数控电源 APP 或链路不可用，实时调节已停止')
            return
        value = (round(self.spin_v.value(), 3), round(self.spin_i.value(), 3))
        if force or value != self._last_live_sent:
            self._last_live_sent = value
            self.sig_live_target.emit(value[0], value[1], True)

    def stop_live(self, reason: str) -> None:
        """工作线程报告实时下发失败，或链路/设备状态变化时停止连续调节。"""
        self._stop_live(reason)

    def _stop_live(self, reason: str = '') -> None:
        if self.chk_live.isChecked():
            self.chk_live.setChecked(False)
        if reason:
            self.lbl_live.setText(reason)
            self.lbl_live.setToolTip(reason)

    def update_telemetry(self, t) -> None:
        self._last = t
        if t is None:
            self._stop_live('设备遥测不可用，实时调节已停止')
            self._clear_labels()
            self._refresh_controls()
            return
        self.lbl_app.setText(t.get('app_name', '—'))
        if self._link_ok:
            rate = t.get('rate_hz', 0.0)
            self.lbl_link.setText('运行中 · 实际 %.1f Hz' % rate)
        if not t.get('valid'):
            self._stop_live('设备不在数控电源 APP，实时调节已停止')
            self._clear_labels()
            self.lbl_app.setText(t.get('app_name', '—'))
            self.lbl_output.setText('—（DPS 未运行）')
            self.lbl_mode.setText('—')
            self.lbl_fault.setText('—')
            self.lbl_target.setText('设备当前目标：—')
            note = '设备当前在「%s」，DPS 未运行，无有效数据' % t.get('app_name', '未知')
            self.plot.set_points_valid(False, note)
            self._refresh_controls()
            return

        self.lbl_output.setText('ON（输出中）' if t.get('output_on') else 'OFF')
        self.lbl_mode.setText(t.get('mode', '—'))
        alert = t.get('alert', 0)
        fault = t.get('fault', 0)
        if alert:
            ftxt = ALERT_NAMES.get(alert, '提示 %d' % alert)
            self.lbl_fault.setStyleSheet('color:#f38ba8; font-weight:bold;')
        elif fault:
            ftxt = FAULT_NAMES.get(fault, '故障 %d' % fault) + '（已锁存，待确认）'
            self.lbl_fault.setStyleSheet('color:#f38ba8; font-weight:bold;')
        else:
            ftxt = '正常'
            self.lbl_fault.setStyleSheet('color:#a6e3a1;')
        self.lbl_fault.setText(ftxt)
        self.lbl_v.setText('%.3f V' % t['voltage'])
        self.lbl_i.setText('%.3f A' % t['current'])
        self.lbl_p.setText('%.3f W' % t['power'])
        self.lbl_target.setText('设备当前目标：%.3f V / %.3f A' % (t['target_voltage'], t['target_current']))
        if (not self._dirty and not self.chk_live.isChecked() and
                not self.spin_v.hasFocus() and not self.spin_i.hasFocus()):
            if abs(self.spin_v.value() - t['target_voltage']) > 0.0005:
                self._sync_voltage(t['target_voltage'])
            if abs(self.spin_i.value() - t['target_current']) > 0.0005:
                self._sync_spin(self.spin_i, t['target_current'])
        self.plot.set_points_valid(True)
        self.plot.append_point(t.get('ts', time.time()), t['voltage'], t['current'], t['power'])
        self._plot_dirty = True
        self._refresh_controls()

    # ------------------------------------------------------------ 用户动作
    def _on_switch_app(self) -> None:
        t = self._last
        if not self._connected or not self._link_ok or t is None:
            return
        target = APP_POWER
        current = t.get('app')
        name = APP_NAMES.get(target, str(target))
        if current == target:
            return
        msg = '确认将设备切换到「%s」？' % name
        if current == APP_POWER and t.get('output_on'):
            msg = '⚠ 设备正在输出，切换 APP 将关闭输出。\n\n' + msg
        if QMessageBox.question(self, '确认切换设备 APP', msg) == QMessageBox.Yes:
            self.sig_switch_app.emit(int(target))

    def _on_set_target(self) -> None:
        if not self._connected or self._link_ok is False:
            return
        if self.chk_live.isChecked():
            return
        self.sig_set_target.emit(round(self.spin_v.value(), 3), round(self.spin_i.value(), 3))

    def _on_output_on(self) -> None:
        t = self._last
        if not t or not t.get('valid'):
            return
        msg = ('确认开启设备输出？\n\n当前目标设定：%.3f V / %.3f A\n'
               '设备将按现有保护与上电时序合闸。') % (self.spin_v.value(), self.spin_i.value())
        if QMessageBox.question(self, '确认开启输出', msg) == QMessageBox.Yes:
            self.sig_output.emit(True)

    def _on_output_off(self) -> None:
        self.sig_output.emit(False)

    def _on_clear_alert(self) -> None:
        t = self._last
        if not t:
            return
        alert = t.get('alert', 0)
        fault = t.get('fault', 0)
        what = ALERT_NAMES.get(alert, '提示 %d' % alert) if alert else FAULT_NAMES.get(fault, '故障 %d' % fault)
        msg = ('确认清除设备上的「%s」提示？\n\n只清除提示与故障锁存，输出保持关闭，'
               '不会自动恢复输出；之后需要单独点击「开启输出」。') % what
        if QMessageBox.question(self, '确认清除故障提示', msg) == QMessageBox.Yes:
            self.sig_clear_alert.emit()

    def _on_record_start(self) -> None:
        default = 'dps_%s.csv' % datetime.now().strftime('%Y%m%d_%H%M%S')
        path, _ = QFileDialog.getSaveFileName(self, '保存 DPS 数据记录', default, 'CSV 文件 (*.csv)')
        if not path:
            return
        if not path.lower().endswith('.csv'):
            path += '.csv'
        self.sig_record_start.emit(path)

    def _on_record_stop(self) -> None:
        self.sig_record_stop.emit()

    def apply_scale(self, scale: float) -> None:
        pass
