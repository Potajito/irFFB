"""GUI dialog for reversible Linux system integration setup."""

from __future__ import annotations

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QApplication,
    QDialog,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QRadioButton,
    QVBoxLayout,
    QWidget,
)

from system_integration import ActionResult, SystemIntegrationManager


class SystemSetupDialog(QDialog):
    """Reversible GUI setup for udev, systemd --user, and Proton device hiding."""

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
        self.setMinimumWidth(640)
        if parent is not None:
            self.setStyleSheet(parent.styleSheet())

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 16, 16, 16)
        root.setSpacing(12)

        intro = QLabel(
            "Configure non-root /dev/uinput access, background daemon autostart, "
            "and Proton/Wine physical wheel hiding. Every change is reversible.",
            self,
        )
        intro.setObjectName("mutedLabel")
        intro.setWordWrap(True)
        root.addWidget(intro)

        root.addWidget(self._build_udev_card())
        root.addWidget(self._build_systemd_card())
        root.addWidget(self._build_proton_card())

        footer = QHBoxLayout()
        self._feedback_label = QLabel("", self)
        self._feedback_label.setObjectName("mutedLabel")
        self._feedback_label.setWordWrap(True)

        self._refresh_btn = QPushButton("Refresh", self)
        self._refresh_btn.setObjectName("secondaryButton")
        self._refresh_btn.clicked.connect(self.refresh_status)

        self._close_btn = QPushButton("Close", self)
        self._close_btn.setObjectName("secondaryButton")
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
        title = QLabel("1. /dev/uinput Permissions (udev Rule)", card)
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
        title = QLabel("2. Background Daemon (systemd --user)", card)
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

    def _build_proton_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(8)

        header = QHBoxLayout()
        title = QLabel("3. Proton / Wine Device Hiding (SDL_JOYSTICK_DEVICE)", card)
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

        mode_row = QHBoxLayout()
        self._hide_selected_rb = QRadioButton("Hide checked physical wheel(s) (keep pedals/shifters)", card)
        self._virtual_only_rb = QRadioButton("Virtual wheel only (hide all other controllers)", card)
        self._hide_selected_rb.setChecked(True)
        self._hide_selected_rb.toggled.connect(self._on_proton_mode_toggled)
        mode_row.addWidget(self._hide_selected_rb)
        mode_row.addWidget(self._virtual_only_rb)
        layout.addLayout(mode_row)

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

        btns = QHBoxLayout()
        self._proton_install_btn = QPushButton("Install / Update Helper", card)
        self._proton_install_btn.setObjectName("secondaryButton")
        self._proton_install_btn.clicked.connect(self._on_install_proton)

        self._proton_preview_btn = QPushButton("Preview SDL_JOYSTICK_DEVICE", card)
        self._proton_preview_btn.setObjectName("secondaryButton")
        self._proton_preview_btn.clicked.connect(self._on_preview_proton)

        self._proton_remove_btn = QPushButton("Remove Helper & Config", card)
        self._proton_remove_btn.setObjectName("secondaryButton")
        self._proton_remove_btn.clicked.connect(self._on_remove_proton)

        btns.addWidget(self._proton_install_btn)
        btns.addWidget(self._proton_preview_btn)
        btns.addWidget(self._proton_remove_btn)
        btns.addStretch(1)
        layout.addLayout(btns)

        self._preview_label = QLabel("", card)
        self._preview_label.setObjectName("monoMuted")
        self._preview_label.setWordWrap(True)
        layout.addWidget(self._preview_label)
        return card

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
            item = QListWidgetItem(f"{dev.name}  ({dev.event_node})")
            item.setData(Qt.ItemDataRole.UserRole, dev.name)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            should_check = dev.name.lower() in hidden_lower or (
                not configured_hidden
                and self._active_physical_wheel
                and dev.name.lower() == self._active_physical_wheel.lower()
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
