#include "basilisk.h"
#include "plain.h"

using namespace Executor;

bool BasiliskItemFactory::isHidden(const fs::directory_entry& e)
{
    if(e.path().filename().string() == ".rsrc")
        return true;
    else if(e.path().filename().string() == ".finf")
        return true;
    return false;
}


ItemPtr BasiliskItemFactory::createItemForDirEntry(ItemCache& itemcache, CNID parID, CNID cnid,
    const fs::directory_entry& e, mac_string_view macname)
{
    if(fs::is_regular_file(e.path()))
    {
        fs::path rsrc = e.path().parent_path() / ".rsrc" / e.path().filename();
        fs::path finf = e.path().parent_path() / ".finf" / e.path().filename();
        
        if(fs::is_regular_file(rsrc) || fs::is_regular_file(finf))
            return std::make_shared<BasiliskFileItem>(itemcache, parID, cnid, e.path(), macname);
    }
    return nullptr;
}

void BasiliskItemFactory::clearName(const fs::path& newPath)
{
    for(const char *folder : { ".rsrc", ".finf" })
    {
        fs::path part = newPath.parent_path() / folder / newPath.filename();
        if(fs::exists(fs::symlink_status(part)))
            setAside(part, newPath);
    }
}

void BasiliskItemFactory::createFile(const fs::path& newPath)
{
    fs::path parentPath = newPath.parent_path();
    fs::path fn = newPath.filename();

    fs::ofstream(parentPath / fn);

    fs::create_directory(parentPath / ".rsrc");
    fs::create_directory(parentPath / ".finf");

    fs::ofstream(parentPath / ".rsrc" / fn, std::ios::binary);
    FInfo info = {};
    fs::ofstream(parentPath / ".finf" / fn, std::ios::binary).write((char*)&info, sizeof(info));
}

namespace
{
/** One of the parts beside the file. It is made when something is written to it. */
class BasiliskPart : public OpenFile
{
    fs::path path;
    int8_t permission;
    std::unique_ptr<PlainDataFork> file;

    bool readOnly() const { return permission == fsRdPerm || permission == fsRdDenyPerm; }

    PlainDataFork& toWrite()
    {
        if(!file)
        {
            if(readOnly())
                throw OSErrorException(wrPermErr);
            fs::create_directory(path.parent_path());
            file = std::make_unique<PlainDataFork>(path, PlainDataFork::create);
        }
        return *file;
    }
public:
    BasiliskPart(fs::path aPath, int8_t permission)
        : path(std::move(aPath)), permission(permission)
    {
        if(fs::exists(path))
            file = std::make_unique<PlainDataFork>(path, permission);
    }

    virtual size_t getEOF() override { return file ? file->getEOF() : 0; }
    virtual void setEOF(size_t sz) override
    {
        if(file || sz)
            toWrite().setEOF(sz);
    }
    virtual size_t read(size_t offset, void *p, size_t n) override
        { return file ? file->read(offset, p, n) : 0; }
    virtual size_t write(size_t offset, void *p, size_t n) override
        { return toWrite().write(offset, p, n); }
    virtual void flush() override { if(file) file->flush(); }
    virtual void close() override { if(file) file->close(); }
    virtual bool canWrite() const override { return file ? file->canWrite() : !readOnly(); }
};
}

std::unique_ptr<OpenFile> BasiliskFileItem::open(int8_t permission)
{
    return std::make_unique<PlainDataFork>(path_, permission);
}
std::unique_ptr<OpenFile> BasiliskFileItem::openRF(int8_t permission)
{
    fs::path rsrc = path().parent_path() / ".rsrc" / path().filename();
    return std::make_unique<BasiliskPart>(rsrc, permission);
}

ItemInfo BasiliskFileItem::getInfo()
{
    fs::path finf = path().parent_path() / ".finf" / path().filename();

    ItemInfo info = FileItem::getInfo();
    fs::ifstream(finf, std::ios::binary).read((char*)&info, sizeof(info.file));

    return info;
}

void BasiliskFileItem::setInfo(ItemInfo info)
{
    fs::path finf = path().parent_path() / ".finf" / path().filename();

    FileItem::setInfo(info);
    BasiliskPart part(finf, fsRdWrPerm);
    part.write(0, &info, sizeof(info.file));
    part.close();
}

void BasiliskFileItem::deleteItem()
{
    fs::remove(path());
    fs::path rsrc = path().parent_path() / ".rsrc" / path().filename();
    fs::path finf = path().parent_path() / ".finf" / path().filename();
    boost::system::error_code ec;
    fs::remove(rsrc, ec);
    fs::remove(finf, ec);
}

std::vector<fs::path> BasiliskFileItem::otherParts() const
{
    const fs::path folder = path().parent_path(), name = path().filename();
    return { folder / ".rsrc" / name, folder / ".finf" / name };
}

void BasiliskFileItem::moveItem(const fs::path& newPath, mac_string_view newName)
{
    fs::path rsrcOld = path().parent_path() / ".rsrc" / path().filename();
    fs::path finfOld = path().parent_path() / ".finf" / path().filename();
    fs::path rsrcNew = newPath.parent_path() / ".rsrc" / newPath.filename();
    fs::path finfNew = newPath.parent_path() / ".finf" / newPath.filename();

    moveTogether(path(), newPath, {{ rsrcOld, rsrcNew }, { finfOld, finfNew }});

    path_ = newPath;
    if(!newName.empty())
        name_ = newName;
}
