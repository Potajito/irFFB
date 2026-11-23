"""Dynamics & Protection tuning tab for irFFB PySide6 GUI."""

from __future__ import annotations

from typing import Any, Callable

from PySide6.QtCore import Qt, Signal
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

DYNAMICS_SLIDER_SPECS: tuple[SliderSpec, ...] = (
    # Soft-Knee Compressor (MathZ.Compression)
    SliderSpec(
        key="soft_limiter_threshold",
        label="Soft Knee Threshold",
        minimum=50,
        maximum=100,
        default=85,
        step=1,
        decimals=0,
        suffix=" %",
        description="Soft Knee Threshold (% of max force): Torque level where continuous sine-eased compression begins easing forces instead of hard-clipping.",
    ),
    SliderSpec(
        key="soft_limiter_knee",
        label="Soft Knee Width",
        minimum=0,
        maximum=50,
        default=20,
        step=1,
        decimals=0,
        suffix=" %",
        description="Soft Knee Width (% of max force): Transition band width that smoothly eases into compression to eliminate harsh flat-topped clipping.",
    ),
    SliderSpec(
        key="soft_limiter_ratio",
        label="Compression Ratio",
        minimum=1.0,
        maximum=20.0,
        default=4.0,
        step=0.5,
        decimals=1,
        suffix=":1",
        description="Compression Ratio: Slope above the knee threshold (e.g. 4.0:1 means a 4 Nm input rise yields 1 Nm output increase).",
    ),
    # Crash & Curb Protection
    SliderSpec(
        key="crash_long_g",
        label="Crash Long G Trigger",
        minimum=2.0,
        maximum=25.0,
        default=8.0,
        step=0.5,
        decimals=1,
        suffix=" G",
        description="Crash Long G Trigger: Longitudinal deceleration threshold (in Gs). Frontal/rear collisions exceeding this trigger crash safety torque attenuation.",
    ),
    SliderSpec(
        key="crash_lat_g",
        label="Crash Lat G Trigger",
        minimum=2.0,
        maximum=25.0,
        default=6.0,
        step=0.5,
        decimals=1,
        suffix=" G",
        description="Crash Lat G Trigger: Lateral impact acceleration threshold (in Gs). Sideways barrier impacts exceeding this trigger crash safety torque attenuation.",
    ),
    SliderSpec(
        key="crash_reduction",
        label="Crash Attenuation",
        minimum=0,
        maximum=100,
        default=80,
        step=1,
        decimals=0,
        suffix=" %",
        description="Crash Attenuation (%): Percentage of FFB torque attenuated during a crash (e.g. 80% cuts force to 20% to protect driver wrists and motor).",
    ),
    SliderSpec(
        key="curb_shock_vel",
        label="Curb Velocity Trigger",
        minimum=0.1,
        maximum=5.0,
        default=0.5,
        step=0.1,
        decimals=2,
        suffix=" m/s",
        description="Curb Velocity Trigger: Suspension shock velocity threshold (m/s). Rapid vertical wheel impacts above this trigger curb safety attenuation.",
    ),
    SliderSpec(
        key="curb_reduction",
        label="Curb Attenuation",
        minimum=0,
        maximum=100,
        default=75,
        step=1,
        decimals=0,
        suffix=" %",
        description="Curb Attenuation (%): Percentage of FFB torque cut during violent curb strikes to soften harsh jolts.",
    ),
    # Adaptive Smoothing & Dynamic Damping
    SliderSpec(
        key="adaptive_smoother_amount",
        label="1€ Adaptive Smoothing",
        minimum=0,
        maximum=100,
        default=0,
        step=1,
        decimals=0,
        suffix=" %",
        description="1€ Adaptive Smoothing (%): Casiez filter that dynamically removes noise and grain during slow motion while opening to 180 Hz on quick inputs for zero lag.",
    ),
    SliderSpec(
        key="dynamic_damping_strength",
        label="4-Quadrant Damping",
        minimum=0,
        maximum=100,
        default=10,
        step=1,
        decimals=0,
        suffix=" %",
        description="Dynamic Damping (%): Situational 4-quadrant damping that suppresses hands-off oscillation and oversteer whip-back without adding resistance against driver input.",
    ),
    SliderSpec(
        key="dynamic_damping_max_torque",
        label="Max Damping Torque",
        minimum=0,
        maximum=100,
        default=50,
        step=1,
        decimals=0,
        suffix=" %",
        description="Max Damping Torque (% of max force): Maximum torque fraction dedicated to situational dynamic damping resistance.",
    ),
    # Transient Enhancement & Slew Limiting
    SliderSpec(
        key="transient_enhancer_gain",
        label="Transient Detail Gain",
        minimum=0.0,
        maximum=5.0,
        default=1.0,
        step=0.1,
        decimals=2,
        suffix="x",
        description="Transient Detail Gain (x): Multiplier that boosts initial high-frequency road textures and tire bite cues while damping resonance.",
    ),
    SliderSpec(
        key="slew_limiter_limit",
        label="Slew Rate Limit",
        minimum=10,
        maximum=1500,
        default=360,
        step=10,
        decimals=0,
        suffix=" Nm/s",
        description="Slew Rate Limit (Nm/s): Maximum allowable torque rate of change to prevent violent sudden spikes from shocking direct-drive motors and driver wrists.",
    ),
)


class DynamicsTab(QWidget):
    """Tab presenting soft-knee limiting, curb/crash safety, and dynamic damping."""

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

        root.addWidget(self._build_soft_limiter_card())
        root.addWidget(self._build_protection_card())
        root.addWidget(self._build_damping_card())
        root.addWidget(self._build_transient_card())
        root.addStretch(1)

        scroll.setWidget(container)
        main_layout = QVBoxLayout(self)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.addWidget(scroll)

    def _build_soft_limiter_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Soft-Knee Peak Limiting (MathZ.Compression)", card)
        title.setObjectName("sectionTitle")

        self._soft_limiter_cb = QCheckBox("Enable Soft Limiter", card)
        self._soft_limiter_cb.setChecked(True)
        self._soft_limiter_cb.setToolTip(
            "Enable continuous sine-eased soft-knee compression near maximum torque to prevent harsh clipping and preserve tire feel during heavy cornering."
        )
        self._soft_limiter_cb.toggled.connect(lambda c: self._on_checkbox_toggled("soft_limiter_enabled", c))
        self._checkboxes["soft_limiter_enabled"] = self._soft_limiter_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._soft_limiter_cb)
        layout.addLayout(header)

        desc = QLabel(
            "Replaces harsh DirectInput hard-clamping with a continuous C¹ sine-eased curve. "
            "Preserves road and tire scrub details when cornering loads approach maximum wheelbase torque.",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("soft_limiter_threshold", card, grid, 0)
        self._add_slider("soft_limiter_knee", card, grid, 1)
        self._add_slider("soft_limiter_ratio", card, grid, 2)
        layout.addLayout(grid)
        return card

    def _build_protection_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Curb & Crash Protection Safety Modules", card)
        title.setObjectName("sectionTitle")

        self._crash_cb = QCheckBox("Crash Safety", card)
        self._crash_cb.setChecked(True)
        self._crash_cb.setToolTip(
            "Crash Safety: Automatically cuts FFB torque when a high-G impact is detected (e.g. wall collision), protecting your hands, wrists, and wheelbase from violent shocks."
        )
        self._crash_cb.toggled.connect(lambda c: self._on_checkbox_toggled("crash_protection_enabled", c))
        self._checkboxes["crash_protection_enabled"] = self._crash_cb

        self._curb_cb = QCheckBox("Curb Safety", card)
        self._curb_cb.setChecked(True)
        self._curb_cb.setToolTip(
            "Curb Safety: Attenuates sharp torque spikes caused by high-speed suspension strikes when running over aggressive kerbs or sausage curbs."
        )
        self._curb_cb.toggled.connect(lambda c: self._on_checkbox_toggled("curb_protection_enabled", c))
        self._checkboxes["curb_protection_enabled"] = self._curb_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._crash_cb)
        header.addWidget(self._curb_cb)
        layout.addLayout(header)

        # Live protection status indicator row
        status_row = QHBoxLayout()
        status_row.setSpacing(12)

        status_lbl = QLabel("Active Safety State:", card)
        status_lbl.setObjectName("mutedLabel")

        self._crash_badge = QLabel("Crash: Safe", card)
        self._crash_badge.setObjectName("pillOk")
        self._crash_badge.setToolTip("Current status of crash impact protection attenuation.")

        self._curb_badge = QLabel("Curb: Safe", card)
        self._curb_badge.setObjectName("pillOk")
        self._curb_badge.setToolTip("Current status of curb strike protection attenuation.")

        self._attenuation_lbl = QLabel("Scale: 100%", card)
        self._attenuation_lbl.setObjectName("monoMuted")
        self._attenuation_lbl.setToolTip("Total force scaling multiplier applied by active protection modules (100% = full normal torque).")

        status_row.addWidget(status_lbl)
        status_row.addWidget(self._crash_badge)
        status_row.addWidget(self._curb_badge)
        status_row.addStretch(1)
        status_row.addWidget(self._attenuation_lbl)
        layout.addLayout(status_row)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("crash_long_g", card, grid, 0)
        self._add_slider("crash_lat_g", card, grid, 1)
        self._add_slider("crash_reduction", card, grid, 2)
        self._add_slider("curb_shock_vel", card, grid, 3)
        self._add_slider("curb_reduction", card, grid, 4)
        layout.addLayout(grid)
        return card

    def _build_damping_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Adaptive Smoothing & 4-Quadrant Damping", card)
        title.setObjectName("sectionTitle")

        self._smoother_cb = QCheckBox("1€ Smoother", card)
        self._smoother_cb.setChecked(False)
        self._smoother_cb.setToolTip(
            "1€ Adaptive Smoother: Dynamically filters high-frequency noise and notchiness during slow steering while preserving zero lag during fast inputs."
        )
        self._smoother_cb.toggled.connect(lambda c: self._on_checkbox_toggled("adaptive_smoother_enabled", c))
        self._checkboxes["adaptive_smoother_enabled"] = self._smoother_cb

        self._damping_cb = QCheckBox("Dynamic Damping", card)
        self._damping_cb.setChecked(False)
        self._damping_cb.setToolTip(
            "Dynamic Damping: Situational 4-quadrant damping that calms high-speed hands-off oscillations and violent snap-back without resisting driver steering input."
        )
        self._damping_cb.toggled.connect(lambda c: self._on_checkbox_toggled("dynamic_damping_enabled", c))
        self._checkboxes["dynamic_damping_enabled"] = self._damping_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._smoother_cb)
        header.addWidget(self._damping_cb)
        layout.addLayout(header)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("adaptive_smoother_amount", card, grid, 0)
        self._add_slider("dynamic_damping_strength", card, grid, 1)
        self._add_slider("dynamic_damping_max_torque", card, grid, 2)
        layout.addLayout(grid)
        return card

    def _build_transient_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Transient Detail & Slew Rate Limiting", card)
        title.setObjectName("sectionTitle")

        self._transient_cb = QCheckBox("Transient Enhancer", card)
        self._transient_cb.setChecked(False)
        self._transient_cb.setToolTip(
            "Transient Enhancer: Sharpens initial high-frequency road textures and tire bite cues while damping resonant ringing."
        )
        self._transient_cb.toggled.connect(lambda c: self._on_checkbox_toggled("transient_enhancer_enabled", c))
        self._checkboxes["transient_enhancer_enabled"] = self._transient_cb

        self._slew_cb = QCheckBox("Slew Limiter", card)
        self._slew_cb.setChecked(False)
        self._slew_cb.setToolTip(
            "Slew Limiter: Limits maximum rate of torque change (Nm/s) to prevent violent sudden torque jumps from shocking direct-drive motors and driver wrists."
        )
        self._slew_cb.toggled.connect(lambda c: self._on_checkbox_toggled("slew_limiter_enabled", c))
        self._checkboxes["slew_limiter_enabled"] = self._slew_cb

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._transient_cb)
        header.addWidget(self._slew_cb)
        layout.addLayout(header)

        grid = QGridLayout()
        grid.setVerticalSpacing(8)
        self._add_slider("transient_enhancer_gain", card, grid, 0)
        self._add_slider("slew_limiter_limit", card, grid, 1)
        layout.addLayout(grid)
        return card

    def _add_slider(self, key: str, parent_card: QFrame, grid: QGridLayout, row: int) -> None:
        spec = next((s for s in DYNAMICS_SLIDER_SPECS if s.key == key), None)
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
        # If fraction sliders are represented as percentages (0..100) vs decimals (0.0..1.0),
        # convert appropriately for daemon IPC
        out_val = value
        if key in ("soft_limiter_threshold", "soft_limiter_knee", "crash_reduction", "curb_reduction",
                   "adaptive_smoother_amount", "dynamic_damping_strength", "dynamic_damping_max_torque"):
            if isinstance(value, (int, float)):
                out_val = float(value) / 100.0
        self.settingChanged.emit(key, out_val)

    def _on_checkbox_toggled(self, key: str, checked: bool) -> None:
        if self._syncing:
            return
        self.settingChanged.emit(key, bool(checked))

    def update_settings(self, settings: dict[str, Any]) -> None:
        self._syncing = True
        try:
            for key, cb in self._checkboxes.items():
                if key in settings:
                    cb.setChecked(bool(settings[key]))

            for key, slider in self._sliders.items():
                if key in settings:
                    raw = float(settings[key])
                    # Convert fraction 0.0..1.0 to percentage 0..100 for display
                    if key in ("soft_limiter_threshold", "soft_limiter_knee", "crash_reduction", "curb_reduction",
                               "adaptive_smoother_amount", "dynamic_damping_strength", "dynamic_damping_max_torque"):
                        slider.set_value(raw * 100.0)
                    else:
                        slider.set_value(raw)
        finally:
            self._syncing = False

    def update_telemetry(self, telemetry: dict[str, Any]) -> None:
        crash_active = bool(telemetry.get("crash_active", False))
        curb_active = bool(telemetry.get("curb_active", False))
        scale = float(telemetry.get("protection_scale", 1.0))

        if crash_active:
            self._crash_badge.setObjectName("clipBadgeAlert")
            self._crash_badge.setText("CRASH ATTENUATION")
        else:
            self._crash_badge.setObjectName("pillOk")
            self._crash_badge.setText("Crash: Safe")
        self._crash_badge.style().unpolish(self._crash_badge)
        self._crash_badge.style().polish(self._crash_badge)

        if curb_active:
            self._curb_badge.setObjectName("clipBadgeWarn")
            self._curb_badge.setText("CURB ATTENUATION")
        else:
            self._curb_badge.setObjectName("pillOk")
            self._curb_badge.setText("Curb: Safe")
        self._curb_badge.style().unpolish(self._curb_badge)
        self._curb_badge.style().polish(self._curb_badge)

        self._attenuation_lbl.setText(f"Scale: {scale * 100.0:.0f}%")
