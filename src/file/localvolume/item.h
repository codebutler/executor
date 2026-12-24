#pragma once

#include <util/macstrings.h>
#include <rsys/filesystem.h>
#include <FileMgr.h>

#include <memory>
#include <map>
#include <vector>

namespace Executor
{
class ItemCache;
class LocalVolume;
class OpenFile;

using CNID = int32_t;

/** Throws what a failed call of the host's is on a Mac. */
[[noreturn]] void throwHostError(int hostError);

/** Renames a file or a folder of the host's. What is called `to` already stays,
    also when no directory listing of ours has it yet: that is dupFNErr. */
void renameWithoutReplacing(const fs::path& from, const fs::path& to);

/** Renames what is left there of a file that is gone, to a name that is free.
    `file` is the one whose part it was: by its new name it may not become the
    part of another file, such as the copy that an editor calls "file~". */
void setAside(const fs::path& part, const fs::path& file);

/** Moves a file and the other files that belong to it, or none of them.
    Never over the file `to`; an old part that is in the way is set aside. */
struct FilePart { fs::path from, to; };
void moveTogether(const fs::path& from, const fs::path& to, const std::vector<FilePart>& parts);

class Item;
class DirectoryItem;
class FileItem;

using ItemPtr = std::shared_ptr<Item>;
using DirectoryItemPtr = std::shared_ptr<DirectoryItem>;
using FileItemPtr = std::shared_ptr<FileItem>;

struct ItemInfo
{
    union {
        struct {
            FInfo info;
            FXInfo xinfo;
        } file;
        struct {
            DInfo info;
            DXInfo xinfo;
        } dir;
    };
    unsigned long modTime;
    unsigned long creationTime;
};

class Item
{
protected:
    ItemCache& itemcache_;
    CNID parID_;
    CNID cnid_;
    fs::path path_;
    mac_string name_;

public:
    Item(ItemCache& itemcache, CNID parID, CNID cnid, fs::path p, mac_string_view name = {});
    virtual ~Item();

    const fs::path& path() const { return path_; }

    CNID parID() const { return parID_; }
    CNID cnid() const { return cnid_; }

    const mac_string& name() const { return name_; }

    virtual void deleteItem();
    virtual void moveItem(const fs::path& newPath, mac_string_view newName);

    /** The other files that belong to it, some of which may not be there. */
    virtual std::vector<fs::path> otherParts() const { return {}; }

    virtual ItemInfo getInfo();
    virtual void setInfo(ItemInfo info);

        // for use by ItemCache only
    void noteItemFlushed() { cnid_ = -1; }
    void noteFolderMoved(const fs::path& newPath) { path_ = newPath; }
};


class ItemFactory
{
public:
    virtual ~ItemFactory() = default;

    virtual bool isHidden(const fs::directory_entry& e) { return false; }
    virtual ItemPtr createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
        const fs::directory_entry& e, mac_string_view macname) = 0;

    /** Before a file is made at `newPath`, or gets that name: other parts that are
        left there of a file that is gone are not the new file's, and are set aside.
        Throws when a file of the user's is only called like such a part. */
    virtual void clearName(const fs::path& newPath) {}
    virtual void createFile(const fs::path& newPath)
        { throw std::logic_error("createFile unimplemented"); }

    /** Gives a file that has only data the place for a type and for resources.
        The file itself is neither moved nor copied, so nothing that goes wrong
        here can harm it: then it is what it was. */
    virtual void addParts(const fs::path& path, const ItemInfo& info)
        { throw std::logic_error("addParts unimplemented"); }
};


class DirectoryItemFactory : public ItemFactory
{
public:
    virtual ItemPtr createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
        const fs::directory_entry& e, mac_string_view macname) override;
};

class DirectoryItem : public Item
{
    std::vector<ItemPtr>    contents_;
    std::vector<ItemPtr>    files_;
    std::map<mac_string, ItemPtr> contents_by_name_;
    bool    cache_valid_ = false;

    friend class ItemCache;
    void clearCache();
    void populateCache(std::vector<ItemPtr> items);
    bool isCached() const { return cache_valid_; }
public:
    using Item::Item;

    ItemPtr tryResolve(mac_string_view name);
    ItemPtr tryResolve(fs::path name);
    ItemPtr resolve(int index, bool includeDirectories);

    long dirID() const { return cnid(); }

    int countItems() { return contents_.size(); }

    virtual void deleteItem();
};

class FileItem : public Item
{
    friend class Executor::LocalVolume;
    short dataWriteAccessRefNum = -1;
    short resWriteAccessRefNum = -1;

    /** Whether it was written to since the last time nobody had it open to write,
        and the folder with a copy of what it was before (see kept.h). */
    bool changed = false;
    fs::path copyFolder;

public:
    using Item::Item;

    virtual std::unique_ptr<OpenFile> open(int8_t permission) = 0;
    virtual std::unique_ptr<OpenFile> openRF(int8_t permission) = 0;
};

}
