#pragma once

#include <stdlib.h>
#include <FileMgr.h>

namespace Executor
{
class UpgradeRequiredException : std::runtime_error
{
public:
    UpgradeRequiredException() : std::runtime_error("file metadata representation update required") {}
};

class OpenFile
{
public:
    virtual ~OpenFile() = default;

    virtual size_t getEOF() = 0;
    virtual void setEOF(size_t sz) { throw UpgradeRequiredException(); }
    virtual size_t read(size_t offset, void *p, size_t n) = 0;
    virtual size_t write(size_t offset, void *p, size_t n) { throw UpgradeRequiredException(); }

    /** Returns when the host has it on the disk, or throws. */
    virtual void flush() {}
    /** Throws what the host says only now: on a network a write may fail as late
        as this. The file is closed all the same. Without it, the destructor closes. */
    virtual void close() {}

    /** Whether the host lets this be written to, as it was opened. */
    virtual bool canWrite() const { return true; }
};

class EmptyFork : public OpenFile
{
public:
    virtual size_t getEOF() override { return 0; }
    virtual size_t read(size_t offset, void *p, size_t n) override { return 0; }
};
}
