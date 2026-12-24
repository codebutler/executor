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
            setAside(adpath, newPath);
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
            setAside(adpath, path);
        // Who may not read the file may not read its resources either.
        boost::system::error_code ec;
        fs::permissions(tempPath,
            (fs::status(path).permissions() & fs::perms(0666)) | fs::owner_read | fs::owner_write, ec);
        renameWithoutReplacing(tempPath, adpath);
    }
    catch(...)
    {
        boost::system::error_code ec;
        fs::remove(tempPath, ec);   // it is ours
        throw;
    }
}

/** Everybody who has the file open shares it: the last one closes it, and hears
    what the host has to say then. */
static void letGo(std::shared_ptr<AppleSingleDoubleFile> file)
{
    if(file.use_count() == 1)
        file->close();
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
    auto file = access();
    file->write(9, 0, &info, sizeof(info.file));
    letGo(std::move(file));
}

void AppleDoubleFileItem::deleteItem()
{
    fs::remove(path());
    fs::path adpath = makeADPath(scheme, path());
    boost::system::error_code ec;
    fs::remove(adpath, ec);
}

std::vector<fs::path> AppleDoubleFileItem::otherParts() const
{
    return { makeADPath(scheme, path()) };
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
    auto file = access();
    file->write(9, 0, &info, sizeof(info.file));
    letGo(std::move(file));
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

/** The entries are where `wanted` says from now on, or, when it throws, where they were. */
void AppleSingleDoubleFile::writeHeader(const std::vector<EntryDescriptor>& wanted)
{
    auto write = [this](const std::vector<EntryDescriptor>& entries) {
        GUEST<uint16_t> n = entries.size();
        std::vector<uint8_t> bytes(sizeof(n) + sizeof(EntryDescriptor) * entries.size());
        memcpy(bytes.data(), &n, sizeof(n));
        if(!entries.empty())
            memcpy(bytes.data() + sizeof(n), entries.data(), bytes.size() - sizeof(n));
        file->write(24, bytes.data(), bytes.size());
    };
    try
    {
        write(wanted);
    }
    catch(...)
    {
        try
        {
            write(descriptors);
        }
        catch(...)
        {
        }
        throw;
    }
    descriptors = wanted;
}

/** Gives an entry another length. Nothing the file still needs is written over: an
    entry without the room where it is gets copied to where nothing lies, and only
    when that is on the disk does the header say so. What fails before leaves the
    file as it was. The old place is free then, for the next one that needs it. */
AppleSingleDoubleFile::EntryDescriptorIterator AppleSingleDoubleFile::setEOFCommon(uint32_t entryId, size_t sz, bool allowShrink)
{
    auto p = findEntry(entryId);
    const bool added = p == descriptors.end();
    const size_t before = added ? 0 : uint32_t(p->length);
    if(sz == before || (sz < before && !allowShrink))
        return p;
    const size_t index = p - descriptors.begin();

    struct Extent { uint64_t begin, end; };
    struct Move { uint64_t from, to, length; };
    std::vector<Extent> taken;
    std::vector<Move> moves;
    for(const auto& desc : descriptors)
    {
        const uint64_t begin = uint32_t(desc.offset);
        if(uint32_t(desc.length))
            taken.push_back({ begin, begin + uint32_t(desc.length) });
    }

    auto wanted = descriptors;
    if(added)
        wanted.push_back(EntryDescriptor{entryId, 0, 0});
    const uint64_t headerEnd = 24 + 2 + sizeof(EntryDescriptor) * wanted.size();
    const uint64_t first = headerEnd + 256;     // the header may get longer

    auto isFree = [&](uint64_t begin, uint64_t end) {
        return std::none_of(taken.begin(), taken.end(),
            [=](const Extent& e) { return begin < e.end && e.begin < end; });
    };
    auto findRoom = [&](uint64_t length) {
        std::vector<uint64_t> places = { first };
        for(const auto& e : taken)
            if(e.end > first)
                places.push_back(e.end);
        std::sort(places.begin(), places.end());
        // Behind the last one there is always room.
        return *std::find_if(places.begin(), places.end(),
            [&](uint64_t place) { return isFree(place, place + length); });
    };

    uint64_t end = 0;
    for(size_t i = 0; i < wanted.size(); i++)
    {
        const uint64_t offset = uint32_t(wanted[i].offset), oldLength = uint32_t(wanted[i].length);
        const uint64_t length = i == index ? sz : oldLength;

        if(length > 0xFFFFFFFF)
            throw OSErrorException(dskFulErr);
        wanted[i].length = uint32_t(length);
        if(length == 0)
            continue;
        if(offset >= headerEnd && oldLength
            && (length <= oldLength || isFree(offset + oldLength, offset + length)))
        {
            if(length > oldLength)
            {
                taken.push_back({ offset + oldLength, offset + length });
                end = std::max(end, offset + length);
            }
            continue;
        }

        const uint64_t place = findRoom(length);
        if(place + length > 0xFFFFFFFF)
            throw OSErrorException(dskFulErr);
        taken.push_back({ place, place + length });
        end = std::max(end, place + length);
        if(oldLength)
            moves.push_back({ offset, place, std::min(oldLength, length) });
        wanted[i].offset = uint32_t(place);
    }

    reserve(end);

    for(const auto& move : moves)
    {
        uint8_t buf[4096];
        for(uint64_t done = 0; done < move.length; )
        {
            size_t n = file->read(move.from + done, buf, std::min<uint64_t>(sizeof(buf), move.length - done));
            if(n == 0)
                break;      // the file was cut off before
            file->write(move.to + done, buf, n);
            done += n;
        }
    }
    if(!moves.empty())
    {
        file->flush();
        if(added)
        {
            // What lay where the header gets longer is needed until this says otherwise.
            writeHeader({ wanted.begin(), wanted.end() - 1 });
            file->flush();
        }
    }
    writeHeader(wanted);
    if(!moves.empty())
        file->flush();      // before something new gets the old places

    if(sz < before)
    {
        uint64_t last = headerEnd;
        for(const auto& desc : descriptors)
            last = std::max<uint64_t>(last, uint64_t(uint32_t(desc.offset)) + uint32_t(desc.length));
        try
        {
            if(last < file->getEOF())
            {
                file->flush();
                file->setEOF(last);
            }
        }
        catch(...)
        {
            // Then the file is longer than it needs to be.
        }
    }

    return descriptors.begin() + index;
}

void AppleSingleDoubleFile::flush()
{
    file->flush();
}

void AppleSingleDoubleFile::close()
{
    file->close();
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

void AppleSingleDoubleFork::flush()
{
    file->flush();
}

void AppleSingleDoubleFork::close()
{
    letGo(std::move(file));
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
