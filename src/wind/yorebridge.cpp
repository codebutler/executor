/* Yore rootless-windows bridge — see yorebridge.h for the model.
 *
 * Everything here runs on the emulator (Toolbox) thread except
 * yoreRootlessDrainInput (SDL front-end thread) and the JS reader, which
 * polls the seqlock'd Table / writes dirtyAck + the ring head from the
 * browser main thread. Shared fields are touched through __atomic
 * builtins; wasm shared memory makes them interoperable with JS Atomics.
 *
 * Geometry model: the backing buffer covers the window's STRUCT rect
 * (frame + content; buffer origin = struct top-left in guest-global
 * coords). Until the first wCalcRgns the struct rect is assumed equal to
 * the content rect; yoreRootlessSyncFrame grows the buffer once the WDEF
 * has computed the real regions. For private-buffer windows the baseAddr
 * stored in the window port (and temporarily in WMgrCPort during
 * YoreFrameRedirect) is BIASED so that classic bounds-based addressing hits
 * the buffer: real − (sy·rowBytes + sx·4). Screen-backed B&W windows keep
 * portBits on screenBits and only the host-facing display buffer is
 * private. The dirty-note sites hand us GLOBAL coordinates (rect minus
 * the bitmap's bounds top-left is global for every biased bitmap by
 * construction); we translate by (sx,sy) into buffer coords.
 */

#include <base/common.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <WindowMgr.h>
#include <MenuMgr.h>
#include <SegmentLdr.h>

#include <quickdraw/cquick.h>
#include <wind/wind.h>
#include <wind/yorebridge.h>
#include <wind/hostwindows.h>
#include <vdriver/vdriver.h>
#include <vdriver/videomemory.h>

#include <algorithm>
#include <atomic>
#include <vector>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <MemoryMgr.h>

#ifdef EMSCRIPTEN
#include <emscripten.h>
#define YORE_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define YORE_EXPORT
#endif

using namespace Executor;

namespace
{
constexpr uint32_t YORE_MAGIC = 0x45524f59; /* 'YORE' */
constexpr uint32_t YORE_VERSION = 5;
constexpr int MAX_WINS = 64;
constexpr int TITLE_BYTES = 48;
constexpr int RING_CAP = 256;

/* Kept in byte-for-byte sync with the TS reader (js/apps/executor). */
struct WinSlot
{
    uint32_t hwnd;
    uint32_t flags; /* bit0 visible, bit1 hilited, bit2 shell strip
                       (the Browser launcher band — see shellStripP) */
    int32_t zorder; /* 0 = frontmost */
    int32_t gx, gy; /* content origin, guest-global coords */
    int32_t w, h; /* content size */
    uint32_t buf; /* REAL buffer base (unbiased) */
    uint32_t rowBytes;
    uint32_t dirtySeq; /* engine bumps after updating the dirty rect */
    uint32_t dirtyAck; /* JS stores the last dirtySeq it blitted */
    int32_t dl, dt, dr, db; /* dirty rect, buffer-local */
    uint32_t titleSeq;
    int32_t sx, sy; /* struct (buffer) origin, guest-global */
    int32_t sw, sh; /* struct (buffer) size */
    uint8_t title[TITLE_BYTES]; /* pascal string, truncated */
};
static_assert(sizeof(WinSlot) == 128, "WinSlot layout is part of the JS ABI");

struct MenuRect
{
    int32_t l, t, r, b;
};

struct Table
{
    uint32_t magic, version, seq, count;
    uint32_t screenW, screenH, bpp, mbarHeight;
    uint32_t frontHwnd;
    uint32_t screenBuf; /* the vdriver framebuffer (menubar + open menus) */
    uint32_t screenRowBytes;
    uint32_t menuCount;
    uint32_t reserved[4];
    WinSlot wins[MAX_WINS];
    MenuRect menus[8];
    /* cursor bridge: 16×16 ARGB (host byte order: [B,G,R,A] little-endian
     * words written as uint32), hotspot, visibility; seq bumps per change */
    uint32_t cursorSeq;
    uint32_t cursorVisible;
    int32_t cursorHotX, cursorHotY;
    uint32_t cursorPixels[16 * 16];
    /* v5: temporary GrowWindow structure outline, under table.seq.
     * App pixels, port bounds and window slots remain unchanged. */
    uint32_t growHwnd; /* zero when no grow is being tracked */
    MenuRect growRect;
};

static_assert(offsetof(Table, growHwnd) == 2356 * sizeof(uint32_t),
              "Grow outline offset is part of the host ABI");

struct InputRec
{
    uint32_t type; /* 0 move, 1 down, 2 up, 3 keydown, 4 keyup,
                    * 5 resize-screen, 6 raise-window (aux = hwnd) */
    int32_t x, y, aux; /* aux: Mac virtual keycode for key events */
};

struct InputRing
{
    uint32_t head; /* writer: JS */
    uint32_t tail; /* reader: SDL thread */
    uint32_t capacity;
    uint32_t reserved;
    InputRec recs[RING_CAP];
};

/* Held by who changes the windows or what is known of them, and by a front end
 * while it looks. The program draws into the pixels without it. */
std::recursive_mutex windowsMutex;
using Lock = std::lock_guard<std::recursive_mutex>;
bool requested = false; /* by hostwindows::enable */
std::function<void()> changed;

void tellChanged()
{
    if(changed)
        changed();
}

Table table = { YORE_MAGIC, YORE_VERSION, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, {}, {}, {}, 0, 1, 0, 0, {}, 0, {} };
InputRing ring = { 0, 0, RING_CAP, 0, {} };

struct BufRec
{
    WindowPeek w;
    uint8_t *bytes; /* real (unbiased) buffer — private QD bits, or the
                     * host-only display buffer when screenBacked */
    int sw, sh, rowBytes; /* buffer (struct) dims */
    int sx, sy; /* buffer origin, guest-global */
    int gx, gy; /* content origin, guest-global */
    int cw, ch; /* content size */
    int fl, ft; /* frame insets: content − struct origin */
    uintptr_t biased; /* the baseAddr value stored in the port's bits
                      * (0 / unused when screenBacked) */
    int slot;
    bool shellApp; /* created while the shell (Browser) was CurApName */
    bool outOfReach = false; /* so far away that no base address gets there:
                              * what the program draws goes nowhere */
    uint32_t moves = 0; /* the last hostwindows::moved it went along with */
    bool screenBacked; /* B&W port on a <32bpp screen: portBits stay on
                        * screenBits; `bytes` is host display only */
};

std::unordered_map<uintptr_t, BufRec> byWin; /* WindowPeek → rec */
std::unordered_map<uintptr_t, BufRec *> byBiased; /* biased baseAddr → rec */
std::unordered_map<uintptr_t, BufRec *> byReal; /* real buffer ptr → rec
    (YoreFrameRedirect binds the wmgr pixmap to the UNBIASED buffer with
    bounds = struct rect, so accrue sites hand us buffer-local coords) */
std::vector<Rect> openMenus; /* dropdown screen rects, innermost last */

inline uintptr_t winKey(WindowPeek w) { return (uintptr_t)w; }

/* What the host calls a window: its address, as the guest has it where that
 * is not the host's own. */
#if SIZEOF_CHAR_P == 4
inline uint32_t windowId(WindowPeek w) { return (uint32_t)(uintptr_t)w; }
#else
inline uint32_t windowId(WindowPeek w) { return US_TO_SYN68K(w); }
#endif

/* Is the currently running application the shell (the Browser)? Executor
 * installs its bundled Browser as the Finder (LM(FinderName), executor.cpp)
 * and launch.cpp stamps LM(CurApName) per launch — a Pascal-string compare
 * of the two identifies shell-owned windows with no geometry heuristics. */
inline bool shellIsCurApp()
{
    const uint8_t *cur = (const uint8_t *)LM(CurApName);
    const uint8_t *fin = (const uint8_t *)LM(FinderName);
    return cur[0] && cur[0] == fin[0] && memcmp(cur + 1, fin + 1, cur[0]) == 0;
}

/* The Browser's launcher band: a shell-owned, untitled window spanning the
 * full screen width flush under the menu bar. The Browser reserves that
 * band (its DragWindow limit rect pins other windows below it), so the
 * host may treat it as system chrome rather than a document window. */
inline bool shellStripP(const BufRec &r, WindowPeek wp)
{
    if(!r.shellApp)
        return false;
    StringHandle th = WINDOW_TITLE(wp);
    if(th && *th && (*th)[0])
        return false;
    return r.sw >= (int)table.screenW && r.sy <= (int)table.mbarHeight;
}

/* The window the host calls `id`, if it is still there. */
WindowPeek windowOf(uint32_t id)
{
    for(const auto& [key, rec] : byWin)
        if(windowId(rec.w) == id)
            return rec.w;
    return nullptr;
}

uint8_t *allocatePixels(size_t size)
{
    try
    {
        return VideoMemory::instance().allocate(size);
    }
    catch(const std::bad_alloc&)
    {
        warning_unexpected("no memory for the pixels of a window");
        return nullptr;
    }
}

inline void atomicStore(uint32_t *p, uint32_t v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
inline uint32_t atomicLoad(const uint32_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

void contentGeometry(WindowPeek w, int *gx, int *gy, int *cw, int *ch)
{
    /* Global content origin: portRect.topLeft - portBits.bounds.topLeft
     * (invariant under SetOrigin). */
    *gx = PORT_RECT(w).left - PORT_BOUNDS(w).left;
    *gy = PORT_RECT(w).top - PORT_BOUNDS(w).top;
    *cw = std::max(1, PORT_RECT(w).right - PORT_RECT(w).left);
    *ch = std::max(1, PORT_RECT(w).bottom - PORT_RECT(w).top);
}

/* baseAddr bias: buffer[0] is the pixel at global (sx,sy); the blitters
 * address via bounds, so baseAddr = real - (sy*rowBytes + sx*4). uint32
 * wraparound in the intermediate is fine — offsets re-wrap exactly
 * (wasm32 pointer math is modular). */
uintptr_t biasedAddr(const BufRec &r)
{
    return (uintptr_t)r.bytes
        - (uintptr_t)((intptr_t)r.sy * r.rowBytes + r.sx * 4);
}

void setPortBaseAddr(WindowPeek w, uintptr_t biased, int rowBytes)
{
    if(CGrafPort_p(w))
    {
        PixMapHandle pm = CPORT_PIXMAP_X_NO_ASSERT((CGrafPtr)w);
        PIXMAP_BASEADDR(pm) = (Ptr)(uintptr_t)biased;
        (*pm)->rowBytes = (int16_t)(rowBytes | ((*pm)->rowBytes & 0xC000));
    }
    else
    {
        GrafPtr gp = (GrafPtr)w;
        gp->portBits.baseAddr = (Ptr)(uintptr_t)biased;
        gp->portBits.rowBytes = (int16_t)rowBytes;
    }
}

/* Point a color port at a private 32bpp winbuf. Under a <32bpp screen the
 * port's pixmap still carries the device's 1-bit fields from InitCPort —
 * upgrade them so QD blits at 32bpp into the buffer. */
void setPortWinBuf(WindowPeek w, uintptr_t biased, int rowBytes)
{
    setPortBaseAddr(w, biased, rowBytes);
    if(CGrafPort_p(w) && PIXMAP_PIXEL_SIZE(GD_PMAP(LM(MainDevice))) != 32)
        pixmap_set_pixel_fields(*CPORT_PIXMAP_X_NO_ASSERT((CGrafPtr)w), 32);
}

bool screen32()
{
    return PIXMAP_PIXEL_SIZE(GD_PMAP(LM(MainDevice))) == 32;
}

int freeSlot()
{
    for(int i = 0; i < MAX_WINS; i++)
        if(table.wins[i].hwnd == 0)
            return i;
    return -1;
}

void publishGeometry(const BufRec &r)
{
    WinSlot &s = table.wins[r.slot];
    s.gx = r.gx;
    s.gy = r.gy;
    s.w = r.cw;
    s.h = r.ch;
    s.sx = r.sx;
    s.sy = r.sy;
    s.sw = r.sw;
    s.sh = r.sh;
    s.buf = (uint32_t)(uintptr_t)r.bytes;
    s.rowBytes = (uint32_t)r.rowBytes;
}

void markFullDirty(BufRec &r)
{
    WinSlot &s = table.wins[r.slot];
    uint32_t seq = atomicLoad(&s.dirtySeq);
    s.dl = 0;
    s.dt = 0;
    s.dr = r.sw;
    s.db = r.sh;
    atomicStore(&s.dirtySeq, seq + 1);
}

/* Expand a screen-backed window's CONTENT from the 1-bit screenBits crop
 * into its 32bpp host display buffer (big-endian XRGB: black=0x00000000,
 * white=0x00FFFFFF). Only the content rect is written — frame insets are
 * painted by WDEF via YoreFrameRedirect into this same buffer, and must not
 * be clobbered (struct regions often extend above screenBits.bounds; those
 * pixels have no screen source). The optional clip (buffer coords) limits
 * the refresh to a damaged sub-rect. */
void expandScreenBacked(BufRec &r, int cl = INT_MIN, int ct = INT_MIN,
                        int cr = INT_MAX, int cb = INT_MAX)
{
    if(!r.screenBacked || !r.bytes)
        return;

    const BitMap &sb = qdGlobals().screenBits;
    const uint8_t *srcBase = (const uint8_t *)(char *)sb.baseAddr;
    const int srcRB = BITMAP_ROWBYTES(&sb);
    const int screenL = sb.bounds.left;
    const int screenT = sb.bounds.top;
    const int screenW = sb.bounds.right - sb.bounds.left;
    const int screenH = sb.bounds.bottom - sb.bounds.top;

    /* Content rect in buffer coords, intersected with the clip. */
    const int x0 = std::max({0, r.fl, cl});
    const int y0 = std::max({0, r.ft, ct});
    const int x1 = std::min({r.sw, r.fl + r.cw, cr});
    const int y1 = std::min({r.sh, r.ft + r.ch, cb});
    if(x0 >= x1 || y0 >= y1)
        return;

    for(int y = y0; y < y1; y++)
    {
        const int srcY = (r.sy + y) - screenT;
        uint8_t *dstRow = r.bytes + (size_t)y * r.rowBytes;
        for(int x = x0; x < x1; x++)
        {
            const int srcX = (r.sx + x) - screenL;
            bool black = false;
            if(srcY >= 0 && srcX >= 0 && srcX < screenW && srcY < screenH
               && srcRB > 0)
            {
                const size_t off = (size_t)srcY * (size_t)srcRB
                    + (size_t)(srcX >> 3);
                const uint8_t byte = srcBase[off];
                black = (byte & (0x80 >> (srcX & 7))) != 0;
            }
            uint8_t *d = dstRow + (size_t)x * 4;
            if(black)
            {
                d[0] = 0x00;
                d[1] = 0x00;
                d[2] = 0x00;
                d[3] = 0x00;
            }
            else
            {
                /* big-endian XRGB 0x00FFFFFF — byte 0 is X; JS reads [1..3]
                 * as RGB. Matches the white=0xFF private-buffer fill for R/G/B. */
                d[0] = 0x00;
                d[1] = 0xFF;
                d[2] = 0xFF;
                d[3] = 0xFF;
            }
        }
    }

    /* Dirty just the content — frame chrome is dirtied by YoreFrameRedirect
     * draws through yoreRootlessNoteDirty. */
    WinSlot &s = table.wins[r.slot];
    uint32_t seq = atomicLoad(&s.dirtySeq);
    uint32_t ack = atomicLoad(&s.dirtyAck);
    if(ack == seq)
    {
        s.dl = x0;
        s.dt = y0;
        s.dr = x1;
        s.db = y1;
    }
    else
    {
        s.dl = std::min(s.dl, x0);
        s.dt = std::min(s.dt, y0);
        s.dr = std::max(s.dr, x1);
        s.db = std::max(s.db, y1);
    }
    atomicStore(&s.dirtySeq, seq + 1);
}

/* Drop a registry record without touching the WindowRecord: used when the
 * guest ABANDONED the window (InitWindows at app launch resets
 * LM(WindowList) without CloseWindow) — the record's memory may already be
 * freed or reused, so only our own state is safe to touch. */
void dropRecordNoPort(uintptr_t key)
{
    auto it = byWin.find(key);
    if(it == byWin.end())
        return;
    BufRec &r = it->second;
    table.wins[r.slot].hwnd = 0;
    /* Display buffers are always registered in byBiased (for YoreFrameRedirect
     * / dirty notes), even when the window port stays screen-backed. */
    byBiased.erase(r.biased);
    byReal.erase((uintptr_t)r.bytes);
    VideoMemory::instance().release(r.bytes);
    byWin.erase(it);
}

/* Compute biased baseAddr. Private-buffer windows also retarget the port;
 * screen-backed windows keep portBits on screenBits. */
void bias(BufRec &r, WindowPeek w)
{
    r.biased = biasedAddr(r);
    if(r.screenBacked)
    {
        byBiased[r.biased] = &r;
        return;
    }
    /* Programs hide windows far off the screen, and go on drawing in them. */
    const VideoMemory &memory = VideoMemory::instance();
    const bool wasOutOfReach = r.outOfReach;
    r.outOfReach = memory.base()
        && (!memory.reaches(r.biased) || r.rowBytes > ROWBYTES_VALUE_BITS);
    if(r.outOfReach)
    {
        r.biased = 0;
        setPortWinBuf(w, (uintptr_t)memory.nowhere(), VideoMemory::nowhereRowBytes);
        return;
    }
    byBiased[r.biased] = &r;
    setPortWinBuf(w, r.biased, r.rowBytes);
    if(wasOutOfReach)
        /* What was drawn meanwhile is not there. */
        UnionRgn(WINDOW_UPDATE_REGION(w), WINDOW_CONT_REGION(w),
                 WINDOW_UPDATE_REGION(w));
}

/* The same after a geometry change. */
void rebias(BufRec &r, WindowPeek w)
{
    byBiased.erase(r.biased);
    bias(r, w);
}

inline bool isNowhere(uintptr_t baseAddr)
{
    const VideoMemory &memory = VideoMemory::instance();
    return memory.base() && baseAddr == (uintptr_t)memory.nowhere();
}
} /* namespace */

/* Pending cross-thread requests: written on the SDL thread (ring drain),
 * consumed on the emulator thread (updateMode / doevent). */
static uint32_t pendingScreenSize = 0; /* (w<<16)|h, 0 = none */
static uint32_t pendingRaise = 0; /* hwnd, 0 = none */

bool Executor::yoreRootlessEnabled()
{
    static int cached = -1;
    if(cached < 0)
    {
        const char *v = getenv("YORE_ROOTLESS_WINDOWS");
        cached = requested || (v && v[0] == '1') ? 1 : 0;
    }
    return cached == 1;
}

void Executor::yoreRootlessWindowCreated(WindowPeek w)
{
    if(!yoreRootlessEnabled())
        return;
    Lock lock(windowsMutex);
    /* A live window can't share an address with another live window: an
     * existing entry here means the old WindowRecord was abandoned (app
     * launch) and the heap recycled its address. Drop the stale record —
     * otherwise this window would get NO buffer and draw to the invisible
     * screen ("windows stop drawing" after launching an app). */
    if(byWin.count(winKey(w)))
        dropRecordNoPort(winKey(w));

    int slot = freeSlot();
    if(slot < 0)
    {
        warning_unexpected("Yore rootless: out of window slots");
        return;
    }

    BufRec r;
    r.w = w;
    contentGeometry(w, &r.gx, &r.gy, &r.cw, &r.ch);
    r.sx = r.gx;
    r.sy = r.gy;
    r.sw = r.cw;
    r.sh = r.ch;
    r.fl = 0;
    r.ft = 0;
    r.rowBytes = r.sw * 4;
    r.slot = slot;
    r.shellApp = shellIsCurApp();
    /* B&W GrafPort on a 1-bit screen: keep portBits on screenBits so
     * classic screen-smashers (BufToScrn / ScreenRow) see a real 1-bit
     * BitMap. Host compositor still gets a 32bpp display buffer (registered
     * in byBiased for YoreFrameRedirect — frame chrome often sits above the
     * screen and must not be drawn into the framebuffer). */
    r.screenBacked = (vdriver && vdriver->bpp() == 1) && !CGrafPort_p(w);
    r.bytes = allocatePixels((size_t)r.rowBytes * r.sh);
    if(!r.bytes)
        return;
    memset(r.bytes, 0xFF, (size_t)r.rowBytes * r.sh); /* white */

    auto [it, ok] = byWin.emplace(winKey(w), r);
    BufRec &rec = it->second;

    /* Always register the display/private buffer. Screen-backed ports stay
     * on screenBits; only private-buffer windows retarget the port. */
    byReal[(uintptr_t)rec.bytes] = &rec;
    bias(rec, w);

    WinSlot &s = table.wins[slot];
    memset(&s, 0, sizeof(s));
    s.hwnd = windowId(w);
    publishGeometry(rec);
    if(rec.screenBacked)
        expandScreenBacked(rec);
    else
        markFullDirty(rec);
    yoreRootlessPublish();
}

void Executor::yoreRootlessWindowDisposed(WindowPeek w)
{
    Lock lock(windowsMutex);
    auto it = byWin.find(winKey(w));
    if(it == byWin.end())
        return;
    BufRec &r = it->second;

    if(!r.screenBacked)
    {
        /* Point the dying port back at the screen so any late draws scribble
         * the (invisible) screen instead of freed memory. */
        PixMapHandle screenPM = GD_PMAP(LM(MainDevice));
        setPortBaseAddr(w, (uintptr_t)(char *)PIXMAP_BASEADDR(screenPM),
                        PIXMAP_ROWBYTES(screenPM) & 0x3FFF);
        if(CGrafPort_p(w) && !screen32())
        {
            /* Undo the 32bpp upgrade from setPortWinBuf. */
            PixMapHandle pm = CPORT_PIXMAP_X_NO_ASSERT((CGrafPtr)w);
            pixmap_set_pixel_fields(*pm, PIXMAP_PIXEL_SIZE(screenPM));
            PIXMAP_SET_ROWBYTES(pm, PIXMAP_ROWBYTES(screenPM));
        }
    }
    /* screenBacked: port already points at screenBits — leave it alone. */

    byBiased.erase(r.biased);
    byReal.erase((uintptr_t)r.bytes);
    table.wins[r.slot].hwnd = 0;
    VideoMemory::instance().release(r.bytes);
    byWin.erase(it);
    yoreRootlessPublish();
}

void Executor::yoreRootlessWindowMoved(WindowPeek w)
{
    Lock lock(windowsMutex);
    auto it = byWin.find(winKey(w));
    if(it == byWin.end())
        return;
    BufRec &r = it->second;

    int gx, gy, cw, ch;
    contentGeometry(w, &gx, &gy, &cw, &ch);
    if(gx == r.gx && gy == r.gy)
        return;

    r.gx = gx;
    r.gy = gy;
    r.sx = gx - r.fl;
    r.sy = gy - r.ft;
    rebias(r, w);
    publishGeometry(r);
    yoreRootlessPublish();
}

void Executor::yoreRootlessWindowResized(WindowPeek w)
{
    Lock lock(windowsMutex);
    auto it = byWin.find(winKey(w));
    if(it == byWin.end())
        return;
    BufRec &r = it->second;
    /* Only track the new content metrics; the buffer itself grows at the
     * wCalcRgns that inevitably follows (yoreRootlessSyncFrame), once the
     * WDEF has computed the new struct region. Until then drawing is
     * clipped to the stale (smaller) visRgn, so the old buffer is safe. */
    contentGeometry(w, &r.gx, &r.gy, &r.cw, &r.ch);
    publishGeometry(r);
    yoreRootlessPublish();
}

void Executor::yoreRootlessSyncFrame(WindowPeek w)
{
    Lock lock(windowsMutex);
    auto it = byWin.find(winKey(w));
    if(it == byWin.end())
        return;
    BufRec &r = it->second;

    RgnHandle strucRgn = WINDOW_STRUCT_REGION(w);
    if(!strucRgn || !*strucRgn)
        return;
    int nsx = (*strucRgn)->rgnBBox.left.get();
    int nsy = (*strucRgn)->rgnBBox.top.get();
    int nsw = (*strucRgn)->rgnBBox.right.get() - nsx;
    int nsh = (*strucRgn)->rgnBBox.bottom.get() - nsy;
    if(nsw <= 0 || nsh <= 0)
        return;

    contentGeometry(w, &r.gx, &r.gy, &r.cw, &r.ch);

    /* The struct region must contain the content; guard against WDEFs
     * that briefly report otherwise. */
    nsx = std::min(nsx, r.gx);
    nsy = std::min(nsy, r.gy);
    nsw = std::max(nsw, r.gx + r.cw - nsx);
    nsh = std::max(nsh, r.gy + r.ch - nsy);

    if(nsx == r.sx && nsy == r.sy && nsw == r.sw && nsh == r.sh)
    {
        r.fl = r.gx - r.sx;
        r.ft = r.gy - r.sy;
        return;
    }

    int newRowBytes = nsw * 4;
    uint8_t *nb = allocatePixels((size_t)newRowBytes * nsh);
    if(!nb)
        return;
    memset(nb, 0xFF, (size_t)newRowBytes * nsh);

    /* Preserve the overlapping CONTENT pixels across the realloc. */
    {
        int copyW = std::min(r.cw, nsw - (r.gx - nsx));
        int copyH = std::min(r.ch, nsh - (r.gy - nsy));
        int oldX = r.gx - r.sx, oldY = r.gy - r.sy;
        copyW = std::min(copyW, r.sw - oldX);
        copyH = std::min(copyH, r.sh - oldY);
        if(copyW > 0 && copyH > 0 && oldX >= 0 && oldY >= 0)
        {
            for(int y = 0; y < copyH; y++)
                memcpy(nb + (size_t)(r.gy - nsy + y) * newRowBytes
                           + (size_t)(r.gx - nsx) * 4,
                       r.bytes + (size_t)(oldY + y) * r.rowBytes
                           + (size_t)oldX * 4,
                       (size_t)copyW * 4);
        }
    }

    byBiased.erase(r.biased);
    byReal.erase((uintptr_t)r.bytes);
    VideoMemory::instance().release(r.bytes);
    r.bytes = nb;
    r.sx = nsx;
    r.sy = nsy;
    r.sw = nsw;
    r.sh = nsh;
    r.rowBytes = newRowBytes;
    r.fl = r.gx - r.sx;
    r.ft = r.gy - r.sy;
    byReal[(uintptr_t)r.bytes] = &r;
    bias(r, w);

    publishGeometry(r);
    markFullDirty(r);
    yoreRootlessPublish();
}

void Executor::yoreRootlessNudgeOnscreen(WindowPeek w)
{
    if(!yoreRootlessEnabled() || !w)
        return;
    if(byWin.find(winKey(w)) == byWin.end())
        return;
    RgnHandle strucRgn = WINDOW_STRUCT_REGION(w);
    if(!strucRgn || !*strucRgn)
        return;
    int sl = (*strucRgn)->rgnBBox.left.get();
    int st = (*strucRgn)->rgnBBox.top.get();
    int sr = (*strucRgn)->rgnBBox.right.get();
    int sb = (*strucRgn)->rgnBBox.bottom.get();
    if(sr <= sl || sb <= st)
        return;

    int dx = sl < 0 ? -sl : 0;
    int minTop = LM(MBarHeight);
    int dy = st < minTop ? minTop - st : 0;
    if(!dx && !dy)
        return;
    /* Chrome-scale offsets only: apps that PARK windows far off-screen
     * (the classic hide-at-(-32000) trick) keep their positions. */
    if(dx > 32 || dy > 64)
        return;

    int gx, gy, cw, ch;
    contentGeometry(w, &gx, &gy, &cw, &ch);
    MoveWindow((WindowPtr)w, gx + dx, gy + dy, false);
}

void Executor::yoreRootlessGrowPreview(WindowPeek w, const Rect *content)
{
    if(!yoreRootlessEnabled())
        return;
    Lock lock(windowsMutex);
    uint32_t seq = table.seq;
    atomicStore(&table.seq, seq + 1);
    table.growHwnd = 0;
    if(content && w)
    {
        auto it = byWin.find(winKey(w));
        if(it != byWin.end())
        {
            const BufRec &rec = it->second;
            table.growRect = {
                content->left + rec.sx - rec.gx,
                content->top + rec.sy - rec.gy,
                content->right + rec.sx + rec.sw - rec.gx - rec.cw,
                content->bottom + rec.sy + rec.sh - rec.gy - rec.ch
            };
            table.growHwnd = windowId(w);
        }
    }
    atomicStore(&table.seq, seq + 2);
    tellChanged();
}

void Executor::yoreRootlessPublish()
{
    if(!yoreRootlessEnabled())
        return;

    Lock lock(windowsMutex);
    uint32_t seq = table.seq;
    atomicStore(&table.seq, seq + 1); /* odd: writing */

    table.screenW = qdGlobals().screenBits.bounds.right
        - qdGlobals().screenBits.bounds.left;
    table.screenH = qdGlobals().screenBits.bounds.bottom
        - qdGlobals().screenBits.bounds.top;
    table.bpp = PIXMAP_PIXEL_SIZE(GD_PMAP(LM(MainDevice)));
    table.mbarHeight = LM(MBarHeight);
    if(vdriver)
    {
        table.screenBuf = (uint32_t)(uintptr_t)vdriver->framebuffer(); /* wasm only */
        table.screenRowBytes = (uint32_t)vdriver->rowBytes();
    }
    uint32_t mcount = (uint32_t)std::min<size_t>(openMenus.size(), 8);
    for(uint32_t i = 0; i < mcount; i++)
    {
        table.menus[i].l = openMenus[i].left;
        table.menus[i].t = openMenus[i].top;
        table.menus[i].r = openMenus[i].right;
        table.menus[i].b = openMenus[i].bottom;
    }
    table.menuCount = mcount;

    WindowPtr front = FrontWindow();
    table.frontHwnd = front ? windowId((WindowPeek)front) : 0;

    int z = 0;
    uint32_t count = 0;
    std::vector<uintptr_t> seen;
    seen.reserve(byWin.size());
    for(WindowPeek wp = LM(WindowList); wp; wp = WINDOW_NEXT_WINDOW(wp))
    {
        auto it = byWin.find(winKey(wp));
        if(it == byWin.end())
            continue;
        seen.push_back(winKey(wp));
        BufRec &rec = it->second;
        /* Screen-backed B&W: refresh the host display buffer from the
         * live screenBits crop so BufToScrn smash is visible. */
        if(rec.screenBacked)
            expandScreenBacked(rec);
        WinSlot &s = table.wins[rec.slot];
        s.zorder = z++;
        s.flags = (WINDOW_VISIBLE(wp) ? 1 : 0) | (WINDOW_HILITED(wp) ? 2 : 0)
            | (shellStripP(rec, wp) ? 4 : 0);
        publishGeometry(rec);
        count++;

        StringHandle th = WINDOW_TITLE(wp);
        if(th && *th)
        {
            uint8_t len = (uint8_t)std::min<int>((*th)[0], TITLE_BYTES - 1);
            if(len != s.title[0] || memcmp(s.title + 1, (char *)*th + 1, len) != 0)
            {
                s.title[0] = len;
                memcpy(s.title + 1, (char *)*th + 1, len);
                s.titleSeq++;
            }
        }
    }
    table.count = count;

    /* Reconcile: registry entries whose window is no longer in the list
     * were ABANDONED (InitWindows at app launch), not closed — free their
     * buffers and clear their slots so the host drops the ghost windows. */
    if(seen.size() != byWin.size())
    {
        std::vector<uintptr_t> dead;
        for(const auto &kv : byWin)
            if(std::find(seen.begin(), seen.end(), kv.first) == seen.end())
                dead.push_back(kv.first);
        for(uintptr_t k : dead)
            dropRecordNoPort(k);
    }

    atomicStore(&table.seq, seq + 2); /* even: stable */
    tellChanged();
}

bool Executor::yoreRootlessIsWinBuf(uintptr_t baseAddr)
{
    if(byReal.empty())
        return false;
    return isNowhere(baseAddr) || byBiased.find(baseAddr) != byBiased.end()
        || byReal.find(baseAddr) != byReal.end();
}

bool Executor::yoreRootlessNoteDirty(uintptr_t baseAddr, int top, int left,
                                   int bottom, int right)
{
    if(byReal.empty())
        return false;
    if(isNowhere(baseAddr))
        return true;
    Lock lock(windowsMutex);
    BufRec *rp = nullptr;
    bool localCoords = false;
    if(auto it = byBiased.find(baseAddr); it != byBiased.end())
        rp = it->second;
    else if(auto it2 = byReal.find(baseAddr); it2 != byReal.end())
    {
        /* YoreFrameRedirect port: bounds = struct rect, so the accrue site's
         * rect − bounds.topLeft is ALREADY buffer-local. */
        rp = it2->second;
        localCoords = true;
    }
    else
        return false;
    BufRec &r = *rp;
    WinSlot &s = table.wins[r.slot];

    /* The accrue sites compute rect − bounds.topLeft, which for every
     * biased bitmap is GLOBAL coords; translate to buffer coords. */
    if(!localCoords)
    {
        top -= r.sy;
        bottom -= r.sy;
        left -= r.sx;
        right -= r.sx;
    }

    top = std::max(top, 0);
    left = std::max(left, 0);
    bottom = std::min(bottom, r.sh);
    right = std::min(right, r.sw);
    if(top >= bottom || left >= right)
        return true;

    uint32_t seq = atomicLoad(&s.dirtySeq);
    uint32_t ack = atomicLoad(&s.dirtyAck);
    if(ack == seq)
    {
        s.dl = left;
        s.dt = top;
        s.dr = right;
        s.db = bottom;
    }
    else
    {
        s.dl = std::min(s.dl, left);
        s.dt = std::min(s.dt, top);
        s.dr = std::max(s.dr, right);
        s.db = std::max(s.db, bottom);
    }
    atomicStore(&s.dirtySeq, seq + 1);
    tellChanged();
    return true;
}

void Executor::yoreRootlessScreenDamaged(int top, int left, int bottom, int right)
{
    if(!yoreRootlessEnabled() || byWin.empty())
        return;
    Lock lock(windowsMutex);
    /* Screen-backed windows draw their CONTENT straight onto screenBits;
     * without this, a guest draw (a QD draw to the screen, or a direct
     * screen-memory smash caught by refresh mode — MacPaint brush strokes)
     * only reaches the host at the next Window-Manager publish. Refresh the
     * damaged sub-rect of every intersecting screen-backed display buffer
     * (coords are screen-relative == guest-global for the screen). */
    for(auto &kv : byWin)
    {
        BufRec &r = kv.second;
        if(!r.screenBacked || !r.bytes)
            continue;
        expandScreenBacked(r, left - r.sx, top - r.sy,
                           right - r.sx, bottom - r.sy);
    }
    tellChanged();
}

/* Mirror a control erase from a 1-bit offscreen owner port into the
 * rootless window's 32-bit display buffer. */
void Executor::yoreRootlessMirrorControlErase(WindowPeek w, RgnHandle region)
{
    if(!yoreRootlessEnabled() || !w || !region || !*region)
        return;
    auto it = byWin.find(winKey(w));
    if(it == byWin.end() || it->second.screenBacked || !WINDOW_VISIBLE(w)
       || CGrafPort_p(w))
        return;
    BufRec &r = it->second;
    const BitMap &src = PORT_BITS((GrafPtr)w);
    const uint8_t *srcBytes = (const uint8_t *)(char *)src.baseAddr;
    if(!srcBytes || active_screen_addr_p(&src))
        return;
    const int srcRB = BITMAP_ROWBYTES(&src);
    if(srcRB <= 0)
        return;
    const Rect box = (*region)->rgnBBox;
    int left = std::max<int>(box.left, 0);
    int top = std::max<int>(box.top, 0);
    int right = std::min<int>(box.right, r.cw);
    int bottom = std::min<int>(box.bottom, r.ch);
    for(int y = top; y < bottom; y++)
        for(int x = left; x < right; x++)
        {
            Point local = { (int16_t)y, (int16_t)x };
            if(!PtInRgn(local, region)) continue;
            int sx = x - src.bounds.left, sy = y - src.bounds.top;
            int dx = r.fl + x, dy = r.ft + y;
            if(sx < 0 || sy < 0 || sx >= srcRB * 8
               || sx >= src.bounds.right - src.bounds.left
               || sy >= src.bounds.bottom - src.bounds.top
               || dx < 0 || dy < 0 || dx >= r.sw || dy >= r.sh)
                continue;
            bool black = (srcBytes[(size_t)sy * srcRB + (sx >> 3)]
                          & (0x80 >> (sx & 7))) != 0;
            uint8_t *dst = r.bytes + (size_t)dy * r.rowBytes + (size_t)dx * 4;
            dst[0] = 0;
            dst[1] = dst[2] = dst[3] = black ? 0 : 255;
        }
    markFullDirty(r);
}

/* ── YoreFrameRedirect ─────────────────────────────────────────────────── */

YoreFrameRedirect::YoreFrameRedirect(WindowPeek w)
{
    if(!yoreRootlessEnabled() || !w)
        return;
    if(qdGlobals().thePort != wmgr_port)
        return;
    auto it = byWin.find(winKey(w));
    if(it == byWin.end())
        return;
    BufRec &r = it->second;
    /* Redirect WMgrCPort onto the window's 32bpp display/private buffer —
     * including screen-backed B&W windows. Their content stays on screenBits,
     * but the struct frame (title bar, etc.) often extends above the screen;
     * drawing that into the framebuffer underflows and traps. The display
     * buffer covers the full struct rect; expandScreenBacked only refreshes
     * the content crop so frame pixels survive. */

    PixMapHandle pm = CPORT_PIXMAP_X_NO_ASSERT((CGrafPtr)LM(WMgrCPort));
    savedBase_ = (void *)(char *)PIXMAP_BASEADDR(pm);
    savedRowBytes_ = (*pm)->rowBytes.get();
    savedPixelSize_ = PIXMAP_PIXEL_SIZE(pm);
    savedBounds_ = PIXMAP_BOUNDS(pm);
    /* Bind the pixmap to the buffer's STRUCT rect: baseAddr = the real
     * (unbiased) buffer and bounds = the struct rect in global coords.
     * bounds-based addressing maps struct top-left → buffer[0], and the
     * bounds/visRgn clip in StdRgn covers the whole buffer even where the
     * struct hangs off the screen (Platinum chrome at screen edges). */
    PIXMAP_BASEADDR(pm) = (Ptr)r.bytes;
    (*pm)->rowBytes = (int16_t)(r.rowBytes | (savedRowBytes_ & 0xC000));
    Rect structBounds;
    structBounds.top = r.sy;
    structBounds.left = r.sx;
    structBounds.bottom = r.sy + r.sh;
    structBounds.right = r.sx + r.sw;
    PIXMAP_BOUNDS(pm) = structBounds;
    /* Under a <32bpp screen WMgrCPort is still the device depth — force 32bpp
     * descriptors so frame blits match the display buffer (same as winbufs). */
    if(savedPixelSize_ != 32)
        pixmap_set_pixel_fields(*pm, 32);

    savedVis_ = NewRgn();
    CopyRgn(PORT_VIS_REGION(wmgr_port), savedVis_);
    RgnHandle structRectRgn = NewRgn();
    SetRectRgn(structRectRgn, structBounds.left, structBounds.top,
               structBounds.right, structBounds.bottom);
    UnionRgn(PORT_VIS_REGION(wmgr_port), structRectRgn,
             PORT_VIS_REGION(wmgr_port));
    DisposeRgn(structRectRgn);

    /* Safety: never let a frame draw escape the buffer — intersect the
     * wmgr clip with the struct region (both in global coords). */
    savedClip_ = NewRgn();
    CopyRgn(PORT_CLIP_REGION(wmgr_port), savedClip_);
    RgnHandle strucRgn = WINDOW_STRUCT_REGION(w);
    if(strucRgn && *strucRgn)
        SectRgn(PORT_CLIP_REGION(wmgr_port), strucRgn,
                PORT_CLIP_REGION(wmgr_port));

    active_ = true;
}

YoreFrameRedirect::~YoreFrameRedirect()
{
    if(!active_)
        return;
    PixMapHandle pm = CPORT_PIXMAP_X_NO_ASSERT((CGrafPtr)LM(WMgrCPort));
    PIXMAP_BASEADDR(pm) = (Ptr)(uintptr_t)savedBase_;
    (*pm)->rowBytes = savedRowBytes_;
    PIXMAP_BOUNDS(pm) = savedBounds_;
    if(savedPixelSize_ && savedPixelSize_ != PIXMAP_PIXEL_SIZE(pm))
        pixmap_set_pixel_fields(*pm, savedPixelSize_);
    if(savedVis_)
    {
        CopyRgn(savedVis_, PORT_VIS_REGION(wmgr_port));
        DisposeRgn(savedVis_);
    }
    if(savedClip_)
    {
        CopyRgn(savedClip_, PORT_CLIP_REGION(wmgr_port));
        DisposeRgn(savedClip_);
    }
}

void Executor::yoreRootlessMenuOpen(Rect r)
{
    if(!yoreRootlessEnabled())
        return;
    Lock lock(windowsMutex);
    /* The Menu Manager reports the INTERIOR rect; the frame and drop
     * shadow draw just outside it (same −1/+2 inflation upstream's
     * wayland rootless applies). Clamp to the screen so the host blit
     * never reads outside the framebuffer. */
    r.left = std::max(0, r.left - 1);
    r.top = std::max(0, r.top - 1);
    r.right = std::min((int)table.screenW, r.right + 2);
    r.bottom = std::min((int)table.screenH, r.bottom + 2);
    openMenus.push_back(r);
    yoreRootlessPublish();
}

void Executor::yoreRootlessMenuClose()
{
    if(!yoreRootlessEnabled())
        return;
    Lock lock(windowsMutex);
    if(!openMenus.empty())
        openMenus.pop_back();
    yoreRootlessPublish();
}

void Executor::yoreRootlessDrainInput(IEventListener *listener)
{
    if(!yoreRootlessEnabled() || !listener)
        return;
    uint32_t head = atomicLoad(&ring.head);
    uint32_t tail = ring.tail;
    while(tail != head)
    {
        const InputRec &rec = ring.recs[tail % RING_CAP];
        switch(rec.type)
        {
            case 0:
                listener->mouseMoved(rec.x, rec.y);
                break;
            case 5:
                yoreRootlessRequestScreenSize(rec.x, rec.y);
                break;
            case 6:
                __atomic_store_n(&pendingRaise, (uint32_t)rec.aux,
                                 __ATOMIC_RELEASE);
                break;
            /* Host app focus ↔ MultiFinder suspend/resume. Rootless has
             * no SDL window that receives FOCUS_LOST/GAINED (input rides
             * the ring; the SDL canvas is a worker stub), so the page
             * pushes these when the Executor group loses/gains .active —
             * same callbacks the stock SDL/Wayland front-ends use. */
            case 7:
                listener->suspendEvent();
                break;
            case 8:
                listener->resumeEvent(/*updateClipboard=*/true);
                break;
            case 1:
                listener->mouseButtonEvent(true, rec.x, rec.y);
                break;
            case 2:
                listener->mouseButtonEvent(false, rec.x, rec.y);
                break;
            case 3:
                listener->keyboardEvent(true, (unsigned char)rec.aux);
                break;
            case 4:
                listener->keyboardEvent(false, (unsigned char)rec.aux);
                break;
        }
        tail++;
    }
    atomicStore(&ring.tail, tail);
}

void Executor::yoreRootlessSetCursor(const char *data, const uint16_t mask[16],
                                   int hotX, int hotY)
{
    Lock lock(windowsMutex);
    const uint8_t *d = (const uint8_t *)data;
    const uint8_t *m = (const uint8_t *)mask;
    uint32_t *dst = table.cursorPixels;
    for(int y = 0; y < 16; y++)
        for(int x = 0; x < 16; x++)
        {
            bool dbit = d[2 * y + x / 8] & (0x80 >> (x % 8));
            bool mbit = m[2 * y + x / 8] & (0x80 >> (x % 8));
            /* same mapping as the wayland front end: masked → black/white,
             * unmasked+data → black (XOR approximated), else transparent */
            if(mbit)
                *dst++ = dbit ? 0xFF000000u : 0xFFFFFFFFu;
            else
                *dst++ = dbit ? 0xFF000000u : 0x00000000u;
        }
    table.cursorHotX = hotX;
    table.cursorHotY = hotY;
    uint32_t seq = atomicLoad(&table.cursorSeq);
    atomicStore(&table.cursorSeq, seq + 1);
    tellChanged();
}

void Executor::yoreRootlessSetCursorVisible(bool visible)
{
    Lock lock(windowsMutex);
    atomicStore(&table.cursorVisible, visible ? 1 : 0);
    uint32_t seq = atomicLoad(&table.cursorSeq);
    atomicStore(&table.cursorSeq, seq + 1);
    tellChanged();
}

static void settleMoves();

void Executor::yoreRootlessHandleRaise()
{
    if(!yoreRootlessEnabled())
        return;
    settleMoves();
    uint32_t h = __atomic_exchange_n(&pendingRaise, 0, __ATOMIC_ACQ_REL);
    WindowPtr w = (WindowPtr)windowOf(h);
    if(!w)
        return;
    if(w == FrontWindow())
        return;
    /* Don't yank a (likely modal) dialog out from under ModalDialog's
     * loop: classic modality assumes the dialog stays frontmost. The
     * click still flows; the guest's own hit-testing applies. */
    WindowPeek front = (WindowPeek)FrontWindow();
    if(front && WINDOW_KIND(front) == dialogKind && !WINDOW_GO_AWAY_FLAG(front))
        return;
    SelectWindow(w);
}

void Executor::yoreRootlessRequestScreenSize(int w, int h)
{
    if(w < 512 || h < 342 || w > 8191 || h > 8191)
        return;
    __atomic_store_n(&pendingScreenSize, ((uint32_t)w << 16) | (uint32_t)h,
                     __ATOMIC_RELEASE);
}

bool Executor::yoreRootlessTakeScreenSizeRequest(int *w, int *h)
{
    uint32_t v = __atomic_exchange_n(&pendingScreenSize, 0, __ATOMIC_ACQ_REL);
    if(!v)
        return false;
    *w = (int)(v >> 16);
    *h = (int)(v & 0xFFFF);
    return true;
}

/* ── hostwindows ───────────────────────────────────────────────────────── */

namespace
{
struct Move
{
    int left, top;
    uint32_t number;
};
std::unordered_map<uint32_t, Move> pendingMoves; /* by window id */
uint32_t lastMove = 0;
}

static void settleMoves()
{
    Lock lock(windowsMutex);
    auto moves = std::move(pendingMoves);
    pendingMoves.clear();
    for(const auto& [id, move] : moves)
    {
        WindowPeek w = windowOf(id);
        if(!w)
            continue;
        BufRec &r = byWin.at(winKey(w));
        r.moves = move.number;
        MoveWindow((WindowPtr)w, move.left + r.fl, move.top + r.ft, false);
        /* The front end hears of it even when nothing moved. */
        tellChanged();
    }
}

void hostwindows::Bounds::add(const Bounds& other)
{
    if(other.empty())
        return;
    if(empty())
        *this = other;
    else
        *this = { std::min(left, other.left), std::min(top, other.top),
                  std::max(right, other.right), std::max(bottom, other.bottom) };
}

void hostwindows::enable(std::function<void()> tell)
{
    requested = true;
    changed = std::move(tell);
}

int hostwindows::menuBarHeight()
{
    Lock lock(windowsMutex);
    return (int)table.mbarHeight;
}

hostwindows::Snapshot hostwindows::look()
{
    Lock lock(windowsMutex);
    Snapshot all;
    all.menuBarHeight = table.mbarHeight;
    for(uint32_t i = 0; i < table.menuCount; i++)
        all.menus.push_back({ table.menus[i].l, table.menus[i].t,
                              table.menus[i].r, table.menus[i].b });
    all.grown = table.growHwnd;
    all.growing = { table.growRect.l, table.growRect.t,
                    table.growRect.r, table.growRect.b };

    std::vector<std::pair<int, const BufRec *>> shown;
    for(const auto& [key, r] : byWin)
        if(table.wins[r.slot].flags & 1)
            shown.emplace_back(table.wins[r.slot].zorder, &r);
    std::sort(shown.begin(), shown.end());

    for(const auto& [order, record] : shown)
    {
        const BufRec &r = *record;
        WinSlot &s = table.wins[r.slot];
        HostWindow w;
        w.id = s.hwnd;
        w.strip = (s.flags & 4) != 0;
        w.closable = WINDOW_GO_AWAY_FLAG(r.w);
        w.modal = WINDOW_KIND(r.w) == dialogKind && !w.closable;
        w.frame = { r.sx, r.sy, r.sx + r.sw, r.sy + r.sh };
        w.moves = r.moves;
        w.title.assign((const char *)s.title + 1, s.title[0]);
        uint32_t seq = atomicLoad(&s.dirtySeq);
        if(seq != atomicLoad(&s.dirtyAck))
        {
            w.drawn = { s.dl, s.dt, s.dr, s.db };
            atomicStore(&s.dirtyAck, seq);
        }
        all.windows.push_back(std::move(w));
    }
    return all;
}

bool hostwindows::copy(uint32_t id, int width, int height, const Bounds& part,
                       uint32_t *to)
{
    Lock lock(windowsMutex);
    WindowPeek w = windowOf(id);
    if(!w)
        return false;
    const BufRec &r = byWin.at(winKey(w));
    if(r.sw != width || r.sh != height || part.left < 0 || part.top < 0
       || part.right > r.sw || part.bottom > r.sh)
        return false;
    for(int y = part.top; y < part.bottom; y++)
    {
        const uint8_t *from = r.bytes + (size_t)y * r.rowBytes + (size_t)part.left * 4;
        for(int x = part.left; x < part.right; x++, from += 4)
            *to++ = 0xFF000000u | from[1] << 16 | from[2] << 8 | from[3];
    }
    return true;
}

hostwindows::Cursor hostwindows::cursor()
{
    Lock lock(windowsMutex);
    Cursor c;
    c.changes = table.cursorSeq;
    c.visible = table.cursorVisible != 0;
    c.hotX = table.cursorHotX;
    c.hotY = table.cursorHotY;
    std::copy(std::begin(table.cursorPixels), std::end(table.cursorPixels), c.pixels);
    return c;
}

void hostwindows::raised(uint32_t id)
{
    __atomic_store_n(&pendingRaise, id, __ATOMIC_RELEASE);
}

uint32_t hostwindows::moved(uint32_t id, int left, int top)
{
    Lock lock(windowsMutex);
    pendingMoves[id] = { left, top, ++lastMove };
    return lastMove;
}

void hostwindows::settle()
{
    settleMoves();
}

#ifdef EMSCRIPTEN
extern "C" {
YORE_EXPORT uint32_t yore_rootless_table(void)
{
    return (uint32_t)(uintptr_t)&table;
}
YORE_EXPORT uint32_t yore_rootless_ring(void)
{
    return (uint32_t)(uintptr_t)&ring;
}
}
#endif
