# -*- coding: utf-8 -*-
"""上位机自绘图表：通用时间曲线、DSO 暂停帧波形、AWG 参数波形示意图。"""
from __future__ import annotations

import math
import random
from collections import deque

from PyQt5.QtCore import QPointF, QRectF, Qt
from PyQt5.QtGui import QColor, QFont, QPainter, QPen, QPolygonF
from PyQt5.QtWidgets import QWidget


COL_BG = QColor("#212134")
COL_GRID = QColor("#313244")
COL_AXIS = QColor("#585b70")
COL_TEXT = QColor("#a6adc8")
COL_TITLE = QColor("#89b4fa")


def _nice_span(lo, hi, include_zero=False):
    if include_zero:
        lo, hi = min(lo, 0.0), max(hi, 0.0)
    if hi - lo < 1e-12:
        pad = max(abs(hi) * 0.1, 1.0)
        return lo - pad, hi + pad
    pad = (hi - lo) * 0.12
    return lo - pad, hi + pad


def _fmt_num(v, span):
    if span >= 10000:
        return "%.0f" % v
    if span >= 100:
        return "%.1f" % v
    if span >= 1:
        return "%.2f" % v
    if span >= 0.01:
        return "%.3f" % v
    return "%.4f" % v


def fmt_time_seconds(sec):
    if sec >= 1.0:
        return "%.3g s" % sec
    if sec >= 1e-3:
        return "%.3g ms" % (sec * 1e3)
    if sec >= 1e-6:
        return "%.3g us" % (sec * 1e6)
    return "%.3g ns" % (sec * 1e9)


class TimeSeriesPlot(QWidget):
    """单通道时间曲线：固定窗口，None 表示无效/超量程并断开线段。"""

    def __init__(self, window_s, y_label="", color="#89b4fa", parent=None):
        super().__init__(parent)
        self.window_s = float(window_s)
        self.y_label = y_label
        self.color = QColor(color)
        self._pts = deque(maxlen=4000)
        self._note = "等待数据…"
        self._range_note = "约 5 Hz 遥测" if window_s else ""
        self.setMinimumHeight(160)

    def set_y_label(self, text):
        self.y_label = text
        self.update()

    def clear_data(self, note="等待数据…"):
        self._pts.clear()
        self._note = note
        self.update()

    def append_point(self, ts, value):
        self._pts.append((float(ts), None if value is None else float(value)))
        cutoff = float(ts) - self.window_s - 1.0
        while self._pts and self._pts[0][0] < cutoff:
            self._pts.popleft()
        self.update()

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing, True)
        w, h = self.width(), self.height()
        p.fillRect(0, 0, w, h, COL_BG)
        p.setPen(QPen(COL_GRID, 1))
        p.drawRect(0, 0, w - 1, h - 1)
        font = QFont(p.font())
        font.setPointSize(9)
        p.setFont(font)
        p.setPen(COL_TITLE)
        p.drawText(QRectF(8, 3, w - 16, 20), Qt.AlignLeft | Qt.AlignVCenter,
                   "%s（最近 %.0f 秒）" % (self.y_label or "曲线", self.window_s))

        pts = list(self._pts)
        valid = [(t, v) for t, v in pts if v is not None]
        if len(valid) < 2:
            p.setPen(COL_TEXT)
            p.drawText(self.rect(), Qt.AlignCenter, self._note if not valid else "正在等待数据点…")
            p.end()
            return
        now = pts[-1][0]
        t0 = now - self.window_s
        pts = [(t, v) for t, v in pts if t >= t0 - 0.05]
        valid = [(t, v) for t, v in pts if v is not None]
        if len(valid) < 2:
            p.setPen(COL_TEXT)
            p.drawText(self.rect(), Qt.AlignCenter, "正在等待数据点…")
            p.end()
            return
        lo, hi = _nice_span(min(v for _, v in valid), max(v for _, v in valid))
        ml, mr, mt, mb = 62, 14, 28, 30
        plot = QRectF(ml, mt, max(10, w - ml - mr), max(10, h - mt - mb))
        span = hi - lo

        def x_of(t):
            return plot.left() + (t - t0) / self.window_s * plot.width()

        def y_of(v):
            return plot.bottom() - (v - lo) / span * plot.height()

        for k in range(5):
            y = plot.top() + plot.height() * k / 4.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y))
            p.setPen(COL_TEXT)
            val = hi - span * k / 4.0
            p.drawText(QRectF(2, y - 8, ml - 7, 16), Qt.AlignRight | Qt.AlignVCenter,
                       _fmt_num(val, span))
        for k in range(5):
            x = plot.left() + plot.width() * k / 4.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()))
            p.setPen(COL_TEXT)
            label = "现在" if k == 4 else "-%.1fs" % (self.window_s * (4 - k) / 4.0)
            p.drawText(QRectF(x - 26, plot.bottom() + 4, 52, 16), Qt.AlignHCenter, label)
        p.setPen(QPen(COL_AXIS, 1))
        p.drawRect(plot)

        p.setPen(QPen(self.color, 1.8))
        poly = []
        last_t = None
        for t, v in pts:
            if v is None:
                if len(poly) >= 2:
                    p.drawPolyline(QPolygonF(poly))
                elif len(poly) == 1:
                    p.drawPoint(poly[0])
                poly = []
                last_t = None
                continue
            if last_t is not None and t - last_t > 2.0:
                if len(poly) >= 2:
                    p.drawPolyline(QPolygonF(poly))
                elif len(poly) == 1:
                    p.drawPoint(poly[0])
                poly = []
            poly.append(QPointF(x_of(t), y_of(v)))
            last_t = t
        if len(poly) >= 2:
            p.drawPolyline(QPolygonF(poly))
        elif len(poly) == 1:
            p.drawPoint(poly[0])
        p.end()


class DsoWavePlot(QWidget):
    """暂停帧波形：横轴按快照时基换算，纵轴是设备显示码（0~255）。"""

    def __init__(self, parent=None):
        super().__init__(parent)
        self._frame = None
        self._note = "设备暂停或单次触发完成后，点击「读取当前帧」获取波形"
        self.setMinimumHeight(140)

    def clear_frame(self, note=""):
        self._frame = None
        self._note = note or "设备暂停或单次触发完成后，点击「读取当前帧」获取波形"
        self.update()

    def set_frame(self, frame):
        self._frame = frame
        self.update()

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing, True)
        w, h = self.width(), self.height()
        p.fillRect(0, 0, w, h, COL_BG)
        p.setPen(QPen(COL_GRID, 1))
        p.drawRect(0, 0, w - 1, h - 1)
        font = QFont(p.font())
        font.setPointSize(9)
        p.setFont(font)
        frame = self._frame
        if not frame or len(frame.get("samples", b"")) < 2:
            p.setPen(COL_TEXT)
            p.drawText(self.rect(), Qt.AlignCenter, self._note)
            p.end()
            return
        samples = frame["samples"]
        span = float(frame.get("time_span_s", 0.0)) or 1.0
        title = ("暂停帧波形（纵轴：显示码）· 时基 %s · 垂直 %s/div · %s"
                 % (frame.get("time_base_text", "?"), frame.get("v_div_text", "?"),
                    frame.get("couple_text", "?")))
        p.setPen(COL_TITLE)
        p.drawText(QRectF(8, 3, w - 16, 20), Qt.AlignLeft | Qt.AlignVCenter, title)
        ml, mr, mt, mb = 62, 16, 30, 34
        plot = QRectF(ml, mt, max(10, w - ml - mr), max(10, h - mt - mb))
        for k in range(5):
            y = plot.top() + plot.height() * k / 4.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y))
            p.setPen(COL_TEXT)
            code = 255 - 255 * k / 4.0
            p.drawText(QRectF(2, y - 8, ml - 7, 16), Qt.AlignRight | Qt.AlignVCenter, "%.0f" % code)
        for k in range(5):
            x = plot.left() + plot.width() * k / 4.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()))
            p.setPen(COL_TEXT)
            label = "0" if k == 0 else fmt_time_seconds(span * k / 4.0)
            p.drawText(QRectF(x - 30, plot.bottom() + 4, 60, 16), Qt.AlignHCenter, label)
        p.setPen(QPen(COL_AXIS, 1))
        p.drawRect(plot)

        p.setPen(QPen(QColor("#a6e3a1"), 1.6))
        poly = []
        n = len(samples)
        for i, code in enumerate(samples):
            x = plot.left() + (i / max(1, n - 1)) * plot.width()
            y = plot.bottom() - (float(code) / 255.0) * plot.height()
            poly.append(QPointF(x, y))
        p.drawPolyline(QPolygonF(poly))
        p.end()


class AwgPreview(QWidget):
    """按当前编辑的 AWG 参数绘制波形示意图（非实测波形）。"""

    WAVE_SINE, WAVE_RECT, WAVE_SAW, WAVE_DC, WAVE_HALF, WAVE_FULL = range(6)
    WAVE_UP, WAVE_DOWN, WAVE_EXPRISE, WAVE_EXPDECAY, WAVE_MULTI, WAVE_SINC = range(6, 12)
    WAVE_LORENZ, WAVE_NOISE = 12, 13

    def __init__(self, parent=None):
        super().__init__(parent)
        self._params = dict(wave=0, freq_hz=1000, duty_pct=50, amp_v=1.0, bias_v=0.0)
        self.setMinimumHeight(210)

    def set_params(self, wave, freq_hz, duty_pct, amp_v, bias_v):
        self._params = dict(wave=int(wave), freq_hz=int(freq_hz), duty_pct=int(duty_pct),
                            amp_v=float(amp_v), bias_v=float(bias_v))
        self.update()

    @staticmethod
    def _sample_wave(wave, phase, duty, amp, bias):
        """phase ∈ [0,1) 的单周期采样；与设备端 wave_generator.c 的波形形状一致。"""
        theta = 2.0 * math.pi * phase
        if wave == 0:
            val = bias + amp * math.sin(theta)
        elif wave == 1:
            val = bias + amp if phase < duty else bias - amp
        elif wave == 2:
            d = min(0.99, max(0.01, duty))
            if phase < d:
                val = bias - amp + (phase / (d if d > 0.01 else 0.01)) * 2.0 * amp
            else:
                val = bias + amp - ((phase - d) / max(0.01, 1.0 - d)) * 2.0 * amp
        elif wave == 3:
            val = bias
        elif wave == 4:
            val = bias + amp * max(0.0, math.sin(theta))
        elif wave == 5:
            val = bias + amp * abs(math.sin(theta / 2.0))
        elif wave in (6, 7):
            step = min(7, int(phase * 8))
            val = (bias - amp + step * (2.0 * amp / 8.0)) if wave == 6 else (bias + amp - step * (2.0 * amp / 8.0))
        elif wave in (8, 9):
            norm = (math.exp(phase * 8.0) - 1.0) / (math.exp(8.0) - 1.0)
            if wave == 9:
                norm = 1.0 - norm
            val = bias - amp + norm * 2.0 * amp
        elif wave == 10:
            val = bias + (amp / 1.8) * (math.sin(theta) + 0.5 * math.sin(2.0 * theta) +
                                         0.3 * math.sin(3.0 * theta))
        elif wave == 11:
            x = (phase - 0.5) / 0.25
            sinc = 1.0 if abs(x) < 1e-6 else math.sin(math.pi * x) / (math.pi * x)
            val = bias + amp * sinc
        elif wave == 12:
            x = (phase - 0.5) / 0.125
            val = bias - amp + (1.0 / (1.0 + x * x)) * 2.0 * amp
        else:
            val = bias + amp
        return min(4.95, max(-4.95, val))

    def _compute(self):
        prm = self._params
        wave = prm["wave"]
        cycles = 2.0
        count = 600
        vals = []
        if wave == self.WAVE_NOISE:
            rng = random.Random(1234567)
            vals = [min(4.95, max(-4.95, prm["bias_v"] + prm["amp_v"] * (rng.random() * 2.0 - 1.0)))
                    for _ in range(count)]
        else:
            duty = prm["duty_pct"] / 100.0
            for i in range(count):
                phase = (i / (count - 1) * cycles) % 1.0
                vals.append(self._sample_wave(wave, phase, duty, prm["amp_v"], prm["bias_v"]))
        period = 1.0 / max(1, prm["freq_hz"])
        return vals, cycles * period

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing, True)
        w, h = self.width(), self.height()
        p.fillRect(0, 0, w, h, COL_BG)
        p.setPen(QPen(COL_GRID, 1))
        p.drawRect(0, 0, w - 1, h - 1)
        font = QFont(p.font())
        font.setPointSize(9)
        p.setFont(font)
        prm = self._params
        p.setPen(COL_TITLE)
        p.drawText(QRectF(8, 3, w - 16, 20), Qt.AlignLeft | Qt.AlignVCenter,
                   "波形示意图（按当前编辑参数计算，非实测）")
        vals, total_s = self._compute()
        lo, hi = _nice_span(min(vals), max(vals))
        span = hi - lo
        ml, mr, mt, mb = 48, 12, 44, 38
        if w < ml + mr + 40 or h < mt + mb + 30:
            p.end()
            return
        plot = QRectF(ml, mt, w - ml - mr, h - mt - mb)

        def y_of(v):
            return plot.bottom() - (v - lo) / span * plot.height()

        for k in range(5):
            y = plot.top() + plot.height() * k / 4.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y))
            p.setPen(COL_TEXT)
            p.drawText(QRectF(2, y - 8, ml - 7, 16), Qt.AlignRight | Qt.AlignVCenter,
                       "%.2f" % (hi - span * k / 4.0))
        for k in range(3):
            x = plot.left() + plot.width() * k / 2.0
            p.setPen(QPen(COL_GRID, 1))
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()))
            p.setPen(COL_TEXT)
            label = "%.3g ms" % (total_s * k / 2.0 * 1000.0) if total_s >= 1e-3 else "%.0f us" % (total_s * k / 2.0 * 1e6)
            p.drawText(QRectF(x - 32, plot.bottom() + 4, 64, 16), Qt.AlignHCenter, label)
        p.setPen(QPen(COL_AXIS, 1))
        p.drawRect(plot)
        p.setPen(QPen(QColor("#f9e2af"), 1.8))
        poly = [QPointF(plot.left() + i / (len(vals) - 1) * plot.width(), y_of(v))
                for i, v in enumerate(vals)]
        p.drawPolyline(QPolygonF(poly))
        p.setPen(COL_TEXT)
        text = "频率 %.0f Hz  ·  占空设置 %.0f%%  ·  振幅 %.2f V  ·  偏置 %.2f V  ·  峰峰值约 %.2f V" % (
            prm["freq_hz"], prm["duty_pct"], prm["amp_v"], prm["bias_v"], max(vals) - min(vals))
        p.drawText(QRectF(8, 22, w - 16, 18), Qt.AlignLeft | Qt.AlignVCenter, text)
        p.drawText(QRectF(8, h - 18, w - 16, 16), Qt.AlignHCenter | Qt.AlignVCenter, "时间（横轴） / 电压 (V，纵轴)")
        p.end()
