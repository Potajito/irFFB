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


def clean_device_name(name: str) -> str:
    """Deduplicate repeated manufacturer prefixes from Linux kernel evdev names.

    Linux kernel hid-core often prepends the USB vendor string to product names that
    already include the vendor, producing strings like 'Thrustmaster Thrustmaster TS-PC'
    or 'Logitech Logitech G29'. This function strips the redundant duplicate.
    """
    if not name:
        return ""
    words = name.strip().split()
    if len(words) >= 2 and words[0].lower() == words[1].lower():
        words = words[1:]
    elif len(words) >= 4 and [w.lower() for w in words[0:2]] == [w.lower() for w in words[2:4]]:
        words = words[2:]
    return " ".join(words)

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


def render_winehub_service(
    winehub_bin: str | Path,
    wine2linux_bin: str | Path | None = None,
    prefix_path: str | Path | None = None,
) -> str:
    env_line = f"Environment=WINECARTE_WINE2LINUX_EXE={wine2linux_bin}\n" if wine2linux_bin else ""
    prefix_arg = f" --prefix {prefix_path}" if prefix_path else ""
    return (
        "[Unit]\n"
        "Description=Winehub Sim Racing Telemetry Bridge Daemon\n"
        "After=graphical-session.target\n\n"
        "[Service]\n"
        "Type=simple\n"
        f"{env_line}"
        f"ExecStart={winehub_bin}{prefix_arg}\n"
        "Restart=on-failure\n"
        "RestartSec=3\n\n"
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
class WinehubStatus:
    winehub_installed: bool
    winehub_bin: Path | None
    wine2linux_bin: Path | None
    service_installed: bool
    service_enabled: bool
    service_active: bool
    process_running: bool
    systemctl_available: bool
    service_path: Path
    detected_prefix: Path | None
    running_source: str  # "simhub", "systemd", "process", "none"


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
        winehub_bin_path: Path | None = None,
        wine2linux_bin_path: Path | None = None,
        wine_prefix_path: Path | None = None,
        runner: CommandRunner = default_command_runner,
    ) -> None:
        self._home = home_dir or Path.home()
        xdg_cfg = os.environ.get("XDG_CONFIG_HOME")
        self._config_dir = config_dir or (Path(xdg_cfg) if xdg_cfg else self._home / ".config")
        self._udev_rule_path = udev_rule_path
        self._uinput_dev_path = uinput_dev_path
        self._sys_input_dir = sys_input_dir
        self._winehub_bin_override = winehub_bin_path
        self._wine2linux_bin_override = wine2linux_bin_path
        self._wine_prefix_override = wine_prefix_path
        self._runner = runner

    @property
    def systemd_service_path(self) -> Path:
        return self._config_dir / "systemd" / "user" / "irffbd.service"

    @property
    def winehub_service_path(self) -> Path:
        return self._config_dir / "systemd" / "user" / "winehub.service"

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

    # ---- Winehub telemetry bridge (systemd --user) ----

    def detect_winehub_bin(self) -> Path | None:
        if self._winehub_bin_override is not None:
            return self._winehub_bin_override if self._winehub_bin_override.is_file() else None

        candidates: list[Path] = []
        which_bin = shutil.which("winehub")
        if which_bin:
            candidates.append(Path(which_bin))
        candidates.extend([
            self._home / ".local" / "bin" / "winehub",
            self._home / "linux-simracing-utils" / "bin" / "winehub",
            Path("/home/pablo/.local/bin/winehub"),
            Path("/home/pablo/linux-simracing-utils/bin/winehub"),
        ])
        for cand in candidates:
            if cand.is_file() and os.access(cand, os.X_OK):
                return cand
        return None

    def detect_wine2linux_bin(self, winehub_bin: Path | None = None) -> Path | None:
        if self._wine2linux_bin_override is not None:
            return self._wine2linux_bin_override if self._wine2linux_bin_override.is_file() else None

        candidates: list[Path] = []
        env_exe = os.environ.get("WINECARTE_WINE2LINUX_EXE", "").strip()
        if env_exe:
            candidates.append(Path(env_exe))
        if winehub_bin is not None:
            candidates.append(winehub_bin.parent / "wine2linux.exe")
        candidates.extend([
            self._home / ".local" / "bin" / "wine2linux.exe",
            self._home / "linux-simracing-utils" / "bin" / "wine2linux.exe",
            Path("/home/pablo/.local/bin/wine2linux.exe"),
            Path("/home/pablo/linux-simracing-utils/bin/wine2linux.exe"),
        ])
        for cand in candidates:
            if cand.is_file():
                return cand
        return None

    def detect_wine_prefix(self) -> Path | None:
        if self._wine_prefix_override is not None:
            return self._wine_prefix_override

        env_pfx = os.environ.get("WINEPREFIX", "").strip()
        if env_pfx and Path(env_pfx).is_dir():
            return Path(env_pfx)

        candidates = [
            self._home / "linux-simracing-utils" / "pfx",
            Path("/home/pablo/linux-simracing-utils/pfx"),
            Path("/var/home/pablo/linux-simracing-utils/pfx"),
            self._home / ".wine",
        ]
        for cand in candidates:
            if cand.is_dir():
                return cand

        if (self._home / "linux-simracing-utils").is_dir():
            return self._home / "linux-simracing-utils" / "pfx"
        return self._home / ".wine"

    def is_winehub_running(self) -> tuple[bool, str]:
        """Check if winehub is running.

        Returns (is_running, source: 'systemd'|'simhub'|'process'|'none').
        """
        if shutil.which("systemctl") is not None:
            res = self._runner(["systemctl", "--user", "is-active", "winehub.service"])
            if res.returncode == 0:
                return True, "systemd"

        pidfile = self._home / "linux-simracing-utils" / "pfx" / "winehub.pid"
        if pidfile.is_file():
            try:
                pid_str = pidfile.read_text(encoding="utf-8").strip()
                if pid_str and Path(f"/proc/{pid_str}").is_dir():
                    return True, "simhub"
            except Exception:
                pass

        if shutil.which("pgrep") is not None:
            res = self._runner(["pgrep", "-x", "winehub"])
            if res.returncode == 0:
                if pidfile.is_file():
                    return True, "simhub"
                return True, "process"

        return False, "none"

    def get_winehub_status(self) -> WinehubStatus:
        svc_path = self.winehub_service_path
        installed = svc_path.is_file()
        systemctl_ok = shutil.which("systemctl") is not None
        service_enabled = False
        service_active = False

        if installed and systemctl_ok:
            en_res = self._runner(["systemctl", "--user", "is-enabled", "winehub.service"])
            service_enabled = en_res.returncode == 0
            act_res = self._runner(["systemctl", "--user", "is-active", "winehub.service"])
            service_active = act_res.returncode == 0

        running, running_source = self.is_winehub_running()
        wh_bin = self.detect_winehub_bin()
        w2l_bin = self.detect_wine2linux_bin(wh_bin)
        pfx = self.detect_wine_prefix()

        return WinehubStatus(
            winehub_installed=wh_bin is not None,
            winehub_bin=wh_bin,
            wine2linux_bin=w2l_bin,
            service_installed=installed,
            service_enabled=service_enabled,
            service_active=service_active,
            process_running=running,
            systemctl_available=systemctl_ok,
            service_path=svc_path,
            detected_prefix=pfx,
            running_source=running_source,
        )

    def install_winehub_service(
        self,
        winehub_bin: Path | None = None,
        wine2linux_bin: Path | None = None,
        prefix: Path | None = None,
    ) -> ActionResult:
        if shutil.which("systemctl") is None:
            return ActionResult(False, "systemctl not found on this system.")

        wh = winehub_bin or self.detect_winehub_bin()
        if wh is None:
            return ActionResult(
                False,
                "winehub binary not found. Install Winecarte or linux-simracing-utils first.",
            )

        w2l = wine2linux_bin or self.detect_wine2linux_bin(wh)
        pfx = prefix or self.detect_wine_prefix()
        if pfx is not None:
            pfx.mkdir(parents=True, exist_ok=True)

        svc_path = self.winehub_service_path
        svc_path.parent.mkdir(parents=True, exist_ok=True)
        svc_path.write_text(render_winehub_service(wh, w2l, pfx), encoding="utf-8")

        for cmd in (
            ["systemctl", "--user", "daemon-reload"],
            ["systemctl", "--user", "enable", "--now", "winehub.service"],
        ):
            res = self._runner(cmd)
            if res.returncode != 0:
                err = (res.stderr or res.stdout or "systemctl failed").strip()
                return ActionResult(False, f"Service file written, but '{' '.join(cmd)}' failed: {err}")

        return ActionResult(True, f"Installed, enabled, and started {svc_path}.")

    def toggle_winehub_service(self, start: bool) -> ActionResult:
        if shutil.which("systemctl") is None:
            return ActionResult(False, "systemctl not found on this system.")
        action = "start" if start else "stop"
        res = self._runner(["systemctl", "--user", action, "winehub.service"])
        if res.returncode != 0:
            err = (res.stderr or res.stdout or f"systemctl {action} failed").strip()
            return ActionResult(False, err)
        return ActionResult(True, f"winehub.service {action}ed.")

    def remove_winehub_service(self) -> ActionResult:
        svc_path = self.winehub_service_path
        if shutil.which("systemctl") is not None:
            self._runner(["systemctl", "--user", "disable", "--now", "winehub.service"])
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
