#include "wayland_windows.h"
#include "clipboard.h"
#include "keys.h"
#include "surface.h"

#include <base/common.h>
#include <MemoryMgr.h>
#include <rsys/keyboard.h>
#include <wind/hostwindows.h>
#include <wind/yorebridge.h>

#include <wayland-client.h>
#include "xdg-activation-v1.h"
#include "xdg-decoration-unstable-v1.h"
#include "xdg-shell.h"
#include "xx-zones-v1.h"
#include <linux/input-event-codes.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

using namespace Executor;
using namespace std::chrono_literals;
namespace host = Executor::hostwindows;

using Clock = std::chrono::steady_clock;

namespace
{
/* How long a program may go on drawing before what there is is shown. */
constexpr auto drawingTime = 15ms;
/* How long none of the windows has the keyboard before another program has it:
 * going from one of them to another, there is a moment too. */
constexpr auto leavingTime = 80ms;
/* How long a window the user holds may stay where it is before the program goes
 * on. Where it is put after that, it hears all the same. */
constexpr auto dragRest = 700ms;
/* A row of a pixel map has at most 0x3FFF bytes, four of them for a pixel. */
constexpr int widestScreen = 4095, highestScreen = 8191;

struct Spot
{
    int x = 0, y = 0;
    bool operator==(const Spot& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Spot& o) const { return !(*this == o); }
};

/* One of the compositor's windows: one of the program's, or (id 0) the menu
 * bar. */
struct View
{
    uint32_t id = 0;
    bool strip = false;
    /* Where the program has it, and the part of it that is shown: what the
     * program puts under the menu bar is not. */
    Bounds frame, part;
    std::string title;

    std::unique_ptr<Surface> surface;
    xdg_surface *shell = nullptr;
    xdg_toplevel *toplevel = nullptr;
    zxdg_toplevel_decoration_v1 *decoration = nullptr;
    xx_zone_item_v1 *item = nullptr;

    bool configured = false;
    uint32_t unanswered = 0; /* the serial of a configure event */
    bool mapped = false;
    bool blank = false; /* what is drawn of it now is nothing */

    /* Where it is in the zone, where it was put last, and how many answers to
     * that are still to come. */
    Spot place, wanted;
    bool placed = false;
    int asked = 0;
    /* The user moved it, and this is the number of the program's last word. */
    bool byUser = false;
    uint32_t moves = 0;

    int width() const { return part.width(); }
    int height() const { return part.height(); }
    /* What of the screen its first pixel is. */
    Spot origin() const { return { frame.left + part.left, frame.top + part.top }; }

    ~View()
    {
        if(item)
            xx_zone_item_v1_destroy(item);
        if(decoration)
            zxdg_toplevel_decoration_v1_destroy(decoration);
        if(toplevel)
            xdg_toplevel_destroy(toplevel);
        if(shell)
            xdg_surface_destroy(shell);
    }
};

struct OpenMenu
{
    Bounds on; /* the screen */
    std::unique_ptr<Surface> surface;
    xdg_surface *shell = nullptr;
    xdg_popup *popup = nullptr;
    bool configured = false;
    uint32_t unanswered = 0;

    ~OpenMenu()
    {
        if(popup)
            xdg_popup_destroy(popup);
        if(shell)
            xdg_surface_destroy(shell);
    }
};

std::string option(int& argc, char *argv[], const char *name)
{
    std::string value;
    const size_t length = strlen(name);
    int kept = 1;
    for(int i = 1; i < argc; i++)
        if(!strncmp(argv[i], name, length) && (argv[i][length] == '=' || !argv[i][length]))
            value = argv[i][length] ? argv[i] + length + 1 : "yes";
        else
            argv[kept++] = argv[i];
    argc = kept;
    argv[argc] = nullptr;
    return value;
}
}

struct WaylandWindowsDriver::Desk
{
    WaylandWindowsDriver& driver;
    IEventListener& program;

    std::string name, appId;
    bool oneWindow = false;

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_subcompositor *subcompositor = nullptr;
    wl_shm *shm = nullptr;
    wl_seat *seat = nullptr;
    wl_output *output = nullptr;
    xdg_wm_base *shell = nullptr;
    xdg_activation_v1 *activation = nullptr;
    zxdg_decoration_manager_v1 *decorations = nullptr;
    wl_data_device_manager *dataDevices = nullptr;
    xx_zone_manager_v1 *zones = nullptr;
    xx_zone_v1 *zone = nullptr;
    wl_pointer *pointer = nullptr;
    wl_keyboard *keyboard = nullptr;
    std::unique_ptr<Clipboard> clipboard;

    /* What windows have room in; none: not known. */
    int roomWidth = 0, roomHeight = 0;

    int wake = -1;
    std::atomic<bool> ending = false;
    std::mutex tasksMutex;
    std::vector<std::function<void()>> tasks;

    /* Something is new since the last look, and the program is through with it. */
    std::atomic<bool> fresh = false, settled = false;
    Clock::time_point freshSince = {};

    std::unique_ptr<View> strip;
    std::vector<std::unique_ptr<View>> views;
    std::vector<std::unique_ptr<OpenMenu>> menus;
    uint32_t front = 0;

    /* The screen, as opaque ARGB: the menu bar and the open menus are in it. */
    std::vector<uint32_t> screen;
    int screenWidth = 0, screenHeight = 0;

    std::unique_ptr<Surface> outline;
    wl_subsurface *outlined = nullptr;
    uint32_t outlineOf = 0;

    std::unique_ptr<Surface> pointerSurface;
    host::Cursor cursor;
    uint32_t cursorShown = ~0u;
    int cursorScale = 0;
    uint32_t enterSerial = 0;

    View *focus = nullptr;
    bool handedOn = false; /* asked for the front window since the user did something */
    bool active = false, everActive = false;
    std::optional<Clock::time_point> left;
    std::map<uint32_t, unsigned char> held; /* the Mac's key by the keyboard's */

    wl_surface *under = nullptr; /* the pointer */
    double pointerX = 0, pointerY = 0;
    Spot last; /* where the program was told that it is */
    uint32_t pressSerial = 0, serial = 0;
    uint32_t pressed = 0; /* the window it was pressed in */
    std::atomic<bool> draggable = false, dragged = false;
    bool buttonDown = false;
    Clock::time_point dragMoved = {};

    Desk(WaylandWindowsDriver& driver, IEventListener& program)
        : driver(driver), program(program)
    {
    }

    ~Desk()
    {
        closeOutline();
        menus.clear();
        views.clear();
        strip.reset();
        pointerSurface.reset();
        clipboard.reset();
        if(display)
        {
            wl_display_flush(display);
            wl_display_disconnect(display);
        }
        if(wake >= 0)
            close(wake);
    }

    static Desk& of(void *data) { return *static_cast<Desk *>(data); }

    /* ── connecting ─────────────────────────────────────────────────────── */

    template<class T>
    void bind(T *& to, const wl_interface& interface, uint32_t number, uint32_t version, uint32_t most)
    {
        if(!to)
            to = static_cast<T *>(
                wl_registry_bind(registry, number, &interface, std::min(version, most)));
    }

    void announced(uint32_t number, const std::string& what, uint32_t version)
    {
        if(what == wl_compositor_interface.name)
            bind(compositor, wl_compositor_interface, number, version, 6);
        else if(what == wl_subcompositor_interface.name)
            bind(subcompositor, wl_subcompositor_interface, number, version, 1);
        else if(what == wl_shm_interface.name)
            bind(shm, wl_shm_interface, number, version, 1);
        else if(what == wl_seat_interface.name)
            bind(seat, wl_seat_interface, number, version, 5);
        else if(what == wl_output_interface.name)
            bind(output, wl_output_interface, number, version, 2);
        else if(what == xdg_wm_base_interface.name)
            bind(shell, xdg_wm_base_interface, number, version, 2);
        else if(what == xdg_activation_v1_interface.name)
            bind(activation, xdg_activation_v1_interface, number, version, 1);
        else if(what == zxdg_decoration_manager_v1_interface.name)
            bind(decorations, zxdg_decoration_manager_v1_interface, number, version, 1);
        else if(what == wl_data_device_manager_interface.name)
            bind(dataDevices, wl_data_device_manager_interface, number, version, 3);
        else if(what == xx_zone_manager_v1_interface.name)
            bind(zones, xx_zone_manager_v1_interface, number, version, 1);
    }

    bool connect()
    {
        static const wl_registry_listener registryListener = {
            [](void *data, wl_registry *, uint32_t number, const char *what, uint32_t version) {
                of(data).announced(number, what, version);
            },
            [](void *, wl_registry *, uint32_t) {}
        };
        static const xdg_wm_base_listener shellListener = {
            [](void *, xdg_wm_base *shell, uint32_t serial) { xdg_wm_base_pong(shell, serial); }
        };
        static const wl_output_listener outputListener = {
            [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *,
               const char *, int32_t) {},
            [](void *data, wl_output *, uint32_t flags, int32_t width, int32_t height, int32_t) {
                if((flags & WL_OUTPUT_MODE_CURRENT) && !of(data).zone)
                    of(data).roomIs(width, height);
            },
            [](void *, wl_output *) {},
            [](void *data, wl_output *, int32_t scale) {
                Desk& desk = of(data);
                if(!desk.zone && scale > 1)
                    desk.roomIs(desk.roomWidth / scale, desk.roomHeight / scale);
            }
        };
        static const xx_zone_v1_listener zoneListener = {
            [](void *data, xx_zone_v1 *zone, int32_t width, int32_t height) {
                Desk& desk = of(data);
                if(width < 0 || height < 0)
                {
                    xx_zone_v1_destroy(zone);
                    desk.zone = nullptr;
                }
                else if(width && height)
                    desk.roomIs(width, height);
            },
            [](void *, xx_zone_v1 *, const char *) {},
            [](void *, xx_zone_v1 *) {},
            [](void *, xx_zone_v1 *, xx_zone_item_v1 *) {},
            [](void *, xx_zone_v1 *, xx_zone_item_v1 *) {},
            [](void *, xx_zone_v1 *, xx_zone_item_v1 *) {}
        };

        wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        display = wl_display_connect(nullptr);
        if(!display)
        {
            fprintf(stderr, "There is no Wayland compositor: %s\n", strerror(errno));
            return false;
        }
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &registryListener, this);
        wl_display_roundtrip(display);
        if(!compositor || !shm || !seat || !shell)
        {
            fprintf(stderr, "The Wayland compositor has no windows to give\n");
            return false;
        }
        xdg_wm_base_add_listener(shell, &shellListener, nullptr);
        if(output)
            wl_output_add_listener(output, &outputListener, this);
        if(zones && !oneWindow)
        {
            zone = xx_zone_manager_v1_get_zone(zones, nullptr);
            xx_zone_v1_add_listener(zone, &zoneListener, this);
        }
        listenToSeat();
        if(dataDevices)
            clipboard = std::make_unique<Clipboard>(display, dataDevices, seat,
                                                    [this](auto task) { post(std::move(task)); });
        pointerSurface = std::make_unique<Surface>(compositor, shm);
        wl_display_roundtrip(display);
        return true;
    }

    /* The windows have this much room: that is what the screen is. */
    void roomIs(int width, int height)
    {
        width = std::min(width, widestScreen);
        height = std::min(height, highestScreen);
        if(width == roomWidth && height == roomHeight)
            return;
        bool later = roomWidth != 0 && screenWidth != 0;
        roomWidth = width;
        roomHeight = height;
        if(later && !oneWindow)
        {
            yoreRootlessRequestScreenSize(width, height);
            program.wake();
        }
    }

    /* ── between the threads ────────────────────────────────────────────── */

    void rouse()
    {
        uint64_t one = 1;
        [[maybe_unused]] auto n = write(wake, &one, sizeof(one));
    }

    void post(std::function<void()> task)
    {
        {
            std::lock_guard lk(tasksMutex);
            tasks.push_back(std::move(task));
        }
        rouse();
    }

    void changed()
    {
        settled = false;
        if(!fresh.exchange(true))
            rouse();
    }

    void run()
    {
        while(!ending)
        {
            while(wl_display_prepare_read(display) != 0)
                wl_display_dispatch_pending(display);
            int patience = work();
            wl_display_flush(display);
            /* What `work` asked may have answers in the queue already. */
            pollfd fds[] = { { wl_display_get_fd(display), POLLIN, 0 }, { wake, POLLIN, 0 } };
            int ready = poll(fds, 2, patience);
            if(ready > 0 && (fds[0].revents & POLLIN))
                wl_display_read_events(display);
            else
                wl_display_cancel_read(display);
            wl_display_dispatch_pending(display);
            if(ready > 0 && (fds[1].revents & POLLIN))
            {
                uint64_t count;
                [[maybe_unused]] auto n = read(wake, &count, sizeof(count));
            }
            if((ready > 0 && (fds[0].revents & (POLLERR | POLLHUP))) || wl_display_get_error(display))
            {
                /* The desktop is gone, and the windows with it. */
                fprintf(stderr, "The connection to the desktop ended\n");
                _exit(1);
            }
        }
    }

    /* Does what there is to do; for how many milliseconds nothing else comes by
     * itself, or -1. */
    int work()
    {
        std::vector<std::function<void()>> now;
        {
            std::lock_guard lk(tasksMutex);
            now.swap(tasks);
        }
        for(const auto& task : now)
            task();

        /* The compositor may tell of it after it gave the keyboard. */
        if(active && clipboard && clipboard->changed())
            program.resumeEvent(true);

        const auto time = Clock::now();
        int patience = -1;
        auto until = [&](Clock::time_point then) {
            int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(then - time).count() + 1;
            ms = std::max(ms, 0);
            patience = patience < 0 ? ms : std::min(patience, ms);
        };

        if(fresh)
        {
            if(freshSince == Clock::time_point())
                freshSince = time;
            if(settled || time >= freshSince + drawingTime)
            {
                fresh = false;
                settled = false;
                freshSince = {};
                look();
            }
            else
                until(freshSince + drawingTime);
        }
        if(left)
        {
            if(time >= *left + leavingTime)
                leave();
            else
                until(*left + leavingTime);
        }
        if(dragged)
        {
            if(time >= dragMoved + dragRest)
                endDrag();
            else
                until(dragMoved + dragRest);
        }
        drawAll();
        return patience;
    }

    /* ── windows ────────────────────────────────────────────────────────── */

    View *viewOf(uint32_t id) const
    {
        for(const auto& view : views)
            if(view->id == id)
                return view.get();
        return nullptr;
    }

    View *viewOn(wl_surface *surface) const
    {
        if(strip && strip->surface->surface == surface)
            return strip.get();
        for(const auto& view : views)
            if(view->surface->surface == surface)
                return view.get();
        return nullptr;
    }

    static void place(void *data, xx_zone_item_v1 *item, int32_t x, int32_t y)
    {
        Desk& desk = of(data);
        View *view = nullptr;
        for(const auto& each : desk.views)
            if(each->item == item)
                view = each.get();
        if(desk.strip && desk.strip->item == item)
            view = desk.strip.get();
        if(view)
            desk.placed(*view, { x, y });
    }

    static void placeFailed(void *data, xx_zone_item_v1 *item)
    {
        for(const auto& view : of(data).views)
            if(view->item == item && view->asked)
                view->asked--;
    }

    std::unique_ptr<View> open(uint32_t id, const std::string& title, const Bounds& frame,
                               const Bounds& part, View *over)
    {
        static const xdg_surface_listener surfaceListener = {
            [](void *data, xdg_surface *, uint32_t serial) {
                auto view = static_cast<View *>(data);
                view->unanswered = serial;
                view->configured = true;
                view->surface->touch({ 0, 0, 1, 1 });
            }
        };
        static const xx_zone_item_v1_listener itemListener = {
            [](void *, xx_zone_item_v1 *, int32_t, int32_t, int32_t, int32_t) {},
            place,
            placeFailed,
            [](void *, xx_zone_item_v1 *) {}
        };

        auto view = std::make_unique<View>();
        view->id = id;
        view->title = title;
        view->frame = frame;
        view->part = part;
        view->surface = std::make_unique<Surface>(compositor, shm);
        view->shell = xdg_wm_base_get_xdg_surface(shell, view->surface->surface);
        xdg_surface_add_listener(view->shell, &surfaceListener, view.get());
        view->toplevel = xdg_surface_get_toplevel(view->shell);
        listenToWindow(*view);
        xdg_toplevel_set_title(view->toplevel, title.empty() ? name.c_str() : title.c_str());
        xdg_toplevel_set_app_id(view->toplevel, appId.c_str());
        if(over)
            xdg_toplevel_set_parent(view->toplevel, over->toplevel);
        /* The program's own windows have a title bar, and the menu bar has
         * none. A compositor may give a window that says nothing one of its
         * own, which would also push it from its place. */
        if(decorations)
        {
            view->decoration
                = zxdg_decoration_manager_v1_get_toplevel_decoration(decorations, view->toplevel);
            zxdg_toplevel_decoration_v1_set_mode(
                view->decoration, oneWindow ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
                                            : ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
        }
        sized(*view);
        if(zone)
        {
            view->item = xx_zone_manager_v1_get_zone_item(zones, view->toplevel);
            xx_zone_item_v1_add_listener(view->item, &itemListener, this);
            xx_zone_v1_add_item(zone, view->item);
            put(*view);
        }
        wl_surface_commit(view->surface->surface);
        return view;
    }

    void sized(View& view)
    {
        const int w = view.width(), h = view.height();
        xdg_toplevel_set_min_size(view.toplevel, w, h);
        xdg_toplevel_set_max_size(view.toplevel, w, h);
        xdg_surface_set_window_geometry(view.shell, 0, 0, w, h);
    }

    /* Asks for the place the program has it at; to be committed. */
    void put(View& view)
    {
        view.wanted = view.origin();
        view.byUser = false;
        if(!view.item)
            return;
        view.asked++;
        xx_zone_item_v1_set_position(view.item, view.wanted.x, view.wanted.y);
    }

    /* The compositor says where a window is. */
    void placed(View& view, Spot at)
    {
        view.placed = true;
        if(view.place == at && !view.asked)
            return;
        view.place = at;
        dragMoved = Clock::now();
        if(view.asked)
        {
            if(at == view.wanted)
            {
                view.asked = 0;
                return;
            }
            if(--view.asked)
                return;
        }
        if(!view.id)
            return;
        /* Not where the program had it: the user moved it, or it was put where
         * it can be seen. */
        view.byUser = true;
        view.moves = host::moved(view.id, at.x - view.part.left, at.y - view.part.top);
        program.wake();
    }

    /* What of a window is to be seen: not what the program has above the lower
     * edge of the menu bar, where its own screen would not show it either. */
    static Bounds partOf(const Bounds& frame, int menuBar)
    {
        int above = std::clamp(menuBar - frame.top, 0, std::max(0, frame.height() - 1));
        return { 0, above, frame.width(), frame.height() };
    }

    bool onScreen(const Bounds& frame, int menuBar) const
    {
        return frame.left < screenWidth && frame.right > 0 && frame.top < screenHeight
            && frame.bottom > menuBar;
    }

    /* Goes through what the program shows now. */
    void look()
    {
        updateScreen();
        if(!screenWidth)
            return;
        const int barHeight = oneWindow ? screenHeight : host::menuBarHeight();
        if(!strip && barHeight > 0)
        {
            Bounds all = { 0, 0, screenWidth, barHeight };
            strip = open(0, name, all, all, nullptr);
        }
        else if(strip && barHeight > 0
                && (strip->width() != screenWidth || strip->height() != barHeight))
        {
            strip->frame = strip->part = { 0, 0, screenWidth, barHeight };
            sized(*strip);
            strip->surface->touch(strip->part);
        }
        /* The others belong to it, and nobody can to what is not there. */
        if(!strip || !strip->mapped)
            return;
        if(oneWindow)
        {
            cursor = host::cursor();
            showCursor();
            return;
        }

        const host::Snapshot seen = host::look();
        std::vector<const host::HostWindow *> shown;
        for(const auto& w : seen.windows)
            if(onScreen(w.frame, seen.menuBarHeight) || (viewOf(w.id) && viewOf(w.id)->byUser))
                shown.push_back(&w);
        closeMenus(seen.menus); /* before the windows they are on */
        for(size_t i = 0; i < views.size();)
        {
            const uint32_t id = views[i]->id;
            if(std::any_of(shown.begin(), shown.end(), [=](auto w) { return w->id == id; }))
                i++;
            else
                closeView(i);
        }

        /* From the back, so that each new one is over those behind it. */
        for(size_t i = shown.size(); i--;)
        {
            const host::HostWindow& w = *shown[i];
            View *view = viewOf(w.id);
            if(!view)
            {
                View *over = strip.get();
                if(w.modal)
                    for(size_t behind = i + 1; behind < shown.size(); behind++)
                        if(View *it = viewOf(shown[behind]->id); it && !it->strip)
                        {
                            over = it;
                            break;
                        }
                views.push_back(open(w.id, fromMacRoman(w.title), w.frame,
                                     partOf(w.frame, seen.menuBarHeight), over));
                views.back()->strip = w.strip;
                views.back()->moves = w.moves;
                continue;
            }
            update(*view, w, seen.menuBarHeight);
        }

        openMenus(seen.menus);
        syncOutline(seen);
        syncFront(shown);
        cursor = host::cursor();
        showCursor();
    }

    void update(View& view, const host::HostWindow& w, int menuBar)
    {
        std::string title = fromMacRoman(w.title);
        if(title != view.title)
        {
            view.title = title;
            xdg_toplevel_set_title(view.toplevel, title.empty() ? name.c_str() : title.c_str());
        }
        const bool same = w.frame == view.frame;
        /* What the program says of the place is older than the user's last move. */
        const bool late = w.moves < view.moves;
        if(!same)
        {
            const Bounds before = view.part;
            const bool resized = w.frame.width() != view.frame.width()
                || w.frame.height() != view.frame.height();
            view.frame = w.frame;
            const Spot at = view.origin();
            if(!late && !(view.byUser && at == view.place))
            {
                view.part = partOf(view.frame, menuBar);
                put(view);
                view.surface->touch({ 0, 0, 1, 1 });
            }
            else if(resized)
                view.part = { 0, 0, view.frame.width(), view.frame.height() };
            if(before.width() != view.width() || before.height() != view.height())
                sized(view);
            if(resized || before != view.part)
                view.surface->touch(view.part);
        }
        view.surface->touch(w.drawn);
    }

    void closeView(size_t index)
    {
        View *view = views[index].get();
        if(outlineOf == view->id)
            closeOutline();
        if(focus == view)
        {
            focus = nullptr;
            left = Clock::now();
        }
        if(under == view->surface->surface)
            under = nullptr;
        if(pressed == view->id)
            draggable = false;
        views.erase(views.begin() + index);
    }

    /* The program brought another of its windows to the front. */
    void syncFront(const std::vector<const host::HostWindow *>& shown)
    {
        uint32_t now = 0;
        for(auto w : shown)
            if(!w->strip)
            {
                now = w->id;
                break;
            }
        /* A menu is over: the keyboard goes back from the menu bar to the window
         * in front, which is the one that looks in use then. */
        const bool ofBar = focus && focus == strip.get() && !buttonDown && menus.empty()
            && !handedOn;
        if(now == front && !ofBar)
            return;
        front = now;
        View *view = viewOf(now);
        if(!view || !view->mapped || focus == view || !active || !activation || !focus)
            return;
        handedOn = true;
        struct Request
        {
            Desk& desk;
            uint32_t id;
        };
        static const xdg_activation_token_v1_listener listener = {
            [](void *data, xdg_activation_token_v1 *token, const char *text) {
                std::unique_ptr<Request> request(static_cast<Request *>(data));
                if(View *view = request->desk.viewOf(request->id))
                    xdg_activation_v1_activate(request->desk.activation, text, view->surface->surface);
                xdg_activation_token_v1_destroy(token);
            }
        };
        auto token = xdg_activation_v1_get_activation_token(activation);
        xdg_activation_token_v1_add_listener(token, &listener, new Request{ *this, now });
        xdg_activation_token_v1_set_serial(token, serial, seat);
        xdg_activation_token_v1_set_surface(token, focus->surface->surface);
        xdg_activation_token_v1_set_app_id(token, appId.c_str());
        xdg_activation_token_v1_commit(token);
    }

    void listenToWindow(View& view)
    {
        static const xdg_toplevel_listener listener = {
            [](void *, xdg_toplevel *, int32_t, int32_t, wl_array *) {},
            [](void *data, xdg_toplevel *toplevel) {
                Desk& desk = of(data);
                if(desk.strip && desk.strip->toplevel == toplevel)
                    desk.program.requestQuit();
                for(const auto& view : desk.views)
                    if(view->toplevel == toplevel)
                        desk.closeAsked(*view);
            },
            [](void *, xdg_toplevel *, int32_t, int32_t) {},
            [](void *, xdg_toplevel *, wl_array *) {}
        };
        xdg_toplevel_add_listener(view.toplevel, &listener, this);
    }

    /* The program closes its windows itself: this is how it is asked to. */
    void closeAsked(View& view)
    {
        host::raised(view.id);
        program.keyboardEvent(true, MKV_CLOVER);
        program.keyboardEvent(true, MKV_w);
        program.keyboardEvent(false, MKV_w);
        program.keyboardEvent(false, MKV_CLOVER);
    }

    /* ── the menu bar and the menus ─────────────────────────────────────── */

    /* Brings `screen` up to date, and has what changed of it drawn. */
    void updateScreen()
    {
        Framebuffer from;
        DirtyRects::Rects rects;
        {
            std::lock_guard lk(driver.mutex_);
            from = driver.framebuffer_;
            rects = driver.dirtyRects_.getAndClear();
        }
        if(!from.data)
            return;
        if(from.width != screenWidth || from.height != screenHeight)
        {
            screenWidth = from.width;
            screenHeight = from.height;
            screen.assign((size_t)screenWidth * screenHeight, 0xFF000000u);
            rects.clear();
            rects.push_back({ 0, 0, screenHeight, screenWidth });
        }
        Bounds all;
        for(auto& r : rects)
        {
            r.left = std::clamp(r.left, 0, screenWidth);
            r.right = std::clamp(r.right, r.left, screenWidth);
            r.top = std::clamp(r.top, 0, screenHeight);
            r.bottom = std::clamp(r.bottom, r.top, screenHeight);
            all.add({ r.left, r.top, r.right, r.bottom });
        }
        if(all.empty())
            return;
        driver.updateBuffer(from, screen.data(), screenWidth, screenHeight, rects);
        if(strip && all.top < strip->part.bottom)
            strip->surface->touch(all);
        for(const auto& menu : menus)
            if(all.left < menu->on.right && all.right > menu->on.left && all.top < menu->on.bottom
               && all.bottom > menu->on.top)
                menu->surface->touch({ 0, 0, 1, 1 });
    }

    bool copyScreen(const Bounds& part, uint32_t *to) const
    {
        if(part.right > screenWidth || part.bottom > screenHeight)
            return false;
        for(int y = part.top; y < part.bottom; y++)
        {
            const uint32_t *from = &screen[(size_t)y * screenWidth + part.left];
            for(int x = 0; x < part.width(); x++)
                *to++ = from[x] | 0xFF000000u;
        }
        return true;
    }

    /* Closes the menus that are not in `open` any more, the last first. */
    void closeMenus(const std::vector<Bounds>& open)
    {
        size_t same = 0;
        while(same < menus.size() && same < open.size() && menus[same]->on == open[same])
            same++;
        while(menus.size() > same)
        {
            if(under == menus.back()->surface->surface)
                under = nullptr;
            menus.pop_back();
        }
    }

    void openMenus(const std::vector<Bounds>& open)
    {
        for(size_t i = menus.size(); i < open.size(); i++)
            if(!openMenu(open[i]))
                break;
    }

    bool openMenu(const Bounds& on)
    {
        static const xdg_surface_listener surfaceListener = {
            [](void *data, xdg_surface *, uint32_t serial) {
                auto menu = static_cast<OpenMenu *>(data);
                menu->unanswered = serial;
                menu->configured = true;
                menu->surface->touch({ 0, 0, 1, 1 });
            }
        };
        static const xdg_popup_listener popupListener = {
            [](void *, xdg_popup *, int32_t, int32_t, int32_t, int32_t) {},
            [](void *data, xdg_popup *) { of(data).dismissMenus(); },
            [](void *, xdg_popup *, uint32_t) {}
        };

        if(on.empty())
            return false;
        xdg_surface *parent;
        Spot from;
        if(!menus.empty())
        {
            parent = menus.back()->shell;
            from = { menus.back()->on.left, menus.back()->on.top };
        }
        else
        {
            View *view = pressed ? viewOf(pressed) : strip.get();
            if(!view || !view->mapped)
                view = strip.get();
            if(!view->mapped)
                return false;
            parent = view->shell;
            from = view->origin();
        }

        auto menu = std::make_unique<OpenMenu>();
        menu->on = on;
        menu->surface = std::make_unique<Surface>(compositor, shm);
        menu->shell = xdg_wm_base_get_xdg_surface(shell, menu->surface->surface);
        xdg_surface_add_listener(menu->shell, &surfaceListener, menu.get());
        xdg_positioner *at = xdg_wm_base_create_positioner(shell);
        xdg_positioner_set_size(at, on.width(), on.height());
        xdg_positioner_set_anchor_rect(at, 0, 0, 1, 1);
        xdg_positioner_set_anchor(at, XDG_POSITIONER_ANCHOR_TOP_LEFT);
        xdg_positioner_set_gravity(at, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
        xdg_positioner_set_offset(at, on.left - from.x, on.top - from.y);
        menu->popup = xdg_surface_get_popup(menu->shell, parent, at);
        xdg_positioner_destroy(at);
        xdg_popup_add_listener(menu->popup, &popupListener, this);
        wl_surface_commit(menu->surface->surface);
        menus.push_back(std::move(menu));
        return true;
    }

    /* The user did something else while a menu was open: to the program, a click
     * where nothing is. */
    void dismissMenus()
    {
        program.mouseButtonEvent(true, screenWidth - 1, screenHeight - 1);
        program.mouseButtonEvent(false, screenWidth - 1, screenHeight - 1);
        buttonDown = false;
        draggable = false;
    }

    /* ── the outline of a window that gets another size ─────────────────── */

    void closeOutline()
    {
        if(outlined)
            wl_subsurface_destroy(outlined);
        outlined = nullptr;
        outline.reset();
        outlineOf = 0;
    }

    void syncOutline(const host::Snapshot& seen)
    {
        View *view = seen.grown ? viewOf(seen.grown) : nullptr;
        if(!view || !subcompositor || seen.growing.empty())
        {
            closeOutline();
            return;
        }
        if(outlineOf != seen.grown)
        {
            closeOutline();
            outlineOf = seen.grown;
            outline = std::make_unique<Surface>(compositor, shm);
            outlined = wl_subcompositor_get_subsurface(subcompositor, outline->surface,
                                                       view->surface->surface);
            wl_subsurface_set_desync(outlined);
            wl_region *none = wl_compositor_create_region(compositor);
            wl_surface_set_input_region(outline->surface, none);
            wl_region_destroy(none);
        }
        const Spot from = view->origin();
        wl_subsurface_set_position(outlined, seen.growing.left - from.x, seen.growing.top - from.y);
        view->surface->touch({ 0, 0, 1, 1 });
        const int w = seen.growing.width(), h = seen.growing.height();
        outline->scale = view->surface->scale;
        outline->draw(w, h, [=](uint32_t *to) {
            for(int y = 0; y < h; y++)
                for(int x = 0; x < w; x++)
                {
                    int in = std::min({ x, y, w - 1 - x, h - 1 - y });
                    *to++ = in == 0 ? 0xFF000000u : in == 1 ? 0xFFFFFFFFu : 0;
                }
            return true;
        });
    }

    /* ── drawing ────────────────────────────────────────────────────────── */

    void drawAll()
    {
        if(strip)
            draw(*strip);
        for(const auto& view : views)
            draw(*view);
        for(const auto& menu : menus)
        {
            if(!menu->configured || !menu->surface->touched() || !menu->surface->rested())
                continue;
            if(menu->unanswered)
                xdg_surface_ack_configure(menu->shell, menu->unanswered);
            menu->unanswered = 0;
            menu->surface->draw(menu->on.width(), menu->on.height(),
                                [&](uint32_t *to) { return copyScreen(menu->on, to); });
        }
    }

    void draw(View& view)
    {
        /* The menu bar is there for as long as the program is used: another
         * program's is in its place then. */
        const bool blank = !oneWindow && (view.strip || !view.id) && !active && menus.empty()
            && everActive;
        if(blank != view.blank)
        {
            view.blank = blank;
            view.surface->touch(view.part);
            wl_region *none = blank ? wl_compositor_create_region(compositor) : nullptr;
            wl_surface_set_input_region(view.surface->surface, none);
            if(none)
                wl_region_destroy(none);
        }
        if(!view.configured || !view.surface->touched() || (view.mapped && !view.surface->rested()))
            return;
        if(view.unanswered)
            xdg_surface_ack_configure(view.shell, view.unanswered);
        view.unanswered = 0;
        const int w = view.width(), h = view.height();
        const bool drawn = view.surface->draw(w, h, [&](uint32_t *to) {
            if(view.blank)
            {
                std::fill(to, to + (size_t)w * h, 0);
                return true;
            }
            return view.id
                ? host::copy(view.id, view.frame.width(), view.frame.height(), view.part, to)
                : copyScreen(view.part, to);
        });
        if(drawn && !view.mapped)
        {
            view.mapped = true;
            if(!view.id)
                changed();
        }
    }

    void showCursor()
    {
        if(!pointer || !under)
            return;
        const View *view = viewOn(under);
        const int scale = view ? view->surface->scale : 1;
        if(cursorShown == cursor.changes && cursorScale == scale)
            return;
        cursorShown = cursor.changes;
        cursorScale = scale;
        if(!cursor.visible)
        {
            wl_pointer_set_cursor(pointer, enterSerial, nullptr, 0, 0);
            return;
        }
        pointerSurface->scale = scale;
        pointerSurface->draw(16, 16, [this](uint32_t *to) {
            std::copy(std::begin(cursor.pixels), std::end(cursor.pixels), to);
            return true;
        });
        wl_pointer_set_cursor(pointer, enterSerial, pointerSurface->surface, cursor.hotX, cursor.hotY);
    }

    /* ── the keyboard ───────────────────────────────────────────────────── */

    void entered(View *view)
    {
        focus = view;
        handedOn = false;
        left.reset();
        if(!active)
        {
            active = true;
            if(everActive)
                program.resumeEvent(clipboard && clipboard->changed());
            everActive = true;
        }
        if(view && view->id && !view->strip && view->id != front)
            host::raised(view->id);
    }

    void leave()
    {
        left.reset();
        if(!active)
            return;
        active = false;
        releaseAllBut(nullptr);
        if(!menus.empty())
            dismissMenus();
        program.suspendEvent();
    }

    void key(uint32_t code, bool down)
    {
        const unsigned char mac = macKeyOf(code);
        if(mac == 0xFF || down == (held.count(code) != 0))
            return;
        if(!down)
            held.erase(code);
        /* Two keys may be the same one there. */
        const bool other = std::any_of(held.begin(), held.end(),
                                       [=](const auto& each) { return each.second == mac; });
        if(down)
            held[code] = mac;
        if(other)
            return;
        /* The compositor may tell of what was copied only as the user pastes,
         * just before the key. */
        if(active && clipboard && clipboard->changed())
            program.resumeEvent(true);
        program.keyboardEvent(down, mac);
    }

    /* Of the keys that were held, only `still` are; none at all without it. */
    void releaseAllBut(const wl_array *still)
    {
        auto from = still ? static_cast<const uint32_t *>(still->data) : nullptr;
        auto to = still ? from + still->size / sizeof(*from) : nullptr;
        const auto before = held;
        for(const auto& each : before)
            if(std::find(from, to, each.first) == to)
                key(each.first, false);
    }

    /* ── the pointer ────────────────────────────────────────────────────── */

    /* Tells the program where on its screen the pointer is. */
    void point()
    {
        Spot from;
        if(View *view = viewOn(under))
            /* Where it is; the program may not have heard of it yet. */
            from = view->item && view->placed && view->id ? view->place : view->origin();
        else
        {
            auto menu = std::find_if(menus.begin(), menus.end(), [this](const auto& each) {
                return each->surface->surface == under;
            });
            if(menu == menus.end())
                return;
            from = { (*menu)->on.left, (*menu)->on.top };
        }
        last = { from.x + (int)pointerX, from.y + (int)pointerY };
        program.mouseMoved(last.x, last.y);
    }

    void button(uint32_t which, bool down)
    {
        if(which != BTN_LEFT)
            return;
        if(down)
        {
            View *view = viewOn(under);
            pressSerial = serial;
            pressed = view ? view->id : pressed;
            if(view && view->id && !view->strip && view->id != front)
                host::raised(view->id);
            draggable = view && view->id;
            buttonDown = true;
            program.mouseButtonEvent(true, last.x, last.y);
        }
        else if(dragged)
            endDrag();
        else if(buttonDown)
            release();
    }

    void release()
    {
        draggable = false;
        buttonDown = false;
        program.mouseButtonEvent(false, last.x, last.y);
    }

    void startDrag()
    {
        View *view = viewOf(pressed);
        dragMoved = Clock::now();
        if(view && buttonDown)
            xdg_toplevel_move(view->toplevel, seat, pressSerial);
        else
            endDrag();
    }

    void endDrag()
    {
        dragged = false;
        if(buttonDown)
            release();
    }

    void listenToSeat()
    {
        static const wl_pointer_listener pointerListener = {
            [](void *data, wl_pointer *, uint32_t serial, wl_surface *surface, wl_fixed_t x,
               wl_fixed_t y) {
                Desk& desk = of(data);
                desk.under = surface;
                desk.enterSerial = serial;
                desk.pointerX = wl_fixed_to_double(x);
                desk.pointerY = wl_fixed_to_double(y);
                desk.cursorShown = ~0u;
                desk.point();
                if(desk.dragged)
                    desk.endDrag();
                desk.cursor = host::cursor();
                desk.showCursor();
            },
            [](void *data, wl_pointer *, uint32_t, wl_surface *) { of(data).under = nullptr; },
            [](void *data, wl_pointer *, uint32_t, wl_fixed_t x, wl_fixed_t y) {
                Desk& desk = of(data);
                desk.pointerX = wl_fixed_to_double(x);
                desk.pointerY = wl_fixed_to_double(y);
                desk.point();
            },
            [](void *data, wl_pointer *, uint32_t serial, uint32_t, uint32_t button, uint32_t state) {
                Desk& desk = of(data);
                desk.used(serial);
                desk.button(button, state == WL_POINTER_BUTTON_STATE_PRESSED);
            },
            [](void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {},
            [](void *, wl_pointer *) {},
            [](void *, wl_pointer *, uint32_t) {},
            [](void *, wl_pointer *, uint32_t, uint32_t) {},
            [](void *, wl_pointer *, uint32_t, int32_t) {}
        };
        static const wl_keyboard_listener keyboardListener = {
            [](void *, wl_keyboard *, uint32_t, int32_t file, uint32_t) { close(file); },
            [](void *data, wl_keyboard *, uint32_t serial, wl_surface *surface, wl_array *keys) {
                Desk& desk = of(data);
                desk.used(serial);
                desk.keyboardHere(true);
                desk.releaseAllBut(keys);
                desk.entered(desk.viewOn(surface));
            },
            [](void *data, wl_keyboard *, uint32_t, wl_surface *) {
                Desk& desk = of(data);
                desk.focus = nullptr;
                desk.keyboardHere(false);
                desk.left = Clock::now();
            },
            [](void *data, wl_keyboard *, uint32_t serial, uint32_t, uint32_t key, uint32_t state) {
                Desk& desk = of(data);
                desk.used(serial);
                desk.key(key, state == WL_KEYBOARD_KEY_STATE_PRESSED);
            },
            [](void *, wl_keyboard *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {},
            [](void *, wl_keyboard *, int32_t, int32_t) {}
        };
        static const wl_seat_listener seatListener = {
            [](void *data, wl_seat *seat, uint32_t has) {
                Desk& desk = of(data);
                /* One that was taken away never speaks again, even if another
                 * is there soon. */
                if(!(has & WL_SEAT_CAPABILITY_POINTER) && desk.pointer)
                {
                    wl_pointer_release(desk.pointer);
                    desk.pointer = nullptr;
                    desk.under = nullptr;
                    if(desk.dragged)
                        desk.endDrag();
                    else if(desk.buttonDown)
                        desk.release();
                }
                if(!(has & WL_SEAT_CAPABILITY_KEYBOARD) && desk.keyboard)
                {
                    wl_keyboard_release(desk.keyboard);
                    desk.keyboard = nullptr;
                    desk.focus = nullptr;
                    desk.keyboardHere(false);
                    desk.left = Clock::now();
                }
                if((has & WL_SEAT_CAPABILITY_POINTER) && !desk.pointer)
                {
                    desk.pointer = wl_seat_get_pointer(seat);
                    wl_pointer_add_listener(desk.pointer, &pointerListener, data);
                }
                if((has & WL_SEAT_CAPABILITY_KEYBOARD) && !desk.keyboard)
                {
                    desk.keyboard = wl_seat_get_keyboard(seat);
                    wl_keyboard_add_listener(desk.keyboard, &keyboardListener, data);
                }
            },
            [](void *, wl_seat *, const char *) {}
        };
        wl_seat_add_listener(seat, &seatListener, this);
    }

    void keyboardHere(bool here)
    {
        if(clipboard)
            clipboard->focused = here;
    }

    void used(uint32_t now)
    {
        serial = now;
        handedOn = false;
        if(clipboard)
            clipboard->serial = now;
    }
};

WaylandWindowsDriver::WaylandWindowsDriver(IEventListener *listener, int& argc, char *argv[])
    : VideoDriver(listener), desk_(std::make_unique<Desk>(*this, *listener))
{
    signal(SIGPIPE, SIG_IGN);
    desk_->oneWindow = !option(argc, argv, "--one-window").empty();
    desk_->name = option(argc, argv, "--name");
    desk_->appId = option(argc, argv, "--app-id");
    if(desk_->name.empty())
        desk_->name = "Executor";
    if(desk_->appId.empty())
        desk_->appId = "executor";
    if(!desk_->connect())
        exit(1);
    if(!desk_->oneWindow)
        host::enable([this] { desk_->changed(); });
}

WaylandWindowsDriver::~WaylandWindowsDriver() = default;

void WaylandWindowsDriver::runEventLoop()
{
    desk_->run();
}

void WaylandWindowsDriver::endEventLoop()
{
    desk_->ending = true;
    desk_->rouse();
}

void WaylandWindowsDriver::makeScreen(int width, int height, int bpp)
{
    framebuffer_ = Framebuffer(width, height, bpp);
    std::fill(framebuffer_.data.get(),
              framebuffer_.data.get() + (size_t)framebuffer_.rowBytes * height, 0);
    dirtyRects_.clear();
    dirtyRects_.add(0, 0, height, width);
}

bool WaylandWindowsDriver::setMode(int width, int height, int bpp, bool)
{
    std::lock_guard lk(mutex_);
    auto pick = [](int asked, int now, int room, int least, int usual, int most) {
        return std::clamp(asked ? asked : now ? now : room ? room : usual, least, most);
    };
    const bool one = desk_->oneWindow;
    makeScreen(pick(width, framebuffer_.width, one ? 640 : desk_->roomWidth,
                    VDRIVER_MIN_SCREEN_WIDTH, VDRIVER_DEFAULT_SCREEN_WIDTH, widestScreen),
               pick(height, framebuffer_.height, one ? 480 : desk_->roomHeight,
                    VDRIVER_MIN_SCREEN_HEIGHT, VDRIVER_DEFAULT_SCREEN_HEIGHT, highestScreen),
               bpp ? bpp : framebuffer_.bpp ? framebuffer_.bpp : 32);
    requestUpdate();
    return true;
}

bool WaylandWindowsDriver::updateMode()
{
    int width, height;
    if(!yoreRootlessTakeScreenSizeRequest(&width, &height))
        return false;
    std::lock_guard lk(mutex_);
    if(width == framebuffer_.width && height == framebuffer_.height)
        return false;
    makeScreen(width, height, framebuffer_.bpp);
    requestUpdate();
    return true;
}

void WaylandWindowsDriver::requestUpdate()
{
    desk_->changed();
}

void WaylandWindowsDriver::noteUpdatesDone()
{
    if(desk_->fresh && !desk_->settled.exchange(true))
        desk_->rouse();
}

void WaylandWindowsDriver::setTitle(const std::string& name)
{
    if(name.empty())
        return;
    desk_->post([this, name = fromMacRoman(name)] {
        desk_->name = name;
        if(desk_->strip)
            xdg_toplevel_set_title(desk_->strip->toplevel, name.c_str());
    });
}

void WaylandWindowsDriver::setCursor(char *data, uint16_t mask[16], int hotX, int hotY)
{
    yoreRootlessSetCursor(data, mask, hotX, hotY);
    desk_->changed();
}

void WaylandWindowsDriver::setCursorVisible(bool visible)
{
    yoreRootlessSetCursorVisible(visible);
    desk_->changed();
}

void WaylandWindowsDriver::putScrap(OSType type, LONGINT length, char *p, int)
{
    if(!desk_->clipboard)
        return;
    if(type == "TEXT"_4)
        desk_->clipboard->copy(fromMacRoman(std::string(p, length)));
    else
        desk_->clipboard->putOther();
}

void WaylandWindowsDriver::zeroScrap()
{
    if(desk_->clipboard)
        desk_->clipboard->emptied();
}

std::optional<bool> WaylandWindowsDriver::scrapNews()
{
    return desk_->clipboard && desk_->clipboard->news();
}

LONGINT WaylandWindowsDriver::getScrap(OSType type, Handle h)
{
    if(type != "TEXT"_4 || !desk_->clipboard)
        return -1;
    auto text = desk_->clipboard->text();
    if(!text)
        return -1;
    const std::string mac = toMacRoman(*text);
    SetHandleSize(h, mac.size());
    if(LM(MemErr) != noErr)
        return -1;
    memcpy((char *)*h, mac.data(), mac.size());
    return mac.size();
}

bool WaylandWindowsDriver::beginWindowDrag()
{
    if(!desk_->draggable.exchange(false))
        return false;
    desk_->dragMoved = Clock::now();
    desk_->dragged = true;
    desk_->post([this] { desk_->startDrag(); });
    return true;
}

bool WaylandWindowsDriver::windowDragged()
{
    return desk_->dragged;
}
