#include "clipboard.h"

#include <wayland-client.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <random>
#include <thread>
#include <unistd.h>
#include <utility>

/* What the characters from 0x80 on are. */
static const std::array<char16_t, 128> macRoman = {
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1,
    0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5, 0x00E7, 0x00E9, 0x00E8,
    0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3,
    0x00F2, 0x00F4, 0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC,
    0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6, 0x00DF,
    0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8,
    0x221E, 0x00B1, 0x2264, 0x2265, 0x00A5, 0x00B5, 0x2202, 0x2211,
    0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8,
    0x00BF, 0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB,
    0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5, 0x0152, 0x0153,
    0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA,
    0x00FF, 0x0178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02,
    0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4,
    0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9, 0x0131, 0x02C6, 0x02DC,
    0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7
};

std::string fromMacRoman(const std::string& text)
{
    std::string out;
    for(unsigned char c : text)
    {
        if(c == '\r')
            out += '\n';
        else if(c < 0x80)
            out += (char)c;
        else
        {
            char16_t u = macRoman[c - 0x80];
            if(u < 0x800)
                out += (char)(0xC0 | u >> 6);
            else
            {
                out += (char)(0xE0 | u >> 12);
                out += (char)(0x80 | (u >> 6 & 0x3F));
            }
            out += (char)(0x80 | (u & 0x3F));
        }
    }
    return out;
}

std::string toMacRoman(const std::string& text)
{
    std::string out;
    for(size_t i = 0; i < text.size();)
    {
        unsigned char c = text[i++];
        if(c < 0x80)
        {
            if(c == '\r' && i < text.size() && text[i] == '\n')
                continue;
            out += c == '\n' ? '\r' : (char)c;
            continue;
        }
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        char32_t u = c & (0x3F >> more);
        while(more-- && i < text.size() && (text[i] & 0xC0) == 0x80)
            u = u << 6 | (text[i++] & 0x3F);
        auto found = std::find(macRoman.begin(), macRoman.end(), u);
        out += found == macRoman.end() ? '?' : (char)(0x80 + (found - macRoman.begin()));
    }
    return out;
}

static const char *const textKinds[] = {
    "text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING", "TEXT"
};
static size_t rank(const std::string& kind)
{
    return std::find(std::begin(textKinds), std::end(textKinds), kind) - std::begin(textKinds);
}

struct ClipboardEvents
{
    static Clipboard& of(void *data) { return *static_cast<Clipboard *>(data); }

    static void offered(void *data, wl_data_offer *offer, const char *kind)
    {
        Clipboard& c = of(data);
        if(offer != c.fresh_.offer)
            return;
        if(!std::string(kind).compare(0, c.ownKind_.size(), c.ownKind_))
            c.fresh_.own = kind;
        else if(rank(kind) < rank(c.fresh_.text))
            c.fresh_.text = kind;
    }

    static void newOffer(void *data, wl_data_device *, wl_data_offer *offer)
    {
        static const wl_data_offer_listener listener = {
            offered,
            [](void *, wl_data_offer *, uint32_t) {},
            [](void *, wl_data_offer *, uint32_t) {}
        };
        Clipboard& c = of(data);
        if(c.fresh_.offer)
            wl_data_offer_destroy(c.fresh_.offer);
        c.fresh_ = { offer, "", "" };
        wl_data_offer_add_listener(offer, &listener, data);
    }

    static void selection(void *data, wl_data_device *, wl_data_offer *offer)
    {
        Clipboard& c = of(data);
        if(c.offer_.offer)
            wl_data_offer_destroy(c.offer_.offer);
        c.offer_ = {};
        if(offer && offer == c.fresh_.offer)
            c.offer_ = std::exchange(c.fresh_, {});
        const bool own = !c.offer_.own.empty(), last = c.offer_.own == c.ownKind();
        if(last)
            c.heard_ = true;
        c.nobodys_ = !offer || own;
        c.hasText_ = !own && !c.offer_.text.empty();
        c.changed_ = !last;
    }

    static void send(void *data, wl_data_source *, const char *, int32_t file)
    {
        /* The reader may be slow, and is waited for elsewhere. */
        auto text = of(data).copied_;
        std::thread([text, file] {
            const char *at = text->data();
            size_t left = text->size();
            while(left)
            {
                ssize_t n = write(file, at, left);
                if(n < 0 && errno == EINTR)
                    continue;
                if(n <= 0)
                    break;
                at += n;
                left -= n;
            }
            close(file);
        }).detach();
    }

    static void cancelled(void *data, wl_data_source *source)
    {
        Clipboard& c = of(data);
        wl_data_source_destroy(source);
        if(source == c.source_)
            c.source_ = nullptr;
    }

    /* The compositor has read the last copy. Some never tell a program in a
     * sandbox that it is on the clipboard. It is, if the program had the
     * keyboard and the copy was not cancelled. */
    static void taken(void *data, wl_callback *callback, uint32_t)
    {
        Clipboard& c = of(data);
        wl_callback_destroy(callback);
        c.taken_ = nullptr;
        if(c.source_ && c.focused)
            c.heard_ = true;
    }
};

static const wl_data_device_listener deviceListener = {
    ClipboardEvents::newOffer,
    [](void *, wl_data_device *, uint32_t, wl_surface *, wl_fixed_t, wl_fixed_t, wl_data_offer *) {},
    [](void *, wl_data_device *) {},
    [](void *, wl_data_device *, uint32_t, wl_fixed_t, wl_fixed_t) {},
    [](void *, wl_data_device *) {},
    ClipboardEvents::selection
};

static const wl_data_source_listener sourceListener = {
    [](void *, wl_data_source *, const char *) {},
    ClipboardEvents::send,
    ClipboardEvents::cancelled,
    [](void *, wl_data_source *) {},
    [](void *, wl_data_source *) {},
    [](void *, wl_data_source *, uint32_t) {}
};

Clipboard::Clipboard(wl_display *display, wl_data_device_manager *manager, wl_seat *seat, Post post)
    : display_(display), manager_(manager),
      device_(wl_data_device_manager_get_data_device(manager, seat)), post_(std::move(post))
{
    std::random_device random;
    ownKind_ = "application/x-executor-" + std::to_string(random()) + std::to_string(random()) + "-";
    wl_data_device_add_listener(device_, &deviceListener, this);
}

Clipboard::~Clipboard()
{
    if(taken_)
        wl_callback_destroy(taken_);
    if(source_)
        wl_data_source_destroy(source_);
    if(fresh_.offer)
        wl_data_offer_destroy(fresh_.offer);
    if(offer_.offer)
        wl_data_offer_destroy(offer_.offer);
    wl_data_device_destroy(device_);
}

bool Clipboard::changed()
{
    return std::exchange(changed_, false);
}

void Clipboard::copy(std::string text)
{
    theirs_ = false;
    heard_ = false;
    unheard_ = mine_ = text;
    post_([this, text = std::move(text)] { set(text); });
}

void Clipboard::emptied()
{
    theirs_ = false;
    unheard_.reset();
    mine_.reset();
}

void Clipboard::set(std::string text)
{
    copied_ = std::make_shared<const std::string>(std::move(text));
    copies_++;
    heard_ = false;
    wl_data_source *before = source_;
    source_ = wl_data_device_manager_create_data_source(manager_);
    wl_data_source_add_listener(source_, &sourceListener, this);
    for(const char *kind : textKinds)
        wl_data_source_offer(source_, kind);
    wl_data_source_offer(source_, ownKind().c_str());
    wl_data_device_set_selection(device_, source_, serial);
    if(before)
        wl_data_source_destroy(before);

    static const wl_callback_listener takenListener = { ClipboardEvents::taken };
    if(taken_)
        wl_callback_destroy(taken_);
    taken_ = wl_display_sync(display_);
    wl_callback_add_listener(taken_, &takenListener, this);
}

bool Clipboard::news()
{
    if(heard_.exchange(false))
    {
        /* Whatever is there now was copied after it. */
        unheard_.reset();
        known_.reset();
    }
    const bool has = hasText_, nobodys = nobodys_;
    auto text = has ? read() : std::nullopt;
    if(text && text == mine_)
    {
        /* Its own copy, without the type it is known by: some compositors hand
         * a program in a sandbox only the plain ones. The scrap has more. */
        unheard_.reset();
        known_.reset();
        theirs_ = false;
        return false;
    }
    if(text && text != known_)
    {
        known_ = std::move(text);
        theirs_ = true;
        unheard_.reset();
        return true;
    }
    if(!text)
    {
        theirs_ = false;
        known_.reset();
    }
    /* A program may copy just as it is left, when the compositor does not take
     * it any more. Nobody has copied since: here it is again. */
    if(unheard_ && (text || nobodys))
        post_([this, again = *unheard_] { set(again); });
    return false;
}

/* The text on the clipboard, if it is handed over whole and soon. */
std::optional<std::string> Clipboard::read()
{
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;

    int ends[2];
    if(pipe2(ends, O_CLOEXEC) < 0)
        return {};
    post_([this, to = ends[1]] {
        if(offer_.offer && !offer_.text.empty())
        {
            wl_data_offer_receive(offer_.offer, offer_.text.c_str(), to);
            wl_display_flush(display_);
        }
        close(to);
    });

    constexpr size_t most = 8 << 20;
    const auto until = Clock::now() + 2s;
    std::string text;
    char piece[4096];
    ssize_t n = -1;
    while(text.size() <= most && Clock::now() < until)
    {
        pollfd p = { ends[0], POLLIN, 0 };
        if(poll(&p, 1, 100) <= 0)
            continue;
        n = ::read(ends[0], piece, sizeof(piece));
        if(n < 0 && errno == EINTR)
            continue;
        if(n <= 0)
            break;
        text.append(piece, n);
    }
    close(ends[0]);
    if(n)
        return {};
    return text;
}
