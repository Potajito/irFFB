"""Main application window for irFFB PySide6 GUI."""

from __future__ import annotations

from typing import Any

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QButtonGroup,
    QCheckBox,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QMainWindow,
    QPushButton,
    QRadioButton,
    QVBoxLayout,
    QWidget,
)

from ipc_client import IpcClient
from ui.meters import LiveTelemetryPanel
from ui.sliders import SliderSpec, TuningSlider
from ui.system_setup import SystemSetupDialog

DARK_STYLESHEET = """
QMainWindow, QWidget#centralWidget {
    background-color: #12151a;
    color: #e2e8f0;
    font-family: "Inter", "Noto Sans", "DejaVu Sans", sans-serif;
    font-size: 13px;
}

QFrame#card {
    background-color: #1a1f27;
    border: 1px solid #28303d;
    border-radius: 10px;
}

QFrame#carBanner {
    background-color: #16202c;
    border: 1px solid #25384d;
    border-radius: 10px;
}

QLabel#appTitle {
    font-size: 18px;
    font-weight: 700;
    color: #f8fafc;
}

QLabel#sectionTitle {
    font-size: 13px;
    font-weight: 700;
    color: #94a3b8;
    text-transform: uppercase;
    letter-spacing: 0.6px;
}

QLabel#carTitle {
    font-size: 16px;
    font-weight: 700;
    color: #f8fafc;
}

QLabel#mutedLabel, QLabel#monoMuted {
    color: #94a3b8;
    font-size: 12px;
}

QLabel#monoMuted, QLabel#monoValue {
    font-family: "JetBrains Mono", "DejaVu Sans Mono", monospace;
}

QLabel#monoValue {
    font-size: 14px;
    font-weight: 700;
    color: #f8fafc;
}

QLabel#sliderLabel {
    color: #e2e8f0;
    font-weight: 600;
}

QLabel#pillOk, QLabel#pillWarn, QLabel#pillOff,
QLabel#clipBadgeOk, QLabel#clipBadgeWarn, QLabel#clipBadgeAlert {
    padding: 3px 10px;
    border-radius: 10px;
    font-size: 11px;
    font-weight: 700;
}

QLabel#pillOk, QLabel#clipBadgeOk {
    background-color: #143325;
    color: #4ade80;
    border: 1px solid #1f5139;
}

QLabel#pillWarn, QLabel#clipBadgeWarn {
    background-color: #3b2a12;
    color: #fbbf24;
    border: 1px solid #5e4219;
}

QLabel#pillOff {
    background-color: #232933;
    color: #94a3b8;
    border: 1px solid #333c4a;
}

QLabel#clipBadgeAlert {
    background-color: #451519;
    color: #f87171;
    border: 1px solid #7f1d1d;
}

QDoubleSpinBox#sliderSpin {
    background-color: #0f1318;
    color: #f8fafc;
    border: 1px solid #2c3543;
    border-radius: 6px;
    padding: 3px 6px;
    font-family: "JetBrains Mono", "DejaVu Sans Mono", monospace;
}

QDoubleSpinBox#sliderSpin:focus {
    border-color: #38bdf8;
}

QSlider#tuningSlider::groove:horizontal {
    height: 6px;
    background: #0f1318;
    border: 1px solid #28303d;
    border-radius: 3px;
}

QSlider#tuningSlider::sub-page:horizontal {
    background: #38bdf8;
    border-radius: 3px;
}

QSlider#tuningSlider::handle:horizontal {
    background: #f8fafc;
    border: 2px solid #38bdf8;
    width: 14px;
    height: 14px;
    margin: -5px 0;
    border-radius: 8px;
}

QSlider#tuningSlider::handle:horizontal:disabled {
    background: #475569;
    border-color: #334155;
}

QPushButton#secondaryButton {
    background-color: #242b36;
    color: #e2e8f0;
    border: 1px solid #343e4d;
    border-radius: 6px;
    padding: 4px 12px;
    font-weight: 600;
}

QPushButton#secondaryButton:hover {
    background-color: #2d3644;
    border-color: #38bdf8;
}

QPushButton#secondaryButton:disabled {
    color: #64748b;
    border-color: #242b36;
}

QRadioButton, QCheckBox {
    spacing: 8px;
    color: #e2e8f0;
}
"""

FORCE_SLIDER_SPECS: tuple[SliderSpec, ...] = (
    SliderSpec(
        key="max_force",
        label="Max Force",
        minimum=5,
        maximum=300,
        default=45,
        step=1,
        decimals=0,
        suffix=" Nm",
        description="Maximum torque scale in Nm (lower = stronger FFB).",
    ),
    SliderSpec(
        key="min_force",
        label="Min Force",
        minimum=0,
        maximum=20,
        default=0,
        step=1,
        decimals=0,
        suffix=" %",
        description="Minimum force deadzone boost (0–20).",
    ),
    SliderSpec(
        key="damping",
        label="Damping Factor",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        suffix=" %",
        description="Dynamic wheel angular velocity damping.",
    ),
    SliderSpec(
        key="bumps",
        label="Bumps Factor",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        suffix=" %",
        description="Suspension shock deflection texture multiplier.",
    ),
)

CHASSIS_SLIDER_SPECS: tuple[SliderSpec, ...] = (
    SliderSpec(
        key="sop",
        label="SOP Factor",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        suffix=" %",
        description="Seat-of-Pants oversteer yaw/lateral acceleration cue.",
    ),
    SliderSpec(
        key="sop_offset",
        label="SOP Offset",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        description="Slip angle threshold before SOP engages.",
    ),
    SliderSpec(
        key="understeer",
        label="Understeer Factor",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        suffix=" %",
        description="Front tire grip loss torque attenuation.",
    ),
    SliderSpec(
        key="understeer_offset",
        label="Understeer Offset",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        description="Slip angle threshold before understeer attenuation engages.",
    ),
)


class MainWindow(QMainWindow):
    """Primary control surface for the irffbd Linux FFB daemon."""

    def __init__(self, ipc_client: IpcClient, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._ipc = ipc_client
        self._applying_remote = False
        self._active_car = ""
        self._active_evdev_name = ""
        self._sliders: dict[str, TuningSlider] = {}

        self.setWindowTitle("irFFB — Native Linux Direct Filter")
        self.setMinimumWidth(740)
        self.setStyleSheet(DARK_STYLESHEET)

        central = QWidget(self)
        central.setObjectName("centralWidget")
        self.setCentralWidget(central)

        root = QVBoxLayout(central)
        root.setContentsMargins(16, 16, 16, 16)
        root.setSpacing(12)

        root.addLayout(self._build_header())
        root.addWidget(self._build_car_banner())
        root.addWidget(self._build_mode_card())
        root.addLayout(self._build_sliders_row())
        root.addWidget(self._build_telemetry_card())

        self._wire_signals()
        self._set_controls_enabled(False)

    def _build_header(self) -> QHBoxLayout:
        row = QHBoxLayout()
        row.setSpacing(10)

        title = QLabel("irFFB Linux", self)
        title.setObjectName("appTitle")

        self._daemon_pill = QLabel("Daemon: Disconnected", self)
        self._daemon_pill.setObjectName("pillWarn")

        self._uinput_pill = QLabel("Virtual Wheel: —", self)
        self._uinput_pill.setObjectName("pillOff")

        self._evdev_pill = QLabel("Physical Wheel: —", self)
        self._evdev_pill.setObjectName("pillOff")

        self._setup_btn = QPushButton("System Setup...", self)
        self._setup_btn.setObjectName("secondaryButton")
        self._setup_btn.clicked.connect(self._open_system_setup)

        row.addWidget(title)
        row.addStretch(1)
        row.addWidget(self._daemon_pill)
        row.addWidget(self._uinput_pill)
        row.addWidget(self._evdev_pill)
        row.addWidget(self._setup_btn)
        return row

    def _build_car_banner(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("carBanner")
        layout = QHBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(12)

        left = QVBoxLayout()
        left.setSpacing(2)

        caption = QLabel("ACTIVE CAR PROFILE", card)
        caption.setObjectName("sectionTitle")

        self._car_label = QLabel("Default Profile (no car loaded)", card)
        self._car_label.setObjectName("carTitle")

        left.addWidget(caption)
        left.addWidget(self._car_label)

        self._profile_hint = QLabel("Auto-switches per car", card)
        self._profile_hint.setObjectName("mutedLabel")

        self._track_pill = QLabel("Waiting for iRacing", card)
        self._track_pill.setObjectName("pillOff")

        layout.addLayout(left, 1)
        layout.addWidget(self._profile_hint)
        layout.addWidget(self._track_pill)
        return card

    def _build_mode_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        outer = QVBoxLayout(card)
        outer.setContentsMargins(14, 10, 14, 10)
        outer.setSpacing(8)

        mode_row = QHBoxLayout()
        mode_row.setSpacing(18)

        mode_label = QLabel("Filter Mode", card)
        mode_label.setObjectName("sectionTitle")

        self._mode_720 = QRadioButton("Direct Filter 720 Hz (12-tap FIR)", card)
        self._mode_360 = QRadioButton("Direct Filter 360 Hz (6-tap FIR)", card)
        self._mode_720.setChecked(True)

        self._mode_group = QButtonGroup(self)
        self._mode_group.addButton(self._mode_720, 720)
        self._mode_group.addButton(self._mode_360, 360)

        mode_row.addWidget(mode_label)
        mode_row.addWidget(self._mode_720)
        mode_row.addWidget(self._mode_360)
        mode_row.addStretch(1)

        opts_row = QHBoxLayout()
        opts_row.setSpacing(20)

        self._use_360_cb = QCheckBox("Use 360 Hz telemetry for bumps", card)
        self._use_360_cb.setChecked(True)

        self._reduce_parked_cb = QCheckBox("Reduce force when parked", card)
        self._reduce_parked_cb.setChecked(True)

        opts_row.addWidget(self._use_360_cb)
        opts_row.addWidget(self._reduce_parked_cb)
        opts_row.addStretch(1)

        outer.addLayout(mode_row)
        outer.addLayout(opts_row)
        return card

    def _build_sliders_row(self) -> QHBoxLayout:
        grid = QHBoxLayout()
        grid.setSpacing(12)

        left_card = self._create_slider_card("Force & Road Surface", FORCE_SLIDER_SPECS)
        right_card = self._create_slider_card("Seat-of-Pants & Understeer", CHASSIS_SLIDER_SPECS)

        grid.addWidget(left_card, 1)
        grid.addWidget(right_card, 1)
        return grid

    def _create_slider_card(self, title_text: str, specs: tuple[SliderSpec, ...]) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(8)

        title = QLabel(title_text, card)
        title.setObjectName("sectionTitle")
        layout.addWidget(title)

        inner = QGridLayout()
        inner.setContentsMargins(0, 2, 0, 0)
        inner.setVerticalSpacing(8)
        for row_idx, spec in enumerate(specs):
            slider = TuningSlider(spec, card)
            slider.settingChanged.connect(self._on_slider_setting_changed)
            self._sliders[spec.key] = slider
            inner.addWidget(slider, row_idx, 0)

        layout.addLayout(inner)
        layout.addStretch(1)
        return card

    def _build_telemetry_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)

        self._telemetry_panel = LiveTelemetryPanel(card)
        layout.addWidget(self._telemetry_panel)
        return card

    def _wire_signals(self) -> None:
        self._ipc.connectedChanged.connect(self._on_connected_changed)
        self._ipc.statusReceived.connect(self._on_status_received)
        self._ipc.settingsReceived.connect(self._on_settings_received)
        self._ipc.telemetryReceived.connect(self._on_telemetry_received)

        self._mode_group.idToggled.connect(self._on_mode_toggled)
        self._use_360_cb.toggled.connect(self._on_use_360_toggled)
        self._reduce_parked_cb.toggled.connect(self._on_reduce_parked_toggled)
        self._telemetry_panel.resetClipRequested.connect(self._ipc.reset_clip)

    def _set_controls_enabled(self, enabled: bool) -> None:
        for slider in self._sliders.values():
            slider.setEnabled(enabled)
        self._mode_720.setEnabled(enabled)
        self._mode_360.setEnabled(enabled)
        self._use_360_cb.setEnabled(enabled)
        self._reduce_parked_cb.setEnabled(enabled)
        self._telemetry_panel.setEnabled(enabled)

    @staticmethod
    def _set_pill(label: QLabel, text: str, object_name: str) -> None:
        if label.objectName() != object_name:
            label.setObjectName(object_name)
            label.style().unpolish(label)
            label.style().polish(label)
        label.setText(text)

    def _on_connected_changed(self, connected: bool) -> None:
        self._set_controls_enabled(connected)
        if connected:
            self._set_pill(self._daemon_pill, "Daemon: Connected", "pillOk")
        else:
            self._set_pill(self._daemon_pill, "Daemon: Disconnected", "pillWarn")
            self._set_pill(self._uinput_pill, "Virtual Wheel: —", "pillOff")
            self._set_pill(self._evdev_pill, "Physical Wheel: —", "pillOff")
            self._set_pill(self._track_pill, "Waiting for Daemon", "pillOff")
            self._telemetry_panel.clear_telemetry()

    def _on_status_received(self, status: dict[str, Any]) -> None:
        uinput_ready = bool(status.get("uinput_ready", False))
        uinput_path = str(status.get("uinput_path", ""))
        if uinput_ready:
            short = uinput_path.rsplit("/", 1)[-1] if uinput_path else "ready"
            self._set_pill(self._uinput_pill, f"Virtual: {short}", "pillOk")
        else:
            self._set_pill(self._uinput_pill, "Virtual: Offline", "pillWarn")

        evdev_ready = bool(status.get("evdev_ready", False))
        evdev_name = str(status.get("evdev_name", ""))
        evdev_path = str(status.get("evdev_path", ""))
        self._active_evdev_name = evdev_name
        if evdev_ready:
            label = evdev_name or evdev_path or "Ready"
            self._set_pill(self._evdev_pill, f"Wheel: {label}", "pillOk")
        else:
            self._set_pill(self._evdev_pill, "Wheel: Virtual-Only", "pillOff")

    def _on_settings_received(self, settings: dict[str, Any]) -> None:
        self._applying_remote = True
        try:
            car = str(settings.get("car", "")).strip()
            self._update_car_banner(car)

            mode = int(settings.get("mode", 720))
            if mode == 360:
                self._mode_360.setChecked(True)
            else:
                self._mode_720.setChecked(True)

            self._use_360_cb.setChecked(bool(settings.get("use_360", True)))
            self._reduce_parked_cb.setChecked(bool(settings.get("reduce_when_parked", True)))

            for key, slider in self._sliders.items():
                if key in settings:
                    slider.set_value(settings[key])
        finally:
            self._applying_remote = False

    def _on_telemetry_received(self, telemetry: dict[str, Any]) -> None:
        self._telemetry_panel.update_telemetry(telemetry)

        connected = bool(telemetry.get("connected", False))
        on_track = bool(telemetry.get("on_track", False))
        car = str(telemetry.get("car", "")).strip()
        if car:
            self._update_car_banner(car)

        if not connected:
            self._set_pill(self._track_pill, "Waiting for iRacing", "pillOff")
        elif on_track:
            self._set_pill(self._track_pill, "On Track", "pillOk")
        else:
            self._set_pill(self._track_pill, "In Pits / Menu", "pillWarn")

    def _update_car_banner(self, car: str) -> None:
        if car:
            self._car_label.setText(car)
            if car != self._active_car:
                self._active_car = car
                self._profile_hint.setText("Car profile active (auto-saved)")
        else:
            self._car_label.setText("Default Profile (no car loaded)")
            if self._active_car:
                self._active_car = ""
                self._profile_hint.setText("Auto-switches per car")

    def _on_slider_setting_changed(self, key: str, value: object) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({key: value})

    def _on_mode_toggled(self, mode_id: int, checked: bool) -> None:
        if self._applying_remote or not checked:
            return
        self._ipc.send_settings({"mode": 360 if mode_id == 360 else 720})

    def _on_use_360_toggled(self, checked: bool) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({"use_360": bool(checked)})

    def _open_system_setup(self) -> None:
        dlg = SystemSetupDialog(
            active_physical_wheel=self._active_evdev_name,
            parent=self,
        )
        dlg.exec()

    def _on_reduce_parked_toggled(self, checked: bool) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({"reduce_when_parked": bool(checked)})
