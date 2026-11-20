# irFFB Native Linux Port Plan

## 1. Executive Summary & Design Decision

This project is a **native Linux port of irFFB**, built specifically for sim racers running iRacing through Proton/Wine.

### Primary Design Decision: Exclusive Focus on Direct Filter Mode
By design, this port will **exclusively implement Direct Filter Mode** (Direct Filter 360 & Direct Filter 720). 

**Why Direct Filter is the Only Mode:**
1. **Zero Telemetry Latency:** Pure 360 Hz telemetry mode suffers from 16–30 ms of phase lag because iRacing only exports telemetry sub-ticks at the *end* of each 60 Hz frame. In contrast, Direct Filter intercepts iRacing's native FFB signal *immediately as it is generated*, providing true zero-latency steering responsiveness.
2. **The "Standout" Feature:** Direct Filter was the signature capability that made irFFB famous: it takes iRacing's raw 60 Hz stair-stepped FFB signal, upsamples it to a silky-smooth **720 Hz** via a specialized low-latency FIR filter, and injects critical missing physics cues (**Seat-of-Pants** oversteer sensing and **Understeer** grip falloff).
3. **Simplified User Experience:** Sim racers keep Force Feedback **enabled** in iRacing options as normal. There is no need to switch modes or configure conflicting game settings.

---

## 2. Development Environment & Toolchain

### Debian Distrobox: `lapr-debian13`
- Development, compilation, and package dependencies will be managed within the Debian distrobox container **`lapr-debian13`**:
  ```bash
  distrobox enter lapr-debian13 -- <command>
  ```
- **Environment Fallback Policy:** If `lapr-debian13` lacks required libraries, packages (e.g. specific GCC/Clang C++20 toolchains, CMake, Qt6/PySide6, or `/dev/uinput` permissions), or does not cut it, a new dedicated container (e.g. `distrobox create -n irffb-dev -i debian:13`) will be spun up.

---

## 3. Architecture & Data Flow

```
+---------------------------------------------------------------------------------------+
|                              Proton / Wine (iRacing)                                  |
|                                                                                       |
|   +---------------------------------------+                                           |
|   |          iRacingSim64DX11.exe         |                                           |
|   |  - Telemetry: Shared Memory & Events  |                                           |
|   |  - FFB: Native DirectInput (60 Hz)    |                                           |
|   +--------+----------------------+-------+                                           |
|            |                      |                                                   |
|     (Telemetry)             (60Hz FFB)                                                |
|            v                      v                                                   |
|   +-----------------+   +---------------------------------------------------------+   |
|   |  wine2linux.exe |   |  Virtual Wheel Device (created by Linux /dev/uinput)    |   |
|   +--------+--------+   +----------------------------+----------------------------+   |
+------------|-----------------------------------------|--------------------------------+
             |                                         |
             | (Mirrors Win32 memory)                  | (FFB write commands)
             v                                         v
   [/dev/shm/irsdk_mirror]                        [/dev/uinput]
             |                                         |
+------------v-----------------------------------------v--------------------------------+
|                        irFFB Core Daemon (irffbd) [C++20]                             |
|                                                                                       |
|   +---------------------------+        +------------------------------------------+   |
|   |  Telemetry Ingestion      |        |  uinput FFB Packet Interceptor           |   |
|   |  - POSIX mmap()           |        |  - Captures 60Hz constant force packets  |   |
|   |  - Tick change polling    |        |  - Zero buffer delay                     |   |
|   |  - YAML session parser    |        +---------------------+--------------------+   |
|   +-------------+-------------+                              |                        |
|                 |                                            | (Raw 60Hz torque)      |
|                 v                                            v                        |
|   +-------------------------------------------------------------------------------+   |
|   |                           DSP & FFB Engine                                    |   |
|   |  1. FIR Upsampling: 60 Hz -> 720 Hz (12-tap low-latency FIR filter)           |   |
|   |  2. Understeer Attenuation: Torque reduction based on car slip angle table    |   |
|   |  3. Seat-of-Pants (SOP): Yaw & lateral acceleration slide injection           |   |
|   |  4. Suspension Bumps: Shock deflection derivative texture (use360 sub-ticks)  |   |
|   |  5. Dynamic Damping: Wheel angular velocity damping & soft bump stops         |   |
|   +---------------------------------------+---------------------------------------+   |
|                                           |                                           |
|                                           v (720 Hz / 1.38 ms cadence)                |
|                           +-------------------------------+                           |
|                           |   evdev Wheel Driver          |                           |
|                           |   - ioctl(EVIOCSFF / EV_FF)   |                           |
|                           +---------------+---------------+                           |
|                                           |                                           |
|                                           v                                           |
|                           /dev/input/eventX (Physical Wheel)                          |
+-------------------------------------------^-------------------------------------------+
                                            |
                                UNIX Domain Socket (/tmp/irffb.sock)
                                            |
+-------------------------------------------v-------------------------------------------+
|                          irFFB GUI (irffb-gui) [Python / PySide6]                     |
|  - Sliders: Max Force, Min Force, Damping, Bumps, SOP Factor, SOP Offset,             |
|             Understeer Factor, Understeer Offset                                      |
|  - Filter Selection: 720 Hz FIR (12-tap) vs 360 Hz FIR (6-tap)                        |
|  - Live Meters: Real-time FFB output bar, clipping warning indicator, RPM display    |
|  - Car Profiles: Automatic car detection from telemetry, per-car INI persistence     |
+---------------------------------------------------------------------------------------+
```

---

## 4. Detailed Component Breakdown

### A. Virtual Wheel & FFB Interception (`uinput_wheel`)
- **How it replaces Windows vJoy:**
  - On Windows, `vJoy` was a third-party kernel driver required to receive FFB from iRacing.
  - On Linux, the kernel natively provides **/dev/uinput**.
  - `irffbd` creates a virtual force feedback joystick via `/dev/uinput` with capabilities:
    - `UI_SET_EVBIT` $\to$ `EV_FF`, `EV_ABS`
    - `UI_SET_FFBIT` $\to$ `FF_CONSTANT`
- **Device Hiding (replacing HidGuardian):**
  - iRacing inside Proton must send FFB to the virtual wheel, *not* the physical wheel.
  - On Linux, this is achieved cleanly without kernel filter drivers:
    - Restrict the Proton container/prefix device permissions so it only sees the virtual `/dev/input/event*` node, or
    - Launch Steam/iRacing with `SDL_JOYSTICK_DEVICE` pointing exclusively to the virtual device.
- **Packet Ingestion:**
  - When iRacing emits an FFB update, Proton sends an `EV_FF` / `struct uinput_ff_upload` event to `/dev/uinput`.
  - `irffbd` reads this event immediately on a dedicated epoll/worker thread.

### B. DSP Engine (`irffb_dsp`)
1. **FIR Upsampling (60 Hz $\to$ 720 Hz):**
   - Direct port of `firc12` (12-tap) and `firc6` (6-tap) Finite Impulse Response filters from [irFFB.cpp](file:///var/mnt/crucial/irFFB/irFFB/irFFB.cpp#L70-L76).
   - Upsamples the 60 Hz input to 720 Hz (every 1.38 ms) to eliminate the grainy "stair-step" sensation on direct drive wheels.
2. **Seat-of-Pants (SOP) Yaw Injection:**
   - Evaluates vehicle side-slip angle $r = v_Y / v_X$ and yaw acceleration from `/dev/shm/irsdk_mirror`.
   - Injects counter-torque proportional to rear traction loss so the driver intuitively feels oversteer through the wheel rim.
3. **Understeer Grip Loss Attenuation:**
   - Evaluates steering wheel angle vs required slip angle using the vehicle's specific `usteerCoefs` table (45+ cars).
   - When front tires wash out, irFFB reduces resistance torque, giving the classic "light steering" sensation of front grip loss.
4. **Suspension Bumps (`use360`):**
   - Reads shock deflection sub-ticks (`LFshockDefl_ST`, `RFshockDefl_ST`) from telemetry.
   - Calculates deflection velocity via finite differences (implemented in portable C++ / SSE, replacing 32-bit MSVC `__asm`).
   - Adds fine road surface textures and kerb impacts to the filtered force curve.
5. **Dynamic Damping & Bump Stops:**
   - Reads physical wheel angle from `/dev/input/eventX` to compute wheel angular velocity.
   - Applies velocity damping and hard resistance torque at steering lock limits (`halfSteerMax`).

### C. Physical Wheel Output (`evdev_wheel`)
- Uses standard Linux kernel `evdev` force feedback interface ([linux/input.h](file:///usr/include/linux/input.h)).
- Uploads an initial `FF_CONSTANT` effect via `ioctl(EVIOCSFF)`.
- Updates force magnitudes at 720 Hz (1,380 µs cadence) via `EV_FF` input events, scaling internal $[-10000, 10000]$ range to Linux kernel $[-32767, 32767]$.
- Native driver support for Logitech (`new-lg4ff`), Fanatec (`hid-fanatecff`), Thrustmaster (`hid-tmff2`), Moza, Simucube, and standard HID PID devices.

### D. Desktop GUI (`irffb-gui` / PySide6)
- **Framework:** Python 3 + PySide6 (Qt 6).
- **Features:**
  - Modern dark-themed layout with responsive sliders for:
    - `Max Force` (overall gain in Nm)
    - `Min Force` (deadzone / friction boost)
    - `Damping Factor` (high-speed oscillation damping)
    - `Bumps Factor` (suspension texture multiplier)
    - `SOP Factor` & `SOP Offset` (oversteer slide sensitivity)
    - `Understeer Factor` & `Understeer Offset` (front slip sensation)
  - Mode toggle: **Direct Filter 720** (recommended) vs **Direct Filter 360**.
  - Checkbox: **Use 360 Hz telemetry for bumps**.
  - Live FFB output bar with red clipping indicator.
  - Car profile switcher (automatically switches profiles when iRacing loads a new car).
- **Communication:** Connects to `/tmp/irffb.sock` via local UNIX socket. Allows closing the GUI while the daemon continues driving the wheel.

---

## 5. Target Directory Structure

```
irFFB/
├── CMakeLists.txt              # Build configuration for irffbd & tools
├── LINUX_PORT_PLAN.md          # Project roadmap and technical architecture
├── src/
│   ├── daemon/
│   │   ├── main.cpp            # Daemon entry point, signal handling, priority setup
│   │   └── ipc_server.cpp      # UNIX domain socket server (/tmp/irffb.sock)
│   ├── telemetry/
│   │   ├── irsdk_linux.cpp     # POSIX mmap() reader for /dev/shm/irsdk_mirror
│   │   ├── irsdk_linux.h
│   │   ├── irsdk_defines.h     # Native iRacing telemetry structures & constants
│   │   ├── yaml_parser.cpp     # Fast string parser for session info (car name, redline)
│   │   └── yaml_parser.h
│   ├── dsp/
│   │   ├── ffb_engine.cpp      # Direct Filter 720/360 DSP loop & timer
│   │   ├── ffb_engine.h
│   │   ├── fir_filters.h       # firc6 and firc12 coefficients
│   │   ├── effects.cpp         # Understeer, SOP, bumps calculations
│   │   ├── effects.h
│   │   └── car_profiles.h      # Car database (usteerCoefs)
│   ├── device/
│   │   ├── uinput_wheel.cpp    # Virtual FFB wheel creation & packet interceptor
│   │   ├── uinput_wheel.h
│   │   ├── evdev_wheel.cpp     # Physical wheel discovery & EV_FF output
│   │   └── evdev_wheel.h
│   └── config/
│       ├── settings.cpp        # INI profile serialization & management
│       └── settings.h
├── gui/
│   ├── main.py                 # PySide6 application launcher
│   ├── ipc_client.py           # Socket client for daemon communication
│   ├── ui/
│   │   ├── main_window.py      # Main window layout
│   │   ├── sliders.py          # Tuning slider components
│   │   └── meters.py           # Live force & clipping meter components
│   └── requirements.txt        # PySide6 dependencies
└── tools/
    ├── test_telemetry.cpp      # Probe /dev/shm/irsdk_mirror live values
    ├── test_evdev_ff.cpp       # Verify physical wheel constant force output
    └── test_uinput_ff.cpp      # Verify Proton FFB forwarding through /dev/uinput
```

---

## 6. Implementation Roadmap

### Phase 1: Diagnostics & Hardware Probes
- [x] Configure `CMakeLists.txt` for C++20 (`-O3 -march=native -Wall -Wextra`).
- [x] Implement `tools/test_telemetry`:
  - Open `/dev/shm/irsdk_mirror`.
  - Validate 60 Hz tick cadence, car name parsing, RPM, and shock deflection sub-ticks while iRacing runs under Winecarte.
- [x] Implement `tools/test_evdev_ff`:
  - Enumerate `/dev/input/event*` devices with `FF_CONSTANT`.
  - Test constant force commands on the physical wheel to confirm driver responsiveness.

### Phase 2: Virtual Wheel & Proton FFB Interception
- [x] Implement `src/device/uinput_wheel.cpp`:
  - Create virtual joystick via `/dev/uinput` with `FF_CONSTANT`, `FF_GAIN`, `EV_ABS` (`ABS_X`), and joystick/wheel button capabilities (so `udev` sets `ID_INPUT_JOYSTICK=1` and grants `:uaccess:` ACLs).
- [x] Implement `tools/test_uinput_ff`:
  - Verified 60 Hz `FF_CONSTANT` loopback (`--self-test`) and Proton/Wine hotplug recognition (`FF_GAIN` received from running iRacing Proton session).

### Phase 3: DSP Engine (FIR Upsampling & Telemetry Effects)
- [x] Port `firc12` and `firc6` FIR filters into `src/dsp/ffb_engine.cpp`.
- [x] Implement 720 Hz (1,380 µs) monotonic sleep-spin timing loop.
- [x] Implement suspension bumps finite-difference algorithm in portable C++/SSE.
- [x] Port Seat-of-Pants yaw acceleration and understeer attenuation logic.
- [x] Implement dynamic wheel velocity damping and soft bump stops.
- [x] Wire raw 60 Hz FFB from `uinput_wheel` through DSP $\to$ output to `evdev_wheel`.

### Phase 4: Core Daemon & UNIX Socket IPC
- [x] Implement `src/daemon/ipc_server.cpp` using `/tmp/irffb.sock`.
- [x] Stream real-time telemetry state (force %, clipping flag, RPM, active car) to connected GUI clients.
- [x] Receive live parameter updates from GUI (Max Force, Min Force, Damping, Bumps, SOP, Understeer).
- [x] Implement per-car profile storage in `~/.config/irffb/profiles.ini`.
- [x] Create systemd user service (`irffbd.service`).

### Phase 5: PySide6 Desktop GUI
- [x] Initialize Python PySide6 interface.
- [x] Build tuning sliders with instant parameter updates over IPC.
- [x] Build live force output meter and clipping warning.
- [x] Add active car status banner and automatic profile switching.

### Phase 6: End-to-End Validation & In-Game Tuning
- [ ] Conduct driving tests in iRacing with various car classes (GT3, Formula, Prototype).
- [ ] Tune FIR smoothing vs latency response.
- [ ] Benchmark CPU usage (target $< 1\%$ of one core) and ensure zero force dropouts.
