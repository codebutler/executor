#include "item.h"
#include "itemcache.h"
#include "kept.h"

#include <OSUtil.h>
#include <cerrno>
#include <cstdio>
#include <iostream>
#include <string>

#ifdef __linux__
#include <fcntl.h>
#endif

using namespace Executor;

void Executor::throwHostError(int hostError)
{
    switch(hostError)
    {
        case ENOSPC:
        case EFBIG:
#ifdef EDQUOT
        case EDQUOT:
#endif
            throw OSErrorException(dskFulErr);
        case EEXIST:
            throw OSErrorException(dupFNErr);
        case EROFS:
            throw OSErrorException(wPrErr);
        case EACCES:
        case EPERM:
        case EBADF:
            throw OSErrorException(wrPermErr);
        case ENAMETOOLONG:
            throw OSErrorException(bdNamErr);
        default:
            throw OSErrorException(ioErr);
    }
}

void Executor::renameWithoutReplacing(const fs::path& from, const fs::path& to)
{
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    if(renameat2(AT_FDCWD, from.string().c_str(), AT_FDCWD, to.string().c_str(), RENAME_NOREPLACE) == 0)
        return;
    if(errno == EEXIST)
        throw OSErrorException(dupFNErr);
    // Not every file system can do it; and what else is wrong is told below.
#endif
    if(fs::exists(fs::symlink_status(to)))
        throw OSErrorException(dupFNErr);
    fs::rename(from, to);
}

void Executor::setAside(const fs::path& part, const fs::path& file)
{
    for(int i = 1; i <= 100; i++)
    {
        const std::string suffix = i == 1 ? "~" : "~" + std::to_string(i);
        fs::path other = part, itsFile = file;
        other += suffix;
        itsFile += suffix;
        if(fs::exists(fs::symlink_status(itsFile)))
            continue;
        try
        {
            renameWithoutReplacing(part, other);
            return;
        }
        catch(const OSErrorException& e)
        {
            if(e.code != dupFNErr)
                throw;
        }
    }
    throw OSErrorException(dupFNErr);
}

void Executor::moveTogether(const fs::path& from, const fs::path& to, const std::vector<FilePart>& parts)
{
    renameWithoutReplacing(from, to);

    std::vector<FilePart> moved = {{ from, to }};
    try
    {
        for(const auto& part : parts)
        {
            // Asked only now: there are hosts where the parts go along by themselves.
            if(!fs::exists(fs::symlink_status(part.from)))
                continue;
            fs::create_directory(part.to.parent_path());
            if(fs::exists(fs::symlink_status(part.to)))
                setAside(part.to, to);
            renameWithoutReplacing(part.from, part.to);
            moved.push_back(part);
        }
    }
    catch(...)
    {
        // Without its other parts a file loses its type and its resources.
        for(auto it = moved.rbegin(); it != moved.rend(); ++it)
        {
            try
            {
                renameWithoutReplacing(it->to, it->from);
            }
            catch(const std::exception& e)
            {
                std::cerr << it->from << " is now " << it->to << ": " << e.what() << std::endl;
            }
        }
        throw;
    }
}

Item::Item(ItemCache& itemcache, CNID parID, CNID cnid, fs::path p, mac_string_view name)
    : itemcache_(itemcache), parID_(parID), cnid_(cnid), path_(std::move(p)), name_(name)
{
}

Item::~Item()
{
    itemcache_.noteItemFreed(cnid_);
}

void Item::deleteItem()
{
    fs::remove(path());
}

void Item::moveItem(const fs::path& newPath, mac_string_view newName)
{
    renameWithoutReplacing(path(), newPath);
    path_ = newPath;
    if(!newName.empty())
        name_ = newName;
}

const int64_t macToUnixEpoch = 86400 * (365 * (1970-1904) + (1970-1904)/4);

ItemInfo Item::getInfo()
{
    ItemInfo info{};
    info.modTime = fs::last_write_time(path()) + macToUnixEpoch;

    return info;
}

void Item::setInfo(ItemInfo info)
{
    auto oldModTime = fs::last_write_time(path()) + macToUnixEpoch;
    if(oldModTime != (int64_t)info.modTime)
        fs::last_write_time(path(), info.modTime - macToUnixEpoch);
}

ItemPtr DirectoryItemFactory::createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
    const fs::directory_entry& e, mac_string_view macname)
{
    if(fs::is_directory(e.path()))
    {
        return std::make_shared<DirectoryItem>(itemcache, parID, cnid, e.path(), macname);
    }
    return nullptr;
}

void DirectoryItem::clearCache()
{
    cache_valid_ = false;
    contents_.clear();
    contents_by_name_.clear();
    files_.clear();
}

void DirectoryItem::populateCache(std::vector<ItemPtr> items)
{
    if(cache_valid_)
        return;

    contents_ = std::move(items);

    for(const ItemPtr& item : contents_)
    {
        mac_string nameUpr = item->name();
        ROMlib_UprString(nameUpr.data(), false, nameUpr.size());

        assert(nameUpr.size());
        [[maybe_unused]] auto inserted = contents_by_name_.emplace(nameUpr, item).second;
        assert(inserted);

        if(!dynamic_cast<DirectoryItem*>(item.get()))
            files_.push_back(item);
    }

    cache_valid_ = true;
}

ItemPtr DirectoryItem::tryResolve(mac_string_view name)
{
    assert(cache_valid_);
    mac_string nameUpr { name };
    ROMlib_UprString(nameUpr.data(), false, nameUpr.size());
    auto it = contents_by_name_.find(nameUpr);
    if(it != contents_by_name_.end())
        return it->second;
    return {};
}

ItemPtr DirectoryItem::tryResolve(fs::path name)
{
    assert(cache_valid_);
    fs::path path = path_ / name;
    for(auto& item : contents_)
        if(item->path() == path)
            return item;
    return {};
}

ItemPtr DirectoryItem::resolve(int index, bool includeDirectories)
{
    assert(cache_valid_);
    const auto& array = includeDirectories ? contents_ : files_;
    if(index >= 1 && index <= array.size())
        return array[index-1];
    throw OSErrorException(fnfErr);
}

void DirectoryItem::deleteItem()
{
    boost::system::error_code ec;
    std::vector<fs::path> ours;
    bool isKept = false;

    // Of a link only the link goes, whatever is in the folder it leads to.
    const bool isLink = fs::is_symlink(fs::symlink_status(path()));

    // Nothing in there goes before it is certain that the folder can go.
    // TODO: individual ItemFactories should provide this info
    fs::directory_iterator it, end;
    if(!isLink)
        it = fs::directory_iterator(path(), ec);
    for(; !ec && it != end; it.increment(ec))
    {
        const fs::path p = it->path();
        if(kept::isOurs(p.filename()))
        {
            // What was deleted from it goes along.
            isKept = true;
            continue;
        }
        if((p.filename() != ".rsrc" && p.filename() != ".finf")
            || fs::symlink_status(p).type() != fs::directory_file || !fs::is_empty(p))
            throw OSErrorException(fBsyErr);
        ours.push_back(p);
    }
    if(!ec)
    {
        for(const auto& p : ours)
            fs::remove(p, ec);
        if(isKept)
        {
            kept::remove(path(), {});
            return;
        }
        fs::remove(path(), ec);
    }

    if(ec)
    {
        if(ec == boost::system::errc::directory_not_empty)
            throw OSErrorException(fBsyErr);
        else
            throw OSErrorException(paramErr);
    }
}
