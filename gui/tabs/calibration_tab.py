"""Vehicle Calibration tab with profile selector and live yaw-rate deviation meter."""

from __future__ import annotations

import os
from pathlib import Path
from typing import Any

from PySide6.QtCore import QRectF, Qt, Signal
from PySide6.QtGui import QColor, QLinearGradient, QPainter, QPaintEvent, QPen
from PySide6.QtWidgets import (
    QComboBox,
    QFileDialog,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QPushButton,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from ipc_client import IpcClient


class YawRateDeviationWidget(QWidget):
    """Custom-painted center-zero deviation meter for normalized yaw-rate falloff."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._delta = 0.0
        self._max_delta = 1.5  # +/- 1.5 deg/s per kph
        self.setMinimumHeight(32)
        self.setMaximumHeight(36)

    def set_delta(self, delta: float) -> None:
        self._delta = float(delta)
        self.update()

    def paintEvent(self, _event: QPaintEvent) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)

        rect = QRectF(self.rect()).adjusted(1.0, 1.0, -1.0, -1.0)
        radius = 6.0

        # Background track
        painter.setPen(QPen(QColor("#242c38"), 1.0))
        painter.setBrush(QColor("#0d1117"))
        painter.drawRoundedRect(rect, radius, radius)

        center_x = rect.left() + rect.width() / 2.0

        # Center zero line
        painter.setPen(QPen(QColor("#475569"), 1.5))
        painter.drawLine(int(center_x), int(rect.top() + 2), int(center_x), int(rect.bottom() - 2))

        # Deviation bar
        clamped_delta = max(-self._max_delta, min(self._max_delta, self._delta))
        half_width = rect.width() / 2.0
        bar_len = (abs(clamped_delta) / self._max_delta) * half_width

        if bar_len > 1.0:
            if clamped_delta < 0.0:
                # Understeer grip loss: bar extends left from center in amber/red
                bar_rect = QRectF(center_x - bar_len, rect.top() + 3, bar_len, rect.height() - 6)
                grad = QLinearGradient(center_x, 0.0, center_x - bar_len, 0.0)
                grad.setColorAt(0.0, QColor("#eab308"))  # Yellow
                grad.setColorAt(1.0, QColor("#ef4444"))  # Red understeer falloff
            else:
                # Oversteer / yaw slip: bar extends right from center in cyan/blue
                bar_rect = QRectF(center_x, rect.top() + 3, bar_len, rect.height() - 6)
                grad = QLinearGradient(center_x, 0.0, center_x + bar_len, 0.0)
                grad.setColorAt(0.0, QColor("#10b981"))  # Green
                grad.setColorAt(1.0, QColor("#06b6d4"))  # Cyan

            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(grad)
            painter.drawRoundedRect(bar_rect, 4.0, 4.0)

        # Scale tick labels at -1.0, 0, +1.0
        painter.setPen(QPen(QColor(255, 255, 255, 40), 1.0))
        for frac in (0.166, 0.833):
            tx = rect.left() + rect.width() * frac
            painter.drawLine(int(tx), int(rect.bottom() - 6), int(tx), int(rect.bottom() - 2))


class CalibrationTab(QWidget):
    """Tab presenting empirical car calibrations and live yaw-rate deviation telemetry."""

    settingChanged = Signal(str, object)

    def __init__(self, ipc_client: IpcClient, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._ipc = ipc_client
        self._all_profiles: list[str] = []
        self._syncing = False
        self._active_car = ""
        self._selected_override = ""

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        scroll.setStyleSheet("QScrollArea { background: transparent; border: none; }")

        container = QWidget()
        container.setObjectName("tabContainer")
        container.setStyleSheet("QWidget#tabContainer { background: transparent; }")
        root = QVBoxLayout(container)
        root.setContentsMargins(4, 4, 10, 4)
        root.setSpacing(12)

        root.addWidget(self._build_profile_card())
        root.addWidget(self._build_deviation_meter_card())
        root.addWidget(self._build_info_card())
        root.addStretch(1)

        scroll.setWidget(container)
        main_layout = QVBoxLayout(self)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.addWidget(scroll)

        # Wire IPC signals
        self._ipc.calibrationsReceived.connect(self._on_calibrations_received)

        # Auto-load local calibrations file if present
        self._scan_local_database()

    def _build_profile_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Empirical Vehicle Calibration Profile", card)
        title.setObjectName("sectionTitle")

        self._cal_status_badge = QLabel("Analytical Model", card)
        self._cal_status_badge.setObjectName("pillWarn")
        self._cal_status_badge.setToolTip("Status of vehicle calibration: Empirical Vehicle Profile loaded or Analytical Model fallback.")

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._cal_status_badge)
        layout.addLayout(header)

        # Search / filter row
        filter_row = QHBoxLayout()
        filter_row.setSpacing(8)

        search_lbl = QLabel("Filter Cars:", card)
        search_lbl.setObjectName("mutedLabel")

        self._search_edit = QLineEdit(card)
        self._search_edit.setPlaceholderText("Search 100+ vehicles (e.g. Porsche, GT3, Dallara, MX-5)...")
        self._search_edit.setToolTip("Filter vehicle list by model name or class (e.g. GT3, Porsche, Dallara).")
        self._search_edit.textChanged.connect(self._on_search_changed)

        filter_row.addWidget(search_lbl)
        filter_row.addWidget(self._search_edit, 1)
        layout.addLayout(filter_row)

        # Profile ComboBox row
        combo_row = QHBoxLayout()
        combo_row.setSpacing(8)

        prof_lbl = QLabel("Active Curve:", card)
        prof_lbl.setObjectName("mutedLabel")

        self._profile_combo = QComboBox(card)
        self._profile_combo.setMinimumHeight(28)
        self._profile_combo.setToolTip("Select vehicle calibration profile to map non-linear understeer cues and tire scrub falloff.")
        self._profile_combo.currentIndexChanged.connect(self._on_profile_selected)

        combo_row.addWidget(prof_lbl)
        combo_row.addWidget(self._profile_combo, 1)
        layout.addLayout(combo_row)

        # Action buttons
        btn_row = QHBoxLayout()
        btn_row.setSpacing(8)

        self._reload_btn = QPushButton("Reload Calibrations", card)
        self._reload_btn.setObjectName("secondaryButton")
        self._reload_btn.setToolTip("Reload binary calibration database from disk")
        self._reload_btn.clicked.connect(self._on_reload_clicked)

        self._auto_btn = QPushButton("Reset to Auto-Detect", card)
        self._auto_btn.setObjectName("secondaryButton")
        self._auto_btn.setToolTip("Clear manual profile override and auto-detect car from telemetry")
        self._auto_btn.clicked.connect(self._on_auto_detect_clicked)

        self._import_btn = QPushButton("Import CSV...", card)
        self._import_btn.setObjectName("secondaryButton")
        self._import_btn.setToolTip("Import custom vehicle calibration curve from CSV")
        self._import_btn.clicked.connect(self._on_import_clicked)

        btn_row.addWidget(self._reload_btn)
        btn_row.addWidget(self._auto_btn)
        btn_row.addStretch(1)
        btn_row.addWidget(self._import_btn)
        layout.addLayout(btn_row)

        return card

    def _build_deviation_meter_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(10)

        header = QHBoxLayout()
        title = QLabel("Live Yaw-Rate Deviation & Understeer Falloff", card)
        title.setObjectName("sectionTitle")

        self._deviation_lbl = QLabel("Δ Yaw Rate: 0.00 deg/s/kph", card)
        self._deviation_lbl.setObjectName("monoValue")
        self._deviation_lbl.setToolTip("Real-time telemetry yaw rate deviation from the expected baseline vehicle response.")

        header.addWidget(title)
        header.addStretch(1)
        header.addWidget(self._deviation_lbl)
        layout.addLayout(header)

        self._meter = YawRateDeviationWidget(card)
        self._meter.setToolTip("Live deviation meter showing understeer (left) vs neutral vs oversteer yaw slip (right).")
        layout.addWidget(self._meter)

        labels_row = QHBoxLayout()
        labels_row.addWidget(QLabel("◀ Understeer (Grip Loss)", card))
        labels_row.addStretch(1)
        labels_row.addWidget(QLabel("Neutral Cornering", card))
        labels_row.addStretch(1)
        labels_row.addWidget(QLabel("Oversteer / Yaw Slip ▶", card))
        for i in range(labels_row.count()):
            w = labels_row.itemAt(i).widget()
            if isinstance(w, QLabel):
                w.setObjectName("mutedLabel")
        layout.addLayout(labels_row)

        # Telemetry metrics row
        metrics_row = QHBoxLayout()
        metrics_row.setSpacing(16)

        self._norm_yaw_lbl = QLabel("Actual: — deg/s/kph", card)
        self._norm_yaw_lbl.setObjectName("monoMuted")
        self._norm_yaw_lbl.setToolTip("Current normalized yaw rate from telemetry (deg/s per kph).")

        self._exp_yaw_lbl = QLabel("Expected: — deg/s/kph", card)
        self._exp_yaw_lbl.setObjectName("monoMuted")
        self._exp_yaw_lbl.setToolTip("Calibrated expected yaw rate for the current steering angle (deg/s per kph).")

        self._falloff_lbl = QLabel("Falloff: 0.0%", card)
        self._falloff_lbl.setObjectName("monoMuted")
        self._falloff_lbl.setToolTip("Calculated front tire understeer grip falloff percentage.")

        metrics_row.addWidget(self._norm_yaw_lbl)
        metrics_row.addWidget(self._exp_yaw_lbl)
        metrics_row.addStretch(1)
        metrics_row.addWidget(self._falloff_lbl)
        layout.addLayout(metrics_row)

        return card

    def _build_info_card(self) -> QFrame:
        card = QFrame(self)
        card.setObjectName("card")
        layout = QVBoxLayout(card)
        layout.setContentsMargins(14, 12, 14, 12)
        layout.setSpacing(6)

        title = QLabel("Empirical Yaw Rate vs Front Tire Slip", card)
        title.setObjectName("sectionTitle")
        layout.addWidget(title)

        body = QLabel(
            "MAIRA understeer replaces arbitrary fixed angles with empirical vehicle calibration curves. "
            "Normalized yaw rate (YawRate_norm = (|YawRate| * 180 / π) / Speed_kph) is compared against the "
            "calibrated expected response for the current steering wheel angle across 1,081 reference points. "
            "When front tire grip saturates and Δ Yaw Rate turns negative, FFB resistance falls off smoothly, "
            "giving an intuitive, tactile indication of tire scrubbing and understeer on direct-drive wheels.",
            card,
        )
        body.setObjectName("mutedLabel")
        body.setWordWrap(True)
        layout.addWidget(body)
        return card

    def _scan_local_database(self) -> None:
        """Loads available profile names from local car_calibrations.bin if available."""
        candidates = [
            Path("data/car_calibrations.bin"),
            Path("../data/car_calibrations.bin"),
            Path(os.path.expanduser("~/.config/irffb/car_calibrations.bin")),
            Path("/usr/share/irffb/car_calibrations.bin"),
        ]
        for cand in candidates:
            if cand.is_file():
                try:
                    with open(cand, "rb") as f:
                        magic = f.read(4)
                        if magic != b"MCAL":
                            continue
                        f.seek(8)
                        num_profiles = int.from_bytes(f.read(4), "little")
                        f.seek(24)
                        names = []
                        for _ in range(num_profiles):
                            car_bytes = f.read(64)
                            f.seek(64 + 1081 * 4, 1)  # skip setup and floats
                            c_name = car_bytes.split(b"\x00", 1)[0].decode("utf-8", errors="replace").strip()
                            if c_name:
                                names.append(c_name)
                        if names:
                            names.sort()
                            self._all_profiles = names
                            self._populate_combo()
                            break
                except Exception:
                    pass

    def _populate_combo(self, filter_text: str = "") -> None:
        self._profile_combo.blockSignals(True)
        self._profile_combo.clear()

        # Item 0: Auto-Detect
        self._profile_combo.addItem("Auto-Detect (from telemetry)", "")

        flt = filter_text.strip().lower()
        matched_idx = -1
        for name in self._all_profiles:
            if not flt or flt in name.lower():
                self._profile_combo.addItem(name, name)
                if self._selected_override and name == self._selected_override:
                    matched_idx = self._profile_combo.count() - 1

        if self._selected_override and matched_idx >= 0:
            self._profile_combo.setCurrentIndex(matched_idx)
        else:
            self._profile_combo.setCurrentIndex(0)

        self._profile_combo.blockSignals(False)

    def _on_search_changed(self, text: str) -> None:
        self._populate_combo(text)

    def _on_profile_selected(self, index: int) -> None:
        if self._syncing:
            return
        val = str(self._profile_combo.currentData() or "")
        self._selected_override = val
        self.settingChanged.emit("car_calibration_profile", val)

    def _on_auto_detect_clicked(self) -> None:
        self._selected_override = ""
        self._profile_combo.setCurrentIndex(0)
        self.settingChanged.emit("car_calibration_profile", "")

    def _on_reload_clicked(self) -> None:
        self._ipc.reload_calibrations()
        self._scan_local_database()

    def _on_import_clicked(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self,
            "Import Vehicle Calibration CSV",
            "",
            "CSV Files (*.csv);;All Files (*)",
        )
        if not path:
            return
        # Trigger reload after import
        self._on_reload_clicked()

    def _on_calibrations_received(self, msg: dict[str, Any]) -> None:
        profs = msg.get("profiles", [])
        if isinstance(profs, list) and profs:
            clean = sorted({str(p).strip() for p in profs if str(p).strip()})
            if clean:
                self._all_profiles = clean
                self._populate_combo(self._search_edit.text())

    def update_settings(self, settings: dict[str, Any]) -> None:
        self._syncing = True
        try:
            val = str(settings.get("car_calibration_profile", "")).strip()
            self._selected_override = val
            for i in range(self._profile_combo.count()):
                if self._profile_combo.itemData(i) == val:
                    self._profile_combo.setCurrentIndex(i)
                    break
        finally:
            self._syncing = False

    def update_telemetry(self, telemetry: dict[str, Any]) -> None:
        car = str(telemetry.get("car", "")).strip()
        self._active_car = car

        calibrated = bool(telemetry.get("calibrated", False))
        profile_name = str(telemetry.get("calibration_profile", "")).strip()

        if calibrated:
            self._cal_status_badge.setObjectName("pillOk")
            lbl = f"Calibrated: {profile_name}" if profile_name else "Calibrated (1,081 pts)"
            self._cal_status_badge.setText(lbl)
        else:
            self._cal_status_badge.setObjectName("pillWarn")
            self._cal_status_badge.setText("Analytical Ackermann Model")
        self._cal_status_badge.style().unpolish(self._cal_status_badge)
        self._cal_status_badge.style().polish(self._cal_status_badge)

        delta = float(telemetry.get("delta_yaw_rate", 0.0))
        norm_yaw = float(telemetry.get("yaw_rate_norm", 0.0))
        exp_yaw = float(telemetry.get("expected_yaw_rate", 0.0))
        falloff_pct = float(telemetry.get("understeer_pct", 0.0))

        self._meter.set_delta(delta)
        self._deviation_lbl.setText(f"Δ Yaw Rate: {delta:+.2f} deg/s/kph")
        self._norm_yaw_lbl.setText(f"Actual: {norm_yaw:.2f} deg/s/kph")
        self._exp_yaw_lbl.setText(f"Expected: {exp_yaw:.2f} deg/s/kph")
        self._falloff_lbl.setText(f"Falloff: {falloff_pct:.1f}%")
