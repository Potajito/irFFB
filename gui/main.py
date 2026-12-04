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
from ui.main_window import MainWindow, load_app_icon
from versioning import APP_VERSION_TAG


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="irFFB Native Linux Desktop GUI")
    parser.add_argument(
        "--version",
        action="version",
        version=f"irFFB Linux {APP_VERSION_TAG}",
        help="Print the version shown in the main window and exit",
    )
    parser.add_argument(
        "-s",
        "--socket",
        default=DEFAULT_SOCKET_PATH,
        help=f"UNIX domain socket path for irffbd (default: {DEFAULT_SOCKET_PATH})",
    )
    parser.add_argument(
        "-m",
        "--tray",
        "--minimized",
        dest="start_in_tray",
        action="store_true",
        help="Start irFFB GUI minimized directly to system tray",
    )
    parser.add_argument(
        "--no-tray",
        dest="no_tray",
        action="store_true",
        help="Force main window to open on launch, ignoring 'Start in tray' preference",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    app = QApplication(sys.argv if argv is None else [sys.argv[0], *argv])
    app.setApplicationName("irFFB")
    app.setOrganizationName("irFFB-Linux")
    app.setQuitOnLastWindowClosed(False)

    icon = load_app_icon()
    if not icon.isNull():
        app.setWindowIcon(icon)

    client = IpcClient(socket_path=args.socket)
    window = MainWindow(client)
    if not icon.isNull():
        window.setWindowIcon(icon)

    start_in_tray = False
    if args.no_tray:
        start_in_tray = False
    elif args.start_in_tray:
        start_in_tray = True
    else:
        start_in_tray = window.start_in_tray_enabled()

    if not start_in_tray:
        window.show()
    else:
        window.ensure_tray_visible()

    client.start()

    try:
        return app.exec()
    finally:
        client.stop()


if __name__ == "__main__":
    raise SystemExit(main())
