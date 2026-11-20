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

    # Automatic car switch from daemon
    client.settingsReceived.emit({"car": "dallara_p217", "mode": 720, "max_force": 65})
    assert win._car_label.text() == "dallara_p217"
    assert win._sliders["max_force"].value() == 65
