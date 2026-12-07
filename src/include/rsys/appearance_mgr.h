/* Platinum Appearance Manager — native ROMlib port of appearence RE. */
#pragma once

#include <base/common.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <WindowMgr.h>
#include <ControlMgr.h>
#include <MenuMgr.h>

namespace Executor
{
/* Boot: Gestalt 'appr'/'apvr'. Called after InitResources(). */
extern "C" void pc_platinum_init(void);

bool platinum_active(void);

/* Runtime color scheme (Variation) & Highlight Color selection (M4).
 * Defaults: scheme = "Silver", highlight = "Lavender" (#6666CC). */
bool platinum_set_color_scheme(const char *name);
const char *platinum_get_color_scheme(void);
int platinum_color_scheme_count(void);
const char *platinum_color_scheme_name(int index);

bool platinum_set_highlight_color(const char *name);
const char *platinum_get_highlight_color(void);
int platinum_highlight_color_count(void);
const char *platinum_highlight_color_name(int index);

/* Reset registration state (for test harnesses). */
void platinum_reset_client_registration(void);

/* Native WDEF entrypoints (classic WDEF 0 remap + WDEF 63..67 direct). */
LONGINT C_wdef_platinum(INTEGER varcode, WindowPtr window, INTEGER message,
                        LONGINT parm);
LONGINT C_wdef63(INTEGER varcode, WindowPtr window, INTEGER message,
                 LONGINT parm);
LONGINT C_wdef64(INTEGER varcode, WindowPtr window, INTEGER message,
                 LONGINT parm);
LONGINT C_wdef65(INTEGER varcode, WindowPtr window, INTEGER message,
                 LONGINT parm);
LONGINT C_wdef66(INTEGER varcode, WindowPtr window, INTEGER message,
                 LONGINT parm);
LONGINT C_wdef67(INTEGER varcode, WindowPtr window, INTEGER message,
                 LONGINT parm);

/* Native CDEF entrypoints (classic CDEF 0/1/63 remap + CDEF 2..31 direct). */
LONGINT C_cdef_platinum(INTEGER var, ControlHandle c, INTEGER mess,
                        LONGINT param);
LONGINT C_cdef_platinum_scroll(INTEGER var, ControlHandle c, INTEGER mess,
                               LONGINT param);
LONGINT C_cdef_platinum_popup(INTEGER var, ControlHandle c, INTEGER mess,
                              LONGINT param);
LONGINT C_cdef_platinum_zoo(INTEGER cdef_id, INTEGER var, ControlHandle c,
                            INTEGER mess, LONGINT param);

/* Synthetic WDEF/CDEF resource handles for Appearance Manager IDs (WDEF 63..67,
 * CDEF 2..31) when the System file does not contain them. Returns nullptr if
 * res_id is outside the handled Platinum range. */
Handle platinum_get_wdef_handle(INTEGER res_id);
Handle platinum_get_cdef_handle(INTEGER res_id);

/* Menu hooks (MBDF 63 / MDEF 63). */
int32_t C_mbdf_platinum(int16_t sel, int16_t mess, int16_t param1,
                        int32_t param2);
void C_mdef_platinum(INTEGER mess, MenuHandle mh, Rect *rp, Point p,
                     GUEST<INTEGER> *item);
void platinum_draw_menubar_bevel(const Rect *bar_rect);
void platinum_draw_menu_divider(const Rect *item_rect);

/* Save/restore fore+back color, pen state, and text settings across a draw. */
struct PlatinumPortGuard
{
    RGBColor fg_, bk_;
    PenState pen_;
    INTEGER font_, size_, mode_;
    Style face_;
    bool has_color_;
    PlatinumPortGuard();
    ~PlatinumPortGuard();
};

/* Theme paint helpers used by DrawTheme* and defprocs. */
bool platinum_is_color_port(void);
void platinum_rgb(uint8_t r, uint8_t g, uint8_t b, RGBColor *out);
void platinum_fore(uint8_t r, uint8_t g, uint8_t b);
void platinum_back(uint8_t r, uint8_t g, uint8_t b);
void platinum_pixel(INTEGER x, INTEGER y, uint8_t r8, uint8_t g8, uint8_t b8);
void platinum_paint_rect(const Rect *r, uint8_t r8, uint8_t g8, uint8_t b8);
void platinum_frame_rect(const Rect *r, uint8_t r8, uint8_t g8, uint8_t b8);
void platinum_hline(INTEGER y, INTEGER x1, INTEGER x2, uint8_t r8, uint8_t g8,
                    uint8_t b8);
void platinum_vline(INTEGER x, INTEGER y1, INTEGER y2, uint8_t r8, uint8_t g8,
                    uint8_t b8);
/* Blit 4bpp nibbles. Pixels with nibble > skip_above are transparent.
 * WDEF widgets: skip_above=0xA. CDEF23 linear glyphs: 0xF. Thumb: 0x8. */
void platinum_blit_4bpp(INTEGER dst_h, INTEGER dst_v, const uint8_t *nibbles,
                        INTEGER width, INTEGER height, INTEGER row_bytes,
                        const RGBColor *clut /* 16 entries */,
                        int skip_above = 0xA);
/* Blit 4bpp nibbles masked by a 1bpp MSB-first mask (row_bytes_mask = (w+7)/8). */
void platinum_blit_4bpp_masked(INTEGER dst_h, INTEGER dst_v,
                               const uint8_t *nibbles, const uint8_t *mask,
                               INTEGER width, INTEGER height,
                               INTEGER row_bytes_4bpp, INTEGER row_bytes_mask,
                               const RGBColor *clut /* 16 entries */,
                               int skip_above = 0xE);
/* Blit 1bpp MSB-first bitmap in a solid RGB foreground color. */
void platinum_blit_1bpp(INTEGER dst_h, INTEGER dst_v, const uint8_t *bits,
                        INTEGER width, INTEGER height, INTEGER row_bytes,
                        uint8_t r8, uint8_t g8, uint8_t b8);

void platinum_draw_document_window(WindowPeek w, INTEGER varcode, LONGINT parm);
void platinum_draw_push_button(ControlHandle c, INTEGER part);
void platinum_draw_checkbox(ControlHandle c, INTEGER part);
void platinum_draw_radio(ControlHandle c, INTEGER part);
void platinum_draw_scrollbar(ControlHandle c, INTEGER part);
void platinum_draw_popup_button(ControlHandle c, INTEGER part);

/* Menu bar color (#CCCCCC) and active highlight color (default Lavender #6666CC). */
void platinum_menu_bar_color(RGBColor *bar_color);
void platinum_menu_hilite_color(RGBColor *c);
}
