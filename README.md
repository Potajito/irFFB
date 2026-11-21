# irFFB (Native Linux Port)

Native Linux port of **irFFB** for iRacing running under **Proton / Wine**.

- **Direct Filter Mode (720 Hz / 360 Hz):** Intercepts iRacing's 60 Hz DirectInput FFB via a virtual `/dev/uinput` steering wheel (`irFFB Virtual Wheel`), upsamples it with a 12-tap (720 Hz) or 6-tap (360 Hz) FIR filter, injects Seat-of-Pants (SOP), understeer, damping, and suspension bump (`use360`) cues from [Winecarte](https://github.com/) (`/dev/shm/irsdk_mirror`), and outputs directly to your physical wheel over Linux kernel `evdev`.
- **Decoupled Architecture:**
  - `irffbd`: Real-time C++20 daemon running the 720 Hz loop (`CLOCK_MONOTONIC`, lock-free IPC/telemetry).
  - `irffb-gui`: PySide6 (Qt 6) desktop UI communicating over `/tmp/irffb.sock`, with a built-in **System Setup...** dialog for reversible udev, systemd, and Proton configuration.

---

## Quick Start (AppImage)

Download or build `dist/irFFB-x86_64.AppImage`:

```bash
chmod +x dist/irFFB-x86_64.AppImage

# Launch the PySide6 desktop GUI (default)
./dist/irFFB-x86_64.AppImage

# Launch minimized directly into the Linux system tray
./dist/irFFB-x86_64.AppImage -m  # or --tray

# Or run the 720 Hz daemon directly
./dist/irFFB-x86_64.AppImage --daemon
```

Inside the GUI, click **System Setup...** in the top bar to configure everything with one click (every action has a matching **Remove / Uninstall** button to revert):
1. **udev `/dev/uinput` Rule** — grants non-root `/dev/uinput` access via `pkexec`.
2. **irFFB 720 Hz Daemon (`systemd --user`)** — installs and starts `~/.config/systemd/user/irffbd.service`.
3. **Winehub Telemetry Bridge (`systemd --user`)** — mirrors Proton iRacing telemetry to `/dev/shm/irsdk_mirror` for SOP, bumps, and understeer cues (only needed if driving without SimHub open).
4. **Proton / Wine Device Hiding (`irffb-proton`)** — installs `~/.local/bin/irffb-proton`, lets you check which physical wheel(s) to hide (while keeping pedals/shifters), and gives you the Steam Launch Option to copy.

### System Tray & Autostart
- **Minimize to system tray**: Keeps irFFB active in the background when minimizing or closing the window without terminating the FFB stream.
- **Start minimized to tray**: Option to start hidden in the tray on boot/login (configured via UI checkbox or `-m` / `--tray` CLI argument; override with `--no-tray`).
- **Tray Context Menu**: Left-click to show/hide; right-click for live status, quick setting toggles, System Setup, and Quit.

---

## Building from Source

Dependencies (Debian 13 / `lapr-debian13` distrobox):
- CMake `>= 3.20`, C++20 compiler (`g++` / `clang++`), `libevdev` / Linux kernel headers (`linux/input.h`, `linux/uinput.h`)
- Python 3 + `PySide6` (`pip install -r gui/requirements.txt`)

```bash
# Configure & build C++20 daemon + unit tests
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# Run all C++ and GUI tests
ctest --test-dir build --output-on-failure

# Build portable AppImage (dist/irFFB-x86_64.AppImage)
./scripts/build-appimage.sh
```

Run from source:
```bash
./build/irffbd &
python3 gui/main.py
```

---

## Manual / CLI System Integration (Reversible)

If you prefer manual setup over the GUI **System Setup...** dialog:

### 1. udev Rule for `/dev/uinput` (Non-Root Access)
Install `udev/99-irffb-uinput.rules` so `irffbd` can open `/dev/uinput` without `sudo`:
```bash
sudo cp udev/99-irffb-uinput.rules /etc/udev/rules.d/99-irffb-uinput.rules
sudo udevadm control --reload-rules
sudo udevadm trigger --name-match=uinput
```
To revert:
```bash
sudo rm -f /etc/udev/rules.d/99-irffb-uinput.rules
sudo udevadm control --reload-rules
sudo udevadm trigger --name-match=uinput
```

### 2. systemd User Service (`irffbd.service`)
```bash
mkdir -p ~/.config/systemd/user
cp systemd/irffbd.service ~/.config/systemd/user/irffbd.service
# If using the AppImage instead of /usr/local/bin/irffbd, update ExecStart= accordingly.
systemctl --user daemon-reload
systemctl --user enable --now irffbd.service
```
To revert:
```bash
systemctl --user disable --now irffbd.service
rm -f ~/.config/systemd/user/irffbd.service
systemctl --user daemon-reload
```

### 3. Optional: Winehub Telemetry Bridge (`winehub.service`)
If you race **without** SimHub running (SimHub via `linux-simracing-utils` already starts `winehub` automatically while open), run `winehub` as a user service so iRacing telemetry mirrors into `/dev/shm/irsdk_mirror` for Seat-of-Pants oversteer, bumps, and understeer cues:
```bash
mkdir -p ~/.config/systemd/user
cp systemd/winehub.service ~/.config/systemd/user/winehub.service
systemctl --user daemon-reload
systemctl --user enable --now winehub.service
```
To revert:
```bash
systemctl --user disable --now winehub.service
rm -f ~/.config/systemd/user/winehub.service
systemctl --user daemon-reload
```

### 4. Steam / Proton Launch Options & Device Hiding
iRacing must send 60 Hz FFB only to `irFFB Virtual Wheel`, **not** directly to your physical wheel (otherwise both iRacing and `irffbd` will drive the wheel).

Install the dynamic launch wrapper:
```bash
install -Dm755 scripts/irffb-proton ~/.local/bin/irffb-proton
```

In **Steam → iRacing → Properties → General → Launch Options**:
```text
~/.local/bin/irffb-proton %command%
```
Or hide a specific wheel while keeping pedals and shifters visible:
```text
~/.local/bin/irffb-proton --hide-name "Fanatec" %command%
```

To inspect what `irffb-proton` resolves without launching a game:
```bash
~/.local/bin/irffb-proton --print-env
```

To revert: remove `irffb-proton %command%` from Steam Launch Options and delete `~/.local/bin/irffb-proton` and `~/.config/irffb/hidden_devices`.
