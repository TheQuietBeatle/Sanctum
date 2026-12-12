// AudioSystem.hpp
// Declares AudioSystem: Doctor Doom's 3D voice lines, the ticking clock, and the gameplay
// sound effects (footsteps, E interaction, scene switch, boundary bump). NavigationDemoGL.cpp
// owns one instance (gAudioSystem). The implementation is in AudioSystem.cpp.
//
#pragma once

#include "sanctum/NavigationController.hpp"

#include <cstddef>
#include <memory>
#include <string>

namespace sanctum {

// Volumes (0..1) of the gameplay sound effects; NavigationDemoGL.cpp keeps one copy
// (gAudioSfxConfig) and passes these values to the play...() functions below.
struct AudioSfxConfig {
    float footstepsVolume{0.35F};
    float interactVolume{0.55F};
    float sceneSwitchVolume{0.55F};
    float boundaryHitVolume{0.45F};
    // Background music (assets/audio/...Library Fight - Alan Silvestri.mp3), looped.
    // Raise or lower musicVolume (0..1) to make the music louder or quieter than the effects.
    float musicVolume{0.40F};
    // Master volume (0..1): scales EVERY sound (music, voices, effects, storm). The player changes it
    // in the game with the - / = keys or the slider; M mutes. This is only the starting value.
    float masterVolume{0.80F};
};

// Audio system built on miniaudio's ma_engine (MP3 decoding, 3D spatialization, looping, and
// smooth fades). Plays Doom's 3D positional voice lines and 2D ticking clock, and provides a
// clean wrapper the sound teammate can extend. Missing or broken files log a warning and are
// skipped; every call is a safe no-op if the audio device is unavailable.
class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    // Initializes the miniaudio engine, scans `quotesDir` for .mp3 voice lines (logging each
    // file and its duration), and loads `clockPath`. Returns false if the engine fails to start.
    bool init(const std::string& quotesDir, const std::string& clockPath);
    // Loads optional gameplay SFX (footsteps loop, E interaction, scene switch whoosh, boundary thud).
    // Missing or unreadable files log a warning and are skipped without failing.
    void initEffects(const std::string& footstepsPath, const std::string& interactPath,
                     const std::string& switchPath, const std::string& boundaryPath);
    // Loads and starts the looping background music (streamed from disk, not positioned in 3D).
    // Call after init(). A missing file logs a warning and is skipped.
    void initMusic(const std::string& musicPath);
    // Music volume 0..1 (relative to the master volume). Safe to call every frame.
    void setMusicVolume(float volume);
    // Master volume 0..1 for everything this system plays (music, Doom, effects). 0 = silent.
    void setMasterVolume(float volume);
    // Stops all sounds and releases the engine. Safe to call twice.
    void shutdown();

    // Updates 3D listener pose, active voice position/volume, clock volume, and active fade-outs.
    void update(float deltaSeconds, Vec3 listenerPos, Vec3 listenerForward,
                Vec3 doomVoicePos, bool doomPresent, float voiceVolume, float clockVolume);

    // Footsteps loop on while walking, off when standing (called every frame).
    void setWalking(bool walking, float volume = 0.35F);
    // One-shot effects: E interaction, scene switch, walking into a boundary.
    void playInteract(float volume = 0.55F);
    void playSceneSwitch(float volume = 0.55F);
    void playBoundaryHit(float volume = 0.45F);

    // Plays the next shuffled 3D voice line at `voicePos` (all quotes play once before any
    // repeats, and never the same quote twice in a row) and starts the 2D looped ticking clock.
    // Returns the chosen voice line's duration in seconds (0 if no quote played).
    float startDoomAppearance(Vec3 voicePos, float voiceVolume, float clockVolume,
                              float minDistance, float maxDistance);

    // Hook for playSting() when Doom is seen: ensures the ticking clock is running.
    void playSting(float clockVolume);

    // Stops Doom's active voice line and ticking clock. When `fadeSeconds > 0`, fades out
    // smoothly over that duration; when `fadeSeconds <= 0`, stops all Doom audio immediately.
    void stopDoomAudio(float fadeSeconds);

    // How many voice lines loaded, and whether the clock loaded.
    [[nodiscard]] std::size_t quoteCount() const;
    [[nodiscard]] bool hasClock() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sanctum
