"""Reusable tuning slider widget for irFFB DSP parameters."""

from __future__ import annotations

from dataclasses import dataclass

from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QWheelEvent
from PySide6.QtWidgets import (
    QDoubleSpinBox,
    QHBoxLayout,
    QLabel,
    QSlider,
    QVBoxLayout,
    QWidget,
)


class NonScrollSlider(QSlider):
    """QSlider that ignores mouse wheel events to prevent accidental value changes while scrolling."""

    def wheelEvent(self, event: QWheelEvent) -> None:
        event.ignore()


class NonScrollDoubleSpinBox(QDoubleSpinBox):
    """QDoubleSpinBox that ignores mouse wheel events to prevent accidental value changes while scrolling."""

    def wheelEvent(self, event: QWheelEvent) -> None:
        event.ignore()


@dataclass(frozen=True)
class SliderSpec:
    """Configuration for a single DSP tuning parameter."""

    key: str
    label: str
    minimum: float
    maximum: float
    default: float
    step: float = 1.0
    decimals: int = 0
    suffix: str = ""
    description: str = ""


class TuningSlider(QWidget):
    """Synchronized horizontal slider and numeric spinbox for a DSP parameter."""

    settingChanged = Signal(str, object)

    def __init__(self, spec: SliderSpec, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._spec = spec
        self._scale = 10 ** spec.decimals
        self._syncing = False

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 4, 0, 4)
        root.setSpacing(6)

        header = QHBoxLayout()
        header.setContentsMargins(0, 0, 0, 0)
        header.setSpacing(8)

        self._label = QLabel(spec.label, self)
        self._label.setObjectName("sliderLabel")

        self._spin = NonScrollDoubleSpinBox(self)
        self._spin.setObjectName("sliderSpin")
        self._spin.setDecimals(spec.decimals)
        self._spin.setRange(spec.minimum, spec.maximum)
        self._spin.setSingleStep(spec.step)
        if spec.suffix:
            self._spin.setSuffix(spec.suffix)
        self._spin.setKeyboardTracking(False)
        self._spin.setFixedWidth(96)
        self._spin.setAlignment(Qt.AlignmentFlag.AlignRight)

        if spec.description:
            self.setToolTip(spec.description)
            self._label.setToolTip(spec.description)
            self._spin.setToolTip(spec.description)

        header.addWidget(self._label, 1)
        header.addWidget(self._spin, 0)

        self._slider = NonScrollSlider(Qt.Orientation.Horizontal, self)
        self._slider.setObjectName("tuningSlider")
        self._slider.setMinimumHeight(24)
        if spec.description:
            self._slider.setToolTip(spec.description)
        self._slider.setRange(
            round(spec.minimum * self._scale),
            round(spec.maximum * self._scale),
        )
        self._slider.setSingleStep(max(1, round(spec.step * self._scale)))
        self._slider.setPageStep(max(1, round(spec.step * 5 * self._scale)))

        root.addLayout(header)
        root.addWidget(self._slider)

        self._slider.valueChanged.connect(self._on_slider_changed)
        self._spin.valueChanged.connect(self._on_spin_changed)

        self.set_value(spec.default)

    @property
    def key(self) -> str:
        return self._spec.key

    def value(self) -> int | float:
        raw = self._spin.value()
        return int(round(raw)) if self._spec.decimals == 0 else float(round(raw, self._spec.decimals))

    def set_value(self, value: float | int) -> None:
        """Update the displayed value without emitting settingChanged."""
        clamped = max(self._spec.minimum, min(self._spec.maximum, float(value)))
        self._syncing = True
        try:
            self._spin.setValue(clamped)
            self._slider.setValue(round(clamped * self._scale))
        finally:
            self._syncing = False

    def _on_slider_changed(self, raw_int: int) -> None:
        val = raw_int / self._scale
        if self._syncing:
            return
        self._syncing = True
        try:
            self._spin.setValue(val)
        finally:
            self._syncing = False
        self.settingChanged.emit(self._spec.key, self.value())

    def _on_spin_changed(self, val: float) -> None:
        if self._syncing:
            return
        self._syncing = True
        try:
            self._slider.setValue(round(val * self._scale))
        finally:
            self._syncing = False
        self.settingChanged.emit(self._spec.key, self.value())
