#include "gtest/gtest.h"
#include "compat.h"

#include <CQuickDraw.h>
#include <WindowMgr.h>
#include <wind/yorebridge.h>

// As windowgrow.cpp: with YORE_ROOTLESS_WINDOWS=1.
// Programs hide a window far off the screen and go on drawing in it.
struct RootlessFar : public testing::Test
{
    WindowPtr window = nullptr;

    void SetUp() override
    {
        if(!yoreRootlessEnabled())
            GTEST_SKIP();
        Rect content = { 50, 50, 450, 690 };
        window = NewCWindow(nullptr, &content, PSTR("Far"), true, plainDBox,
                            (WindowPtr)-1, false, 0);
        SetPort(window);
    }

    void TearDown() override
    {
        if(window)
            DisposeWindow(window);
    }

    void draw()
    {
        PaintRect(&window->portRect);
        Rect part = { 0, 0, 100, 100 }, to = { 20, 20, 120, 120 };
        CopyBits(&window->portBits, &window->portBits, &part, &to, srcCopy, nullptr);
    }
};

TEST_F(RootlessFar, DrawsWhereverItIs)
{
    for(int at : { -32000, -16384, 0, 16384, 32000 })
    {
        MoveWindow(window, at, 60, false);
        draw();
        MoveWindow(window, 60, at, false);
        draw();
        MoveWindow(window, at, at, false);
        draw();
    }
}

TEST_F(RootlessFar, IsDrawnAnewWhenItIsBack)
{
    BeginUpdate(window);
    EndUpdate(window);
    MoveWindow(window, 60, 32000, false);
    draw();
    EXPECT_TRUE(EmptyRgn(((WindowPeek)window)->updateRgn));
    MoveWindow(window, 60, 60, false);
    draw();
    EXPECT_FALSE(EmptyRgn(((WindowPeek)window)->updateRgn));
}

TEST_F(RootlessFar, MayBeMadeThere)
{
    Rect content = { 30000, 50, 30400, 690 };
    WindowPtr far = NewCWindow(nullptr, &content, PSTR("Farther"), true, plainDBox,
                               (WindowPtr)-1, false, 0);
    SetPort(far);
    PaintRect(&far->portRect);
    SizeWindow(far, 5000, 300, true);
    PaintRect(&far->portRect);
    MoveWindow(far, 60, 60, false);
    PaintRect(&far->portRect);
    DisposeWindow(far);
    SetPort(window);
}
