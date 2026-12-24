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
     * be far outside of the pixels it has. The processor sees no more than
     * 256 MB of a block. */
    static constexpr size_t slop = 32 << 20;
    static constexpr size_t capacity = 255 << 20;

    static VideoMemory& instance();

    /* The one that `p` is in, if any. */
    static VideoMemory *of(const void *p);

    /* Whether a bitmap may have this base address. */
    bool reaches(uintptr_t address) const
    {
        return !base_ || address - (uintptr_t)base_ < capacity;
    }
    /* The base address of one that cannot have its own. With rows of
     * `nowhereRowBytes`, all of its coordinates are in the room before the first
     * allocation, where nothing is. */
    uint8_t *nowhere() const { return base_ + slop / 2; }
    static constexpr int nowhereRowBytes = 4;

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
