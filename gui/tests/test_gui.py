"""Headless PySide6 tests for irFFB GUI widgets and IPC client."""

from __future__ import annotations

import json
import os
import socket
import sys
import tempfile
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

GUI_DIR = Path(__file__).resolve().parents[1]
if str(GUI_DIR) not in sys.path:
    sys.path.insert(0, str(GUI_DIR))

from PySide6.QtCore import QCoreApplication, QElapsedTimer, Qt
from PySide6.QtWidgets import QApplication, QScrollArea

from ipc_client import IpcClient
from ui.main_window import MainWindow
from ui.meters import ForceBarWidget, LiveTelemetryPanel
from ui.sliders import SliderSpec, TuningSlider


@pytest.fixture(scope="session")
def qapp() -> QApplication:
    app = QApplication.instance()
    if app is None:
        app = QApplication([])
    return app


def pump_events(ms: int = 50) -> None:
    timer = QElapsedTimer()
    timer.start()
    while timer.elapsed() < ms:
        QCoreApplication.processEvents()


def test_tuning_slider_sync_and_no_echo(qapp: QApplication) -> None:
    spec = SliderSpec(
        key="damping",
        label="Damping",
        minimum=0.0,
        maximum=100.0,
        default=12.5,
        step=0.5,
        decimals=1,
        suffix=" %",
    )
    widget = TuningSlider(spec)
    emitted: list[tuple[str, object]] = []
    widget.settingChanged.connect(lambda k, v: emitted.append((k, v)))

    # Programmatic set_value must not emit settingChanged
    widget.set_value(42.5)
    assert widget.value() == 42.5
    assert emitted == []

    # User slider change must emit settingChanged
    widget._slider.setValue(600)  # 60.0
    assert widget.value() == 60.0
    assert emitted == [("damping", 60.0)]


def test_force_bar_and_telemetry_panel(qapp: QApplication) -> None:
    panel = LiveTelemetryPanel()
    reset_calls = []
    panel.resetClipRequested.connect(lambda: reset_calls.append(True))

    panel.update_telemetry(
        {
            "connected": True,
            "on_track": True,
            "car": "dallara_p217",
            "rpm": 7250.0,
            "redline": 8500.0,
            "speed": 50.0,  # 180.0 km/h
            "force_pct": 82.4,
            "clipped": True,
            "clip_count": 3,
            "raw_di": 7500,
            "out_di": 10000,
        }
    )

    assert panel._force_bar.force_pct == pytest.approx(82.4)
    assert panel._force_bar.peak_pct == pytest.approx(82.4)
    assert panel._clip_badge.text() == "CLIPPING"
    assert "7,250 / 8,500" in panel._rpm_label.text()
    assert "180.0 km/h" in panel._speed_label.text()

    panel._reset_clip_btn.click()
    assert reset_calls == [True]


def test_ipc_client_roundtrip_with_unix_server(qapp: QApplication) -> None:
    with tempfile.TemporaryDirectory() as tmpdir:
        sock_path = str(Path(tmpdir) / "test_irffb.sock")
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(sock_path)
        srv.listen(2)
        srv.setblocking(False)

        client = IpcClient(socket_path=sock_path, reconnect_interval_ms=200)
        statuses: list[dict] = []
        settings: list[dict] = []
        telems: list[dict] = []
        connected_events: list[bool] = []

        client.connectedChanged.connect(connected_events.append)
        client.statusReceived.connect(statuses.append)
        client.settingsReceived.connect(settings.append)
        client.telemetryReceived.connect(telems.append)

        client.start()
        pump_events(60)

        conn, _ = srv.accept()
        conn.setblocking(False)
        pump_events(40)

        assert connected_events == [True]
        # Client automatically sends get_state on connect
        received_from_client = conn.recv(4096).decode("utf-8")
        assert json.loads(received_from_client.strip()) == {"type": "get_state"}

        # Send coalesced status + settings + telemetry lines
        burst = (
            '{"type":"status","uinput_ready":true,"uinput_path":"/dev/input/event9",'
            '"evdev_ready":false,"evdev_path":"","evdev_name":""}\n'
            '{"type":"settings","car":"porsche992gt3r","mode":720,"max_force":55,"min_force":2,'
            '"bumps":25.0,"damping":15.0,"sop":30.0,"sop_offset":10.0,'
            '"understeer":40.0,"understeer_offset":5.0,"use_360":true,"reduce_when_parked":true}\n'
            '{"type":"telemetry","connected":true,"on_track":true,"car":"porsche992gt3r",'
            '"rpm":6000.0,"redline":9000.0,"speed":40.0,"force_pct":50.0,'
            '"clipped":false,"clip_count":0,"sample_count":100,"raw_di":4000,"out_di":5000}\n'
        ).encode("utf-8")
        conn.sendall(burst)
        pump_events(60)

        assert len(statuses) == 1
        assert statuses[0]["uinput_ready"] is True
        assert len(settings) == 1
        assert settings[0]["car"] == "porsche992gt3r"
        assert len(telems) == 1
        assert telems[0]["force_pct"] == pytest.approx(50.0)

        # Send settings patch from client
        assert client.send_settings({"max_force": 60}) is True
        pump_events(40)
        patch_msg = json.loads(conn.recv(4096).decode("utf-8").strip())
        assert patch_msg == {"type": "set_settings", "max_force": 60}

        client.stop()
        conn.close()
        srv.close()


def test_main_window_sync_and_car_switch(qapp: QApplication) -> None:
    client = IpcClient(socket_path="/tmp/nonexistent_irffb_test.sock", reconnect_interval_ms=60000)
    sent_patches: list[dict] = []
    client.send_settings = lambda patch: sent_patches.append(patch) or True  # type: ignore[method-assign]

    win = MainWindow(client)
    assert not win._sliders["max_force"].isEnabled()

    # Simulate daemon connect
    client.connectedChanged.emit(True)
    assert win._sliders["max_force"].isEnabled()
    assert win._daemon_pill.text() == "Daemon: Connected"

    # Simulate settings pushed from daemon (must NOT echo back)
    client.settingsReceived.emit(
        {
            "car": "mx5_cup",
            "mode": 360,
            "max_force": 35,
            "min_force": 4,
            "bumps": 20.0,
            "damping": 12.0,
            "sop": 45.0,
            "sop_offset": 8.0,
            "understeer": 30.0,
            "understeer_offset": 6.0,
            "use_360": False,
            "reduce_when_parked": False,
        }
    )
    assert sent_patches == []
    assert win._car_label.text() == "mx5_cup"
    assert win._mode_360.isChecked()
    assert win._sliders["max_force"].value() == 35
    assert win._sliders["bumps"].value() == 20.0
    assert not win._use_360_cb.isChecked()
    assert not win._reduce_parked_cb.isChecked()

    # User adjusts a slider -> sends patch
    win._sliders["max_force"]._spin.setValue(48)
    assert sent_patches == [{"max_force": 48}]

    # User switches mode back to 720 -> sends patch
    win._mode_720.setChecked(True)
    assert sent_patches[-1] == {"mode": 720}

    # User switches to predictive modes
    win._mode_pred_720.setChecked(True)
    assert sent_patches[-1] == {"mode": 721}

    win._mode_pred_360.setChecked(True)
    assert sent_patches[-1] == {"mode": 361}

    # Automatic car switch from daemon
    client.settingsReceived.emit({"car": "dallara_p217", "mode": 720, "max_force": 65})
    assert win._car_label.text() == "dallara_p217"
    assert win._sliders["max_force"].value() == 65

    # Verify filter mode tooltips and non-truncating layout
    assert "without Winecarte" in win._mode_720.toolTip()
    assert "Direct Filter 360" in win._mode_360.toolTip()
    assert "Marvin Mode" in win._mode_pred_720.toolTip()
    assert "Marvin Mode" in win._mode_pred_360.toolTip()

    # Verify tab scroll areas have clean scroll styling and horizontal scrollbar disabled
    for tab in (win._dynamics_tab, win._predictor_tab, win._calibration_tab):
        scroll = tab.findChild(QScrollArea)
        assert scroll is not None
        assert scroll.horizontalScrollBarPolicy() == Qt.ScrollBarPolicy.ScrollBarAlwaysOff
        assert "QScrollArea { background: transparent; border: none; }" in scroll.styleSheet()


def test_main_window_winehub_warning_and_dismiss(qapp: QApplication, tmp_path: Path) -> None:
    import subprocess
    from system_integration import SystemIntegrationManager

    client = IpcClient(socket_path="/tmp/nonexistent_irffb_test2.sock", reconnect_interval_ms=60000)

    fake_state = {"winehub_running": False}

    def fake_runner(cmd):
        if cmd[0] == "pgrep":
            return subprocess.CompletedProcess(cmd, 0 if fake_state["winehub_running"] else 1, stdout="", stderr="")
        if cmd[:2] == ["systemctl", "--user"]:
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="")
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    mgr = SystemIntegrationManager(
        home_dir=tmp_path,
        config_dir=tmp_path / ".config",
        runner=fake_runner,
    )

    win = MainWindow(client, system_integration_manager=mgr)
    win.show()
    pump_events(10)

    # When winehub is not running, warning card is visible and pill shows Bridge Offline
    assert not win._winehub_warning_card.isHidden()
    assert win._winehub_pill.text() == "Telemetry: Bridge Offline"

    # Dismiss warning
    win._dismiss_winehub_warning()
    assert win._winehub_warning_card.isHidden()

    # Now simulate winehub becoming active
    fake_state["winehub_running"] = True
    win.check_winehub_status()
    assert win._winehub_warning_card.isHidden()
    assert "winehub" in win._winehub_pill.text()


def test_main_window_tray_options_and_visibility(qapp: QApplication, tmp_path: Path) -> None:
    from PySide6.QtCore import QSettings
    from PySide6.QtGui import QCloseEvent

    test_settings = QSettings(str(tmp_path / "test_settings.ini"), QSettings.Format.IniFormat)
    client = IpcClient(socket_path="/tmp/nonexistent_irffb_test3.sock", reconnect_interval_ms=60000)
    win = MainWindow(client, settings=test_settings)
    win.show()
    pump_events(10)

    assert hasattr(win, "_tray_icon")
    assert hasattr(win, "_min_to_tray_cb")
    assert hasattr(win, "_start_in_tray_cb")

    # Verify initial checkbox defaults and settings
    assert win.minimize_to_tray_enabled() is True
    assert win.start_in_tray_enabled() is False

    # Toggle "Start in tray" checkbox -> updates QSettings and tray action
    win._start_in_tray_cb.setChecked(True)
    assert win.start_in_tray_enabled() is True
    assert win._tray_start_in_tray_action.isChecked() is True

    # Toggle from tray menu action -> updates checkbox
    win._tray_min_to_tray_action.setChecked(False)
    assert win.minimize_to_tray_enabled() is False
    assert win._min_to_tray_cb.isChecked() is False

    # CloseEvent when minimize_to_tray is disabled -> should accept
    evt = QCloseEvent()
    win.closeEvent(evt)
    assert evt.isAccepted() is True

    # Re-enable minimize_to_tray
    win._min_to_tray_cb.setChecked(True)
    assert win.minimize_to_tray_enabled() is True

    # CloseEvent when minimize_to_tray is enabled -> should STILL accept (close window button closes, not minimizes to tray)
    evt2 = QCloseEvent()
    win.closeEvent(evt2)
    assert evt2.isAccepted() is True

    # Toggle window visibility from tray (currently visible -> hide)
    win.toggle_window_visibility()
    assert win.isHidden()

    # Toggle again -> show
    win.toggle_window_visibility()
    assert not win.isHidden()

    # Quit application explicitly
    win.quit_application()
    assert win._force_quit is True


def test_gui_main_cli_args() -> None:
    from main import parse_args

    # Default
    args = parse_args([])
    assert args.start_in_tray is False
    assert args.no_tray is False

    # -m / --tray / --minimized
    args_m = parse_args(["-m"])
    assert args_m.start_in_tray is True

    args_tray = parse_args(["--tray"])
    assert args_tray.start_in_tray is True

    args_min = parse_args(["--minimized"])
    assert args_min.start_in_tray is True

    # --no-tray
    args_no = parse_args(["--no-tray"])
    assert args_no.no_tray is True


def test_dynamics_tab_controls(qapp: QApplication) -> None:
    from tabs.dynamics_tab import DynamicsTab

    registered: dict[str, Any] = {}
    tab = DynamicsTab(register_slider=lambda k, s: registered.update({k: s}))
    emitted: list[tuple[str, object]] = []
    tab.settingChanged.connect(lambda k, v: emitted.append((k, v)))

    assert "soft_limiter_threshold" in registered
    assert "crash_long_g" in registered
    assert "curb_shock_vel" in registered
    assert "dynamic_damping_strength" in registered

    # Programmatic update of settings
    tab.update_settings({
        "soft_limiter_enabled": True,
        "soft_limiter_threshold": 0.80,
        "crash_protection_enabled": True,
        "crash_long_g": 9.5,
        "crash_reduction": 0.70,
        "curb_shock_vel": 1.2,
        "curb_reduction": 0.65,
        "dynamic_damping_enabled": True,
        "dynamic_damping_strength": 0.25,
    })
    assert emitted == []
    assert tab._soft_limiter_cb.isChecked() is True
    assert registered["soft_limiter_threshold"].value() == 80.0
    assert registered["crash_long_g"].value() == 9.5
    assert registered["curb_shock_vel"].value() == 1.20

    # User adjusts soft knee threshold slider -> emits fraction (0.75)
    registered["soft_limiter_threshold"]._spin.setValue(75.0)
    assert emitted[-1] == ("soft_limiter_threshold", 0.75)

    # User adjusts curb shock vel -> emits m/s (1.80)
    registered["curb_shock_vel"]._spin.setValue(1.80)
    assert emitted[-1] == ("curb_shock_vel", 1.80)

    # Telemetry updates protection indicators
    tab.update_telemetry({
        "crash_active": True,
        "curb_active": False,
        "protection_scale": 0.30,
    })
    assert tab._crash_badge.text() == "CRASH ATTENUATION"
    assert tab._curb_badge.text() == "Curb: Safe"
    assert "30%" in tab._attenuation_lbl.text()


def test_predictor_tab_and_lead_indicator(qapp: QApplication) -> None:
    from tabs.predictor_tab import PredictorTab

    registered: dict[str, Any] = {}
    tab = PredictorTab(register_slider=lambda k, s: registered.update({k: s}))
    emitted: list[tuple[str, object]] = []
    tab.settingChanged.connect(lambda k, v: emitted.append((k, v)))

    assert "prediction_horizon" in registered
    assert "prediction_strength" in registered
    assert "prediction_limit" in registered

    # Settings update
    tab.update_settings({
        "mode": 721,  # Predictive 720 Hz mode
        "prediction_enabled": True,
        "prediction_horizon": 6,
        "prediction_strength": 1.5,
        "prediction_limit": 5.0,
    })
    assert "+16.7 ms Lead" in tab._lead_value_lbl.text()
    assert "OPTIMAL" in tab._lead_badge.text()
    assert tab._gauge._lead_ms == pytest.approx(16.666, abs=0.1)

    # Change horizon to 9 ticks -> 25.0 ms
    registered["prediction_horizon"]._spin.setValue(9)
    assert emitted[-1] == ("prediction_horizon", 9)
    assert "+25.0 ms Lead" in tab._lead_value_lbl.text()

    # Incoming live telemetry lead
    tab.update_telemetry({"lead_ms": 16.67})
    assert tab._gauge._lead_ms == pytest.approx(16.67, abs=0.01)


def test_calibration_tab_profile_selection_and_deviation_meter(qapp: QApplication) -> None:
    from tabs.calibration_tab import CalibrationTab

    client = IpcClient(socket_path="/tmp/test_nonexistent_cal.sock", reconnect_interval_ms=60000)
    reloaded = []
    client.reload_calibrations = lambda: reloaded.append(True) or True  # type: ignore[method-assign]

    tab = CalibrationTab(client)
    emitted: list[tuple[str, object]] = []
    tab.settingChanged.connect(lambda k, v: emitted.append((k, v)))

    # Supply calibration profile list over IPC
    tab._on_calibrations_received({
        "type": "calibrations",
        "profiles": ["Dallara P217 LMP2", "Porsche 992 GT3 R", "Ferrari 296 GT3"],
    })
    assert tab._profile_combo.count() == 4
    assert tab._profile_combo.itemText(0) == "Auto-Detect (from telemetry)"
    assert tab._profile_combo.itemText(1) == "Dallara P217 LMP2"

    # User selects a car
    tab._profile_combo.setCurrentIndex(2)  # Ferrari 296 GT3
    assert emitted[-1] == ("car_calibration_profile", "Ferrari 296 GT3")

    # User clicks Reset to Auto
    tab._auto_btn.click()
    assert emitted[-1] == ("car_calibration_profile", "")
    assert tab._profile_combo.currentIndex() == 0

    # User clicks Reload Calibrations
    tab._reload_btn.click()
    assert reloaded == [True]

    # Live telemetry deviation meter
    tab.update_telemetry({
        "calibrated": True,
        "calibration_profile": "Ferrari 296 GT3",
        "yaw_rate_norm": 1.25,
        "expected_yaw_rate": 1.45,
        "delta_yaw_rate": -0.20,
        "understeer_pct": 35.0,
    })
    assert "Calibrated: Ferrari 296 GT3" in tab._cal_status_badge.text()
    assert "-0.20" in tab._deviation_lbl.text()
    assert "35.0%" in tab._falloff_lbl.text()
    assert tab._meter._delta == pytest.approx(-0.20)


def test_main_window_phase4_tab_integration(qapp: QApplication) -> None:
    client = IpcClient(socket_path="/tmp/test_nonexistent_tab_main.sock", reconnect_interval_ms=60000)
    sent_patches: list[dict] = []
    client.send_settings = lambda p: sent_patches.append(p) or True  # type: ignore[method-assign]
    req_cals = []
    client.request_calibrations = lambda: req_cals.append(True) or True  # type: ignore[method-assign]

    win = MainWindow(client)
    assert win._tabs.count() == 4
    assert not win._tabs.isEnabled()

    # Connect client
    client.connectedChanged.emit(True)
    assert win._tabs.isEnabled()
    assert req_cals == [True]

    # Receive settings including Phase 4 keys
    client.settingsReceived.emit({
        "car": "porsche992gt3r",
        "mode": 721,
        "max_force": 50,
        "soft_limiter_enabled": True,
        "soft_limiter_threshold": 0.85,
        "crash_protection_enabled": True,
        "crash_long_g": 8.0,
        "prediction_enabled": True,
        "prediction_horizon": 6,
        "car_calibration_profile": "Porsche 992 GT3 R",
    })
    assert sent_patches == []
    assert win._car_label.text() == "porsche992gt3r"
    assert win._sliders["soft_limiter_threshold"].value() == 85.0
    assert win._sliders["crash_long_g"].value() == 8.0
    assert win._sliders["prediction_horizon"].value() == 6
    assert win._calibration_tab._selected_override == "Porsche 992 GT3 R"

    # User adjusts a slider in dynamics tab
    win._sliders["soft_limiter_threshold"]._spin.setValue(90.0)
    assert sent_patches[-1] == {"soft_limiter_threshold": 0.90}


def test_telemetry_live_diagnostics_phase5(qapp: QApplication) -> None:
    """Verify live diagnostics, protection badges, lead time gauge, and calibration deviation meters."""
    client = IpcClient(socket_path="/tmp/test_phase5_diag.sock", reconnect_interval_ms=60000)
    win = MainWindow(client)
    client.connectedChanged.emit(True)

    # Deliver rich Phase 5 telemetry payload
    telemetry_payload = {
        "connected": True,
        "on_track": True,
        "car": "formula4",
        "rpm": 6200.0,
        "redline": 7000.0,
        "speed": 45.0,  # 162 km/h
        "force_pct": 92.5,
        "clipped": False,
        "clip_count": 0,
        "raw_di": 9250,
        "out_di": 8100,  # softly compressed
        "crash_active": True,
        "curb_active": False,
        "protection_scale": 0.20,
        "lead_ms": 13.8,
        "calibrated": True,
        "calibration_profile": "FIA F4",
        "yaw_rate_norm": 0.42,
        "expected_yaw_rate": 0.55,
        "delta_yaw_rate": -0.13,
        "understeer_pct": 28.5,
    }

    client.telemetryReceived.emit(telemetry_payload)
    pump_events(20)

    # Dynamics tab: verify crash active status badge
    assert win._dynamics_tab._crash_badge.text() == "CRASH ATTENUATION"
    assert win._dynamics_tab._crash_badge.objectName() == "clipBadgeAlert"

    # Predictor tab: verify latency lead gauge
    assert win._predictor_tab._gauge._lead_ms == pytest.approx(13.8)
    assert "13.8 ms" in win._predictor_tab._lead_value_lbl.text()

    # Calibration tab: verify deviation meter and labels
    assert "FIA F4" in win._calibration_tab._cal_status_badge.text()
    assert "-0.13" in win._calibration_tab._deviation_lbl.text()
    assert "28.5%" in win._calibration_tab._falloff_lbl.text()
    assert win._calibration_tab._meter._delta == pytest.approx(-0.13)


def test_tab_naming_and_tooltips(qapp: QApplication) -> None:
    """Verify proper tab naming and comprehensive tooltips across settings."""
    client = IpcClient(socket_path="/tmp/test_tooltips.sock", reconnect_interval_ms=60000)
    win = MainWindow(client)

    # 1. Verify tab titles (escaped && for literal &, no emojis)
    assert win._tabs.tabText(0) == "FFB && Chassis"
    assert win._tabs.tabText(1) == "Dynamics && Protection"
    assert win._tabs.tabText(2) == "Predictor Tuning"
    assert win._tabs.tabText(3) == "Vehicle Calibration"

    # 2. Verify main window tooltips
    assert win._version_lbl.toolTip() != ""
    assert win._use_360_cb.toolTip() != ""
    assert win._reduce_parked_cb.toolTip() != ""
    assert win._min_to_tray_cb.toolTip() != ""
    assert win._start_in_tray_cb.toolTip() != ""
    assert win._setup_btn.toolTip() != ""
    assert win._daemon_pill.toolTip() != ""
    assert win._winehub_pill.toolTip() != ""
    assert win._uinput_pill.toolTip() != ""

    # 3. Verify Dynamics & Protection tab tooltips
    dyn = win._dynamics_tab
    assert "Crash Safety" in dyn._crash_cb.toolTip()
    assert "Curb Safety" in dyn._curb_cb.toolTip()
    assert "Dynamic Damping" in dyn._damping_cb.toolTip()
    assert dyn._soft_limiter_cb.toolTip() != ""
    assert dyn._smoother_cb.toolTip() != ""
    assert dyn._transient_cb.toolTip() != ""
    assert dyn._slew_cb.toolTip() != ""
    assert dyn._crash_badge.toolTip() != ""
    assert dyn._curb_badge.toolTip() != ""
    assert dyn._attenuation_lbl.toolTip() != ""

    # 4. Verify Predictor tab tooltips
    pred = win._predictor_tab
    assert pred._pred_360_cb.toolTip() != ""
    assert pred._pred_60_cb.toolTip() != ""
    assert pred._lead_badge.toolTip() != ""
    assert pred._gauge.toolTip() != ""

    # 5. Verify Calibration tab tooltips
    cal = win._calibration_tab
    assert cal._search_edit.toolTip() != ""
    assert cal._profile_combo.toolTip() != ""
    assert cal._cal_status_badge.toolTip() != ""
    assert cal._deviation_lbl.toolTip() != ""
    assert cal._norm_yaw_lbl.toolTip() != ""
    assert cal._exp_yaw_lbl.toolTip() != ""
    assert cal._falloff_lbl.toolTip() != ""


def test_clean_device_name_and_wheel_pill(qapp: QApplication) -> None:
    """Verify deduplication of manufacturer in wheel names and pill display."""
    from system_integration import clean_device_name

    assert clean_device_name("Thrustmaster Thrustmaster TS-PC") == "Thrustmaster TS-PC"
    assert clean_device_name("Thrustmaster Thrustmaster TS-PC Racer") == "Thrustmaster TS-PC Racer"
    assert clean_device_name("Logitech Logitech G29 Driving Force") == "Logitech G29 Driving Force"
    assert clean_device_name("Fanatec Fanatec CSL DD") == "Fanatec CSL DD"
    assert clean_device_name("MOZA MOZA R9 Base") == "MOZA R9 Base"
    assert clean_device_name("Simucube 2 Pro") == "Simucube 2 Pro"
    assert clean_device_name("Leo Bodnar Leo Bodnar SimSteering") == "Leo Bodnar SimSteering"
    assert clean_device_name("") == ""

    client = IpcClient(socket_path="/tmp/test_wheel_pill.sock", reconnect_interval_ms=60000)
    win = MainWindow(client)

    # Deliver status with repeated manufacturer
    win._on_status_received({
        "evdev_ready": True,
        "evdev_name": "Thrustmaster Thrustmaster TS-PC",
        "evdev_path": "/dev/input/event4",
    })

    assert win._evdev_pill.text() == "Wheel: Thrustmaster TS-PC"
    assert "Physical Wheel: Thrustmaster TS-PC (/dev/input/event4)" in win._evdev_pill.toolTip()


def test_slider_no_scroll_wheel_and_geometry(qapp: QApplication) -> None:
    """Verify that mouse scroll wheel events on sliders and spinboxes are ignored, and vertical geometry."""
    from PySide6.QtCore import QPointF
    from PySide6.QtGui import QWheelEvent
    from ui.sliders import SliderSpec, TuningSlider

    spec = SliderSpec(
        key="test_param",
        label="Test Param",
        minimum=0.0,
        maximum=100.0,
        default=50.0,
        step=1.0,
        decimals=1,
        description="Test description parameter tooltip.",
    )
    slider = TuningSlider(spec)

    # Check vertical space / minimum height
    assert slider._slider.minimumHeight() >= 24

    # Check tooltip propagation to slider and spinbox
    assert slider.toolTip() == spec.description
    assert slider._label.toolTip() == spec.description
    assert slider._slider.toolTip() == spec.description
    assert slider._spin.toolTip() == spec.description

    # Simulate wheel event on the slider
    from PySide6.QtCore import QPoint
    initial_val = slider.value()
    wheel_event = QWheelEvent(
        QPointF(10, 10),
        QPointF(10, 10),
        QPoint(0, 0),
        QPoint(0, 120),
        Qt.MouseButton.NoButton,
        Qt.KeyboardModifier.NoModifier,
        Qt.ScrollPhase.NoScrollPhase,
        False,
    )
    slider._slider.wheelEvent(wheel_event)
    assert wheel_event.isAccepted() is False
    assert slider.value() == initial_val

    # Simulate wheel event on spinbox
    wheel_event_spin = QWheelEvent(
        QPointF(10, 10),
        QPointF(10, 10),
        QPoint(0, 0),
        QPoint(0, 120),
        Qt.MouseButton.NoButton,
        Qt.KeyboardModifier.NoModifier,
        Qt.ScrollPhase.NoScrollPhase,
        False,
    )
    slider._spin.wheelEvent(wheel_event_spin)
    assert wheel_event_spin.isAccepted() is False
    assert slider.value() == initial_val


def test_main_window_version_display(qapp: QApplication) -> None:
    """Verify that the version number is displayed under the app title in the main window."""
    from versioning import APP_VERSION

    client = IpcClient(socket_path="/tmp/test_version_ui.sock", reconnect_interval_ms=60000)
    win = MainWindow(client)

    assert hasattr(win, "_version_lbl")
    assert win._version_lbl.objectName() == "appVersion"
    assert win._version_lbl.text() == f"v{APP_VERSION}"
    assert win._version_lbl.toolTip() == f"irFFB Linux Version {APP_VERSION}"


def test_gui_version_flag(capsys: pytest.CaptureFixture[str]) -> None:
    """--version prints the version shown in the main window, without starting the GUI."""
    from main import parse_args
    from versioning import APP_VERSION

    with pytest.raises(SystemExit) as excinfo:
        parse_args(["--version"])

    assert excinfo.value.code == 0
    assert capsys.readouterr().out.strip() == f"irFFB Linux v{APP_VERSION}"
