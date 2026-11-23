"""Predictor Tuning tab and visual latency reduction indicator for irFFB."""

from __future__ import annotations

from typing import Any, Callable

from PySide6.QtCore import QRectF, Qt, Signal
from PySide6.QtGui import QColor, QLinearGradient, QPainter, QPaintEvent, QPen
from PySide6.QtWidgets import (
    QCheckBox,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from ui.sliders import SliderSpec, TuningSlider

PREDICTOR_SLIDER_SPECS: tuple[SliderSpec, ...] = (
    # 360 Hz NLMS Telemetry Predictor
    SliderSpec(
        key="prediction_horizon",
        label="360 Hz Lookahead Horizon",
        minimum=0,
        maximum=12,
        default=6,
        step=1,
        decimals=0,
        suffix=" ticks",
        description="Horizon extrapolation depth in 360 Hz sub-ticks (1 tick ≈ 2.78 ms). K6 ≈ 16.7 ms lead.",
    ),
    SliderSpec(
        key="prediction_strength",
        label="360 Hz Predictor Strength",
        minimum=0,
        maximum=300,
        default=150,
        step=5,
        decimals=0,
        suffix=" %",
        description="Amplification multiplier applied to predicted torque delta relative to current frame.",
    ),
    SliderSpec(
        key="prediction_limit",
        label="360 Hz Torque Delta Cap",
        minimum=0.5,
        maximum=30.0,
        default=5.0,
        step=0.5,
        decimals=1,
        suffix=" Nm",
        description="Maximum absolute corrective torque deviation permitted from the raw physics value.",
    ),
    # 60 Hz DirectInput Predictor
    SliderSpec(
        key="prediction_60hz_horizon",
        label="60 Hz Lookahead Horizon",
        minimum=1,
        maximum=4,
        default=2,
        step=1,
        decimals=0,
        suffix=" frames",
        description="Extrapolation depth in 60 Hz DirectInput frames (1 frame ≈ 16.67 ms). 2 frames ≈ 33.3 ms.",
    ),
    SliderSpec(
        key="prediction_60hz_strength",
        label="60 Hz Predictor Strength",
        minimum=0,
        maximum=300,
        default=100,
        step=5,
        decimals=0,
        suffix=" %",
        description="Correction gain for 60 Hz DirectInput prediction in Direct Filter mode.",
    ),
    SliderSpec(
        key="prediction_60hz_limit",
        label="60 Hz Torque Delta Cap",
        minimum=0.5,
        maximum=30.0,
        default=5.0,
        step=0.5,
        decimals=1,
        suffix=" Nm",
        description="Maximum corrective torque deviation cap for 60 Hz predictor.",
    ),
)


class LatencyLeadGauge(QWidget):
    """Custom visual gauge displaying estimated lead time and latency compensation."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._lead_ms = 0.0
        self._target_ms = 16.7
        self.setMinimumHeight(32)
        self.setMaximumHeight(36)

    def set_lead_ms(self, lead_ms: float) -> None:
        self._lead_ms = max(0.0, float(lead_ms))
        self.update()

    def paintEvent(self, _event: QPaintEvent) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)

        rect = QRectF(self.rect()).adjusted(1.0, 1.0, -1.0, -1.0)
        radius = 6.0

        # Background track
        painter.setPen(QPen(QColor("#242c38"), 1.0))
        painter.setBrush(QColor("#0d1117"))
        painter.drawRoundedRect(rect, radius, radius)

        # 0 to 50 ms range
        max_ms = 50.0
        ratio = min(1.0, self._lead_ms / max_ms)

        if ratio > 0.005:
            bar_w = max(6.0, rect.width() * ratio)
            bar_rect = QRectF(rect.left(), rect.top(), bar_w, rect.height())

            grad = QLinearGradient(rect.left(), 0.0, rect.right(), 0.0)
            grad.setColorAt(0.0, QColor("#0284c7"))   # Cyan lead start
            grad.setColorAt(0.33, QColor("#10b981"))  # Optimal ~16.7 ms green
            grad.setColorAt(0.66, QColor("#f59e0b"))  # Amber
            grad.setColorAt(1.0, QColor("#ef4444"))   # High lead

            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(grad)
            painter.drawRoundedRect(bar_rect, radius, radius)

        # Baseline latency target zone marker (14 ms - 20 ms typical telemetry delay)
        x_target_start = rect.left() + rect.width() * (13.5 / max_ms)
        x_target_end = rect.left() + rect.width() * (20.0 / max_ms)
        painter.setPen(QPen(QColor("#38bdf8"), 1.0, Qt.PenStyle.DashLine))
        painter.drawLine(int(x_target_start), int(rect.top() + 2), int(x_target_start), int(rect.bottom() - 2))
        painter.drawLine(int(x_target_end), int(rect.top() + 2), int(x_target_end), int(rect.bottom() - 2))

        # Needle indicator at current lead
        needle_x = rect.left() + rect.width() * ratio
        painter.setPen(QPen(QColor("#ffffff"), 2.0))
        painter.drawLine(int(needle_x), int(rect.top() + 2), int(needle_x), int(rect.bottom() - 2))


class PredictorTab(QWidget):
    """Tab presenting predictor bank parameters and latency lead visualization."""

    settingChanged = Signal(str, object)

    def __init__(
        self,
        register_slider: Callable[[str, TuningSlider], None] | None = None,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._sliders: dict[str, TuningSlider] = {}
        self._checkboxes: dict[str, QCheckBox] = {}
        self._register_cb = register_slider
        self._syncing = False
        self._is_predictive_mode = False

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        scroll.setStyleSheet("QScrollArea { background: transparent; border: none; }")

        container = QWidget()
        container.setObjectName("tabContainer")
        container.setStyleSheet("QWidget#tabContainer { background: transparent; }")
        root = QVBoxLayout(container)
        root.setContentsMargins(4, 4, 10, 4)
        root.setSpacing(12)

        root.addWidget(self._build_lead_visual_card())
        root.addWidget(self._build_360hz_predictor_card())
        root.addWidget(self._build_60hz_predictor_card())
        root.addWidget(self._build_theory_card())
        root.addStretch(1)

        scroll.setWidget(container)
        main_layout = QVBoxLayout(self)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.addWidget(scroll)

    def _build_lead_visual_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(8)

        top_row = QHBoxLayout()
        title = QLabel("Telemetry Latency Lead Compensation", card)
        title.setObjectName("sectionTitle")

        self._lead_value_lbl = QLabel("+16.7 ms Lead", card)
        self._lead_value_lbl.setObjectName("monoValue")

        self._lead_badge = QLabel("OPTIMAL (Zero-Delay Physics)", card)
        self._lead_badge.setObjectName("pillOk")
        self._lead_badge.setToolTip("Shows current telemetry latency lead compensation relative to raw zero-delay physics.")

        top_row.addWidget(title)
        top_row.addStretch(1)
        top_row.addWidget(self._lead_value_lbl)
        top_row.addWidget(self._lead_badge)
        layout.addLayout(top_row)

        self._gauge = LatencyLeadGauge(card)
        self._gauge.setToolTip("Visual gauge displaying telemetry lead time (ideal target: ~16.7 ms to eliminate telemetry delay).")
        layout.addWidget(self._gauge)

        scale_row = QHBoxLayout()
        scale_row.addWidget(QLabel("0 ms (Raw)", card))
        scale_row.addStretch(1)
        scale_row.addWidget(QLabel("Target: ~16.7 ms (Cancels Telemetry Delay)", card))
        scale_row.addStretch(1)
        scale_row.addWidget(QLabel("50 ms", card))
        for i in range(scale_row.count()):
            w = scale_row.itemAt(i).widget()
            if isinstance(w, QLabel):
                w.setObjectName("mutedLabel")
        layout.addLayout(scale_row)

        return card

    def _build_360hz_predictor_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("360 Hz NLMS Telemetry Predictor (Mode 2)", card)
        title.setObjectName("sectionTitle")

        self._pred_360_cb = QCheckBox("Enable 360 Hz Prediction", card)
        self._pred_360_cb.setChecked(False)
        self._pred_360_cb.setToolTip(
            "Enable 360 Hz NLMS Predictor: Extrapolates 360 Hz telemetry torque ahead in time (typically ~16.7 ms) to eliminate telemetry buffer delay in Marvin mode."
        )
        self._pred_360_cb.toggled.connect(lambda c: self._on_checkbox_toggled("prediction_enabled", c))
        self._checkboxes["prediction_enabled"] = self._pred_360_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._pred_360_cb)
        layout.addLayout(header)

        desc = QLabel(
            "Uses a 24-tap torque ring buffer and 4 auxiliary kinematic channels "
            "(wheel position, wheel velocity, lateral velocity, pitch acceleration) with depth-specific weights "
            "anchored to sample 5 to project FFB forward in time (< 1 µs SIMD execution).",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("prediction_horizon", card, grid, 0)
        self._add_slider("prediction_strength", card, grid, 1)
        self._add_slider("prediction_limit", card, grid, 2)
        layout.addLayout(grid)
        return card

    def _build_60hz_predictor_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("60 Hz DirectInput Sibling Predictor (Mode 1)", card)
        title.setObjectName("sectionTitle")

        self._pred_60_cb = QCheckBox("Enable 60 Hz Prediction", card)
        self._pred_60_cb.setChecked(False)
        self._pred_60_cb.setToolTip(
            "Enable 60 Hz DirectInput Predictor: Projects 60 Hz DirectInput rack forces forward by 1–4 frames using vehicle kinematics to reduce input delay in Direct Filter mode."
        )
        self._pred_60_cb.toggled.connect(lambda c: self._on_checkbox_toggled("prediction_60hz", c))
        self._checkboxes["prediction_60hz"] = self._pred_60_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._pred_60_cb)
        layout.addLayout(header)

        desc = QLabel(
            "Projects 60 Hz DirectInput rack force from Proton forward by 1–4 frames "
            "using auxiliary telemetry kinematics. Reduces delay in Direct Filter mode.",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("prediction_60hz_horizon", card, grid, 0)
        self._add_slider("prediction_60hz_strength", card, grid, 1)
        self._add_slider("prediction_60hz_limit", card, grid, 2)
        layout.addLayout(grid)
        return card

    def _build_theory_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(6)

        title = QLabel("How NLMS Horizon Prediction Works", card)
        title.setObjectName("sectionTitle")
        layout.addWidget(title)

        body = QLabel(
            "iRacing updates internal vehicle dynamics at 360 Hz, but telemetry packets arrive bundled "
            "in 60 Hz frames (6 sub-samples per frame). By the time DirectInput delivers a torque value, "
            "it is already 16.7 ms old. Marvin's AIRA Normalized Least Mean Squares (NLMS) filter learns "
            "the relationship between steering input, chassis kinematics, and rack torque online, predicting "
            "future samples with zero phase lag and re-expanding peak attack transients.",
            card,
        )
        body.setObjectName("mutedLabel")
        body.setWordWrap(True)
        layout.addWidget(body)
        return card

    def _add_slider(self, key: str, parent_card: QFrame, grid: QGridLayout, row: int) -> None:
        spec = next((s for s in PREDICTOR_SLIDER_SPECS if s.key == key), None)
        if not spec:
            return
        slider = TuningSlider(spec, parent_card)
        slider.settingChanged.connect(self._on_slider_changed)
        self._sliders[key] = slider
        grid.addWidget(slider, row, 0)
        if self._register_cb:
            self._register_cb(key, slider)

    def _on_slider_changed(self, key: str, value: object) -> None:
        if self._syncing:
            return
        out_val = value
        if key in ("prediction_strength", "prediction_60hz_strength") and isinstance(value, (int, float)):
            out_val = float(value) / 100.0
        self.settingChanged.emit(key, out_val)
        self._update_estimated_lead()

    def _on_checkbox_toggled(self, key: str, checked: bool) -> None:
        if self._syncing:
            return
        self.settingChanged.emit(key, bool(checked))
        self._update_estimated_lead()

    def _update_estimated_lead(self) -> None:
        horizon_360 = self._sliders["prediction_horizon"].value() if "prediction_horizon" in self._sliders else 6
        horizon_60 = self._sliders["prediction_60hz_horizon"].value() if "prediction_60hz_horizon" in self._sliders else 2
        pred_360_on = self._pred_360_cb.isChecked()
        pred_60_on = self._pred_60_cb.isChecked()

        lead_ms = 0.0
        if self._is_predictive_mode or pred_360_on:
            lead_ms = float(horizon_360) * (1000.0 / 360.0)
        elif pred_60_on:
            lead_ms = float(horizon_60) * (1000.0 / 60.0)

        self._lead_value_lbl.setText(f"+{lead_ms:.1f} ms Lead")
        self._gauge.set_lead_ms(lead_ms)

        if lead_ms == 0.0:
            self._lead_badge.setObjectName("pillOff")
            self._lead_badge.setText("PASSTHROUGH (No Prediction)")
        elif 12.0 <= lead_ms <= 22.0:
            self._lead_badge.setObjectName("pillOk")
            self._lead_badge.setText("OPTIMAL (Zero-Delay Physics)")
        else:
            self._lead_badge.setObjectName("pillWarn")
            self._lead_badge.setText(f"CUSTOM LEAD ({lead_ms:.1f} ms)")
        self._lead_badge.style().unpolish(self._lead_badge)
        self._lead_badge.style().polish(self._lead_badge)

    def update_settings(self, settings: dict[str, Any]) -> None:
        self._syncing = True
        try:
            mode = int(settings.get("mode", 720))
            self._is_predictive_mode = (mode in (361, 721, 3600, 7200))

            for key, cb in self._checkboxes.items():
                if key in settings:
                    cb.setChecked(bool(settings[key]))

            for key, slider in self._sliders.items():
                if key in settings:
                    raw = float(settings[key])
                    if key in ("prediction_strength", "prediction_60hz_strength"):
                        slider.set_value(raw * 100.0)
                    else:
                        slider.set_value(raw)
        finally:
            self._syncing = False
        self._update_estimated_lead()

    def update_telemetry(self, telemetry: dict[str, Any]) -> None:
        lead_ms = float(telemetry.get("lead_ms", 0.0))
        if lead_ms > 0.0:
            self._gauge.set_lead_ms(lead_ms)
            self._lead_value_lbl.setText(f"+{lead_ms:.1f} ms Lead")
