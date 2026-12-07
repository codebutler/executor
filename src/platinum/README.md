# Platinum Appearance Manager

Native ROMlib port of Mac OS 8/9 Platinum (Silver) chrome + Appearance Manager
APIs, driven by the reverse engineering in
[`codebutler/appearence`](https://github.com/codebutler/appearence).

## Activation

```
executor --appearance platinum [--platinum-scheme <name>] [--platinum-highlight <name>]
```

21 color schemes (`Silver` default, `Sapphire`, `Emerald`, `Crimson`, etc.) and
18 highlight colors (`Lavender` default, `Crimson`, `Sapphire`, etc.) are
built in.

## Sources

| File | Role |
|---|---|
| `appearance_mgr.cpp` | Gestalt init, client registration, `0xAA74` DrawTheme*/SetTheme*/GetTheme* |
| `../include/rsys/appearance_mgr.h` | Public header & `PlatinumPortGuard` |
| `../../multiversal/defs/Appearance.yaml` | Multiversal trap/API definitions |
| `wdef_platinum.cpp` | WDEF 63 (utility), 64 (document), 65 (modal/modeless), 66 (movable modal), 67 (floating) |
| `cdef_platinum.cpp` | Push/check/radio/icon buttons (CDEF 23), scrollbars (CDEF 24), popups (CDEF 25) |
| `cdef_zoo_platinum.cpp` | Full CDEF 2..31 control zoo + 68k proc handle stubs |
| `menu_platinum.cpp` | Menu bar bevel, highlight color, and beveled divider hooks |
| `theme_data.{h,cpp}` | 21 color schemes, 18 highlight colors, active color tables |
| `theme_qd.cpp` | QuickDraw drawing helpers, 4bpp/1bpp blit, 1-bit monochrome degradation |
| `theme_glyphs_data.inc` | WDEF 64, CDEF 23, CDEF 24 extracted glyph data |
| `theme_glyphs_zoo.inc` | WDEF 67, CDEF 3/4/6/7/8/12 extracted glyph data |
| `tools/extract_glyphs.py` | Regenerates `theme_glyphs_zoo.inc` from `codebutler/appearence` |
| `../../tests/platinum.cpp` | Unit & visual gallery tests for M2–M4 |
| `../../scripts/platinum_visual_diff.py` | Visual diff & PNG gallery harness |

Glyphs extracted from `appearence` binary resources and Python data dumps —
data only, not runnable Apple code.

Wired into `src/CMakeLists.txt` and called from `main.cpp` via
`pc_platinum_init()` after `InitResources()`.
