# irFFB Native Linux Port Plan

## 1. Overview & Objectives

This project aims to create a **native Linux port of irFFB**, enabling Linux sim racers running iRacing through Proton/Wine to benefit from high-rate (360 Hz / 720 Hz) telemetry-driven Force Feedback.

### Core Objectives
1. **Direct Telemetry Ingestion via Winecarte:** Read iRacing telemetry directly from the `/dev/shm/irsdk_mirror` shared memory space created by Winecarte.
2. **Native Linux Force Feedback:** Drive physical FFB wheels directly using the Linux kernel `evdev` force feedback subsystem (`FF_CONSTANT`), eliminating the need for Windows driver workarounds (`vJoy`, `HidGuardian`).
3. **Pure 360 Hz / 720 Hz Telemetry FFB:** Re-implement irFFB's 360 Hz sub-tick playback, 720 Hz interpolation, understeer effect, bump texture, Seat-of-Pants (SOP) yaw acceleration, and dynamic damping.
4. **Clean Modern Architecture:** Decouple the core math and DSP from the OS platform, replacing legacy 32-bit MSVC inline assembly and Win32 GUI code with portable modern C++20 and modular I/O.
5. **Headless Daemon First, Modern GUI Second:** Provide a high-priority headless daemon (`irffbd`) with per-car profile management via TOML/INI, followed by a lightweight GUI (Dear ImGui).

---

## 2. Architecture & Component Decomposition

```
 +---------------------------------------------------------+
 |                 iRacing (Proton / Wine)                 |
 |          Writes Win32 Shared Memory & Events            |
 +----------------------------+----------------------------+
                              |
                              v
 +---------------------------------------------------------+
 |             Winecarte (wine2linux.exe)                  |
 |       Mirrors Win32 memory -> /dev/shm/irsdk_mirror     |
 +----------------------------+----------------------------+
                              |
                              v
 +---------------------------------------------------------+
 |                 irFFB Native Linux                      |
 |                                                         |
 |  [irsdk_linux]                                          |
 |    POSIX mmap(/dev/shm/irsdk_mirror)                    |
 |    Tick change polling & validation                     |
 |    YAML session parser (car name, redline)              |
 |                           |                             |
 |                           v                             |
 |  [irffb_dsp]                                            |
 |    360Hz sub-tick playback & 720Hz interpolation        |
 |    Bumps texture (shock deflection finite differences)  |
 |    Understeer grip falloff calculation                  |
 |    Seat-of-Pants (SOP) yaw & lateral acceleration       |
 |    Dynamic wheel damping & bump stops                   |
 |    Torque scaling & friction compensation               |
 |                           |                             |
 |                           v                             |
 |  [evdev_wheel]                                          |
 |    /dev/input/event* device enumeration                 |
 |    Kernel FF_CONSTANT force upload & streaming          |
 |    Wheel angle (ABS_X) reading for damping              |
 +---------------------------------------------------------+
```

### Module Breakdown

| Module | Source Files (Target) | Responsibilities |
| :--- | :--- | :--- |
| **`telemetry`** | `src/telemetry/irsdk_linux.cpp`, `irsdk_defines.h`, `yaml_parser.cpp` | `mmap()` on `/dev/shm/irsdk_mirror`, buffer tick synchronization, variable index resolution, YAML session string parsing. |
| **`dsp`** | `src/dsp/ffb_engine.cpp`, `src/dsp/effects.cpp`, `src/dsp/car_profiles.h` | 360 Hz / 720 Hz timers, bump finite difference calculations (SSE/C++), SOP yaw forces, understeer factor, soft bump stops. |
| **`evdev`** | `src/device/evdev_wheel.cpp`, `src/device/evdev_wheel.h` | Enumerates `/dev/input/event*`, verifies `FF_CONSTANT` and `EV_ABS`, sets constant force magnitudes, reads wheel position. |
| **`config`** | `src/config/settings.cpp`, `src/config/settings.h` | Manages global settings and per-car profiles stored in `~/.config/irffb/irffb.ini` or TOML. |
| **`peripherals`** | `src/peripherals/serial_fan.cpp`, `serial_traction.cpp` | Optional wind simulator and motion actuator control over POSIX serial (`/dev/ttyUSB*`). |
| **`app`** | `src/main.cpp`, `src/ui/*` | CLI daemon with terminal dashboard; optional Dear ImGui desktop interface. |

---

## 3. Key Technical Challenges & Solutions

### 1. Synchronization Without Windows Events
- **Issue:** On Windows, irFFB waits on `Local\IRSDKDataValidEvent`. In Winecarte, `wine2linux.exe` consumes this event in Wine and copies the memory to `/dev/shm/irsdk_mirror`.
- **Solution:** `irsdk_header` contains `varBuf[latest].tickCount`. The Linux telemetry thread polls `tickCount` using `clock_nanosleep()` at 1000 Hz (1 ms interval). Since iRacing ticks at 60 Hz (16.6 ms), 1 ms polling introduces at most 1 ms latency with virtually zero CPU overhead. Double-checking `tickCount` before and after copying guards against torn reads.

### 2. 32-bit Inline Assembly in `irFFB.cpp`
- **Issue:** `irFFB.cpp` uses 32-bit MSVC `__asm { movups ... }` for suspension bump calculations, which does not compile on 64-bit GCC/Clang.
- **Solution:** Replace with clean C++20 loops or standard SSE intrinsics (`<xmmintrin.h>`). The computation is simply finite difference between consecutive sub-ticks of `LFshockDefl_ST` and `RFshockDefl_ST` scaled by `bumpsFactor`.

### 3. High-Precision Timing Loop
- **Issue:** 360 Hz playback requires an update every ~2.77 ms; 720 Hz requires ~1.38 ms.
- **Solution:** Use POSIX monotonic high-resolution clock (`CLOCK_MONOTONIC`) with hybrid sleep-spin:
  1. Sleep coarse time (e.g. `clock_nanosleep` for `duration - 400µs`).
  2. Spin with `__builtin_ia32_pause()` for the final 400 µs to achieve sub-microsecond precision.
  3. Support `SCHED_FIFO` / `SCHED_RR` realtime scheduling priority if user permissions allow.

### 4. Direct Filter Mode vs. 360 Hz Telemetry Mode
- **Decision:** Target **360 Hz and 360 Hz Interpolated modes** exclusively for the initial release.
  - 360 Hz telemetry mode does not require intercepting game FFB, does not need virtual joystick drivers (`vJoy`), and does not need device-hiding drivers (`HidGuardian`).
  - Users disable FFB in iRacing settings, and irFFB generates 100% of the FFB directly from physics telemetry.
  - Direct Filter mode can be considered later using `/dev/uinput` if demand exists.

---

## 4. Phase-by-Phase Implementation Plan

### Phase 1: Environment & Project Scaffolding
- [ ] Create build system (`CMakeLists.txt`) configured for C++20 with `-O3`, `-march=native`, and `-Wall -Wextra`.
- [ ] Setup directory layout:
  ```
  irFFB/
  ├── CMakeLists.txt
  ├── LINUX_PORT_PLAN.md
  ├── src/
  │   ├── main.cpp
  │   ├── telemetry/
  │   │   ├── irsdk_linux.cpp
  │   │   ├── irsdk_linux.h
  │   │   ├── irsdk_defines.h
  │   │   ├── yaml_parser.cpp
  │   │   └── yaml_parser.h
  │   ├── dsp/
  │   │   ├── ffb_engine.cpp
  │   │   ├── ffb_engine.h
  │   │   ├── effects.cpp
  │   │   ├── effects.h
  │   │   └── car_profiles.h
  │   ├── device/
  │   │   ├── evdev_wheel.cpp
  │   │   └── evdev_wheel.h
  │   ├── config/
  │   │   ├── settings.cpp
  │   │   └── settings.h
  │   └── peripherals/
  │       ├── serial_fan.cpp
  │       └── serial_fan.h
  └── tools/
      ├── test_telemetry.cpp
      └── test_evdev_ff.cpp
  ```

### Phase 2: Telemetry Ingestion (`irsdk_linux`)
- [ ] Implement `irsdk_linux::startup("/dev/shm/irsdk_mirror")` using `open()` and `mmap()`.
- [ ] Implement `irsdk_linux::wait_for_data(timeout_ms)` using `tickCount` polling.
- [ ] Port `yaml_parser.cpp` (already pure C/C++ string parsing).
- [ ] Build `tools/test_telemetry`:
  - Verify live connection to `/dev/shm/irsdk_mirror` while iRacing runs in Proton under Winecarte.
  - Print live data: `CarName`, `RPM`, `Speed`, `SteeringWheelAngle`, `SteeringWheelTorque_ST[0..5]`, `LFshockDefl_ST[0..5]`.

### Phase 3: Linux `evdev` Force Feedback Driver (`evdev_wheel`)
- [ ] Implement device enumeration: search `/dev/input/event*` for devices with `EV_FF` and `FF_CONSTANT`.
- [ ] Implement force initialization (`ioctl(fd, EVIOCSFF, &effect)` with `FF_CONSTANT`).
- [ ] Implement non-blocking wheel angle reading (`ABS_X`).
- [ ] Build `tools/test_evdev_ff`:
  - Run constant force test patterns (e.g. sine wave sweep, constant resistance) on user's wheel.
  - Measure round-trip update rate and latency.

### Phase 4: Core FFB DSP Engine (`irffb_dsp`)
- [ ] Port the car coefficient table (`usteerCoefs`) from [irFFB.cpp](file:///var/mnt/crucial/irFFB/irFFB/irFFB.cpp#L78-L120).
- [ ] Implement suspension bumps finite-difference algorithm in portable C++ (with SSE intrinsics).
- [ ] Implement Seat-of-Pants (SOP) yaw acceleration and understeer reduction algorithms.
- [ ] Implement dynamic wheel velocity damping and soft bump stops.
- [ ] Implement 360 Hz playback and 720 Hz linear interpolation loops with monotonic timing.

### Phase 5: Configuration & Profile Persistence
- [ ] Implement INI/TOML configuration parser (`~/.config/irffb/irffb.ini`).
- [ ] Support global defaults (`minForce`, `maxForce`, `dampingFactor`, `bumpsFactor`, `sopFactor`, `sopOffset`, `understeerFactor`).
- [ ] Support per-car automatic profile loading when iRacing loads a new vehicle.

### Phase 6: Headless Daemon & CLI Interface
- [ ] Combine all modules into `irffbd`.
- [ ] Implement interactive terminal status dashboard (showing connection status, current car, live force % and clipping indicator).
- [ ] Add systemd user service file (`irffbd.service`) for seamless autostart.

### Phase 7: GUI Frontend (Optional / Phase 7)
- [ ] Create lightweight Dear ImGui GUI (via SDL2 / OpenGL3) with live sliders, telemetry clipping graphs, and profile editor.
- [ ] Alternatively, evaluate a local web-based dashboard.

---

## 5. Verification & Testing Milestones

| Milestone | Acceptance Criteria |
| :--- | :--- |
| **M1: Telemetry Verification** | `test_telemetry` reads valid 60 Hz ticks and 6-sample sub-tick arrays from `/dev/shm/irsdk_mirror` with 0 dropped frames. |
| **M2: Wheel FFB Verification** | `test_evdev_ff` successfully commands the physical wheel via `evdev` at sustained 360 Hz and 720 Hz without kernel input buffer drops. |
| **M3: End-to-End Driving Test** | In an offline test session in iRacing (FFB disabled in-game), `irffbd` generates responsive, smooth steering forces with bump textures and SOP feedback. |
| **M4: Tuning & Latency Benchmarks** | Measured latency between telemetry tick and wheel command is $< 2\text{ ms}$; CPU usage $< 1\%$ of one core. |
