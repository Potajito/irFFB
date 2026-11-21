# MAIRA DSP & Architecture Integration Plan for native Linux irFFB

## Executive Summary
This document outlines the architectural roadmap to port advanced Force Feedback (FFB) algorithms, digital signal processing (DSP) filters, empirical vehicle calibration, and machine learning prediction from **Marvin's AIRA (MAIRA)** into native Linux **`irFFB`** (`irffbd` + `irffb-gui`).

By integrating these features, Linux sim racers running iRacing through Proton and Winecarte will gain access to:
1. **Low-Latency 360 Hz Predictive Physics FFB** (eliminating the legacy 16–30 ms telemetry latency penalty).
2. **Empirical Yaw-Rate Understeer/Oversteer Calibration** with support for 100+ modern iRacing vehicles.
3. **Advanced DSP Dynamics:** 1€ Adaptive Smoothing, Sine-Eased Soft-Knee Limiting, 4-Quadrant Dynamic Damping, Transient Enhancement, and Curb/Crash Protection.

---

## Architecture Comparison & Target State

```
Current irFFB Linux Pipeline:
[Winecarte Telemetry] -> 60 Hz Yaw / Bumps (legacy ~15 car table)
                                  |
                                  v
[Proton /dev/uinput] -> 60 Hz DI -> 12-tap FIR -> 720 Hz Linear -> evdev [/dev/input/eventX]
                                                    (Hard Clipping)

Target Upgraded Pipeline:
                                 +-------------------------------------------------------------+
                                 |  Winecarte Telemetry (/dev/shm/irsdk_mirror)                |
                                 |  • SteeringWheelTorque_ST[6] (360 Hz)                       |
                                 |  • YawRate, V_y, PitchRate, ShockVel_ST                     |
                                 +-------------------------------------------------------------+
                                                                |
                        +---------------------------------------+---------------------------------------+
                        |                                                                               |
                        v                                                                               v
             [Mode A: Predictive 360 Hz]                                                   [Mode B: Direct Filter 720 Hz]
             • Frame Anchoring (Sample 5)                                                  • Proton /dev/uinput 60 Hz In
             • 24-tap + 4-aux NLMS Predictor                                               • 12-tap FIR Upsampler to 720 Hz
             • Strength Re-expansion (11.5–14 ms lead)                                     • 60 Hz Predictor (aux kinematics)
                        |                                                                               |
                        +---------------------------------------+---------------------------------------+
                                                                |
                                                                v
                                                 [Universal DSP Effects Engine]
                                                 • Empirical Yaw-Rate Understeer/Oversteer
                                                 • 1€ (One Euro) Adaptive Filter
                                                 • 4-Quadrant Situational Dynamic Damping
                                                 • Curb & Crash Attenuation Modules
                                                 • Transient Enhancer & Slew Compressor
                                                 • Soft-Knee Sine-Eased Limiter (MathZ)
                                                                |
                                                                v
                                                  [Physical Wheel Output Loop]
                                                  • 720 Hz (1,380 µs monotonic real-time)
                                                  • evdev ioctl(EVIOCSFF) / EV_FF
```

---

## Phase 1: High-Impact Math & Usability Enhancements
**Goal:** Upgrade the existing Direct Filter 720 Hz engine with soft limiting, crash/curb protection, and empirical vehicle understeer curves without changing daemon threading.

### Step 1.1: Sine-Eased Soft-Knee Limiter (`MathZ.Compression`)
- **Location:** `src/dsp/effects.cpp`, `src/dsp/effects.h`
- **Problem:** Hard clamping at `max_force` creates harsh flat-topping, destroying tire texture when approaching peak cornering load.
- **Implementation:**
  - Implement the continuous, sine-eased soft knee compressor:
    - Below knee start ($|x| \le \text{Threshold} - \frac{W}{2}$): bit-exact pass-through.
    - Inside knee ($|x| < \text{Threshold} + \frac{W}{2}$):
      $$t = |x| - \text{Threshold} + \frac{W}{2}$$
      $$\delta = \frac{1}{2}\cdot \text{Rate} \cdot \left(t - \frac{W}{\pi}\sin\left(\frac{\pi t}{W}\right)\right)$$
      $$\text{magnitude} = |x| - \delta$$
    - Above knee: compression slope $(1 - \text{Rate})$.
- **Verification:** Unit tests proving $C^1$ continuity (no derivative discontinuity) and elimination of harmonic distortion on clipped sine inputs.

### Step 1.2: Crash & Curb Protection Attenuation
- **Location:** `src/dsp/effects.cpp`, `src/dsp/ffb_engine.cpp`
- **Problem:** Direct-drive wheelbases can snap hands during high-speed curb strikes or heavy wall impacts.
- **Implementation:**
  - Ingest suspension shock deflection velocities (`LFshockVel_ST` / `RFshockVel_ST` or finite differences of `shockDefl_ST`) and vehicle G-forces (`LatAccel`, `LongAccel`).
  - When threshold is exceeded, latch an attenuation scale $\alpha = 1.0 - \text{Reduction}$ for $\text{HoldDuration}$, then ramp back linearly to $1.0$ over $\text{RecoveryTime}$.
  - Apply multiplicative scaling on the output torque before the final driver stage.

### Step 1.3: Empirical Yaw-Rate Understeer & Calibration Importer
- **Location:** `src/dsp/car_profiles.h`, `src/dsp/effects.cpp`, `tools/import_calibration.py`
- **Problem:** Current `irFFB` understeer only works for ~15 cars from 2017 using arbitrary constants.
- **Implementation:**
  - Build a tool to compile MAIRA's 100+ CSV calibration tables ([InnoSetup/Calibration/*.csv](file:///var/mnt/crucial/MarvinsAIRARefactored/InnoSetup/Calibration/)) into an optimized C++ binary/lookup format (`car_calibrations.bin` or embedded struct tables).
  - Calculate normalized yaw rate:
    $$\text{YawRate}_{\text{norm}} = \frac{|\text{YawRate}| \times \frac{180}{\pi}}{\text{Speed}_{\text{kph}}}$$
  - Compute deviation:
    $$\Delta \text{YawRate} = \text{YawRate}_{\text{norm}} - \text{ExpectedYawRate}(\text{SteeringWheelAngle})$$
  - Scale understeer force proportionally when $\Delta \text{YawRate} < 0$.
  - Provide fallback interpolation for uncalibrated cars.

---

## Phase 2: Advanced Adaptive Filtering & Dynamic Damping
**Goal:** Deliver smooth, noise-free direct-drive feedback and eliminate hands-off oscillations.

### Step 2.1: 1€ (One Euro) Adaptive Smoothing Filter
- **Location:** `src/dsp/adaptive_smoother.h`, `src/dsp/adaptive_smoother.cpp`
- **Implementation:**
  - Implement Casiez et al.'s 1€ filter:
    $$\alpha = \frac{r}{r + 1}, \quad r = 2\pi \cdot f_c \cdot \Delta t$$
    $$f_c = \min\left(f_{\text{floor}} + k \cdot |\dot{x}_{\text{filtered}}|, f_{\text{max}}\right)$$
  - Floor cutoff $f_{\text{floor}} \approx 1\text{–}15\text{ Hz}$ when stationary/straight, scaling up to $180\text{ Hz}$ on rapid movements.
  - Replaces or supplements static FIR filtering to eliminate high-frequency hash without phase lag.

### Step 2.2: 4-Quadrant Situational Dynamic Damping
- **Location:** `src/dsp/dynamic_damping.h`, `src/dsp/dynamic_damping.cpp`
- **Implementation:**
  - Track wheel motion vs FFB torque across four quadrants:
    1. *Accelerating with Torque:* FFB is flinging the wheel (hands off / snap-back) $\rightarrow$ **Full Damping (1.0)**.
    2. *Decelerating with Torque:* Driver catching the rotating wheel $\rightarrow$ **Moderate Damping (0.6)**.
    3. *Accelerating against Torque:* Driver turning into corner $\rightarrow$ **Zero Damping (0.0)**.
    4. *Decelerating against Torque:* FFB resisting steering $\rightarrow$ **Zero Damping (0.0)**.
  - Smooth quadrant transitions via blended torque bands and attack/release envelopes ($10\text{ ms} / 150\text{ ms}$).

### Step 2.3: Transient Enhancer & Slew Rate Limiting
- **Location:** `src/dsp/transient_enhancer.h`
- **Implementation:**
  - Extract high-frequency transient deviation from a one-pole body reference.
  - Scale attack transients while damping decays to accentuate tire scrub and edge transitions without ringing.
  - Slew rate compression ($\Delta \tau / \Delta t$) with configurable ratio and knee.

---

## Phase 3: True 360 Hz Predictive Telemetry Pipeline
**Goal:** Unleash iRacing's full 360 Hz internal physics FFB without the 16–30 ms latency penalty.

### Step 3.1: Ingestion of `SteeringWheelTorque_ST[6]`
- **Location:** `src/telemetry/irsdk_linux.cpp`, `src/telemetry/irsdk_linux.h`
- **Implementation:**
  - Update `irsdk_linux` to map and parse `SteeringWheelTorque_ST` (array of 6 `float` samples per frame).
  - Snapshot auxiliary kinematics: `SteeringWheelAngle`, `SteeringWheelVelocity`, `VelocityY`, and compute `PitchAcceleration = (PitchRate - PrevPitchRate) * 60.0f`.
  - Double-buffered, lock-free seqlock handoff between telemetry receiver thread and real-time FFB engine thread.

### Step 3.2: C++20 SIMD Port of `PredictionModule` (NLMS Filter Bank)
- **Location:** `src/dsp/nlms_predictor.h`, `src/dsp/nlms_predictor.cpp`
- **Algorithm Architecture:**
  - **Ring Buffer:** 64-element history of raw 360 Hz torque and auxiliary channels.
  - **Frame Anchoring:**
    - For target sub-ticks within the delivered frame: read exact known values.
    - For target sub-ticks beyond sample 5: extrapolate using depth-specific filter weights anchored at sample 5.
  - **Feature Vector:**
    - 24 torque history lags ($360\text{ Hz}$).
    - 6 frame-spaced ($60\text{ Hz}$) taps for each of the 4 aux channels (Angle, WheelVel, $V_y$, PitchAcc).
    - 1 adaptive bias term scaled to `MaxForce`.
  - **Online NLMS Update:**
    - Step size $\mu = 0.25$, guard $\epsilon = 10^{-3}$.
    - Evaluate error against newly arrived sample 5, update weights, predict next horizon.
  - **Strength Re-expansion:**
    $$\tau_{\text{out}} = \tau_{\text{current}} + \text{clamp}\left((\tau_{\text{pred}} - \tau_{\text{current}}) \times \text{Strength}, -\text{Limit}, \text{Limit}\right)$$
    Default: Horizon K6, Strength 150%, Limit 5.0 Nm.

### Step 3.3: Dual-Mode Engine Architecture in `irffbd`
- Support user-selectable modes in `irffbd`:
  - `Mode 1: Direct Filter 720 Hz` (intercepts Proton virtual wheel FFB).
  - `Mode 2: Predictive 360 Hz / 720 Hz` (pure low-latency telemetry FFB).

---

## Phase 4: GUI, Socket Protocol & User Control (`irffb-gui`)
**Goal:** Expose all tuning knobs and live diagnostics in the Linux desktop GUI.

### Step 4.1: UNIX Socket Protocol Extensions
- **Location:** `src/daemon/ipc_server.cpp`, `gui/ipc_client.py`
- Add schema parameters:
  - `soft_limiter_enabled`, `soft_limiter_knee`, `soft_limiter_ratio`
  - `crash_protection_enabled`, `crash_protection_threshold`
  - `curb_protection_enabled`, `curb_protection_threshold`
  - `adaptive_smoother_amount`
  - `dynamic_damping_strength`
  - `prediction_enabled`, `prediction_horizon`, `prediction_strength`, `prediction_limit`
  - `car_calibration_profile`

### Step 4.2: PySide6 UI Pages & Visualization
- **Location:** `gui/main_window.py`, `gui/tabs/`
- Add dedicated tuning tabs or expanders:
  - **Dynamics & Protection:** Sliders for soft limiter, crash/curb safety, and dynamic damping.
  - **Predictor Tuning:** Visual latency reduction indicator (displaying estimated lead in ms).
  - **Vehicle Calibration:** Car selector with live yaw-rate deviation meter and custom calibration trigger.

---

## Phase 5: Verification, Benchmarking & Acceptance Criteria
**Goal:** Prove stability, real-time safety, and performance.

### Step 5.1: Mathematical Unit & DSP Test Suite
- Port MAIRA's test suite to `tests/`:
  - `test_compression`: verify soft knee smoothness and clamping bounds.
  - `test_one_euro`: verify frequency response at static vs high slew rates.
  - `test_nlms_predictor`: verify convergence on synthetic and recorded telemetry waveforms.
  - `test_dynamic_damping`: verify 4-quadrant state classification.

### Step 5.2: Real-Time Constraint Validation
- Ensure 720 Hz real-time output loop never exceeds $1,380\ \mu\text{s}$ cadence.
- Benchmark SIMD NLMS prediction loop: target $< 50\ \mu\text{s}$ execution time on x86_64.
- Zero heap allocations during live processing (`noexcept`, statically pre-allocated buffers).

### Step 5.3: In-Sim Validation Under Proton
- Run iRacing in Wine/Proton with Winecarte telemetry active.
- Confirm zero underruns, accurate oversteer/understeer feedback, and lack of hands-off wheel oscillations.
