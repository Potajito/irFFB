#!/usr/bin/env python3
"""
tools/import_calibration.py

Compiles MAIRA's 100+ car calibration CSV curves into an optimized binary lookup
table format (car_calibrations.bin) for native Linux irFFB.
"""

import argparse
import bisect
import glob
import os
import struct
import sys

MAGIC = b"MCAL"
VERSION = 1
MIN_ANGLE_DEG = -540
MAX_ANGLE_DEG = 540
NUM_POINTS = MAX_ANGLE_DEG - MIN_ANGLE_DEG + 1  # 1081 points


def parse_csv_file(file_path):
    with open(file_path, "r", encoding="utf-8", errors="replace") as f:
        lines = [line.strip() for line in f if line.strip()]

    if len(lines) < 3:
        return None

    # Line 1: version, CarScreenName, CarSetupName
    meta_parts = [p.strip() for p in lines[0].split(",")]
    if len(meta_parts) < 3:
        car_name = os.path.basename(file_path).split(" - ")[0]
        setup_name = "baseline"
    else:
        car_name = meta_parts[1]
        setup_name = meta_parts[2]

    # Line 2: header (e.g. "Steering Wheel Angle,Yaw Rate")
    # Remaining lines: angle, yaw_rate
    angles = []
    yaw_rates = []
    for line in lines[2:]:
        parts = line.split(",")
        if len(parts) >= 2:
            try:
                angles.append(float(parts[0]))
                yaw_rates.append(float(parts[1]))
            except ValueError:
                continue

    if len(angles) < 5:
        return None

    return {
        "car_name": car_name,
        "setup_name": setup_name,
        "angles": angles,
        "yaw_rates": yaw_rates,
    }


def compute_expected_yaw_curve(angles, yaw_rates):
    num_recorded = len(angles)
    expected = [0.0] * NUM_POINTS

    # angles is recorded in descending order
    neg_angles = [-a for a in angles]

    for angle_idx in range(NUM_POINTS):
        deg = float(angle_idx + MIN_ANGLE_DEG)
        neg_deg = -deg

        pos = bisect.bisect_left(neg_angles, neg_deg)
        if pos < num_recorded and neg_angles[pos] == neg_deg:
            expected[angle_idx] = yaw_rates[pos]
        else:
            next_idx = pos
            if next_idx <= 0:
                x0 = angles[0]
                x1 = angles[num_recorded // 4]
                y0 = yaw_rates[0]
                y1 = yaw_rates[num_recorded // 4]
                dx = x1 - x0
                slope = 0.0 if abs(dx) < 1e-12 else (y1 - y0) / dx
                expected[angle_idx] = y0 + slope * (deg - x0)
            elif next_idx >= num_recorded:
                last = num_recorded - 1
                x0 = angles[last - num_recorded // 4]
                x1 = angles[last]
                y0 = yaw_rates[last - num_recorded // 4]
                y1 = yaw_rates[last]
                dx = x1 - x0
                slope = 0.0 if abs(dx) < 1e-12 else (y1 - y0) / dx
                expected[angle_idx] = y1 + slope * (deg - x1)
            else:
                prev_idx = next_idx - 1
                x0 = angles[prev_idx]
                x1 = angles[next_idx]
                y0 = yaw_rates[prev_idx]
                y1 = yaw_rates[next_idx]
                t = (deg - x0) / (x1 - x0)
                expected[angle_idx] = y0 + t * (y1 - y0)

    # Window average (window = 20)
    averaged = [0.0] * NUM_POINTS
    window = 20
    for i in range(NUM_POINTS):
        tot = 0.0
        cnt = 0
        for offset in range(window):
            avg_idx = i + offset - window // 2
            if 0 <= avg_idx < NUM_POINTS:
                tot += expected[avg_idx]
                cnt += 1
        averaged[i] = tot / cnt

    # Fade edges
    max_steer = angles[0]
    min_steer = angles[-1]
    fade_window = 20.0
    for i in range(NUM_POINTS):
        deg = float(i + MIN_ANGLE_DEG)
        left_fade = min(1.0, max(0.0, min(i / fade_window, (deg - min_steer) / fade_window)))
        right_fade = min(1.0, max(0.0, min((NUM_POINTS - i - 1.0) / fade_window, (max_steer - deg) / fade_window)))
        center_fade = min(1.0, max(0.0, expected[i] / 0.25)) if expected[i] > 0 else 0.0
        blend = left_fade * center_fade * right_fade
        expected[i] = expected[i] + (averaged[i] - expected[i]) * blend

    return expected


def write_binary(profiles, output_path):
    os.makedirs(os.path.dirname(os.path.abspath(output_path)), exist_ok=True)
    with open(output_path, "wb") as f:
        # Header: magic(4), version(uint32), num_profiles(uint32), min_angle(int32), max_angle(int32), num_points(uint32)
        header = struct.pack(
            "<4sIIiiI",
            MAGIC,
            VERSION,
            len(profiles),
            MIN_ANGLE_DEG,
            MAX_ANGLE_DEG,
            NUM_POINTS,
        )
        f.write(header)

        # Profiles
        for p in profiles:
            car_bytes = p["car_name"].encode("utf-8")[:63].ljust(64, b"\x00")
            setup_bytes = p["setup_name"].encode("utf-8")[:63].ljust(64, b"\x00")
            f.write(car_bytes)
            f.write(setup_bytes)
            curve_bytes = struct.pack(f"<{NUM_POINTS}f", *p["curve"])
            f.write(curve_bytes)


def verify_binary(bin_path):
    if not os.path.isfile(bin_path):
        print(f"[Error] File not found: {bin_path}")
        return False

    with open(bin_path, "rb") as f:
        header_data = f.read(24)
        if len(header_data) < 24:
            print("[Error] Header too short")
            return False

        magic, version, num_profiles, min_angle, max_angle, num_points = struct.unpack(
            "<4sIIiiI", header_data
        )
        if magic != MAGIC:
            print(f"[Error] Invalid magic: {magic}")
            return False

        print(f"Verified binary: magic={magic.decode()}, version={version}, profiles={num_profiles}, "
              f"angle range=[{min_angle}, {max_angle}], points={num_points}")

        for i in range(min(5, num_profiles)):
            entry_header = f.read(128)
            car_name = entry_header[:64].rstrip(b"\x00").decode("utf-8", errors="replace")
            setup_name = entry_header[64:].rstrip(b"\x00").decode("utf-8", errors="replace")
            curve_data = f.read(num_points * 4)
            curve = struct.unpack(f"<{num_points}f", curve_data)
            center_idx = -min_angle
            print(f"  Profile #{i+1}: '{car_name}' ({setup_name}) | Center: {curve[center_idx]:.4f}, "
                  f"+50deg: {curve[center_idx + 50]:.4f}, -50deg: {curve[center_idx - 50]:.4f}")

    return True


def main():
    parser = argparse.ArgumentParser(description="Compile MAIRA CSV calibrations into irFFB binary format.")
    parser.add_argument(
        "--input-dir",
        default="/var/mnt/crucial/MarvinsAIRARefactored/InnoSetup/Calibration",
        help="Path to directory containing MAIRA calibration CSV files",
    )
    parser.add_argument(
        "--output",
        default="data/car_calibrations.bin",
        help="Path to output binary file",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="Verify output binary after compilation",
    )
    args = parser.parse_args()

    csv_pattern = os.path.join(args.input_dir, "*.csv")
    csv_files = sorted(glob.glob(csv_pattern))
    if not csv_files:
        print(f"[Warning] No CSV files found matching {csv_pattern}")
        sys.exit(1)

    print(f"Found {len(csv_files)} calibration CSVs in {args.input_dir}")
    profiles = []
    seen = set()

    for file_path in csv_files:
        parsed = parse_csv_file(file_path)
        if not parsed:
            continue
        key = (parsed["car_name"].lower(), parsed["setup_name"].lower())
        if key in seen:
            continue
        seen.add(key)

        curve = compute_expected_yaw_curve(parsed["angles"], parsed["yaw_rates"])
        profiles.append({
            "car_name": parsed["car_name"],
            "setup_name": parsed["setup_name"],
            "curve": curve,
        })

    print(f"Successfully processed {len(profiles)} unique profiles")
    write_binary(profiles, args.output)
    print(f"Wrote binary database to {args.output} ({os.path.getsize(args.output)} bytes)")

    if args.verify or True:
        verify_binary(args.output)


if __name__ == "__main__":
    main()
