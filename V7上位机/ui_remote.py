# -*- coding: utf-8 -*-
"""远程监控一级页面：左侧二级菜单组织各设备 APP 页面。"""
from __future__ import annotations

from PyQt5.QtCore import pyqtSignal
from PyQt5.QtWidgets import (
    QHBoxLayout, QListWidget, QStackedWidget, QVBoxLayout, QWidget,
)


class RemoteMonitorView(QWidget):
    page_changed = pyqtSignal(str)

    def __init__(self, pages, parent=None):
        """pages: [(key, title, widget), ...]，key 与 Worker.set_active_tab 一致。"""
        super().__init__(parent)
        self._keys = []
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        body = QHBoxLayout()
        body.setSpacing(8)

        self.nav = QListWidget()
        self.nav.setObjectName("NavList")
        self.nav.setFixedWidth(150)
        self.stack = QStackedWidget()
        for key, title, widget in pages:
            self._keys.append(key)
            self.nav.addItem(title)
            self.stack.addWidget(widget)
        body.addWidget(self.nav)
        body.addWidget(self.stack, 1)
        root.addLayout(body, 1)

        self.nav.currentRowChanged.connect(self._on_row_changed)
        self.nav.setCurrentRow(0)

    def _on_row_changed(self, row: int) -> None:
        self.stack.setCurrentIndex(row)
        if 0 <= row < len(self._keys):
            self.page_changed.emit(self._keys[row])

    def current_key(self) -> str:
        row = self.nav.currentRow()
        if 0 <= row < len(self._keys):
            return self._keys[row]
        return "other"

    def apply_scale(self, scale: float) -> None:
        self.nav.setFixedWidth(max(110, int(round(150 * scale))))
