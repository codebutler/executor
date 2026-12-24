#pragma once

#include <sound/soundfake.h>
#include <string>

namespace Executor
{

/* Writes what is played to a file, most often a pipe to a program that plays
 * it: 8-bit unsigned samples of one channel, 22255 a second, and nothing while
 * there is no sound. */
class SoundPipe : public SoundFake
{
public:
    explicit SoundPipe(const std::string& path);
    ~SoundPipe() override;

    bool sound_silent() override;
    HungerInfo HungerStart() override;
    void HungerFinish() override;

private:
    int file_ = -1;
    HungerInfo hunger_ = {};
};

}
