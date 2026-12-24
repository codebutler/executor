#pragma once

/* What a front end that shows every window as one of the host's sees of them,
 * and what it tells the program. The windows are kept by yorebridge.cpp; all of
 * this may be called from any thread. */

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Executor::hostwindows
{

struct Bounds
{
    int left = 0, top = 0, right = 0, bottom = 0;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
    bool empty() const { return left >= right || top >= bottom; }
    void add(const Bounds& other);
    bool operator==(const Bounds& o) const
    {
        return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
    }
    bool operator!=(const Bounds& o) const { return !(*this == o); }
};

struct HostWindow
{
    uint32_t id = 0;
    /* Of the shell's: part of the menu bar more than a window. */
    bool strip = false;
    /* Nothing else can be used while it is there. */
    bool modal = false;
    bool closable = false;
    /* With its frame, on the program's screen. */
    Bounds frame;
    /* What was drawn since the last look, in the window's own coordinates. */
    Bounds drawn;
    /* The last `moved` that `frame` has in it. */
    uint32_t moves = 0;
    std::string title; /* in the program's own encoding */
};

struct Cursor
{
    uint32_t changes = 0;
    bool visible = true;
    int hotX = 0, hotY = 0;
    uint32_t pixels[16 * 16] = {}; /* ARGB */
};

struct Snapshot
{
    int menuBarHeight = 0;
    std::vector<HostWindow> windows; /* the visible ones, from the front */
    std::vector<Bounds> menus; /* the open ones, on the screen */
    uint32_t grown = 0; /* the window being resized, and what it would be */
    Bounds growing;
};

/* From now on every window has pixels of its own; to be called before there is
 * one. `changed` is called, from the program's thread, when there is something
 * new to see. */
void enable(std::function<void()> changed);

/* 0: there is no menu bar, or not yet. */
int menuBarHeight();
Snapshot look();

/* Copies `part` of a window as opaque ARGB. False: it has another size by now,
 * or is gone. */
bool copy(uint32_t id, int width, int height, const Bounds& part, uint32_t *to);

Cursor cursor();

/* The user brought a window to the front. */
void raised(uint32_t id);
/* The user put a window's frame at a place; the answer is this move's number. */
uint32_t moved(uint32_t id, int left, int top);

/* On the program's thread: does what the two above asked for. */
void settle();

}
