#!/usr/bin/env python3
"""Extract Platinum M2-M4 glyphs from codebutler/appearence into theme_glyphs_zoo.inc.

Data only (bitmaps/CLUTs extracted from original/*.bin and Python tables) —
never runnable Apple code.

Usage:
    python3 src/platinum/tools/extract_glyphs.py /path/to/appearence \
        src/platinum/theme_glyphs_zoo.inc
"""

import os
import struct
import sys


def fmt_bytes(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def pack_tab_rows(rows: list[str], total_rows: int) -> bytes:
    """Pack 12-char glyph rows ('.' = 0, '1'-'F' = 1..15) into 6 bytes/row."""
    out = bytearray()
    for r in range(total_rows):
        row = rows[r] if r < len(rows) else "." * 12
        for c in range(0, 12, 2):
            hi = 0 if row[c] == "." else int(row[c], 16)
            lo = 0 if row[c + 1] == "." else int(row[c + 1], 16)
            out.append((hi << 4) | lo)
    return bytes(out)


def main() -> None:
    if len(sys.argv) < 3:
        sys.exit("usage: extract_glyphs.py <appearence_dir> <out_inc>")
    app_dir = sys.argv[1]
    out_path = sys.argv[2]
    orig = os.path.join(app_dir, "original")

    # Parse pure-data constants from cdef3_slider.py and cdef8_tabs.py without PIL
    def load_py_consts(rel_path: str, names: list[str]) -> dict:
        import ast
        src = open(os.path.join(app_dir, rel_path)).read()
        tree = ast.parse(src)
        ns: dict = {}
        for node in tree.body:
            if isinstance(node, ast.Assign):
                for tgt in node.targets:
                    if isinstance(tgt, ast.Name) and tgt.id in names:
                        code = compile(ast.Expression(node.value), rel_path, "eval")
                        ns[tgt.id] = eval(code, {"__builtins__": {"bytes": bytes}}, ns)
        return ns

    cdef3 = load_py_consts(
        "appearance/cdefs/cdef3_slider.py",
        [
            "_THUMB_H_NORMAL", "_THUMB_H_PRESSED", "_THUMB_H_INACTIVE",
            "_THUMB_V_NORMAL", "_THUMB_V_PRESSED", "_THUMB_V_INACTIVE",
            "_MASK_H", "_MASK_V",
        ],
    )
    cdef8 = load_py_consts(
        "appearance/cdefs/cdef8_tabs.py",
        [
            "_LARGE_BODY", "_SMALL_BODY",
            "_LARGE_LEFT_MIN_X", "_LARGE_RIGHT_MAX_X",
            "_SMALL_LEFT_MIN_X", "_SMALL_RIGHT_MAX_X",
        ],
    )

    parts: list[str] = [
        "// Auto-extracted from codebutler/appearence — regenerate via",
        "//   python3 src/platinum/tools/extract_glyphs.py <appearence> src/platinum/theme_glyphs_zoo.inc",
        "#pragma once",
        "#include <stdint.h>",
        "namespace Executor { namespace platinum {",
        "",
    ]

    # 1. WDEF 67 (Floating window 10x10 glyphs)
    w67 = open(os.path.join(orig, "wdef_67.bin"), "rb").read()
    parts.append("/* WDEF 67 floating window 10x10 glyphs (wdef_67.bin) */")
    parts.append(
        "constexpr int kWdef67GlyphW = 10, kWdef67GlyphH = 10, "
        "kWdef67GlyphRowBytes = 8, kWdef67GlyphBytes = 80, kWdef67GlyphCount = 6;"
    )
    parts.append(
        "constexpr int kWdef67_1bppRowBytes = 2, kWdef67_1bppBytes = 20;"
    )
    parts.append(fmt_bytes("kWdef67GlyphActive", w67[0x2556 : 0x2556 + 6 * 80]))
    parts.append(fmt_bytes("kWdef67GlyphInactive", w67[0x2736 : 0x2736 + 6 * 80]))
    parts.append(fmt_bytes("kWdef67Glyph1bppNormal", w67[0x24DE : 0x24DE + 6 * 20]))
    parts.append(fmt_bytes("kWdef67Glyph1bppPressed", w67[0x2466 : 0x2466 + 6 * 20]))
    parts.append("")

    # 2. CDEF 3 (Slider 16x16 4bpp thumbs + 1bpp masks)
    parts.append("/* CDEF 3 slider 16x16 4bpp thumbs (normal/pressed/inactive) + 1bpp masks */")
    parts.append("constexpr int kSliderThumbSize = 16, kSliderThumbBytes = 128, kSliderMaskBytes = 32;")
    slider_h = (
        cdef3["_THUMB_H_NORMAL"]
        + cdef3["_THUMB_H_PRESSED"]
        + cdef3["_THUMB_H_INACTIVE"]
    )
    slider_v = (
        cdef3["_THUMB_V_NORMAL"]
        + cdef3["_THUMB_V_PRESSED"]
        + cdef3["_THUMB_V_INACTIVE"]
    )
    parts.append(fmt_bytes("kSliderThumbsH", slider_h))
    parts.append(fmt_bytes("kSliderThumbsV", slider_v))
    parts.append(fmt_bytes("kSliderMaskH", cdef3["_MASK_H"]))
    parts.append(fmt_bytes("kSliderMaskV", cdef3["_MASK_V"]))
    parts.append("")

    # 3. CDEF 4 (Disclosure triangle: 9 states x 24 bytes, 12x12 1bpp)
    c4 = open(os.path.join(orig, "cdef_4.bin"), "rb").read()
    parts.append("/* CDEF 4 disclosure triangle 12x12 1bpp glyphs (cdef_4.bin @ 0x1268) */")
    parts.append("constexpr int kCdef4Size = 12, kCdef4RowBytes = 2, kCdef4Bytes = 24, kCdef4Count = 9;")
    parts.append(fmt_bytes("kCdef4Glyphs", c4[0x1268 : 0x1268 + 9 * 24]))
    parts.append("")

    # 4. CDEF 6 (Little arrows: 4 states x 184 bytes, 13x23 4bpp)
    c6 = open(os.path.join(orig, "cdef_6.bin"), "rb").read()
    parts.append("/* CDEF 6 little arrows 13x23 4bpp glyphs (cdef_6.bin @ 0x017E) */")
    parts.append(
        "constexpr int kCdef6W = 13, kCdef6H = 23, kCdef6RowBytes = 8, "
        "kCdef6Bytes = 184, kCdef6Count = 4;"
    )
    parts.append(fmt_bytes("kCdef6Glyphs", c6[0x017E : 0x017E + 4 * 184]))
    parts.append("")

    # 5. CDEF 7 (Chasing arrows: 8 frames x 32 bytes, 16x16 1bpp, stride 64 @ 0x07E0)
    c7 = open(os.path.join(orig, "cdef_7.bin"), "rb").read()
    c7_frames = bytearray()
    for f in range(8):
        off = 0x07E0 + f * 64
        c7_frames.extend(c7[off : off + 32])
    parts.append("/* CDEF 7 chasing arrows 16x16 1bpp frames (cdef_7.bin @ 0x07E0) */")
    parts.append("constexpr int kCdef7Size = 16, kCdef7RowBytes = 2, kCdef7Bytes = 32, kCdef7Frames = 8;")
    parts.append(fmt_bytes("kCdef7FrameData", bytes(c7_frames)))
    parts.append("")

    # 6. CDEF 8 (Tab corner 4bpp body glyphs + fill masks)
    parts.append("/* CDEF 8 tab corner 4bpp body glyphs (12px wide, 6 bytes/row) */")
    parts.append(
        "constexpr int kTabCornerW = 12, kTabCornerRowBytes = 6, "
        "kTabLargeRows = 24, kTabSmallRows = 19;"
    )
    large_packed = b"".join(pack_tab_rows(g, 24) for g in cdef8["_LARGE_BODY"])
    small_packed = b"".join(pack_tab_rows(g, 19) for g in cdef8["_SMALL_BODY"])
    parts.append(fmt_bytes("kTabLargeBody", large_packed))
    parts.append(fmt_bytes("kTabSmallBody", small_packed))
    parts.append(fmt_bytes("kTabLargeLeftMinX", bytes(cdef8["_LARGE_LEFT_MIN_X"])))
    parts.append(fmt_bytes("kTabLargeRightMaxX", bytes(cdef8["_LARGE_RIGHT_MAX_X"])))
    parts.append(fmt_bytes("kTabSmallLeftMinX", bytes(cdef8["_SMALL_LEFT_MIN_X"])))
    parts.append(fmt_bytes("kTabSmallRightMaxX", bytes(cdef8["_SMALL_RIGHT_MAX_X"])))
    parts.append("")

    # 7. CDEF 12 (Popup arrows: 16 1bpp glyphs — [small?1:0][disabled?1:0][dir 0..3])
    c12 = open(os.path.join(orig, "cdef_12.bin"), "rb").read()
    parts.append("/* CDEF 12 popup arrow 1bpp glyphs (cdef_12.bin) */")
    parts.append("struct Cdef12Glyph { uint8_t w; uint8_t h; uint16_t rows[9]; };")
    parts.append("/* Index: (small ? 8 : 0) + (disabled ? 4 : 0) + dir (0=E,1=W,2=N,3=S) */")
    parts.append("static const Cdef12Glyph kCdef12Glyphs[16] = {")
    tables = [
        (0x1D6, 26),  # large active
        (0x23E, 26),  # large disabled
        (0x136, 20),  # small active
        (0x186, 20),  # small disabled
    ]
    for base, stride in tables:
        for d in range(4):
            off = base + d * stride
            top, left, bottom, right = struct.unpack(">hhhh", c12[off : off + 8])
            w = right - left
            h = bottom - top
            words = []
            for row in range(9):
                if row < h:
                    ro = off + 8 + row * 2
                    words.append(struct.unpack(">H", c12[ro : ro + 2])[0])
                else:
                    words.append(0)
            wstr = ", ".join(f"0x{wd:04X}" for wd in words)
            parts.append(f"    {{ {w}, {h}, {{ {wstr} }} }},")
    parts.append("};")
    parts.append("")
    parts.append("}}")

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w") as f:
        f.write("\n".join(parts) + "\n")
    print(f"Wrote {out_path} ({os.path.getsize(out_path)} bytes)")


if __name__ == "__main__":
    main()
