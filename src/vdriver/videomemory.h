#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace Executor
{

/* The memory of the screen and of windows that have pixels of their own. On a
 * 64-bit host the emulated processor sees only a few blocks of host memory
 * (see SetupMemoryMapping), and one of them is this. */
class VideoMemory
{
public:
    /* Room before the first and after the last allocation. A bitmap's base
     * address is where the pixel (0, 0) of its coordinates would be, which may
     * be far outside of the pixels it has. */
    static constexpr size_t slop = 32 << 20;
    static constexpr size_t capacity = 224 << 20;

    static VideoMemory& instance();

    /* The one that `p` is in, if any. */
    static VideoMemory *of(const void *p);

    void *base() const { return base_; }
    size_t size() const { return capacity; }

    uint8_t *allocate(size_t size);
    void release(uint8_t *p);

private:
    VideoMemory();

    uint8_t *base_;
    std::mutex mutex_;
    std::map<size_t, size_t> used_; /* size by offset */
};

}
