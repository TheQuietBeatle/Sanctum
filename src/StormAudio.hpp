// StormAudio.hpp
// The sound of the Library's lightning storm (rain + thunder). Owned by NavigationDemoGL.cpp
// (gStormAudio) and driven by the StormSystem's events. See StormAudio.cpp for the details.
//
#pragma once

// The storm's sound, cut from one recording (assets/audio): a steady rain loop and four
// separate thunder claps. Uses miniaudio; if the file or the sound device is missing, every
// call does nothing and the demo runs silent.

#include <memory>
#include <string>

namespace sanctum {

class StormAudio {
public:
    StormAudio();
    ~StormAudio();
    StormAudio(const StormAudio&) = delete;
    StormAudio& operator=(const StormAudio&) = delete;

    // Decodes the recording and starts the sound device. Returns false (and says why) if
    // either fails.
    bool init(const std::string& path);
    // Stops the device. Safe to call twice.
    void shutdown();

    // One clap, never the same one twice running. `volume` 0..1.
    void thunder(float volume);
    // The rain loop's volume, and whether the storm is heard at all (false outside the
    // Library: rain and claps fade out). Call every frame.
    void update(float rainVolume, bool audible);
    // Master volume 0..1 (the game's volume slider / mute); multiplies everything the storm plays.
    void setMasterVolume(float volume);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sanctum
