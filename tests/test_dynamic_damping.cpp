#include "test_helpers.h"
#include "dsp/dynamic_damping.h"

#include <cmath>
#include <vector>

using namespace irffb;
using namespace irffb::test;

void testFourQuadrantClassification()
{
    std::printf("--- Testing 4-Quadrant Situational Dynamic Damping Classification ---\n");

    DynamicDamping dd(0.25f, 1000.0f, 0.50f);

    // Initial state
    check(!dd.isValid(), "Starts with state invalid");

    // Off-track handling
    dd.stepFrame(0.0f, false);
    check(!dd.isValid(), "Off track leaves state invalid");
    checkNear(dd.computeDampingTorque(15.0f, 20.0f), 0.0, 1e-5, "Off-track damping is strictly 0.0");

    // Initialize on track
    dd.stepFrame(0.0f, true);
    check(dd.isValid(), "First on-track frame validates state");

    // -------------------------------------------------------------
    // Quadrant 1: Accelerating with torque (hands-off snap-back)
    // -------------------------------------------------------------
    // Velocity > 0, Acceleration > 0, Torque > 0 (FFB driving wheel in direction of motion)
    dd.reset();
    dd.stepFrame(0.0f, true);
    dd.stepFrame(0.05f, true); // initial velocity ~ 3 rad/s
    dd.stepFrame(0.18f, true); // acceleration > 0 (speeding up)
    check(dd.velocity() > 0.0f, "Q1: Velocity is positive");
    check(dd.acceleration() > 0.0f, "Q1: Acceleration is positive");

    // Feed positive torque along with motion (+15 Nm) at 720 Hz
    for (int i = 0; i < 40; ++i) {
        dd.computeDampingTorque(15.0f, 20.0f);
    }
    std::printf("  Q1 (Snap-back / hands-off): Weight=%.3f, DampingTorque=%.2f Nm\n",
                dd.situationalWeight(), dd.dampingOutput());
    check(dd.situationalWeight() > 0.75f, "Q1: Weight rises toward 1.0 (AcceleratingWithTorqueWeight)");
    check(dd.dampingOutput() < -0.5f, "Q1: Damping torque actively opposes motion (< 0 when vel > 0)");

    // -------------------------------------------------------------
    // Quadrant 2: Decelerating with torque (driver catching spinning wheel)
    // -------------------------------------------------------------
    // Velocity > 0, Acceleration < 0 (slowing down), Torque still > 0
    dd.stepFrame(0.19f, true); // small angle increment -> velocity drops -> acceleration < 0
    check(dd.velocity() > 0.0f, "Q2: Velocity is still positive");
    check(dd.acceleration() < 0.0f, "Q2: Acceleration is negative (decelerating)");

    for (int i = 0; i < 120; ++i) {
        dd.computeDampingTorque(15.0f, 20.0f);
    }
    std::printf("  Q2 (Catching wheel): Weight=%.3f, DampingTorque=%.2f Nm\n",
                dd.situationalWeight(), dd.dampingOutput());
    checkRange(dd.situationalWeight(), 0.35, 0.85, "Q2: Weight converges toward moderate 0.60 level");

    // -------------------------------------------------------------
    // Quadrant 3: Accelerating against torque (driver turning into corner)
    // -------------------------------------------------------------
    // Driver steering CCW (vel > 0, accel > 0), aligning torque resists CW (torque < 0)
    dd.reset();
    dd.stepFrame(0.0f, true);
    dd.stepFrame(0.05f, true);
    dd.stepFrame(0.18f, true); // speeding up CCW

    // Feed opposing aligning torque (-15 Nm) at 720 Hz
    for (int i = 0; i < 40; ++i) {
        dd.computeDampingTorque(-15.0f, 20.0f);
    }
    std::printf("  Q3 (Driver steering against FFB): Weight=%.3f, DampingTorque=%.2f Nm\n",
                dd.situationalWeight(), dd.dampingOutput());
    checkNear(dd.situationalWeight(), 0.0, 0.05, "Q3: Weight is 0.0 (no impedance to driver effort)");
    checkNear(dd.dampingOutput(), 0.0, 0.05, "Q3: Zero damping torque experienced by driver");

    // -------------------------------------------------------------
    // Quadrant 4: Decelerating against torque (FFB resisting steering)
    // -------------------------------------------------------------
    // Driver slowing down turn (vel > 0, accel < 0), aligning torque still resisting (-15 Nm)
    dd.stepFrame(0.19f, true);
    for (int i = 0; i < 40; ++i) {
        dd.computeDampingTorque(-15.0f, 20.0f);
    }
    std::printf("  Q4 (Decelerating against FFB): Weight=%.3f, DampingTorque=%.2f Nm\n",
                dd.situationalWeight(), dd.dampingOutput());
    checkNear(dd.situationalWeight(), 0.0, 0.05, "Q4: Weight is 0.0 (DeceleratingAgainstTorqueWeight)");
    checkNear(dd.dampingOutput(), 0.0, 0.05, "Q4: Zero damping torque in Quadrant 4");
}

void testAttackAndReleaseDynamics()
{
    std::printf("--- Testing Attack vs Release Envelope Dynamics ---\n");
    // Attack is 10 ms (fast rise), Release is 150 ms (slow release)
    DynamicDamping dd(0.30f, 1000.0f, 0.50f);
    dd.stepFrame(0.0f, true);
    dd.stepFrame(0.05f, true);
    dd.stepFrame(0.20f, true); // accelerating with positive velocity

    // Measure ticks to rise from 0 to 0.5 weight (attack)
    int attack_ticks = 0;
    while (dd.situationalWeight() < 0.50f && attack_ticks < 100) {
        dd.computeDampingTorque(15.0f, 20.0f, 1.0f / 720.0f);
        ++attack_ticks;
    }
    const float attack_time_ms = static_cast<float>(attack_ticks) * (1000.0f / 720.0f);
    std::printf("  Attack time to 50%% weight: %d ticks (%.2f ms)\n", attack_ticks, attack_time_ms);
    check(attack_time_ms < 15.0f, "Attack envelope rises rapidly (< 15 ms)");

    // Switch to opposing torque (release)
    int release_ticks = 0;
    while (dd.situationalWeight() > 0.20f && release_ticks < 500) {
        dd.computeDampingTorque(-15.0f, 20.0f, 1.0f / 720.0f);
        ++release_ticks;
    }
    const float release_time_ms = static_cast<float>(release_ticks) * (1000.0f / 720.0f);
    std::printf("  Release time to decay < 20%%: %d ticks (%.2f ms)\n", release_ticks, release_time_ms);
    check(release_time_ms > 40.0f, "Release envelope decays slowly (> 40 ms, prevents sudden torque notch)");
}

void testEnergyDissipationAndSaturation()
{
    std::printf("--- Testing Strict Energy Dissipation & Saturation Cap ---\n");
    DynamicDamping dd(0.50f, 500.0f, 0.40f); // 40% cap on 25 Nm = 10 Nm cap
    const float max_force = 25.0f;
    const float cap_limit = 0.40f * max_force; // 10.0 Nm

    // Positive velocity sweep
    dd.stepFrame(0.0f, true);
    dd.stepFrame(1.0f, true); // 60 rad/s (~10 rev/s)
    dd.stepFrame(3.0f, true); // accelerating with torque

    for (float torque : {5.0f, 15.0f, 30.0f, 50.0f}) {
        for (int i = 0; i < 30; ++i) {
            const float damp = dd.computeDampingTorque(torque, max_force);
            // Damping torque must strictly oppose velocity: vel > 0 => damp <= 0
            check(damp <= 0.0f, "Damping torque is strictly dissipative (opposes velocity)");
            // Absolute damping must not exceed cap
            check(std::abs(damp) <= cap_limit + 0.05f, "Damping torque is saturated at cap limit");
        }
    }

    // Negative velocity sweep (turning clockwise)
    dd.reset();
    dd.stepFrame(0.0f, true);
    dd.stepFrame(-1.0f, true);
    dd.stepFrame(-3.0f, true); // accelerating with negative torque (-20 Nm)

    for (int i = 0; i < 30; ++i) {
        const float damp = dd.computeDampingTorque(-20.0f, max_force);
        // Damping torque must oppose negative velocity: vel < 0 => damp >= 0
        check(damp >= 0.0f, "Negative velocity damping torque is strictly positive");
        check(damp <= cap_limit + 0.05f, "Negative velocity damping saturated at cap");
    }
}

void testWheelOscillationSuppressionSimulation()
{
    std::printf("--- Testing Hands-Off Steering Wheel Oscillation Suppression Simulation ---\n");
    // Direct-drive steering wheel dynamics:
    // I * theta_ddot + b_mech * theta_dot + k_align * theta = tau_damping
    // Moment of inertia I = 0.05 kg*m^2 (typical direct drive rim)
    // Mechanical damping b_mech = 0.02 N*m*s/rad (very light friction)
    // Self-aligning stiffness k_align = 40.0 N*m/rad (strong tire centering)
    // Initial displacement theta_0 = 0.5 rad (~28 deg)
    const float I = 0.05f;
    const float b_mech = 0.02f;
    const float k_align = 40.0f;
    const float dt = 1.0f / 720.0f;
    const int total_ticks = 720; // 1.0 second simulation

    // Case 1: Undamped baseline (no dynamic damping)
    float theta_undamped = 0.5f;
    float omega_undamped = 0.0f;
    float max_theta_late_undamped = 0.0f;

    for (int t = 0; t < total_ticks; ++t) {
        const float tau_align = -k_align * theta_undamped;
        const float alpha = (tau_align - b_mech * omega_undamped) / I;
        omega_undamped += alpha * dt;
        theta_undamped += omega_undamped * dt;
        if (t > 360) { // after 0.5 seconds
            max_theta_late_undamped = std::max(max_theta_late_undamped, std::abs(theta_undamped));
        }
    }

    // Case 2: With Dynamic Damping active
    DynamicDamping dd(0.35f, 500.0f, 0.60f);
    float theta_damped = 0.5f;
    float omega_damped = 0.0f;
    float max_theta_late_damped = 0.0f;

    for (int t = 0; t < total_ticks; ++t) {
        if (t % 12 == 0) {
            dd.stepFrame(theta_damped, true, 1.0f / 60.0f);
        }
        const float tau_align = -k_align * theta_damped;
        const float tau_damp = dd.computeDampingTorque(tau_align, 25.0f, dt);

        const float alpha = (tau_align + tau_damp - b_mech * omega_damped) / I;
        omega_damped += alpha * dt;
        theta_damped += omega_damped * dt;
        if (t > 360) { // after 0.5 seconds
            max_theta_late_damped = std::max(max_theta_late_damped, std::abs(theta_damped));
        }
    }

    std::printf("  Hands-off oscillation late amplitude (>0.5s):\n");
    std::printf("    Without Dynamic Damping: max |theta| = %.3f rad (sustained oscillation)\n",
                max_theta_late_undamped);
    std::printf("    With Dynamic Damping:    max |theta| = %.3f rad (damped out)\n",
                max_theta_late_damped);

    check(max_theta_late_undamped > 0.30f, "Undamped system sustains hands-off resonance (>0.30 rad)");
    check(max_theta_late_damped < 0.10f, "Dynamic Damping calms hands-off oscillation to <0.10 rad within 0.5s");
}

int main()
{
    std::printf("=== Running test_dynamic_damping (MAIRA Step 5.1 Verification) ===\n");
    testFourQuadrantClassification();
    testAttackAndReleaseDynamics();
    testEnergyDissipationAndSaturation();
    testWheelOscillationSuppressionSimulation();

    if (g_failures == 0) {
        std::printf(">>> ALL DYNAMIC DAMPING TESTS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d DYNAMIC DAMPING TEST(S) FAILED! <<<\n", g_failures);
    return 1;
}
