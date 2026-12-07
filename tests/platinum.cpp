#include "gtest/gtest.h"
#include "compat.h"

#include <Appearance.h>
#include <CQuickDraw.h>
#include <ControlMgr.h>
#include <Gestalt.h>
#include <QuickDraw.h>
#include <WindowMgr.h>

#include <rsys/appearance.h>
#include <rsys/appearance_mgr.h>
#include <quickdraw/cquick.h>
#include <ctl/ctl.h>
#include <wind/wind.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace Executor;

namespace
{
struct RgbaWorld
{
    GWorldPtr gw = nullptr;
    CGrafPtr save_port = nullptr;
    GDHandle save_gd = nullptr;
    int width = 0, height = 0;

    RgbaWorld(int w, int h, uint8_t bg_r = 0xDD, uint8_t bg_g = 0xDD,
              uint8_t bg_b = 0xDD)
        : width(w), height(h)
    {
        GetGWorld(PTR(save_port), PTR(save_gd));
        Rect r;
        SetRect(&r, 0, 0, w, h);
        OSErr err = NewGWorld(PTR(gw), 32, &r, nullptr, nullptr, 0);
        EXPECT_EQ(noErr, err);
        LockPixels(gw->portPixMap);
        SetGWorld(gw, nullptr);
        clear(bg_r, bg_g, bg_b);
    }

    ~RgbaWorld()
    {
        SetGWorld(save_port, save_gd);
        if(gw)
        {
            UnlockPixels(gw->portPixMap);
            DisposeGWorld(gw);
        }
    }

    void clear(uint8_t r8, uint8_t g8, uint8_t b8)
    {
        Rect r;
        SetRect(&r, 0, 0, width, height);
        platinum_paint_rect(&r, r8, g8, b8);
    }

    uint32_t pixel(int x, int y) const
    {
        PixMapHandle pm = gw->portPixMap;
        int rowBytes = (*pm)->rowBytes & 0x3FFF;
        const uint8_t *base = (const uint8_t *)(*pm)->baseAddr.get();
        const uint8_t *p = base + y * rowBytes + x * 4;
        /* Mac 32bpp XRGB big-endian: [0]=X, [1]=R, [2]=G, [3]=B */
        return ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    }

    int countNonColor(const Rect &r, uint32_t bg_rgb) const
    {
        int cnt = 0;
        for(int y = std::max<int>(0, r.top); y < std::min<int>(height, r.bottom); ++y)
            for(int x = std::max<int>(0, r.left); x < std::min<int>(width, r.right); ++x)
                if(pixel(x, y) != bg_rgb)
                    ++cnt;
        return cnt;
    }

    bool writePpm(const std::string &path) const
    {
        FILE *f = std::fopen(path.c_str(), "wb");
        if(!f)
            return false;
        std::fprintf(f, "P6\n%d %d\n255\n", width, height);
        std::vector<uint8_t> row((size_t)width * 3);
        for(int y = 0; y < height; ++y)
        {
            for(int x = 0; x < width; ++x)
            {
                uint32_t rgb = pixel(x, y);
                row[(size_t)x * 3 + 0] = (uint8_t)((rgb >> 16) & 0xFF);
                row[(size_t)x * 3 + 1] = (uint8_t)((rgb >> 8) & 0xFF);
                row[(size_t)x * 3 + 2] = (uint8_t)(rgb & 0xFF);
            }
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
        return true;
    }
};

struct PlatinumTest : public testing::Test
{
    void SetUp() override
    {
        ROMlib_parse_appearance("platinum");
        pc_platinum_init();
        platinum_set_color_scheme("Silver");
        platinum_set_highlight_color("Lavender");
        platinum_reset_client_registration();
    }
};
} /* namespace */

/* -------------------------------------------------------------------------
 * M2: Gestalt, Registration, Brushes, Text Colors, Menu Queries, Accent Colors
 * ------------------------------------------------------------------------- */
TEST_F(PlatinumTest, GestaltAndClientRegistration)
{
    GUEST<LONGINT> resp = 0;
    EXPECT_EQ(noErr, Gestalt(gestaltAppearanceAttr, &resp));
    EXPECT_NE(0, resp.get() & (1 << gestaltAppearanceExists));
    EXPECT_EQ(noErr, Gestalt(gestaltAppearanceVersion, &resp));
    EXPECT_EQ(0x0101, resp.get());

    /* Unregister before register → appearanceProcessNotRegisteredErr */
    EXPECT_EQ(appearanceProcessNotRegisteredErr, UnregisterAppearanceClient());
    EXPECT_EQ(noErr, RegisterAppearanceClient());
    /* Double register → appearanceProcessRegisteredErr */
    EXPECT_EQ(appearanceProcessRegisteredErr, RegisterAppearanceClient());
    EXPECT_EQ(noErr, UnregisterAppearanceClient());
    EXPECT_EQ(appearanceProcessNotRegisteredErr, UnregisterAppearanceClient());
}

TEST_F(PlatinumTest, SetThemeBrushesAndTextColors)
{
    RgbaWorld gw(64, 64);

    EXPECT_EQ(appearanceBadBrushIndexErr, SetThemePen(0, 32, true));
    EXPECT_EQ(appearanceBadBrushIndexErr, SetThemePen(17, 32, true));
    EXPECT_EQ(noErr, SetThemePen(1, 32, true));
    RGBColor fg;
    GetForeColor(&fg);
    EXPECT_EQ(0xDDDD, fg.red);

    /* kThemeDragHiliteBrush (14) tracks active highlight color */
    platinum_set_highlight_color("Crimson");
    EXPECT_EQ(noErr, SetThemePen(14, 32, true));
    GetForeColor(&fg);
    EXPECT_EQ(0xCCCC, fg.red);
    EXPECT_EQ(0x3333, fg.green);
    EXPECT_EQ(0x3333, fg.blue);

    /* Text colors: active=black, pressed=white, disabled=#888, inactive=#999 */
    EXPECT_EQ(appearanceBadTextColorIndexErr, SetThemeTextColor(0, 32, true));
    EXPECT_EQ(appearanceBadTextColorIndexErr, SetThemeTextColor(39, 32, true));

    EXPECT_EQ(noErr, SetThemeTextColor(1, 32, true)); /* ActiveDialog */
    GetForeColor(&fg);
    EXPECT_EQ(0x0000, fg.red);

    EXPECT_EQ(noErr, SetThemeTextColor(14, 32, true)); /* PressedPushButton */
    GetForeColor(&fg);
    EXPECT_EQ(0xFFFF, fg.red);

    EXPECT_EQ(noErr, SetThemeTextColor(36, 32, true)); /* DisabledMenuItem */
    GetForeColor(&fg);
    EXPECT_EQ(0x8888, fg.red);

    EXPECT_EQ(noErr, SetThemeTextColor(2, 32, true)); /* InactiveDialog */
    GetForeColor(&fg);
    EXPECT_EQ(0x9999, fg.red);
}

TEST_F(PlatinumTest, MenuQueriesAndAccentColors)
{
    GUEST<int16_t> h = 0, w = 0;
    EXPECT_EQ(noErr, GetThemeMenuBarHeight(&h));
    EXPECT_EQ(20, h.get());
    EXPECT_EQ(noErr, GetThemeMenuSeparatorHeight(&h));
    EXPECT_EQ(12, h.get());
    EXPECT_EQ(noErr, GetThemeMenuTitleExtra(&w, false));
    EXPECT_EQ(14, w.get());
    EXPECT_EQ(noErr, GetThemeMenuTitleExtra(&w, true));
    EXPECT_EQ(8, w.get());
    EXPECT_EQ(noErr, GetThemeMenuItemExtra(kThemeMenuItemPlain, &h, &w));
    EXPECT_EQ(4, h.get());
    EXPECT_EQ(18, w.get());
    EXPECT_EQ(noErr, GetThemeMenuItemExtra(kThemeMenuItemScrollUpArrow, &h, &w));
    EXPECT_EQ(16, h.get());
    EXPECT_EQ(0, w.get());

    EXPECT_TRUE(IsThemeInColor(32, true));
    EXPECT_FALSE(IsThemeInColor(1, true));
    EXPECT_FALSE(IsThemeInColor(32, false));

    /* GetThemeAccentColors returns 5-entry CTabHandle for active scheme */
    platinum_set_color_scheme("Sapphire");
    GUEST<CTabHandle> ct_g = nullptr;
    EXPECT_EQ(noErr, GetThemeAccentColors(&ct_g));
    ASSERT_NE(nullptr, ct_g.get());
    CTabHandle ct = ct_g.get();
    EXPECT_EQ(4, CTAB_SIZE(ct));
    /* Sapphire c0 = #3366CC */
    EXPECT_EQ(0x3333, CTAB_TABLE(ct)[0].rgb.red);
    EXPECT_EQ(0x6666, CTAB_TABLE(ct)[0].rgb.green);
    EXPECT_EQ(0xCCCC, CTAB_TABLE(ct)[0].rgb.blue);
    DisposeHandle((Handle)ct);

    /* GetThemeMenuBackgroundRegion includes 2px drop shadow */
    Rect mr;
    SetRect(&mr, 10, 20, 110, 120);
    RgnHandle rgn = NewRgn();
    EXPECT_EQ(noErr, GetThemeMenuBackgroundRegion(&mr, kThemeMenuTypePullDown, rgn));
    EXPECT_EQ(112, (*rgn)->rgnBBox.right);
    EXPECT_EQ(122, (*rgn)->rgnBBox.bottom);
    DisposeRgn(rgn);
}

TEST_F(PlatinumTest, DrawThemePrimitivesAndHighlightColor)
{
    RgbaWorld gw(240, 200, 0xFF, 0xFF, 0xFF);
    Rect r;

    /* WindowHeader active */
    SetRect(&r, 10, 10, 110, 32);
    EXPECT_EQ(noErr, DrawThemeWindowHeader(&r, kThemeStateActive));
    EXPECT_EQ(0x000000u, gw.pixel(10, 10));
    EXPECT_EQ(0xFFFFFFu, gw.pixel(11, 11));
    EXPECT_EQ(0xDDDDDDu, gw.pixel(50, 20));
    EXPECT_EQ(0xAAAAAAu, gw.pixel(108, 30));

    /* Placard active + disabled */
    SetRect(&r, 120, 10, 220, 32);
    EXPECT_EQ(noErr, DrawThemePlacard(&r, kThemeStateActive));
    EXPECT_EQ(0x000000u, gw.pixel(120, 10));
    EXPECT_EQ(0xDDDDDDu, gw.pixel(160, 20));

    /* FocusRect tracks Highlight Color (Lavender #6666CC vs Crimson #CC3333) */
    SetRect(&r, 20, 50, 100, 74);
    platinum_set_highlight_color("Lavender");
    EXPECT_EQ(noErr, DrawThemeFocusRect(&r, true));
    EXPECT_EQ(0x6666CCu, gw.pixel(19, 49));
    platinum_set_highlight_color("Crimson");
    EXPECT_EQ(noErr, DrawThemeFocusRect(&r, true));
    EXPECT_EQ(0xCC3333u, gw.pixel(19, 49));
    /* Erase focus ring */
    platinum_back(0xFF, 0xFF, 0xFF);
    EXPECT_EQ(noErr, DrawThemeFocusRect(&r, false));
    EXPECT_EQ(0xFFFFFFu, gw.pixel(19, 49));

    /* FocusRegion draw + erase */
    RgnHandle frgn = NewRgn();
    SetRectRgn(frgn, 130, 50, 210, 74);
    platinum_set_highlight_color("Sapphire");
    EXPECT_EQ(noErr, DrawThemeFocusRegion(frgn, true));
    EXPECT_EQ(0x3366FFu, gw.pixel(129, 49));
    EXPECT_EQ(noErr, DrawThemeFocusRegion(frgn, false));
    EXPECT_EQ(0xFFFFFFu, gw.pixel(129, 49));
    DisposeRgn(frgn);

    /* MenuBarBackground */
    SetRect(&r, 0, 100, 240, 120);
    EXPECT_EQ(noErr, DrawThemeMenuBarBackground(&r, kThemeMenuBarNormal, 0));
    EXPECT_EQ(0xEEEEEEu, gw.pixel(50, 100));
    EXPECT_EQ(0xCCCCCCu, gw.pixel(50, 110));
    EXPECT_EQ(0xAAAAAAu, gw.pixel(50, 118));
    EXPECT_EQ(0x000000u, gw.pixel(50, 119));

    /* MenuItem selected uses active highlight color */
    platinum_set_highlight_color("Lavender");
    SetRect(&r, 10, 130, 150, 148);
    EXPECT_EQ(noErr, DrawThemeMenuItem(&r, &r, 130, 180, kThemeMenuSelected,
                                       kThemeMenuItemHierarchical, nullptr, 0));
    EXPECT_EQ(0x6666CCu, gw.pixel(15, 138));
}

/* -------------------------------------------------------------------------
 * M2 + M4: WDEF 63, 64, 65, 66, 67
 * ------------------------------------------------------------------------- */
TEST_F(PlatinumTest, AllPlatinumWdefsCalcRgnsDrawAndHit)
{
    const int proc_ids[] = {
        documentProc,   /* classic WDEF 0 doc → WDEF 64 */
        dBoxProc,       /* classic WDEF 0 modal → WDEF 65 ModalBevel */
        plainDBox,      /* classic WDEF 0 plain → WDEF 65 Plain */
        altDBoxProc,    /* classic WDEF 0 shadow → WDEF 65 Shadow */
        movableDBoxProc,/* classic WDEF 0 movable → WDEF 65 Modeless */
        1008,           /* WDEF 63 Utility */
        1025,           /* WDEF 64 kWindowGrowDocumentProc */
        1042,           /* WDEF 65 kWindowModalDialogProc */
        1043,           /* WDEF 65 kWindowMovableModalDialogProc */
        1056,           /* WDEF 66 MovableModal */
        1057,           /* WDEF 66 kWindowFloatProc */
        1072,           /* WDEF 67 Floating */
    };

    for(int pid : proc_ids)
    {
        Rect bounds;
        SetRect(&bounds, 40, 50, 260, 180);
        WindowPtr w = NewCWindow(nullptr, &bounds, PSTR("Test"), true, pid,
                                 (WindowPtr)-1, true, 0);
        ASSERT_NE(nullptr, w) << "Failed NewCWindow for procID=" << pid;
        WindowPeek wp = (WindowPeek)w;
        Rect sbb = (*WINDOW_STRUCT_REGION(wp))->rgnBBox;
        Rect cbb = (*WINDOW_CONT_REGION(wp))->rgnBBox;
        /* Struct region must strictly contain content region */
        EXPECT_LE(sbb.left, cbb.left) << "procID=" << pid;
        EXPECT_LE(sbb.top, cbb.top) << "procID=" << pid;
        EXPECT_GE(sbb.right, cbb.right) << "procID=" << pid;
        EXPECT_GE(sbb.bottom, cbb.bottom) << "procID=" << pid;

        /* Hit-test inside content must return wInContent */
        Point cp = { (INTEGER)((cbb.top + cbb.bottom) / 2),
                     (INTEGER)((cbb.left + cbb.right) / 2) };
        LONGINT hit = WINDCALL(w, wHit, ((LONGINT)cp.v << 16) | (uint16_t)cp.h);
        EXPECT_EQ(wInContent, hit) << "procID=" << pid;

        DisposeWindow(w);
    }
}

/* -------------------------------------------------------------------------
 * M3: Full CDEF 2..31 Control Zoo
 * ------------------------------------------------------------------------- */
TEST_F(PlatinumTest, ControlZooCreateDrawAndHitTest)
{
    Rect wbounds;
    SetRect(&wbounds, 20, 40, 520, 440);
    WindowPtr w = NewCWindow(nullptr, &wbounds, PSTR("Control Zoo"), true,
                             documentProc, (WindowPtr)-1, true, 0);
    ASSERT_NE(nullptr, w);
    SetPort(w);

    /* Verify every CDEF ID from 2 through 31 creates cleanly and draws. */
    struct Case { int proc_id; int val; int minv; int maxv; const char *title; };
    const Case cases[] = {
        { 32,  0, 0, 1,   "Small" },    /* CDEF 2 Bevel Small */
        { 33,  1, 0, 1,   "Normal" },   /* CDEF 2 Bevel Normal Toggled */
        { 34,  0, 0, 1,   "Large" },    /* CDEF 2 Bevel Large */
        { 50, 50, 0, 100, "" },         /* CDEF 3 Slider + ticks */
        { 64,  0, 0, 1,   "" },         /* CDEF 4 Disclosure closed */
        { 64,  1, 0, 1,   "" },         /* CDEF 4 Disclosure open */
        { 80, 65, 0, 100, "" },         /* CDEF 5 Progress determinate */
        { 80,  2, 0, 0,   "" },         /* CDEF 5 Progress indeterminate */
        { 96,  0, 0, 10,  "" },         /* CDEF 6 Little arrows */
        { 112, 3, 0, 7,   "" },         /* CDEF 7 Chasing arrows */
        { 128, 2, 1, 3,   "General|View|Advanced" }, /* CDEF 8 Large tabs */
        { 129, 1, 1, 2,   "One|Two" },  /* CDEF 8 Small tabs */
        { 144, 0, 0, 0,   "" },         /* CDEF 9 Separator */
        { 160, 0, 0, 0,   "Options" },  /* CDEF 10 Primary group box */
        { 164, 0, 0, 0,   "Sub" },      /* CDEF 10 Secondary group box */
        { 176, 0, 0, 0,   "" },         /* CDEF 11 Image well */
        { 195, 0, 0, 0,   "" },         /* CDEF 12 Popup arrow south */
        { 224, 0, 0, 0,   "" },         /* CDEF 14 Placard */
        { 240, 0, 0, 0,   "" },         /* CDEF 15 Clock time */
        { 242, 1, 0, 0,   "" },         /* CDEF 15 Clock date display-only */
        { 256, 0, 0, 0,   "" },         /* CDEF 16 User pane */
        { 272, 1, 0, 0,   "Hello" },    /* CDEF 17 Edit text focused */
        { 274, 0, 0, 0,   "secret" },   /* CDEF 17 Password edit text */
        { 288, 0, 0, 0,   "Label" },    /* CDEF 18 Static text */
        { 304, 0, 0, 0,   "" },         /* CDEF 19 Picture */
        { 320, 0, 0, 0,   "" },         /* CDEF 20 Icon */
        { 336, 0, 0, 0,   "" },         /* CDEF 21 Window header */
        { 337, 0, 0, 0,   "" },         /* CDEF 21 List view header */
        { 352, 0, 0, 0,   "" },         /* CDEF 22 List box */
        { 368, 0, 0, 1,   "OK" },       /* CDEF 23 Push button */
        { 369, 1, 0, 2,   "Check" },    /* CDEF 23 Checkbox */
        { 370, 1, 0, 1,   "Radio" },    /* CDEF 23 Radio */
        { 384, 30, 0, 100,"" },         /* CDEF 24 Scrollbar */
        { 400, 0, 0, 0,   "Menu" },     /* CDEF 25 Popup button */
        { 416, 1, 1, 3,   "" },         /* CDEF 26 Radio group */
        { 432, 0, 0, 0,   "" },         /* CDEF 27 stub */
        { 496, 0, 0, 0,   "" },         /* CDEF 31 stub */
    };

    for(const auto &tc : cases)
    {
        Rect cr;
        SetRect(&cr, 10, 10, 150, 50);
        ControlHandle ch = NewControl(w, &cr, PSTR(tc.title), true, tc.val,
                                      tc.minv, tc.maxv, tc.proc_id, 0);
        ASSERT_NE(nullptr, ch) << "NewControl failed for procID=" << tc.proc_id;
        Draw1Control(ch);
        DisposeControl(ch);
    }

    /* Interactive hit-test checks: Slider, Disclosure, Little Arrows, Tabs */
    Rect sr;
    SetRect(&sr, 10, 10, 170, 34);
    ControlHandle slider = NewControl(w, &sr, PSTR(""), true, 50, 0, 100, 48, 0);
    ASSERT_NE(nullptr, slider);
    /* Thumb center is at x=90, y=22 */
    EXPECT_EQ(129, TestControl(slider, { 22, 90 }));
    EXPECT_EQ(22, TestControl(slider, { 22, 20 }));
    EXPECT_EQ(23, TestControl(slider, { 22, 160 }));
    DisposeControl(slider);

    Rect lar;
    SetRect(&lar, 10, 10, 23, 33);
    ControlHandle la = NewControl(w, &lar, PSTR(""), true, 0, 0, 10, 96, 0);
    ASSERT_NE(nullptr, la);
    EXPECT_EQ(20, TestControl(la, { 15, 16 })); /* up half */
    EXPECT_EQ(21, TestControl(la, { 28, 16 })); /* down half */
    DisposeControl(la);

    Rect tr;
    SetRect(&tr, 10, 10, 250, 100);
    ControlHandle tabs = NewControl(w, &tr, PSTR("One|Two|Three"), true, 1, 1, 3,
                                    128, 0);
    ASSERT_NE(nullptr, tabs);
    EXPECT_EQ(1, TestControl(tabs, { 20, 40 }));
    EXPECT_EQ(2, TestControl(tabs, { 20, 125 }));
    EXPECT_EQ(3, TestControl(tabs, { 20, 210 }));
    DisposeControl(tabs);

    DisposeWindow(w);
}

/* -------------------------------------------------------------------------
 * M4: Color Schemes, Highlight Colors & Visual Diff Gallery Dump
 * ------------------------------------------------------------------------- */
TEST_F(PlatinumTest, SchemesAndHighlightsAndVisualDump)
{
    EXPECT_EQ(21, platinum_color_scheme_count());
    EXPECT_EQ(18, platinum_highlight_color_count());
    EXPECT_FALSE(platinum_set_color_scheme("NonExistent"));
    EXPECT_FALSE(platinum_set_highlight_color("NonExistent"));
    EXPECT_TRUE(platinum_set_color_scheme("Sapphire"));
    EXPECT_STREQ("Sapphire", platinum_get_color_scheme());
    EXPECT_TRUE(platinum_set_highlight_color("Emerald"));
    EXPECT_STREQ("Emerald", platinum_get_highlight_color());

    /* Restore Silver + Lavender for deterministic visual gallery */
    platinum_set_color_scheme("Silver");
    platinum_set_highlight_color("Lavender");

    const char *dump_dir = std::getenv("PLATINUM_DUMP_DIR");

    /* Render full Platinum Control Zoo & DrawTheme contact sheet into 640x480 */
    RgbaWorld sheet(640, 480, 0xDD, 0xDD, 0xDD);
    Rect r;

    /* Row 0: Menu bar at top */
    SetRect(&r, 0, 0, 640, 20);
    DrawThemeMenuBarBackground(&r, kThemeMenuBarNormal, 0);

    /* Create a temporary hidden window owning controls, then draw them onto sheet */
    Rect wb;
    SetRect(&wb, 0, 0, 640, 480);
    WindowPtr host = NewCWindow(nullptr, &wb, PSTR("Host"), false,
                                documentProc, (WindowPtr)-1, true, 0);
    ASSERT_NE(nullptr, host);

    auto draw_ctl = [&](int proc_id, int l, int t, int ri, int b, int val,
                        int minv, int maxv, const char *title,
                        int hilite = 0) {
        Rect cr;
        SetRect(&cr, l, t, ri, b);
        ControlHandle ch = NewControl(host, &cr, PSTR(title), true, val, minv,
                                      maxv, proc_id, 0);
        ASSERT_NE(nullptr, ch);
        CTL_HILITE(ch) = (uint8_t)hilite;
        SetGWorld(sheet.gw, nullptr);
        C_cdef_platinum_zoo(proc_id >> 4, proc_id & 0xF, ch, drawCntl, 0);
        DisposeControl(ch);
    };

    /* Buttons (CDEF 23) + Bevel Buttons (CDEF 2) */
    draw_ctl(368, 16, 32, 100, 52, 0, 0, 1, "Push");
    draw_ctl(368, 110, 32, 194, 52, 0, 0, 1, "Pressed", 10);
    draw_ctl(368, 204, 32, 288, 52, 0, 0, 1, "Disabled", 255);
    draw_ctl(369, 300, 34, 400, 50, 1, 0, 2, "Checked");
    draw_ctl(370, 410, 34, 500, 50, 1, 0, 1, "Radio");
    draw_ctl(32, 510, 30, 566, 54, 0, 0, 1, "Sm");
    draw_ctl(33, 574, 30, 630, 54, 1, 0, 1, "On");

    /* Sliders (CDEF 3) + Progress Bars (CDEF 5) + Disclosure (4) + Little/Chasing Arrows (6/7) */
    draw_ctl(50, 16, 68, 196, 94, 60, 0, 100, "");
    draw_ctl(80, 210, 74, 380, 88, 65, 0, 100, "");
    draw_ctl(80, 394, 74, 520, 88, 1, 0, 0, "");
    draw_ctl(64, 536, 72, 554, 90, 0, 0, 1, "");
    draw_ctl(64, 558, 72, 576, 90, 1, 0, 1, "");
    draw_ctl(96, 586, 68, 599, 91, 0, 0, 10, "");
    draw_ctl(112, 608, 72, 626, 90, 2, 0, 7, "");

    /* Tabs (CDEF 8) + Group Boxes (CDEF 10) + Separator (9) */
    draw_ctl(128, 16, 110, 290, 210, 1, 1, 3, "Appearance|Fonts|Sound");
    draw_ctl(160, 306, 114, 460, 210, 0, 0, 0, "Primary Group");
    draw_ctl(164, 474, 114, 624, 210, 0, 0, 0, "Secondary");
    draw_ctl(144, 16, 220, 624, 224, 0, 0, 0, "");

    /* Edit Text (17), Static Text (18), List Box (22), Image Well (11),
     * Placard (14), Window Header (21), Popup (25), Popup Arrow (12), Clock (15) */
    draw_ctl(272, 20, 236, 170, 258, 1, 0, 0, "Editable text");
    draw_ctl(274, 20, 270, 170, 292, 0, 0, 0, "password");
    draw_ctl(288, 20, 302, 170, 320, 0, 0, 0, "Static label");
    draw_ctl(240, 20, 328, 140, 350, 0, 0, 0, "12:34 PM");
    draw_ctl(352, 190, 236, 330, 350, 0, 0, 0, "");
    draw_ctl(176, 346, 236, 406, 296, 0, 0, 0, "");
    draw_ctl(224, 346, 308, 466, 330, 0, 0, 0, "");
    draw_ctl(336, 420, 236, 620, 260, 0, 0, 0, "");
    draw_ctl(400, 420, 272, 560, 294, 0, 0, 0, "Popup Menu");
    draw_ctl(195, 574, 278, 590, 290, 0, 0, 0, "");
    draw_ctl(384, 604, 270, 620, 450, 40, 0, 100, "");

    /* Pulldown Menu sample via DrawThemeMenu* */
    SetRect(&r, 20, 366, 170, 462);
    DrawThemeMenuBackground(&r, kThemeMenuTypePullDown);
    Rect mi;
    SetRect(&mi, 21, 368, 169, 384);
    DrawThemeMenuItem(&r, &mi, 366, 462, kThemeMenuActive, kThemeMenuItemPlain, nullptr, 0);
    SetRect(&mi, 21, 384, 169, 400);
    DrawThemeMenuItem(&r, &mi, 366, 462, kThemeMenuSelected, kThemeMenuItemHierarchical, nullptr, 0);
    SetRect(&mi, 21, 400, 169, 412);
    DrawThemeMenuSeparator(&mi);

    /* Verify non-trivial rendering across the whole sheet */
    Rect full;
    SetRect(&full, 0, 0, 640, 480);
    EXPECT_GT(sheet.countNonColor(full, 0xDDDDDDu), 20000);

    if(dump_dir && dump_dir[0])
    {
        std::string dir(dump_dir);
        sheet.writePpm(dir + "/contact_sheet.ppm");

        /* Also dump individual DrawTheme / CDEF elements for pixel diffing */
        auto dump_one = [&](const char *name, int w, int h, auto fn) {
            RgbaWorld cell(w, h, 0xDD, 0xDD, 0xDD);
            fn(cell);
            cell.writePpm(dir + "/" + name + ".ppm");
        };

        dump_one("draw_window_header", 200, 24, [](RgbaWorld &) {
            Rect rr; SetRect(&rr, 0, 0, 200, 24);
            DrawThemeWindowHeader(&rr, kThemeStateActive);
        });
        dump_one("draw_placard", 120, 22, [](RgbaWorld &) {
            Rect rr; SetRect(&rr, 0, 0, 120, 22);
            DrawThemePlacard(&rr, kThemeStateActive);
        });
        dump_one("draw_primary_group", 160, 80, [](RgbaWorld &) {
            Rect rr; SetRect(&rr, 4, 4, 156, 76);
            DrawThemePrimaryGroup(&rr, kThemeStateActive);
        });
        dump_one("draw_separator", 160, 10, [](RgbaWorld &) {
            Rect rr; SetRect(&rr, 0, 0, 160, 10);
            DrawThemeSeparator(&rr, kThemeStateActive);
        });
        dump_one("draw_menubar", 320, 20, [](RgbaWorld &) {
            Rect rr; SetRect(&rr, 0, 0, 320, 20);
            DrawThemeMenuBarBackground(&rr, kThemeMenuBarNormal, 0);
        });
        dump_one("cdef2_bevel_normal", 90, 28, [&](RgbaWorld &cell) {
            Rect cr; SetRect(&cr, 4, 4, 86, 24);
            ControlHandle ch = NewControl(host, &cr, PSTR(""), true, 0, 0, 1, 33, 0);
            SetGWorld(cell.gw, nullptr);
            C_cdef_platinum_zoo(2, 1, ch, drawCntl, 0);
            DisposeControl(ch);
        });
        dump_one("cdef5_progress_50", 160, 14, [&](RgbaWorld &cell) {
            Rect cr; SetRect(&cr, 0, 0, 160, 14);
            ControlHandle ch = NewControl(host, &cr, PSTR(""), true, 50, 0, 100, 80, 0);
            SetGWorld(cell.gw, nullptr);
            C_cdef_platinum_zoo(5, 0, ch, drawCntl, 0);
            DisposeControl(ch);
        });
        dump_one("cdef6_little_arrows", 13, 23, [&](RgbaWorld &cell) {
            Rect cr; SetRect(&cr, 0, 0, 13, 23);
            ControlHandle ch = NewControl(host, &cr, PSTR(""), true, 0, 0, 10, 96, 0);
            SetGWorld(cell.gw, nullptr);
            C_cdef_platinum_zoo(6, 0, ch, drawCntl, 0);
            DisposeControl(ch);
        });
        dump_one("cdef14_placard", 120, 22, [&](RgbaWorld &cell) {
            Rect cr; SetRect(&cr, 0, 0, 120, 22);
            ControlHandle ch = NewControl(host, &cr, PSTR(""), true, 0, 0, 0, 224, 0);
            SetGWorld(cell.gw, nullptr);
            C_cdef_platinum_zoo(14, 0, ch, drawCntl, 0);
            DisposeControl(ch);
        });
        dump_one("cdef21_header", 200, 24, [&](RgbaWorld &cell) {
            Rect cr; SetRect(&cr, 0, 0, 200, 24);
            ControlHandle ch = NewControl(host, &cr, PSTR(""), true, 0, 0, 0, 336, 0);
            SetGWorld(cell.gw, nullptr);
            C_cdef_platinum_zoo(21, 0, ch, drawCntl, 0);
            DisposeControl(ch);
        });

        /* WDEF 63..67 visual gallery on classic Platinum desktop backdrop */
        RgbaWorld wsheet(640, 480, 0x99, 0x99, 0xCC);
        auto draw_win = [&](int proc_id, int l, int t, int ri, int b,
                            const char *title, bool active, bool goAway,
                            const char *scheme = "Silver") {
            platinum_set_color_scheme(scheme);
            Rect wb2;
            SetRect(&wb2, l, t, ri, b);
            WindowPtr w = NewCWindow(nullptr, &wb2, PSTR(title), true, proc_id,
                                     (WindowPtr)-1, goAway, 0);
            ASSERT_NE(nullptr, w);
            WindowPeek wp = (WindowPeek)w;
            WINDOW_HILITED(wp) = active;
            SetGWorld(wsheet.gw, nullptr);
            Rect cbb = (*WINDOW_CONT_REGION(wp))->rgnBBox;
            platinum_paint_rect(&cbb, 0xFF, 0xFF, 0xFF);
            WINDCALL(w, wDraw, 0);
            DisposeWindow(w);
        };
        /* Top row: WDEF 64 active (Silver), WDEF 64 inactive, WDEF 64 Sapphire */
        draw_win(1025, 16, 36, 204, 150, "Document (Silver)", true, true, "Silver");
        draw_win(1025, 224, 36, 412, 150, "Inactive Window", false, true, "Silver");
        draw_win(1025, 432, 36, 620, 150, "Sapphire Scheme", true, true, "Sapphire");
        /* Middle row: WDEF 65 Modal Bevel, WDEF 65 Modeless, WDEF 66 MovableModal */
        draw_win(dBoxProc, 20, 180, 200, 290, "", true, false, "Silver");
        draw_win(movableDBoxProc, 226, 198, 414, 294, "Modeless Dialog", true, true, "Silver");
        draw_win(1056, 436, 192, 620, 294, "Movable Modal", true, false, "Silver");
        /* Bottom row: WDEF 63 Utility, WDEF 67 Floating active, WDEF 67 Floating inactive */
        draw_win(1008, 20, 336, 200, 444, "Utility (WDEF 63)", true, true, "Silver");
        draw_win(1072, 226, 336, 414, 444, "Floating (WDEF 67)", true, true, "Silver");
        draw_win(1072, 436, 336, 620, 444, "Floating Inactive", false, true, "Silver");
        platinum_set_color_scheme("Silver");
        wsheet.writePpm(dir + "/windows_sheet.ppm");
    }

    DisposeWindow(host);
}

/* -------------------------------------------------------------------------
 * M4: 1-bit monochrome degradation path
 * ------------------------------------------------------------------------- */
TEST_F(PlatinumTest, MonochromeOneBitDegradation)
{
    CGrafPtr save_port = nullptr;
    GDHandle save_gd = nullptr;
    GetGWorld(PTR(save_port), PTR(save_gd));

    GWorldPtr gw1 = nullptr;
    Rect r;
    SetRect(&r, 0, 0, 200, 100);
    OSErr err = NewGWorld(PTR(gw1), 1, &r, nullptr, nullptr, 0);
    ASSERT_EQ(noErr, err);
    ASSERT_NE(nullptr, gw1);
    LockPixels(gw1->portPixMap);
    SetGWorld(gw1, nullptr);

    EXPECT_FALSE(platinum_is_color_port());
    EXPECT_EQ(noErr, SetThemeBackground(1, 1, false));
    EXPECT_EQ(noErr, SetThemePen(1, 1, false));
    Rect hr;
    SetRect(&hr, 4, 4, 196, 28);
    EXPECT_EQ(noErr, DrawThemeWindowHeader(&hr, kThemeStateActive));
    SetRect(&hr, 4, 34, 196, 56);
    EXPECT_EQ(noErr, DrawThemePlacard(&hr, kThemeStateActive));
    SetRect(&hr, 4, 62, 196, 92);
    EXPECT_EQ(noErr, DrawThemePrimaryGroup(&hr, kThemeStateActive));

    /* Verify non-empty monochrome rasterization */
    PixMapHandle pm = gw1->portPixMap;
    int rowBytes = (*pm)->rowBytes & 0x3FFF;
    const uint8_t *base = (const uint8_t *)(*pm)->baseAddr.get();
    int set_bytes = 0;
    for(int y = 0; y < 100; ++y)
        for(int x = 0; x < rowBytes; ++x)
            if(base[y * rowBytes + x] != 0)
                ++set_bytes;
    EXPECT_GT(set_bytes, 50);

    SetGWorld(save_port, save_gd);
    UnlockPixels(gw1->portPixMap);
    DisposeGWorld(gw1);
}
