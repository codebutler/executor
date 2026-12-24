#include "gtest/gtest.h"

#include <file/file.h>
#include <file/localvolume/kept.h>
#include <MemoryMgr.h>
#include <ResourceMgr.h>
#include <util/macstrings.h>

#include "compat.h"

#include <boost/filesystem/fstream.hpp>
#include <algorithm>
#include <iterator>
#include <optional>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

using namespace Executor;

TEST(FilesInternal, pathToFSSpec)
{
    auto path = fs::current_path();

    std::string macpath;
    if(path.root_name().empty())
        macpath = "vol" + path.string();
    else
    {
        macpath = path.root_name().string();
        if(macpath.back() == ':')
            macpath.pop_back();
        macpath += "/" + path.relative_path().string();
    }

    for(char& c : macpath)
    {
        if(c == ':')
            c = '/';
        else if(c == '/')
            c = ':';
#ifdef _WIN32
        else if(c == '\\')
            c = ':';
#endif
    }
    std::cout << macpath;

    auto native = nativePathToFSSpec(path);
    auto mac = cmdlinePathToFSSpec(macpath);

    ASSERT_EQ(true, native.has_value());
    ASSERT_EQ(true, mac.has_value());

    EXPECT_EQ(mac->vRefNum, native->vRefNum);
    EXPECT_EQ(mac->parID, native->parID);
    EXPECT_EQ(toUnicode(mac->name), toUnicode(native->name));
}

namespace
{
/** A folder of the host's with a file "first" in it, which the Mac has looked at:
    it knows what is in there, and does not look again for a while. */
class HostFolder : public testing::Test
{
protected:
    fs::path dir;
    std::optional<FSSpec> spec;

    void SetUp() override
    {
        const fs::path name = fs::unique_path("temptest-%%%%-%%%%-%%%%-%%%%");
        dir = fs::current_path() / name;
        // The Mac makes it: a folder made behind its back it would not see for a while.
        auto parent = nativePathToFSSpec(fs::current_path());
        ASSERT_TRUE(parent.has_value());
        Str255 path;
        const std::string text = ":" + std::string((const char *)&parent->name[1], parent->name[0])
            + ":" + name.string();
        ASSERT_LT(text.size(), sizeof(path));
        path[0] = text.size();
        memcpy(path + 1, text.data(), text.size());
        spec = parent;
        ASSERT_EQ(noErr, createDir(path));
        ASSERT_TRUE(fs::is_directory(dir));
        write("first", "one");
        look();
    }
    void TearDown() override { fs::remove_all(dir); }

    void look()
    {
        spec = nativePathToFSSpec(dir / "first");
        ASSERT_TRUE(spec.has_value());
        EXPECT_EQ(noErr, info(PSTR("first"), false));
    }

    void write(const char* name, const std::string& text)
    {
        fs::ofstream(dir / name, std::ios::binary) << text;
    }
    std::string read(const char* name)
    {
        fs::ifstream in(dir / name, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }
    size_t count() { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); }

    HParamBlockRec block(StringPtr name)
    {
        HParamBlockRec pb;
        memset(&pb, 0, sizeof(pb));
        pb.ioParam.ioCompletion = nullptr;
        pb.ioParam.ioVRefNum = spec->vRefNum;
        pb.ioParam.ioNamePtr = name;
        pb.fileParam.ioDirID = spec->parID;
        return pb;
    }
    OSErr info(StringPtr name, bool makesAProgram)
    {
        auto pb = block(name);
        if(OSErr err = PBHGetFInfo(&pb, false))
            return err;
        if(!makesAProgram)
            return noErr;
        pb.fileParam.ioFlFndrInfo.fdType = "APPL"_4;
        pb.fileParam.ioDirID = spec->parID;
        return PBHSetFInfo(&pb, false);
    }
    OSErr create(StringPtr name)
    {
        auto pb = block(name);
        return PBHCreate(&pb, false);
    }
    OSErr createDir(StringPtr name)
    {
        auto pb = block(name);
        return PBDirCreate(&pb, false);
    }
    OSErr remove(StringPtr name)
    {
        auto pb = block(name);
        return PBHDelete(&pb, false);
    }
    INTEGER open(StringPtr name, bool resources)
    {
        auto pb = block(name);
        pb.ioParam.ioPermssn = fsRdWrPerm;
        EXPECT_EQ(noErr, resources ? PBHOpenRF(&pb, false) : PBHOpen(&pb, false));
        return pb.ioParam.ioRefNum;
    }
    ParamBlockRec access(INTEGER refNum, INTEGER mode, Ptr buffer, LONGINT n)
    {
        ParamBlockRec pb;
        memset(&pb, 0, sizeof(pb));
        pb.ioParam.ioRefNum = refNum;
        pb.ioParam.ioPosMode = mode;
        pb.ioParam.ioBuffer = buffer;
        pb.ioParam.ioReqCount = n;
        return pb;
    }
    OSErr append(INTEGER refNum, char c, LONGINT n)
    {
        Ptr buffer = NewPtr(n);
        memset(buffer, c, n);
        auto pb = access(refNum, fsFromLEOF, buffer, n);
        OSErr err = PBWrite(&pb, false);
        DisposePtr(buffer);
        return err;
    }
    std::string contents(INTEGER refNum)
    {
        const LONGINT most = 200000;
        Ptr buffer = NewPtr(most);
        auto pb = access(refNum, fsFromStart, buffer, most);
        EXPECT_EQ(eofErr, PBRead(&pb, false));
        std::string all((const char *)buffer, (LONGINT)pb.ioParam.ioActCount);
        DisposePtr(buffer);
        return all;
    }
    OSErr close(INTEGER refNum)
    {
        auto pb = access(refNum, 0, nullptr, 0);
        return PBClose(&pb, false);
    }
    OSErr rename(StringPtr name, StringPtr to)
    {
        auto pb = block(name);
        pb.ioParam.ioMisc = guest_cast<LONGINT>(to);
        return PBHRename(&pb, false);
    }
};
}

TEST_F(HostFolder, createKeepsAFileThatCameMeanwhile)
{
    write("second", "mine");
    EXPECT_EQ(dupFNErr, create(PSTR("second")));
    EXPECT_EQ("mine", read("second"));
}

TEST_F(HostFolder, renameKeepsAFileThatCameMeanwhile)
{
    write("second", "mine");
    EXPECT_EQ(dupFNErr, rename(PSTR("first"), PSTR("second")));
    EXPECT_EQ("mine", read("second"));
    EXPECT_EQ("one", read("first"));

    EXPECT_EQ(noErr, rename(PSTR("first"), PSTR("third")));
    EXPECT_EQ("one", read("third"));
}

TEST_F(HostFolder, aFolderThatStaysKeepsWhatIsInIt)
{
    ASSERT_EQ(noErr, createDir(PSTR("sub")));
    write("sub/.rsrc", "mine");
    EXPECT_EQ(fBsyErr, remove(PSTR("sub")));
    EXPECT_EQ("mine", read("sub/.rsrc"));

    fs::remove(dir / "sub" / ".rsrc");
    fs::create_directory(dir / "sub" / ".rsrc");
    write("sub/other", "mine too");
    EXPECT_EQ(fBsyErr, remove(PSTR("sub")));
    EXPECT_TRUE(fs::exists(dir / "sub" / ".rsrc"));

#ifndef _WIN32
    // Of a link to it only the link goes.
    fs::create_symlink(dir / "sub", dir / "link");
    ASSERT_EQ(noErr, create(PSTR("again")));
    EXPECT_EQ(noErr, remove(PSTR("link")));
    EXPECT_FALSE(fs::exists(fs::symlink_status(dir / "link")));
    EXPECT_EQ("mine too", read("sub/other"));
#endif

    fs::remove(dir / "sub" / "other");
    EXPECT_EQ(noErr, remove(PSTR("sub")));
    EXPECT_FALSE(fs::exists(dir / "sub"));
}

// The parts of an AppleSingle file grow in turns, so that each is in the other's way.
TEST_F(HostFolder, partsThatShareAFileStayWhole)
{
    write("first", std::string("\0\x05\x16\0\0\2\0\0", 8) + std::string(18, '\0'));
    fs::rename(dir / "first", dir / "single");
    // Its kind is known from the time the folder is read: this makes the Mac read it again.
    ASSERT_EQ(noErr, create(PSTR("again")));

    std::string data, resources;
    INTEGER dataFork = open(PSTR("single"), false), resFork = open(PSTR("single"), true);
    for(int i = 0; i < 12; i++)
    {
        const char c = 'a' + i, r = 'A' + i;
        const int n = 3000 + 700 * i, m = 5000 - 300 * i;
        ASSERT_EQ(noErr, append(dataFork, c, n));
        ASSERT_EQ(noErr, append(resFork, r, m));
        data.append(n, c);
        resources.append(m, r);
        ASSERT_EQ(data, contents(dataFork));
        ASSERT_EQ(resources, contents(resFork));
    }
    EXPECT_EQ(noErr, close(dataFork));
    EXPECT_EQ(noErr, close(resFork));

    // What the file itself says, and not only what was remembered of it.
    dataFork = open(PSTR("single"), false);
    resFork = open(PSTR("single"), true);
    EXPECT_EQ(data, contents(dataFork));
    EXPECT_EQ(resources, contents(resFork));
    EXPECT_EQ(noErr, close(dataFork));
    EXPECT_EQ(noErr, close(resFork));
}

#ifndef __APPLE__
TEST_F(HostFolder, whatIsSetAsideDoesNotGoToAnotherFile)
{
    EXPECT_EQ(noErr, info(PSTR("first"), true));
    const std::string part = read("%first");
    fs::rename(dir / "%first", dir / "%second");
    write("second~", "mine");
    EXPECT_EQ(noErr, create(PSTR("second")));
    EXPECT_EQ(part, read("%second~2"));
    EXPECT_FALSE(fs::exists(dir / "%second~"));
    EXPECT_EQ("mine", read("second~"));
}

TEST_F(HostFolder, aFileKeepsItsOtherPart)
{
    EXPECT_EQ(noErr, info(PSTR("first"), true));
    const std::string part = read("%first");
    EXPECT_NE("", part);
    EXPECT_EQ("one", read("first"));

    EXPECT_EQ(noErr, rename(PSTR("first"), PSTR("third")));
    EXPECT_EQ(part, read("%third"));
    EXPECT_FALSE(fs::exists(dir / "%first"));

    // What is left there of a file that is gone is not the new file's.
    fs::rename(dir / "%third", dir / "%fourth");
    EXPECT_EQ(noErr, create(PSTR("fourth")));
    EXPECT_EQ(part, read("%fourth~"));
    EXPECT_FALSE(fs::exists(dir / "%fourth"));

    fs::rename(dir / "%fourth~", dir / "%fifth");
    EXPECT_EQ(noErr, rename(PSTR("fourth"), PSTR("fifth")));
    EXPECT_EQ(part, read("%fifth~"));
    EXPECT_FALSE(fs::exists(dir / "%fifth"));
}

TEST_F(HostFolder, aPartThatAFullDiskLeftEmptyIsNotInTheWay)
{
    write("%first", "");
    EXPECT_EQ(noErr, info(PSTR("first"), true));
    EXPECT_NE("", read("%first"));
    EXPECT_EQ("one", read("first"));
}

TEST_F(HostFolder, aFileThatIsOnlyCalledLikeAnOtherPartStays)
{
    write("%first", "mine");
    EXPECT_EQ(dupFNErr, info(PSTR("first"), true));
    EXPECT_EQ("mine", read("%first"));
    EXPECT_EQ("one", read("first"));

    write("%second", "mine too");
    EXPECT_EQ(dupFNErr, create(PSTR("second")));
    EXPECT_EQ(dupFNErr, rename(PSTR("first"), PSTR("second")));
    EXPECT_EQ("mine too", read("%second"));
    EXPECT_EQ("one", read("first"));
    EXPECT_FALSE(fs::exists(dir / "second"));
}
#endif

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
namespace
{
/** Until it goes, no file may be longer than so: that fails as on a full disk. */
class FullDisk
{
    rlimit limit;
    void (*handler)(int);
public:
    explicit FullDisk(rlim_t longest)
    {
        getrlimit(RLIMIT_FSIZE, &limit);
        handler = std::signal(SIGXFSZ, SIG_IGN);
        rlimit small = limit;
        small.rlim_cur = longest;
        EXPECT_EQ(0, setrlimit(RLIMIT_FSIZE, &small));
    }
    ~FullDisk()
    {
        setrlimit(RLIMIT_FSIZE, &limit);
        std::signal(SIGXFSZ, handler);
    }
};
}

#ifndef __APPLE__
TEST_F(HostFolder, aTypeThatDoesNotFitChangesNothing)
{
    const std::string text(100000, 'x');
    write("first", text);
    const size_t before = count();

    OSErr changed;
    {
        FullDisk full(10);
        changed = info(PSTR("first"), true);
    }
    EXPECT_EQ(dskFulErr, changed);
    EXPECT_EQ(text, read("first"));
    EXPECT_EQ(before, count());

    EXPECT_EQ(noErr, info(PSTR("first"), true));
    EXPECT_EQ(text, read("first"));
}
#endif

TEST_F(HostFolder, aSavedResourceFileFitsTheMapOfAnother)
{
    auto open = [&](SignedByte permission) {
        INTEGER ref = HOpenResFile(spec->vRefNum, spec->parID, PSTR("res"), permission);
        EXPECT_EQ(noErr, ResError());
        return ref;
    };
    auto add = [](ResType type, INTEGER id, char c, LONGINT n) {
        Handle h = NewHandle(n);
        ASSERT_EQ(noErr, MemError());
        memset(*h, c, n);
        AddResource(h, type, id, PSTR(""));
        ASSERT_EQ(noErr, ResError());
    };
    auto check = [](ResType type, INTEGER id, char c, LONGINT n) {
        Handle h = Get1Resource(type, id);
        ASSERT_NE(nullptr, h);
        ASSERT_EQ(n, GetHandleSize(h));
        EXPECT_EQ(std::string(n, c), std::string((const char *)(char *)*h, n));
    };

    HCreateResFile(spec->vRefNum, spec->parID, PSTR("res"));
    ASSERT_EQ(noErr, ResError());
    INTEGER ref = open(fsRdWrPerm);
    add("TEST"_4, 1, 'a', 300);
    add("TEST"_4, 2, 'b', 200);
    add("LAST"_4, 1, 'c', 100);
    UpdateResFile(ref);
    ASSERT_EQ(noErr, ResError());

    // Whoever only reads has a map of its own.
    INTEGER reader = open(fsRdPerm);
    EXPECT_NE(ref, reader);
    // Whoever may write shares the one there is, not the reader's.
    EXPECT_EQ(ref, open(fsCurPerm));
    EXPECT_EQ(ref, open(fsRdWrPerm));

    // One is written anew, and one is added that is not the last in the map.
    UseResFile(ref);
    Handle one = Get1Resource("TEST"_4, 1);
    ASSERT_NE(nullptr, one);
    memset(*one, 'A', 300);
    ChangedResource(one);
    WriteResource(one);
    ASSERT_EQ(noErr, ResError());
    add("TEST"_4, 3, 'd', 50);
    UpdateResFile(ref);
    ASSERT_EQ(noErr, ResError());

    UseResFile(reader);
    check("LAST"_4, 1, 'c', 100);
    check("TEST"_4, 2, 'b', 200);
    check("TEST"_4, 1, 'A', 300);
    CloseResFile(reader);

    CloseResFile(ref);
    ref = open(fsCurPerm);
    check("TEST"_4, 1, 'A', 300);
    check("TEST"_4, 3, 'd', 50);
    check("LAST"_4, 1, 'c', 100);
    CloseResFile(ref);
}

TEST_F(HostFolder, aResourceFileThatIsOpenToReadIsSavedAllTheSame)
{
    auto open = [&](SignedByte permission) {
        INTEGER ref = HOpenResFile(spec->vRefNum, spec->parID, PSTR("res"), permission);
        EXPECT_EQ(noErr, ResError());
        return ref;
    };
    HCreateResFile(spec->vRefNum, spec->parID, PSTR("res"));
    ASSERT_EQ(noErr, ResError());

    // Whoever comes to write after a reader does not get the reader's map.
    INTEGER reader = open(fsRdPerm);
    INTEGER ref = open(fsRdWrPerm);
    EXPECT_NE(reader, ref);
    Handle h = NewHandle(100);
    memset(*h, 'a', 100);
    AddResource(h, "TEST"_4, 1, PSTR(""));
    ASSERT_EQ(noErr, ResError());
    UpdateResFile(ref);
    EXPECT_EQ(noErr, ResError());
    // Whoever opens it to write again gets the same map, and there is one writer.
    EXPECT_EQ(ref, open(fsRdWrPerm));
    EXPECT_EQ(ref, open(fsCurPerm));
    CloseResFile(ref);

    // What the reader changes cannot be saved, and it hears so.
    UseResFile(reader);
    AddResource(NewHandle(10), "TEST"_4, 2, PSTR(""));
    UpdateResFile(reader);
    EXPECT_EQ(wrPermErr, ResError());
    CloseResFile(reader);

    ref = open(fsRdPerm);
    Handle saved = Get1Resource("TEST"_4, 1);
    ASSERT_NE(nullptr, saved);
    EXPECT_EQ(std::string(100, 'a'), std::string((const char *)(char *)*saved, 100));
    CloseResFile(ref);
}

TEST_F(HostFolder, twoFilesAreExchanged)
{
    auto specOf = [&](const fs::path& p) {
        auto s = nativePathToFSSpec(p);
        EXPECT_TRUE(s.has_value());
        return *s;
    };
    ASSERT_EQ(noErr, create(PSTR("second")));
    INTEGER ref = open(PSTR("second"), false);
    ASSERT_EQ(noErr, append(ref, 'x', 5));
    ASSERT_EQ(noErr, close(ref));
    // What the Finder knows stays with the name.
    ASSERT_EQ(noErr, info(PSTR("first"), true));

    FSSpec first = specOf(dir / "first"), second = specOf(dir / "second");
    EXPECT_EQ(noErr, FSpExchangeFiles(&second, &first));
    EXPECT_EQ("xxxxx", read("first"));
    EXPECT_EQ("one", read("second"));
    FInfo finder;
    ASSERT_EQ(noErr, FSpGetFInfo(&first, &finder));
    EXPECT_EQ("APPL"_4, finder.fdType);

    // In two folders.
    ASSERT_EQ(noErr, createDir(PSTR("folder")));
    FSSpec folder = specOf(dir / "folder");
    CInfoPBRec pb = {};
    pb.hFileInfo.ioVRefNum = folder.vRefNum;
    pb.hFileInfo.ioDirID = folder.parID;
    pb.hFileInfo.ioNamePtr = (StringPtr)folder.name;
    ASSERT_EQ(noErr, PBGetCatInfo(&pb, false));
    FSSpec inner = first;
    inner.parID = pb.hFileInfo.ioDirID;
    ASSERT_EQ(noErr, FSpCreate(&inner, "ttxt"_4, "TEXT"_4, 0));
    EXPECT_EQ(noErr, FSpExchangeFiles(&inner, &first));
    EXPECT_EQ("", read("first"));
    EXPECT_EQ("xxxxx", read("folder/first"));

    // Nothing changes when it cannot be done, and no file keeps a passing name.
    const size_t n = count();
    EXPECT_NE(noErr, FSpExchangeFiles(&first, &first));
    EXPECT_NE(noErr, FSpExchangeFiles(&first, &folder));
    FSSpec none = first;
    memcpy(none.name, PSTR("none"), 5);
    EXPECT_EQ(fnfErr, FSpExchangeFiles(&first, &none));
    EXPECT_EQ(n, count());
}

namespace
{
/** With what is deleted or written over kept. */
class KeptFiles : public HostFolder
{
protected:
    fs::path list;

    void SetUp() override
    {
        HostFolder::SetUp();
        list = dir.string() + ".list";
        kept::configure(list.string(), ".kept-");
    }
    void TearDown() override
    {
        kept::configure("", "");
        fs::remove(list);
        HostFolder::TearDown();
    }

    std::vector<std::vector<std::string>> entries()
    {
        fs::ifstream in(list, std::ios::binary);
        std::string text { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
        std::vector<std::vector<std::string>> all(1);
        std::string word;
        for(char c : text)
        {
            if(c == '\0')
            {
                all.back().push_back(word);
                word.clear();
            }
            else if(c == '\n' && word.empty())
                all.emplace_back();
            else
                word += c;
        }
        all.pop_back();
        return all;
    }
    std::string at(const char *name) { return (dir / name).string(); }
    std::string textOf(const fs::path& p)
    {
        fs::ifstream in(p, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }
    size_t folders()
    {
        size_t n = 0;
        for(const auto& e : fs::directory_iterator(dir))
            n += kept::isOurs(e.path().filename());
        return n;
    }
};
}

TEST_F(KeptFiles, whatIsDeletedIsMovedAside)
{
    // With its other part.
    ASSERT_EQ(noErr, info(PSTR("first"), true));
    std::vector<fs::path> parts;
    for(const auto& e : fs::directory_iterator(dir))
        parts.push_back(e.path().filename());
    ASSERT_EQ(noErr, remove(PSTR("first")));
    EXPECT_EQ(1, count());
    EXPECT_EQ(fnfErr, info(PSTR("first"), false));

    auto all = entries();
    ASSERT_EQ(1, all.size());
    ASSERT_EQ(4, all[0].size());
    EXPECT_EQ("deleted", all[0][0]);
    EXPECT_EQ(at("first"), all[0][2]);
    EXPECT_EQ("", all[0][3]);
    const fs::path folder = all[0][1];
    EXPECT_EQ(dir, folder.parent_path());
    EXPECT_EQ("one", textOf(folder / "first"));
    for(const auto& part : parts)
        EXPECT_TRUE(fs::exists(folder / part)) << part;

    // No program is shown it.
    CInfoPBRec pb = {};
    pb.hFileInfo.ioVRefNum = spec->vRefNum;
    pb.hFileInfo.ioDirID = spec->parID;
    pb.hFileInfo.ioFDirIndex = 1;
    Str255 name = {};
    pb.hFileInfo.ioNamePtr = name;
    EXPECT_EQ(fnfErr, PBGetCatInfo(&pb, false));
}

TEST_F(KeptFiles, aSavedFileIsKnownByTheNameItHad)
{
    ASSERT_EQ(noErr, create(PSTR("new")));
    ASSERT_EQ(noErr, rename(PSTR("first"), PSTR("old")));
    ASSERT_EQ(noErr, rename(PSTR("new"), PSTR("first")));
    ASSERT_EQ(noErr, remove(PSTR("old")));
    // One that a program made itself, a moment before.
    ASSERT_EQ(noErr, remove(PSTR("first")));

    auto all = entries();
    ASSERT_EQ(2, all.size());
    ASSERT_EQ(5, all[0].size());
    EXPECT_EQ(at("old"), all[0][2]);
    EXPECT_EQ("", all[0][3]);
    EXPECT_EQ(at("first"), all[0][4]);
    ASSERT_EQ(5, all[1].size());
    EXPECT_EQ(at("first"), all[1][2]);
    EXPECT_NE("", all[1][3]);
    EXPECT_EQ(at("new"), all[1][4]);
}

TEST_F(KeptFiles, whatCannotBeKeptIsNotDeleted)
{
    kept::configure((dir / "no folder" / "list").string(), ".kept-");
    EXPECT_NE(noErr, remove(PSTR("first")));
    EXPECT_EQ("one", read("first"));
    EXPECT_EQ(noErr, info(PSTR("first"), false));
    EXPECT_EQ(1, count());

    // It is written all the same.
    INTEGER ref = open(PSTR("first"), false);
    EXPECT_EQ(noErr, append(ref, 'x', 2));
    EXPECT_EQ(noErr, close(ref));
    EXPECT_EQ("onexx", read("first"));
    EXPECT_EQ(1, count());
}

TEST_F(KeptFiles, aFileIsCopiedOnceBeforeItIsWrittenOver)
{
    INTEGER ref = open(PSTR("first"), false);
    EXPECT_EQ(0, folders());
    ASSERT_EQ(noErr, append(ref, 'x', 2));
    ASSERT_EQ(noErr, append(ref, 'y', 2));
    // With another name by the time it is closed.
    ASSERT_EQ(noErr, rename(PSTR("first"), PSTR("other")));
    ASSERT_EQ(noErr, close(ref));
    EXPECT_EQ("onexxyy", read("other"));

    auto all = entries();
    ASSERT_EQ(2, all.size());
    const std::string folder = all[0][1];
    EXPECT_EQ((std::vector<std::string> { "copied", folder, at("first") }), all[0]);
    EXPECT_EQ((std::vector<std::string> { "closed", folder, at("other") }), all[1]);
    EXPECT_EQ("one", textOf(fs::path(folder) / "first"));
    EXPECT_EQ(1, std::distance(fs::directory_iterator(folder), fs::directory_iterator()));

    // The next time it is open is another change.
    ref = open(PSTR("other"), false);
    auto pb = access(ref, 0, nullptr, 0);
    pb.ioParam.ioMisc = 1;
    ASSERT_EQ(noErr, PBSetEOF(&pb, false));
    ASSERT_EQ(noErr, close(ref));
    EXPECT_EQ("o", read("other"));
    all = entries();
    ASSERT_EQ(4, all.size());
    EXPECT_EQ("onexxyy", textOf(fs::path(all[2][1]) / "other"));

    // A new file has nothing to keep, and one that is only read stays as it is.
    ASSERT_EQ(noErr, create(PSTR("new")));
    ref = open(PSTR("new"), false);
    ASSERT_EQ(noErr, append(ref, 'z', 2));
    ASSERT_EQ(noErr, close(ref));
    ref = open(PSTR("other"), false);
    EXPECT_EQ("o", contents(ref));
    ASSERT_EQ(noErr, close(ref));
    EXPECT_EQ(4, entries().size());
}

TEST_F(KeptFiles, aFolderGoesWithWhatWasDeletedFromIt)
{
    ASSERT_EQ(noErr, createDir(PSTR("folder")));
    CInfoPBRec pb = {};
    pb.hFileInfo.ioVRefNum = spec->vRefNum;
    pb.hFileInfo.ioDirID = spec->parID;
    pb.hFileInfo.ioNamePtr = PSTR("folder");
    ASSERT_EQ(noErr, PBGetCatInfo(&pb, false));
    FSSpec inner = *spec;
    inner.parID = pb.hFileInfo.ioDirID;
    ASSERT_EQ(noErr, FSpCreate(&inner, "ttxt"_4, "TEXT"_4, 0));
    EXPECT_EQ(fBsyErr, remove(PSTR("folder")));
    ASSERT_EQ(noErr, FSpDelete(&inner));
    ASSERT_EQ(noErr, remove(PSTR("folder")));
    EXPECT_FALSE(fs::exists(dir / "folder"));

    auto all = entries();
    ASSERT_EQ(2, all.size());
    EXPECT_EQ(at("folder"), all[1][2]);
    const fs::path was = fs::path(all[1][1]) / "folder";
    EXPECT_TRUE(fs::exists(was / fs::path(all[0][1]).filename() / "first"));

    // An empty one is gone, as ever.
    ASSERT_EQ(noErr, createDir(PSTR("empty")));
    ASSERT_EQ(noErr, remove(PSTR("empty")));
    EXPECT_EQ(2, entries().size());
}

TEST_F(KeptFiles, aFolderWithAnotherNameTakesAlongWhatIsKeptInIt)
{
    ASSERT_EQ(noErr, createDir(PSTR("folder")));
    CInfoPBRec pb = {};
    pb.hFileInfo.ioVRefNum = spec->vRefNum;
    pb.hFileInfo.ioDirID = spec->parID;
    pb.hFileInfo.ioNamePtr = PSTR("folder");
    ASSERT_EQ(noErr, PBGetCatInfo(&pb, false));
    FSSpec inner = *spec;
    inner.parID = pb.hFileInfo.ioDirID;
    ASSERT_EQ(noErr, FSpCreate(&inner, "ttxt"_4, "TEXT"_4, 0));
    ASSERT_EQ(noErr, FSpDelete(&inner));
    ASSERT_EQ(noErr, rename(PSTR("folder"), PSTR("other")));

    auto all = entries();
    ASSERT_EQ(2, all.size());
    EXPECT_EQ((std::vector<std::string> { "moved", at("folder"), at("other") }), all[1]);
    EXPECT_TRUE(fs::exists(dir / "other" / fs::path(all[0][1]).filename() / "first"));
}

TEST_F(KeptFiles, aFileThatIsOpenGoesAlongWithItsFolder)
{
    ASSERT_EQ(noErr, createDir(PSTR("folder")));
    write("folder/first", "one");
    write("folder/second", "two");
    CInfoPBRec pb = {};
    pb.hFileInfo.ioVRefNum = spec->vRefNum;
    pb.hFileInfo.ioDirID = spec->parID;
    pb.hFileInfo.ioNamePtr = PSTR("folder");
    ASSERT_EQ(noErr, PBGetCatInfo(&pb, false));
    FSSpec inner = *spec;
    inner.parID = pb.hFileInfo.ioDirID;
    GUEST<INTEGER> before, after;
    ASSERT_EQ(noErr, FSpOpenDF(&inner, fsRdWrPerm, &before));
    memcpy(inner.name, PSTR("second"), 7);
    ASSERT_EQ(noErr, FSpOpenDF(&inner, fsRdWrPerm, &after));

    // One is written to before the folder has another name, one after that.
    ASSERT_EQ(noErr, append(before, 'x', 1));
    ASSERT_EQ(noErr, rename(PSTR("folder"), PSTR("other")));
    ASSERT_EQ(noErr, append(after, 'x', 1));
    ASSERT_EQ(noErr, close(before));
    ASSERT_EQ(noErr, close(after));

    auto all = entries();
    ASSERT_EQ(5, all.size());
    const fs::path one = all[0][1], two = all[2][1];
    EXPECT_EQ((std::vector<std::string> { "copied", one.string(), at("folder/first") }), all[0]);
    EXPECT_EQ((std::vector<std::string> { "moved", at("folder"), at("other") }), all[1]);
    EXPECT_EQ((std::vector<std::string> { "copied", two.string(), at("other/second") }), all[2]);
    EXPECT_EQ((std::vector<std::string> { "closed", one.string(), at("other/first") }), all[3]);
    EXPECT_EQ((std::vector<std::string> { "closed", two.string(), at("other/second") }), all[4]);
    EXPECT_EQ("one", textOf(dir / "other" / one.filename() / "first"));
    EXPECT_EQ("two", textOf(two / "second"));
}

TEST_F(KeptFiles, aNewFileHasNoneOfTheNamesOfTheOneBefore)
{
    ASSERT_EQ(noErr, create(PSTR("new")));
    ASSERT_EQ(noErr, rename(PSTR("new"), PSTR("other")));
    ASSERT_EQ(noErr, remove(PSTR("other")));
    ASSERT_EQ(noErr, create(PSTR("other")));
    ASSERT_EQ(noErr, remove(PSTR("other")));
    auto all = entries();
    ASSERT_EQ(2, all.size());
    EXPECT_EQ(5, all[0].size());
    EXPECT_EQ(4, all[1].size());

    // Nor is an older file new because one that is gone was.
    kept::noteMade(dir / "new");
    ASSERT_EQ(noErr, rename(PSTR("first"), PSTR("new")));
    ASSERT_EQ(noErr, remove(PSTR("new")));
    all = entries();
    ASSERT_EQ(3, all.size());
    EXPECT_EQ("", all[2][3]);
}

TEST_F(KeptFiles, afterAnExchangeTheOldFileIsKnownByItsName)
{
    ASSERT_EQ(noErr, create(PSTR("new")));
    FSSpec first = *spec, made = *spec;
    memcpy(made.name, PSTR("new"), 4);
    ASSERT_EQ(noErr, FSpExchangeFiles(&made, &first));
    ASSERT_EQ(noErr, FSpDelete(&made));
    auto all = entries();
    ASSERT_EQ(1, all.size());
    EXPECT_EQ(at("new"), all[0][2]);
    EXPECT_EQ("", all[0][3]);
    EXPECT_EQ("one", textOf(fs::path(all[0][1]) / "new"));
    EXPECT_NE(all[0].end(), std::find(all[0].begin() + 4, all[0].end(), at("first")));
}

#ifndef __APPLE__
TEST_F(HostFolder, aResourceFileStaysReadableOnAFullDisk)
{
    auto open = [&](StringPtr name, SignedByte permission) {
        INTEGER ref = HOpenResFile(spec->vRefNum, spec->parID, name, permission);
        EXPECT_EQ(noErr, ResError());
        return ref;
    };
    auto fill = [](Handle h, char c, LONGINT n) {
        SetHandleSize(h, n);
        ASSERT_EQ(noErr, MemError());
        memset(*h, c, n);
    };
    auto check = [](INTEGER id, char c, LONGINT n) {
        Handle h = Get1Resource("TEST"_4, id);
        ASSERT_NE(nullptr, h);
        ASSERT_EQ(n, GetHandleSize(h));
        EXPECT_EQ(std::string(n, c), std::string((const char *)(char *)*h, n));
    };

    HCreateResFile(spec->vRefNum, spec->parID, PSTR("res"));
    ASSERT_EQ(noErr, ResError());
    INTEGER ref = open(PSTR("res"), fsRdWrPerm);
    Handle one = NewHandle(3000), two = NewHandle(2000);
    fill(one, 'a', 3000);
    fill(two, 'b', 2000);
    AddResource(one, "TEST"_4, 1, PSTR("one"));
    AddResource(two, "TEST"_4, 2, PSTR("two"));
    UpdateResFile(ref);
    ASSERT_EQ(noErr, ResError());

    fill(one, 'c', 30000);
    ChangedResource(one);
    OSErr saved, written;
    {
        FullDisk full(20000);
        WriteResource(one);
        written = ResError();
        UpdateResFile(ref);
        saved = ResError();
    }
    EXPECT_EQ(dskFulErr, written);
    EXPECT_EQ(dskFulErr, saved);

    // What is on the disk now, as somebody finds it who opens it for the first time.
    fs::copy_file(dir / "res", dir / "copy");
    if(fs::exists(dir / "%res"))
        fs::copy_file(dir / "%res", dir / "%copy");
    ASSERT_EQ(noErr, create(PSTR("again")));
    INTEGER ref2 = open(PSTR("copy"), fsRdPerm);
    check(1, 'a', 3000);
    check(2, 'b', 2000);
    CloseResFile(ref2);

    // With room again nothing of it is lost.
    UseResFile(ref);
    WriteResource(one);
    EXPECT_EQ(noErr, ResError());
    fill(two, 'd', 2500);
    ChangedResource(two);
    CloseResFile(ref);
    EXPECT_EQ(noErr, ResError());
    ref = open(PSTR("res"), fsRdPerm);
    check(1, 'c', 30000);
    check(2, 'd', 2500);
    CloseResFile(ref);
    if(fs::exists(dir / "%res"))
        EXPECT_LT(fs::file_size(dir / "%res"), 34000);
}
#endif

TEST_F(HostFolder, aWriteThatDoesNotFitIsTold)
{
    const std::string text(100000, 'x');
    write("first", text);

    auto pb = block(PSTR("first"));
    pb.ioParam.ioPermssn = fsRdWrPerm;
    ASSERT_EQ(noErr, PBHOpen(&pb, false));
    ParamBlockRec out;
    memset(&out, 0, sizeof(out));
    out.ioParam.ioRefNum = pb.ioParam.ioRefNum;
    out.ioParam.ioPosMode = fsFromLEOF;
    out.ioParam.ioBuffer = (Ptr)NewPtrClear(1000);
    out.ioParam.ioReqCount = 1000;

    OSErr changed, written;
    {
        FullDisk full(40000);
        // The file is longer than that already, and is not written anew for a type.
        changed = info(PSTR("first"), true);
        written = PBWrite(&out, false);
    }
    PBClose(&out, false);
    EXPECT_EQ(noErr, changed);
    EXPECT_EQ(dskFulErr, written);
    EXPECT_EQ(text, read("first"));
}
#endif
