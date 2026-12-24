#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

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

    /* These two are for the program's thread. */
    void copy(std::string text);
    /* None: what is there was copied by the program itself, or is no text. */
    std::optional<std::string> text();

    /* Whether another program has copied text since this was asked last. */
    bool changed();

    /* The last thing the user did, by which the compositor knows that the
     * program may copy. */
    uint32_t serial = 0;

private:
    friend struct ClipboardEvents;

    wl_display *display_;
    wl_data_device_manager *manager_;
    wl_data_device *device_;
    Post post_;

    wl_data_source *source_ = nullptr;
    std::shared_ptr<const std::string> copied_;
    wl_data_offer *fresh_ = nullptr; /* its kinds are being told */
    std::string freshKind_;
    wl_data_offer *offer_ = nullptr;
    std::string kind_;
    std::atomic<bool> readable_ = false;
    bool changed_ = false;

    void set(std::string text);
};

std::string fromMacRoman(const std::string& text);
std::string toMacRoman(const std::string& text);
