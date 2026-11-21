"""Async UNIX domain socket client for communicating with irffbd."""

from __future__ import annotations

import json
from typing import Any

from PySide6.QtCore import QObject, QTimer, Signal
from PySide6.QtNetwork import QLocalSocket

DEFAULT_SOCKET_PATH = "/tmp/irffb.sock"


class IpcClient(QObject):
    """Non-blocking line-delimited JSON client over QLocalSocket."""

    connectedChanged = Signal(bool)
    statusReceived = Signal(dict)
    settingsReceived = Signal(dict)
    telemetryReceived = Signal(dict)
    calibrationsReceived = Signal(dict)
    pongReceived = Signal()
    connectionError = Signal(str)

    def __init__(
        self,
        socket_path: str = DEFAULT_SOCKET_PATH,
        reconnect_interval_ms: int = 1500,
        parent: QObject | None = None,
    ) -> None:
        super().__init__(parent)
        self._socket_path = socket_path
        self._rx_buffer = bytearray()
        self._connected = False
        self._auto_reconnect = True

        self._socket = QLocalSocket(self)
        self._socket.connected.connect(self._on_connected)
        self._socket.disconnected.connect(self._on_disconnected)
        self._socket.readyRead.connect(self._on_ready_read)
        self._socket.errorOccurred.connect(self._on_error)

        self._reconnect_timer = QTimer(self)
        self._reconnect_timer.setInterval(reconnect_interval_ms)
        self._reconnect_timer.timeout.connect(self.connect_to_daemon)

    @property
    def socket_path(self) -> str:
        return self._socket_path

    @property
    def is_connected(self) -> bool:
        return self._connected

    def start(self) -> None:
        """Begin connecting to the daemon and enable auto-reconnect."""
        self._auto_reconnect = True
        self.connect_to_daemon()
        if not self._reconnect_timer.isActive():
            self._reconnect_timer.start()

    def stop(self) -> None:
        """Disconnect from the daemon and disable auto-reconnect."""
        self._auto_reconnect = False
        self._reconnect_timer.stop()
        if self._socket.state() != QLocalSocket.LocalSocketState.UnconnectedState:
            self._socket.disconnectFromServer()
            if self._socket.state() != QLocalSocket.LocalSocketState.UnconnectedState:
                self._socket.abort()

    def connect_to_daemon(self) -> None:
        """Attempt connection if currently unconnected."""
        if self._socket.state() == QLocalSocket.LocalSocketState.UnconnectedState:
            self._rx_buffer.clear()
            self._socket.connectToServer(self._socket_path)

    def request_state(self) -> bool:
        """Ask the daemon to resend status, settings, and telemetry."""
        return self._send_json({"type": "get_state"})

    def send_ping(self) -> bool:
        """Send a keepalive ping."""
        return self._send_json({"type": "ping"})

    def reset_clip(self) -> bool:
        """Reset the daemon's clipping counter and latched clip flag."""
        return self._send_json({"type": "reset_clip"})

    def request_calibrations(self) -> bool:
        """Ask the daemon for the list of available empirical calibration profiles."""
        return self._send_json({"type": "get_calibrations"})

    def reload_calibrations(self) -> bool:
        """Ask the daemon to reload car calibration database from disk."""
        return self._send_json({"type": "reload_calibrations"})

    def send_settings(self, patch: dict[str, Any]) -> bool:
        """Send a partial or full settings update to the daemon."""
        payload: dict[str, Any] = {"type": "set_settings"}
        payload.update(patch)
        return self._send_json(payload)

    def _send_json(self, payload: dict[str, Any]) -> bool:
        if not self._connected:
            return False
        line = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
        written = self._socket.write(line)
        return written == len(line)

    def _on_connected(self) -> None:
        self._connected = True
        self._reconnect_timer.stop()
        self.connectedChanged.emit(True)
        self.request_state()

    def _on_disconnected(self) -> None:
        was_connected = self._connected
        self._connected = False
        self._rx_buffer.clear()
        if was_connected:
            self.connectedChanged.emit(False)
        if self._auto_reconnect and not self._reconnect_timer.isActive():
            self._reconnect_timer.start()

    def _on_error(self, _err: QLocalSocket.LocalSocketError) -> None:
        self.connectionError.emit(self._socket.errorString())
        if self._auto_reconnect and not self._reconnect_timer.isActive():
            self._reconnect_timer.start()

    def _on_ready_read(self) -> None:
        data = bytes(self._socket.readAll())
        if not data:
            return
        self._rx_buffer.extend(data)
        while True:
            nl = self._rx_buffer.find(b"\n")
            if nl < 0:
                break
            raw_line = bytes(self._rx_buffer[:nl]).strip()
            del self._rx_buffer[: nl + 1]
            if not raw_line:
                continue
            self._handle_line(raw_line)

    def _handle_line(self, raw_line: bytes) -> None:
        try:
            msg = json.loads(raw_line.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return
        if not isinstance(msg, dict):
            return

        msg_type = msg.get("type")
        if msg_type == "status":
            self.statusReceived.emit(msg)
        elif msg_type == "settings":
            self.settingsReceived.emit(msg)
        elif msg_type == "telemetry":
            self.telemetryReceived.emit(msg)
        elif msg_type == "calibrations":
            self.calibrationsReceived.emit(msg)
        elif msg_type == "pong":
            self.pongReceived.emit()
