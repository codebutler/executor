#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

struct wl_callback;
struct wl_data_device;
struct wl_data_device_manager;
struct wl_data_offer;
struct wl_data_source;
struct wl_display;
struct wl_seat;

/* The text both sides copy, as UTF-8. */
class Clipboard
{
public:
    /* Runs something where the connection is used. */
    using Post = std::function<void(std::function<void()>)>;

    Clipboard(wl_display *display, wl_data_device_manager *manager, wl_seat *seat, Post post);
    ~Clipboard();

    /* These are for the program's thread. */

    /* The program copied text. */
    void copy(std::string text);
    /* It emptied its scrap. */
    void emptied();
    /* It put something there that is no text. */
    void putOther() { theirs_ = false; }
    /* Gets what other programs copied. True: it is something new. */
    bool news();
    /* The text another program copied; none: the program's own scrap is newer,
     * or there is no text. */
    std::optional<std::string> text() const { return theirs_ ? known_ : std::nullopt; }

    /* Whether there may be news, since this was asked last. */
    bool changed();

    /* The last thing the user did, by which the compositor knows that the
     * program may copy. */
    uint32_t serial = 0;
    /* A window of the program has the keyboard. */
    bool focused = false;

private:
    friend struct ClipboardEvents;

    wl_display *display_;
    wl_data_device_manager *manager_;
    wl_data_device *device_;
    Post post_;

    /* Every copy is offered with a type of its own too, by which it is known
     * again: a compositor that refuses one need not say so. */
    std::string ownKind_;
    unsigned copies_ = 0;
    wl_data_source *source_ = nullptr;
    wl_callback *taken_ = nullptr; /* answers when the last copy was heard of */
    std::shared_ptr<const std::string> copied_;

    struct Offer
    {
        wl_data_offer *offer = nullptr;
        std::string text; /* the best of the kinds of text it has */
        std::string own; /* which copy of the program's it is */
    };
    Offer fresh_; /* its kinds are being told */
    Offer offer_;
    bool changed_ = false;

    std::atomic<bool> heard_ = false; /* the last copy is on the clipboard */
    std::atomic<bool> hasText_ = false; /* another program's */
    std::atomic<bool> nobodys_ = true; /* no other program has put anything there */

    /* The program's thread's. */
    std::optional<std::string> known_; /* the last text of another program */
    bool theirs_ = false; /* that is newer than the program's scrap */
    std::optional<std::string> unheard_; /* a copy that may have been refused */
    std::optional<std::string> mine_; /* the text in the program's scrap */

    std::string ownKind() const { return ownKind_ + std::to_string(copies_); }
    void set(std::string text);
    std::optional<std::string> read();
};

std::string fromMacRoman(const std::string& text);
std::string toMacRoman(const std::string& text);
