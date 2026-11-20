"""Live force output, peak-hold, and clipping meters."""

from __future__ import annotations

from PySide6.QtCore import QRectF, Qt, Signal
from PySide6.QtGui import QColor, QLinearGradient, QPainter, QPaintEvent, QPen
from PySide6.QtWidgets import (
    QHBoxLayout,
    QLabel,
    QPushButton,
    QVBoxLayout,
    QWidget,
)


class ForceBarWidget(QWidget):
    """Custom-painted horizontal FFB output bar with peak-hold indicator."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._force_pct = 0.0
        self._peak_pct = 0.0
        self._clipped = False
        self.setMinimumHeight(24)
        self.setMaximumHeight(28)

    @property
    def force_pct(self) -> float:
        return self._force_pct

    @property
    def peak_pct(self) -> float:
        return self._peak_pct

    def set_force(self, force_pct: float, clipped: bool = False) -> None:
        clamped = max(0.0, min(100.0, float(force_pct)))
        self._force_pct = clamped
        self._clipped = bool(clipped)
        if clamped >= self._peak_pct:
            self._peak_pct = clamped
        else:
            self._peak_pct = max(clamped, self._peak_pct - 0.8)
        self.update()

    def reset_peak(self) -> None:
        self._peak_pct = self._force_pct
        self._clipped = False
        self.update()

    def paintEvent(self, _event: QPaintEvent) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)

        rect = QRectF(self.rect()).adjusted(1.0, 1.0, -1.0, -1.0)
        radius = 6.0

        # Track background
        painter.setPen(QPen(QColor("#2c3440"), 1.0))
        painter.setBrush(QColor("#0f1318"))
        painter.drawRoundedRect(rect, radius, radius)

        # Fill bar
        fill_ratio = self._force_pct / 100.0
        if fill_ratio > 0.001:
            fill_width = max(4.0, rect.width() * fill_ratio)
            fill_rect = QRectF(rect.left(), rect.top(), fill_width, rect.height())

            grad = QLinearGradient(rect.left(), 0.0, rect.right(), 0.0)
            grad.setColorAt(0.0, QColor("#22c55e"))
            grad.setColorAt(0.70, QColor("#38bdf8"))
            grad.setColorAt(0.88, QColor("#f59e0b"))
            grad.setColorAt(1.0, QColor("#ef4444"))

            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(grad)
            painter.drawRoundedRect(fill_rect, radius, radius)

        # Subtle tick marks at 25%, 50%, 75%
        painter.setPen(QPen(QColor(255, 255, 255, 28), 1.0))
        for frac in (0.25, 0.50, 0.75):
            x = rect.left() + rect.width() * frac
            painter.drawLine(int(x), int(rect.top() + 3), int(x), int(rect.bottom() - 3))

        # Peak hold line
        if self._peak_pct > 1.0:
            peak_x = rect.left() + rect.width() * (self._peak_pct / 100.0)
            peak_color = QColor("#ef4444") if self._clipped or self._peak_pct >= 98.0 else QColor("#f8fafc")
            painter.setPen(QPen(peak_color, 2.0))
            painter.drawLine(int(peak_x), int(rect.top() + 2), int(peak_x), int(rect.bottom() - 2))


class LiveTelemetryPanel(QWidget):
    """Live force meter, clipping indicator/reset, and telemetry summary."""

    resetClipRequested = Signal()

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(10)

        top_row = QHBoxLayout()
        top_row.setSpacing(10)

        title = QLabel("Live FFB Output", self)
        title.setObjectName("sectionTitle")

        self._force_label = QLabel("0.0%", self)
        self._force_label.setObjectName("monoValue")

        self._clip_badge = QLabel("OK", self)
        self._clip_badge.setObjectName("clipBadgeOk")
        self._clip_badge.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self._clip_badge.setMinimumWidth(84)

        self._clip_count_label = QLabel("Clips: 0", self)
        self._clip_count_label.setObjectName("mutedLabel")

        self._reset_clip_btn = QPushButton("Reset Clip", self)
        self._reset_clip_btn.setObjectName("secondaryButton")
        self._reset_clip_btn.clicked.connect(self._on_reset_clicked)

        top_row.addWidget(title)
        top_row.addStretch(1)
        top_row.addWidget(self._force_label)
        top_row.addWidget(self._clip_badge)
        top_row.addWidget(self._clip_count_label)
        top_row.addWidget(self._reset_clip_btn)

        self._force_bar = ForceBarWidget(self)

        stats_row = QHBoxLayout()
        stats_row.setSpacing(16)

        self._rpm_label = QLabel("RPM: —", self)
        self._rpm_label.setObjectName("monoMuted")
        self._speed_label = QLabel("Speed: —", self)
        self._speed_label.setObjectName("monoMuted")
        self._di_label = QLabel("DI: 0 → 0", self)
        self._di_label.setObjectName("monoMuted")

        stats_row.addWidget(self._rpm_label)
        stats_row.addWidget(self._speed_label)
        stats_row.addStretch(1)
        stats_row.addWidget(self._di_label)

        layout.addLayout(top_row)
        layout.addWidget(self._force_bar)
        layout.addLayout(stats_row)

    def update_telemetry(self, telemetry: dict) -> None:
        force_pct = float(telemetry.get("force_pct", 0.0))
        clipped = bool(telemetry.get("clipped", False))
        clip_count = int(telemetry.get("clip_count", 0))
        connected = bool(telemetry.get("connected", False))
        rpm = float(telemetry.get("rpm", 0.0))
        redline = float(telemetry.get("redline", 0.0))
        speed_ms = float(telemetry.get("speed", 0.0))
        raw_di = int(telemetry.get("raw_di", 0))
        out_di = int(telemetry.get("out_di", 0))

        self._force_bar.set_force(force_pct, clipped)
        self._force_label.setText(f"{force_pct:5.1f}%")
        self._clip_count_label.setText(f"Clips: {clip_count}")

        if clipped:
            self._set_clip_badge("CLIPPING", "clipBadgeAlert")
        elif clip_count > 0:
            self._set_clip_badge("CLIPPED", "clipBadgeWarn")
        else:
            self._set_clip_badge("OK", "clipBadgeOk")

        if connected:
            if redline > 0.0:
                self._rpm_label.setText(f"RPM: {rpm:,.0f} / {redline:,.0f}")
            else:
                self._rpm_label.setText(f"RPM: {rpm:,.0f}")
            speed_kmh = speed_ms * 3.6
            self._speed_label.setText(f"Speed: {speed_kmh:5.1f} km/h")
        else:
            self._rpm_label.setText("RPM: —")
            self._speed_label.setText("Speed: —")

        self._di_label.setText(f"DI: {raw_di:+6d} → {out_di:+6d}")

    def clear_telemetry(self) -> None:
        self._force_bar.set_force(0.0, False)
        self._force_bar.reset_peak()
        self._force_label.setText("  0.0%")
        self._clip_count_label.setText("Clips: 0")
        self._set_clip_badge("OK", "clipBadgeOk")
        self._rpm_label.setText("RPM: —")
        self._speed_label.setText("Speed: —")
        self._di_label.setText("DI: 0 → 0")

    def _on_reset_clicked(self) -> None:
        self._force_bar.reset_peak()
        self.resetClipRequested.emit()

    def _set_clip_badge(self, text: str, object_name: str) -> None:
        if self._clip_badge.objectName() != object_name:
            self._clip_badge.setObjectName(object_name)
            self._clip_badge.style().unpolish(self._clip_badge)
            self._clip_badge.style().polish(self._clip_badge)
        self._clip_badge.setText(text)
