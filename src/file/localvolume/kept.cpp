#include "kept.h"
#include "item.h"

#include <cerrno>
#include <chrono>
#include <deque>
#include <iostream>
#include <map>

#include <fcntl.h>
#include <sys/stat.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace Executor;

namespace
{
using Clock = std::chrono::steady_clock;

/** A save has given all files their names within this time. */
constexpr auto shortly = std::chrono::minutes(1);
/** Disk images and the like are not copied for each program that changes them. */
constexpr uint64_t tooLarge = 64 * 1024 * 1024;
/** Left free by a copy beside the room for the file to be written once more. */
constexpr uint64_t spare = 16 * 1024 * 1024;

fs::path list;
std::string prefix;

std::map<std::string, Clock::time_point> made;
/** A file got the name `to`; when a program made it, `from` is empty. */
struct Move { std::string from, to; Clock::time_point when; };
std::deque<Move> moves;

void addMove(const std::string& from, const std::string& to)
{
    const auto now = Clock::now();
    while(!moves.empty() && moves.front().when + shortly < now)
        moves.pop_front();
    moves.push_back({ from, to, now });
}

/** Whether `path` is `folder`, or in it. */
bool isIn(const std::string& path, const std::string& folder)
{
    return path.compare(0, folder.size(), folder) == 0
        && (path.size() == folder.size() || path[folder.size()] == '/');
}

/** Adds an entry to the list, and returns when it is on the disk. */
void tell(const std::vector<std::string>& words)
{
#ifdef _WIN32
    throwHostError(ENOTSUP);
#else
    std::string entry;
    for(const auto& word : words)
        (entry += word) += '\0';
    entry += '\n';

    int fd = ::open(list.string().c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if(fd < 0)
        throwHostError(errno);
    ssize_t done;
    do
        done = ::write(fd, entry.data(), entry.size());
    while(done < 0 && errno == EINTR);
    int error = done < 0 ? errno : size_t(done) < entry.size() ? ENOSPC : 0;
    // (Half an entry would spoil the next one.)
    if(error && done > 0)
        done = ::write(fd, "\0\n", 2);
    if(!error && ::fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP)
        error = errno;
    ::close(fd);
    if(error)
        throwHostError(error);
#endif
}

fs::path makeFolder(const fs::path& path)
{
    for(int i = 0; i < 100; i++)
    {
        fs::path folder = path.parent_path() / (prefix + fs::unique_path("%%%%%%%%%%%%").string());
        boost::system::error_code ec;
        if(fs::create_directory(folder, ec))
        {
            fs::permissions(folder, fs::owner_all, ec);
            return folder;
        }
        if(ec)
            throwHostError(ec.value());
    }
    throwHostError(EEXIST);
}

/** Removes a folder of ours, and those in it. A file that is in there stays, and
    so does the folder: it may be the only one there is. */
void dropFolder(const fs::path& folder)
{
    boost::system::error_code ec;
    std::vector<fs::path> inner;
    for(fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        inner.push_back(it->path());
    for(const auto& p : inner)
        if(fs::is_directory(fs::symlink_status(p)) && fs::is_empty(p, ec))
            fs::remove(p, ec);
    if(fs::is_empty(folder, ec))
        fs::remove(folder, ec);
}

/** Where a part of the file `path` belongs in `folder`. */
fs::path placeIn(const fs::path& folder, const fs::path& path, const fs::path& part)
{
    return folder / part.lexically_relative(path.parent_path());
}

#ifndef _WIN32
class Descriptor
{
public:
    int fd;
    explicit Descriptor(int fd) : fd(fd)
    {
        if(fd < 0)
            throwHostError(errno);
    }
    Descriptor(const Descriptor&) = delete;
    ~Descriptor() { ::close(fd); }
};

/** Copies a file, with its date, and returns when it is on the disk. */
void copyFile(const fs::path& from, const fs::path& to)
{
    Descriptor in(::open(from.string().c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    struct stat st;
    if(::fstat(in.fd, &st) != 0)
        throwHostError(errno);
    Descriptor out(::open(to.string().c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));

    bool shared = false;
#ifdef FICLONE
    shared = ::ioctl(out.fd, FICLONE, in.fd) == 0;
#endif
    if(!shared)
    {
        // The program's own write must not fail for want of the room this takes.
        auto space = fs::space(to.parent_path());
        if(space.available < 2 * uint64_t(st.st_size) + spare)
            throwHostError(ENOSPC);
        std::vector<char> buf(256 * 1024);
        for(;;)
        {
            ssize_t n = ::read(in.fd, buf.data(), buf.size());
            if(n < 0 && errno == EINTR)
                continue;
            if(n < 0)
                throwHostError(errno);
            if(n == 0)
                break;
            for(ssize_t all = 0; all < n; )
            {
                ssize_t done = ::write(out.fd, buf.data() + all, n - all);
                if(done < 0 && errno == EINTR)
                    continue;
                if(done <= 0)
                    throwHostError(done < 0 ? errno : ENOSPC);
                all += done;
            }
        }
    }
#ifdef __APPLE__
    struct timespec times[2] = { st.st_atimespec, st.st_mtimespec };
#else
    struct timespec times[2] = { st.st_atim, st.st_mtim };
#endif
    if(::futimens(out.fd, times) != 0)
        throwHostError(errno);
    if(::fsync(out.fd) != 0 && errno != EINVAL && errno != ENOTSUP)
        throwHostError(errno);
}
#endif

/** The paths the file at `path` had shortly before, the last first. */
std::vector<std::string> formerNames(const fs::path& path)
{
    std::vector<std::string> names;
    std::string now = path.string();
    for(auto it = moves.rbegin(); it != moves.rend(); ++it)
        if(it->to == now)
        {
            // What had the name before is another file.
            if(it->from.empty())
                break;
            names.push_back(it->from);
            now = it->from;
        }
    return names;
}
}

void kept::configure(const std::string& aList, const std::string& aPrefix)
{
    list = aList;
    prefix = aPrefix;
    made.clear();
    moves.clear();
}

bool kept::isOn()
{
    return !list.empty() && !prefix.empty();
}

bool kept::isOurs(const fs::path& name)
{
    return isOn() && name.string().compare(0, prefix.size(), prefix) == 0;
}

void kept::noteMade(const fs::path& path)
{
    if(!isOn())
        return;
    made[path.string()] = Clock::now();
    addMove("", path.string());
}

void kept::noteMoved(const fs::path& from, const fs::path& to)
{
    if(!isOn())
        return;
    const std::string old = from.string(), now = to.string();
    auto moved = [&](const std::string& path) {
        return isIn(path, old) ? now + path.substr(old.size()) : path;
    };

    // What was made at the new place before is no longer there.
    std::map<std::string, Clock::time_point> still;
    for(const auto& [path, when] : made)
        if(isIn(path, old) || !isIn(path, now))
            still[moved(path)] = when;
    made = std::move(still);

    boost::system::error_code ec;
    if(fs::is_directory(fs::symlink_status(to, ec)))
    {
        // With it goes what is in it.
        for(auto& move : moves)
            if(move.to != old && isIn(move.to, old))
            {
                move.from = moved(move.from);
                move.to = moved(move.to);
            }
        try
        {
            tell({ "moved", old, now });
        }
        catch(const std::exception& e)
        {
            std::cerr << "It is not told that " << from << " is " << to << " now: " << e.what() << std::endl;
        }
    }
    addMove(old, now);
}

void kept::remove(const fs::path& path, const std::vector<fs::path>& parts)
{
    const auto now = Clock::now();
    while(!moves.empty() && moves.front().when + shortly < now)
        moves.pop_front();

    const fs::path folder = makeFolder(path);
    auto madeIt = made.find(path.string());
    try
    {
        std::vector<std::string> entry = { "deleted", folder.string(), path.string(),
            madeIt == made.end() ? "" : std::to_string(
                std::chrono::duration_cast<std::chrono::seconds>(now - madeIt->second).count()) };
        for(auto& name : formerNames(path))
            entry.push_back(std::move(name));
        tell(entry);

        std::vector<FilePart> files;
        for(const auto& part : parts)
            files.push_back({ part, placeIn(folder, path, part) });
        moveTogether(path, folder / path.filename(), files);
    }
    catch(const fs::filesystem_error& e)
    {
        dropFolder(folder);
        throwHostError(e.code().value());
    }
    catch(...)
    {
        dropFolder(folder);
        throw;
    }
    if(madeIt != made.end())
        made.erase(madeIt);
}

fs::path kept::copy(const fs::path& path, const std::vector<fs::path>& parts)
{
#ifdef _WIN32
    return {};
#else
    fs::path folder;
    try
    {
        std::vector<fs::path> files = { path };
        for(const auto& part : parts)
            if(fs::is_regular_file(fs::symlink_status(part)))
                files.push_back(part);
        // A link leads to a file elsewhere, whose folder is not ours to write in.
        if(!fs::is_regular_file(fs::symlink_status(path)))
            return {};
        uint64_t size = 0;
        for(const auto& file : files)
            size += fs::file_size(file);
        if(size >= tooLarge)
            return {};

        folder = makeFolder(path);
        tell({ "copied", folder.string(), path.string() });
        for(const auto& file : files)
        {
            const fs::path to = placeIn(folder, path, file);
            const fs::path unfinished = to.parent_path() / (prefix + "part");
            fs::create_directory(to.parent_path());
            copyFile(file, unfinished);
            fs::rename(unfinished, to);
        }
        return folder;
    }
    catch(const std::exception& e)
    {
        std::cerr << "No copy of " << path << " is kept: " << e.what() << std::endl;
    }
    if(!folder.empty())
    {
        // All of it, or nothing.
        boost::system::error_code ec;
        fs::remove_all(folder, ec);
    }
    return {};
#endif
}

void kept::noteClosed(const fs::path& folder, const fs::path& path)
{
    try
    {
        tell({ "closed", folder.string(), path.string() });
    }
    catch(const std::exception& e)
    {
        std::cerr << "It is not told that " << path << " is closed: " << e.what() << std::endl;
    }
}
