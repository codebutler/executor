/* Platinum Appearance Manager — SDK 1.0.4 (trap 0xAA74) implementation.
 * Direct port of codebutler/appearence/appearance/__init__.py + ToolboxRefBook.
 */
#include <base/common.h>
#include <base/functions.impl.h>
#include <rsys/appearance.h>
#include <rsys/appearance_mgr.h>
#include <rsys/gestalt.h>

#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <WindowMgr.h>
#include <MemoryMgr.h>

#include <Appearance.h>

#include <quickdraw/cquick.h>
#include <wind/wind.h>

#include <algorithm>
#include <cstring>

#include "theme_data.h"

using namespace Executor;

namespace
{
bool g_client_registered = false;

OSErr theme_brush_to_rgb(int16_t brush, int16_t depth, Boolean is_color,
                         RGBColor *out)
{
    if(brush < 1 || brush > 16)
        return appearanceBadBrushIndexErr;

    if(!is_color || depth == 1)
    {
        /* 1-bit degradation: dark brushes → black, light/bg brushes → white. */
        uint8_t v = (brush == 13 || brush == 14) ? 0x00 : 0xFF;
        platinum_rgb(v, v, v, out);
        return noErr;
    }

    switch(brush)
    {
        case 1: /* kThemeActiveDialogBackgroundBrush */
        case 2: /* kThemeInactiveDialogBackgroundBrush */
        case 3: /* kThemeActiveAlertBackgroundBrush */
        case 4: /* kThemeInactiveAlertBackgroundBrush */
        case 5: /* kThemeActiveModelessDialogBackgroundBrush */
        case 6: /* kThemeInactiveModelessDialogBackgroundBrush */
        case 7: /* kThemeActiveUtilityWindowBackgroundBrush */
        case 8: /* kThemeInactiveUtilityWindowBackgroundBrush */
            platinum_rgb(0xDD, 0xDD, 0xDD, out);
            return noErr;
        case 9: /* kThemeListViewSortColumnBackgroundBrush */
            platinum_rgb(0xEE, 0xEE, 0xEE, out);
            return noErr;
        case 10: /* kThemeListViewBackgroundBrush */
        case 11: /* kThemeIconLabelBackgroundBrush */
        case 15: /* kThemeDocumentWindowBackgroundBrush */
        case 16: /* kThemeFinderWindowBackgroundBrush */
            platinum_rgb(0xFF, 0xFF, 0xFF, out);
            return noErr;
        case 12: /* kThemeListViewSeparatorBrush */
            platinum_rgb(0xCC, 0xCC, 0xCC, out);
            return noErr;
        case 13: /* kThemeChasingArrowsBrush */
            platinum_rgb(0x00, 0x00, 0x00, out);
            return noErr;
        case 14: /* kThemeDragHiliteBrush — active highlight color */
        {
            uint8_t r, g, b;
            platinum::highlight_rgb(3, &r, &g, &b);
            platinum_rgb(r, g, b, out);
            return noErr;
        }
        default:
            return appearanceBadBrushIndexErr;
    }
}

OSErr theme_text_color_to_rgb(int16_t color_id, int16_t depth, Boolean is_color,
                              RGBColor *out)
{
    if(color_id < 1 || color_id > 38)
        return appearanceBadTextColorIndexErr;

    /* Pressed / selected text colors → WHITE */
    switch(color_id)
    {
        case 11: /* kThemePressedPlacardTextColor */
        case 14: /* kThemePressedPushButtonTextColor */
        case 17: /* kThemePressedBevelButtonTextColor */
        case 20: /* kThemePressedPopupButtonTextColor */
        case 32: /* kThemeSelectedRootMenuTextColor */
        case 35: /* kThemeSelectedMenuItemTextColor */
            platinum_rgb(0xFF, 0xFF, 0xFF, out);
            return noErr;
        default:
            break;
    }

    if(!is_color || depth == 1)
    {
        platinum_rgb(0x00, 0x00, 0x00, out);
        return noErr;
    }

    /* Active text colors → BLACK (appearence/__init__.py GetThemeTextColorRGB) */
    switch(color_id)
    {
        case 1:  /* kThemeActiveDialogTextColor */
        case 3:  /* kThemeActiveAlertTextColor */
        case 5:  /* kThemeActiveModelessDialogTextColor */
        case 7:  /* kThemeActiveWindowHeaderTextColor */
        case 9:  /* kThemeActivePlacardTextColor */
        case 12: /* kThemeActivePushButtonTextColor */
        case 15: /* kThemeActiveBevelButtonTextColor */
        case 18: /* kThemeActivePopupButtonTextColor */
        case 21: /* kThemeIconLabelTextColor */
        case 22: /* kThemeListViewTextColor */
        case 23: /* kThemeActiveDocumentWindowTitleTextColor */
        case 25: /* kThemeActiveMovableModalWindowTitleTextColor */
        case 27: /* kThemeActiveUtilityWindowTitleTextColor */
        case 29: /* kThemeActivePopupWindowTitleColor */
        case 31: /* kThemeActiveRootMenuTextColor */
        case 34: /* kThemeActiveMenuItemTextColor */
        case 37: /* kThemeActivePopupLabelTextColor */
            platinum_rgb(0x00, 0x00, 0x00, out);
            return noErr;
        case 33: /* kThemeDisabledRootMenuTextColor */
        case 36: /* kThemeDisabledMenuItemTextColor */
            platinum_rgb(0x88, 0x88, 0x88, out);
            return noErr;
        default:
            /* Inactive dialog/control/window title text → INACTIVE_DARK (#999999) */
            platinum_rgb(0x99, 0x99, 0x99, out);
            return noErr;
    }
}

using MenuDrawingProcUPP = UPP<void(const Rect *, int16_t, Boolean, uint32_t)>;

void invoke_menu_drawing_proc(ProcPtr proc, const Rect *bounds, uint32_t data)
{
    if(!proc)
        return;
    bool is_color = platinum_is_color_port();
    int16_t depth = is_color ? 32 : 1;
    MenuDrawingProcUPP upp(proc);
    upp(bounds, depth, is_color, data);
}
} /* namespace */

bool Executor::platinum_active(void)
{
    return ROMlib_get_appearance() == appearance_platinum;
}

void Executor::platinum_reset_client_registration(void)
{
    g_client_registered = false;
}

extern "C" void pc_platinum_init(void)
{
    g_client_registered = false;
    /* Sync HiliteRGB with the active Platinum highlight color. */
    uint8_t hr, hg, hb;
    platinum::highlight_rgb(1, &hr, &hg, &hb);
    RGBColor hc;
    platinum_rgb(hr, hg, hb, &hc);
    LM(HiliteRGB) = hc;
    /* Gestalt: Appearance Manager present (bit 0). Version 1.0.1. */
    ROMlib_add_to_gestalt_list(gestaltAppearanceAttr, noErr,
                               (1u << gestaltAppearanceExists));
    ROMlib_add_to_gestalt_list(gestaltAppearanceVersion, noErr, 0x0101);
}

OSErr Executor::C_RegisterAppearanceClient(void)
{
    if(g_client_registered)
        return appearanceProcessRegisteredErr;
    g_client_registered = true;
    return noErr;
}

OSErr Executor::C_UnregisterAppearanceClient(void)
{
    if(!g_client_registered)
        return appearanceProcessNotRegisteredErr;
    g_client_registered = false;
    return noErr;
}

OSErr Executor::C_SetThemePen(int16_t inBrush, int16_t inDepth,
                              Boolean inIsColorDevice)
{
    RGBColor c;
    OSErr err = theme_brush_to_rgb(inBrush, inDepth, inIsColorDevice, &c);
    if(err == noErr)
    {
        PenPat(&qdGlobals().black);
        RGBForeColor(&c);
    }
    return err;
}

OSErr Executor::C_SetThemeBackground(int16_t inBrush, int16_t inDepth,
                                     Boolean inIsColorDevice)
{
    RGBColor c;
    OSErr err = theme_brush_to_rgb(inBrush, inDepth, inIsColorDevice, &c);
    if(err == noErr)
    {
        BackPat(&qdGlobals().white);
        RGBBackColor(&c);
    }
    return err;
}

OSErr Executor::C_SetThemeTextColor(int16_t inColor, int16_t inDepth,
                                    Boolean inIsColorDevice)
{
    RGBColor c;
    OSErr err = theme_text_color_to_rgb(inColor, inDepth, inIsColorDevice, &c);
    if(err == noErr)
        RGBForeColor(&c);
    return err;
}

OSErr Executor::C_SetThemeWindowBackground(WindowPtr inWindow,
                                           int16_t inBrush, Boolean inUpdate)
{
    RGBColor c;
    OSErr err = theme_brush_to_rgb(inBrush, 32, true, &c);
    if(err != noErr)
        return err;
    if(!inWindow)
        return paramErr;

    /* Save and restore thePort because Executor's SetWinColor switches to the
     * window-manager port when the window is visible (windColor.cpp). */
    GrafPtr save_port = qdGlobals().thePort;

    CTabHandle ctab = (CTabHandle)NewHandle(CTAB_STORAGE_FOR_SIZE(12));
    if(!ctab)
        return memFullErr;
    CTAB_SEED(ctab) = 0;
    CTAB_FLAGS(ctab) = 0;
    CTAB_SIZE(ctab) = 12;
    std::memcpy(CTAB_TABLE(ctab), default_color_win_ctab,
                13 * sizeof(ColorSpec));
    ColorSpec *table = CTAB_TABLE(ctab);
    for(int i = 0; i <= 12; ++i)
        if(table[i].value == wContentColor)
            table[i].rgb = c;
    SetWinColor(inWindow, ctab);

    if(inUpdate)
    {
        SetPort(inWindow);
        Rect r = PORT_RECT(inWindow);
        InvalRect(&r);
    }

    if(save_port)
        SetPort(save_port);
    return noErr;
}

/* DrawTheme* below are direct ports of appearence/appearance/__init__.py. */

OSErr Executor::C_DrawThemeWindowHeader(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    platinum_paint_rect(inRect, 0xDD, 0xDD, 0xDD);
    if(inState == kThemeStateActive)
    {
        platinum_frame_rect(inRect, 0, 0, 0);
        platinum_vline(L + 1, T + 1, B - 3, 0xFF, 0xFF, 0xFF);
        platinum_hline(T + 1, L + 1, R - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(B - 2, L + 2, R - 2, 0xAA, 0xAA, 0xAA);
        platinum_vline(R - 2, T + 2, B - 2, 0xAA, 0xAA, 0xAA);
    }
    else
        platinum_frame_rect(inRect, 0x55, 0x55, 0x55);
    return noErr;
}

OSErr Executor::C_DrawThemeWindowListViewHeader(const Rect *inRect,
                                                uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    platinum_paint_rect(inRect, 0xDD, 0xDD, 0xDD);
    if(inState == kThemeStateActive)
    {
        /* 3-sided black frame (no bottom) */
        platinum_vline(L, T, B - 1, 0, 0, 0);
        platinum_hline(T, L, R - 1, 0, 0, 0);
        platinum_vline(R - 1, T, B - 1, 0, 0, 0);
        platinum_vline(L + 1, T + 1, B - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(T + 1, L + 1, R - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(B - 1, L + 2, R - 2, 0xAA, 0xAA, 0xAA);
        platinum_vline(R - 2, T + 2, B - 1, 0xAA, 0xAA, 0xAA);
    }
    else
    {
        platinum_vline(L, T, B - 1, 0x55, 0x55, 0x55);
        platinum_hline(T, L, R - 1, 0x55, 0x55, 0x55);
        platinum_vline(R - 1, T, B - 1, 0x55, 0x55, 0x55);
    }
    return noErr;
}

OSErr Executor::C_DrawThemePlacard(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    if(inState == kThemeStateActive)
    {
        platinum_paint_rect(inRect, 0xDD, 0xDD, 0xDD);
        platinum_frame_rect(inRect, 0, 0, 0);
        /* Left + top white highlight (CDEF 14 / DrawThemePlacard) */
        platinum_vline(L + 1, T + 1, B - 3, 0xFF, 0xFF, 0xFF);
        platinum_hline(T + 1, L + 1, R - 2, 0xFF, 0xFF, 0xFF);
        platinum_hline(B - 2, L + 2, R - 2, 0xAA, 0xAA, 0xAA);
        platinum_vline(R - 2, T + 2, B - 2, 0xAA, 0xAA, 0xAA);
    }
    else
    {
        platinum_paint_rect(inRect, 0xEE, 0xEE, 0xEE);
        platinum_frame_rect(inRect, 0x55, 0x55, 0x55);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeModelessDialogFrame(const Rect *inRect,
                                               uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    platinum_frame_rect(inRect, 0, 0, 0);
    if(inState == kThemeStateActive)
    {
        platinum_vline(R - 2, T + 2, B - 2, 0, 0, 0);
        platinum_hline(B - 2, L + 2, R - 2, 0, 0, 0);
        platinum_vline(R - 3, T + 2, B - 2, 0x99, 0x99, 0x99);
        platinum_hline(B - 3, L + 2, R - 3, 0x99, 0x99, 0x99);
    }
    else
    {
        Rect inner = *inRect;
        InsetRect(&inner, 1, 1);
        platinum_frame_rect(&inner, 0xDD, 0xDD, 0xDD);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeEditTextFrame(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    if(inState == kThemeStateActive)
    {
        /* Outer sunken layer outside rect */
        platinum_hline(T - 1, L - 1, R, 0x88, 0x88, 0x88);
        platinum_vline(L - 1, T - 1, B, 0x88, 0x88, 0x88);
        platinum_vline(R, T - 1, B, 0xFF, 0xFF, 0xFF);
        platinum_hline(B, L - 1, R, 0xFF, 0xFF, 0xFF);
        /* Inner layer */
        platinum_hline(T - 2, L - 2, R + 1, 0xCC, 0xCC, 0xCC);
        platinum_vline(L - 2, T - 2, B + 1, 0xCC, 0xCC, 0xCC);
        platinum_vline(R + 1, T - 2, B + 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(B + 1, L - 2, R + 1, 0xFF, 0xFF, 0xFF);
    }
    else
    {
        Rect r;
        SetRect(&r, L - 1, T - 1, R + 1, B + 1);
        platinum_frame_rect(&r, 0x88, 0x88, 0x88);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeListBoxFrame(const Rect *inRect, uint32_t inState)
{
    return C_DrawThemeEditTextFrame(inRect, inState);
}

OSErr Executor::C_DrawThemeFocusRect(const Rect *inRect, Boolean inHasFocus)
{
    if(!inRect)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    Rect outer, mid, inner;
    SetRect(&outer, L - 3, T - 3, R + 3, B + 3);
    SetRect(&mid, L - 2, T - 2, R + 2, B + 2);
    SetRect(&inner, L - 1, T - 1, R + 1, B + 1);
    if(inHasFocus)
    {
        uint8_t hr, hg, hb;
        platinum::highlight_rgb(3, &hr, &hg, &hb);
        uint8_t ro = (uint8_t)std::min(255, (int)hr + 0x33);
        uint8_t go = (uint8_t)std::min(255, (int)hg + 0x33);
        uint8_t bo = (uint8_t)std::min(255, (int)hb + 0x33);
        platinum_frame_rect(&outer, ro, go, bo);
        platinum_frame_rect(&mid, hr, hg, hb);
        platinum_frame_rect(&inner, hr, hg, hb);
    }
    else
    {
        /* Erase focus ring using the port's current background color. */
        RGBColor bk;
        GetBackColor(&bk);
        uint8_t br = (uint8_t)(bk.red >> 8);
        uint8_t bg = (uint8_t)(bk.green >> 8);
        uint8_t bb = (uint8_t)(bk.blue >> 8);
        platinum_frame_rect(&outer, br, bg, bb);
        platinum_frame_rect(&mid, br, bg, bb);
        platinum_frame_rect(&inner, br, bg, bb);
    }
    return noErr;
}

OSErr Executor::C_DrawThemePrimaryGroup(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    uint8_t outer = (inState == kThemeStateActive) ? 0x99 : 0xBB;
    Rect r = *inRect;
    InsetRect(&r, 1, 1);
    platinum_frame_rect(&r, 0xEE, 0xEE, 0xEE);
    platinum_frame_rect(inRect, outer, outer, outer);
    return noErr;
}

OSErr Executor::C_DrawThemeSecondaryGroup(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    uint8_t outer = (inState == kThemeStateActive) ? 0xAA : 0xCC;
    Rect r = *inRect;
    InsetRect(&r, 1, 1);
    platinum_frame_rect(&r, 0xEE, 0xEE, 0xEE);
    platinum_frame_rect(inRect, outer, outer, outer);
    return noErr;
}

OSErr Executor::C_DrawThemeSeparator(const Rect *inRect, uint32_t inState)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    const INTEGER w = R - L, h = B - T;
    uint8_t dark = (inState == kThemeStateActive) ? 0xBB : 0x88;
    uint8_t light = (inState == kThemeStateActive) ? 0xDD : 0xFF;
    if(w >= h)
    {
        INTEGER mid = T + h / 2;
        platinum_hline(mid, L, R - 1, dark, dark, dark);
        platinum_hline(mid + 1, L, R - 1, light, light, light);
    }
    else
    {
        INTEGER mid = L + w / 2;
        platinum_vline(mid, T, B - 1, dark, dark, dark);
        platinum_vline(mid + 1, T, B - 1, light, light, light);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeMenuBarBackground(const Rect *inBounds,
                                             int16_t /*inState*/,
                                             uint32_t /*inAttributes*/)
{
    if(!inBounds)
        return paramErr;
    PlatinumPortGuard guard;
    platinum_paint_rect(inBounds, platinum::kMenuBar[0], platinum::kMenuBar[1],
                        platinum::kMenuBar[2]);
    platinum_hline(inBounds->top, inBounds->left, inBounds->right - 1, 0xEE,
                   0xEE, 0xEE);
    platinum_hline(inBounds->bottom - 2, inBounds->left, inBounds->right - 1,
                   0xAA, 0xAA, 0xAA);
    platinum_hline(inBounds->bottom - 1, inBounds->left, inBounds->right - 1,
                   0, 0, 0);
    return noErr;
}

OSErr Executor::C_DrawThemeMenuTitle(const Rect * /*inMenuBarRect*/,
                                     const Rect *inTitleRect, int16_t inState,
                                     uint32_t /*inAttributes*/,
                                     ProcPtr inTitleProc, uint32_t inTitleData)
{
    if(!inTitleRect)
        return paramErr;
    PlatinumPortGuard guard;
    if(inState == kThemeMenuSelected)
    {
        uint8_t hr, hg, hb;
        platinum::highlight_rgb(3, &hr, &hg, &hb);
        platinum_paint_rect(inTitleRect, hr, hg, hb);
        platinum_fore(0xFF, 0xFF, 0xFF);
        platinum_back(hr, hg, hb);
    }
    else
    {
        platinum_paint_rect(inTitleRect, platinum::kMenuBar[0],
                            platinum::kMenuBar[1], platinum::kMenuBar[2]);
        if(inState == kThemeMenuDisabled)
            platinum_fore(0x88, 0x88, 0x88);
        else
            platinum_fore(0, 0, 0);
        platinum_back(platinum::kMenuBar[0], platinum::kMenuBar[1],
                      platinum::kMenuBar[2]);
    }
    invoke_menu_drawing_proc(inTitleProc, inTitleRect, inTitleData);
    return noErr;
}

OSErr Executor::C_GetThemeMenuBarHeight(GUEST<int16_t> *outHeight)
{
    if(!outHeight)
        return paramErr;
    *outHeight = platinum::kMenuBarHeight;
    return noErr;
}

OSErr Executor::C_DrawThemeMenuBackground(const Rect *inMenuRect,
                                          int16_t /*inMenuType*/)
{
    if(!inMenuRect)
        return paramErr;
    PlatinumPortGuard guard;
    platinum_paint_rect(inMenuRect, 0xFF, 0xFF, 0xFF);
    platinum_frame_rect(inMenuRect, 0, 0, 0);
    /* 2px drop shadow (bottom-right) — MDEF 63 / DrawThemeMenuBackground */
    for(int i = 0; i < 2; ++i)
    {
        platinum_vline(inMenuRect->right + i, inMenuRect->top + 2,
                       inMenuRect->bottom + i, 0x88, 0x88, 0x88);
        platinum_hline(inMenuRect->bottom + i, inMenuRect->left + 2,
                       inMenuRect->right + i, 0x88, 0x88, 0x88);
    }
    return noErr;
}

OSErr Executor::C_GetThemeMenuBackgroundRegion(const Rect *inMenuRect,
                                               int16_t /*menuType*/,
                                               RgnHandle region)
{
    if(!inMenuRect || !region)
        return paramErr;
    /* Include both menu rect and its 2px bottom-right drop shadow. */
    Rect shadow_r;
    SetRect(&shadow_r, inMenuRect->left + 2, inMenuRect->top + 2,
            inMenuRect->right + 2, inMenuRect->bottom + 2);
    RgnHandle tmp = NewRgn();
    RectRgn(region, inMenuRect);
    if(tmp)
    {
        RectRgn(tmp, &shadow_r);
        UnionRgn(region, tmp, region);
        DisposeRgn(tmp);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeMenuItem(const Rect * /*inMenuRect*/,
                                    const Rect *inItemRect,
                                    int16_t /*inVirtualMenuTop*/,
                                    int16_t /*inVirtualMenuBottom*/,
                                    int16_t inState, int16_t inItemType,
                                    ProcPtr inDrawProc, uint32_t inUserData)
{
    if(!inItemRect)
        return paramErr;
    PlatinumPortGuard guard;

    uint8_t hr, hg, hb;
    platinum::highlight_rgb(3, &hr, &hg, &hb);

    if(inState == kThemeMenuSelected)
    {
        platinum_paint_rect(inItemRect, hr, hg, hb);
        platinum_fore(0xFF, 0xFF, 0xFF);
        platinum_back(hr, hg, hb);
    }
    else
    {
        platinum_paint_rect(inItemRect, 0xFF, 0xFF, 0xFF);
        if(inState == kThemeMenuDisabled)
            platinum_fore(0x88, 0x88, 0x88);
        else
            platinum_fore(0, 0, 0);
        platinum_back(0xFF, 0xFF, 0xFF);
    }

    uint8_t fg_r = (inState == kThemeMenuSelected) ? 0xFF
                 : (inState == kThemeMenuDisabled) ? 0x88
                                                   : 0x00;

    if(inItemType == kThemeMenuItemHierarchical)
    {
        /* Right-pointing submenu triangle — appearence/__init__.py & mdef63 */
        INTEGER ax = inItemRect->right - 10;
        INTEGER ay = (inItemRect->top + inItemRect->bottom) / 2;
        for(INTEGER i = 0; i < 5; ++i)
            platinum_vline(ax + i, ay - 4 + i, ay + 4 - i, fg_r, fg_r, fg_r);
    }
    else if(inItemType == kThemeMenuItemScrollUpArrow)
    {
        INTEGER cx = (inItemRect->left + inItemRect->right) / 2;
        INTEGER cy = (inItemRect->top + inItemRect->bottom) / 2;
        for(INTEGER i = 0; i < 5; ++i)
            platinum_hline(cy - 2 + i, cx - i, cx + i, fg_r, fg_r, fg_r);
    }
    else if(inItemType == kThemeMenuItemScrollDownArrow)
    {
        INTEGER cx = (inItemRect->left + inItemRect->right) / 2;
        INTEGER cy = (inItemRect->top + inItemRect->bottom) / 2;
        for(INTEGER i = 0; i < 5; ++i)
            platinum_hline(cy + 2 - i, cx - i, cx + i, fg_r, fg_r, fg_r);
    }

    invoke_menu_drawing_proc(inDrawProc, inItemRect, inUserData);
    return noErr;
}

OSErr Executor::C_DrawThemeMenuSeparator(const Rect *inItemRect)
{
    if(!inItemRect)
        return paramErr;
    PlatinumPortGuard guard;
    INTEGER mid = (inItemRect->top + inItemRect->bottom) / 2;
    platinum_hline(mid, inItemRect->left + 1, inItemRect->right - 2, 0x88, 0x88,
                   0x88);
    platinum_hline(mid + 1, inItemRect->left + 1, inItemRect->right - 2, 0xFF,
                   0xFF, 0xFF);
    return noErr;
}

OSErr Executor::C_GetThemeMenuSeparatorHeight(GUEST<int16_t> *outHeight)
{
    if(!outHeight)
        return paramErr;
    *outHeight = platinum::kMenuSeparatorHeight;
    return noErr;
}

OSErr Executor::C_GetThemeMenuItemExtra(int16_t inItemType,
                                        GUEST<int16_t> *outHeight,
                                        GUEST<int16_t> *outWidth)
{
    int16_t h = 4, w = 18;
    if(inItemType == kThemeMenuItemScrollUpArrow
       || inItemType == kThemeMenuItemScrollDownArrow)
    {
        h = 16;
        w = 0;
    }
    if(outHeight)
        *outHeight = h;
    if(outWidth)
        *outWidth = w;
    return noErr;
}

OSErr Executor::C_GetThemeMenuTitleExtra(GUEST<int16_t> *outWidth,
                                         Boolean inIsSquished)
{
    if(outWidth)
        *outWidth = inIsSquished ? 8 : 14;
    return noErr;
}

OSErr Executor::C_DrawThemeGenericWell(const Rect *inRect, uint32_t inState,
                                       Boolean inFillCenter)
{
    if(!inRect || inState == kThemeStatePressed)
        return paramErr;
    PlatinumPortGuard guard;
    const INTEGER L = inRect->left, T = inRect->top;
    const INTEGER R = inRect->right, B = inRect->bottom;
    if(inFillCenter)
    {
        Rect face;
        SetRect(&face, L + 2, T + 2, R - 2, B - 2);
        platinum_paint_rect(&face, 0xFF, 0xFF, 0xFF);
    }
    if(inState == kThemeStateActive)
    {
        platinum_hline(T, L, R - 1, 0x88, 0x88, 0x88);
        platinum_vline(L, T, B - 1, 0x88, 0x88, 0x88);
        platinum_vline(R - 1, T, B - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(B - 1, L, R - 1, 0xFF, 0xFF, 0xFF);
        platinum_hline(T + 1, L + 1, R - 2, 0x55, 0x55, 0x55);
        platinum_vline(L + 1, T + 1, B - 2, 0x55, 0x55, 0x55);
    }
    else
    {
        platinum_frame_rect(inRect, 0xAA, 0xAA, 0xAA);
        Rect r = *inRect;
        InsetRect(&r, 1, 1);
        platinum_frame_rect(&r, 0xDD, 0xDD, 0xDD);
    }
    return noErr;
}

OSErr Executor::C_DrawThemeFocusRegion(RgnHandle inRegion, Boolean inHasFocus)
{
    if(!inRegion)
        return paramErr;
    PlatinumPortGuard guard;

    /* True region focus ring: outer = expand(inRegion, 3) - expand(inRegion, 2),
     * inner = expand(inRegion, 2) - inRegion. Works for arbitrary shapes! */
    RgnHandle exp2 = NewRgn();
    RgnHandle exp3 = NewRgn();
    RgnHandle ring_inner = NewRgn();
    RgnHandle ring_outer = NewRgn();
    if(!exp2 || !exp3 || !ring_inner || !ring_outer)
    {
        if(exp2) DisposeRgn(exp2);
        if(exp3) DisposeRgn(exp3);
        if(ring_inner) DisposeRgn(ring_inner);
        if(ring_outer) DisposeRgn(ring_outer);
        Rect r = (*inRegion)->rgnBBox;
        return C_DrawThemeFocusRect(&r, inHasFocus);
    }

    CopyRgn(inRegion, exp2);
    InsetRgn(exp2, -2, -2);
    CopyRgn(inRegion, exp3);
    InsetRgn(exp3, -3, -3);

    DiffRgn(exp2, inRegion, ring_inner);
    DiffRgn(exp3, exp2, ring_outer);

    PenNormal();
    if(inHasFocus)
    {
        uint8_t hr, hg, hb;
        platinum::highlight_rgb(3, &hr, &hg, &hb);
        uint8_t ro = (uint8_t)std::min(255, (int)hr + 0x33);
        uint8_t go = (uint8_t)std::min(255, (int)hg + 0x33);
        uint8_t bo = (uint8_t)std::min(255, (int)hb + 0x33);
        platinum_fore(ro, go, bo);
        PaintRgn(ring_outer);
        platinum_fore(hr, hg, hb);
        PaintRgn(ring_inner);
    }
    else
    {
        RGBColor bk;
        GetBackColor(&bk);
        uint8_t br = (uint8_t)(bk.red >> 8);
        uint8_t bg = (uint8_t)(bk.green >> 8);
        uint8_t bb = (uint8_t)(bk.blue >> 8);
        platinum_fore(br, bg, bb);
        PaintRgn(ring_outer);
        PaintRgn(ring_inner);
    }

    DisposeRgn(exp2);
    DisposeRgn(exp3);
    DisposeRgn(ring_inner);
    DisposeRgn(ring_outer);
    return noErr;
}

Boolean Executor::C_IsThemeInColor(int16_t inDepth, Boolean inIsColorDevice)
{
    return inIsColorDevice && inDepth >= 4;
}

OSErr Executor::C_GetThemeAccentColors(GUEST<CTabHandle> *outColors)
{
    if(!outColors)
        return paramErr;
    /* ToolboxRefBook p.60: returns a copy of the 5 Platinum accent colors
     * (c0_Base .. c4_Darkest) for the active Platinum color scheme. */
    CTabHandle ctab = (CTabHandle)NewHandle(CTAB_STORAGE_FOR_SIZE(4));
    if(!ctab)
    {
        *outColors = nullptr;
        return memFullErr;
    }
    CTAB_SEED(ctab) = 0;
    CTAB_FLAGS(ctab) = 0;
    CTAB_SIZE(ctab) = 4; /* 5 entries: 0..4 */
    ColorSpec *table = CTAB_TABLE(ctab);
    const platinum::ColorScheme &s = platinum::active_scheme();
    for(int i = 0; i < 5; ++i)
    {
        table[i].value = (INTEGER)i;
        platinum_rgb(s.colors[i][0], s.colors[i][1], s.colors[i][2],
                     &table[i].rgb);
    }
    *outColors = ctab;
    return noErr;
}
