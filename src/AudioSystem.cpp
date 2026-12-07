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

bool isMp3File(const std::filesystem::directory_entry& entry) {
    std::error_code ec;
    if (!entry.is_regular_file(ec)) return false;
    std::string ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".mp3";
}

bool lessCaseInsensitive(const std::filesystem::path& a, const std::filesystem::path& b) {
    const std::string sa = a.filename().string();
    const std::string sb = b.filename().string();
    const std::size_t n = std::min(sa.size(), sb.size());
    for (std::size_t i = 0; i < n; ++i) {
        const auto ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(sa[i])));
        const auto cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(sb[i])));
        if (ca != cb) return ca < cb;
    }
    return sa.size() < sb.size();
}

ma_result initSoundFromPath(ma_engine* engine, const std::filesystem::path& path, ma_uint32 flags, ma_sound* sound) {
#ifdef _WIN32
    return ma_sound_init_from_file_w(engine, path.wstring().c_str(), flags, nullptr, nullptr, sound);
#else
    return ma_sound_init_from_file(engine, path.string().c_str(), flags, nullptr, nullptr, sound);
#endif
}

} // namespace

struct AudioSystem::Impl {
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

    ma_engine engine{};
    bool running{false};

    std::vector<std::unique_ptr<QuoteEntry>> quotes;
    std::array<ClockSlot, 2> clockSlots{};
    bool clockAvailable{false};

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
    bool walkingActive{false};

    void loadEffect(EffectSound& dst, const std::string& path, const char* label, bool loop) {
        std::error_code ec;
        const std::filesystem::path file(path);
        if (!std::filesystem::exists(file, ec)) {
            std::printf("[Audio] WARNING: %s sound file not found: %s\n", label, path.c_str());
            return;
        }
        const ma_result res = initSoundFromPath(&engine, file, MA_SOUND_FLAG_DECODE, &dst.sound);
        if (res != MA_SUCCESS) {
            std::printf("[Audio] WARNING: could not decode %s '%s' (err %d)\n", label, path.c_str(),
                        static_cast<int>(res));
            return;
        }
        dst.initialized = true;
        ma_sound_set_spatialization_enabled(&dst.sound, MA_FALSE);
        ma_sound_set_looping(&dst.sound, loop ? MA_TRUE : MA_FALSE);
        float len = 0.0F;
        ma_sound_get_length_in_seconds(&dst.sound, &len);
        std::printf("[Audio] %s loaded: %s (%.2f s)\n", label, file.filename().string().c_str(), len);
    }

    std::mt19937 rng{std::random_device{}()};
    std::vector<std::size_t> shuffleOrder;
    std::size_t shufflePos{0};
    std::optional<std::size_t> lastQuoteIndex;

    std::optional<std::size_t> activeQuote;
    std::optional<std::size_t> activeClock;

    std::optional<std::size_t> nextShuffledQuote() {
        if (quotes.empty()) return std::nullopt;
        if (quotes.size() == 1) {
            lastQuoteIndex = 0;
            return 0;
        }
        if (shufflePos >= shuffleOrder.size()) {
            shuffleOrder.resize(quotes.size());
            for (std::size_t i = 0; i < quotes.size(); ++i) {
                shuffleOrder[i] = i;
            }
            std::shuffle(shuffleOrder.begin(), shuffleOrder.end(), rng);
            if (lastQuoteIndex.has_value() && shuffleOrder.front() == *lastQuoteIndex) {
                const std::size_t swapIdx =
                    std::uniform_int_distribution<std::size_t>(1, shuffleOrder.size() - 1)(rng);
                std::swap(shuffleOrder[0], shuffleOrder[swapIdx]);
            }
            shufflePos = 0;
        }
        const std::size_t idx = shuffleOrder[shufflePos++];
        lastQuoteIndex = idx;
        return idx;
    }

    void startClockSlot(float clockVolume) {
        if (!clockAvailable) return;
        std::size_t slotIdx = 0;
        if (activeClock.has_value() && *activeClock == 0) {
            slotIdx = 1;
        } else if (clockSlots[0].fadingOut && !clockSlots[1].fadingOut) {
            slotIdx = 1;
        }
        ClockSlot& slot = clockSlots[slotIdx];
        if (!slot.initialized) return;

        ma_sound_stop(&slot.sound);
        ma_sound_seek_to_pcm_frame(&slot.sound, 0);
        slot.active = true;
        slot.fadingOut = false;
        slot.fadeLeft = 0.0F;
        slot.baseVolume = std::clamp(clockVolume, 0.0F, 1.0F);
        ma_sound_set_volume(&slot.sound, slot.baseVolume);
        ma_sound_start(&slot.sound);
        activeClock = slotIdx;
    }
};

AudioSystem::AudioSystem() : impl_(std::make_unique<Impl>()) {}

AudioSystem::~AudioSystem() { shutdown(); }

bool AudioSystem::init(const std::string& quotesDir, const std::string& clockPath) {
    shutdown();

    const ma_result engRes = ma_engine_init(nullptr, &impl_->engine);
    if (engRes != MA_SUCCESS) {
        std::printf("[Audio] WARNING: could not initialize audio engine (%d); Doom audio disabled\n",
                    static_cast<int>(engRes));
        return false;
    }
    ma_engine_listener_set_world_up(&impl_->engine, 0, 0.0F, 1.0F, 0.0F);
    impl_->running = true;

    // 1. Load every .mp3 in quotesDir.
    std::error_code ec;
    const std::filesystem::path dirPath(quotesDir);
    if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) {
        std::printf("[Audio] WARNING: Doom quotes folder not found: %s\n", quotesDir.c_str());
    } else {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
            if (isMp3File(entry)) files.push_back(entry.path());
        }
        if (ec) {
            std::printf("[Audio] WARNING: error reading Doom quotes folder %s (%s)\n",
                        quotesDir.c_str(), ec.message().c_str());
        }
        std::sort(files.begin(), files.end(), lessCaseInsensitive);

        for (const std::filesystem::path& file : files) {
            auto entry = std::make_unique<Impl::QuoteEntry>();
            entry->filename = file.filename().string();
            const ma_result res = initSoundFromPath(&impl_->engine, file, MA_SOUND_FLAG_DECODE, &entry->sound);
            if (res != MA_SUCCESS) {
                std::printf("[Audio] WARNING: skipping unreadable Doom quote '%s' (err %d)\n",
                            entry->filename.c_str(), static_cast<int>(res));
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
    if (!std::filesystem::exists(clockFile, ec)) {
        std::printf("[Audio] WARNING: ticking clock file not found: %s\n", clockPath.c_str());
    } else {
        bool allLoaded = true;
        for (Impl::ClockSlot& slot : impl_->clockSlots) {
            const ma_result res = initSoundFromPath(&impl_->engine, clockFile, MA_SOUND_FLAG_DECODE, &slot.sound);
            if (res != MA_SUCCESS) {
                allLoaded = false;
                std::printf("[Audio] WARNING: could not decode ticking clock '%s' (err %d)\n",
                            clockPath.c_str(), static_cast<int>(res));
                break;
            }
            slot.initialized = true;
            ma_sound_set_spatialization_enabled(&slot.sound, MA_FALSE);
            ma_sound_set_looping(&slot.sound, MA_TRUE);
        }
        if (allLoaded) {
            float clockLen = 0.0F;
            ma_sound_get_length_in_seconds(&impl_->clockSlots[0].sound, &clockLen);
            impl_->clockAvailable = true;
            std::printf("[Audio] Ticking clock loaded: %s (%.2f s, looped 2D)\n",
                        clockFile.filename().string().c_str(), clockLen);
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

void AudioSystem::initEffects(const std::string& footstepsPath, const std::string& interactPath,
                              const std::string& switchPath, const std::string& boundaryPath) {
    if (!impl_->running) return;
    impl_->loadEffect(impl_->footsteps, footstepsPath, "footsteps", true);
    impl_->loadEffect(impl_->interactSfx, interactPath, "interaction", false);
    impl_->loadEffect(impl_->sceneSwitchSfx, switchPath, "scene switch", false);
    impl_->loadEffect(impl_->boundarySfx, boundaryPath, "boundary hit", false);
}

void AudioSystem::shutdown() {
    if (!impl_->running) return;
    impl_->activeQuote.reset();
    impl_->activeClock.reset();
    impl_->quotes.clear();
    for (Impl::EffectSound* fx :
         {&impl_->footsteps, &impl_->interactSfx, &impl_->sceneSwitchSfx, &impl_->boundarySfx}) {
        if (fx->initialized) {
            ma_sound_stop(&fx->sound);
            ma_sound_uninit(&fx->sound);
            fx->initialized = false;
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

void AudioSystem::update(float deltaSeconds, Vec3 listenerPos, Vec3 listenerForward,
                         Vec3 doomVoicePos, bool doomPresent, float voiceVolume, float clockVolume) {
    if (!impl_->running) return;

    ma_engine_listener_set_position(&impl_->engine, 0, listenerPos.x, listenerPos.y, listenerPos.z);
    ma_engine_listener_set_direction(&impl_->engine, 0, listenerForward.x, listenerForward.y, listenerForward.z);

    if (impl_->activeQuote.has_value()) {
        Impl::QuoteEntry& q = *impl_->quotes[*impl_->activeQuote];
        if (!q.fadingOut) {
            if (ma_sound_is_playing(&q.sound) == MA_TRUE) {
                q.baseVolume = std::clamp(voiceVolume, 0.0F, 1.0F);
                ma_sound_set_volume(&q.sound, q.baseVolume);
                if (doomPresent) {
                    ma_sound_set_position(&q.sound, doomVoicePos.x, doomVoicePos.y, doomVoicePos.z);
                }
            } else {
                impl_->activeQuote.reset();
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

    const float dt = std::clamp(deltaSeconds, 0.0F, 0.1F);
    if (dt <= 0.0F) return;

    for (const std::unique_ptr<Impl::QuoteEntry>& qPtr : impl_->quotes) {
        Impl::QuoteEntry& q = *qPtr;
        if (!q.fadingOut) continue;
        q.fadeLeft -= dt;
        if (q.fadeLeft <= 0.0F || ma_sound_is_playing(&q.sound) == MA_FALSE) {
            ma_sound_stop(&q.sound);
            q.fadingOut = false;
            q.fadeLeft = 0.0F;
        } else {
            const float ratio = q.fadeLeft / std::max(q.fadeDuration, 1e-4F);
            ma_sound_set_volume(&q.sound, q.baseVolume * ratio);
        }
    }

    for (Impl::ClockSlot& slot : impl_->clockSlots) {
        if (!slot.fadingOut) continue;
        slot.fadeLeft -= dt;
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

float AudioSystem::startDoomAppearance(Vec3 voicePos, float voiceVolume, float clockVolume,
                                       float minDistance, float maxDistance) {
    if (!impl_->running) return 0.0F;

    // Start the 2D looped ticking clock alongside the voice line.
    impl_->startClockSlot(clockVolume);

    const std::optional<std::size_t> nextIdx = impl_->nextShuffledQuote();
    if (!nextIdx.has_value()) return 0.0F;

    Impl::QuoteEntry& q = *impl_->quotes[*nextIdx];
    ma_sound_stop(&q.sound);
    ma_sound_seek_to_pcm_frame(&q.sound, 0);
    q.fadingOut = false;
    q.fadeLeft = 0.0F;
    q.baseVolume = std::clamp(voiceVolume, 0.0F, 1.0F);
    ma_sound_set_min_distance(&q.sound, std::max(minDistance, 0.1F));
    ma_sound_set_max_distance(&q.sound, std::max(maxDistance, minDistance + 0.1F));
    ma_sound_set_position(&q.sound, voicePos.x, voicePos.y, voicePos.z);
    ma_sound_set_volume(&q.sound, q.baseVolume);
    ma_sound_start(&q.sound);
    impl_->activeQuote = *nextIdx;

    std::printf("[Audio] Doom speaks: %s (%.2f s)\n", q.filename.c_str(), q.durationSeconds);
    std::fflush(stdout);
    return q.durationSeconds;
}

void AudioSystem::playSting(float clockVolume) {
    if (!impl_->running) return;
    if (impl_->activeClock.has_value()) {
        const Impl::ClockSlot& slot = impl_->clockSlots[*impl_->activeClock];
        if (slot.active && !slot.fadingOut) return;
    }
    impl_->startClockSlot(clockVolume);
}

void AudioSystem::stopDoomAudio(float fadeSeconds) {
    if (!impl_->running) return;

    if (fadeSeconds <= 0.0F) {
        impl_->activeQuote.reset();
        impl_->activeClock.reset();
        for (const std::unique_ptr<Impl::QuoteEntry>& qPtr : impl_->quotes) {
            ma_sound_stop(&qPtr->sound);
            qPtr->fadingOut = false;
            qPtr->fadeLeft = 0.0F;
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
        Impl::QuoteEntry& q = *impl_->quotes[*impl_->activeQuote];
        if (ma_sound_is_playing(&q.sound) == MA_TRUE) {
            q.fadingOut = true;
            q.fadeDuration = fadeSeconds;
            q.fadeLeft = fadeSeconds;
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

void AudioSystem::playInteract(float volume) {
    if (!impl_->running || !impl_->interactSfx.initialized) return;
    ma_sound_stop(&impl_->interactSfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->interactSfx.sound, 0);
    ma_sound_set_volume(&impl_->interactSfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->interactSfx.sound);
}

void AudioSystem::playSceneSwitch(float volume) {
    if (!impl_->running || !impl_->sceneSwitchSfx.initialized) return;
    ma_sound_stop(&impl_->sceneSwitchSfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->sceneSwitchSfx.sound, 0);
    ma_sound_set_volume(&impl_->sceneSwitchSfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->sceneSwitchSfx.sound);
}

void AudioSystem::playBoundaryHit(float volume) {
    if (!impl_->running || !impl_->boundarySfx.initialized) return;
    ma_sound_stop(&impl_->boundarySfx.sound);
    ma_sound_seek_to_pcm_frame(&impl_->boundarySfx.sound, 0);
    ma_sound_set_volume(&impl_->boundarySfx.sound, std::clamp(volume, 0.0F, 1.0F));
    ma_sound_start(&impl_->boundarySfx.sound);
}

std::size_t AudioSystem::quoteCount() const { return impl_->quotes.size(); }

bool AudioSystem::hasClock() const { return impl_->clockAvailable; }

} // namespace sanctum
