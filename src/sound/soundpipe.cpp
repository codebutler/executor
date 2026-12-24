#include <base/common.h>
#include <sound/soundpipe.h>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#ifndef _WIN32
#include <csignal>
#include <unistd.h>
#endif

using namespace Executor;

#ifdef _WIN32

SoundPipe::SoundPipe(const std::string&) {}
SoundPipe::~SoundPipe() {}
bool SoundPipe::sound_silent() { return true; }
HungerInfo SoundPipe::HungerStart() { return SoundFake::HungerStart(); }
void SoundPipe::HungerFinish() { SoundFake::HungerFinish(); }

#else

SoundPipe::SoundPipe(const std::string& path)
{
    /* Without a reader there is no sound, and nobody waits for one. */
    file_ = open(path.c_str(), O_WRONLY | O_CLOEXEC | O_NONBLOCK);
    if(file_ < 0)
        fprintf(stderr, "sound: cannot open %s: %s\n", path.c_str(), strerror(errno));
    /* A reader that goes away ends the sound and not the program. */
    signal(SIGPIPE, SIG_IGN);
#ifdef F_SETPIPE_SZ
    /* What waits in it is heard late: no more than a fifth of a second. */
    if(file_ >= 0)
        fcntl(file_, F_SETPIPE_SZ, 4096);
#endif
}

SoundPipe::~SoundPipe()
{
    if(file_ >= 0)
        close(file_);
}

bool SoundPipe::sound_silent()
{
    return file_ < 0;
}

HungerInfo SoundPipe::HungerStart()
{
    hunger_ = SoundFake::HungerStart();
    return hunger_;
}

void SoundPipe::HungerFinish()
{
    /* What does not fit is left out: the reader is behind. */
    if(file_ >= 0 && write(file_, hunger_.buf, hunger_.bufsize) < 0 && errno == EPIPE)
    {
        close(file_);
        file_ = -1;
    }
    SoundFake::HungerFinish();
}

#endif
