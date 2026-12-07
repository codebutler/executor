/* Platinum Appearance Manager Control Zoo — CDEF 2..31.
 * Direct port of codebutler/appearence/appearance/cdefs/cdef*.py plus
 * CDEF 15 (Clock) from CDEF_FINDINGS.md / Appearance SDK 1.0.4.
 *
 * Supported CDEF resource IDs (procID >> 4):
 *   2:  Bevel button (small/normal/large)
 *   3:  Slider (H/V, sunken track, 16x16 4bpp masked thumb, 3D beveled ticks)
 *   4:  Disclosure triangle (12x12 1bpp glyphs, 9 states, auto-toggle)
 *   5:  Progress bar (determinate 6-color 3D bevel + indeterminate barber pole)
 *   6:  Little arrows (13x23 4bpp stepper glyphs, up/down parts)
 *   7:  Chasing arrows (16x16 1bpp 8-frame spinner)
 *   8:  Tabs (Large/Small x N/S/E/W, 12px 4bpp corner glyphs, 3D tab pane)
 *   9:  Separator line (H/V 2-line bevel)
 *  10:  Group box (Primary 2-layer / Secondary L-bevel + title break)
 *  11:  Image well (white fill + outward sunken bevel)
 *  12:  Popup arrow (16 1bpp glyphs: large/small x active/disabled x E/W/N/S)
 *  14:  Placard (DrawThemePlacard)
 *  15:  Clock (Time / TimeSeconds / Date / MonthYear, live GetDateTime)
 *  16:  User pane (container)
 *  17:  Edit text (white/inactive fill, sunken bevel, focus ring, text/password)
 *  18:  Static text (word-wrapped TETextBox, active black / inactive #777)
 *  19:  Picture (white fill + DrawPicture)
 *  20:  Icon / Icon suite (white fill + PlotIconID/PlotCIcon/PlotIcon)
 *  21:  Window header / List view header
 *  22:  List box (white/inactive fill, sunken bevel, focus ring)
 *  23:  Push / Check / Radio / Icon push buttons (delegates to C_cdef0/platinum)
 *  24:  Scrollbar (delegates to C_cdef16/platinum)
 *  25:  Popup button (delegates to C_cdef1008/platinum)
 *  26:  Radio group (container)
 * 27..31: Safe no-op Platinum stubs
 */
#include <base/common.h>
#include <base/functions.impl.h>
#include <base/traps.impl.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <ControlMgr.h>
#include <FontMgr.h>
#include <TextEdit.h>
#include <Iconutil.h>
#include <OSUtil.h>
#include <ToolboxUtil.h>
#include <ResourceMgr.h>
#include <MemoryMgr.h>
#include <Appearance.h>

#include <rsys/appearance_mgr.h>
#include <quickdraw/cquick.h>
#include <ctl/ctl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "theme_data.h"
#include "theme_glyphs_zoo.inc"

using namespace Executor;

namespace
{
/* Part codes from Appearance SDK Controls.h */
constexpr INTEGER kPartNone = 0;
constexpr INTEGER kPartButton = 10;
constexpr INTEGER kPartUpButton = 20;
constexpr INTEGER kPartDownButton = 21;
constexpr INTEGER kPartPageUp = 22;
constexpr INTEGER kPartPageDown = 23;
constexpr INTEGER kPartTriangle = 127;
constexpr INTEGER kPartIndicator = 129;

inline bool ctl_is_disabled(ControlHandle c)
{
    return (CTL_HILITE(c) & 0xFF) >= 0xFE;
}

inline bool ctl_is_pressed(ControlHandle c)
{
    int h = CTL_HILITE(c) & 0xFF;
    return h != 0 && h < 0xFE;
}

inline void lerp_rgb(const uint8_t a[3], const uint8_t b[3], int num, int den,
                     uint8_t out[3])
{
    for(int i = 0; i < 3; ++i)
        out[i] = (uint8_t)((int)a[i] + ((int)b[i] - (int)a[i]) * num / den);
}

void draw_centered_pstr(ConstStringPtr s, const Rect &r, uint8_t r8,
                        uint8_t g8, uint8_t b8, int font_id = 0,
                        int font_size = 12)
{
    if(!s || !s[0])
        return;
    TextFont(font_id);
    TextSize(font_size);
    TextFace(0);
    TextMode(srcOr);
    platinum_fore(r8, g8, b8);
    INTEGER tw = StringWidth(s);
    INTEGER tx = (r.left + r.right - tw) / 2;
    INTEGER ty = (r.top + r.bottom) / 2 + (font_size <= 10 ? 3 : 4);
    MoveTo(tx, ty);
    DrawString(s);
}

/* =========================================================================
 * CDEF 2 — Bevel Button (cdef2_bevel_button.py)
 * ========================================================================= */
struct BevelLayer { uint8_t tl, br, corner; };

void draw_bevel_layers(const Rect &r, const BevelLayer *layers, int count)
{
    for(int i = 0; i < count; ++i)
    {
        INTEGER l = r.left + i;
        INTEGER t = r.top + i;
        INTEGER ri = r.right - 1 - i;
        INTEGER b = r.bottom - 1 - i;
        if(l >= ri || t >= b)
            break;
        uint8_t tl = layers[i].tl, br = layers[i].br, cn = layers[i].corner;
        platinum_pixel(l, b, cn, cn, cn);
        platinum_pixel(ri, t, cn, cn, cn);
        platinum_vline(l, t, b - 1, tl, tl, tl);
        platinum_hline(t, l, ri - 1, tl, tl, tl);
        platinum_hline(b, l + 1, ri, br, br, br);
        platinum_vline(ri, t + 1, b, br, br, br);
    }
}

void draw_cdef2_bevel_button(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool pressed = ctl_is_pressed(c);
    bool toggled = (CTL_VALUE(c) != 0);

    int v = var & 3; /* 0=small(2), 1=normal(3), 2=large(4) */
    int num_layers = (v == 0) ? 2 : (v == 2) ? 4 : 3;

    static const BevelLayer kNormS[2] = { {0x66,0x33,0x55}, {0xFF,0x88,0xCC} };
    static const BevelLayer kNormN[3] = { {0x66,0x33,0x55}, {0xCC,0x77,0xAA}, {0xFF,0x99,0xCC} };
    static const BevelLayer kNormL[4] = { {0x66,0x33,0x55}, {0xCC,0x55,0xAA}, {0xEE,0x77,0xBB}, {0xFF,0x99,0xCC} };

    static const BevelLayer kPresS[2] = { {0x11,0x44,0x22}, {0x55,0xAA,0x77} };
    static const BevelLayer kPresN[3] = { {0x11,0x44,0x22}, {0x44,0xBB,0x77}, {0x66,0x99,0x88} };
    static const BevelLayer kPresL[4] = { {0x11,0x44,0x22}, {0x33,0xBB,0x44}, {0x44,0xAA,0x77}, {0x66,0x99,0x88} };

    static const BevelLayer kInacS[2] = { {0xAA,0x99,0xAA}, {0xDD,0xDD,0xDD} };
    static const BevelLayer kInacN[3] = { {0xAA,0x99,0xAA}, {0xDD,0xDD,0xDD}, {0xDD,0xDD,0xDD} };
    static const BevelLayer kInacL[4] = { {0xAA,0x88,0x99}, {0xDD,0xDD,0xDD}, {0xDD,0xDD,0xDD}, {0xDD,0xDD,0xDD} };

    static const BevelLayer kInacTS[2] = { {0x77,0x99,0x88}, {0xBB,0xBB,0xBB} };
    static const BevelLayer kInacTN[3] = { {0x77,0x99,0x88}, {0xBB,0xBB,0xBB}, {0xBB,0xBB,0xBB} };
    static const BevelLayer kInacTL[4] = { {0x77,0x99,0x88}, {0xBB,0xBB,0xBB}, {0xBB,0xBB,0xBB}, {0xBB,0xBB,0xBB} };

    uint8_t fill_v;
    const BevelLayer *layers;
    if(!active)
    {
        if(toggled)
        {
            fill_v = 0xBB;
            layers = (v == 0) ? kInacTS : (v == 2) ? kInacTL : kInacTN;
        }
        else
        {
            fill_v = 0xDD;
            layers = (v == 0) ? kInacS : (v == 2) ? kInacL : kInacN;
        }
    }
    else if(pressed || toggled)
    {
        fill_v = 0x88;
        layers = (v == 0) ? kPresS : (v == 2) ? kPresL : kPresN;
    }
    else
    {
        fill_v = 0xCC;
        layers = (v == 0) ? kNormS : (v == 2) ? kNormL : kNormN;
    }

    Rect inner;
    SetRect(&inner, r.left + num_layers, r.top + num_layers,
            r.right - num_layers, r.bottom - num_layers);
    if(inner.right > inner.left && inner.bottom > inner.top)
        platinum_paint_rect(&inner, fill_v, fill_v, fill_v);

    draw_bevel_layers(r, layers, num_layers);

    uint8_t tc = !active ? 0x88 : pressed ? 0xFF : 0x00;
    draw_centered_pstr(CTL_TITLE(c), r, tc, tc, tc);
}

/* =========================================================================
 * CDEF 3 — Slider (cdef3_slider.py)
 * ========================================================================= */
void slider_thumb_center(ControlHandle c, INTEGER var, bool *out_horiz,
                         INTEGER *cx, INTEGER *cy)
{
    Rect r = CTL_RECT(c);
    bool horiz = (r.right - r.left) >= (r.bottom - r.top);
    *out_horiz = horiz;

    INTEGER minv = CTL_MIN(c);
    INTEGER maxv = CTL_MAX(c);
    INTEGER val = std::max(minv, std::min(maxv, (INTEGER)CTL_VALUE(c)));
    INTEGER range = maxv - minv;
    bool rev = (var & 0x04) != 0;
    INTEGER num = rev ? (maxv - val) : (val - minv);

    const INTEGER half = platinum::kSliderThumbSize / 2;
    if(horiz)
    {
        INTEGER start = r.left + half;
        INTEGER len = (r.right - half) - start;
        *cx = (range > 0 && len > 0) ? (INTEGER)(start + (LONGINT)num * len / range) : start;
        *cy = (r.top + r.bottom) / 2;
    }
    else
    {
        INTEGER start = r.top + half;
        INTEGER len = (r.bottom - half) - start;
        *cx = (r.left + r.right) / 2;
        *cy = (range > 0 && len > 0) ? (INTEGER)(start + (LONGINT)num * len / range) : start;
    }
}

void build_slider_clut(int state, RGBColor out[16])
{
    /* Default clut -20233 (Silver / inactive) */
    static const uint8_t kSilverClut[8][3] = {
        {0xEE,0xEE,0xEE}, {0xCC,0xCC,0xFF}, {0x99,0x99,0xFF}, {0x66,0x66,0xCC},
        {0x33,0x33,0x99}, {0x00,0x00,0x88}, {0x00,0x00,0x55}, {0x00,0x00,0x00},
    };
    /* Inactive bitmaps use nibbles 0x4..0xE grayscale */
    for(int i = 0; i < 16; ++i)
    {
        uint8_t v = (uint8_t)(i * 0x11);
        platinum_rgb(v, v, v, &out[i]);
    }
    if(state == 2)
        return;

    uint8_t acc[5][3];
    if(!platinum::active_accent_colors(acc))
    {
        for(int i = 0; i < 8; ++i)
            platinum_rgb(kSilverClut[i][0], kSilverClut[i][1], kSilverClut[i][2],
                         &out[i]);
        return;
    }

    const uint8_t black[3] = {0, 0, 0};
    const uint8_t *face = (state == 1) ? acc[3] : acc[0];
    uint8_t c1[3], c5[3], c6[3];
    lerp_rgb(acc[1], face, 1, 2, c1);
    lerp_rgb(acc[4], black, 1, 2, c5);
    lerp_rgb(acc[4], black, 3, 4, c6);

    platinum_rgb(0xEE, 0xEE, 0xEE, &out[0]);
    platinum_rgb(c1[0], c1[1], c1[2], &out[1]);
    platinum_rgb(face[0], face[1], face[2], &out[2]);
    platinum_rgb(acc[2][0], acc[2][1], acc[2][2], &out[3]);
    platinum_rgb(acc[4][0], acc[4][1], acc[4][2], &out[4]);
    platinum_rgb(c5[0], c5[1], c5[2], &out[5]);
    platinum_rgb(c6[0], c6[1], c6[2], &out[6]);
    platinum_rgb(0, 0, 0, &out[7]);
}

void draw_cdef3_slider(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool pressed = ctl_is_pressed(c);
    bool horiz;
    INTEGER cx, cy;
    slider_thumb_center(c, var, &horiz, &cx, &cy);

    /* Step 1: Sunken 5px track groove (sub_0884) */
    constexpr INTEGER kTrackW = 5;
    if(horiz)
    {
        INTEGER mid = (r.top + r.bottom) / 2;
        INTEGER gt = mid - kTrackW / 2;
        INTEGER gb = gt + kTrackW;
        Rect gr;
        SetRect(&gr, r.left, gt, r.right, gb);
        platinum_paint_rect(&gr, 0xEE, 0xEE, 0xEE);
        platinum_hline(gt, r.left, r.right - 1, 0x77, 0x77, 0x77);
        platinum_vline(r.left, gt, gb - 1, 0x77, 0x77, 0x77);
        platinum_hline(gb - 1, r.left, r.right - 1, 0xFF, 0xFF, 0xFF);
        platinum_vline(r.right - 1, gt, gb - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(gt + 1, r.left + 1, r.right - 2, 0xAA, 0xAA, 0xAA);
        platinum_vline(r.left + 1, gt + 1, gb - 2, 0xAA, 0xAA, 0xAA);
    }
    else
    {
        INTEGER mid = (r.left + r.right) / 2;
        INTEGER gl = mid - kTrackW / 2;
        INTEGER gr_r = gl + kTrackW;
        Rect gr;
        SetRect(&gr, gl, r.top, gr_r, r.bottom);
        platinum_paint_rect(&gr, 0xEE, 0xEE, 0xEE);
        platinum_hline(r.top, gl, gr_r - 1, 0x77, 0x77, 0x77);
        platinum_vline(gl, r.top, r.bottom - 1, 0x77, 0x77, 0x77);
        platinum_hline(r.bottom - 1, gl, gr_r - 1, 0xFF, 0xFF, 0xFF);
        platinum_vline(gr_r - 1, r.top, r.bottom - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(r.top + 1, gl + 1, gr_r - 2, 0xAA, 0xAA, 0xAA);
        platinum_vline(gl + 1, r.top + 1, r.bottom - 2, 0xAA, 0xAA, 0xAA);
    }

    /* Step 2: 16x16 4bpp masked thumb bitmap (sub_0c00).
     * Note: kSliderThumbsV / kSliderMaskV is the downward-pointing thumb (used
     * on horizontal sliders, pointing toward tick marks below the track), and
     * kSliderThumbsH / kSliderMaskH is the rightward-pointing thumb (used on
     * vertical sliders, pointing toward tick marks to the right of the track). */
    if(CTL_MAX(c) > CTL_MIN(c))
    {
        int state = !active ? 2 : pressed ? 1 : 0;
        const uint8_t *bmp = (horiz ? platinum::kSliderThumbsV : platinum::kSliderThumbsH)
            + state * platinum::kSliderThumbBytes;
        const uint8_t *msk = horiz ? platinum::kSliderMaskV : platinum::kSliderMaskH;
        RGBColor clut[16];
        build_slider_clut(state, clut);
        const INTEGER half = platinum::kSliderThumbSize / 2;
        platinum_blit_4bpp_masked(cx - half, cy - half, bmp, msk,
                                  platinum::kSliderThumbSize,
                                  platinum::kSliderThumbSize, 8, 2, clut, 0xE);
    }

    /* Step 3: 3D beveled tick marks when var & 0x02 (kControlSliderHasTickMarks) */
    if(var & 0x02)
    {
        int num_ticks = 5;
        if(CTL_REF_CON(c) >= 2 && CTL_REF_CON(c) <= 50)
            num_ticks = (int)CTL_REF_CON(c);
        uint8_t tc = active ? 0x00 : 0x77;
        const INTEGER half = platinum::kSliderThumbSize / 2;
        if(horiz)
        {
            INTEGER ty = (r.top + r.bottom) / 2 + half + 2;
            INTEGER tey = ty + 4;
            INTEGER start = r.left + half;
            INTEGER len = (r.right - half) - start;
            for(int i = 0; i < num_ticks; ++i)
            {
                INTEGER x = start + (i * len + (num_ticks - 1) / 2) / (num_ticks - 1);
                platinum_vline(x, ty, tey, tc, tc, tc);
                if(active)
                {
                    platinum_vline(x + 1, ty, tey + 1, 0x88, 0x88, 0x88);
                    platinum_pixel(x, tey + 1, 0x88, 0x88, 0x88);
                    platinum_vline(x - 1, ty - 1, tey, 0xFF, 0xFF, 0xFF);
                    platinum_pixel(x, ty - 1, 0xFF, 0xFF, 0xFF);
                }
            }
        }
        else
        {
            INTEGER tx = (r.left + r.right) / 2 + half + 2;
            INTEGER tex = tx + 4;
            INTEGER start = r.top + half;
            INTEGER len = (r.bottom - half) - start;
            for(int i = 0; i < num_ticks; ++i)
            {
                INTEGER y = start + (i * len + (num_ticks - 1) / 2) / (num_ticks - 1);
                platinum_hline(y, tx, tex, tc, tc, tc);
                if(active)
                {
                    platinum_hline(y + 1, tx, tex + 1, 0x88, 0x88, 0x88);
                    platinum_pixel(tex + 1, y, 0x88, 0x88, 0x88);
                    platinum_hline(y - 1, tx - 1, tex, 0xFF, 0xFF, 0xFF);
                    platinum_pixel(tx - 1, y, 0xFF, 0xFF, 0xFF);
                }
            }
        }
    }
}

/* =========================================================================
 * CDEF 4 — Disclosure Triangle (cdef4_disclosure.py)
 * ========================================================================= */
void draw_cdef4_disclosure(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool pressed = ctl_is_pressed(c);
    INTEGER val = CTL_VALUE(c);
    bool left_facing = (var & 1) != 0;

    int idx;
    if(val == 0)
    {
        if(left_facing)
            idx = !active ? 7 : pressed ? 4 : 1;
        else
            idx = !active ? 6 : pressed ? 3 : 0;
    }
    else
        idx = !active ? 8 : pressed ? 5 : 2;

    uint8_t col = !active ? 0x88 : pressed ? 0x44 : 0x00;
    INTEGER gx = (r.left + r.right - platinum::kCdef4Size) / 2;
    INTEGER gy = (r.top + r.bottom - platinum::kCdef4Size) / 2;
    const uint8_t *g = platinum::kCdef4Glyphs + idx * platinum::kCdef4Bytes;
    platinum_blit_1bpp(gx, gy, g, platinum::kCdef4Size, platinum::kCdef4Size,
                       platinum::kCdef4RowBytes, col, col, col);
}

/* =========================================================================
 * CDEF 5 — Progress Bar (cdef5_progress_bar.py)
 * ========================================================================= */
void draw_cdef5_progress(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    INTEGER L = r.left, T = r.top, R = r.right, B = r.bottom;
    if(R - L < 6 || B - T < 6)
        return;

    /* Outer 1px bevel */
    platinum_hline(T, L, R - 1, 0xAA, 0xAA, 0xAA);
    platinum_vline(L, T, B - 1, 0xAA, 0xAA, 0xAA);
    platinum_vline(R - 1, T, B - 1, 0xFF, 0xFF, 0xFF);
    platinum_hline(B - 1, L, R - 1, 0xFF, 0xFF, 0xFF);

    /* Inner black frame */
    Rect inner_frame;
    SetRect(&inner_frame, L + 1, T + 1, R - 1, B - 1);
    platinum_frame_rect(&inner_frame, 0, 0, 0);

    INTEGER il = L + 2, it = T + 2, ir = R - 2, ib = B - 2;
    INTEGER tw = ir - il, th = ib - it;
    if(tw <= 0 || th <= 0)
        return;

    /* Sunken track interior (FUN_00000a52) */
    Rect track;
    SetRect(&track, il, it, ir, ib);
    if(tw >= 5)
    {
        platinum_paint_rect(&track, 0xBB, 0xBB, 0xBB);
        platinum_vline(il, it, ib - 1, 0, 0, 0);
        platinum_vline(il + 1, it, ib - 1, 0x55, 0x55, 0x55);
        platinum_vline(il + 2, it, ib - 1, 0x88, 0x88, 0x88);
        platinum_hline(it, il + 2, ir - 2, 0x88, 0x88, 0x88);
        platinum_hline(ib - 1, il + 3, ir - 1, 0xDD, 0xDD, 0xDD);
        platinum_vline(ir - 1, it + 1, ib - 1, 0xDD, 0xDD, 0xDD);
        platinum_pixel(ir - 1, it, 0xBB, 0xBB, 0xBB);
    }
    else
        platinum_paint_rect(&track, 0xFF, 0xFF, 0xFF);

    INTEGER minv = CTL_MIN(c), maxv = CTL_MAX(c), val = CTL_VALUE(c);
    bool indeterminate = (minv >= maxv);

    uint8_t acc[5][3];
    bool has_acc = platinum::active_accent_colors(acc);

    if(indeterminate)
    {
        /* Barber pole — 10-step cylindrical pipe gradient (FUN_0000132a) */
        static const uint8_t kGrad[10] = {
            0x55, 0x77, 0xAA, 0xBB, 0xFF, 0xDD, 0xBB, 0x99, 0x77, 0x55
        };
        int anim = (val & 3) * 2;
        for(INTEGER x = 0; x < tw; ++x)
        {
            for(INTEGER y = 0; y < th; ++y)
            {
                uint8_t v = !active ? 0xCC : has_acc ? 0xDD : kGrad[(x + y + anim) % 10];
                platinum_pixel(il + x, it + y, v, v, v);
            }
        }
        return;
    }

    INTEGER clamped = std::max(minv, std::min(maxv, val));
    INTEGER fw = (INTEGER)((LONGINT)(clamped - minv) * tw / (maxv - minv));
    if(fw <= 0)
        return;

    INTEGER fl = il, ft = it, fr = il + fw, fb = ib;
    Rect fill_r;
    SetRect(&fill_r, fl, ft, fr, fb);
    if(!active)
    {
        platinum_paint_rect(&fill_r, 0xAA, 0xAA, 0xAA);
        return;
    }

    uint8_t base_r = has_acc ? acc[0][0] : 0x33;
    uint8_t base_g = has_acc ? acc[0][1] : 0x66;
    uint8_t base_b = has_acc ? acc[0][2] : 0xCC;
    platinum_paint_rect(&fill_r, base_r, base_g, base_b);

    /* 3D beveled indicator (FUN_00000d92) */
    if(fw > 4 && th > 4)
    {
        /* c3=#6666CC, c4=#333399, c6=#000055, c2=#9999FF, c1=#CCCCFF, WHITE */
        platinum_vline(fl, ft, fb - 1, 0x66, 0x66, 0xCC);
        platinum_hline(ft, fl, fl + 1, 0x66, 0x66, 0xCC);
        platinum_hline(ft + 1, fl + 2, fr - 2, 0x66, 0x66, 0xCC);
        platinum_pixel(fl + 1, fb - 2, 0x66, 0x66, 0xCC);
        platinum_hline(fb - 3, fl + 2, fr - 3, 0x66, 0x66, 0xCC);

        platinum_hline(ft, fl + 2, fr - 1, 0x33, 0x33, 0x99);
        platinum_pixel(fl + 1, fb - 1, 0x33, 0x33, 0x99);
        platinum_hline(fb - 2, fl + 2, fr - 2, 0x33, 0x33, 0x99);
        platinum_vline(fr - 2, ft + 2, fb - 2, 0x33, 0x33, 0x99);

        platinum_hline(fb - 1, fl + 2, fr - 1, 0x00, 0x00, 0x55);
        platinum_vline(fr - 1, ft + 1, fb - 1, 0x00, 0x00, 0x55);

        platinum_pixel(fl + 1, ft + 1, 0x99, 0x99, 0xFF);
        platinum_hline(ft + 2, fl + 2, fr - 3, 0x99, 0x99, 0xFF);
        platinum_hline(fb - 4, fl + 2, fr - 3, 0x99, 0x99, 0xFF);
        platinum_pixel(fl + 1, fb - 3, 0x99, 0x99, 0xFF);

        platinum_pixel(fl + 1, ft + 2, 0xCC, 0xCC, 0xFF);
        platinum_hline(ft + 3, fl + 2, fr - 3, 0xCC, 0xCC, 0xFF);
        if(ft + 5 < fb)
        {
            platinum_vline(fr - 3, ft + 3, ft + 5, 0xCC, 0xCC, 0xFF);
            platinum_hline(ft + 5, fl + 2, fr - 3, 0xCC, 0xCC, 0xFF);
        }
        platinum_pixel(fl + 1, fb - 4, 0xCC, 0xCC, 0xFF);

        platinum_vline(fl + 1, ft + 3, std::min<INTEGER>(ft + 4, fb - 1), 0xFF, 0xFF, 0xFF);
        if(ft + 4 < fb)
            platinum_hline(ft + 4, fl + 2, fr - 4, 0xFF, 0xFF, 0xFF);
        if(fb - 5 >= ft)
            platinum_pixel(fl + 1, fb - 5, 0xFF, 0xFF, 0xFF);
    }
}

/* =========================================================================
 * CDEF 6 — Little Arrows (cdef6_little_arrows.py)
 * ========================================================================= */
void draw_cdef6_little_arrows(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    int hilite = CTL_HILITE(c) & 0xFF;
    int idx = (hilite >= 0xFE) ? 3
            : (hilite == kPartUpButton) ? 1
            : (hilite == kPartDownButton) ? 2 : 0;

    RGBColor clut[16];
    for(int i = 0; i < 16; ++i)
        platinum_rgb(0xDD, 0xDD, 0xDD, &clut[i]);
    platinum_rgb(0xFF, 0xFF, 0xFF, &clut[0x0]);
    platinum_rgb(0xDD, 0xDD, 0xDD, &clut[0x1]);
    platinum_rgb(0xAA, 0xAA, 0xAA, &clut[0x2]);
    platinum_rgb(0x99, 0x99, 0x99, &clut[0x3]);
    platinum_rgb(0x88, 0x88, 0x88, &clut[0x4]);
    platinum_rgb(0x77, 0x77, 0x77, &clut[0x5]);
    platinum_rgb(0x55, 0x55, 0x55, &clut[0x6]);
    platinum_rgb(0x00, 0x00, 0x00, &clut[0xF]);

    const uint8_t *g = platinum::kCdef6Glyphs + idx * platinum::kCdef6Bytes;
    /* Blit all valid nibbles (0..6 and 0xF); skip 7..0xE. */
    const bool color = platinum_is_color_port();
    for(INTEGER row = 0; row < platinum::kCdef6H; ++row)
    {
        const uint8_t *rowp = g + row * platinum::kCdef6RowBytes;
        for(INTEGER col = 0; col < platinum::kCdef6W; ++col)
        {
            uint8_t b = rowp[col >> 1];
            uint8_t n = (col & 1) ? (b & 0xF) : ((b >> 4) & 0xF);
            if(n > 6 && n != 0xF)
                continue;
            if(color)
                RGBForeColor(&clut[n]);
            else
                ForeColor(n == 0xF || n >= 5 ? blackColor : whiteColor);
            Rect px;
            SetRect(&px, r.left + col, r.top + row, r.left + col + 1,
                    r.top + row + 1);
            PaintRect(&px);
        }
    }
}

/* =========================================================================
 * CDEF 7 — Chasing Arrows (cdef7_chasing_arrows.py)
 * ========================================================================= */
void draw_cdef7_chasing_arrows(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    int frame = ((int)CTL_VALUE(c)) & 7;
    uint8_t col = active ? 0x00 : 0x88;
    INTEGER cx = (r.left + r.right - platinum::kCdef7Size) / 2;
    INTEGER cy = (r.top + r.bottom - platinum::kCdef7Size) / 2;
    const uint8_t *bits = platinum::kCdef7FrameData + frame * platinum::kCdef7Bytes;
    platinum_blit_1bpp(cx, cy, bits, platinum::kCdef7Size, platinum::kCdef7Size,
                       platinum::kCdef7RowBytes, col, col, col);
}

/* =========================================================================
 * CDEF 8 — Tabs (cdef8_tabs.py)
 * ========================================================================= */
struct TabInfo
{
    std::vector<std::string> labels;
};

TabInfo collect_tab_labels(ControlHandle c)
{
    TabInfo info;
    /* Try 'tab#' resource with ID = CTL_MAX(c) (Appearance standard) */
    INTEGER maxv = CTL_MAX(c);
    if(maxv > 0)
    {
        Handle h = GetResource("tab#"_4, maxv);
        if(h && *h && GetHandleSize(h) >= 4)
        {
            const uint8_t *p = (const uint8_t *)*h;
            Size sz = GetHandleSize(h);
            int count = (p[2] << 8) | p[3];
            Size off = 4;
            for(int i = 0; i < count && off + 5 <= sz; ++i)
            {
                off += 4; /* iconSuiteID (2) + reserved? actually 4 bytes icon + pascal str */
                uint8_t len = p[off++];
                if(off + len > sz)
                    break;
                info.labels.emplace_back((const char *)(p + off), len);
                off += len;
                off += 4; /* reserved (4 bytes in ControlTabEntry) */
                if(off & 1)
                    ++off;
            }
        }
    }

    if(info.labels.empty())
    {
        /* Fallback: if CTL_TITLE has '|'-separated names, split; else "Tab 1".."Tab N" */
        StringPtr title = CTL_TITLE(c);
        if(title && title[0] > 0)
        {
            std::string s((const char *)title + 1, title[0]);
            size_t pos = 0;
            while(pos < s.size())
            {
                size_t bar = s.find('|', pos);
                if(bar == std::string::npos)
                {
                    info.labels.push_back(s.substr(pos));
                    break;
                }
                info.labels.push_back(s.substr(pos, bar - pos));
                pos = bar + 1;
            }
        }
        int n = std::max<int>(1, std::min<int>(12, maxv > 0 ? maxv : 3));
        if(info.labels.size() < 2 && maxv > 1 && info.labels.size() <= 1)
        {
            info.labels.clear();
            for(int i = 1; i <= n; ++i)
                info.labels.push_back("Tab " + std::to_string(i));
        }
    }
    return info;
}

void draw_tab_pane(const Rect &r, bool active)
{
    INTEGER L = r.left, T = r.top, R = r.right, B = r.bottom;
    platinum_paint_rect(&r, 0xEE, 0xEE, 0xEE);
    platinum_frame_rect(&r, active ? 0x00 : 0x55, active ? 0x00 : 0x55,
                        active ? 0x00 : 0x55);
    if(active)
    {
        platinum_vline(L + 1, T + 1, B - 3, 0xCC, 0xCC, 0xCC);
        platinum_hline(T + 1, L + 1, R - 3, 0xCC, 0xCC, 0xCC);
        platinum_hline(B - 2, L + 2, R - 2, 0x99, 0x99, 0x99);
        platinum_vline(R - 2, T + 2, B - 2, 0x99, 0x99, 0x99);

        platinum_vline(L + 2, T + 2, B - 3, 0xFF, 0xFF, 0xFF);
        platinum_hline(T + 2, L + 2, R - 4, 0xFF, 0xFF, 0xFF);
        platinum_hline(B - 3, L + 3, R - 3, 0xBB, 0xBB, 0xBB);
        platinum_vline(R - 3, T + 3, B - 3, 0xBB, 0xBB, 0xBB);
    }
}

void render_tab_corner(const uint8_t *packed, int total_rows, int height,
                       INTEGER x_off, INTEGER y_off, bool is_left,
                       const uint8_t *mask, int mask_len)
{
    int nrows = std::min(height, total_rows);
    for(int y = 0; y < nrows; ++y)
    {
        const uint8_t *rowp = packed + y * platinum::kTabCornerRowBytes;
        for(int x = 0; x < platinum::kTabCornerW; ++x)
        {
            if(y < mask_len)
            {
                if(is_left && x < mask[y])
                    continue;
                if(!is_left && x > mask[y])
                    continue;
            }
            uint8_t byte = rowp[x >> 1];
            uint8_t nib = (x & 1) ? (byte & 0xF) : ((byte >> 4) & 0xF);
            uint8_t v = (uint8_t)((15 - nib) * 0x11);
            platinum_pixel(x_off + x, y_off + y, v, v, v);
        }
    }
}

std::vector<INTEGER> calc_tab_widths(const std::vector<std::string> &labels,
                                     INTEGER total_w, int font_size)
{
    int n = (int)labels.size();
    std::vector<INTEGER> widths(n, 40);
    if(n == 0)
        return widths;

    TextFont(0);
    TextSize(font_size);
    TextFace(0);
    INTEGER sum = 0;
    for(int i = 0; i < n; ++i)
    {
        Str255 ps;
        size_t len = std::min<size_t>(255, labels[i].size());
        ps[0] = (uint8_t)len;
        std::memcpy(ps + 1, labels[i].data(), len);
        INTEGER tw = StringWidth(ps);
        widths[i] = std::max<INTEGER>(40, tw + 24);
        sum += widths[i];
    }

    if(sum <= total_w)
    {
        INTEGER extra = total_w - sum;
        INTEGER per = extra / n;
        for(int i = 0; i < n; ++i)
            widths[i] += per;
        widths[n - 1] += extra - per * n;
    }
    else if(sum > 0)
    {
        INTEGER used = 0;
        for(int i = 0; i < n - 1; ++i)
        {
            widths[i] = std::max<INTEGER>(28, (INTEGER)((LONGINT)widths[i] * total_w / sum));
            used += widths[i];
        }
        widths[n - 1] = std::max<INTEGER>(28, total_w - used);
    }
    return widths;
}

void draw_single_tab_north(const Rect &tr, const std::string &label,
                           bool selected, bool active, bool is_small)
{
    int pane_off = is_small ? 16 : 21;
    int glyph_h = selected ? (pane_off + 3) : pane_off;
    int actual_h = std::min<int>(glyph_h, tr.bottom - tr.top);

    const uint8_t *l_glyph, *r_glyph;
    int g_rows;
    if(active)
    {
        int li = selected ? 0 : 2;
        if(is_small)
        {
            g_rows = platinum::kTabSmallRows;
            l_glyph = platinum::kTabSmallBody + li * g_rows * 6;
            r_glyph = platinum::kTabSmallBody + (li + 1) * g_rows * 6;
        }
        else
        {
            g_rows = platinum::kTabLargeRows;
            l_glyph = platinum::kTabLargeBody + li * g_rows * 6;
            r_glyph = platinum::kTabLargeBody + (li + 1) * g_rows * 6;
        }
    }
    else
    {
        int li = selected ? 8 : 6;
        g_rows = platinum::kTabLargeRows;
        l_glyph = platinum::kTabLargeBody + li * g_rows * 6;
        r_glyph = platinum::kTabLargeBody + (li + 1) * g_rows * 6;
    }

    const uint8_t *l_mask = is_small ? platinum::kTabSmallLeftMinX : platinum::kTabLargeLeftMinX;
    const uint8_t *r_mask = is_small ? platinum::kTabSmallRightMaxX : platinum::kTabLargeRightMaxX;
    int mask_len = is_small ? 19 : 12;

    uint8_t fill_v = selected ? 0xEE : active ? 0xCC : 0xDD;
    INTEGER mid_l = tr.left + platinum::kTabCornerW;
    INTEGER mid_r = tr.right - platinum::kTabCornerW;
    if(mid_l < mid_r)
    {
        Rect mid;
        SetRect(&mid, mid_l, tr.top, mid_r, tr.bottom);
        platinum_paint_rect(&mid, fill_v, fill_v, fill_v);
        uint8_t fc = active ? 0x00 : 0x55;
        platinum_hline(tr.top, mid_l, mid_r - 1, fc, fc, fc);
    }

    render_tab_corner(l_glyph, g_rows, actual_h, tr.left, tr.top, true,
                      l_mask, mask_len);
    render_tab_corner(r_glyph, g_rows, actual_h, tr.right - platinum::kTabCornerW,
                      tr.top, false, r_mask, mask_len);

    if(mid_l < mid_r && active)
    {
        platinum_hline(tr.top + 1, mid_l, mid_r - 1, 0xCC, 0xCC, 0xCC);
        platinum_hline(tr.top + 2, mid_l, mid_r - 1, 0xFF, 0xFF, 0xFF);
    }

    if(!label.empty())
    {
        Str255 ps;
        size_t len = std::min<size_t>(255, label.size());
        ps[0] = (uint8_t)len;
        std::memcpy(ps + 1, label.data(), len);
        Rect label_r;
        SetRect(&label_r, tr.left, tr.top, tr.right, tr.top + pane_off);
        uint8_t tc = active ? 0x00 : 0x88;
        draw_centered_pstr(ps, label_r, tc, tc, tc, 0, is_small ? 10 : 12);
    }
}

void draw_cdef8_tabs(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool is_small = (var & 1) != 0;
    int orient = (var >> 1) & 3; /* 0=north, 1=south, 2=east, 3=west */
    int pane_off = is_small ? 16 : 21;

    TabInfo info = collect_tab_labels(c);
    int n = (int)info.labels.size();
    int sel = std::max(0, std::min(n - 1, (int)CTL_VALUE(c) - 1));

    if(orient == 0) /* North */
    {
        Rect pane;
        SetRect(&pane, r.left, r.top + pane_off, r.right, r.bottom);
        draw_tab_pane(pane, active);

        auto widths = calc_tab_widths(info.labels, (r.right - r.left) - 10,
                                      is_small ? 10 : 12);
        std::vector<Rect> trects(n);
        INTEGER x = r.left + 5;
        for(int i = 0; i < n; ++i)
        {
            INTEGER bot = (i == sel) ? (r.top + pane_off + 3) : (r.top + pane_off);
            SetRect(&trects[i], x, r.top, x + widths[i], bot);
            x += widths[i];
        }
        for(int i = 0; i < n; ++i)
            if(i != sel)
                draw_single_tab_north(trects[i], info.labels[i], false, active,
                                      is_small);
        if(sel >= 0 && sel < n)
            draw_single_tab_north(trects[sel], info.labels[sel], true, active,
                                  is_small);
    }
    else if(orient == 1) /* South */
    {
        INTEGER pb = r.bottom - pane_off;
        Rect pane;
        SetRect(&pane, r.left, r.top, r.right, pb);
        draw_tab_pane(pane, active);

        auto widths = calc_tab_widths(info.labels, (r.right - r.left) - 10,
                                      is_small ? 10 : 12);
        INTEGER x = r.left + 5;
        for(int i = 0; i < n; ++i)
        {
            bool is_sel = (i == sel);
            INTEGER tt = is_sel ? (pb - 3) : pb;
            INTEGER tb = r.bottom;
            uint8_t fill_v = is_sel ? 0xEE : active ? 0xCC : 0xDD;
            uint8_t fc = active ? 0x44 : 0x55;
            Rect fr;
            SetRect(&fr, x + 1, tt, x + widths[i] - 1, tb - 1);
            platinum_paint_rect(&fr, fill_v, fill_v, fill_v);
            platinum_vline(x, tt, tb - 5, fc, fc, fc);
            platinum_vline(x + widths[i] - 1, tt, tb - 5, fc, fc, fc);
            platinum_hline(tb - 1, x + 5, x + widths[i] - 6, fc, fc, fc);

            Str255 ps;
            size_t len = std::min<size_t>(255, info.labels[i].size());
            ps[0] = (uint8_t)len;
            std::memcpy(ps + 1, info.labels[i].data(), len);
            Rect lr;
            SetRect(&lr, x, tt, x + widths[i], tb);
            uint8_t tc = active ? 0x00 : 0x88;
            draw_centered_pstr(ps, lr, tc, tc, tc, 0, is_small ? 10 : 12);
            x += widths[i];
        }
    }
    else /* East (2) / West (3) */
    {
        Rect pane;
        if(orient == 3)
            SetRect(&pane, r.left + pane_off, r.top, r.right, r.bottom);
        else
            SetRect(&pane, r.left, r.top, r.right - pane_off, r.bottom);
        draw_tab_pane(pane, active);
    }
}

/* =========================================================================
 * CDEF 9 — Separator Line (cdef9_separator.py)
 * ========================================================================= */
void draw_cdef9_separator(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    uint8_t dark = active ? 0xBB : 0x88;
    uint8_t light = active ? 0xDD : 0xFF;
    INTEGER w = r.right - r.left, h = r.bottom - r.top;
    if(w >= h)
    {
        INTEGER mid = r.top + h / 2;
        platinum_hline(mid, r.left, r.right - 2, dark, dark, dark);
        platinum_hline(mid + 1, r.left + 1, r.right - 1, light, light, light);
    }
    else
    {
        INTEGER mid = r.left + w / 2;
        platinum_vline(mid, r.top, r.bottom - 2, dark, dark, dark);
        platinum_vline(mid + 1, r.top + 1, r.bottom - 1, light, light, light);
    }
}

/* =========================================================================
 * CDEF 10 — Group Box (cdef10_group_box.py)
 * ========================================================================= */
void draw_cdef10_group_box(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    /* Controls.h: 160..162 primary (var 0..2), 164..166 secondary (var 4..6). */
    bool is_secondary = ((var & 4) != 0);
    uint8_t outer = is_secondary ? (active ? 0xAA : 0xCC) : (active ? 0x99 : 0xBB);
    uint8_t inner = 0xEE;
    INTEGER L = r.left, T = r.top, R = r.right, B = r.bottom;

    StringPtr title = CTL_TITLE(c);
    if(title && title[0])
    {
        TextFont(0);
        TextSize(12);
        TextFace(0);
        TextMode(srcOr);
        INTEGER tw = StringWidth(title);
        INTEGER tx = L + 10;
        INTEGER gap_s = tx - 3;
        INTEGER gap_e = tx + tw + 3;

        if(is_secondary)
        {
            if(gap_s > L)
                platinum_hline(T, L, gap_s, outer, outer, outer);
            if(gap_e < R - 1)
                platinum_hline(T, gap_e, R - 2, outer, outer, outer);
            platinum_vline(L, T, B - 2, outer, outer, outer);
            platinum_hline(B - 1, L + 1, R - 1, inner, inner, inner);
            platinum_vline(R - 1, T + 1, B - 1, inner, inner, inner);
        }
        else
        {
            /* Inner highlight with gap */
            if(gap_s > L + 1)
                platinum_hline(T + 1, L + 1, gap_s, inner, inner, inner);
            if(gap_e < R - 2)
                platinum_hline(T + 1, gap_e, R - 2, inner, inner, inner);
            platinum_vline(L + 1, T + 1, B - 2, inner, inner, inner);
            platinum_vline(R - 2, T + 1, B - 2, inner, inner, inner);
            platinum_hline(B - 2, L + 1, R - 2, inner, inner, inner);
            /* Outer frame with gap */
            if(gap_s > L)
                platinum_hline(T, L, gap_s, outer, outer, outer);
            if(gap_e < R - 1)
                platinum_hline(T, gap_e, R - 1, outer, outer, outer);
            platinum_vline(L, T, B - 1, outer, outer, outer);
            platinum_vline(R - 1, T, B - 1, outer, outer, outer);
            platinum_hline(B - 1, L, R - 1, outer, outer, outer);
        }

        uint8_t tc = active ? 0x00 : 0x88;
        platinum_fore(tc, tc, tc);
        MoveTo(tx, T + 4);
        DrawString(title);
    }
    else
    {
        if(is_secondary)
        {
            platinum_vline(L, T, B - 2, outer, outer, outer);
            platinum_hline(T, L, R - 2, outer, outer, outer);
            platinum_hline(B - 1, L + 1, R - 1, inner, inner, inner);
            platinum_vline(R - 1, T + 1, B - 1, inner, inner, inner);
        }
        else
        {
            Rect inr = r;
            InsetRect(&inr, 1, 1);
            platinum_frame_rect(&inr, inner, inner, inner);
            platinum_frame_rect(&r, outer, outer, outer);
        }
    }
}

/* =========================================================================
 * CDEF 11 — Image Well (cdef11_image_well.py)
 * ========================================================================= */
void draw_cdef11_image_well(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    INTEGER L = r.left, T = r.top, R = r.right, B = r.bottom;
    platinum_paint_rect(&r, 0xFF, 0xFF, 0xFF);
    if(active)
    {
        platinum_vline(L - 1, T - 1, B, 0x88, 0x88, 0x88);
        platinum_hline(T - 1, L - 1, R - 1, 0x88, 0x88, 0x88);
        platinum_hline(B, L, R, 0xFF, 0xFF, 0xFF);
        platinum_vline(R, T, B, 0xFF, 0xFF, 0xFF);
    }
    else
    {
        Rect o1, o2;
        SetRect(&o1, L - 2, T - 2, R + 2, B + 2);
        SetRect(&o2, L - 1, T - 1, R + 1, B + 1);
        platinum_frame_rect(&o1, 0x88, 0x88, 0x88);
        platinum_frame_rect(&o2, 0x88, 0x88, 0x88);
    }
}

/* =========================================================================
 * CDEF 12 — Popup Arrow (cdef12_popup_arrow.py)
 * ========================================================================= */
void draw_cdef12_popup_arrow(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool pressed = ctl_is_pressed(c);
    bool small = (var & 4) != 0;
    int dir = var & 3; /* 0=E, 1=W, 2=N, 3=S */

    bool use_disabled_glyph = (!active && !pressed);
    uint8_t col = (!active && pressed) ? 0x77 : 0x00;

    int idx = (small ? 8 : 0) + (use_disabled_glyph ? 4 : 0) + dir;
    const platinum::Cdef12Glyph &g = platinum::kCdef12Glyphs[idx];
    for(int row = 0; row < g.h; ++row)
    {
        uint16_t word = g.rows[row];
        for(int col_i = 0; col_i < g.w; ++col_i)
            if(word & (0x8000u >> col_i))
                platinum_pixel(r.left + col_i, r.top + row, col, col, col);
    }
}

/* =========================================================================
 * CDEF 15 — Clock (CDEF_FINDINGS.md / Appearance SDK 1.0.4)
 * Proc IDs: 240=Time, 241=TimeSeconds, 242=Date, 243=MonthYear
 * Value flags: bit 0 = display-only, bit 1 = live
 * ========================================================================= */
void draw_cdef15_clock(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool display_only = (CTL_VALUE(c) & 1) != 0;

    /* Interactive clock gets a Platinum edit-text-style white sunken box;
     * display-only clock draws text directly on dialog background. */
    if(!display_only)
    {
        platinum_paint_rect(&r, active ? 0xFF : 0xEE, active ? 0xFF : 0xEE,
                            active ? 0xFF : 0xEE);
        if(active)
        {
            platinum_hline(r.top, r.left, r.right - 1, 0x88, 0x88, 0x88);
            platinum_vline(r.left, r.top, r.bottom - 1, 0x88, 0x88, 0x88);
            platinum_vline(r.right - 1, r.top, r.bottom - 1, 0xFF, 0xFF, 0xFF);
            platinum_hline(r.bottom - 1, r.left, r.right - 1, 0xFF, 0xFF, 0xFF);
        }
        else
            platinum_frame_rect(&r, 0x88, 0x88, 0x88);
    }

    /* Format current Mac date/time (or CTL_TITLE if caller provided custom text) */
    Str255 text;
    if(CTL_TITLE(c) && CTL_TITLE(c)[0])
    {
        int n = CTL_TITLE(c)[0];
        text[0] = (uint8_t)n;
        std::memcpy(text + 1, CTL_TITLE(c) + 1, n);
    }
    else
    {
        GUEST<ULONGINT> secs_g = 0;
        GetDateTime(&secs_g);
        DateTimeRec dt;
        SecondsToDate(secs_g.get(), &dt);
        int yr = dt.year, mo = dt.month, dy = dt.day;
        int hr = dt.hour, mn = dt.minute, sc = dt.second;
        int hr12 = hr % 12;
        if(hr12 == 0) hr12 = 12;
        const char *ampm = (hr >= 12) ? "PM" : "AM";
        char buf[64];
        switch(var & 3)
        {
            case 0: /* kControlClockTimeProc */
                std::snprintf(buf, sizeof(buf), "%d:%02d %s", hr12, mn, ampm);
                break;
            case 1: /* kControlClockTimeSecondsProc */
                std::snprintf(buf, sizeof(buf), "%d:%02d:%02d %s", hr12, mn, sc, ampm);
                break;
            case 2: /* kControlClockDateProc */
                std::snprintf(buf, sizeof(buf), "%d/%d/%02d", mo, dy, yr % 100);
                break;
            case 3: /* kControlClockMonthYearProc */
            default:
                std::snprintf(buf, sizeof(buf), "%d/%04d", mo, yr);
                break;
        }
        size_t len = std::strlen(buf);
        text[0] = (uint8_t)len;
        std::memcpy(text + 1, buf, len);
    }

    uint8_t tc = active ? 0x00 : 0x77;
    draw_centered_pstr(text, r, tc, tc, tc);
}

/* =========================================================================
 * CDEF 17 — Edit Text (cdef17_edit_text.py)
 * ========================================================================= */
void draw_cdef17_edit_text(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool focused = (CTL_VALUE(c) != 0);
    bool password = (var & 2) != 0;

    if(focused && active)
        C_DrawThemeFocusRect(&r, true);

    platinum_paint_rect(&r, active ? 0xFF : 0xEE, active ? 0xFF : 0xEE,
                        active ? 0xFF : 0xEE);

    if(active)
    {
        platinum_hline(r.top, r.left, r.right - 1, 0x88, 0x88, 0x88);
        platinum_vline(r.left, r.top, r.bottom - 1, 0x88, 0x88, 0x88);
        platinum_vline(r.right - 1, r.top, r.bottom - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(r.bottom - 1, r.left, r.right - 1, 0xFF, 0xFF, 0xFF);
    }
    else
    {
        platinum_frame_rect(&r, 0xDD, 0xDD, 0xDD);
    }

    StringPtr title = CTL_TITLE(c);
    if(title && title[0])
    {
        Str255 buf;
        buf[0] = title[0];
        if(password)
            std::memset(buf + 1, 0xA5 /* MacRoman bullet */, buf[0]);
        else
            std::memcpy(buf + 1, title + 1, buf[0]);

        TextFont(0);
        TextSize(12);
        TextFace(0);
        TextMode(srcOr);
        uint8_t tc = active ? 0x00 : 0x55;
        platinum_fore(tc, tc, tc);
        MoveTo(r.left + 4, (r.top + r.bottom) / 2 + 4);
        DrawString(buf);
    }
}

/* =========================================================================
 * CDEF 18 — Static Text (cdef18_static_text.py)
 * ========================================================================= */
void draw_cdef18_static_text(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    StringPtr title = CTL_TITLE(c);
    if(!title || !title[0])
        return;
    bool active = !ctl_is_disabled(c);
    uint8_t tc = active ? 0x00 : 0x77;
    TextFont(0);
    TextSize(12);
    TextFace(0);
    TextMode(srcOr);
    platinum_fore(tc, tc, tc);
    MoveTo(r.left, r.top + 12);
    DrawString(title);
}

/* =========================================================================
 * CDEF 19 — Picture / CDEF 20 — Icon (cdef19_picture.py / cdef20_icon.py)
 * ========================================================================= */
void draw_cdef19_picture(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    platinum_paint_rect(&r, 0xFF, 0xFF, 0xFF);
    INTEGER pic_id = CTL_VALUE(c);
    if(pic_id != 0)
    {
        PicHandle pic = GetPicture(pic_id);
        if(pic)
            DrawPicture(pic, &r);
    }
}

void draw_cdef20_icon(ControlHandle c, INTEGER var)
{
    Rect r = CTL_RECT(c);
    platinum_paint_rect(&r, 0xFF, 0xFF, 0xFF);
    INTEGER icon_id = CTL_VALUE(c);
    if(icon_id != 0)
    {
        if(var & 2)
            PlotIconID(&r, atNone, ctl_is_disabled(c) ? ttDisabled : ttNone, icon_id);
        else
        {
            CIconHandle ci = GetCIcon(icon_id);
            if(ci)
            {
                PlotCIcon(&r, ci);
                DisposeCIcon(ci);
            }
            else
            {
                Handle ih = GetIcon(icon_id);
                if(ih)
                    PlotIcon(&r, ih);
            }
        }
    }
}

/* =========================================================================
 * CDEF 22 — List Box (cdef22_list_box.py)
 * ========================================================================= */
void draw_cdef22_list_box(ControlHandle c)
{
    Rect r = CTL_RECT(c);
    bool active = !ctl_is_disabled(c);
    bool focused = (CTL_VALUE(c) != 0);
    if(focused && active)
        C_DrawThemeFocusRect(&r, true);

    platinum_paint_rect(&r, active ? 0xFF : 0xEE, active ? 0xFF : 0xEE,
                        active ? 0xFF : 0xEE);
    if(active)
    {
        platinum_hline(r.top, r.left, r.right - 1, 0x88, 0x88, 0x88);
        platinum_vline(r.left, r.top, r.bottom - 1, 0x88, 0x88, 0x88);
        platinum_vline(r.right - 1, r.top, r.bottom - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(r.bottom - 1, r.left, r.right - 1, 0xFF, 0xFF, 0xFF);
    }
    else
        platinum_frame_rect(&r, 0x88, 0x88, 0x88);
}

/* =========================================================================
 * Unified Hit-Testing for CDEF 2..31
 * ========================================================================= */
LONGINT test_cdef_zoo(INTEGER cdef_id, INTEGER var, ControlHandle c, Point pt)
{
    if(!CTL_VIS(c) || ctl_is_disabled(c))
        return kPartNone;
    Rect r = CTL_RECT(c);
    if(!PtInRect(pt, &r))
        return kPartNone;

    switch(cdef_id)
    {
        case 2: /* Bevel button */
            return kPartButton;
        case 3: /* Slider */
        {
            bool horiz;
            INTEGER cx, cy;
            slider_thumb_center(c, var, &horiz, &cx, &cy);
            const INTEGER half = platinum::kSliderThumbSize / 2;
            Rect th;
            SetRect(&th, cx - half, cy - half, cx + half, cy + half);
            if(PtInRect(pt, &th))
                return kPartIndicator;
            if(horiz)
                return (pt.h < cx) ? kPartPageUp : kPartPageDown;
            return (pt.v < cy) ? kPartPageUp : kPartPageDown;
        }
        case 4: /* Disclosure triangle */
            return kPartTriangle;
        case 6: /* Little arrows */
        {
            INTEGER mid = (r.top + r.bottom) / 2;
            return (pt.v < mid) ? kPartUpButton : kPartDownButton;
        }
        case 8: /* Tabs: return 1-based tab index */
        {
            bool is_small = (var & 1) != 0;
            int orient = (var >> 1) & 3;
            int pane_off = is_small ? 16 : 21;
            bool in_strip = (orient == 0 && pt.v < r.top + pane_off)
                         || (orient == 1 && pt.v >= r.bottom - pane_off);
            if(!in_strip)
                return kPartNone;
            TabInfo info = collect_tab_labels(c);
            auto widths = calc_tab_widths(info.labels, (r.right - r.left) - 10,
                                          is_small ? 10 : 12);
            INTEGER x = r.left + 5;
            for(size_t i = 0; i < widths.size(); ++i)
            {
                if(pt.h >= x && pt.h < x + widths[i])
                    return (LONGINT)(i + 1);
                x += widths[i];
            }
            return kPartNone;
        }
        case 12: /* Popup arrow */
        case 15: /* Clock */
        case 17: /* Edit text */
        case 22: /* List box */
            return kPartButton;
        case 19: /* Picture */
        case 20: /* Icon */
            return (var & 1) ? kPartNone : kPartButton;
        default:
            return kPartNone;
    }
}

Handle make_native_cdef_stub(syn68k_addr_t target)
{
    Handle h = NewHandleSys(6);
    if(!h || !*h)
        return nullptr;
    uint8_t *p = (uint8_t *)*h;
    p[0] = 0x4E;
    p[1] = 0xF9;
    p[2] = (uint8_t)(target >> 24);
    p[3] = (uint8_t)(target >> 16);
    p[4] = (uint8_t)(target >> 8);
    p[5] = (uint8_t)(target & 0xFF);
    return h;
}
} /* namespace */

/* =========================================================================
 * Main CDEF 2..31 Dispatcher
 * ========================================================================= */
LONGINT Executor::C_cdef_platinum_zoo(INTEGER cdef_id, INTEGER var,
                                      ControlHandle c, INTEGER mess,
                                      LONGINT param)
{
    /* Delegate stock Platinum controls (23/24/25) to their full handlers. */
    if(cdef_id == 23)
        return C_cdef0(var, c, mess, param);
    if(cdef_id == 24)
        return C_cdef16(var, c, mess, param);
    if(cdef_id == 25)
        return C_cdef1008(var, c, mess, param);

    switch(mess)
    {
        case initCntl:
        case dispCntl:
            return 0;

        case calcCntlRgn:
        case calcCRgns:
        {
            RgnHandle rh = ptr_from_longint<RgnHandle>(param & 0x7FFFFFFF);
            if(rh)
            {
                Rect r = CTL_RECT(c);
                RectRgn(rh, &r);
            }
            return 0;
        }

        case calcThumbRgn:
        {
            RgnHandle rh = ptr_from_longint<RgnHandle>(param);
            if(rh)
            {
                if(cdef_id == 3)
                {
                    bool horiz;
                    INTEGER cx, cy;
                    slider_thumb_center(c, var, &horiz, &cx, &cy);
                    const INTEGER half = platinum::kSliderThumbSize / 2;
                    SetRectRgn(rh, cx - half, cy - half, cx + half, cy + half);
                }
                else
                    SetEmptyRgn(rh);
            }
            return 0;
        }

        case thumbCntl:
        {
            if(cdef_id == 3)
            {
                thumbstr *ts = ptr_from_longint<thumbstr *>(param);
                if(ts)
                {
                    Rect r = CTL_RECT(c);
                    bool horiz = (r.right - r.left) >= (r.bottom - r.top);
                    const INTEGER half = platinum::kSliderThumbSize / 2;
                    Rect lim = r;
                    InsetRect(&lim, horiz ? half : 0, horiz ? 0 : half);
                    Rect slop = lim;
                    InsetRect(&slop, -32, -32);
                    ts->_tlimit = lim;
                    ts->_tslop = slop;
                    ts->_taxis = horiz ? hAxisOnly : vAxisOnly;
                }
            }
            return 0;
        }

        case posCntl:
        {
            if(cdef_id == 3)
            {
                INTEGER dv = HiWord(param);
                INTEGER dh = LoWord(param);
                Rect r = CTL_RECT(c);
                bool horiz = (r.right - r.left) >= (r.bottom - r.top);
                INTEGER span = (horiz ? (r.right - r.left) : (r.bottom - r.top))
                               - platinum::kSliderThumbSize;
                INTEGER range = CTL_MAX(c) - CTL_MIN(c);
                if(span > 0 && range > 0)
                {
                    INTEGER delta = horiz ? dh : dv;
                    if(var & 0x04)
                        delta = -delta;
                    INTEGER nv = (INTEGER)(CTL_VALUE(c) + (LONGINT)delta * range / span);
                    nv = std::max<INTEGER>(CTL_MIN(c), std::min<INTEGER>(CTL_MAX(c), nv));
                    CTL_VALUE(c) = nv;
                    PlatinumPortGuard guard;
                    draw_cdef3_slider(c, var);
                }
            }
            return 0;
        }

        case testCntl:
        {
            Point pt;
            pt.v = HiWord(param);
            pt.h = LoWord(param);
            return test_cdef_zoo(cdef_id, var, c, pt);
        }

        case drawCntl:
        {
            if(!CTL_VIS(c))
                return 0;
            PlatinumPortGuard guard;
            PenNormal();
            switch(cdef_id)
            {
                case 2:  draw_cdef2_bevel_button(c, var); break;
                case 3:  draw_cdef3_slider(c, var); break;
                case 4:  draw_cdef4_disclosure(c, var); break;
                case 5:  draw_cdef5_progress(c); break;
                case 6:  draw_cdef6_little_arrows(c); break;
                case 7:  draw_cdef7_chasing_arrows(c); break;
                case 8:  draw_cdef8_tabs(c, var); break;
                case 9:  draw_cdef9_separator(c); break;
                case 10: draw_cdef10_group_box(c, var); break;
                case 11: draw_cdef11_image_well(c); break;
                case 12: draw_cdef12_popup_arrow(c, var); break;
                case 14:
                {
                    Rect r = CTL_RECT(c);
                    C_DrawThemePlacard(&r, ctl_is_disabled(c) ? kThemeStateDisabled : kThemeStateActive);
                    break;
                }
                case 15: draw_cdef15_clock(c, var); break;
                case 16: /* User pane: pure container */ break;
                case 17: draw_cdef17_edit_text(c, var); break;
                case 18: draw_cdef18_static_text(c); break;
                case 19: draw_cdef19_picture(c); break;
                case 20: draw_cdef20_icon(c, var); break;
                case 21:
                {
                    Rect r = CTL_RECT(c);
                    uint32_t st = ctl_is_disabled(c) ? kThemeStateDisabled : kThemeStateActive;
                    if(var & 1)
                        C_DrawThemeWindowListViewHeader(&r, st);
                    else
                        C_DrawThemeWindowHeader(&r, st);
                    break;
                }
                case 22: draw_cdef22_list_box(c); break;
                case 26: /* Radio group: pure container */ break;
                default: break;
            }
            return 0;
        }

        default:
            return 0;
    }
}

/* Per-ID native CDEF entrypoints (CDEF 2..31) for 68k UPP dispatch. */
#define DEFINE_PLATINUM_CDEF(ID)                                             \
    namespace Executor                                                       \
    {                                                                        \
    LONGINT C_cdef_plat_##ID(INTEGER var, ControlHandle c, INTEGER mess,     \
                             LONGINT param)                                  \
    {                                                                        \
        return C_cdef_platinum_zoo(ID, var, c, mess, param);                 \
    }                                                                        \
    }                                                                        \
    PASCAL_FUNCTION_PTR(cdef_plat_##ID)

DEFINE_PLATINUM_CDEF(2);
DEFINE_PLATINUM_CDEF(3);
DEFINE_PLATINUM_CDEF(4);
DEFINE_PLATINUM_CDEF(5);
DEFINE_PLATINUM_CDEF(6);
DEFINE_PLATINUM_CDEF(7);
DEFINE_PLATINUM_CDEF(8);
DEFINE_PLATINUM_CDEF(9);
DEFINE_PLATINUM_CDEF(10);
DEFINE_PLATINUM_CDEF(11);
DEFINE_PLATINUM_CDEF(12);
DEFINE_PLATINUM_CDEF(13);
DEFINE_PLATINUM_CDEF(14);
DEFINE_PLATINUM_CDEF(15);
DEFINE_PLATINUM_CDEF(16);
DEFINE_PLATINUM_CDEF(17);
DEFINE_PLATINUM_CDEF(18);
DEFINE_PLATINUM_CDEF(19);
DEFINE_PLATINUM_CDEF(20);
DEFINE_PLATINUM_CDEF(21);
DEFINE_PLATINUM_CDEF(22);
DEFINE_PLATINUM_CDEF(23);
DEFINE_PLATINUM_CDEF(24);
DEFINE_PLATINUM_CDEF(25);
DEFINE_PLATINUM_CDEF(26);
DEFINE_PLATINUM_CDEF(27);
DEFINE_PLATINUM_CDEF(28);
DEFINE_PLATINUM_CDEF(29);
DEFINE_PLATINUM_CDEF(30);
DEFINE_PLATINUM_CDEF(31);

Handle Executor::platinum_get_cdef_handle(INTEGER res_id)
{
    if(res_id < 2 || res_id > 31)
        return nullptr;

    static THz s_cached_zone = nullptr;
    static Handle s_handles[30] = {};
    THz cur_sys = LM(SysZone);
    if(s_cached_zone != cur_sys)
    {
        for(int i = 0; i < 30; ++i)
            s_handles[i] = nullptr;
        s_cached_zone = cur_sys;
    }

    int idx = res_id - 2;
    if(!s_handles[idx])
    {
        static const syn68k_addr_t kTargets[30] = {
            guest_cast<syn68k_addr_t>(&cdef_plat_2),
            guest_cast<syn68k_addr_t>(&cdef_plat_3),
            guest_cast<syn68k_addr_t>(&cdef_plat_4),
            guest_cast<syn68k_addr_t>(&cdef_plat_5),
            guest_cast<syn68k_addr_t>(&cdef_plat_6),
            guest_cast<syn68k_addr_t>(&cdef_plat_7),
            guest_cast<syn68k_addr_t>(&cdef_plat_8),
            guest_cast<syn68k_addr_t>(&cdef_plat_9),
            guest_cast<syn68k_addr_t>(&cdef_plat_10),
            guest_cast<syn68k_addr_t>(&cdef_plat_11),
            guest_cast<syn68k_addr_t>(&cdef_plat_12),
            guest_cast<syn68k_addr_t>(&cdef_plat_13),
            guest_cast<syn68k_addr_t>(&cdef_plat_14),
            guest_cast<syn68k_addr_t>(&cdef_plat_15),
            guest_cast<syn68k_addr_t>(&cdef_plat_16),
            guest_cast<syn68k_addr_t>(&cdef_plat_17),
            guest_cast<syn68k_addr_t>(&cdef_plat_18),
            guest_cast<syn68k_addr_t>(&cdef_plat_19),
            guest_cast<syn68k_addr_t>(&cdef_plat_20),
            guest_cast<syn68k_addr_t>(&cdef_plat_21),
            guest_cast<syn68k_addr_t>(&cdef_plat_22),
            guest_cast<syn68k_addr_t>(&cdef_plat_23),
            guest_cast<syn68k_addr_t>(&cdef_plat_24),
            guest_cast<syn68k_addr_t>(&cdef_plat_25),
            guest_cast<syn68k_addr_t>(&cdef_plat_26),
            guest_cast<syn68k_addr_t>(&cdef_plat_27),
            guest_cast<syn68k_addr_t>(&cdef_plat_28),
            guest_cast<syn68k_addr_t>(&cdef_plat_29),
            guest_cast<syn68k_addr_t>(&cdef_plat_30),
            guest_cast<syn68k_addr_t>(&cdef_plat_31),
        };
        s_handles[idx] = make_native_cdef_stub(kTargets[idx]);
    }
    return s_handles[idx];
}
