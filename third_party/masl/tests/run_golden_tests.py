#!/usr/bin/env python3
"""
Golden-frame regression test runner for masl_export.
Verifies:
  - Offscreen rendering succeeds on every test script
  - Rendering is deterministic across identical runs
  - Expected visual invariants (trim progression, clip masking, --var override diff)
  - Optional exact SHA-256 golden hash verification (--update-golden to record)
"""
import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

TESTS = [
    ("01_trim_dash",  "tests/scripts/01_trim_dash.masl",  []),
    ("02_grad_clip",  "tests/scripts/02_grad_clip.masl",  []),
    ("03_noise_rand", "tests/scripts/03_noise_rand.masl", []),
    ("04_data_vars",  "tests/scripts/04_data_vars.masl",  ["--var", "title=Q4"]),
    ("05_cache_layer","tests/scripts/05_cache_layer.masl",[]),
    ("06_camera_fx",  "tests/scripts/06_camera_fx.masl",  []),
    ("09_layer_post_shader", "tests/scripts/09_layer_post_shader.masl", []),
    ("10_particles_physics", "tests/scripts/10_particles_physics.masl", []),
]

W, H, FPS, DUR = 320, 180, 10, 0.5
FRAME_BYTES = W * H * 4


def run_export(exporter: str, script: str, extra_args: list[str]) -> tuple[bytes | None, str]:
    cmd = [
        exporter, script,
        "--raw-stdout",
        "--width", str(W),
        "--height", str(H),
        "--fps", str(FPS),
        "--duration", str(DUR),
        *extra_args,
    ]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    err = proc.stderr.decode("utf-8", errors="replace")
    if proc.returncode != 0:
        return None, err
    return proc.stdout, err


def pixel_at(frame: bytes, x: int, y: int) -> tuple[int, int, int, int]:
    idx = (y * W + x) * 4
    return frame[idx], frame[idx + 1], frame[idx + 2], frame[idx + 3]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--exporter", required=True)
    ap.add_argument("--update-golden", action="store_true")
    args = ap.parse_args()

    golden_path = Path("tests/golden_hashes.json")
    golden = {}
    if golden_path.exists() and not args.update_golden:
        golden = json.loads(golden_path.read_text(encoding="utf-8"))

    new_golden = {}
    for name, script, extra in TESTS:
        raw1, err1 = run_export(args.exporter, script, extra)
        if raw1 is None:
            if "Failed to initialize GLFW" in err1 or "Failed to create offscreen OpenGL" in err1:
                print(f"[SKIP] No OpenGL display available for headless render tests: {err1.strip()}")
                return 0
            print(f"[FAIL] {name}: exporter returned non-zero:\n{err1}", file=sys.stderr)
            return 1

        expected_frames = int(round(DUR * FPS))
        if len(raw1) != expected_frames * FRAME_BYTES:
            print(f"[FAIL] {name}: expected {expected_frames * FRAME_BYTES} bytes, got {len(raw1)}", file=sys.stderr)
            return 1

        # Verify deterministic re-run
        raw2, _ = run_export(args.exporter, script, extra)
        if raw2 != raw1:
            print(f"[FAIL] {name}: non-deterministic output across identical runs", file=sys.stderr)
            return 1

        digest = hashlib.sha256(raw1).hexdigest()
        new_golden[name] = digest

        frames = [raw1[i * FRAME_BYTES:(i + 1) * FRAME_BYTES] for i in range(expected_frames)]

        if name == "01_trim_dash":
            assert frames[0] != frames[-1], "01_trim_dash animation did not progress"
        elif name == "02_grad_clip":
            # Pixel outside clip box (10,10) vs inside clip radial center (160,90)
            p_out = pixel_at(frames[0], 10, 10)
            p_in  = pixel_at(frames[0], 160, 90)
            assert p_in[0] > p_out[0] + 60, f"02_grad_clip inner radial highlight missing: out={p_out}, in={p_in}"
        elif name == "04_data_vars":
            raw_q1, _ = run_export(args.exporter, script, ["--var", "title=Q1"])
            assert raw_q1 != raw1, "04_data_vars --var title=Q4 did not change rendered frame"
        elif name == "05_cache_layer":
            assert frames[0] != frames[-1], "05_cache_layer offset_x parallax did not move cached layer"
        elif name == "06_camera_fx":
            assert frames[0] != frames[-1], "06_camera_fx camera rotate/zoom did not animate"

        elif name == "09_layer_post_shader":
            assert frames[0] != frames[-1], "09 shader_rect did not animate"
            wall = {pixel_at(frames[0], x, y)[:3] for x in range(5, 155, 10) for y in range(5, 175, 10)}
            assert len(wall) >= 3, f"09 shader_rect pattern missing: {wall}"
            assert max(pixel_at(frames[0], 190, 60)[:3]) < 8, "09 shader_rect ignored clip {}"
            assert max(pixel_at(frames[0], 210, 30)[:3]) < 8, "09 layer post did not move its layer"
            r, g, b, _ = pixel_at(frames[0], 290, 30)
            assert r > 40 and abs(r - g) < 10, f"09 layer post chain not applied: {(r, g, b)}"
            r, g, b, _ = pixel_at(frames[0], 210, 110)
            assert g > 245 and r < 8 and b < 8, f"09 layer post leaked into another layer: {(r, g, b)}"

        elif name == "10_particles_physics":
            assert frames[0] != frames[-1], "10 nothing falls"
            r, g, b, _ = pixel_at(frames[0], 160, 140)
            assert r > 200 and g > 150 and b < 110, f"10 the crate is not where it starts: {(r, g, b)}"
            r, g, b, _ = pixel_at(frames[-1], 160, 140)
            assert r < 120, f"10 the kick did not move the crate: {(r, g, b)}"
            lit = sum(max(pixel_at(frames[-1], x, y)[:3]) > 60 for x in range(20, 120) for y in range(40, 140))
            assert lit > 60, f"10 too few particles: {lit}"

        if name in golden and not args.update_golden:
            if golden[name] != digest:
                print(f"[FAIL] {name}: golden hash mismatch (expected {golden[name]}, got {digest})", file=sys.stderr)
                return 1

        print(f"[PASS] {name}: {expected_frames} frames, sha256={digest[:16]}...")

    if args.update_golden:
        golden_path.write_text(json.dumps(new_golden, indent=2) + "\n", encoding="utf-8")
        print(f"Updated {golden_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
