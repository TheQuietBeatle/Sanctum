// AudioSystem.cpp
// Implements AudioSystem (see AudioSystem.hpp): Doctor Doom's voice lines, the ticking clock
// that plays while he is in the Library, and the short gameplay sound effects (footsteps,
// E interaction, scene switch, boundary bump).
//
// It is built on miniaudio's high-level ma_engine: each file is decoded into memory once at
// start-up (MA_SOUND_FLAG_DECODE), and playing a sound later is just stop / rewind / start.
// NavigationDemoGL.cpp owns one global instance (gAudioSystem): main() calls init() and
// initEffects() at start-up, updateDoom() calls update() every frame, the Doom stalker's events
// call startDoomAppearance() / playSting() / stopDoomAudio(), and the movement, E key and
// scene-switch code call the play...() functions.
//
// Spec, Bonus: five different sound effects in the 3D world. A missing or broken file only
// prints a warning, so the game still runs without sound.
#define NOMINMAX // miniaudio includes windows.h, whose min/max macros break std::min/max
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include "AudioSystem.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace sanctum {
namespace {

// True if a folder entry is a regular file whose extension is .mp3 (any letter case).
// Used by init() when it scans the Doom quotes folder.
bool isMp3File(const std::filesystem::directory_entry& entry) {
    std::error_code error;
    if (!entry.is_regular_file(error)) return false;
    std::string extension = entry.path().extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); }); // lower-case the extension
    return extension == ".mp3";
}

// Sort order for the quote files: compares file names letter by letter, ignoring case.
// Returns true when a should come before b. Used by std::sort in init().
bool lessCaseInsensitive(const std::filesystem::path& a, const std::filesystem::path& b) {
    const std::string nameA = a.filename().string();
    const std::string nameB = b.filename().string();
    const std::size_t commonLength = std::min(nameA.size(), nameB.size());
    for (std::size_t i = 0; i < commonLength; ++i) {
        const auto charA = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(nameA[i])));
        const auto charB = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(nameB[i])));
        if (charA != charB) return charA < charB;
    }
    return nameA.size() < nameB.size();
}

// Opens a sound file with miniaudio. On Windows the wide-character version is used so file names
// with non-English characters still open. Returns MA_SUCCESS or a miniaudio error code.
ma_result initSoundFromPath(ma_engine* engine, const std::filesystem::path& path, ma_uint32 flags, ma_sound* sound) {
#ifdef _WIN32
    return ma_sound_init_from_file_w(engine, path.wstring().c_str(), flags, nullptr, nullptr, sound);
#else
    return ma_sound_init_from_file(engine, path.string().c_str(), flags, nullptr, nullptr, sound);
#endif
}

} // namespace

// All miniaudio objects live in this private struct (the "pImpl" idiom), so AudioSystem.hpp does
// not have to include the large miniaudio.h header.
struct AudioSystem::Impl {
    // One Doom voice line, fully decoded in memory, plus its fade-out state.
    // The destructor stops and releases the miniaudio sound.
    struct QuoteEntry {
        ma_sound sound{};
        bool initialized{false};
        std::string filename;
        float durationSeconds{0.0F};
        bool fadingOut{false};
        float fadeLeft{0.0F};
        float fadeDuration{0.3F};
        float baseVolume{1.0F};

        ~QuoteEntry() {
            if (initialized) {
                ma_sound_stop(&sound);
                ma_sound_uninit(&sound);
                initialized = false;
            }
        }
    };

    // One copy of the ticking-clock loop. There are two copies, so a new clock can start while the
    // previous one is still fading out.
    struct ClockSlot {
        ma_sound sound{};
        bool initialized{false};
        bool active{false};
        bool fadingOut{false};
        float fadeLeft{0.0F};
        float fadeDuration{0.3F};
        float baseVolume{0.5F};

        ~ClockSlot() {
            if (initialized) {
                ma_sound_stop(&sound);
                ma_sound_uninit(&sound);
                initialized = false;
            }
        }
    };

    // The miniaudio engine: it opens the sound device and mixes every playing sound.
    ma_engine engine{};
    bool running{false};

    std::vector<std::unique_ptr<QuoteEntry>> quotes;
    std::array<ClockSlot, 2> clockSlots{};
    bool clockAvailable{false};

    // One short gameplay sound effect (2D, not positioned in the world).
    struct EffectSound {
        ma_sound sound{};
        bool initialized{false};
        ~EffectSound() {
            if (initialized) {
                ma_sound_stop(&sound);
                ma_sound_uninit(&sound);
                initialized = false;
            }
        }
    };
    EffectSound footsteps;
    EffectSound interactSfx;
    EffectSound sceneSwitchSfx;
    EffectSound boundarySfx;
    // The looping background music (a long file, so it is streamed instead of decoded up front).
    EffectSound music;
    bool walkingActive{false};

    // Loads one gameplay effect file into `target` (2D, optionally looping). A missing or broken file
    // only prints a warning and leaves `target` unloaded. Called by initEffects().
    void loadEffect(EffectSound& target, const std::string& path, const char* label, bool loop) {
        std::error_code error;
        const std::filesystem::path file(path);
        if (!std::filesystem::exists(file, error)) {
            std::printf("[Audio] WARNING: %s sound file not found: %s\n", label, path.c_str());
            return;
        }
        const ma_result result = initSoundFromPath(&engine, file, MA_SOUND_FLAG_DECODE, &target.sound);
        if (result != MA_SUCCESS) {
            std::printf("[Audio] WARNING: could not decode %s '%s' (err %d)\n", label, path.c_str(),
                        static_cast<int>(result));
            return;
        }
        target.initialized = true;
        // 2D sound: the same volume in both ears wherever the player is.
        ma_sound_set_spatialization_enabled(&target.sound, MA_FALSE);
        ma_sound_set_looping(&target.sound, loop ? MA_TRUE : MA_FALSE);
        float lengthSeconds = 0.0F;
        ma_sound_get_length_in_seconds(&target.sound, &lengthSeconds);
        std::printf("[Audio] %s loaded: %s (%.2f s)\n", label, file.filename().string().c_str(), lengthSeconds);
    }

    // Random number generator for the quote shuffle, seeded differently on each run.
    std::mt19937 rng{std::random_device{}()};
    std::vector<std::size_t> shuffleOrder;
    std::size_t shufflePos{0};
    std::optional<std::size_t> lastQuoteIndex;

    std::optional<std::size_t> activeQuote;
    std::optional<std::size_t> activeClock;

    // Picks the next Doom quote like a shuffled playlist: every quote plays once before any repeats,
    // and the first quote of a new round is never the quote that just played.
    // Returns the quote's index, or nothing when there are no quotes. Called by startDoomAppearance().
    std::optional<std::size_t> nextShuffledQuote() {
        if (quotes.empty()) return std::nullopt;
        if (quotes.size() == 1) {
            lastQuoteIndex = 0;
            return 0;
        }
        // First call, or every quote of this round has played: make a new random order 0..N-1.
        if (shufflePos >= shuffleOrder.size()) {
            shuffleOrder.resize(quotes.size());
            for (std::size_t i = 0; i < quotes.size(); ++i) {
                shuffleOrder[i] = i;
            }
            std::shuffle(shuffleOrder.begin(), shuffleOrder.end(), rng);
            // The new round would start with the quote that just played: swap it with a random later one.
            if (lastQuoteIndex.has_value() && shuffleOrder.front() == *lastQuoteIndex) {
                const std::size_t swapIndex =
                    std::uniform_int_distribution<std::size_t>(1, shuffleOrder.size() - 1)(rng);
                std::swap(shuffleOrder[0], shuffleOrder[swapIndex]);
            }
            shufflePos = 0;
        }
        const std::size_t quoteIndex = shuffleOrder[shufflePos++];
        lastQuoteIndex = quoteIndex;
        return quoteIndex;
    }

    // Starts the ticking clock from the beginning in a free slot (the slot that is not playing or
    // fading out), at clockVolume (0..1). Called by startDoomAppearance() and playSting().
    void startClockSlot(float clockVolume) {
        if (!clockAvailable) return;
        std::size_t slotIndex = 0;
        if (activeClock.has_value() && *activeClock == 0) {
            slotIndex = 1;
        } else if (clockSlots[0].fadingOut && !clockSlots[1].fadingOut) {
            slotIndex = 1;
        }
        ClockSlot& slot = clockSlots[slotIndex];
        if (!slot.initialized) return;

        ma_sound_stop(&slot.sound);
        // rewind to the first sample
        ma_sound_seek_to_pcm_frame(&slot.sound, 0);
        slot.active = true;
        slot.fadingOut = false;
        slot.fadeLeft = 0.0F;
        slot.baseVolume = std::clamp(clockVolume, 0.0F, 1.0F);
        ma_sound_set_volume(&slot.sound, slot.baseVolume);
        ma_sound_start(&slot.sound);
        activeClock = slotIndex;
    }
};

// The constructor only creates the private data; nothing is loaded until init().
AudioSystem::AudioSystem() : impl_(std::make_unique<Impl>()) {}

AudioSystem::~AudioSystem() { shutdown(); }

// Starts the sound device and loads Doom's voice lines and the ticking clock.
// quotesDir: folder of .mp3 voice lines (assets/audio/doomsquotes).
// clockPath: the ticking clock file (assets/audio/ticking clock.mp3).
// Returns false only if the sound device could not start. Called once by main().
bool AudioSystem::init(const std::string& quotesDir, const std::string& clockPath) {
    shutdown();

    const ma_result engineResult = ma_engine_init(nullptr, &impl_->engine);
    if (engineResult != MA_SUCCESS) {
        std::printf("[Audio] WARNING: could not initialize audio engine (%d); Doom audio disabled\n",
                    static_cast<int>(engineResult));
        return false;
    }
    // The world's "up" is +Y (the same as the OpenGL scene), so left/right panning is correct.
    ma_engine_listener_set_world_up(&impl_->engine, 0, 0.0F, 1.0F, 0.0F);
    impl_->running = true;

    // 1. Load every .mp3 in quotesDir.
    std::error_code error;
    const std::filesystem::path dirPath(quotesDir);
    if (!std::filesystem::exists(dirPath, error) || !std::filesystem::is_directory(dirPath, error)) {
        std::printf("[Audio] WARNING: Doom quotes folder not found: %s\n", quotesDir.c_str());
    } else {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(dirPath, error)) {
            if (isMp3File(entry)) files.push_back(entry.path());
        }
        if (error) {
            std::printf("[Audio] WARNING: error reading Doom quotes folder %s (%s)\n",
                        quotesDir.c_str(), error.message().c_str());
        }
        // Alphabetical order, so quote numbers in the log are the same on every run.
        std::sort(files.begin(), files.end(), lessCaseInsensitive);

        for (const std::filesystem::path& file : files) {
            auto entry = std::make_unique<Impl::QuoteEntry>();
            entry->filename = file.filename().string();
            const ma_result result = initSoundFromPath(&impl_->engine, file, MA_SOUND_FLAG_DECODE, &entry->sound);
            if (result != MA_SUCCESS) {
                std::printf("[Audio] WARNING: skipping unreadable Doom quote '%s' (err %d)\n",
                            entry->filename.c_str(), static_cast<int>(result));
                continue;
            }
            entry->initialized = true;

            float lengthSeconds = 0.0F;
            if (ma_sound_get_length_in_seconds(&entry->sound, &lengthSeconds) != MA_SUCCESS ||
                lengthSeconds <= 0.0F) {
                std::printf("[Audio] WARNING: skipping invalid Doom quote '%s' (unknown duration)\n",
                            entry->filename.c_str());
                continue;
            }
            entry->durationSeconds = lengthSeconds;

            // Keep 3D directional panning without distance falloff so voice volume stays stable across the room.
            // Spatialized (3D) sound: miniaudio pans it left/right from Doom's position relative to the
            // listener (the camera), which is set every frame in update().
            ma_sound_set_spatialization_enabled(&entry->sound, MA_TRUE);
            ma_sound_set_positioning(&entry->sound, ma_positioning_absolute);
            ma_sound_set_attenuation_model(&entry->sound, ma_attenuation_model_none);
            ma_sound_set_min_distance(&entry->sound, 3.0F);
            ma_sound_set_max_distance(&entry->sound, 25.0F);
            ma_sound_set_rolloff(&entry->sound, 0.0F);
            ma_sound_set_doppler_factor(&entry->sound, 0.0F);
            ma_sound_set_looping(&entry->sound, MA_FALSE);

            std::printf("[Audio] Doom quote [%zu]: %s (%.2f s)\n",
                        impl_->quotes.size(), entry->filename.c_str(), entry->durationSeconds);
            impl_->quotes.push_back(std::move(entry));
        }
        if (impl_->quotes.empty()) {
            std::printf("[Audio] WARNING: no playable Doom voice lines found in %s\n", quotesDir.c_str());
        }
    }

    // 2. Load the ticking clock (two ping-pong slots so a fading clock never collides with the next).
    const std::filesystem::path clockFile(clockPath);
    if (!std::filesystem::exists(clockFile, error)) {
        std::printf("[Audio] WARNING: ticking clock file not found: %s\n", clockPath.c_str());
    } else {
        bool allLoaded = true;
        for (Impl::ClockSlot& slot : impl_->clockSlots) {
            const ma_result result = initSoundFromPath(&impl_->engine, clockFile, MA_SOUND_FLAG_DECODE, &slot.sound);
            if (result != MA_SUCCESS) {
                allLoaded = false;
                std::printf("[Audio] WARNING: could not decode ticking clock '%s' (err %d)\n",
                            clockPath.c_str(), static_cast<int>(result));
                break;
            }
            slot.initialized = true;
            ma_sound_set_spatialization_enabled(&slot.sound, MA_FALSE);
            ma_sound_set_looping(&slot.sound, MA_TRUE);
        }
        if (allLoaded) {
            float clockLengthSeconds = 0.0F;
            ma_sound_get_length_in_seconds(&impl_->clockSlots[0].sound, &clockLengthSeconds);
            impl_->clockAvailable = true;
            std::printf("[Audio] Ticking clock loaded: %s (%.2f s, looped 2D)\n",
                        clockFile.filename().string().c_str(), clockLengthSeconds);
        } else {
            for (Impl::ClockSlot& slot : impl_->clockSlots) {
                if (slot.initialized) {
                    ma_sound_uninit(&slot.sound);
                    slot.initialized = false;
                }
            }
        }
    }

    return true;
}

// Loads the four gameplay sound effects. Does nothing if init() failed. Called once by main().
void AudioSystem::initEffects(const std::string& footstepsPath, const std::string& interactPath,
                              const std::string& switchPath, const std::string& boundaryPath) {
    if (!impl_->running) return;
    impl_->loadEffect(impl_->footsteps, footstepsPath, "footsteps", true);
    impl_->loadEffect(impl_->interactSfx, interactPath, "interaction", false);
    impl_->loadEffect(impl_->sceneSwitchSfx, switchPath, "scene switch", false);
    impl_->loadEffect(impl_->boundarySfx, boundaryPath, "boundary hit", false);
}

// Starts the looping background music. The file is long, so it is streamed from disk
// (MA_SOUND_FLAG_STREAM) and is 2D (no spatialization). Called once by main() after init().
void AudioSystem::initMusic(const std::string& musicPath) {
    if (!impl_->running) return;
    const std::filesystem::path path(musicPath);
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        std::printf("[Audio] WARNING: background music not found: %s\n", musicPath.c_str());
        return;
    }
    const ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (initSoundFromPath(&impl_->engine, path, flags, &impl_->music.sound) != MA_SUCCESS) {
        std::printf("[Audio] WARNING: could not load background music: %s\n", musicPath.c_str());
        return;
    }
    impl_->music.initialized = true;
    ma_sound_set_looping(&impl_->music.sound, MA_TRUE);
    ma_sound_start(&impl_->music.sound);
    std::printf("[Audio] Background music playing (looped): %s\n", path.filename().string().c_str());
}

// Music loudness 0..1 (multiplied by the master volume by the engine).
void AudioSystem::setMusicVolume(float volume) {
    if (!impl_->running || !impl_->music.initialized) return;
    ma_sound_set_volume(&impl_->music.sound, std::clamp(volume, 0.0F, 1.0F));
}

// Master volume 0..1: the miniaudio engine multiplies every sound it mixes by this value.
void AudioSystem::setMasterVolume(float volume) {
    if (!impl_->running) return;
    ma_engine_set_volume(&impl_->engine, std::clamp(volume, 0.0F, 1.0F));
}

// Stops and releases every sound, then the engine (sounds must be released before the engine).
// Called by the destructor and at the end of main().
void AudioSystem::shutdown() {
    if (!impl_->running) return;
    impl_->activeQuote.reset();
    impl_->activeClock.reset();
    impl_->quotes.clear();
    for (Impl::EffectSound* effect :
         {&impl_->footsteps, &impl_->interactSfx, &impl_->sceneSwitchSfx, &impl_->boundarySfx, &impl_->music}) {
        if (effect->initialized) {
            ma_sound_stop(&effect->sound);
            ma_sound_uninit(&effect->sound);
            effect->initialized = false;
        }
    }
    impl_->walkingActive = false;
    for (Impl::ClockSlot& slot : impl_->clockSlots) {
        if (slot.initialized) {
            ma_sound_stop(&slot.sound);
            ma_sound_uninit(&slot.sound);
            slot.initialized = false;
        }
        slot.active = false;
        slot.fadingOut = false;
    }
    impl_->clockAvailable = false;
    impl_->shuffleOrder.clear();
    impl_->shufflePos = 0;
    impl_->lastQuoteIndex.reset();
    impl_->running = false;
    ma_engine_uninit(&impl_->engine);
}

// Called every frame by updateDoom() in NavigationDemoGL.cpp.
// listenerPos / listenerForward: the camera's position and facing (the "ears").
// doomVoicePos / doomPresent: where Doom is, and whether he is in the Library right now.
// voiceVolume / clockVolume: the current volumes from DoomStalkerConfig (0..1).
// It moves the listener, keeps the active quote on Doom, applies volumes, and advances fade-outs.
void AudioSystem::update(float deltaSeconds, Vec3 listenerPos, Vec3 listenerForward,
                         Vec3 doomVoicePos, bool doomPresent, float voiceVolume, float clockVolume) {
    if (!impl_->running) return;

    // Listener 0 = the player's ears, placed at the camera.
    ma_engine_listener_set_position(&impl_->engine, 0, listenerPos.x, listenerPos.y, listenerPos.z);
    ma_engine_listener_set_direction(&impl_->engine, 0, listenerForward.x, listenerForward.y, listenerForward.z);

    if (impl_->activeQuote.has_value()) {
        Impl::QuoteEntry& quote = *impl_->quotes[*impl_->activeQuote];
        if (!quote.fadingOut) {
            if (ma_sound_is_playing(&quote.sound) == MA_TRUE) {
                quote.baseVolume = std::clamp(voiceVolume, 0.0F, 1.0F);
                ma_sound_set_volume(&quote.sound, quote.baseVolume);
                if (doomPresent) {
                    ma_sound_set_position(&quote.sound, doomVoicePos.x, doomVoicePos.y, doomVoicePos.z);
                }
            } else {
                impl_->activeQuote.reset(); // the quote finished playing on its own
            }
        }
    }

    if (impl_->activeClock.has_value()) {
        Impl::ClockSlot& slot = impl_->clockSlots[*impl_->activeClock];
        if (slot.active && !slot.fadingOut) {
            slot.baseVolume = std::clamp(clockVolume, 0.0F, 1.0F);
            ma_sound_set_volume(&slot.sound, slot.baseVolume);
        }
    }

    // Fades are time-based. The step is capped at 0.1 s so a long frame (e.g. window drag) does not
    // cut a fade short in one jump.
    const float clampedSeconds = std::clamp(deltaSeconds, 0.0F, 0.1F);
    if (clampedSeconds <= 0.0F) return;

    for (const std::unique_ptr<Impl::QuoteEntry>& quotePtr : impl_->quotes) {
        Impl::QuoteEntry& quote = *quotePtr;
        if (!quote.fadingOut) continue;
        quote.fadeLeft -= clampedSeconds;
        if (quote.fadeLeft <= 0.0F || ma_sound_is_playing(&quote.sound) == MA_FALSE) {
            ma_sound_stop(&quote.sound);
            quote.fadingOut = false;
            quote.fadeLeft = 0.0F;
        } else {
            // Linear fade: volume goes from baseVolume down to 0 as fadeLeft goes to 0.
            const float ratio = quote.fadeLeft / std::max(quote.fadeDuration, 1e-4F);
            ma_sound_set_volume(&quote.sound, quote.baseVolume * ratio);
        }
    }

    for (Impl::ClockSlot& slot : impl_->clockSlots) {
        if (!slot.fadingOut) continue;
        slot.fadeLeft -= clampedSeconds;
        if (slot.fadeLeft <= 0.0F) {
            ma_sound_stop(&slot.sound);
            slot.active = false;
            slot.fadingOut = false;
            slot.fadeLeft = 0.0F;
        } else {
            const float ratio = slot.fadeLeft / std::max(slot.fadeDuration, 1e-4F);
            ma_sound_set_volume(&slot.sound, slot.baseVolume * ratio);
        }
    }
}

// Called by the Doom stalker's onAppear event (initDoom() in NavigationDemoGL.cpp) each time Doom
// appears at a new spawn point. Starts the ticking clock and a shuffled voice line at his position.
// Returns the voice line's length in seconds; the demo passes it to DoomStalker::extendStayForAudio()
// so he does not teleport in the middle of a sentence.
float AudioSystem::startDoomAppearance(Vec3 voicePos, float voiceVolume, float clockVolume,
                                       float minDistance, float maxDistance) {
    if (!impl_->running) return 0.0F;

    // Start the 2D looped ticking clock alongside the voice line.
    impl_->startClockSlot(clockVolume);

    const std::optional<std::size_t> nextIndex = impl_->nextShuffledQuote();
    if (!nextIndex.has_value()) return 0.0F;

    Impl::QuoteEntry& quote = *impl_->quotes[*nextIndex];
    ma_sound_stop(&quote.sound);
    ma_sound_seek_to_pcm_frame(&quote.sound, 0);
    quote.fadingOut = false;
    quote.fadeLeft = 0.0F;
    quote.baseVolume = std::clamp(voiceVolume, 0.0F, 1.0F);
    // NOTE: init() set every quote's attenuation model to "none" (and rolloff to 0), so these
    // min/max distances do not change how loud the voice is; the voice is only panned left/right.
    ma_sound_set_min_distance(&quote.sound, std::max(minDistance, 0.1F));
    ma_sound_set_max_distance(&quote.sound, std::max(maxDistance, minDistance + 0.1F));
    ma_sound_set_position(&quote.sound, voicePos.x, voicePos.y, voicePos.z);
    ma_sound_set_volume(&quote.sound, quote.baseVolume);
    ma_sound_start(&quote.sound);
    impl_->activeQuote = *nextIndex;

    std::printf("[Audio] Doom speaks: %s (%.2f s)\n", quote.filename.c_str(), quote.durationSeconds);
    std::fflush(stdout);
    return quote.durationSeconds;
}

// Called through playSting() in NavigationDemoGL.cpp when the player first looks at Doom (onSeen):
// makes sure the ticking clock is running, without restarting it if it already is.
void AudioSystem::playSting(float clockVolume) {
    if (!impl_->running) return;
    if (impl_->activeClock.has_value()) {
        const Impl::ClockSlot& slot = impl_->clockSlots[*impl_->activeClock];
        if (slot.active && !slot.fadingOut) return;
    }
    impl_->startClockSlot(clockVolume);
}

// Stops Doom's voice and the clock. fadeSeconds > 0 fades them out (used when he is about to
// teleport); 0 cuts them at once (used on a scene switch, or when horror mode / the stalker is
// turned off).
void AudioSystem::stopDoomAudio(float fadeSeconds) {
    if (!impl_->running) return;

    if (fadeSeconds <= 0.0F) {
        impl_->activeQuote.reset();
        impl_->activeClock.reset();
        for (const std::unique_ptr<Impl::QuoteEntry>& quotePtr : impl_->quotes) {
            ma_sound_stop(&quotePtr->sound);
            quotePtr->fadingOut = false;
            quotePtr->fadeLeft = 0.0F;
        }
        for (Impl::ClockSlot& slot : impl_->clockSlots) {
            if (slot.initialized) ma_sound_stop(&slot.sound);
            slot.active = false;
            slot.fadingOut = false;
            slot.fadeLeft = 0.0F;
        }
        return;
    }

    if (impl_->activeQuote.has_value()) {
        Impl::QuoteEntry& quote = *impl_->quotes[*impl_->activeQuote];
        if (ma_sound_is_playing(&quote.sound) == MA_TRUE) {
            quote.fadingOut = true;
            quote.fadeDuration = fadeSeconds;
            quote.fadeLeft = fadeSeconds;
        }
        impl_->activeQuote.reset();
    }

    if (impl_->activeClock.has_value()) {
        Impl::ClockSlot& slot = impl_->clockSlots[*impl_->activeClock];
        if (slot.active) {
            slot.fadingOut = true;
            slot.fadeDuration = fadeSeconds;
            slot.fadeLeft = fadeSeconds;
        }
        impl_->activeClock.reset();
    }
}

// Starts the looping footsteps sound when the player starts walking and stops it when they stop.
// Called every frame by main() with whether WASD is moving the player.
void AudioSystem::setWalking(bool walking, float volume) {
    if (!impl_->running || !impl_->footsteps.initialized) return;
    if (walking && !impl_->walkingActive) {
        ma_sound_set_volume(&impl_->footsteps.sound, std::clamp(volume, 0.0F, 1.0F));
        ma_sound_start(&impl_->footsteps.sound);
        impl_->walkingActive = true;
    } else if (!walking && impl_->walkingActive) {
        ma_sound_stop(&impl_->footsteps.sound);
        impl_->walkingActive = false;
    }
}

// One-shot sound when an E interaction starts (called from the E-key handler in NavigationDemoGL.cpp).
// Stop + rewind + start, so pressing again restarts the sound instead of overlapping it.
void AudioSystem::playInteract(float volume) {
    if (!impl_->running || !impl_->interactSfx.initialized) return;
    ma_sound_stop(&impl_->interactSfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->interactSfx.sound, 0);
    ma_sound_set_volume(&impl_->interactSfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->interactSfx.sound);
}

// One-shot "whoosh" when the player switches scenes.
void AudioSystem::playSceneSwitch(float volume) {
    if (!impl_->running || !impl_->sceneSwitchSfx.initialized) return;
    ma_sound_stop(&impl_->sceneSwitchSfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->sceneSwitchSfx.sound, 0);
    ma_sound_set_volume(&impl_->sceneSwitchSfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->sceneSwitchSfx.sound);
}

// One-shot thud when the player walks into a scene boundary.
void AudioSystem::playBoundaryHit(float volume) {
    if (!impl_->running || !impl_->boundarySfx.initialized) return;
    ma_sound_stop(&impl_->boundarySfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->boundarySfx.sound, 0);
    ma_sound_set_volume(&impl_->boundarySfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->boundarySfx.sound);
}

// Number of Doom voice lines that loaded successfully.
std::size_t AudioSystem::quoteCount() const { return impl_->quotes.size(); }

// True if the ticking clock file loaded.
bool AudioSystem::hasClock() const { return impl_->clockAvailable; }

} // namespace sanctum
