"""Main application window for irFFB PySide6 GUI."""

from __future__ import annotations

import os
from pathlib import Path
from typing import Any

from PySide6.QtCore import QEvent, QSettings, Qt, QTimer
from PySide6.QtGui import QAction, QCloseEvent, QColor, QIcon, QPainter, QPixmap
from PySide6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QCheckBox,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QMainWindow,
    QMenu,
    QPushButton,
    QRadioButton,
    QSystemTrayIcon,
    QTabWidget,
    QVBoxLayout,
    QWidget,
)

from ipc_client import IpcClient
from system_integration import SystemIntegrationManager, clean_device_name
from tabs.calibration_tab import CalibrationTab
from tabs.dynamics_tab import DynamicsTab
from tabs.predictor_tab import PredictorTab
from ui.meters import LiveTelemetryPanel
from ui.sliders import SliderSpec, TuningSlider
from ui.system_setup import SystemSetupDialog
from versioning import APP_VERSION

DARK_STYLESHEET = """
QMainWindow, QDialog, QWidget#centralWidget {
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

QFrame#winehubWarning {
    background-color: #2b1f14;
    border: 1px solid #78350f;
    border-radius: 10px;
}

QLabel#winehubWarnTitle {
    color: #fbbf24;
    font-weight: 700;
    font-size: 13px;
}

QLabel#winehubWarnBody {
    color: #fde68a;
    font-size: 12px;
}

QLabel#appTitle {
    font-size: 18px;
    font-weight: 700;
    color: #f8fafc;
}

QLabel#appVersion {
    font-size: 11px;
    font-weight: 500;
    color: #94a3b8;
    letter-spacing: 0.5px;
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

QSlider#tuningSlider {
    min-height: 24px;
    padding: 2px 0;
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
    width: 16px;
    height: 16px;
    margin: -5px 0;
    border-radius: 9px;
}

QSlider#tuningSlider::handle:horizontal:hover {
    background: #ffffff;
    border-color: #7dd3fc;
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
    padding: 4px 10px;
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

QMenu {
    background-color: #1a1f27;
    color: #e2e8f0;
    border: 1px solid #28303d;
    border-radius: 8px;
    padding: 4px;
}

QMenu::item {
    padding: 6px 20px 6px 24px;
    border-radius: 4px;
}

QMenu::item:selected {
    background-color: #242b36;
    color: #38bdf8;
}

QMenu::item:disabled {
    color: #64748b;
}

QMenu::separator {
    height: 1px;
    background-color: #28303d;
    margin: 4px 6px;
}

QTabWidget::pane {
    border: 1px solid #28303d;
    background-color: #151921;
    border-radius: 8px;
    padding: 4px;
}

QTabBar::tab {
    background-color: #1a1f27;
    color: #94a3b8;
    border: 1px solid #28303d;
    border-bottom: none;
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
    padding: 7px 16px;
    margin-right: 4px;
    font-weight: 600;
    font-size: 12px;
}

QTabBar::tab:selected {
    background-color: #242b36;
    color: #38bdf8;
    border-color: #38bdf8;
}

QTabBar::tab:hover:!selected {
    background-color: #202630;
    color: #e2e8f0;
}

QToolTip {
    background-color: #1a1f27;
    color: #e2e8f0;
    border: 1px solid #38bdf8;
    border-radius: 6px;
    padding: 6px 10px;
    font-size: 12px;
}

QScrollBar:vertical {
    border: none;
    background: #0f1318;
    width: 10px;
    margin: 0px;
    border-radius: 5px;
}

QScrollBar::handle:vertical {
    background: #28303d;
    min-height: 24px;
    border-radius: 5px;
}

QScrollBar::handle:vertical:hover {
    background: #38bdf8;
}

QScrollBar::handle:vertical:pressed {
    background: #0ea5e9;
}

QScrollBar::sub-line:vertical, QScrollBar::add-line:vertical {
    border: none;
    background: none;
    height: 0px;
}

QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
}

QScrollBar:horizontal {
    border: none;
    background: #0f1318;
    height: 10px;
    margin: 0px;
    border-radius: 5px;
}

QScrollBar::handle:horizontal {
    background: #28303d;
    min-width: 24px;
    border-radius: 5px;
}

QScrollBar::handle:horizontal:hover {
    background: #38bdf8;
}

QScrollBar::handle:horizontal:pressed {
    background: #0ea5e9;
}

QScrollBar::sub-line:horizontal, QScrollBar::add-line:horizontal {
    border: none;
    background: none;
    width: 0px;
}

QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
}
"""


def load_app_icon() -> QIcon:
    candidates = [
        Path(__file__).resolve().parent.parent / "irffb.svg",
        Path(__file__).resolve().parent / "irffb.svg",
        Path(__file__).resolve().parent.parent.parent / "packaging" / "appimage" / "irffb.svg",
    ]
    appdir = os.environ.get("APPDIR")
    if appdir:
        candidates.insert(
            0,
            Path(appdir) / "usr" / "share" / "icons" / "hicolor" / "scalable" / "apps" / "irffb.svg",
        )
        candidates.insert(1, Path(appdir) / "irffb.svg")

    for cand in candidates:
        if cand.is_file():
            icon = QIcon(str(cand))
            if not icon.isNull():
                return icon

    pix = QPixmap(32, 32)
    pix.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pix)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setBrush(QColor("#1a1f27"))
    painter.setPen(QColor("#38bdf8"))
    painter.drawEllipse(2, 2, 28, 28)
    painter.end()
    return QIcon(pix)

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
        description="Max Force (Nm): Sets force scaling headroom. Lower values produce heavier FFB; higher values produce lighter FFB with more dynamic range before clipping.",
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
        description="Min Force (%): Boosts small forces near wheel center to overcome motor/belt friction and eliminate center deadzone (recommended 1–5% for belt wheels, 0% for Direct Drive).",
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
        description="Damping (%): Wheel angular velocity damping to stabilize hands-off steering oscillation on straights (recommended 0–5% for belt wheels, 5–15% for Direct Drive).",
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
        description="Bumps (%): Amplifies suspension shock deflection telemetry into tactile road surface textures, kerbs, and bumps.",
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
        description="Seat-of-Pants (SOP) (%): Adds counter-steering torque when rear tires break traction into an oversteer slide.",
    ),
    SliderSpec(
        key="sop_offset",
        label="SOP Offset",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        description="SOP Offset (%): Minimum rear tire slip angle threshold before Seat-of-Pants oversteer forces begin intervening.",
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
        description="Understeer (%): Lightens steering wheel resistance when front tires exceed optimal grip slip angle, giving intuitive tactile front-end grip falloff.",
    ),
    SliderSpec(
        key="understeer_offset",
        label="Understeer Offset",
        minimum=0.0,
        maximum=100.0,
        default=0.0,
        step=1.0,
        decimals=1,
        description="Understeer Offset (%): Front tire slip angle threshold before understeer grip falloff begins.",
    ),
)


class MainWindow(QMainWindow):
    """Primary control surface for the irffbd Linux FFB daemon."""

    def __init__(
        self,
        ipc_client: IpcClient,
        system_integration_manager: SystemIntegrationManager | None = None,
        settings: QSettings | None = None,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._ipc = ipc_client
        self._mgr = system_integration_manager or SystemIntegrationManager()
        self._settings = settings or QSettings("irFFB-Linux", "irFFB")
        self._applying_remote = False
        self._active_car = ""
        self._active_evdev_name = ""
        self._sliders: dict[str, TuningSlider] = {}
        self._warning_dismissed = False

        self.setWindowTitle("irFFB — Native Linux Direct Filter")
        self.resize(780, 840)
        self.setMinimumWidth(700)
        self.setStyleSheet(DARK_STYLESHEET)

        central = QWidget(self)
        central.setObjectName("centralWidget")
        self.setCentralWidget(central)

        root = QVBoxLayout(central)
        root.setContentsMargins(16, 16, 16, 16)
        root.setSpacing(10)

        root.addLayout(self._build_header())
        root.addWidget(self._build_car_banner())
        self._winehub_warning_card = self._build_winehub_warning_card()
        root.addWidget(self._winehub_warning_card)

        # Tab views
        self._tabs = QTabWidget(self)

        # Tab 0: FFB & Chassis
        ffb_tab = QWidget()
        ffb_layout = QVBoxLayout(ffb_tab)
        ffb_layout.setContentsMargins(4, 4, 4, 4)
        ffb_layout.setSpacing(10)
        ffb_layout.addWidget(self._build_mode_card())
        ffb_layout.addLayout(self._build_sliders_row())
        ffb_layout.addStretch(1)

        def register_tab_slider(key: str, slider: TuningSlider) -> None:
            self._sliders[key] = slider

        # Tab 1: Dynamics & Protection
        self._dynamics_tab = DynamicsTab(register_slider=register_tab_slider, parent=self)
        self._dynamics_tab.settingChanged.connect(self._on_tab_setting_changed)

        # Tab 2: Predictor Tuning
        self._predictor_tab = PredictorTab(register_slider=register_tab_slider, parent=self)
        self._predictor_tab.settingChanged.connect(self._on_tab_setting_changed)

        # Tab 3: Vehicle Calibration
        self._calibration_tab = CalibrationTab(ipc_client=self._ipc, parent=self)
        self._calibration_tab.settingChanged.connect(self._on_tab_setting_changed)

        self._tabs.addTab(ffb_tab, "FFB && Chassis")
        self._tabs.addTab(self._dynamics_tab, "Dynamics && Protection")
        self._tabs.addTab(self._predictor_tab, "Predictor Tuning")
        self._tabs.addTab(self._calibration_tab, "Vehicle Calibration")

        root.addWidget(self._tabs, 1)
        root.addWidget(self._build_telemetry_card())

        self._wire_signals()
        self._set_controls_enabled(False)

        saved_min_to_tray = self._settings.value("minimize_to_tray", True, type=bool)
        saved_start_in_tray = self._settings.value("start_in_tray", False, type=bool)

        self._min_to_tray_cb.setChecked(saved_min_to_tray)
        self._start_in_tray_cb.setChecked(saved_start_in_tray)

        self._min_to_tray_cb.toggled.connect(self._on_min_to_tray_toggled)
        self._start_in_tray_cb.toggled.connect(self._on_start_in_tray_toggled)

        self._force_quit = False
        app_icon = load_app_icon()
        if not app_icon.isNull():
            self.setWindowIcon(app_icon)
        self._init_tray_icon()

        self._winehub_timer = QTimer(self)
        self._winehub_timer.setInterval(3000)
        self._winehub_timer.timeout.connect(self.check_winehub_status)
        self._winehub_timer.start()
        self.check_winehub_status()

    def _build_header(self) -> QVBoxLayout:
        header = QVBoxLayout()
        header.setSpacing(8)

        top_row = QHBoxLayout()
        top_row.setSpacing(10)

        title_box = QVBoxLayout()
        title_box.setSpacing(1)

        title = QLabel("irFFB Linux", self)
        title.setObjectName("appTitle")

        self._version_lbl = QLabel(f"v{APP_VERSION}", self)
        self._version_lbl.setObjectName("appVersion")
        self._version_lbl.setToolTip(f"irFFB Linux Version {APP_VERSION}")

        title_box.addWidget(title)
        title_box.addWidget(self._version_lbl)

        self._setup_btn = QPushButton("System Setup...", self)
        self._setup_btn.setObjectName("secondaryButton")
        self._setup_btn.setToolTip("Open Linux System Setup to manage udev permissions, daemon service, and Proton wheel hiding.")
        self._setup_btn.clicked.connect(self._open_system_setup)

        top_row.addLayout(title_box)
        top_row.addStretch(1)
        top_row.addWidget(self._setup_btn, 0, Qt.AlignmentFlag.AlignVCenter)

        pills_row = QHBoxLayout()
        pills_row.setSpacing(8)

        self._daemon_pill = QLabel("Daemon: Disconnected", self)
        self._daemon_pill.setObjectName("pillWarn")
        self._daemon_pill.setToolTip("Status of the irffbd background real-time C++ daemon (/tmp/irffb.sock).")

        self._winehub_pill = QLabel("Telemetry: Checking...", self)
        self._winehub_pill.setObjectName("pillOff")
        self._winehub_pill.setToolTip("Status of the Wine/Proton telemetry shared memory bridge (/dev/shm/irsdk_mirror).")

        self._uinput_pill = QLabel("Virtual Wheel: —", self)
        self._uinput_pill.setObjectName("pillOff")
        self._uinput_pill.setToolTip("Virtual FFB steering wheel device (/dev/uinput) exposed to Proton/Wine.")

        self._evdev_pill = QLabel("Physical Wheel: —", self)
        self._evdev_pill.setObjectName("pillOff")
        self._evdev_pill.setToolTip("Physical FFB wheelbase detected via Linux evdev.")

        pills_row.addWidget(self._daemon_pill)
        pills_row.addWidget(self._winehub_pill)
        pills_row.addStretch(1)
        pills_row.addWidget(self._uinput_pill)
        pills_row.addWidget(self._evdev_pill)

        header.addLayout(top_row)
        header.addLayout(pills_row)
        return header

    def _build_winehub_warning_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("winehubWarning")
        layout = QHBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(12)

        left = QVBoxLayout()
        left.setSpacing(3)

        title = QLabel("⚠️ Telemetry Bridge (winehub) Not Running", card)
        title.setObjectName("winehubWarnTitle")

        desc = QLabel(
            "Seat-of-Pants oversteer cues, bump textures (use360), and understeer grip falloff "
            "require winehub to mirror iRacing telemetry into /dev/shm. "
            "720 Hz direct rack force upsampling continues as normal.",
            card,
        )
        desc.setObjectName("winehubWarnBody")
        desc.setWordWrap(True)

        left.addWidget(title)
        left.addWidget(desc)
        layout.addLayout(left, 1)

        btns = QHBoxLayout()
        btns.setSpacing(8)

        setup_btn = QPushButton("Configure Telemetry...", card)
        setup_btn.setObjectName("secondaryButton")
        setup_btn.setToolTip("Open System Setup to configure or install the winehub telemetry bridge service")
        setup_btn.clicked.connect(self._open_system_setup)

        dismiss_btn = QPushButton("Dismiss", card)
        dismiss_btn.setObjectName("secondaryButton")
        dismiss_btn.clicked.connect(self._dismiss_winehub_warning)

        btns.addWidget(setup_btn)
        btns.addWidget(dismiss_btn)
        layout.addLayout(btns)

        return card

    def _dismiss_winehub_warning(self) -> None:
        self._warning_dismissed = True
        self._winehub_warning_card.setVisible(False)

    def check_winehub_status(self) -> None:
        wh = self._mgr.get_winehub_status()
        if wh.service_active:
            self._set_pill(self._winehub_pill, "Telemetry: winehub (service)", "pillOk")
            self._winehub_warning_card.setVisible(False)
        elif wh.process_running:
            label = "Telemetry: winehub (SimHub)" if wh.running_source == "simhub" else "Telemetry: winehub OK"
            self._set_pill(self._winehub_pill, label, "pillOk")
            self._winehub_warning_card.setVisible(False)
        else:
            self._set_pill(self._winehub_pill, "Telemetry: Bridge Offline", "pillWarn")
            if not self._warning_dismissed:
                self._winehub_warning_card.setVisible(True)
        self._update_tray_tooltip()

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
        self._car_label.setToolTip("Active vehicle profile in irFFB. Settings and slider parameters auto-save per car.")

        left.addWidget(caption)
        left.addWidget(self._car_label)

        self._profile_hint = QLabel("Auto-switches per car", card)
        self._profile_hint.setObjectName("mutedLabel")

        self._track_pill = QLabel("Waiting for iRacing", card)
        self._track_pill.setObjectName("pillOff")
        self._track_pill.setToolTip("Current track loaded in iRacing telemetry.")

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

        mode_header = QHBoxLayout()
        mode_label = QLabel("Filter Mode", card)
        mode_label.setObjectName("sectionTitle")
        mode_header.addWidget(mode_label)
        mode_header.addStretch(1)

        mode_grid = QGridLayout()
        mode_grid.setContentsMargins(0, 2, 0, 2)
        mode_grid.setHorizontalSpacing(18)
        mode_grid.setVerticalSpacing(6)

        self._mode_720 = QRadioButton("Direct Filter 720 Hz (12-tap FIR)", card)
        self._mode_360 = QRadioButton("Direct Filter 360 Hz (6-tap FIR)", card)
        self._mode_pred_720 = QRadioButton("Predictive 720 Hz (360 Hz NLMS)", card)
        self._mode_pred_360 = QRadioButton("Predictive 360 Hz (360 Hz NLMS)", card)
        self._mode_720.setChecked(True)

        self._mode_720.setToolTip(
            "<b>Direct Filter 720 Hz (Recommended)</b><br>"
            "Intercepts Proton's 60 Hz DirectInput FFB via /dev/uinput and upsamples to 720 Hz with a 12-tap FIR filter.<br>"
            "• <b>Works 100% without Winecarte or telemetry.</b><br>"
            "• Optional telemetry adds SOP oversteer, bumps, and understeer cues."
        )
        self._mode_360.setToolTip(
            "<b>Direct Filter 360 Hz</b><br>"
            "Intercepts Proton's 60 Hz DirectInput FFB via /dev/uinput and upsamples to 360 Hz with a 6-tap FIR filter.<br>"
            "• <b>Works 100% without Winecarte or telemetry.</b><br>"
            "• Lower FIR latency than 720 Hz; slightly coarser step interpolation."
        )
        self._mode_pred_720.setToolTip(
            "<b>Predictive 720 Hz (Marvin Mode)</b><br>"
            "Bypasses DirectInput; reads authentic 360 Hz physics torque from telemetry and extrapolates 11.5–16.7 ms "
            "ahead using Marvin's NLMS filter, upsampled to 720 Hz via cubic Hermite splines.<br>"
            "• <b>Requires Winecarte / SimHub telemetry.</b>"
        )
        self._mode_pred_360.setToolTip(
            "<b>Predictive 360 Hz (Marvin Mode)</b><br>"
            "Direct 360 Hz physics torque feed from telemetry with Marvin's NLMS lead extrapolation.<br>"
            "• <b>Requires Winecarte / SimHub telemetry.</b>"
        )

        self._mode_group = QButtonGroup(self)
        self._mode_group.addButton(self._mode_720, 720)
        self._mode_group.addButton(self._mode_360, 360)
        self._mode_group.addButton(self._mode_pred_720, 721)
        self._mode_group.addButton(self._mode_pred_360, 361)

        mode_grid.addWidget(self._mode_720, 0, 0)
        mode_grid.addWidget(self._mode_pred_720, 0, 1)
        mode_grid.addWidget(self._mode_360, 1, 0)
        mode_grid.addWidget(self._mode_pred_360, 1, 1)

        opts_row = QHBoxLayout()
        opts_row.setSpacing(20)

        self._use_360_cb = QCheckBox("Use 360 Hz telemetry for bumps", card)
        self._use_360_cb.setChecked(True)
        self._use_360_cb.setToolTip(
            "Blend high-frequency suspension shock textures from iRacing's 360 Hz telemetry into the FFB force stream."
        )

        self._reduce_parked_cb = QCheckBox("Reduce force when parked", card)
        self._reduce_parked_cb.setChecked(True)
        self._reduce_parked_cb.setToolTip(
            "Reduce force feedback strength when the car is stationary or in the pit stall to eliminate heavy wheel weight and oscillations when parked."
        )

        opts_row.addWidget(self._use_360_cb)
        opts_row.addWidget(self._reduce_parked_cb)
        opts_row.addStretch(1)

        tray_opts_row = QHBoxLayout()
        tray_opts_row.setSpacing(20)

        self._min_to_tray_cb = QCheckBox("Minimize to system tray", card)
        self._min_to_tray_cb.setToolTip(
            "Minimize irFFB to the system tray when the window minimize button is clicked. Closing the window exits the application."
        )

        self._start_in_tray_cb = QCheckBox("Start minimized to tray", card)
        self._start_in_tray_cb.setToolTip(
            "Start irFFB directly in the system tray in the background on launch without opening the main window."
        )

        tray_opts_row.addWidget(self._min_to_tray_cb)
        tray_opts_row.addWidget(self._start_in_tray_cb)
        tray_opts_row.addStretch(1)

        outer.addLayout(mode_header)
        outer.addLayout(mode_grid)
        outer.addLayout(opts_row)
        outer.addLayout(tray_opts_row)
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
        self._mode_pred_720.setEnabled(enabled)
        self._mode_pred_360.setEnabled(enabled)
        self._use_360_cb.setEnabled(enabled)
        self._reduce_parked_cb.setEnabled(enabled)
        self._telemetry_panel.setEnabled(enabled)
        if hasattr(self, "_tabs"):
            self._tabs.setEnabled(enabled)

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
            self._ipc.request_calibrations()
        else:
            self._set_pill(self._daemon_pill, "Daemon: Disconnected", "pillWarn")
            self._set_pill(self._uinput_pill, "Virtual Wheel: —", "pillOff")
            self._set_pill(self._evdev_pill, "Physical Wheel: —", "pillOff")
            self._set_pill(self._track_pill, "Waiting for Daemon", "pillOff")
            self._telemetry_panel.clear_telemetry()
        self._update_tray_tooltip()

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
            clean_name = clean_device_name(evdev_name)
            label = clean_name or evdev_path or "Ready"
            self._evdev_pill.setToolTip(f"Physical Wheel: {label} ({evdev_path})")
            display_label = label if len(label) <= 28 else label[:25] + "..."
            self._set_pill(self._evdev_pill, f"Wheel: {display_label}", "pillOk")
        else:
            self._set_pill(self._evdev_pill, "Wheel: Virtual-Only", "pillOff")
            self._evdev_pill.setToolTip("No physical wheel detected (Virtual wheel only)")
        self._update_tray_tooltip()

    def _on_settings_received(self, settings: dict[str, Any]) -> None:
        self._applying_remote = True
        try:
            car = str(settings.get("car", "")).strip()
            self._update_car_banner(car)

            mode = int(settings.get("mode", 720))
            if mode == 360:
                self._mode_360.setChecked(True)
            elif mode == 361 or mode == 3600:
                self._mode_pred_360.setChecked(True)
            elif mode == 721 or mode == 7200:
                self._mode_pred_720.setChecked(True)
            else:
                self._mode_720.setChecked(True)

            self._use_360_cb.setChecked(bool(settings.get("use_360", True)))
            self._reduce_parked_cb.setChecked(bool(settings.get("reduce_when_parked", True)))

            for key, slider in self._sliders.items():
                if key in settings:
                    slider.set_value(settings[key])

            if hasattr(self, "_dynamics_tab"):
                self._dynamics_tab.update_settings(settings)
            if hasattr(self, "_predictor_tab"):
                self._predictor_tab.update_settings(settings)
            if hasattr(self, "_calibration_tab"):
                self._calibration_tab.update_settings(settings)
        finally:
            self._applying_remote = False

    def _on_telemetry_received(self, telemetry: dict[str, Any]) -> None:
        self._telemetry_panel.update_telemetry(telemetry)
        if hasattr(self, "_dynamics_tab"):
            self._dynamics_tab.update_telemetry(telemetry)
        if hasattr(self, "_predictor_tab"):
            self._predictor_tab.update_telemetry(telemetry)
        if hasattr(self, "_calibration_tab"):
            self._calibration_tab.update_telemetry(telemetry)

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
        self._update_tray_tooltip()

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

    def _on_tab_setting_changed(self, key: str, value: object) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({key: value})

    def _on_mode_toggled(self, mode_id: int, checked: bool) -> None:
        if self._applying_remote or not checked:
            return
        self._ipc.send_settings({"mode": mode_id})

    def _on_use_360_toggled(self, checked: bool) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({"use_360": bool(checked)})

    def _open_system_setup(self) -> None:
        dlg = SystemSetupDialog(
            manager=self._mgr,
            active_physical_wheel=self._active_evdev_name,
            parent=self,
        )
        dlg.exec()
        self.check_winehub_status()

    def _on_reduce_parked_toggled(self, checked: bool) -> None:
        if self._applying_remote:
            return
        self._ipc.send_settings({"reduce_when_parked": bool(checked)})

    def _init_tray_icon(self) -> None:
        icon = load_app_icon()
        self._tray_icon = QSystemTrayIcon(icon, self)

        self._tray_menu = QMenu(self)
        self._tray_menu.setStyleSheet(DARK_STYLESHEET)

        self._tray_status_action = self._tray_menu.addAction("irFFB: Initializing...")
        self._tray_status_action.setEnabled(False)

        self._tray_telemetry_action = self._tray_menu.addAction("Telemetry: Checking...")
        self._tray_telemetry_action.setEnabled(False)

        self._tray_menu.addSeparator()

        self._tray_toggle_action = self._tray_menu.addAction("Hide irFFB")
        self._tray_toggle_action.triggered.connect(self.toggle_window_visibility)

        self._tray_menu.addSeparator()

        self._tray_min_to_tray_action = self._tray_menu.addAction("Minimize to Tray")
        self._tray_min_to_tray_action.setCheckable(True)
        self._tray_min_to_tray_action.setChecked(self._min_to_tray_cb.isChecked())
        self._tray_min_to_tray_action.toggled.connect(self._min_to_tray_cb.setChecked)

        self._tray_start_in_tray_action = self._tray_menu.addAction("Start in Tray")
        self._tray_start_in_tray_action.setCheckable(True)
        self._tray_start_in_tray_action.setChecked(self._start_in_tray_cb.isChecked())
        self._tray_start_in_tray_action.toggled.connect(self._start_in_tray_cb.setChecked)

        self._tray_menu.addSeparator()

        setup_action = self._tray_menu.addAction("System Setup...")
        setup_action.triggered.connect(self._open_system_setup)

        self._tray_menu.addSeparator()

        quit_action = self._tray_menu.addAction("Quit irFFB")
        quit_action.triggered.connect(self.quit_application)

        self._tray_icon.setContextMenu(self._tray_menu)
        self._tray_icon.activated.connect(self._on_tray_activated)

        if not QSystemTrayIcon.isSystemTrayAvailable() and os.environ.get("QT_QPA_PLATFORM") != "offscreen":
            hint = (
                "System tray is not detected on your desktop.\n"
                "(On GNOME, install the 'AppIndicator and KStatusNotifierItem Support' extension)."
            )
            self._min_to_tray_cb.setToolTip(hint)
            self._start_in_tray_cb.setToolTip(hint)

        self._update_tray_tooltip()
        self._tray_icon.show()

    def _update_tray_tooltip(self) -> None:
        if not hasattr(self, "_tray_icon"):
            return
        d_status = self._daemon_pill.text()
        wh_status = self._winehub_pill.text()
        v_status = self._uinput_pill.text()
        e_status = self._evdev_pill.text()
        c_status = self._car_label.text()

        tooltip = f"irFFB (Linux 720 Hz)\n{d_status}\n{wh_status}\n{e_status} • {v_status}"
        if c_status and c_status != "Default Profile (no car loaded)":
            tooltip += f"\nCar: {c_status}"
        self._tray_icon.setToolTip(tooltip)

        if hasattr(self, "_tray_status_action"):
            self._tray_status_action.setText(f"{d_status} • {e_status}")
            self._tray_telemetry_action.setText(wh_status)
            is_open = self.isVisible() and not self.isMinimized()
            self._tray_toggle_action.setText("Hide irFFB" if is_open else "Show irFFB")

    def _on_tray_activated(self, reason: QSystemTrayIcon.ActivationReason) -> None:
        if reason in (
            QSystemTrayIcon.ActivationReason.Trigger,
            QSystemTrayIcon.ActivationReason.DoubleClick,
        ):
            self.toggle_window_visibility()

    def toggle_window_visibility(self) -> None:
        if self.isVisible() and not self.isMinimized():
            self.hide()
        else:
            self.showNormal()
            self.activateWindow()
            self.raise_()
        self._update_tray_tooltip()

    def ensure_tray_visible(self) -> None:
        if hasattr(self, "_tray_icon") and not self._tray_icon.isVisible():
            self._tray_icon.show()

    def minimize_to_tray_enabled(self) -> bool:
        if not self._min_to_tray_cb.isChecked():
            return False
        if os.environ.get("QT_QPA_PLATFORM") == "offscreen":
            return True
        return QSystemTrayIcon.isSystemTrayAvailable()

    def start_in_tray_enabled(self) -> bool:
        if not self._start_in_tray_cb.isChecked():
            return False
        if os.environ.get("QT_QPA_PLATFORM") == "offscreen":
            return True
        return QSystemTrayIcon.isSystemTrayAvailable()

    def _on_min_to_tray_toggled(self, checked: bool) -> None:
        self._settings.setValue("minimize_to_tray", checked)
        if hasattr(self, "_tray_min_to_tray_action"):
            self._tray_min_to_tray_action.blockSignals(True)
            self._tray_min_to_tray_action.setChecked(checked)
            self._tray_min_to_tray_action.blockSignals(False)

    def _on_start_in_tray_toggled(self, checked: bool) -> None:
        self._settings.setValue("start_in_tray", checked)
        if hasattr(self, "_tray_start_in_tray_action"):
            self._tray_start_in_tray_action.blockSignals(True)
            self._tray_start_in_tray_action.setChecked(checked)
            self._tray_start_in_tray_action.blockSignals(False)

    def quit_application(self) -> None:
        self._force_quit = True
        if hasattr(self, "_tray_icon"):
            self._tray_icon.hide()
        self.close()
        app = QApplication.instance()
        if app is not None:
            app.quit()

    def changeEvent(self, event: QEvent) -> None:
        if event.type() == QEvent.Type.WindowStateChange:
            if self.isMinimized() and self.minimize_to_tray_enabled():
                event.ignore()
                QTimer.singleShot(0, self.hide)
                return
        super().changeEvent(event)

    def closeEvent(self, event: QCloseEvent) -> None:
        if hasattr(self, "_tray_icon"):
            self._tray_icon.hide()
        event.accept()
        app = QApplication.instance()
        if app is not None and not self._force_quit:
            app.quit()

    def showEvent(self, event: Any) -> None:
        super().showEvent(event)
        self._update_tray_tooltip()

    def hideEvent(self, event: Any) -> None:
        super().hideEvent(event)
        self._update_tray_tooltip()
