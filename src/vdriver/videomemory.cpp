#include <vdriver/videomemory.h>

#include <new>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#define USE_VIDEO_MEMORY_BLOCK (UINTPTR_MAX > 0xFFFFFFFFu)
#else
#define USE_VIDEO_MEMORY_BLOCK 0
#endif

using namespace Executor;

VideoMemory& VideoMemory::instance()
{
    /* Never destroyed: a screen that is a static object itself gives its pixels
     * back while the program ends. */
    static VideoMemory& memory = *new VideoMemory;
    return memory;
}

VideoMemory::VideoMemory()
    : base_(nullptr)
{
#if USE_VIDEO_MEMORY_BLOCK
    void *p = mmap(nullptr, capacity, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if(p == MAP_FAILED)
        throw std::bad_alloc();
    base_ = static_cast<uint8_t *>(p);
#endif
}

VideoMemory *VideoMemory::of(const void *p)
{
    VideoMemory& memory = instance();
    auto offset = (uintptr_t)p - (uintptr_t)memory.base_;
    return memory.base_ && offset < capacity ? &memory : nullptr;
}

uint8_t *VideoMemory::allocate(size_t size)
{
    if(!base_)
        return new uint8_t[size];

#if USE_VIDEO_MEMORY_BLOCK
    static const size_t page = sysconf(_SC_PAGESIZE);
#else
    constexpr size_t page = 4096;
#endif
    size = (size + page - 1) & ~(page - 1);

    std::lock_guard lk(mutex_);
    size_t at = slop;
    for(const auto& [offset, length] : used_)
    {
        if(at + size <= offset)
            break;
        at = offset + length;
    }
    if(at + size > capacity - slop)
        throw std::bad_alloc();
    used_.emplace(at, size);
    return base_ + at;
}

void VideoMemory::release(uint8_t *p)
{
    if(!base_)
    {
        delete[] p;
        return;
    }
    if(!p)
        return;

    std::lock_guard lk(mutex_);
    auto it = used_.find(p - base_);
    if(it == used_.end())
        return;
#if USE_VIDEO_MEMORY_BLOCK
    madvise(p, it->second, MADV_DONTNEED);
#endif
    used_.erase(it);
}
