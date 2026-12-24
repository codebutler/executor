#pragma once

#include <wind/hostwindows.h>

#include <functional>
#include <memory>
#include <vector>

struct wl_buffer;
struct wl_callback;
struct wl_compositor;
struct wl_shm;
struct wl_surface;

using Executor::hostwindows::Bounds;

/* A picture in memory that the compositor reads too. */
class Buffer
{
public:
    Buffer(wl_shm *shm, int width, int height);
    ~Buffer();
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    uint32_t *pixels = nullptr;
    wl_buffer *buffer = nullptr;
    const int width, height;
    bool busy = false; /* the compositor still reads it */
};

/* A surface that a new picture is drawn for whenever the last one was shown. */
class Surface
{
public:
    /* Fills in all of a picture; false: it cannot now. */
    using Paint = std::function<bool(uint32_t *pixels)>;

    Surface(wl_compositor *compositor, wl_shm *shm);
    ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    wl_surface *const surface;
    /* Pixels of the screen to one of the picture's. */
    int scale = 1;

    /* What has to be drawn, in the picture's pixels. */
    void touch(const Bounds& part) { touched_.add(part); }
    bool touched() const { return !touched_.empty(); }
    /* The last picture is on the screen, or was dropped. */
    bool rested() const { return !frame_; }

    /* Draws and commits. False: nothing was. */
    bool draw(int width, int height, const Paint& paint);

private:
    wl_shm *shm_;
    std::vector<std::unique_ptr<Buffer>> buffers_;
    std::vector<uint32_t> small_;
    wl_callback *frame_ = nullptr;
    Bounds touched_;

    Buffer *freeBuffer(int width, int height);
};
