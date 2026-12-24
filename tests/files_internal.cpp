#include "gtest/gtest.h"

#include <file/file.h>
#include <MemoryMgr.h>
#include <ResourceMgr.h>
#include <util/macstrings.h>

#include "compat.h"

#include <boost/filesystem/fstream.hpp>
#include <iterator>
#include <optional>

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
