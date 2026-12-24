#include "surface.h"

#include <wayland-client.h>

#include <algorithm>
#include <new>
#include <sys/mman.h>
#include <unistd.h>

static const wl_buffer_listener bufferListener = {
    [](void *data, wl_buffer *) { static_cast<Buffer *>(data)->busy = false; }
};

Buffer::Buffer(wl_shm *shm, int width, int height)
    : width(width), height(height)
{
    const int row = width * 4, size = row * height;
    int file = memfd_create("window", MFD_CLOEXEC);
    if(file < 0 || ftruncate(file, size) < 0)
        throw std::bad_alloc();
    void *memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
    if(memory == MAP_FAILED)
    {
        close(file);
        throw std::bad_alloc();
    }
    pixels = static_cast<uint32_t *>(memory);
    wl_shm_pool *pool = wl_shm_create_pool(shm, file, size);
    buffer = wl_shm_pool_create_buffer(pool, 0, width, height, row, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(file);
    wl_buffer_add_listener(buffer, &bufferListener, this);
}

Buffer::~Buffer()
{
    wl_buffer_destroy(buffer);
    munmap(pixels, (size_t)width * height * 4);
}

static void setScale(void *data, int scale)
{
    auto surface = static_cast<Surface *>(data);
    if(scale > 0 && scale != surface->scale)
    {
        surface->scale = scale;
        surface->touch({ 0, 0, 1, 1 });
    }
}

static const wl_surface_listener surfaceListener = {
    [](void *, wl_surface *, wl_output *) {},
    [](void *, wl_surface *, wl_output *) {},
    [](void *data, wl_surface *, int32_t scale) { setScale(data, scale); },
    [](void *, wl_surface *, uint32_t) {}
};

Surface::Surface(wl_compositor *compositor, wl_shm *shm)
    : surface(wl_compositor_create_surface(compositor)), shm_(shm)
{
    wl_surface_add_listener(surface, &surfaceListener, this);
}

Surface::~Surface()
{
    if(frame_)
        wl_callback_destroy(frame_);
    wl_surface_destroy(surface);
}

Buffer *Surface::freeBuffer(int width, int height)
{
    buffers_.erase(std::remove_if(buffers_.begin(), buffers_.end(), [=](const auto& b) {
        return !b->busy && (b->width != width || b->height != height);
    }), buffers_.end());
    for(const auto& b : buffers_)
        if(!b->busy)
            return b.get();
    if(buffers_.size() >= 4)
        return nullptr;
    buffers_.push_back(std::make_unique<Buffer>(shm_, width, height));
    return buffers_.back().get();
}

bool Surface::draw(int width, int height, const Paint& paint)
{
    if(width <= 0 || height <= 0)
        return false;
    Buffer *to = freeBuffer(width * scale, height * scale);
    if(!to)
        return false;

    if(scale == 1)
    {
        if(!paint(to->pixels))
            return false;
    }
    else
    {
        small_.resize((size_t)width * height);
        if(!paint(small_.data()))
            return false;
        const uint32_t *from = small_.data();
        for(int y = 0; y < height; y++, from += width)
        {
            uint32_t *row = to->pixels + (size_t)y * scale * to->width, *at = row;
            for(int x = 0; x < width; x++, at += scale)
                std::fill(at, at + scale, from[x]);
            for(int i = 1; i < scale; i++)
                std::copy(row, row + to->width, row + (size_t)i * to->width);
        }
    }

    static const wl_callback_listener frameListener = {
        [](void *data, wl_callback *callback, uint32_t) {
            wl_callback_destroy(callback);
            static_cast<Surface *>(data)->frame_ = nullptr;
        }
    };
    if(!frame_)
    {
        frame_ = wl_surface_frame(surface);
        wl_callback_add_listener(frame_, &frameListener, this);
    }
    wl_surface_set_buffer_scale(surface, scale);
    wl_surface_attach(surface, to->buffer, 0, 0);
    /* What was touched is not told apart from the rest: every picture is new. */
    wl_surface_damage_buffer(surface, 0, 0, to->width, to->height);
    wl_surface_commit(surface);
    to->busy = true;
    touched_ = {};
    return true;
}
