"""End-to-end integration test: synthetic irsdk_mirror -> irffbd -> PySide6 MainWindow."""

from __future__ import annotations

import mmap
import os
import signal
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

REPO_ROOT = Path(__file__).resolve().parents[2]
GUI_DIR = REPO_ROOT / "gui"
if str(GUI_DIR) not in sys.path:
    sys.path.insert(0, str(GUI_DIR))

from PySide6.QtCore import QCoreApplication, QElapsedTimer
from PySide6.QtWidgets import QApplication

from ipc_client import IpcClient
from ui.main_window import MainWindow

# irsdk_defines.h constants & struct layouts
IRSDK_VER = 2
IRSDK_ST_CONNECTED = 1
IRSDK_MAX_BUFS = 4
IRSDK_HEADER_FMT = "<10i8x"  # 10 int32 + 8 bytes pad1 -> 48 bytes
IRSDK_VARBUF_FMT = "<2i8x"  # tickCount, bufOffset, pad[2] -> 16 bytes
IRSDK_HEADER_SIZE = 112
IRSDK_VARHEADER_FMT = "<3i?3x32s64s32s"  # 144 bytes
IRSDK_VARHEADER_SIZE = 144

# irsdk_VarType
IRSDK_BOOL = 1
IRSDK_FLOAT = 4


class MockIrsdkMirror:
    """Writes a valid iRacing shared memory mirror file for offline E2E testing."""

    SESSION_OFFSET = IRSDK_HEADER_SIZE
    SESSION_MAX_LEN = 2048
    VAR_HEADER_OFFSET = SESSION_OFFSET + SESSION_MAX_LEN

    VARS = [
        ("Speed", IRSDK_FLOAT, 0, 1),
        ("VelocityX", IRSDK_FLOAT, 4, 1),
        ("VelocityY", IRSDK_FLOAT, 8, 1),
        ("YawRate", IRSDK_FLOAT, 12, 1),
        ("LatAccel", IRSDK_FLOAT, 16, 1),
        ("SteeringWheelAngle", IRSDK_FLOAT, 20, 1),
        ("SteeringWheelAngleMax", IRSDK_FLOAT, 24, 1),
        ("SteeringWheelTorque", IRSDK_FLOAT, 28, 1),
        ("RPM", IRSDK_FLOAT, 32, 1),
        ("IsOnTrack", IRSDK_BOOL, 36, 1),
        ("LFshockDefl_ST", IRSDK_FLOAT, 40, 6),
        ("RFshockDefl_ST", IRSDK_FLOAT, 64, 6),
    ]
    BUF_LEN = 96
    BUF0_OFFSET = VAR_HEADER_OFFSET + len(VARS) * IRSDK_VARHEADER_SIZE
    BUF1_OFFSET = BUF0_OFFSET + BUF_LEN
    TOTAL_SIZE = BUF1_OFFSET + BUF_LEN

    def __init__(self, path: Path) -> None:
        self.path = path
        self._fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_TRUNC, 0o600)
        os.ftruncate(self._fd, self.TOTAL_SIZE)
        self._mm = mmap.mmap(self._fd, self.TOTAL_SIZE)
        self._tick = 0
        self._session_update = 0
        self._write_var_headers()
        self._write_header()

    def close(self) -> None:
        self._mm.close()
        os.close(self._fd)

    def _write_var_headers(self) -> None:
        for i, (name, vtype, offset, count) in enumerate(self.VARS):
            pos = self.VAR_HEADER_OFFSET + i * IRSDK_VARHEADER_SIZE
            packed = struct.pack(
                IRSDK_VARHEADER_FMT,
                vtype,
                offset,
                count,
                False,
                name.encode("ascii"),
                b"",
                b"",
            )
            self._mm[pos : pos + IRSDK_VARHEADER_SIZE] = packed

    def _write_header(self, session_len: int = 0) -> None:
        hdr = struct.pack(
            IRSDK_HEADER_FMT,
            IRSDK_VER,
            IRSDK_ST_CONNECTED,
            60,
            self._session_update,
            session_len,
            self.SESSION_OFFSET,
            len(self.VARS),
            self.VAR_HEADER_OFFSET,
            2,
            self.BUF_LEN,
        )
        self._mm[0:48] = hdr
        buf0 = struct.pack(IRSDK_VARBUF_FMT, self._tick, self.BUF0_OFFSET)
        buf1 = struct.pack(IRSDK_VARBUF_FMT, max(0, self._tick - 1), self.BUF1_OFFSET)
        zero = struct.pack(IRSDK_VARBUF_FMT, 0, 0)
        self._mm[48:64] = buf0
        self._mm[64:80] = buf1
        self._mm[80:96] = zero
        self._mm[96:112] = zero

    def set_session(self, car_path: str, redline: float) -> None:
        yaml = (
            "---\n"
            "DriverInfo:\n"
            " DriverCarIdx: 0\n"
            f" DriverCarRedLine: {redline:.1f}\n"
            " Drivers:\n"
            " - CarIdx: 0\n"
            f"   CarPath: {car_path}\n"
            "...\n"
        ).encode("ascii")
        assert len(yaml) < self.SESSION_MAX_LEN
        self._mm[self.SESSION_OFFSET : self.SESSION_OFFSET + self.SESSION_MAX_LEN] = (
            b"\x00" * self.SESSION_MAX_LEN
        )
        self._mm[self.SESSION_OFFSET : self.SESSION_OFFSET + len(yaml)] = yaml
        self._session_update += 1
        self._write_header(session_len=len(yaml))

    def push_frame(
        self,
        *,
        speed: float,
        rpm: float,
        on_track: bool = True,
        steer: float = 0.05,
        yaw_rate: float = 0.1,
        lat_accel: float = 5.0,
    ) -> None:
        self._tick += 1
        buf_idx = self._tick & 1
        base = self.BUF0_OFFSET if buf_idx == 0 else self.BUF1_OFFSET

        row = bytearray(self.BUF_LEN)
        struct.pack_into(
            "<9f?",
            row,
            0,
            speed,
            speed,
            0.2,
            yaw_rate,
            lat_accel,
            steer,
            1.5,
            8.0,
            rpm,
            on_track,
        )
        for i in range(6):
            struct.pack_into("<f", row, 40 + i * 4, 0.01 + i * 0.001)
            struct.pack_into("<f", row, 64 + i * 4, 0.012 + i * 0.001)

        self._mm[base : base + self.BUF_LEN] = row
        vb_pos = 48 + buf_idx * 16
        self._mm[vb_pos : vb_pos + 16] = struct.pack(IRSDK_VARBUF_FMT, self._tick, base)


def _find_irffbd() -> Path:
    env_bin = os.environ.get("IRFFBD_BIN")
    if env_bin:
        return Path(env_bin)
    return REPO_ROOT / "build" / "irffbd"


def _wait_until(predicate, timeout_s: float = 4.0) -> bool:
    timer = QElapsedTimer()
    timer.start()
    while timer.elapsed() < int(timeout_s * 1000):
        QCoreApplication.processEvents()
        if predicate():
            return True
        time.sleep(0.015)
    return False


@pytest.fixture(scope="session")
def qapp() -> QApplication:
    app = QApplication.instance()
    if app is None:
        app = QApplication([])
    return app


def test_e2e_daemon_telemetry_profile_switch_and_gui(qapp: QApplication) -> None:
    irffbd_bin = _find_irffbd()
    if not irffbd_bin.exists():
        pytest.skip(f"irffbd binary not found at {irffbd_bin}")
    if not os.access("/dev/uinput", os.R_OK | os.W_OK):
        pytest.skip("/dev/uinput not accessible for virtual wheel creation")

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        shm_path = tmp / "irsdk_mirror"
        sock_path = tmp / "irffb.sock"
        ini_path = tmp / "profiles.ini"

        mock = MockIrsdkMirror(shm_path)
        mock.set_session("mx5 mx52016", 7500.0)
        mock.push_frame(speed=35.0, rpm=5200.0, on_track=True)

        proc = subprocess.Popen(
            [
                str(irffbd_bin),
                "--no-evdev",
                "--shm",
                str(shm_path),
                "--socket",
                str(sock_path),
                "--config",
                str(ini_path),
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )

        client = None
        win = None
        try:
            assert _wait_until(lambda: sock_path.exists(), timeout_s=4.0), (
                f"irffbd failed to create socket; stderr={proc.stderr.read() if proc.poll() is not None else ''}"
            )
            assert proc.poll() is None

            client = IpcClient(socket_path=str(sock_path), reconnect_interval_ms=100)
            win = MainWindow(client)
            client.start()

            assert _wait_until(lambda: "Connected" in win._daemon_pill.text(), timeout_s=3.0)
            assert _wait_until(lambda: "mx5 mx52016" in win._car_label.text(), timeout_s=3.0)

            # Push another frame so telemetry panel shows live RPM & speed
            mock.push_frame(speed=35.0, rpm=5200.0, on_track=True)
            assert _wait_until(
                lambda: "5,200 / 7,500" in win._telemetry_panel._rpm_label.text(),
                timeout_s=3.0,
            )
            assert "126.0 km/h" in win._telemetry_panel._speed_label.text()
            assert win._track_pill.text() == "On Track"

            # Adjust slider via GUI -> triggers set_settings to daemon
            win._sliders["max_force"]._slider.setValue(38)
            _wait_until(lambda: False, timeout_s=0.15)

            # Switch car in shared memory -> daemon auto-switches profile & notifies GUI
            mock.set_session("dallarap217", 8500.0)
            mock.push_frame(speed=50.0, rpm=7250.0, on_track=True)
            assert _wait_until(lambda: "dallarap217" in win._car_label.text(), timeout_s=3.0)
            assert _wait_until(
                lambda: "7,250 / 8,500" in win._telemetry_panel._rpm_label.text(),
                timeout_s=3.0,
            )
            assert "180.0 km/h" in win._telemetry_panel._speed_label.text()

            # Clean shutdown flushes profiles.ini
            proc.send_signal(signal.SIGTERM)
            proc.wait(timeout=5)
            assert proc.returncode == 0

            ini_text = ini_path.read_text(encoding="utf-8")
            assert "[mx5 mx52016]" in ini_text
            assert "max_force" in ini_text
        finally:
            if win is not None:
                win.close()
            if client is not None:
                client.stop()
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=3)
            mock.close()
