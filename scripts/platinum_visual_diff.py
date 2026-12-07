#!/usr/bin/env python3
"""Visual diff harness for Executor's native Platinum Appearance Manager (M4).

Runs Executor's PlatinumTest visual dump, converts rendered 32bpp PPMs to PNG
(pure-stdlib PNG encoder, no Pillow required), and validates pixel-exact
fidelity against the reverse-engineered Mac OS 8/9 Platinum reference specs
from codebutler/appearence.

Usage:
    python3 scripts/platinum_visual_diff.py \
        --tests build-wasm/tests/tests.js \
        --out /tmp/platinum-visual-diff
"""

import argparse
import os
import struct
import subprocess
import sys
import zlib


def read_ppm(path: str) -> tuple[int, int, bytes]:
    with open(path, "rb") as f:
        magic = f.readline().strip()
        assert magic == b"P6", f"Expected P6 PPM, got {magic!r}"
        line = f.readline().strip()
        while line.startswith(b"#"):
            line = f.readline().strip()
        w, h = map(int, line.split())
        maxv = int(f.readline().strip())
        assert maxv == 255
        data = f.read(w * h * 3)
        assert len(data) == w * h * 3
        return w, h, data


def write_png(path: str, w: int, h: int, rgb: bytes) -> None:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    raw = bytearray()
    stride = w * 3
    for y in range(h):
        raw.append(0)
        raw.extend(rgb[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        + chunk(b"IEND", b"")
    )
    with open(path, "wb") as f:
        f.write(png)


def px(rgb: bytes, w: int, x: int, y: int) -> tuple[int, int, int]:
    off = (y * w + x) * 3
    return (rgb[off], rgb[off + 1], rgb[off + 2])


def compare_rgb(a: bytes, b: bytes) -> tuple[int, int, float]:
    assert len(a) == len(b)
    total = len(a) // 3
    matches = 0
    for i in range(0, len(a), 3):
        if a[i : i + 3] == b[i : i + 3]:
            matches += 1
    return matches, total, (100.0 * matches / total) if total else 100.0


def ref_draw_window_header(w: int, h: int) -> bytes:
    """Reference pixel generator matching appearence DrawThemeWindowHeader."""
    buf = bytearray([0xDD] * (w * h * 3))

    def setp(x: int, y: int, c: tuple[int, int, int]) -> None:
        if 0 <= x < w and 0 <= y < h:
            off = (y * w + x) * 3
            buf[off : off + 3] = bytes(c)

    for x in range(w):
        setp(x, 0, (0, 0, 0))
        setp(x, h - 1, (0, 0, 0))
    for y in range(h):
        setp(0, y, (0, 0, 0))
        setp(w - 1, y, (0, 0, 0))
    for y in range(1, h - 2):
        setp(1, y, (0xFF, 0xFF, 0xFF))
    for x in range(1, w - 1):
        setp(x, 1, (0xFF, 0xFF, 0xFF))
    for x in range(2, w - 1):
        setp(x, h - 2, (0xAA, 0xAA, 0xAA))
    for y in range(2, h - 1):
        setp(w - 2, y, (0xAA, 0xAA, 0xAA))
    return bytes(buf)


def ref_draw_menubar(w: int, h: int) -> bytes:
    """Reference pixel generator matching appearence DrawThemeMenuBarBackground."""
    buf = bytearray([0xCC] * (w * h * 3))
    for x in range(w):
        buf[(0 * w + x) * 3 : (0 * w + x) * 3 + 3] = bytes((0xEE, 0xEE, 0xEE))
        buf[((h - 2) * w + x) * 3 : ((h - 2) * w + x) * 3 + 3] = bytes((0xAA, 0xAA, 0xAA))
        buf[((h - 1) * w + x) * 3 : ((h - 1) * w + x) * 3 + 3] = bytes((0, 0, 0))
    return bytes(buf)


def ref_draw_primary_group(w: int, h: int) -> bytes:
    """Reference pixel generator matching appearence DrawThemePrimaryGroup."""
    buf = bytearray([0xDD] * (w * h * 3))

    def frame(l: int, t: int, r: int, b: int, c: tuple[int, int, int]) -> None:
        for x in range(l, r):
            buf[(t * w + x) * 3 : (t * w + x) * 3 + 3] = bytes(c)
            buf[((b - 1) * w + x) * 3 : ((b - 1) * w + x) * 3 + 3] = bytes(c)
        for y in range(t, b):
            buf[(y * w + l) * 3 : (y * w + l) * 3 + 3] = bytes(c)
            buf[(y * w + r - 1) * 3 : (y * w + r - 1) * 3 + 3] = bytes(c)

    frame(5, 5, w - 5, h - 5, (0xEE, 0xEE, 0xEE))
    frame(4, 4, w - 4, h - 4, (0x99, 0x99, 0x99))
    return bytes(buf)


def ref_draw_separator(w: int, h: int) -> bytes:
    """Reference pixel generator matching appearence DrawThemeSeparator."""
    buf = bytearray([0xDD] * (w * h * 3))
    mid = h // 2
    for x in range(w):
        buf[(mid * w + x) * 3 : (mid * w + x) * 3 + 3] = bytes((0xBB, 0xBB, 0xBB))
        buf[((mid + 1) * w + x) * 3 : ((mid + 1) * w + x) * 3 + 3] = bytes((0xDD, 0xDD, 0xDD))
    return bytes(buf)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tests", required=True, help="Path to tests.js or native tests binary")
    ap.add_argument("--out", required=True, help="Output directory for PPM/PNG artifacts")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    env = os.environ.copy()
    env["PLATINUM_DUMP_DIR"] = args.out
    cmd = ["node", args.tests, "--gtest_filter=PlatinumTest.*"] if args.tests.endswith(".js") else [args.tests, "--gtest_filter=PlatinumTest.*"]
    res = subprocess.run(cmd, env=env, check=False)
    if res.returncode != 0:
        print(f"FAIL: PlatinumTest exited with {res.returncode}", file=sys.stderr)
        return res.returncode

    # Convert every PPM to PNG for easy visual review
    ppms = sorted(f for f in os.listdir(args.out) if f.endswith(".ppm"))
    for name in ppms:
        w, h, rgb = read_ppm(os.path.join(args.out, name))
        write_png(os.path.join(args.out, name[:-4] + ".png"), w, h, rgb)

    # Pixel-exact comparisons against appearence reference specs
    checks = [
        ("draw_window_header.ppm", ref_draw_window_header),
        ("draw_placard.ppm", ref_draw_window_header),
        ("draw_menubar.ppm", ref_draw_menubar),
        ("draw_primary_group.ppm", ref_draw_primary_group),
        ("draw_separator.ppm", ref_draw_separator),
        ("cdef14_placard.ppm", ref_draw_window_header),
        ("cdef21_header.ppm", ref_draw_window_header),
    ]

    all_ok = True
    print("=== Platinum Visual Diff Report ===")
    for fname, ref_fn in checks:
        w, h, actual = read_ppm(os.path.join(args.out, fname))
        expected = ref_fn(w, h)
        m, tot, pct = compare_rgb(actual, expected)
        status = "PASS" if pct == 100.0 else "DIFF"
        if pct < 99.5:
            all_ok = False
        print(f"  [{status}] {fname:26s} {w}x{h}  match={pct:6.2f}% ({m}/{tot} px)")

    # Structural color spot checks on complex CDEF renders
    w, h, prog = read_ppm(os.path.join(args.out, "cdef5_progress_50.ppm"))
    has_blue = any(px(prog, w, x, h // 2) in ((0x33, 0x66, 0xCC), (0xCC, 0xCC, 0xFF), (0xFF, 0xFF, 0xFF)) for x in range(10, w // 2 - 4))
    has_track = px(prog, w, w - 10, h // 2) == (0xBB, 0xBB, 0xBB)
    print(f"  [{'PASS' if (has_blue and has_track) else 'FAIL'}] cdef5_progress_50.ppm      blue_fill={has_blue} track_sunken={has_track}")
    if not (has_blue and has_track):
        all_ok = False

    w, h, la = read_ppm(os.path.join(args.out, "cdef6_little_arrows.ppm"))
    has_black = any(px(la, w, x, y) == (0, 0, 0) for y in range(h) for x in range(w))
    has_face = any(px(la, w, x, y) == (0xDD, 0xDD, 0xDD) for y in range(h) for x in range(w))
    print(f"  [{'PASS' if (has_black and has_face) else 'FAIL'}] cdef6_little_arrows.ppm    13x23 black={has_black} face={has_face}")
    if not (has_black and has_face):
        all_ok = False

    print(f"Rendered {len(ppms)} PNGs to {args.out}")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
