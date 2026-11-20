"""Reversible Linux system integration helpers for irFFB GUI.

Manages:
1. /dev/uinput permissions udev rule (/etc/udev/rules.d/99-irffb-uinput.rules)
2. User systemd service (~/.config/systemd/user/irffbd.service)
3. Proton/Wine device-hiding launch helper (~/.local/bin/irffb-proton) and
   hidden device list (~/.config/irffb/hidden_devices)
"""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Sequence

UDEV_RULE_PATH = Path("/etc/udev/rules.d/99-irffb-uinput.rules")
UINPUT_DEV_PATH = Path("/dev/uinput")

UDEV_RULE_CONTENT = (
    "# Allow local desktop users (via uaccess ACL) and members of the 'input' group\n"
    "# to open /dev/uinput without running irffbd as root.\n"
    'KERNEL=="uinput", SUBSYSTEM=="misc", GROUP="input", MODE="0660", '
    'TAG+="uaccess", OPTIONS+="static_node=uinput"\n'
)

VIRTUAL_WHEEL_NAME = "irFFB Virtual Wheel"

CommandRunner = Callable[[Sequence[str]], subprocess.CompletedProcess[str]]


def default_command_runner(cmd: Sequence[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        list(cmd),
        capture_output=True,
        text=True,
        check=False,
    )


def _repo_root() -> Path:
    return Path(__file__).resolve().parent.parent


def _load_embedded_or_repo_file(rel_path: str, fallback: str) -> str:
    candidates = [
        _repo_root() / rel_path,
    ]
    appdir = os.environ.get("APPDIR")
    if appdir:
        candidates.insert(0, Path(appdir) / "usr" / "share" / "irffb" / Path(rel_path).name)
    for path in candidates:
        if path.is_file():
            return path.read_text(encoding="utf-8")
    return fallback


def get_udev_rule_content() -> str:
    return _load_embedded_or_repo_file("udev/99-irffb-uinput.rules", UDEV_RULE_CONTENT)


def get_proton_script_content() -> str:
    script_path = _repo_root() / "scripts" / "irffb-proton"
    appdir = os.environ.get("APPDIR")
    if appdir:
        app_script = Path(appdir) / "usr" / "bin" / "irffb-proton"
        if app_script.is_file():
            return app_script.read_text(encoding="utf-8")
    if script_path.is_file():
        return script_path.read_text(encoding="utf-8")
    raise FileNotFoundError("irffb-proton script not found in repository or AppDir")


def detect_irffbd_exec_start() -> str:
    """Determine the best ExecStart command for irffbd in systemd user unit."""
    appimage = os.environ.get("APPIMAGE", "").strip()
    if appimage and Path(appimage).exists():
        return f"{shlex.quote(appimage)} --daemon"

    repo_build = _repo_root() / "build" / "irffbd"
    if repo_build.is_file() and os.access(repo_build, os.X_OK):
        return shlex.quote(str(repo_build))

    which_bin = shutil.which("irffbd")
    if which_bin:
        return shlex.quote(which_bin)

    return "/usr/local/bin/irffbd"


def render_systemd_service(exec_start: str | None = None) -> str:
    cmd = exec_start or detect_irffbd_exec_start()
    return (
        "[Unit]\n"
        "Description=irFFB Native Linux 720 Hz Force Feedback Daemon\n"
        "After=graphical-session.target\n\n"
        "[Service]\n"
        "Type=simple\n"
        f"ExecStart={cmd}\n"
        "Restart=on-failure\n"
        "RestartSec=2\n"
        "Nice=-10\n"
        "LimitRTPRIO=99\n"
        "LimitMEMLOCK=infinity\n\n"
        "[Install]\n"
        "WantedBy=default.target\n"
    )


@dataclass(frozen=True)
class ActionResult:
    ok: bool
    message: str


@dataclass(frozen=True)
class UdevStatus:
    rule_installed: bool
    uinput_exists: bool
    uinput_rw: bool
    pkexec_available: bool


@dataclass(frozen=True)
class SystemdStatus:
    service_installed: bool
    enabled: bool
    active: bool
    systemctl_available: bool
    service_path: Path
    exec_start: str


@dataclass(frozen=True)
class InputDeviceItem:
    event_node: str
    name: str
    is_virtual: bool
    is_joystick: bool


@dataclass(frozen=True)
class ProtonHelperStatus:
    helper_installed: bool
    helper_path: Path
    config_path: Path
    virtual_only: bool
    hidden_names: tuple[str, ...]
    virtual_wheel_node: str


class SystemIntegrationManager:
    """Testable manager for reversible Linux system setup actions."""

    def __init__(
        self,
        *,
        home_dir: Path | None = None,
        config_dir: Path | None = None,
        udev_rule_path: Path = UDEV_RULE_PATH,
        uinput_dev_path: Path = UINPUT_DEV_PATH,
        sys_input_dir: Path = Path("/sys/class/input"),
        runner: CommandRunner = default_command_runner,
    ) -> None:
        self._home = home_dir or Path.home()
        xdg_cfg = os.environ.get("XDG_CONFIG_HOME")
        self._config_dir = config_dir or (Path(xdg_cfg) if xdg_cfg else self._home / ".config")
        self._udev_rule_path = udev_rule_path
        self._uinput_dev_path = uinput_dev_path
        self._sys_input_dir = sys_input_dir
        self._runner = runner

    @property
    def systemd_service_path(self) -> Path:
        return self._config_dir / "systemd" / "user" / "irffbd.service"

    @property
    def proton_helper_path(self) -> Path:
        return self._home / ".local" / "bin" / "irffb-proton"

    @property
    def hidden_devices_path(self) -> Path:
        return self._config_dir / "irffb" / "hidden_devices"

    # ---- udev /dev/uinput ----

    def get_udev_status(self) -> UdevStatus:
        return UdevStatus(
            rule_installed=self._udev_rule_path.exists(),
            uinput_exists=self._uinput_dev_path.exists(),
            uinput_rw=os.access(self._uinput_dev_path, os.R_OK | os.W_OK),
            pkexec_available=shutil.which("pkexec") is not None,
        )

    def install_udev_rule(self) -> ActionResult:
        if shutil.which("pkexec") is None:
            return ActionResult(False, "pkexec not found. Install polkit or copy the rule manually.")

        rule_text = get_udev_rule_content()
        target = shlex.quote(str(self._udev_rule_path))
        script = (
            f"cat <<'EOF' > {target}\n{rule_text}EOF\n"
            "chmod 0644 " + target + "\n"
            "udevadm control --reload-rules\n"
            "udevadm trigger --name-match=uinput || udevadm trigger /dev/uinput || true\n"
        )
        res = self._runner(["pkexec", "sh", "-c", script])
        if res.returncode != 0:
            err = (res.stderr or res.stdout or "Authorization cancelled or failed").strip()
            return ActionResult(False, f"Failed to install udev rule: {err}")
        return ActionResult(True, f"Installed {self._udev_rule_path} and reloaded udev rules.")

    def remove_udev_rule(self) -> ActionResult:
        if not self._udev_rule_path.exists():
            return ActionResult(True, "udev rule is already removed.")
        if shutil.which("pkexec") is None:
            return ActionResult(False, "pkexec not found. Remove the rule manually with sudo.")

        target = shlex.quote(str(self._udev_rule_path))
        script = (
            f"rm -f {target}\n"
            "udevadm control --reload-rules\n"
            "udevadm trigger --name-match=uinput || udevadm trigger /dev/uinput || true\n"
        )
        res = self._runner(["pkexec", "sh", "-c", script])
        if res.returncode != 0:
            err = (res.stderr or res.stdout or "Authorization cancelled or failed").strip()
            return ActionResult(False, f"Failed to remove udev rule: {err}")
        return ActionResult(True, f"Removed {self._udev_rule_path} and reloaded udev rules.")

    # ---- systemd user service ----

    def get_systemd_status(self) -> SystemdStatus:
        svc_path = self.systemd_service_path
        installed = svc_path.is_file()
        systemctl_ok = shutil.which("systemctl") is not None
        enabled = False
        active = False

        if installed and systemctl_ok:
            en_res = self._runner(["systemctl", "--user", "is-enabled", "irffbd.service"])
            enabled = en_res.returncode == 0
            act_res = self._runner(["systemctl", "--user", "is-active", "irffbd.service"])
            active = act_res.returncode == 0

        return SystemdStatus(
            service_installed=installed,
            enabled=enabled,
            active=active,
            systemctl_available=systemctl_ok,
            service_path=svc_path,
            exec_start=detect_irffbd_exec_start(),
        )

    def install_systemd_service(self, exec_start: str | None = None) -> ActionResult:
        if shutil.which("systemctl") is None:
            return ActionResult(False, "systemctl not found on this system.")

        svc_path = self.systemd_service_path
        svc_path.parent.mkdir(parents=True, exist_ok=True)
        svc_path.write_text(render_systemd_service(exec_start), encoding="utf-8")

        for cmd in (
            ["systemctl", "--user", "daemon-reload"],
            ["systemctl", "--user", "enable", "--now", "irffbd.service"],
        ):
            res = self._runner(cmd)
            if res.returncode != 0:
                err = (res.stderr or res.stdout or "systemctl failed").strip()
                return ActionResult(False, f"Service file written, but '{' '.join(cmd)}' failed: {err}")

        return ActionResult(True, f"Installed, enabled, and started {svc_path}.")

    def toggle_systemd_service(self, start: bool) -> ActionResult:
        if shutil.which("systemctl") is None:
            return ActionResult(False, "systemctl not found on this system.")
        action = "start" if start else "stop"
        res = self._runner(["systemctl", "--user", action, "irffbd.service"])
        if res.returncode != 0:
            err = (res.stderr or res.stdout or f"systemctl {action} failed").strip()
            return ActionResult(False, err)
        return ActionResult(True, f"irffbd.service {action}ed.")

    def remove_systemd_service(self) -> ActionResult:
        svc_path = self.systemd_service_path
        if shutil.which("systemctl") is not None:
            self._runner(["systemctl", "--user", "disable", "--now", "irffbd.service"])
        if svc_path.exists():
            svc_path.unlink()
        if shutil.which("systemctl") is not None:
            self._runner(["systemctl", "--user", "daemon-reload"])
        return ActionResult(True, f"Disabled and removed {svc_path}.")

    # ---- Proton / Wine device hiding ----

    def list_input_devices(self) -> list[InputDeviceItem]:
        devices: list[InputDeviceItem] = []
        if not self._sys_input_dir.is_dir():
            return devices

        entries = sorted(
            (p for p in self._sys_input_dir.iterdir() if p.name.startswith("event")),
            key=lambda p: int(p.name[5:]) if p.name[5:].isdigit() else 999999,
        )
        for sys_ev in entries:
            name_file = sys_ev / "device" / "name"
            name = name_file.read_text(encoding="utf-8", errors="replace").strip() if name_file.is_file() else ""
            if not name:
                continue

            is_virtual = name == VIRTUAL_WHEEL_NAME
            dev_node = f"/dev/input/{sys_ev.name}"
            is_joystick = is_virtual or self._is_joystick_device(dev_node)
            if is_joystick:
                devices.append(
                    InputDeviceItem(
                        event_node=dev_node,
                        name=name,
                        is_virtual=is_virtual,
                        is_joystick=True,
                    )
                )
        return devices

    def _is_joystick_device(self, dev_node: str) -> bool:
        if shutil.which("udevadm") is None:
            return False
        res = self._runner(["udevadm", "info", "--query=property", f"--name={dev_node}"])
        if res.returncode != 0:
            return False
        return "ID_INPUT_JOYSTICK=1" in res.stdout.splitlines()

    def read_hidden_config(self) -> tuple[bool, tuple[str, ...]]:
        cfg = self.hidden_devices_path
        if not cfg.is_file():
            return False, ()
        virtual_only = False
        names: list[str] = []
        for raw in cfg.read_text(encoding="utf-8").splitlines():
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line == "@virtual-only":
                virtual_only = True
            else:
                names.append(line)
        return virtual_only, tuple(names)

    def get_proton_status(self) -> ProtonHelperStatus:
        virtual_only, hidden = self.read_hidden_config()
        virtual_node = ""
        for dev in self.list_input_devices():
            if dev.is_virtual:
                virtual_node = dev.event_node
                break
        return ProtonHelperStatus(
            helper_installed=self.proton_helper_path.is_file(),
            helper_path=self.proton_helper_path,
            config_path=self.hidden_devices_path,
            virtual_only=virtual_only,
            hidden_names=hidden,
            virtual_wheel_node=virtual_node,
        )

    def install_proton_helper(
        self,
        *,
        virtual_only: bool,
        hidden_names: Sequence[str],
    ) -> ActionResult:
        try:
            script_text = get_proton_script_content()
        except FileNotFoundError as exc:
            return ActionResult(False, str(exc))

        helper = self.proton_helper_path
        helper.parent.mkdir(parents=True, exist_ok=True)
        helper.write_text(script_text, encoding="utf-8")
        helper.chmod(0o755)

        cfg = self.hidden_devices_path
        cfg.parent.mkdir(parents=True, exist_ok=True)
        lines = [
            "# Managed by irFFB GUI. Delete this file or remove via System Setup to revert.",
        ]
        if virtual_only:
            lines.append("@virtual-only")
        else:
            for name in hidden_names:
                cleaned = name.strip()
                if cleaned and cleaned != VIRTUAL_WHEEL_NAME:
                    lines.append(cleaned)
        cfg.write_text("\n".join(lines) + "\n", encoding="utf-8")

        return ActionResult(
            True,
            f"Installed {helper} and saved device-hiding config to {cfg}.",
        )

    def remove_proton_helper(self) -> ActionResult:
        if self.proton_helper_path.exists():
            self.proton_helper_path.unlink()
        if self.hidden_devices_path.exists():
            self.hidden_devices_path.unlink()
        return ActionResult(
            True,
            "Removed ~/.local/bin/irffb-proton and ~/.config/irffb/hidden_devices.",
        )

    def preview_proton_env(self) -> str:
        helper = self.proton_helper_path if self.proton_helper_path.is_file() else (_repo_root() / "scripts" / "irffb-proton")
        if not helper.is_file():
            return "irffb-proton script not found."
        res = self._runner([str(helper), "--print-env"])
        out = (res.stdout or "").strip()
        err = (res.stderr or "").strip()
        if out and err:
            return f"{out}\n({err})"
        return out or err or "(no output)"

    def steam_launch_option(self) -> str:
        return f"{self.proton_helper_path} %command%"
