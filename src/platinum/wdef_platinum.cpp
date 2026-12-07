/* Platinum Window Definitions — direct port of codebutler/appearence WDEFs:
 *   WDEF 63: Utility / palette window (11px titlebar, 5 stripes, close box)
 *   WDEF 64: Document window (19px titlebar, 6 stripes, close/zoom/collapse, grow)
 *   WDEF 65: Modal & Modeless dialog / alert windows (beveled frame + drop shadow)
 *   WDEF 66: Movable modal dialog (13px titlebar, double frame, 2-layer shadow)
 *            + kWindowFloatProc odd variants (1057..1071)
 *   WDEF 67: Floating palette window (11px titlebar, 10x10 close+collapse glyphs)
 */
#include <base/common.h>
#include <base/functions.impl.h>
#include <base/traps.impl.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <WindowMgr.h>
#include <FontMgr.h>
#include <MemoryMgr.h>
#include <rsys/appearance_mgr.h>
#include <quickdraw/cquick.h>
#include <wind/wind.h>

#include "theme_data.h"
#include "theme_glyphs_data.inc"
#include "theme_glyphs_zoo.inc"

using namespace Executor;

namespace
{
/* -------------------------------------------------------------------------
 * Shared geometry & glyph helpers
 * ------------------------------------------------------------------------- */

void window_content(WindowPeek w, int *left, int *top, int *right, int *bottom)
{
    *left = PORT_RECT(w).left - PORT_BOUNDS(w).left;
    *top = PORT_RECT(w).top - PORT_BOUNDS(w).top;
    *right = PORT_RECT(w).right - PORT_BOUNDS(w).left;
    *bottom = PORT_RECT(w).bottom - PORT_BOUNDS(w).top;
}

void set_rgns_inset(WindowPeek w, int il, int it, int ir, int ib)
{
    int l, t, r, b;
    window_content(w, &l, &t, &r, &b);
    SetRectRgn(WINDOW_CONT_REGION(w), l, t, r, b);
    SetRectRgn(WINDOW_STRUCT_REGION(w), l - il, t - it, r + ir, b + ib);
}

void live_struct_bbox(WindowPeek w, int *sl, int *st, int *sr, int *sb)
{
    RgnHandle srgn = WINDOW_STRUCT_REGION(w);
    if(srgn && *srgn)
    {
        const Rect &bb = (*srgn)->rgnBBox;
        *sl = bb.left;
        *st = bb.top;
        *sr = bb.right;
        *sb = bb.bottom;
    }
}

void make_clut_from(const uint8_t src[][3], int count, RGBColor out[16])
{
    for(int i = 0; i < 16; ++i)
        platinum_rgb(0, 0, 0, &out[i]);
    for(int i = 0; i < count && i < 16; ++i)
        platinum_rgb(src[i][0], src[i][1], src[i][2], &out[i]);
}

/* Appearence GLYPH_CLUT_INACTIVE — used for active/unpressed WDEF 64 widgets. */
void make_wdef64_unpressed_clut(RGBColor out[16])
{
    static const uint8_t kUnpressed[9][3] = {
        { 0xFF, 0xFF, 0xFF }, { 0xCC, 0xCC, 0xCC }, { 0x99, 0x99, 0x99 },
        { 0xEE, 0xEE, 0xEE }, { 0xDD, 0xDD, 0xDD }, { 0xBB, 0xBB, 0xBB },
        { 0xAA, 0xAA, 0xAA }, { 0x88, 0x88, 0x88 }, { 0x22, 0x22, 0x22 },
    };
    make_clut_from(kUnpressed, 9, out);
}

void draw_wdef64_widget(int idx, const Rect &r, bool active, bool pressed)
{
    if(active)
    {
        RGBColor clut[16];
        const uint8_t *base;
        int max_idx;
        if(pressed)
        {
            make_clut_from(platinum::kGlyphClut, 11, clut);
            base = platinum::kWdef64GlyphActive;
            max_idx = 0xA;
        }
        else
        {
            make_wdef64_unpressed_clut(clut);
            base = platinum::kWdef64GlyphInactive;
            max_idx = 0x8;
        }
        platinum_blit_4bpp(r.left, r.top, base + idx * platinum::kWdefGlyphBytes,
                           platinum::kWdefGlyphW, platinum::kWdefGlyphH,
                           platinum::kWdefGlyphRowBytes, clut, max_idx);
    }
    else
    {
        platinum_paint_rect(&r, 0xFF, 0xFF, 0xFF);
        const uint8_t *g = platinum::kWdef64GlyphInactive1bppDim
            + idx * platinum::kWdef1bppDimBytes;
        platinum_blit_1bpp(r.left, r.top, g, platinum::kWdefGlyphW,
                           platinum::kWdefGlyphH, 2, 0x99, 0x99, 0x99);
    }
}

void draw_titlebar_stripes(int x1, int y1, int x2, int y2,
                           int stripe_x1, int stripe_x2, int max_pairs = 6)
{
    uint8_t hl_r, hl_g, hl_b, hs_r, hs_g, hs_b;
    uint8_t sl_r, sl_g, sl_b, sd_r, sd_g, sd_b;
    platinum::role_rgb(3, &hl_r, &hl_g, &hl_b);
    platinum::role_rgb(4, &hs_r, &hs_g, &hs_b);
    platinum::role_rgb(7, &sl_r, &sl_g, &sl_b);
    platinum::role_rgb(8, &sd_r, &sd_g, &sd_b);

    platinum_hline(y1 + 1, x1, x2 - 2, hl_r, hl_g, hl_b);
    platinum_vline(x1, y1 + 1, y2, hl_r, hl_g, hl_b);
    platinum_vline(x2, y1 + 1, y2, 0, 0, 0);
    platinum_vline(x2 - 1, y1 + 2, y2, hs_r, hs_g, hs_b);

    if(stripe_x2 - stripe_x1 < 6)
        return;

    int stripe_y = y1 + 4;
    for(int i = 0; i < max_pairs; ++i)
    {
        int yl = stripe_y + i * 2;
        int yd = yl + 1;
        if(yd > y2 - 3)
            break;
        platinum_hline(yl, stripe_x1, stripe_x2, sl_r, sl_g, sl_b);
        platinum_hline(yd, stripe_x1 + 1, stripe_x2 + 1, sd_r, sd_g, sd_b);
    }
}

void draw_window_title(WindowPeek w, int ox, int oy, int sw, int tb_h,
                       bool active, uint8_t fill_r, uint8_t fill_g,
                       uint8_t fill_b, int min_left, int max_right)
{
    StringHandle th = WINDOW_TITLE(w);
    if(!th || !(*th)[0])
        return;

    bool small_bar = (tb_h <= 13);
    TextFont(small_bar ? 3 : 0); /* geneva=3 for narrow bars, systemFont=0 for 19px */
    TextSize(small_bar ? 9 : 12);
    TextFace(0);
    TextMode(srcOr);

    FontInfo fi;
    GetFontInfo(&fi);

    HLockGuard guard(th);
    INTEGER title_width = StringWidth(*th);
    if(title_width <= 0)
        return;

    INTEGER tx = ox + (sw - title_width) / 2;
    if(tx < min_left)
        tx = min_left;
    INTEGER avail = (max_right > min_left) ? (max_right - tx) : title_width;
    if(avail <= 0)
        return;
    INTEGER draw_w = std::min(title_width, avail);

    Rect erase;
    int erase_top = small_bar ? oy + 2 : oy + 3;
    int erase_bot = small_bar ? oy + tb_h - 1 : oy + tb_h - 2;
    SetRect(&erase, std::max(min_left, (int)tx - 4), erase_top,
            std::min(max_right, (int)tx + draw_w + 4), erase_bot);
    platinum_paint_rect(&erase, fill_r, fill_g, fill_b);

    RgnHandle save_clip = NewRgn();
    GetClip(save_clip);
    Rect clip_r;
    SetRect(&clip_r, std::max(min_left, ox + 1), oy + 1,
            std::min(max_right, ox + sw - 1), oy + tb_h);
    RgnHandle title_clip = NewRgn();
    RectRgn(title_clip, &clip_r);
    SectRgn(save_clip, title_clip, title_clip);
    SetClip(title_clip);
    DisposeRgn(title_clip);

    INTEGER baseline = small_bar
        ? (INTEGER)(oy + 1 + (tb_h - 1 + fi.ascent - fi.descent) / 2)
        : (INTEGER)(oy + 14);
    if(active)
    {
        if(!small_bar)
        {
            platinum_fore(0xEE, 0xEE, 0xEE);
            MoveTo(tx + 1, baseline + 1);
            DrawString(*th);
        }
        platinum_fore(0, 0, 0);
        MoveTo(tx, baseline);
        DrawString(*th);
    }
    else
    {
        if(!small_bar)
        {
            platinum_fore(0xEE, 0xEE, 0xEE);
            MoveTo(tx + 1, baseline + 1);
            DrawString(*th);
        }
        platinum_fore(0x99, 0x99, 0x99);
        MoveTo(tx, baseline);
        DrawString(*th);
    }

    SetClip(save_clip);
    DisposeRgn(save_clip);
}

/* -------------------------------------------------------------------------
 * WDEF 64 — Document Window
 * ------------------------------------------------------------------------- */
constexpr int kDocInsetLeft = 6;
constexpr int kDocInsetTop = 22; /* TITLEBAR_HEIGHT(19) + 3 */
constexpr int kDocInsetRight = 7;
constexpr int kDocInsetBottom = 7;

void doc_widget_rects(int ox, int oy, int sw,
                      Rect *close_r, Rect *zoom_r, Rect *collapse_r)
{
    const int v_top = 4;
    SetRect(close_r, ox + 4, oy + v_top, ox + 17, oy + v_top + 13);
    int collapse_left = ox + sw - 18;
    SetRect(collapse_r, collapse_left, oy + v_top, collapse_left + 13,
            oy + v_top + 13);
    int zoom_left = collapse_left - 16;
    SetRect(zoom_r, zoom_left, oy + v_top, zoom_left + 13, oy + v_top + 13);
}

void draw_doc_frame(int ox, int oy, int sw, int sh, bool active)
{
    const int ct = platinum::kTitlebarHeight;

    if(!active)
    {
        Rect band;
        SetRect(&band, ox + 1, oy + 1, ox + sw - 1, oy + ct + 1);
        platinum_paint_rect(&band, 0xDD, 0xDD, 0xDD);
        SetRect(&band, ox + 1, oy + ct, ox + 6, oy + sh - 1);
        platinum_paint_rect(&band, 0xDD, 0xDD, 0xDD);
        SetRect(&band, ox + sw - 7, oy + ct, ox + sw - 1, oy + sh - 1);
        platinum_paint_rect(&band, 0xDD, 0xDD, 0xDD);
        SetRect(&band, ox + 1, oy + sh - 7, ox + sw - 1, oy + sh - 1);
        platinum_paint_rect(&band, 0xDD, 0xDD, 0xDD);

        Rect outer;
        SetRect(&outer, ox, oy, ox + sw, oy + sh);
        platinum_frame_rect(&outer, 0, 0, 0);
        return;
    }

    uint8_t fr_r, fr_g, fr_b, hl_r, hl_g, hl_b, sh_r, sh_g, sh_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(3, &hl_r, &hl_g, &hl_b);
    platinum::role_rgb(4, &sh_r, &sh_g, &sh_b);

    Rect band;
    SetRect(&band, ox + 1, oy + ct, ox + sw - 1, oy + 22);
    platinum_paint_rect(&band, fr_r, fr_g, fr_b);
    SetRect(&band, ox + 1, oy + ct, ox + 6, oy + sh - 1);
    platinum_paint_rect(&band, fr_r, fr_g, fr_b);
    SetRect(&band, ox + sw - 7, oy + ct, ox + sw - 1, oy + sh - 1);
    platinum_paint_rect(&band, fr_r, fr_g, fr_b);
    SetRect(&band, ox + 1, oy + sh - 7, ox + sw - 1, oy + sh - 1);
    platinum_paint_rect(&band, fr_r, fr_g, fr_b);

    platinum_vline(ox + 1, oy + ct, oy + sh - 4, hl_r, hl_g, hl_b);
    platinum_vline(ox + sw - 2, oy + ct, oy + sh - 2, 0, 0, 0);
    platinum_vline(ox + sw - 3, oy + ct, oy + sh - 2, sh_r, sh_g, sh_b);
    platinum_hline(oy + sh - 2, ox + 1, ox + sw - 2, 0, 0, 0);
    platinum_hline(oy + sh - 3, ox + 2, ox + sw - 3, sh_r, sh_g, sh_b);

    platinum_vline(ox + 4, oy + ct + 1, oy + sh - 7, sh_r, sh_g, sh_b);
    platinum_hline(oy + ct + 1, ox + 4, ox + sw - 7, sh_r, sh_g, sh_b);
    platinum_vline(ox + sw - 6, oy + ct + 2, oy + sh - 6, hl_r, hl_g, hl_b);
    platinum_hline(oy + sh - 6, ox + 5, ox + sw - 6, hl_r, hl_g, hl_b);

    Rect content;
    SetRect(&content, ox + 5, oy + ct + 2, ox + sw - 6, oy + sh - 6);
    platinum_frame_rect(&content, 0, 0, 0);
}

void draw_grow_box(int ox, int oy, int sw, int sh)
{
    uint8_t fr_r, fr_g, fr_b, sd_r, sd_g, sd_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(8, &sd_r, &sd_g, &sd_b);

    int sep_x = ox + sw - 22;
    int sep_y = oy + sh - 22;
    int cb_left = ox + 5;
    int cb_right = ox + sw - 7;
    int cb_bottom = oy + sh - 7;
    int fill_right = ox + sw - 4;
    int fill_bottom = oy + sh - 4;

    Rect gb;
    SetRect(&gb, sep_x, sep_y, fill_right + 1, fill_bottom + 1);
    platinum_paint_rect(&gb, fr_r, fr_g, fr_b);

    platinum_hline(sep_y, cb_left, cb_right, 0, 0, 0);
    platinum_vline(sep_x, sep_y, cb_bottom, 0, 0, 0);

    int ix1 = sep_x + 1;
    int iy1 = sep_y + 1;
    platinum_vline(ix1, iy1, cb_bottom, 0xFF, 0xFF, 0xFF);
    platinum_hline(iy1, ix1, cb_right, 0xFF, 0xFF, 0xFF);

    platinum_vline(ox + sw - 6, sep_y, iy1, 0xFF, 0xFF, 0xFF);
    platinum_hline(oy + sh - 6, sep_x, ix1, 0xFF, 0xFF, 0xFF);

    int oxp = ix1 + 1;
    int oyp = iy1 + 1;
    for(int i = 0; i < 3; ++i)
    {
        int hx = oxp + 7 + i * 2;
        int hy = oyp + 2 + i * 2;
        for(int step = 0; step < 6; ++step)
            platinum_pixel(hx - step, hy + step, 0xFF, 0xFF, 0xFF);
        platinum_pixel(hx + 1, hy, 0xFF, 0xFF, 0xFF);

        int sx = oxp + 8 + i * 2;
        int sy = oyp + 3 + i * 2;
        for(int step = 0; step < 6; ++step)
            platinum_pixel(sx - step, sy + step, sd_r, sd_g, sd_b);
        platinum_pixel(oxp + 2 + i * 2, oyp + 8 + i * 2, 0xAA, 0xAA, 0xAA);
    }
}

void draw_document(WindowPeek w, bool growable, bool has_zoom, LONGINT parm)
{
    if(!WINDOW_VISIBLE(w))
        return;

    PlatinumPortGuard guard;
    set_rgns_inset(w, kDocInsetLeft, kDocInsetTop, kDocInsetRight, kDocInsetBottom);

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    int sh = sb - st;
    if(sw < 40 || sh < 30)
        return;

    bool active = WINDOW_HILITED(w);
    bool has_close = WINDOW_GO_AWAY_FLAG(w);
    bool show_zoom = has_zoom || WINDOW_SPARE_FLAG(w);

    Rect close_r, zoom_r, collapse_r;
    doc_widget_rects(sl, st, sw, &close_r, &zoom_r, &collapse_r);

    /* Part toggle (TrackGoAway / TrackBox): redraw the pressed/unpressed widget. */
    if(parm != 0)
    {
        static bool s_pressed = false;
        s_pressed = !s_pressed;
        if(parm == wInGoAway && has_close)
            draw_wdef64_widget(0, close_r, active, s_pressed);
        else if((parm == wInZoomIn || parm == wInZoomOut) && show_zoom)
            draw_wdef64_widget(1, zoom_r, active, s_pressed);
        return;
    }

    uint8_t fr_r, fr_g, fr_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);

    PenNormal();
    draw_doc_frame(sl, st, sw, sh, active);

    Rect tbr;
    SetRect(&tbr, sl + 1, st + 1, sr - 1, st + platinum::kTitlebarHeight - 1);
    if(active)
        platinum_paint_rect(&tbr, fr_r, fr_g, fr_b);
    else
        platinum_paint_rect(&tbr, 0xDD, 0xDD, 0xDD);

    if(active)
    {
        int stripe_left = has_close ? (close_r.right + 4) : (sl + 5);
        int stripe_right = show_zoom ? (zoom_r.left - 6) : (collapse_r.left - 6);
        draw_titlebar_stripes(sl + 1, st, sr - 2,
                              st + platinum::kTitlebarHeight - 1,
                              stripe_left, stripe_right);
    }

    draw_window_title(w, sl, st, sw, platinum::kTitlebarHeight, active,
                      active ? fr_r : 0xDD, active ? fr_g : 0xDD,
                      active ? fr_b : 0xDD, sl + 24, sr - 40);

    if(has_close)
        draw_wdef64_widget(0, close_r, active, false);
    if(show_zoom)
        draw_wdef64_widget(1, zoom_r, active, false);
    draw_wdef64_widget(2, collapse_r, active, false);

    if(active && growable)
        draw_grow_box(sl, st, sw, sh);

    /* Final outer black border + top/left white highlight */
    Rect edge;
    SetRect(&edge, sl, st, sr, st + 1);
    platinum_paint_rect(&edge, 0, 0, 0);
    SetRect(&edge, sl, sb - 1, sr, sb);
    platinum_paint_rect(&edge, 0, 0, 0);
    SetRect(&edge, sl, st, sl + 1, sb);
    platinum_paint_rect(&edge, 0, 0, 0);
    SetRect(&edge, sr - 1, st, sr, sb);
    platinum_paint_rect(&edge, 0, 0, 0);
    if(active)
    {
        SetRect(&edge, sl + 1, st + 1, sr - 2, st + 2);
        platinum_paint_rect(&edge, 0xFF, 0xFF, 0xFF);
        SetRect(&edge, sl + 1, st + 1, sl + 2, st + platinum::kTitlebarHeight - 1);
        platinum_paint_rect(&edge, 0xFF, 0xFF, 0xFF);
    }
}

LONGINT hit_document(WindowPeek w, LONGINT parm, bool growable, bool has_zoom)
{
    Point p;
    p.v = (INTEGER)((uint32_t)parm >> 16);
    p.h = (INTEGER)((uint32_t)parm & 0xFFFF);

    int l, t, r, b;
    window_content(w, &l, &t, &r, &b);
    int sl = l - kDocInsetLeft, st = t - kDocInsetTop;
    int sr = r + kDocInsetRight, sb = b + kDocInsetBottom;
    int sw = sr - sl;

    if(PtInRgn(p, WINDOW_CONT_REGION(w)))
    {
        if(growable && p.h >= r - 16 && p.v >= b - 16)
            return wInGrow;
        return wInContent;
    }

    if(p.h >= sl && p.h < sr && p.v >= st && p.v < t)
    {
        if(!WINDOW_HILITED(w))
            return wInDrag;
        Rect close_r, zoom_r, collapse_r;
        doc_widget_rects(sl, st, sw, &close_r, &zoom_r, &collapse_r);
        if(WINDOW_GO_AWAY_FLAG(w) && PtInRect(p, &close_r))
            return wInGoAway;
        if((has_zoom || WINDOW_SPARE_FLAG(w)) && PtInRect(p, &zoom_r))
            return ROMlib_window_zoomed(w) ? wInZoomIn : wInZoomOut;
        return wInDrag;
    }

    if(growable && WINDOW_HILITED(w)
       && p.h >= sr - 22 && p.h < sr && p.v >= sb - 22 && p.v < sb)
        return wInGrow;

    return wNoHit;
}

/* -------------------------------------------------------------------------
 * WDEF 65 — Dialog & Alert Windows (Modal + Modeless / Movable Modal)
 * Ported from appearence/appearance/wdefs/wdef65_dialog.py
 * ------------------------------------------------------------------------- */
enum class DialogStyle
{
    Plain,          /* plainDBox / kWindowPlainDialogProc (1040) */
    Shadow,         /* altDBoxProc / kWindowShadowDialogProc (1041) */
    ModalBevel,     /* dBoxProc / kWindowModalDialogProc (1042) / Alert (1044) */
    Modeless,       /* movableDBoxProc / kWindowMovableModalDialogProc (1043/1045) */
    ModelessGrow,   /* kWindowMovableModalGrowProc (1046) */
};

void dialog_insets(DialogStyle style, int *il, int *it, int *ir, int *ib)
{
    switch(style)
    {
        case DialogStyle::Plain:
            *il = 1; *it = 1; *ir = 1; *ib = 1;
            break;
        case DialogStyle::Shadow:
            *il = 1; *it = 1; *ir = 2; *ib = 2;
            break;
        case DialogStyle::ModalBevel:
            /* 3px border all sides + 1px black drop shadow on right & bottom */
            *il = 3; *it = 3; *ir = 4; *ib = 4;
            break;
        case DialogStyle::Modeless:
        case DialogStyle::ModelessGrow:
            /* 19px titlebar + 2px frame + 3px 3-layer drop shadow right/bottom */
            *il = 3; *it = 20; *ir = 6; *ib = 6;
            break;
    }
}

void draw_dialog_shadow_3layer(int ox, int oy, int sw, int sh)
{
    const uint8_t colors[3][3] = {
        { platinum::kDialogShadowDark[0], platinum::kDialogShadowDark[1], platinum::kDialogShadowDark[2] },
        { platinum::kDialogShadowMedium[0], platinum::kDialogShadowMedium[1], platinum::kDialogShadowMedium[2] },
        { platinum::kDialogShadowLight[0], platinum::kDialogShadowLight[1], platinum::kDialogShadowLight[2] },
    };
    for(int i = 0; i < 3; ++i)
    {
        int offset = 3 - i; /* 3 (darkest/outermost) .. 1 (lightest/innermost) */
        int rx = ox + sw - 4 + offset;
        int by = oy + sh - 4 + offset;
        platinum_vline(rx, oy + 2, by, colors[i][0], colors[i][1], colors[i][2]);
        platinum_hline(by, ox + 2, rx, colors[i][0], colors[i][1], colors[i][2]);
    }
}

void draw_dialog_window(WindowPeek w, DialogStyle style, LONGINT parm)
{
    if(!WINDOW_VISIBLE(w))
        return;

    PlatinumPortGuard guard;
    int il, it, ir, ib;
    dialog_insets(style, &il, &it, &ir, &ib);
    set_rgns_inset(w, il, it, ir, ib);

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    int sh = sb - st;
    if(sw < 8 || sh < 8)
        return;

    bool active = WINDOW_HILITED(w);
    PenNormal();

    if(style == DialogStyle::Plain)
    {
        if(parm != 0) return;
        Rect r;
        SetRect(&r, sl, st, sr, sb);
        platinum_frame_rect(&r, 0, 0, 0);
        return;
    }

    if(style == DialogStyle::Shadow)
    {
        if(parm != 0) return;
        Rect r;
        SetRect(&r, sl, st, sr - 1, sb - 1);
        platinum_frame_rect(&r, 0, 0, 0);
        platinum_vline(sr - 1, st + 2, sb - 1, 0, 0, 0);
        platinum_hline(sb - 1, sl + 2, sr - 1, 0, 0, 0);
        return;
    }

    if(style == DialogStyle::ModalBevel)
    {
        if(parm != 0) return;
        /* Modal dialog — wdef65_dialog.py lines 129-166:
         * 3px border all sides + 1px BLACK drop shadow.
         * Never paints the interior content rect (3,3)..(cw-3,ch-3)! */
        int cw = sw - 1;
        int ch = sh - 1;

        /* 1. Outer BLACK frame */
        Rect outer;
        SetRect(&outer, sl, st, sl + cw, st + ch);
        platinum_frame_rect(&outer, 0, 0, 0);

        /* 2. #BBBBBB band (1px inside frame, 2px thick ring) */
        Rect band;
        SetRect(&band, sl + 1, st + 1, sl + cw - 1, st + 3);
        platinum_paint_rect(&band, 0xBB, 0xBB, 0xBB);
        SetRect(&band, sl + 1, st + ch - 3, sl + cw - 1, st + ch - 1);
        platinum_paint_rect(&band, 0xBB, 0xBB, 0xBB);
        SetRect(&band, sl + 1, st + 3, sl + 3, st + ch - 3);
        platinum_paint_rect(&band, 0xBB, 0xBB, 0xBB);
        SetRect(&band, sl + cw - 3, st + 3, sl + cw - 1, st + ch - 3);
        platinum_paint_rect(&band, 0xBB, 0xBB, 0xBB);

        if(active)
        {
            /* 3. WHITE highlight on top + left inner edges */
            platinum_hline(st + 2, sl + 2, sl + cw - 4, 0xFF, 0xFF, 0xFF);
            platinum_vline(sl + 2, st + 2, st + ch - 4, 0xFF, 0xFF, 0xFF);

            /* 4. Shadow bevel on right + bottom inner edges */
            platinum_vline(sl + cw - 3, st + 3, st + ch - 3, 0x99, 0x99, 0x99);
            platinum_hline(st + ch - 3, sl + 3, sl + cw - 3, 0x99, 0x99, 0x99);
            platinum_vline(sl + cw - 2, st + 2, st + ch - 2, 0x55, 0x55, 0x55);
            platinum_hline(st + ch - 2, sl + 2, sl + cw - 2, 0x55, 0x55, 0x55);
        }

        /* 5. 1px BLACK drop shadow */
        platinum_vline(sl + cw, st + 2, st + ch, 0, 0, 0);
        platinum_hline(st + ch, sl + 2, sl + cw, 0, 0, 0);
        return;
    }

    /* Modeless / Movable Modal dialog — wdef65_dialog.py lines 70-127 */
    int cw = sw - 3; /* excluding 3px drop shadow */
    int ch = sh - 3;
    const int tb_h = platinum::kTitlebarHeight;
    bool has_close = WINDOW_GO_AWAY_FLAG(w);
    Rect close_r, zoom_r, collapse_r;
    doc_widget_rects(sl, st, cw, &close_r, &zoom_r, &collapse_r);

    if(parm != 0)
    {
        static bool s_dlg_pressed = false;
        s_dlg_pressed = !s_dlg_pressed;
        if(parm == wInGoAway && has_close)
            draw_wdef64_widget(0, close_r, active, s_dlg_pressed);
        return;
    }

    uint8_t fr_r, fr_g, fr_b, sh_r, sh_g, sh_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(4, &sh_r, &sh_g, &sh_b);
    uint8_t bg_r = active ? fr_r : 0xDD;
    uint8_t bg_g = active ? fr_g : 0xDD;
    uint8_t bg_b = active ? fr_b : 0xDD;

    /* Frame chrome ring (do not fill content interior) */
    Rect band;
    SetRect(&band, sl + 1, st + 1, sl + cw - 1, st + tb_h + 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, st + tb_h, sl + 3, st + ch - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + cw - 3, st + tb_h, sl + cw - 1, st + ch - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, st + ch - 3, sl + cw - 1, st + ch - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);

    /* Inner content border (when active) */
    if(active)
    {
        Rect cb;
        SetRect(&cb, sl + 2, st + tb_h, sl + cw - 2, st + ch - 2);
        platinum_frame_rect(&cb, 0, 0, 0);
    }

    /* Outer black frame */
    Rect outer;
    SetRect(&outer, sl, st, sl + cw, st + ch);
    platinum_frame_rect(&outer, 0, 0, 0);

    if(active)
    {
        /* Frame bevel L-shapes — FUN_00000f98 case 1 */
        platinum_vline(sl + cw - 2, st + 2, st + ch - 2, 0, 0, 0);
        platinum_hline(st + ch - 2, sl + 2, sl + cw - 2, 0, 0, 0);
        platinum_vline(sl + cw - 3, st + 2, st + ch - 2, sh_r, sh_g, sh_b);
        platinum_hline(st + ch - 3, sl + 2, sl + cw - 3, sh_r, sh_g, sh_b);

        /* Titlebar stripes */
        int stripe_left = has_close ? (close_r.right + 4) : (sl + 5);
        int stripe_right = sl + cw - 6;
        draw_titlebar_stripes(sl + 1, st, sl + cw - 2, st + tb_h - 1,
                              stripe_left, stripe_right);
    }

    draw_window_title(w, sl, st, cw, tb_h, active, bg_r, bg_g, bg_b,
                      has_close ? (sl + 24) : (sl + 10), sl + cw - 10);

    if(has_close)
        draw_wdef64_widget(0, close_r, active, false);

    if(active && style == DialogStyle::ModelessGrow)
        draw_grow_box(sl, st, cw, ch);

    /* 3-layer gray drop shadow */
    draw_dialog_shadow_3layer(sl, st, sw, sh);
}

LONGINT hit_dialog_window(WindowPeek w, DialogStyle style, LONGINT parm)
{
    Point p;
    p.v = (INTEGER)((uint32_t)parm >> 16);
    p.h = (INTEGER)((uint32_t)parm & 0xFFFF);

    if(PtInRgn(p, WINDOW_CONT_REGION(w)))
    {
        if(style == DialogStyle::ModelessGrow)
        {
            int l, t, r, b;
            window_content(w, &l, &t, &r, &b);
            if(p.h >= r - 16 && p.v >= b - 16)
                return wInGrow;
        }
        return wInContent;
    }

    if(style == DialogStyle::Modeless || style == DialogStyle::ModelessGrow)
    {
        int sl, st, sr, sb;
        live_struct_bbox(w, &sl, &st, &sr, &sb);
        int cw = (sr - sl) - 3;
        if(p.h >= sl && p.h < sl + cw && p.v >= st
           && p.v < st + platinum::kTitlebarHeight + 1)
        {
            if(WINDOW_HILITED(w) && WINDOW_GO_AWAY_FLAG(w))
            {
                Rect close_r, zoom_r, collapse_r;
                doc_widget_rects(sl, st, cw, &close_r, &zoom_r, &collapse_r);
                if(PtInRect(p, &close_r))
                    return wInGoAway;
            }
            return wInDrag;
        }
    }

    return wNoHit;
}

/* -------------------------------------------------------------------------
 * WDEF 66 — Movable Modal (13px titlebar, double frame, 2-layer shadow)
 * Ported from appearence/appearance/wdefs/wdef66_movable_modal.py
 * ------------------------------------------------------------------------- */
void draw_movable_modal_66(WindowPeek w, LONGINT parm)
{
    if(!WINDOW_VISIBLE(w) || parm != 0)
        return;

    PlatinumPortGuard guard;
    const int tb_h = platinum::kMovableModalTitlebarHeight; /* 13 */
    set_rgns_inset(w, 3, tb_h + 2, 5, 5);

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    int sh = sb - st;
    if(sw < 20 || sh < 20)
        return;

    int cw = sw - 2; /* excluding 2px shadow */
    int ch = sh - 2;
    bool active = WINDOW_HILITED(w);
    uint8_t fr_r, fr_g, fr_b, sl_r, sl_g, sl_b, sd_r, sd_g, sd_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(7, &sl_r, &sl_g, &sl_b);
    platinum::role_rgb(8, &sd_r, &sd_g, &sd_b);

    uint8_t fc = active ? 0x00 : 0x55;
    Rect r;
    SetRect(&r, sl, st, sl + cw, st + ch);
    platinum_frame_rect(&r, fc, fc, fc);
    SetRect(&r, sl + 1, st + 1, sl + cw - 1, st + ch - 1);
    platinum_frame_rect(&r, fc, fc, fc);

    uint8_t bg_r = active ? fr_r : 0xDD;
    uint8_t bg_g = active ? fr_g : 0xDD;
    uint8_t bg_b = active ? fr_b : 0xDD;
    Rect tb;
    SetRect(&tb, sl + 2, st + 2, sl + cw - 2, st + tb_h + 1);
    platinum_paint_rect(&tb, bg_r, bg_g, bg_b);

    if(active)
    {
        for(int i = 0; i < 2; ++i)
        {
            int yl = st + 4 + i * 2;
            int yd = yl + 1;
            if(yd < st + tb_h)
            {
                platinum_hline(yl, sl + 10, sl + cw - 10, sl_r, sl_g, sl_b);
                platinum_hline(yd, sl + 11, sl + cw - 9, sd_r, sd_g, sd_b);
            }
        }
    }

    draw_window_title(w, sl, st, cw, tb_h, active, bg_r, bg_g, bg_b,
                      sl + 10, sl + cw - 10);

    /* Content border */
    Rect cb;
    SetRect(&cb, sl + 2, st + tb_h + 1, sl + cw - 2, st + ch - 2);
    platinum_frame_rect(&cb, 0, 0, 0);

    /* 2-layer drop shadow */
    const uint8_t scol[2][3] = {
        { platinum::kModalShadowDark[0], platinum::kModalShadowDark[1], platinum::kModalShadowDark[2] },
        { platinum::kModalShadowLight[0], platinum::kModalShadowLight[1], platinum::kModalShadowLight[2] },
    };
    for(int i = 0; i < 2; ++i)
    {
        int offset = 2 - i;
        int rx = sl + sw - 3 + offset;
        int by = st + sh - 3 + offset;
        platinum_vline(rx, st + 2, by, scol[i][0], scol[i][1], scol[i][2]);
        platinum_hline(by, sl + 2, rx, scol[i][0], scol[i][1], scol[i][2]);
    }
}

/* -------------------------------------------------------------------------
 * WDEF 63 — Utility / Palette Window (11px titlebar, 5 stripes, close box)
 * Ported from appearence/appearance/wdefs/wdef63_utility.py
 * ------------------------------------------------------------------------- */
void utility_close_rect(int ox, int oy, Rect *close_r)
{
    /* v_top = (11 - 13) / 2 = -1 — clamped to oy for safe clipping */
    SetRect(close_r, ox + 4, oy, ox + 17, oy + 11);
}

void draw_utility_close_box(int ox, int oy, bool active)
{
    /* Final visible result of sub_12ba in wdef_63.bin clipped to 11px titlebar:
     * 1px border, #CCCCCC/#DDDDDD face, active white TL + #999999 BR bevel. */
    Rect fr;
    SetRect(&fr, ox + 3, oy + 1, ox + 14, oy + 11);
    if(active)
    {
        platinum_paint_rect(&fr, 0xCC, 0xCC, 0xCC);
        platinum_frame_rect(&fr, 0, 0, 0);
        platinum_vline(fr.left + 1, fr.top + 1, fr.bottom - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(fr.top + 1, fr.left + 1, fr.right - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(fr.bottom - 2, fr.left + 2, fr.right - 2, 0x99, 0x99, 0x99);
        platinum_vline(fr.right - 2, fr.top + 2, fr.bottom - 2, 0x99, 0x99, 0x99);
    }
    else
    {
        platinum_paint_rect(&fr, 0xDD, 0xDD, 0xDD);
        platinum_frame_rect(&fr, 0x55, 0x55, 0x55);
    }
}

void draw_utility_window(WindowPeek w, LONGINT parm)
{
    if(!WINDOW_VISIBLE(w) || parm != 0)
        return;

    PlatinumPortGuard guard;
    const int tb_h = platinum::kUtilityTitlebarHeight; /* 11 */
    set_rgns_inset(w, 2, tb_h + 1, 2, 2);

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    int sh = sb - st;
    if(sw < 24 || sh < 16)
        return;

    bool active = WINDOW_HILITED(w);
    uint8_t fr_r, fr_g, fr_b, sl_r, sl_g, sl_b, sd_r, sd_g, sd_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(7, &sl_r, &sl_g, &sl_b);
    platinum::role_rgb(8, &sd_r, &sd_g, &sd_b);

    uint8_t bg_r = active ? fr_r : 0xDD;
    uint8_t bg_g = active ? fr_g : 0xDD;
    uint8_t bg_b = active ? fr_b : 0xDD;

    /* Titlebar fill + thin side/bottom chrome */
    Rect band;
    SetRect(&band, sl + 1, st + 1, sr - 1, st + tb_h + 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, st + tb_h, sl + 2, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sr - 2, st + tb_h, sr - 1, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, sb - 2, sr - 1, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);

    /* Outer black border */
    Rect outer;
    SetRect(&outer, sl, st, sr, sb);
    platinum_frame_rect(&outer, 0, 0, 0);

    bool has_close = WINDOW_GO_AWAY_FLAG(w);
    if(active)
    {
        int sx1 = has_close ? (sl + 18) : (sl + 4);
        int sx2 = sr - 4;
        for(int i = 0; i < 5; ++i)
        {
            int yl = st + 2 + i * 2;
            int yd = yl + 1;
            if(yd >= st + tb_h)
                break;
            platinum_hline(yl, sx1, sx2, sl_r, sl_g, sl_b);
            platinum_hline(yd, sx1 + 1, sx2 + 1, sd_r, sd_g, sd_b);
        }
    }

    draw_window_title(w, sl, st, sw, tb_h, active, bg_r, bg_g, bg_b,
                      has_close ? (sl + 18) : (sl + 6), sr - 6);

    if(has_close)
        draw_utility_close_box(sl, st, active);

    /* Inner separator under titlebar */
    platinum_hline(st + tb_h, sl + 1, sr - 2, 0, 0, 0);
}

/* -------------------------------------------------------------------------
 * WDEF 67 — Floating Palette Window (11px titlebar, 10x10 4bpp glyphs)
 * Ported from appearence/appearance/wdefs/wdef67_floating.py
 * ------------------------------------------------------------------------- */
void floating_widget_rects(int ox, int oy, int sw,
                           Rect *close_r, Rect *collapse_r)
{
    const int w_size = platinum::kFloatingWidgetSize; /* 10 */
    const int v_top = 1;
    SetRect(close_r, ox + 3, oy + v_top, ox + 3 + w_size, oy + v_top + w_size);
    int col_left = ox + sw - 3 - w_size;
    SetRect(collapse_r, col_left, oy + v_top, col_left + w_size,
            oy + v_top + w_size);
}

void draw_floating_widget(int idx, const Rect &r, bool active, bool pressed)
{
    if(active)
    {
        RGBColor clut[16];
        const uint8_t *base;
        int max_idx;
        if(pressed)
        {
            make_clut_from(platinum::kW67ClutActive, 11, clut);
            base = platinum::kWdef67GlyphActive;
            max_idx = 0xA;
        }
        else
        {
            make_clut_from(platinum::kW67ClutInactive, 8, clut);
            base = platinum::kWdef67GlyphInactive;
            max_idx = 0x7;
        }
        platinum_blit_4bpp(r.left, r.top, base + idx * platinum::kWdef67GlyphBytes,
                           platinum::kWdef67GlyphW, platinum::kWdef67GlyphH,
                           platinum::kWdef67GlyphRowBytes, clut, max_idx);
    }
    else
    {
        const uint8_t *base = pressed ? platinum::kWdef67Glyph1bppPressed
                                      : platinum::kWdef67Glyph1bppNormal;
        platinum_blit_1bpp(r.left, r.top, base + idx * platinum::kWdef67_1bppBytes,
                           platinum::kWdef67GlyphW, platinum::kWdef67GlyphH,
                           platinum::kWdef67_1bppRowBytes, 0x99, 0x99, 0x99);
    }
}

void draw_floating_window(WindowPeek w, bool growable, LONGINT parm)
{
    if(!WINDOW_VISIBLE(w))
        return;

    PlatinumPortGuard guard;
    const int tb_h = platinum::kFloatingTitlebarHeight; /* 11 */
    set_rgns_inset(w, 2, tb_h + 1, 2, 2);

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    int sh = sb - st;
    if(sw < 28 || sh < 16)
        return;

    bool active = WINDOW_HILITED(w);
    bool has_close = WINDOW_GO_AWAY_FLAG(w);
    Rect close_r, collapse_r;
    floating_widget_rects(sl, st, sw, &close_r, &collapse_r);

    if(parm != 0)
    {
        static bool s_fl_pressed = false;
        s_fl_pressed = !s_fl_pressed;
        if(parm == wInGoAway && has_close)
            draw_floating_widget(0, close_r, active, s_fl_pressed);
        return;
    }

    uint8_t fr_r, fr_g, fr_b, sl_r, sl_g, sl_b, sd_r, sd_g, sd_b;
    platinum::role_rgb(0, &fr_r, &fr_g, &fr_b);
    platinum::role_rgb(7, &sl_r, &sl_g, &sl_b);
    platinum::role_rgb(8, &sd_r, &sd_g, &sd_b);

    uint8_t bg_r = active ? fr_r : 0xDD;
    uint8_t bg_g = active ? fr_g : 0xDD;
    uint8_t bg_b = active ? fr_b : 0xDD;

    Rect band;
    SetRect(&band, sl + 1, st + 1, sr - 1, st + tb_h + 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, st + tb_h, sl + 2, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sr - 2, st + tb_h, sr - 1, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);
    SetRect(&band, sl + 1, sb - 2, sr - 1, sb - 1);
    platinum_paint_rect(&band, bg_r, bg_g, bg_b);

    Rect outer;
    SetRect(&outer, sl, st, sr, sb);
    platinum_frame_rect(&outer, 0, 0, 0);

    if(active)
    {
        /* Titlebar bevel — FUN_0000147e: BLACK L top+left, #EE bottom+right */
        platinum_vline(sl + 1, st + 1, st + tb_h - 1, 0, 0, 0);
        platinum_hline(st + 1, sl + 1, sr - 2, 0, 0, 0);
        platinum_hline(st + tb_h - 1, sl + 2, sr - 2, 0xEE, 0xEE, 0xEE);
        platinum_vline(sr - 2, st + 2, st + tb_h - 1, 0xEE, 0xEE, 0xEE);

        int sx1 = has_close ? (close_r.right + 3) : (sl + 4);
        int sx2 = collapse_r.left - 3;
        if(sx2 - sx1 >= 4)
        {
            for(int i = 0; i < 2; ++i)
            {
                int yl = st + 4 + i * 2;
                int yd = yl + 1;
                if(yd < st + tb_h - 1)
                {
                    platinum_hline(yl, sx1, sx2, sl_r, sl_g, sl_b);
                    platinum_hline(yd, sx1 + 1, sx2 + 1, sd_r, sd_g, sd_b);
                }
            }
        }
    }

    draw_window_title(w, sl, st, sw, tb_h, active, bg_r, bg_g, bg_b,
                      has_close ? (sl + 16) : (sl + 6), sr - 16);

    if(has_close)
        draw_floating_widget(0, close_r, active, false);
    draw_floating_widget(1, collapse_r, active, false);

    platinum_hline(st + tb_h, sl + 1, sr - 2, 0, 0, 0);
    if(active && growable)
        draw_grow_box(sl, st, sw, sh);
}

LONGINT hit_narrow_window(WindowPeek w, int tb_h, bool has_floating_widgets,
                          bool growable, LONGINT parm)
{
    Point p;
    p.v = (INTEGER)((uint32_t)parm >> 16);
    p.h = (INTEGER)((uint32_t)parm & 0xFFFF);

    if(PtInRgn(p, WINDOW_CONT_REGION(w)))
    {
        if(growable)
        {
            int l, t, r, b;
            window_content(w, &l, &t, &r, &b);
            if(p.h >= r - 16 && p.v >= b - 16)
                return wInGrow;
        }
        return wInContent;
    }

    int sl, st, sr, sb;
    live_struct_bbox(w, &sl, &st, &sr, &sb);
    int sw = sr - sl;
    if(p.h >= sl && p.h < sr && p.v >= st && p.v < st + tb_h + 1)
    {
        if(WINDOW_HILITED(w) && WINDOW_GO_AWAY_FLAG(w))
        {
            Rect close_r, collapse_r;
            if(has_floating_widgets)
                floating_widget_rects(sl, st, sw, &close_r, &collapse_r);
            else
                utility_close_rect(sl, st, &close_r);
            if(PtInRect(p, &close_r))
                return wInGoAway;
        }
        return wInDrag;
    }
    return wNoHit;
}

/* Synthetic 68k JMP stub handle for native WDEF 63..67 dispatch. */
Handle make_native_stub_handle(syn68k_addr_t target)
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

/* -------------------------------------------------------------------------
 * Public WDEF entrypoints
 * ------------------------------------------------------------------------- */

void Executor::platinum_draw_document_window(WindowPeek w, INTEGER varcode,
                                             LONGINT parm)
{
    bool zoom = (varcode & ZOOMBIT) != 0;
    int base = varcode & ~ZOOMBIT;
    draw_document(w, base == documentProc, zoom, parm);
}

LONGINT Executor::C_wdef63(INTEGER /*varcode*/, WindowPtr window,
                           INTEGER message, LONGINT parm)
{
    WindowPeek w = (WindowPeek)window;
    switch(message)
    {
        case wCalcRgns:
            set_rgns_inset(w, 2, platinum::kUtilityTitlebarHeight + 1, 2, 2);
            return 0;
        case wDraw:
            draw_utility_window(w, parm);
            return 0;
        case wHit:
            return hit_narrow_window(w, platinum::kUtilityTitlebarHeight, false,
                                     false, parm);
        case wNew:
        case wDispose:
        case wGrow:
        case wDrawGIcon:
            return 0;
        default:
            return 0;
    }
}

LONGINT Executor::C_wdef64(INTEGER varcode, WindowPtr window, INTEGER message,
                           LONGINT parm)
{
    WindowPeek w = (WindowPeek)window;
    /* WDEF 64 Appearance variants: bit 0 = grow, bits 1..2 = zoom. */
    bool growable = (varcode & 1) != 0;
    bool has_zoom = (varcode & 6) != 0;

    switch(message)
    {
        case wNew:
            if(has_zoom)
                WINDOW_SPARE_FLAG(w) = 1;
            return 0;
        case wCalcRgns:
            set_rgns_inset(w, kDocInsetLeft, kDocInsetTop, kDocInsetRight,
                           kDocInsetBottom);
            return 0;
        case wDraw:
            draw_document(w, growable, has_zoom, parm);
            return 0;
        case wHit:
            return hit_document(w, parm, growable, has_zoom);
        case wDrawGIcon:
            if(growable && WINDOW_VISIBLE(w) && WINDOW_HILITED(w))
            {
                PlatinumPortGuard guard;
                int sl, st, sr, sb;
                live_struct_bbox(w, &sl, &st, &sr, &sb);
                PenNormal();
                draw_grow_box(sl, st, sr - sl, sb - st);
            }
            return 0;
        case wDispose:
        case wGrow:
            return 0;
        default:
            return 0;
    }
}

LONGINT Executor::C_wdef65(INTEGER varcode, WindowPtr window, INTEGER message,
                           LONGINT parm)
{
    WindowPeek w = (WindowPeek)window;
    DialogStyle style;
    switch(varcode & 0xF)
    {
        case 0: /* kWindowPlainDialogProc (1040) */
            style = DialogStyle::Plain;
            break;
        case 1: /* kWindowShadowDialogProc (1041) */
            style = DialogStyle::Shadow;
            break;
        case 2: /* kWindowModalDialogProc (1042) */
        case 4: /* kWindowAlertProc (1044) */
            style = DialogStyle::ModalBevel;
            break;
        case 6: /* kWindowMovableModalGrowProc (1046) */
            style = DialogStyle::ModelessGrow;
            break;
        case 3: /* kWindowMovableModalDialogProc (1043) */
        case 5: /* kWindowMovableAlertProc (1045) */
        default:
            style = DialogStyle::Modeless;
            break;
    }

    switch(message)
    {
        case wCalcRgns:
        {
            int il, it, ir, ib;
            dialog_insets(style, &il, &it, &ir, &ib);
            set_rgns_inset(w, il, it, ir, ib);
            return 0;
        }
        case wDraw:
            draw_dialog_window(w, style, parm);
            return 0;
        case wHit:
            return hit_dialog_window(w, style, parm);
        case wDrawGIcon:
            if(style == DialogStyle::ModelessGrow && WINDOW_VISIBLE(w)
               && WINDOW_HILITED(w))
            {
                PlatinumPortGuard guard;
                int sl, st, sr, sb;
                live_struct_bbox(w, &sl, &st, &sr, &sb);
                PenNormal();
                draw_grow_box(sl, st, (sr - sl) - 3, (sb - st) - 3);
            }
            return 0;
        case wNew:
        case wDispose:
        case wGrow:
            return 0;
        default:
            return 0;
    }
}

LONGINT Executor::C_wdef66(INTEGER varcode, WindowPtr window, INTEGER message,
                           LONGINT parm)
{
    /* Odd variants (1057, 1059, ...) are kWindowFloat*Proc in MacWindows.h;
     * even variant 0 is WDEF 66 Movable Modal from appearence. */
    if(varcode & 1)
        return C_wdef67(varcode, window, message, parm);

    WindowPeek w = (WindowPeek)window;
    const int tb_h = platinum::kMovableModalTitlebarHeight;
    switch(message)
    {
        case wCalcRgns:
            set_rgns_inset(w, 3, tb_h + 2, 5, 5);
            return 0;
        case wDraw:
            draw_movable_modal_66(w, parm);
            return 0;
        case wHit:
            return hit_narrow_window(w, tb_h, false, false, parm);
        case wNew:
        case wDispose:
        case wGrow:
        case wDrawGIcon:
            return 0;
        default:
            return 0;
    }
}

LONGINT Executor::C_wdef67(INTEGER varcode, WindowPtr window, INTEGER message,
                           LONGINT parm)
{
    WindowPeek w = (WindowPeek)window;
    bool growable = (varcode & 2) != 0;
    switch(message)
    {
        case wCalcRgns:
            set_rgns_inset(w, 2, platinum::kFloatingTitlebarHeight + 1, 2, 2);
            return 0;
        case wDraw:
            draw_floating_window(w, growable, parm);
            return 0;
        case wHit:
            return hit_narrow_window(w, platinum::kFloatingTitlebarHeight, true,
                                     growable, parm);
        case wDrawGIcon:
            if(growable && WINDOW_VISIBLE(w) && WINDOW_HILITED(w))
            {
                PlatinumPortGuard guard;
                int sl, st, sr, sb;
                live_struct_bbox(w, &sl, &st, &sr, &sb);
                PenNormal();
                draw_grow_box(sl, st, sr - sl, sb - st);
            }
            return 0;
        case wNew:
        case wDispose:
        case wGrow:
            return 0;
        default:
            return 0;
    }
}

/* Classic WDEF 0 remapping when --appearance platinum is active. */
LONGINT Executor::C_wdef_platinum(INTEGER varcode, WindowPtr window,
                                  INTEGER message, LONGINT parm)
{
    WindowPeek w = (WindowPeek)window;
    int zoom_bit = varcode & ZOOMBIT;
    int base = varcode & ~ZOOMBIT;
    if(base > 4 && base != 5)
        base &= 3;

    /* Classic dialogs (dBoxProc=1, plainDBox=2, altDBoxProc=3, movableDBoxProc=5)
     * → Platinum WDEF 65! */
    if(base == dBoxProc || base == plainDBox || base == altDBoxProc
       || base == movableDBoxProc)
    {
        DialogStyle style = (base == plainDBox)       ? DialogStyle::Plain
                          : (base == altDBoxProc)     ? DialogStyle::Shadow
                          : (base == movableDBoxProc) ? DialogStyle::Modeless
                                                      : DialogStyle::ModalBevel;
        switch(message)
        {
            case wCalcRgns:
            {
                int il, it, ir, ib;
                dialog_insets(style, &il, &it, &ir, &ib);
                set_rgns_inset(w, il, it, ir, ib);
                return 0;
            }
            case wDraw:
                draw_dialog_window(w, style, parm);
                return 0;
            case wHit:
                return hit_dialog_window(w, style, parm);
            case wNew:
            case wDispose:
            case wGrow:
                return -1; /* keep Sys7 zoom-state / grow-outline behavior */
            default:
                return -1;
        }
    }

    /* Classic document windows (documentProc=0, noGrowDocProc=4) → WDEF 64 */
    if(base == documentProc || base == noGrowDocProc)
    {
        bool growable = (base == documentProc);
        bool has_zoom = (zoom_bit != 0);
        switch(message)
        {
            case wCalcRgns:
                set_rgns_inset(w, kDocInsetLeft, kDocInsetTop, kDocInsetRight,
                               kDocInsetBottom);
                return 0;
            case wDraw:
                draw_document(w, growable, has_zoom, parm);
                return 0;
            case wHit:
                return hit_document(w, parm, growable, has_zoom);
            case wDrawGIcon:
                if(growable && WINDOW_VISIBLE(w) && WINDOW_HILITED(w))
                {
                    PlatinumPortGuard guard;
                    int sl, st, sr, sb;
                    live_struct_bbox(w, &sl, &st, &sr, &sb);
                    PenNormal();
                    draw_grow_box(sl, st, sr - sl, sb - st);
                    return 0;
                }
                return -1;
            case wNew:
            case wDispose:
            case wGrow:
                return -1;
            default:
                return -1;
        }
    }

    return -1;
}

PASCAL_FUNCTION_PTR(wdef63);
PASCAL_FUNCTION_PTR(wdef64);
PASCAL_FUNCTION_PTR(wdef65);
PASCAL_FUNCTION_PTR(wdef66);
PASCAL_FUNCTION_PTR(wdef67);

Handle Executor::platinum_get_wdef_handle(INTEGER res_id)
{
    if(res_id < 63 || res_id > 67)
        return nullptr;

    static THz s_cached_zone = nullptr;
    static Handle s_handles[5] = {};
    THz cur_sys = LM(SysZone);
    if(s_cached_zone != cur_sys)
    {
        for(int i = 0; i < 5; ++i)
            s_handles[i] = nullptr;
        s_cached_zone = cur_sys;
    }

    int idx = res_id - 63;
    if(!s_handles[idx])
    {
        syn68k_addr_t targets[5] = {
            guest_cast<syn68k_addr_t>(&wdef63),
            guest_cast<syn68k_addr_t>(&wdef64),
            guest_cast<syn68k_addr_t>(&wdef65),
            guest_cast<syn68k_addr_t>(&wdef66),
            guest_cast<syn68k_addr_t>(&wdef67),
        };
        s_handles[idx] = make_native_stub_handle(targets[idx]);
    }
    return s_handles[idx];
}
