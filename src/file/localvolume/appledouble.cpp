#include "appledouble.h"
#include "plain.h"

#include <algorithm>
#include <cstring>

using namespace Executor;

static fs::path makeADPath(AppleDoubleScheme scheme, const fs::path& p)
{
    switch(scheme)
    {
        case AppleDoubleScheme::percent:
            return p.parent_path() / ("%" + p.filename().string());
        case AppleDoubleScheme::dotunderscore:
            return p.parent_path() / ("._" + p.filename().string());
        default:
            std::abort();
    }
}

bool AppleDoubleItemFactory::isHidden(const fs::directory_entry& e)
{
    if(e.path().filename().string().substr(0,1) == "%")
        return true;
    if(e.path().filename().string().substr(0,2) == "._")
        return true;
    return false;
}

/** Whether the file has the header of an AppleDouble file. */
static bool isAppleDouble(const fs::path& p)
{
    GUEST<uint32_t> magic = 0;
    fs::ifstream(p, std::ios::binary).read((char*)&magic, sizeof(magic));
    return magic == 0x00051607;
}

/** Whether the file is an other part, or what a full disk has left of one. */
static bool isLeftOver(const fs::path& p)
{
    return fs::is_regular_file(p) && (fs::file_size(p) == 0 || isAppleDouble(p));
}

void AppleDoubleItemFactory::clearName(const fs::path& newPath)
{
    for(auto scheme : { AppleDoubleScheme::percent, AppleDoubleScheme::dotunderscore })
    {
        fs::path adpath = makeADPath(scheme, newPath);
        if(!fs::exists(fs::symlink_status(adpath)))
            continue;
        if(isLeftOver(adpath))
            setAside(adpath);
        else if(scheme == AppleDoubleScheme::percent)
            throw OSErrorException(dupFNErr);   // this one could never get a type
    }
}

ItemPtr AppleDoubleItemFactory::createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
    const fs::directory_entry& e, mac_string_view macname)
{
    if(fs::is_regular_file(e.path()))
    {
        for(auto scheme : { AppleDoubleScheme::percent, AppleDoubleScheme::dotunderscore })
        {
            fs::path adpath = makeADPath(scheme, e.path());
            if(fs::is_regular_file(adpath) && isAppleDouble(adpath))
                return std::make_shared<AppleDoubleFileItem>(scheme, itemcache, parID, cnid, e.path(), macname);
        }
    }
    return nullptr;
}

void AppleDoubleItemFactory::createFile(const fs::path& path)
{
    fs::path adpath = makeADPath(AppleDoubleScheme::percent, path);

    PlainDataFork data(path, PlainDataFork::create);
    try
    {
        AppleSingleDoubleFile rsrc(std::make_unique<PlainDataFork>(adpath, PlainDataFork::create),
                                    AppleSingleDoubleFile::create_double);
    }
    catch(...)
    {
        boost::system::error_code ec;
        fs::remove(path, ec);   // it is ours, and empty
        throw;
    }
}

void AppleDoubleItemFactory::addParts(const fs::path& path, const ItemInfo& info)
{
    // Written under a name of its own, which isHidden knows, and only called what
    // it is to be called when it is whole and on the disk.
    fs::path tempPath = path.parent_path() / ("%" + fs::unique_path().string());
    auto temp = std::make_unique<PlainDataFork>(tempPath, PlainDataFork::create);
    try
    {
        ItemInfo wanted = info, written{};
        AppleSingleDoubleFile(std::move(temp), AppleSingleDoubleFile::create_double)
            .write(9, 0, &wanted, sizeof(wanted.file));

        PlainDataFork(tempPath, fsRdWrPerm).flush();

        AppleSingleDoubleFile check(std::make_unique<PlainDataFork>(tempPath, fsRdPerm));
        if(check.getEOF(9) != sizeof(written.file)
            || check.read(9, 0, &written, sizeof(written.file)) != sizeof(written.file)
            || memcmp(&wanted.file, &written.file, sizeof(written.file)) != 0)
            throw OSErrorException(ioErr);

        fs::path adpath = makeADPath(AppleDoubleScheme::percent, path);
        if(fs::is_regular_file(adpath) && fs::file_size(adpath) == 0)
            setAside(adpath);
        renameWithoutReplacing(tempPath, adpath);
    }
    catch(...)
    {
        boost::system::error_code ec;
        fs::remove(tempPath, ec);   // it is ours
        throw;
    }
}

AppleDoubleFileItem::AppleDoubleFileItem(AppleDoubleScheme scheme, ItemCache& itemcache, CNID parID, CNID cnid, fs::path p, mac_string_view name)
    : FileItem(itemcache, parID, cnid, p, name), scheme(scheme)
{
}

std::shared_ptr<AppleSingleDoubleFile> AppleDoubleFileItem::access()
{
    // Everybody who has the file open shares this one, so it is not only for
    // reading because the first of them only reads.
    std::shared_ptr<AppleSingleDoubleFile> p;
    if((p = openedFile.lock()))
        return p;
    else
    {
        fs::path adpath = makeADPath(scheme, path());
        p = std::make_shared<AppleSingleDoubleFile>(std::make_unique<PlainDataFork>(adpath, fsCurPerm));
        openedFile = p;
        return p;
    }
}
std::unique_ptr<OpenFile> AppleDoubleFileItem::open(int8_t permission)
{
    return std::make_unique<PlainDataFork>(path_, permission);
}
std::unique_ptr<OpenFile> AppleDoubleFileItem::openRF(int8_t permission)
{
    return std::make_unique<AppleSingleDoubleFork>(access(), 2, permission);
}

ItemInfo AppleDoubleFileItem::getInfo()
{
    ItemInfo info = FileItem::getInfo();
    access()->read(9, 0, &info, sizeof(info.file));

    return info;
}

void AppleDoubleFileItem::setInfo(ItemInfo info)
{
    FileItem::setInfo(info);
    access()->write(9, 0, &info, sizeof(info.file));
}

void AppleDoubleFileItem::deleteItem()
{
    fs::remove(path());
    fs::path adpath = makeADPath(scheme, path());
    boost::system::error_code ec;
    fs::remove(adpath, ec);
}

void AppleDoubleFileItem::moveItem(const fs::path& newPath, mac_string_view newName)
{
    moveTogether(path(), newPath, {{ makeADPath(scheme, path()), makeADPath(scheme, newPath) }});

    path_ = newPath;
    if(!newName.empty())
        name_ = newName;
}

ItemPtr AppleSingleItemFactory::createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
    const fs::directory_entry& e, mac_string_view macname)
{
    if(!fs::is_regular_file(e.path()))
        return nullptr;
    GUEST<uint64_t> magic = 0;
    fs::ifstream(e.path(), std::ios::binary).read((char*)&magic, 8);

    if(magic == 0x0005160000020000)
        return std::make_shared<AppleSingleFileItem>(itemcache, parID, cnid, e.path(), macname);
    else
        return nullptr;
}

void AppleSingleItemFactory::createFile(const fs::path& path)
{
    AppleSingleDoubleFile rsrc(std::make_unique<PlainDataFork>(path, PlainDataFork::create),
                                AppleSingleDoubleFile::create_single);
}


std::shared_ptr<AppleSingleDoubleFile> AppleSingleFileItem::access()
{
    // Everybody who has the file open shares this one, so it is not only for
    // reading because the first of them only reads.
    std::shared_ptr<AppleSingleDoubleFile> p;
    if((p = openedFile.lock()))
        return p;
    else
    {
        p = std::make_shared<AppleSingleDoubleFile>(std::make_unique<PlainDataFork>(path(), fsCurPerm));
        openedFile = p;
        return p;
    }
}
std::unique_ptr<OpenFile> AppleSingleFileItem::open(int8_t permission)
{
    return std::make_unique<AppleSingleDoubleFork>(access(), 1, permission);
}
std::unique_ptr<OpenFile> AppleSingleFileItem::openRF(int8_t permission)
{
    return std::make_unique<AppleSingleDoubleFork>(access(), 2, permission);
}

ItemInfo AppleSingleFileItem::getInfo()
{
    ItemInfo info = FileItem::getInfo();
    access()->read(9, 0, &info, sizeof(info));

    return info;
}

void AppleSingleFileItem::setInfo(ItemInfo info)
{
    FileItem::setInfo(info);
    access()->write(9, 0, &info, sizeof(info.file));
}

AppleSingleDoubleFile::AppleSingleDoubleFile(std::unique_ptr<OpenFile> aFile)
    : file(std::move(aFile))
{
    //GUEST<uint64_t> magicAndVersion;
    //file->read(0, &magicAndVersion, 8);

    // It may have been cut off by a full disk.
    GUEST<uint16_t> n = 0;
    if(file->read(24, &n, 2) != 2)
        n = 0;
    descriptors.resize(n);
    descriptors.resize(file->read(26, descriptors.data(), sizeof(EntryDescriptor) * n) / sizeof(EntryDescriptor));
    std::sort(descriptors.begin(), descriptors.end(), [](auto& a, auto& b) { return a.offset < b.offset; });
}

AppleSingleDoubleFile::AppleSingleDoubleFile(std::unique_ptr<OpenFile> aFile, create_single_t)
    : file(std::move(aFile))
{
    GUEST<uint64_t> magicAndVersion = 0x0005160000020000;
    file->write(0, &magicAndVersion, 8);
    uint16_t zero = 0;
    file->write(24, &zero, 2);
}

AppleSingleDoubleFile::AppleSingleDoubleFile(std::unique_ptr<OpenFile> aFile, create_double_t)
    : file(std::move(aFile))
{
    GUEST<uint64_t> magicAndVersion = 0x0005160700020000;
    file->write(0, &magicAndVersion, 8);
    uint16_t zero = 0;
    file->write(24, &zero, 2);
}

AppleSingleDoubleFile::~AppleSingleDoubleFile()
{

}

size_t AppleSingleDoubleFile::getEOF(uint32_t entryId)
{
    auto p = findEntry(entryId);
    if(p != descriptors.end())
        return p->length;
    return 0;
}

AppleSingleDoubleFile::EntryDescriptorIterator AppleSingleDoubleFile::findEntry(uint32_t entryId)
{
    return std::find_if(descriptors.begin(), descriptors.end(),
        [entryId](auto& desc) { return desc.entryId == entryId; });
}

/** Makes the file so long that nothing written before `end` needs room any more.
    A disk that is full says so here, before anything in the file has changed. */
void AppleSingleDoubleFile::reserve(size_t end)
{
    size_t old = file->getEOF();
    try
    {
        uint8_t zeros[4096] = {};
        for(size_t at = old; at < end; )
            at += file->write(at, zeros, std::min(sizeof(zeros), end - at));
    }
    catch(...)
    {
        try
        {
            file->setEOF(old);
        }
        catch(...)
        {
        }
        throw;
    }
}

AppleSingleDoubleFile::EntryDescriptorIterator AppleSingleDoubleFile::setEOFCommon(uint32_t entryId, size_t sz, bool allowShrink)
{
    // figure out which entry we are talking about,
    // and insert a new one if necessary
    auto p = findEntry(entryId);
    bool added = false;

    if(p == descriptors.end())
    {
        if(sz == 0)
            return p;
        p = descriptors.insert(p, EntryDescriptor{entryId, 0, 0});
        added = true;
    }
    
    // keep a record of the previous layout
    auto oldDescriptors = descriptors;

    // update EOF for selected entry
    if(allowShrink || p->length < sz)
        p->length = sz;

    // update offsets for entries
    uint32_t offset = 24 + 2 + sizeof(EntryDescriptor) * descriptors.size();
    for(auto& desc : descriptors)
    {
        if(offset > desc.offset)
        {
            desc.offset = offset + 256;
        }
        else if(desc.offset - offset > 512)
        {
            desc.offset = offset + 256; 
        }
        offset = desc.offset + desc.length;
    }

    try
    {
    reserve(offset);

    // shift data around.
    // 
    for(auto src = oldDescriptors.begin(), dst = descriptors.begin();
        dst != descriptors.end(); ++src, ++dst)
    {
        uint32_t dstOffset = dst->offset;
        uint32_t srcOffset = src->offset;        
        if(dstOffset < srcOffset)
        {
            uint32_t n = std::min(dst->length, src->length);

            while(n)
            {
                const uint32_t blockSize = 4096;
                uint32_t n1 = std::min(blockSize, n);
                uint8_t buf[blockSize];
                file->read(srcOffset, buf, n1);
                file->write(dstOffset, buf, n1);
                srcOffset += n1;
                dstOffset += n1;
                n -= n1;
            }
        }
    }

    for(auto src = oldDescriptors.rbegin(), dst = descriptors.rbegin();
        dst != descriptors.rend(); ++src, ++dst)
    {
        uint32_t dstOffset = dst->offset;
        uint32_t srcOffset = src->offset;        
        if(dstOffset > srcOffset)
        {
            uint32_t n = std::min(dst->length, src->length);
            dstOffset += n;
            srcOffset += n;
            while(n)
            {
                const uint32_t blockSize = 4096;
                uint32_t n1 = std::min(blockSize, n);
                uint8_t buf[blockSize];
                srcOffset -= n1;
                dstOffset -= n1;
                file->read(srcOffset, buf, n1);
                file->write(dstOffset, buf, n1);
                n -= n1;
            }
        }
    }

    // update headers
    {
        GUEST<uint16_t> n = descriptors.size();
        file->write(24, &n, 2);
        file->write(26, descriptors.data(), sizeof(EntryDescriptor) * n);
    }
    }
    catch(...)
    {
        // The header still says what it said.
        descriptors = oldDescriptors;
        if(added)
            descriptors.pop_back();
        throw;
    }

    return p;
}

void AppleSingleDoubleFile::setEOF(uint32_t entryId, size_t sz)
{
    setEOFCommon(entryId, sz, true);
}

size_t AppleSingleDoubleFile::read(uint32_t entryId, size_t offset, void *p, size_t n)
{
    auto descIt = findEntry(entryId);
    if(descIt != descriptors.end())
    {
        if(offset >= descIt->length)
            return 0;
        if(offset + n > descIt->length)
            n = descIt->length - offset;
        return file->read(offset + descIt->offset, p, n);
    }
    return 0;
}

size_t AppleSingleDoubleFile::write(uint32_t entryId, size_t offset, void *p, size_t n)
{
    if(n == 0)
        return 0;
    auto descIt = setEOFCommon(entryId, offset + n, false);
    return file->write(descIt->offset + offset, p, n);
}


AppleSingleDoubleFork::AppleSingleDoubleFork(std::shared_ptr<AppleSingleDoubleFile> file, uint32_t entryId, int8_t permission)
    : file(file), entryId(entryId), readOnly(permission == fsRdPerm || permission == fsRdDenyPerm)
{

}

AppleSingleDoubleFork::~AppleSingleDoubleFork()
{
}

size_t AppleSingleDoubleFork::getEOF()
{
    return file->getEOF(entryId);
}
void AppleSingleDoubleFork::setEOF(size_t sz)
{
    if(readOnly)
        throw OSErrorException(wrPermErr);
    file->setEOF(entryId, sz);
}
size_t AppleSingleDoubleFork::read(size_t offset, void *p, size_t n)
{
    return file->read(entryId, offset, p, n);
}
size_t AppleSingleDoubleFork::write(size_t offset, void *p, size_t n)
{
    if(readOnly)
        throw OSErrorException(wrPermErr);
    return file->write(entryId, offset, p, n);
}
