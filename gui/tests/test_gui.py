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

from PySide6.QtCore import QCoreApplication, QElapsedTimer
from PySide6.QtWidgets import QApplication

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

    # CloseEvent when minimize_to_tray is enabled -> should ignore and hide
    evt2 = QCloseEvent()
    win.closeEvent(evt2)
    assert evt2.isAccepted() is False
    assert win.isHidden() is True

    # Toggle window visibility from tray
    win.toggle_window_visibility()
    assert not win.isHidden()

    win.toggle_window_visibility()
    assert win.isHidden()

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
