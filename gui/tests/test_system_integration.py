"""Tests for reversible Linux system integration and SystemSetupDialog."""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

GUI_DIR = Path(__file__).resolve().parents[1]
if str(GUI_DIR) not in sys.path:
    sys.path.insert(0, str(GUI_DIR))

from PySide6.QtCore import Qt
from PySide6.QtWidgets import QApplication

from system_integration import SystemIntegrationManager, VIRTUAL_WHEEL_NAME
from ui.system_setup import SystemSetupDialog


@pytest.fixture(scope="session")
def qapp() -> QApplication:
    app = QApplication.instance()
    if app is None:
        app = QApplication([])
    return app


def test_udev_install_and_remove_reversible(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    rule_path = tmp_path / "99-irffb-uinput.rules"
    uinput_dev = tmp_path / "uinput"
    uinput_dev.write_text("", encoding="utf-8")

    monkeypatch.setattr("system_integration.shutil.which", lambda name: f"/usr/bin/{name}")
    commands: list[list[str]] = []

    def fake_runner(cmd):
        commands.append(list(cmd))
        if cmd[0] == "pkexec":
            script = cmd[3]
            if "rm -f" in script:
                rule_path.unlink(missing_ok=True)
            else:
                rule_path.write_text('KERNEL=="uinput"\n', encoding="utf-8")
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    mgr = SystemIntegrationManager(
        home_dir=tmp_path,
        config_dir=tmp_path / ".config",
        udev_rule_path=rule_path,
        uinput_dev_path=uinput_dev,
        runner=fake_runner,
    )

    assert not mgr.get_udev_status().rule_installed
    res_install = mgr.install_udev_rule()
    assert res_install.ok
    assert mgr.get_udev_status().rule_installed
    assert commands[-1][0] == "pkexec"

    res_remove = mgr.remove_udev_rule()
    assert res_remove.ok
    assert not mgr.get_udev_status().rule_installed


def test_systemd_service_install_toggle_and_remove(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr("system_integration.shutil.which", lambda name: f"/usr/bin/{name}")
    state = {"enabled": False, "active": False}

    def fake_runner(cmd):
        if cmd[:2] == ["systemctl", "--user"]:
            action = cmd[2]
            if action == "enable":
                state["enabled"] = True
                state["active"] = True
            elif action == "disable":
                state["enabled"] = False
                state["active"] = False
            elif action == "start":
                state["active"] = True
            elif action == "stop":
                state["active"] = False
            elif action == "is-enabled":
                return subprocess.CompletedProcess(cmd, 0 if state["enabled"] else 1, stdout="", stderr="")
            elif action == "is-active":
                return subprocess.CompletedProcess(cmd, 0 if state["active"] else 3, stdout="", stderr="")
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    mgr = SystemIntegrationManager(
        home_dir=tmp_path,
        config_dir=tmp_path / ".config",
        runner=fake_runner,
    )

    res_install = mgr.install_systemd_service(exec_start="/usr/local/bin/irffbd")
    assert res_install.ok
    assert mgr.systemd_service_path.is_file()
    assert "ExecStart=/usr/local/bin/irffbd" in mgr.systemd_service_path.read_text(encoding="utf-8")

    st = mgr.get_systemd_status()
    assert st.service_installed and st.enabled and st.active

    assert mgr.toggle_systemd_service(start=False).ok
    assert not mgr.get_systemd_status().active

    assert mgr.remove_systemd_service().ok
    assert not mgr.systemd_service_path.exists()
    assert not mgr.get_systemd_status().service_installed


def test_proton_helper_install_list_and_remove(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr("system_integration.shutil.which", lambda name: f"/usr/bin/{name}")

    sys_input = tmp_path / "sys_input"
    (sys_input / "event3" / "device").mkdir(parents=True)
    (sys_input / "event3" / "device" / "name").write_text("Fanatec CSL DD\n", encoding="utf-8")
    (sys_input / "event4" / "device").mkdir(parents=True)
    (sys_input / "event4" / "device" / "name").write_text("Heusinkveld Sprint Pedals\n", encoding="utf-8")
    (sys_input / "event5" / "device").mkdir(parents=True)
    (sys_input / "event5" / "device" / "name").write_text(f"{VIRTUAL_WHEEL_NAME}\n", encoding="utf-8")

    def fake_runner(cmd):
        if cmd[:2] == ["udevadm", "info"]:
            return subprocess.CompletedProcess(cmd, 0, stdout="ID_INPUT_JOYSTICK=1\n", stderr="")
        return subprocess.CompletedProcess(cmd, 0, stdout="SDL_JOYSTICK_DEVICE=/dev/input/event5:/dev/input/event4\n", stderr="")

    mgr = SystemIntegrationManager(
        home_dir=tmp_path,
        config_dir=tmp_path / ".config",
        sys_input_dir=sys_input,
        runner=fake_runner,
    )

    devices = mgr.list_input_devices()
    assert [d.name for d in devices] == ["Fanatec CSL DD", "Heusinkveld Sprint Pedals", VIRTUAL_WHEEL_NAME]

    res = mgr.install_proton_helper(virtual_only=False, hidden_names=["Fanatec CSL DD"])
    assert res.ok
    assert mgr.proton_helper_path.is_file()
    assert os.access(mgr.proton_helper_path, os.X_OK)

    st = mgr.get_proton_status()
    assert st.helper_installed
    assert not st.virtual_only
    assert st.hidden_names == ("Fanatec CSL DD",)
    assert st.virtual_wheel_node == "/dev/input/event5"

    assert "SDL_JOYSTICK_DEVICE=/dev/input/event5:/dev/input/event4" in mgr.preview_proton_env()

    assert mgr.remove_proton_helper().ok
    assert not mgr.proton_helper_path.exists()
    assert not mgr.hidden_devices_path.exists()


def test_system_setup_dialog_ui_and_revert(qapp: QApplication, tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr("system_integration.shutil.which", lambda name: f"/usr/bin/{name}")

    sys_input = tmp_path / "sys_input"
    (sys_input / "event2" / "device").mkdir(parents=True)
    (sys_input / "event2" / "device" / "name").write_text("Logitech G29\n", encoding="utf-8")

    def fake_runner(cmd):
        if cmd[:2] == ["udevadm", "info"]:
            return subprocess.CompletedProcess(cmd, 0, stdout="ID_INPUT_JOYSTICK=1\n", stderr="")
        return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="")

    mgr = SystemIntegrationManager(
        home_dir=tmp_path,
        config_dir=tmp_path / ".config",
        udev_rule_path=tmp_path / "99-irffb-uinput.rules",
        uinput_dev_path=tmp_path / "uinput",
        sys_input_dir=sys_input,
        runner=fake_runner,
    )

    dlg = SystemSetupDialog(manager=mgr, active_physical_wheel="Logitech G29")
    assert dlg._device_list.count() == 1
    assert dlg._device_list.item(0).checkState() == Qt.CheckState.Checked

    dlg._proton_install_btn.click()
    assert mgr.proton_helper_path.is_file()

    dlg._proton_remove_btn.click()
    assert not mgr.proton_helper_path.exists()
    dlg.close()
