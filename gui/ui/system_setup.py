"""GUI dialog for reversible Linux system integration setup."""

from __future__ import annotations

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QApplication,
    QDialog,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QRadioButton,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from system_integration import ActionResult, SystemIntegrationManager, clean_device_name


class IracingGuideDialog(QDialog):
    """Detailed in-game setup and tuning guide for irFFB Direct Filter mode."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setWindowTitle("iRacing In-Game Settings & irFFB Tuning Guide")
        self.resize(700, 560)
        self.setMinimumSize(560, 420)
        if parent is not None and parent.styleSheet():
            self.setStyleSheet(parent.styleSheet())
        else:
            from ui.main_window import DARK_STYLESHEET
            self.setStyleSheet(DARK_STYLESHEET)

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 16, 16, 16)
        root.setSpacing(12)

        header = QHBoxLayout()
        title = QLabel("iRacing In-Game Settings (Direct Filter Mode)", self)
        title.setObjectName("sectionTitle")
        pill = QLabel("FFB Enabled", self)
        pill.setObjectName("pillOk")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(pill)
        root.addLayout(header)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        scroll.setStyleSheet("QScrollArea { background: transparent; border: none; }")

        content = QWidget()
        content.setStyleSheet("background: transparent;")
        c_layout = QVBoxLayout(content)
        c_layout.setContentsMargins(0, 0, 8, 0)
        c_layout.setSpacing(12)

        guide_html = """
<div style="font-size: 13px; line-height: 1.5; color: #e2e8f0;">
<h3 style="color: #4ade80; margin-top: 0;">1. Required iRacing FFB Settings</h3>
<table border="1" cellpadding="6" cellspacing="0" style="border-collapse: collapse; border-color: #28303d; width: 100%;">
<tr style="background-color: #1a1f27; color: #94a3b8;">
  <th align="left">Option</th>
  <th align="left">Recommended Value</th>
  <th align="left">Why It Matters</th>
</tr>
<tr>
  <td><b>Enable Force Feedback</b></td>
  <td style="color: #4ade80; font-weight: bold;">[x] Checked</td>
  <td><b>Required.</b> iRacing sends 60 Hz rack forces to the virtual wheel. irFFB intercepts this stream.</td>
</tr>
<tr>
  <td><b>Linear Mode</b></td>
  <td style="color: #4ade80; font-weight: bold;">[x] Checked</td>
  <td><b>Required.</b> Output genuine 1:1 steering rack forces without artificial non-linear curves.</td>
</tr>
<tr>
  <td><b>Wheel Force (Nm)</b></td>
  <td style="color: #4ade80; font-weight: bold;">Belt: 4–8 Nm<br>DD: 8–25+ Nm</td>
  <td>Set to your physical wheel's peak motor torque. Prevents iRacing auto-scaler distortion.</td>
</tr>
<tr>
  <td><b>Strength / Max Force</b></td>
  <td style="color: #4ade80; font-weight: bold;">Belt: 10–20 Nm | DD: 20–50 Nm</td>
  <td>Click "Strength" text to toggle "Max Force". Gives headroom so iRacing rack forces don't clip early.</td>
</tr>
<tr>
  <td><b>Intensity</b></td>
  <td style="color: #94a3b8;">Disabled</td>
  <td>Only active in non-linear mode; automatically ignored with Linear Mode checked.</td>
</tr>
<tr>
  <td><b>Smoothing</b></td>
  <td style="color: #4ade80; font-weight: bold;">0% (Disabled)</td>
  <td>irFFB's 12-tap FIR filter upsamples to 720 Hz smoothly with zero lag. In-game smoothing adds latency.</td>
</tr>
<tr>
  <td><b>Damping</b></td>
  <td style="color: #4ade80; font-weight: bold;">0% (Disabled)</td>
  <td>Disable in iRacing. Use irFFB's Damping slider for real-time 720 Hz angular velocity friction.</td>
</tr>
<tr>
  <td><b>Min Force</b></td>
  <td style="color: #4ade80; font-weight: bold;">0.0% (Disabled)</td>
  <td>Disable in iRacing. Use irFFB's Min Force slider to eliminate wheel center deadzone cleanly.</td>
</tr>
</table>

<h3 style="color: #4ade80; margin-top: 16px;">2. How irFFB Direct Filter Mode Works (Zero-Telemetry Kernel Pipeline)</h3>
<p>
  • <b>Kernel-Level DirectInput Interception (Works 100% Without Winecarte):</b> When running in Direct Filter mode, irFFB intercepts iRacing's native 60 Hz DirectInput steering rack force commands directly through the Linux kernel (<code>/dev/uinput</code>) with <b>zero latency</b>. It does <b>NOT</b> require Winecarte, SimHub, or any telemetry bridge for core force feedback, linear scaling, min force, or max force.
</p>
<p>
  • <b>12-Tap FIR Upsampling (720 Hz):</b> The incoming 60 Hz rack force stream is smoothly upsampled to <b>720 Hz</b> (1,380 µs cadence) via an internal 12-tap FIR filter running directly in <code>irffbd</code>, outputting straight to your physical wheel over Linux <code>evdev</code> (<code>ioctl(EVIOCSFF)</code>).
</p>
<p>
  • <b>Optional Telemetry Augmentation (Winecarte / SimHub):</b> Telemetry mirrored to <code>/dev/shm/irsdk_mirror</code> is only used to augment the force curve with extra physical cues: Seat-of-Pants (SOP) oversteer yaw acceleration, suspension bump textures (<code>use360</code>), and understeer grip attenuation. If telemetry is not active, Direct Filter mode continues delivering ultra-responsive, silky-smooth 720 Hz steering rack FFB without interruption.
</p>

<h3 style="color: #4ade80; margin-top: 16px;">3. Tuning Sliders in irFFB (Wheel-Dependent Ballpark Values)</h3>
<p>
  • <b>Max Force:</b> Your primary overall strength control. <i>Lower number = heavier force; higher number = lighter force</i>.<br>
  &nbsp;&nbsp;– <b>Belt-driven wheels:</b> ~30–45 Nm (keeps rack forces lively within motor capacity)<br>
  &nbsp;&nbsp;– <b>Direct Drive wheels:</b> ~45–65+ Nm (allows massive dynamic range without clipping). Tune per car.
</p>
<p>
  • <b>Min Force:</b> Boosts small forces around center to overcome motor/belt mechanical friction and deadzone.<br>
  &nbsp;&nbsp;– <b>Belt-driven wheels:</b> ~1.0%–5.0% (eliminates center deadband cleanly)<br>
  &nbsp;&nbsp;– <b>Direct Drive wheels:</b> <b>0.0%</b> (DD motors have no deadzone; keep at 0.0% to prevent center oscillation).
</p>
<p>
  • <b>Damping:</b> 720 Hz dynamic wheel speed damping to stabilize high-speed hands-off oscillations.<br>
  &nbsp;&nbsp;– <b>Belt-driven wheels:</b> 0.0%–5.0% (belts naturally provide physical mechanical damping)<br>
  &nbsp;&nbsp;– <b>Direct Drive wheels:</b> 5.0%–15.0% (stabilizes lightweight, low-friction direct drive motors on straights).
</p>
<p>
  • <b>Seat of Pants (SOP):</b> Adds counter-steering force when the rear steps out into an oversteer slide (recommended: 30%–60% for all wheel types).
</p>
<p>
  • <b>Bumps (use360):</b> Injects curb and road textures derived from suspension deflection telemetry (recommended: 50%–80% on belt; 40%–70% on DD).
</p>
<p>
  • <b>Understeer:</b> Reduces wheel weight when front tires push past optimal grip slip angle (recommended: 0%–30%).
</p>

<h3 style="color: #4ade80; margin-top: 16px;">4. Wheel-Dependent Baseline Quick Reference</h3>
<table border="1" cellpadding="6" cellspacing="0" style="border-collapse: collapse; border-color: #28303d; width: 100%;">
<tr style="background-color: #1a1f27; color: #94a3b8;">
  <th align="left">Setting</th>
  <th align="left">Belt-Driven Wheels (e.g. T300, TX, TS-PC, CSW)</th>
  <th align="left">Direct Drive Wheels (e.g. CSL DD, Moza, Simucube)</th>
</tr>
<tr>
  <td><b>iRacing Wheel Force</b></td>
  <td style="color: #38bdf8;">Peak motor rating (~4–8 Nm)</td>
  <td style="color: #38bdf8;">Peak motor rating (~8–25+ Nm)</td>
</tr>
<tr>
  <td><b>irFFB Max Force</b></td>
  <td>30–45 Nm</td>
  <td>45–65+ Nm</td>
</tr>
<tr>
  <td><b>irFFB Min Force</b></td>
  <td style="color: #fbbf24;">1.0%–5.0%</td>
  <td style="color: #4ade80;">0.0% (Always 0% on DD)</td>
</tr>
<tr>
  <td><b>irFFB Damping</b></td>
  <td>0.0%–5.0%</td>
  <td style="color: #38bdf8;">5.0%–15.0%</td>
</tr>
<tr>
  <td><b>irFFB Bumps</b></td>
  <td>50%–80%</td>
  <td>40%–70%</td>
</tr>
<tr>
  <td><b>irFFB SOP</b></td>
  <td>30%–60%</td>
  <td>30%–60%</td>
</tr>
</table>
</div>
"""
        text_label = QLabel(guide_html, content)
        text_label.setWordWrap(True)
        text_label.setTextFormat(Qt.TextFormat.RichText)
        text_label.setOpenExternalLinks(True)
        c_layout.addWidget(text_label)

        scroll.setWidget(content)
        root.addWidget(scroll, 1)

        footer = QHBoxLayout()
        close_btn = QPushButton("Close", self)
        close_btn.setObjectName("secondaryButton")
        close_btn.setMinimumWidth(80)
        close_btn.clicked.connect(self.accept)

        footer.addStretch(1)
        footer.addWidget(close_btn)
        root.addLayout(footer)


class SystemSetupDialog(QDialog):
    """Reversible GUI setup for udev, systemd --user, Proton device hiding, and iRacing settings."""

    def __init__(
        self,
        manager: SystemIntegrationManager | None = None,
        active_physical_wheel: str = "",
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._mgr = manager or SystemIntegrationManager()
        self._active_physical_wheel = active_physical_wheel.strip()

        self.setWindowTitle("Linux System Setup — irFFB")
        self.resize(760, 700)
        self.setMinimumSize(560, 440)
        if parent is not None and parent.styleSheet():
            self.setStyleSheet(parent.styleSheet())
        else:
            from ui.main_window import DARK_STYLESHEET
            self.setStyleSheet(DARK_STYLESHEET)

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 16, 16, 16)
        root.setSpacing(12)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        scroll.setStyleSheet("QScrollArea { background: transparent; border: none; }")

        scroll_widget = QWidget()
        scroll_widget.setStyleSheet("background: transparent;")
        scroll_layout = QVBoxLayout(scroll_widget)
        scroll_layout.setContentsMargins(0, 0, 8, 0)
        scroll_layout.setSpacing(12)

        intro = QLabel(
            "Configure non-root /dev/uinput access, background daemon autostart, "
            "Proton physical wheel hiding, and recommended in-game iRacing settings. "
            "Every system configuration change is reversible.<br><br>"
            "<b>Note:</b> <i>Direct Filter 720 Hz works 100% without Winecarte or telemetry.</i> "
            "iRacing's 60 Hz DirectInput forces are intercepted via <code>/dev/uinput</code> and upsampled to "
            "720 Hz natively in the daemon. Winecarte/winehub is only required if you want supplementary "
            "telemetry effects (Seat-of-Pants, bumps, understeer) or Marvin Predictive Mode.",
            self,
        )
        intro.setObjectName("mutedLabel")
        intro.setTextFormat(Qt.TextFormat.RichText)
        intro.setWordWrap(True)
        scroll_layout.addWidget(intro)

        scroll_layout.addWidget(self._build_udev_card())
        scroll_layout.addWidget(self._build_systemd_card())
        scroll_layout.addWidget(self._build_winehub_card())
        scroll_layout.addWidget(self._build_proton_card())
        scroll_layout.addWidget(self._build_iracing_settings_card())

        scroll.setWidget(scroll_widget)
        root.addWidget(scroll, 1)

        footer = QHBoxLayout()
        self._feedback_label = QLabel("", self)
        self._feedback_label.setObjectName("mutedLabel")
        self._feedback_label.setWordWrap(True)

        self._refresh_btn = QPushButton("Refresh", self)
        self._refresh_btn.setObjectName("secondaryButton")
        self._refresh_btn.setMinimumWidth(80)
        self._refresh_btn.clicked.connect(self.refresh_status)

        self._close_btn = QPushButton("Close", self)
        self._close_btn.setObjectName("secondaryButton")
        self._close_btn.setMinimumWidth(80)
        self._close_btn.clicked.connect(self.accept)

        footer.addWidget(self._feedback_label, 1)
        footer.addWidget(self._refresh_btn)
        footer.addWidget(self._close_btn)
        root.addLayout(footer)

        self.refresh_status()

    def _build_udev_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(6)

        header = QHBoxLayout()
        title = QLabel("1. /dev/uinput Permissions (udev)", card)
        title.setObjectName("sectionTitle")
        self._udev_pill = QLabel("Checking...", card)
        self._udev_pill.setObjectName("pillOff")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._udev_pill)
        layout.addLayout(header)

        desc = QLabel(
            "Installs /etc/udev/rules.d/99-irffb-uinput.rules (via pkexec) so non-root users "
            "can run irffbd without manual chmod.",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        btns = QHBoxLayout()
        self._udev_install_btn = QPushButton("Install udev Rule", card)
        self._udev_install_btn.setObjectName("secondaryButton")
        self._udev_install_btn.clicked.connect(self._on_install_udev)

        self._udev_remove_btn = QPushButton("Remove udev Rule", card)
        self._udev_remove_btn.setObjectName("secondaryButton")
        self._udev_remove_btn.clicked.connect(self._on_remove_udev)

        btns.addWidget(self._udev_install_btn)
        btns.addWidget(self._udev_remove_btn)
        btns.addStretch(1)
        layout.addLayout(btns)
        return card

    def _build_systemd_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(6)

        header = QHBoxLayout()
        title = QLabel("2. irFFB 720 Hz Daemon (irffbd.service)", card)
        title.setObjectName("sectionTitle")
        self._systemd_pill = QLabel("Checking...", card)
        self._systemd_pill.setObjectName("pillOff")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._systemd_pill)
        layout.addLayout(header)

        self._systemd_exec_label = QLabel("", card)
        self._systemd_exec_label.setObjectName("monoMuted")
        self._systemd_exec_label.setWordWrap(True)
        layout.addWidget(self._systemd_exec_label)

        btns = QHBoxLayout()
        self._systemd_install_btn = QPushButton("Install & Start Service", card)
        self._systemd_install_btn.setObjectName("secondaryButton")
        self._systemd_install_btn.clicked.connect(self._on_install_systemd)

        self._systemd_toggle_btn = QPushButton("Start", card)
        self._systemd_toggle_btn.setObjectName("secondaryButton")
        self._systemd_toggle_btn.clicked.connect(self._on_toggle_systemd)

        self._systemd_remove_btn = QPushButton("Uninstall Service", card)
        self._systemd_remove_btn.setObjectName("secondaryButton")
        self._systemd_remove_btn.clicked.connect(self._on_remove_systemd)

        btns.addWidget(self._systemd_install_btn)
        btns.addWidget(self._systemd_toggle_btn)
        btns.addWidget(self._systemd_remove_btn)
        btns.addStretch(1)
        layout.addLayout(btns)
        return card

    def _build_winehub_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(6)

        header = QHBoxLayout()
        title = QLabel("3. Winehub Telemetry Bridge (winehub.service)", card)
        title.setObjectName("sectionTitle")
        self._winehub_pill = QLabel("Checking...", card)
        self._winehub_pill.setObjectName("pillOff")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._winehub_pill)
        layout.addLayout(header)

        desc = QLabel(
            "<b>Direct Filter 720 Hz works completely without Winecarte:</b> Baseline steering rack forces, "
            "linear torque scaling, and 720 Hz FIR upsampling are intercepted directly from Proton "
            "via /dev/uinput at the Linux kernel level with zero delay.<br><br>"
            "<b>Why Winecarte / winehub is used:</b> iRacing (under Proton) writes live telemetry into Windows "
            "named shared memory. <b>winehub</b> mirrors iRacing telemetry to <code>/dev/shm/irsdk_mirror</code> "
            "so irFFB can inject Seat-of-Pants (SOP) oversteer cues, suspension bump textures (use360), "
            "understeer grip falloff, or drive Marvin Predictive Mode.<br>"
            "<i>Note: If you launch SimHub via linux-simracing-utils, SimHub already runs winehub while open. "
            "This background service is only required if you want telemetry cues while racing without SimHub running.</i>",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        self._winehub_paths_label = QLabel("", card)
        self._winehub_paths_label.setObjectName("monoMuted")
        self._winehub_paths_label.setWordWrap(True)
        layout.addWidget(self._winehub_paths_label)

        btns = QHBoxLayout()
        self._winehub_install_btn = QPushButton("Install & Start Service", card)
        self._winehub_install_btn.setObjectName("secondaryButton")
        self._winehub_install_btn.clicked.connect(self._on_install_winehub)

        self._winehub_toggle_btn = QPushButton("Start Service", card)
        self._winehub_toggle_btn.setObjectName("secondaryButton")
        self._winehub_toggle_btn.clicked.connect(self._on_toggle_winehub)

        self._winehub_remove_btn = QPushButton("Uninstall Service", card)
        self._winehub_remove_btn.setObjectName("secondaryButton")
        self._winehub_remove_btn.clicked.connect(self._on_remove_winehub)

        btns.addWidget(self._winehub_install_btn)
        btns.addWidget(self._winehub_toggle_btn)
        btns.addWidget(self._winehub_remove_btn)
        btns.addStretch(1)
        layout.addLayout(btns)
        return card

    def _build_proton_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(8)

        header = QHBoxLayout()
        title = QLabel("4. Proton / Wine Device Hiding (SDL_JOYSTICK_DEVICE)", card)
        title.setObjectName("sectionTitle")
        self._proton_pill = QLabel("Checking...", card)
        self._proton_pill.setObjectName("pillOff")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._proton_pill)
        layout.addLayout(header)

        desc = QLabel(
            "Hides your physical wheel from iRacing under Proton so only the irFFB Virtual Wheel "
            "receives 60 Hz FFB (prevents double-FFB). Installs ~/.local/bin/irffb-proton.",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        mode_box = QVBoxLayout()
        mode_box.setSpacing(4)
        self._hide_selected_rb = QRadioButton("Hide checked physical wheel(s) (keep pedals/shifters)", card)
        self._virtual_only_rb = QRadioButton("Virtual wheel only (hide all other controllers)", card)
        self._hide_selected_rb.setChecked(True)
        self._hide_selected_rb.toggled.connect(self._on_proton_mode_toggled)
        mode_box.addWidget(self._hide_selected_rb)
        mode_box.addWidget(self._virtual_only_rb)
        layout.addLayout(mode_box)

        self._device_list = QListWidget(card)
        self._device_list.setMaximumHeight(110)
        self._device_list.setStyleSheet(
            "QListWidget { background-color: #0f1318; color: #e2e8f0; border: 1px solid #28303d; border-radius: 6px; }"
        )
        layout.addWidget(self._device_list)

        launch_row = QHBoxLayout()
        launch_lbl = QLabel("Steam Launch Option:", card)
        launch_lbl.setObjectName("mutedLabel")
        self._launch_edit = QLineEdit(self._mgr.steam_launch_option(), card)
        self._launch_edit.setReadOnly(True)
        self._launch_edit.setStyleSheet(
            "QLineEdit { background-color: #0f1318; color: #f8fafc; border: 1px solid #28303d; "
            "border-radius: 6px; padding: 4px 8px; font-family: monospace; }"
        )
        self._copy_btn = QPushButton("Copy", card)
        self._copy_btn.setObjectName("secondaryButton")
        self._copy_btn.clicked.connect(self._on_copy_launch)
        launch_row.addWidget(launch_lbl)
        launch_row.addWidget(self._launch_edit, 1)
        launch_row.addWidget(self._copy_btn)
        layout.addLayout(launch_row)

        btns_row1 = QHBoxLayout()
        btns_row1.setSpacing(8)
        self._proton_install_btn = QPushButton("Install / Update Helper", card)
        self._proton_install_btn.setObjectName("secondaryButton")
        self._proton_install_btn.clicked.connect(self._on_install_proton)

        self._proton_remove_btn = QPushButton("Remove Helper & Config", card)
        self._proton_remove_btn.setObjectName("secondaryButton")
        self._proton_remove_btn.clicked.connect(self._on_remove_proton)

        btns_row1.addWidget(self._proton_install_btn)
        btns_row1.addWidget(self._proton_remove_btn)
        btns_row1.addStretch(1)
        layout.addLayout(btns_row1)

        btns_row2 = QHBoxLayout()
        btns_row2.setSpacing(8)
        self._proton_preview_btn = QPushButton("Preview SDL_JOYSTICK_DEVICE", card)
        self._proton_preview_btn.setObjectName("secondaryButton")
        self._proton_preview_btn.clicked.connect(self._on_preview_proton)

        btns_row2.addWidget(self._proton_preview_btn)
        btns_row2.addStretch(1)
        layout.addLayout(btns_row2)

        self._preview_label = QLabel("", card)
        self._preview_label.setObjectName("monoMuted")
        self._preview_label.setWordWrap(True)
        layout.addWidget(self._preview_label)
        return card

    def _build_iracing_settings_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(8)

        header = QHBoxLayout()
        title = QLabel("5. iRacing Settings Guide (Direct Filter Mode)", card)
        title.setObjectName("sectionTitle")
        pill = QLabel("FFB Enabled", card)
        pill.setObjectName("pillOk")
        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(pill)
        layout.addLayout(header)

        desc = QLabel(
            "Because irFFB operates in Direct Filter mode, Force Feedback MUST be enabled in iRacing. "
            "Configure iRacing's options as shown below to avoid double-filtering, clipping, or deadzone conflicts:",
            card,
        )
        desc.setObjectName("mutedLabel")
        desc.setWordWrap(True)
        layout.addWidget(desc)

        grid_frame = QFrame(card)
        grid_frame.setStyleSheet(
            "QFrame { background-color: #0f1318; border: 1px solid #28303d; border-radius: 6px; padding: 4px; }"
        )
        grid_layout = QGridLayout(grid_frame)
        grid_layout.setContentsMargins(8, 8, 8, 8)
        grid_layout.setSpacing(6)
        grid_layout.setColumnStretch(0, 0)
        grid_layout.setColumnStretch(1, 0)
        grid_layout.setColumnStretch(2, 1)

        rows = [
            ("Enable Force Feedback", "Checked [✓]", "Required: iRacing sends 60 Hz rack forces to irFFB Virtual Wheel"),
            ("Linear Mode", "Checked [✓]", "Required: Output genuine 1:1 linear steering rack physics"),
            ("Wheel Force (Nm)", "Belt: 4–8 Nm | DD: 8–25 Nm", "Set to your physical wheel's peak motor torque (prevents auto-scaler distortion)"),
            ("Strength / Max Force", "Belt: 35–45 Nm | DD: 45–65 Nm", "Click 'Strength' to toggle 'Max Force'. Sets headroom before iRacing clips"),
            ("Intensity", "Disabled", "Only active in non-linear mode; automatically ignored with Linear Mode checked"),
            ("Smoothing", "0% (Disabled)", "irFFB's 720 Hz FIR filter handles smoothing; in-game smoothing causes lag"),
            ("Damping", "0% (Disabled)", "Disable in-game; use irFFB Damping slider (Belt: 0–5%, DD: 5–15%)"),
            ("Min Force", "0.0% (Disabled)", "Disable in-game; use irFFB Min Force slider (Belt: 1–5%, DD: 0%)"),
        ]

        for i, (setting, val, explanation) in enumerate(rows):
            lbl_name = QLabel(f"<b>{setting}</b>", grid_frame)
            lbl_name.setStyleSheet("color: #e2e8f0; font-size: 12px;")
            lbl_val = QLabel(val, grid_frame)
            lbl_val.setStyleSheet("color: #4ade80; font-weight: 700; font-size: 12px;")
            lbl_exp = QLabel(explanation, grid_frame)
            lbl_exp.setStyleSheet("color: #94a3b8; font-size: 11px;")
            lbl_exp.setWordWrap(True)

            grid_layout.addWidget(lbl_name, i, 0)
            grid_layout.addWidget(lbl_val, i, 1)
            grid_layout.addWidget(lbl_exp, i, 2)

        layout.addWidget(grid_frame)

        btn_row = QHBoxLayout()
        self._iracing_guide_btn = QPushButton("Open Full Tuning Guide...", card)
        self._iracing_guide_btn.setObjectName("secondaryButton")
        self._iracing_guide_btn.clicked.connect(self._on_show_iracing_guide)
        btn_row.addWidget(self._iracing_guide_btn)
        btn_row.addStretch(1)
        layout.addLayout(btn_row)

        return card

    def _on_show_iracing_guide(self) -> None:
        dlg = IracingGuideDialog(self)
        dlg.exec()

    @staticmethod
    def _set_pill(label: QLabel, text: str, object_name: str) -> None:
        if label.objectName() != object_name:
            label.setObjectName(object_name)
            label.style().unpolish(label)
            label.style().polish(label)
        label.setText(text)

    def refresh_status(self) -> None:
        udev = self._mgr.get_udev_status()
        if udev.uinput_rw and udev.rule_installed:
            self._set_pill(self._udev_pill, "Rule Installed • /dev/uinput OK", "pillOk")
        elif udev.uinput_rw:
            self._set_pill(self._udev_pill, "/dev/uinput OK (no rule file)", "pillWarn")
        elif udev.rule_installed:
            self._set_pill(self._udev_pill, "Rule Installed (replug/relogin)", "pillWarn")
        else:
            self._set_pill(self._udev_pill, "Not Configured", "pillWarn")
        self._udev_install_btn.setEnabled(not udev.rule_installed)
        self._udev_remove_btn.setEnabled(udev.rule_installed)

        sd = self._mgr.get_systemd_status()
        self._systemd_exec_label.setText(f"ExecStart={sd.exec_start}")
        if sd.service_installed and sd.active:
            self._set_pill(self._systemd_pill, "Running (Enabled)" if sd.enabled else "Running", "pillOk")
            self._systemd_toggle_btn.setText("Stop")
        elif sd.service_installed:
            self._set_pill(self._systemd_pill, "Stopped (Installed)", "pillWarn")
            self._systemd_toggle_btn.setText("Start")
        else:
            self._set_pill(self._systemd_pill, "Not Installed", "pillOff")
            self._systemd_toggle_btn.setText("Start")
        self._systemd_toggle_btn.setEnabled(sd.service_installed and sd.systemctl_available)
        self._systemd_remove_btn.setEnabled(sd.service_installed)
        self._systemd_install_btn.setEnabled(sd.systemctl_available)

        wh = self._mgr.get_winehub_status()
        bin_desc = f"winehub: {wh.winehub_bin or 'NOT FOUND (install Winecarte or linux-simracing-utils)'}"
        pfx_desc = f"prefix: {wh.detected_prefix or 'none'}"
        w2l_desc = f"wine2linux: {wh.wine2linux_bin or 'none'}"
        self._winehub_paths_label.setText(f"{bin_desc}\n{w2l_desc} • {pfx_desc}")

        if wh.service_active:
            self._set_pill(self._winehub_pill, "Running (systemd service)", "pillOk")
            self._winehub_toggle_btn.setText("Stop Service")
        elif wh.process_running:
            label = "Running (via SimHub)" if wh.running_source == "simhub" else "Running (active process)"
            self._set_pill(self._winehub_pill, label, "pillOk")
            self._winehub_toggle_btn.setText("Stop Service" if wh.service_installed else "Start Service")
        elif wh.service_installed:
            self._set_pill(self._winehub_pill, "Stopped (Installed)", "pillWarn")
            self._winehub_toggle_btn.setText("Start Service")
        else:
            self._set_pill(self._winehub_pill, "Not Running", "pillWarn")
            self._winehub_toggle_btn.setText("Start Service")

        self._winehub_install_btn.setEnabled(
            wh.winehub_installed and wh.systemctl_available and not wh.service_installed
        )
        self._winehub_toggle_btn.setEnabled(wh.service_installed and wh.systemctl_available)
        self._winehub_remove_btn.setEnabled(wh.service_installed)

        proton = self._mgr.get_proton_status()
        if proton.helper_installed:
            vnode = proton.virtual_wheel_node or "virtual offline"
            self._set_pill(self._proton_pill, f"Installed ({vnode})", "pillOk")
        else:
            self._set_pill(self._proton_pill, "Not Installed", "pillOff")
        self._proton_remove_btn.setEnabled(proton.helper_installed or proton.config_path.exists())

        self._virtual_only_rb.setChecked(proton.virtual_only)
        self._hide_selected_rb.setChecked(not proton.virtual_only)
        self._populate_device_list(proton.hidden_names)

    def _populate_device_list(self, configured_hidden: tuple[str, ...]) -> None:
        self._device_list.clear()
        devices = self._mgr.list_input_devices()
        hidden_lower = {h.lower() for h in configured_hidden}

        for dev in devices:
            if dev.is_virtual:
                continue
            clean_name = clean_device_name(dev.name)
            item = QListWidgetItem(f"{clean_name}  ({dev.event_node})")
            item.setData(Qt.ItemDataRole.UserRole, dev.name)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            should_check = (
                dev.name.lower() in hidden_lower
                or clean_name.lower() in hidden_lower
                or (
                    not configured_hidden
                    and self._active_physical_wheel
                    and (
                        dev.name.lower() == self._active_physical_wheel.lower()
                        or clean_name.lower() == self._active_physical_wheel.lower()
                    )
                )
            )
            item.setCheckState(Qt.CheckState.Checked if should_check else Qt.CheckState.Unchecked)
            self._device_list.addItem(item)

        if self._device_list.count() == 0:
            placeholder = QListWidgetItem("No physical joystick/wheel devices detected in /sys/class/input")
            placeholder.setFlags(Qt.ItemFlag.NoItemFlags)
            self._device_list.addItem(placeholder)

    def _on_proton_mode_toggled(self) -> None:
        self._device_list.setEnabled(self._hide_selected_rb.isChecked())

    def _apply_result(self, result: ActionResult) -> None:
        self._feedback_label.setText(result.message)
        self.refresh_status()

    def _on_install_udev(self) -> None:
        self._apply_result(self._mgr.install_udev_rule())

    def _on_remove_udev(self) -> None:
        self._apply_result(self._mgr.remove_udev_rule())

    def _on_install_systemd(self) -> None:
        self._apply_result(self._mgr.install_systemd_service())

    def _on_toggle_systemd(self) -> None:
        sd = self._mgr.get_systemd_status()
        self._apply_result(self._mgr.toggle_systemd_service(start=not sd.active))

    def _on_remove_systemd(self) -> None:
        self._apply_result(self._mgr.remove_systemd_service())

    def _on_install_winehub(self) -> None:
        self._apply_result(self._mgr.install_winehub_service())

    def _on_toggle_winehub(self) -> None:
        wh = self._mgr.get_winehub_status()
        self._apply_result(self._mgr.toggle_winehub_service(start=not wh.service_active))

    def _on_remove_winehub(self) -> None:
        self._apply_result(self._mgr.remove_winehub_service())

    def _on_install_proton(self) -> None:
        hidden: list[str] = []
        for idx in range(self._device_list.count()):
            item = self._device_list.item(idx)
            if item.checkState() == Qt.CheckState.Checked:
                name = item.data(Qt.ItemDataRole.UserRole)
                if name:
                    hidden.append(str(name))
        res = self._mgr.install_proton_helper(
            virtual_only=self._virtual_only_rb.isChecked(),
            hidden_names=hidden,
        )
        self._apply_result(res)

    def _on_preview_proton(self) -> None:
        self._preview_label.setText(self._mgr.preview_proton_env())

    def _on_remove_proton(self) -> None:
        self._preview_label.setText("")
        self._apply_result(self._mgr.remove_proton_helper())

    def _on_copy_launch(self) -> None:
        clipboard = QApplication.clipboard()
        if clipboard is not None:
            clipboard.setText(self._launch_edit.text())
        self._feedback_label.setText("Copied Steam launch option to clipboard.")
