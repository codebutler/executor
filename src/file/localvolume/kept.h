#pragma once

#include <rsys/filesystem.h>

#include <string>
#include <vector>

/** What programs delete or write over can be kept, for whoever runs this to do
    something with it: put it in a trash, or keep it as an earlier version. Off
    unless both options are given.

    A file that is deleted is moved into a new folder beside it, whose name begins
    with the prefix, and keeps its own name there; its other parts go along. A file
    that is written over is copied into such a folder before the first change. No
    program is shown a folder with such a name.

    What was done is added to the list, a file that is only ever added to. Each entry
    is some words, each with a zero byte behind it, and a line feed:

        deleted  folder  path  age  names...
        copied   folder  path
        closed   folder  path
        moved    from    to

    "deleted" comes before the file is moved. `age` is how many seconds before a
    program made the file, if that was in this run, else empty. `names` are the paths
    the file had shortly before, the last first: programs save by giving the old file
    another name, the new one its name, and then deleting the old one. "copied" comes
    before there is a copy; a part of one has a name with the prefix. "closed" says
    that nobody writes to the file any more, and where it is now; its folder has the
    path that "copied" gave. "moved" is a folder that has another path now: with it
    goes what the entries before told of that is in it.

    A file that cannot be moved is not deleted. One that cannot be copied is written
    all the same: so is a very large one, one that a link leads to, and one there is
    too little room for. What a host keeps with a file and not in one of its own
    (extended attributes) is not in a copy. */
namespace Executor::kept
{
/** Turns it on; with two empty strings, off. */
void configure(const std::string& list, const std::string& prefix);
bool isOn();

/** Whether a name is one of a folder for this. */
bool isOurs(const fs::path& name);

/** A program made the file `path`; the file or folder `from` is called `to` now. */
void noteMade(const fs::path& path);
void noteMoved(const fs::path& from, const fs::path& to);

/** Moves what is at `path` away, with the other files that are its parts. */
void remove(const fs::path& path, const std::vector<fs::path>& parts);

/** Copies the file. The folder the copy is in, or nothing if there is none. */
fs::path copy(const fs::path& path, const std::vector<fs::path>& parts);
void noteClosed(const fs::path& folder, const fs::path& path);
}
