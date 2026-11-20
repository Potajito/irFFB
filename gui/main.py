#!/usr/bin/env python3
"""PySide6 desktop GUI launcher for irFFB Linux."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

# Ensure gui/ is on sys.path when invoked from any working directory.
_GUI_DIR = Path(__file__).resolve().parent
if str(_GUI_DIR) not in sys.path:
    sys.path.insert(0, str(_GUI_DIR))

from PySide6.QtWidgets import QApplication

from ipc_client import DEFAULT_SOCKET_PATH, IpcClient
from ui.main_window import MainWindow


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="irFFB Native Linux Desktop GUI")
    parser.add_argument(
        "-s",
        "--socket",
        default=DEFAULT_SOCKET_PATH,
        help=f"UNIX domain socket path for irffbd (default: {DEFAULT_SOCKET_PATH})",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    app = QApplication(sys.argv if argv is None else [sys.argv[0], *argv])
    app.setApplicationName("irFFB")
    app.setOrganizationName("irFFB-Linux")

    client = IpcClient(socket_path=args.socket)
    window = MainWindow(client)
    window.show()
    client.start()

    try:
        return app.exec()
    finally:
        client.stop()


if __name__ == "__main__":
    raise SystemExit(main())
