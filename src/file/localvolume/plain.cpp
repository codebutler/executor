#include "plain.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <cerrno>
#include <iostream>
#include <rsys/macros.h>
#include <rsys/unixio.h>

using namespace Executor;

#if 1
PlainDataFork::PlainDataFork(fs::path path, int8_t permission)
{
    fd = -1;
    if (permission == fsRdWrPerm || permission == fsWrPerm || permission == fsCurPerm
        || permission == fsRdWrShPerm || permission == fsWrDenyPerm)
    {
        fd = open(path.string().c_str(), O_RDWR | O_BINARY, 0644);
        writable = fd != -1;
    }

    if (fd == -1 &&
        (permission == fsCurPerm || permission == fsRdPerm
        || permission == fsRdDenyPerm))
    {
        fd = open(path.string().c_str(), O_RDONLY | O_BINARY, 0644);
    }

    //std::cout << "ACCESSING FILE: " << fd << " = " << path << std::endl;
}

PlainDataFork::PlainDataFork(fs::path path, create_t)
{
    // Never one that is there: it may be newer than what we know of its folder.
    fd = open(path.string().c_str(), O_RDWR | O_CREAT | O_EXCL | O_BINARY, 0644);
    if(fd < 0)
        throwHostError(errno);
    writable = true;
    //std::cout << "CREATING FILE: " << fd << " = " << path << std::endl;
}

PlainDataFork::~PlainDataFork()
{
    if(fd > 0)
        ::close(fd);
    //std::cout << "CLOSING FILE: " << fd << std::endl;
}

void PlainDataFork::close()
{
    if(fd <= 0)
        return;
    int result = ::close(fd);
    fd = -1;
    if(result != 0 && errno != EINTR)
        throwHostError(errno);
}

void PlainDataFork::flush()
{
#if defined(_WIN32)
    int result = _commit(fd);
    if(result != 0 && errno == EBADF)
        return;     // open to read only, so there is nothing to flush
#else
    int result = fsync(fd);
#endif
    // Some file systems have no such thing, and say so.
    if(result != 0 && errno != EINVAL && errno != ENOTSUP && errno != ENOSYS)
        throwHostError(errno);
}

size_t PlainDataFork::getEOF()
{
    if(fd <= 0)
        return -1;
    return lseek(fd, 0, SEEK_END);
}
void PlainDataFork::setEOF(size_t sz)
{
#if defined(_WIN32)
    int result = chsize(fd, sz);
#else
    int result = ftruncate(fd, sz);
#endif
    if(result != 0)
        throwHostError(errno == EINVAL ? EBADF : errno);    // EINVAL: open to read only
}

size_t PlainDataFork::read(size_t offset, void *p, size_t n)
{
    lseek(fd, offset, SEEK_SET);
    auto done = ::read(fd, p, n);
    if(done < 0)
        throw OSErrorException(ioErr);

    return done;
}
size_t PlainDataFork::write(size_t offset, void *p, size_t n)
{
    lseek(fd, offset, SEEK_SET);
    // A full disk writes a part, and says so only when asked for the rest.
    for(size_t all = 0; all < n; )
    {
        auto done = ::write(fd, (const char*)p + all, n - all);
        if(done < 0 && errno == EINTR)
            continue;
        if(done <= 0)
            throwHostError(done < 0 ? errno : ENOSPC);
        all += done;
    }
    return n;
}
#else
PlainDataFork::PlainDataFork(fs::path path, int8_t permission)
    : stream(path, std::ios::binary)
{
    std::cout << "ACCESSING FILE: " << path << std::endl;
}
PlainDataFork::~PlainDataFork()
{
}

size_t PlainDataFork::getEOF()
{
    stream.seekg(0, std::ios::end);
    return stream.tellg();
}
void PlainDataFork::setEOF(size_t sz)
{
    
}
size_t PlainDataFork::read(size_t offset, void *p, size_t n)
{
    stream.seekg(offset);
    stream.read((char*)p, n);
    stream.clear(); // ?
    return stream.gcount();
}
size_t PlainDataFork::write(size_t offset, void *p, size_t n)
{
    stream.seekp(offset);
    stream.write((char*)p, n);
    return n;
}
#endif


std::unique_ptr<OpenFile> PlainFileItem::open(int8_t permission)
{
    return std::make_unique<PlainDataFork>(path_, permission);
}
std::unique_ptr<OpenFile> PlainFileItem::openRF(int8_t permission)
{
    return std::make_unique<EmptyFork>();
}

ItemInfo PlainFileItem::getInfo()
{
    ItemInfo info = FileItem::getInfo();
    info.file.info = {
        "TEXT"_4,
        "ttxt"_4,
        0, // fdFlags
        { 0, 0 }, // fdLocation
        0 // fdFldr
    };
    return info;
}

void PlainFileItem::setInfo(ItemInfo info)
{
    FileItem::setInfo(info);
    if(info.file.info.fdType != "TEXT"_4)
        throw UpgradeRequiredException();
}
