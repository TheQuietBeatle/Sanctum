// StormAudio.cpp
// Implements StormAudio (see StormAudio.hpp): the rain loop and the thunder claps of the
// Library's lightning storm.
//
// One recording (assets/audio/jci-21-rain-and-thunder-sfx-12820.mp3) is decoded into memory at
// start-up and cut into four thunder claps and a seamless rain loop. A miniaudio playback device
// then calls mix() on its own audio thread to fill the speakers' buffer, sample by sample.
// NavigationDemoGL.cpp owns one instance (gStormAudio): main() calls init(); playThunder()
// calls thunder() after each lightning flash (StormSystem's onThunder event); updateDoom()
// calls update() every frame with the rain volume and whether the player is in the Library.
//
// This file also holds miniaudio's implementation (MINIAUDIO_IMPLEMENTATION), which
// AudioSystem.cpp uses too. Spec, Bonus: the thunder and the rain are two of the sound effects.
#define NOMINMAX // miniaudio includes windows.h, whose min/max macros break std::min/max
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include "StormAudio.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <random>
#include <vector>

namespace sanctum {
namespace {

// Output format: 44,100 samples per second, stereo (2 channels).
constexpr ma_uint32 sampleRate = 44100;
constexpr ma_uint32 channels = 2;

// Where things are in the recording, in seconds (measured from its loudness over time).
struct Span {
    float from;
    float to;
};
constexpr std::array<Span, 4> claps{{{6.9F, 10.4F}, {14.8F, 18.4F}, {26.95F, 31.0F}, {34.6F, 38.6F}}};
constexpr Span rain{39.0F, 48.8F};   // rain only
constexpr float rainCrossfade = 0.8F; // the loop's end blends into its start
constexpr float clapFadeIn = 0.05F;
constexpr float clapFadeOut = 0.6F;

// Converts a time in seconds into a number of audio frames (one frame = one left + one right sample).
std::size_t framesIn(float seconds) { return static_cast<std::size_t>(seconds * static_cast<float>(sampleRate)); }

} // namespace

struct StormAudio::Impl {
    // One thunder clap that is playing: which clap, how far into it (in frames), and how loud.
    struct Voice {
        std::size_t clap{0};
        std::size_t position{0};
        float volume{0.0F};
        bool active{false};
    };

    std::array<std::vector<float>, claps.size()> clapSound; // interleaved, faded at both ends
    std::vector<float> rainSound;                           // interleaved, loops without a seam

    // The miniaudio playback device (the speakers); it calls callback() from its own thread.
    ma_device device{};
    bool running{false};

    std::mutex mutex; // guards everything below, shared with the device's thread
    std::array<Voice, 4> voices{};
    std::size_t rainPosition{0};
    float rainTarget{0.0F};
    float rainLevel{0.0F};
    float masterTarget{0.0F};
    float userVolume{1.0F}; // the player's master volume / mute (guarded by the mutex)
    float masterLevel{0.0F};

    std::mt19937 rng{std::random_device{}()};
    std::size_t lastClap{claps.size()};

    // miniaudio calls this on the audio thread whenever it needs `frameCount` more frames.
    // pUserData was set to this Impl in init(), so it forwards to mix().
    static void callback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount) {
        static_cast<Impl*>(device->pUserData)->mix(static_cast<float*>(output), frameCount);
    }

    // `out` arrives silent.
    // Fills `out` with frameCount stereo frames: the rain loop plus every active clap, times the master
    // volume. Runs on the audio thread, so it locks the mutex that update() and thunder() also lock.
    void mix(float* out, ma_uint32 frameCount) {
        const std::lock_guard<std::mutex> lock(mutex);
        // Each frame, the levels move a small step toward their targets, so volume changes are smooth
        // instead of clicking.
        constexpr float smoothing = 1.0F / (0.25F * static_cast<float>(sampleRate)); // about 0.25 s
        const std::size_t rainFrames = rainSound.size() / channels;
        for (ma_uint32 frame = 0; frame < frameCount; ++frame) {
            rainLevel += (rainTarget - rainLevel) * smoothing;
            masterLevel += (masterTarget - masterLevel) * smoothing;
            float left = rainSound[rainPosition * channels] * rainLevel;
            float right = rainSound[rainPosition * channels + 1] * rainLevel;
            // advance and wrap around: the rain loops forever
            rainPosition = (rainPosition + 1) % rainFrames;
            for (Voice& voice : voices) {
                if (!voice.active) continue;
                const std::vector<float>& sound = clapSound[voice.clap];
                left += sound[voice.position * channels] * voice.volume;
                right += sound[voice.position * channels + 1] * voice.volume;
                if (++voice.position >= sound.size() / channels) voice.active = false;
            }
            // Clamp to the valid sample range [-1, 1], so overlapping claps cannot overflow.
            out[frame * channels] = std::clamp(left * masterLevel * userVolume, -1.0F, 1.0F);
            out[frame * channels + 1] = std::clamp(right * masterLevel * userVolume, -1.0F, 1.0F);
        }
    }

    // Cuts the claps and the rain loop out of the whole recording.
    // data: the whole decoded recording (interleaved stereo floats); frames: its length in frames.
    // Returns false if the recording is shorter than expected. Called once by init().
    bool cut(const float* data, std::size_t frames) {
        if (framesIn(rain.to) > frames) return false;
        for (std::size_t i = 0; i < claps.size(); ++i) {
            const std::size_t from = framesIn(claps[i].from);
            const std::size_t count = framesIn(claps[i].to) - from;
            std::vector<float>& sound = clapSound[i];
            // copy this clap's samples out of the recording
            sound.assign(data + from * channels, data + (from + count) * channels);
            for (std::size_t frame = 0; frame < count; ++frame) {
                const float fadeInGain = static_cast<float>(frame) / static_cast<float>(framesIn(clapFadeIn));
                const float fadeOutGain = static_cast<float>(count - frame) / static_cast<float>(framesIn(clapFadeOut));
                // Short fade-in at the start and a longer fade-out at the end, so the clap does not click.
                const float gain = std::min({1.0F, fadeInGain, fadeOutGain});
                sound[frame * channels] *= gain;
                sound[frame * channels + 1] *= gain;
            }
        }
        // The rain loop: the copy is shorter than the rain section by `fade` frames, and its first
        // `fade` frames are blended with the audio just after its end, so the end flows into the start.
        const std::size_t from = framesIn(rain.from);
        const std::size_t fade = framesIn(rainCrossfade);
        const std::size_t count = framesIn(rain.to) - from - fade;
        rainSound.assign(data + from * channels, data + (from + count) * channels);
        // The first `fade` frames start as the audio just past the loop's end.
        for (std::size_t frame = 0; frame < fade; ++frame) {
            const float blend = static_cast<float>(frame) / static_cast<float>(fade);
            for (std::size_t channel = 0; channel < channels; ++channel) {
                float& sample = rainSound[frame * channels + channel];
                // linear crossfade
                sample = sample * blend + data[(from + count + frame) * channels + channel] * (1.0F - blend);
            }
        }
        return true;
    }
};

StormAudio::StormAudio() : impl_(std::make_unique<Impl>()) {}

StormAudio::~StormAudio() { shutdown(); }

// Decodes the recording, cuts it, and starts the playback device.
// Returns false (and prints why) if the file or the sound device is missing; then every other
// call does nothing and the game runs without storm sound. Called once by main().
bool StormAudio::init(const std::string& path) {
    // Ask miniaudio to decode the MP3 into 32-bit float stereo at 44.1 kHz, whatever the file's format.
    ma_decoder_config decoding = ma_decoder_config_init(ma_format_f32, channels, sampleRate);
    ma_uint64 frames = 0;
    void* data = nullptr;
    if (ma_decode_file(path.c_str(), &decoding, &frames, &data) != MA_SUCCESS) {
        std::printf("[Audio] could not read %s: no storm sound\n", path.c_str());
        return false;
    }
    const bool cut = impl_->cut(static_cast<const float*>(data), static_cast<std::size_t>(frames));
    // the claps and rain were copied out, so the full recording can be freed
    ma_free(data, nullptr);
    if (!cut) {
        std::printf("[Audio] %s is shorter than expected: no storm sound\n", path.c_str());
        return false;
    }

    // Open a playback device in the same format; miniaudio will call Impl::callback to get samples.
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = channels;
    config.sampleRate = sampleRate;
    config.dataCallback = Impl::callback;
    config.pUserData = impl_.get();
    if (ma_device_init(nullptr, &config, &impl_->device) != MA_SUCCESS) {
        std::printf("[Audio] no sound device: no storm sound\n");
        return false;
    }
    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        ma_device_uninit(&impl_->device);
        std::printf("[Audio] the sound device did not start: no storm sound\n");
        return false;
    }
    impl_->running = true;
    std::printf("[Audio] storm sound: %.0f s recording, %zu thunder claps and a rain loop, on %s\n",
                static_cast<double>(frames) / sampleRate, claps.size(), impl_->device.playback.name);
    return true;
}

// Stops the playback device. Called by the destructor and at the end of main().
void StormAudio::shutdown() {
    if (!impl_->running) return;
    impl_->running = false;
    ma_device_uninit(&impl_->device);
}

// Plays one random thunder clap (never the same clap twice in a row) at `volume` (0..1).
// Called by playThunder() in NavigationDemoGL.cpp, a few seconds after each lightning flash.
void StormAudio::thunder(float volume) {
    if (!impl_->running) return;
    std::size_t clap = std::uniform_int_distribution<std::size_t>(0, claps.size() - 1)(impl_->rng);
    if (clap == impl_->lastClap) clap = (clap + 1) % claps.size();
    impl_->lastClap = clap;

    const std::lock_guard<std::mutex> lock(impl_->mutex);
    // A free voice, else the one furthest along.
    Impl::Voice* slot = &impl_->voices[0];
    for (Impl::Voice& voice : impl_->voices) {
        if (!voice.active) {
            slot = &voice;
            break;
        }
        if (voice.position > slot->position) slot = &voice;
    }
    // start the chosen clap from its first frame
    *slot = {clap, 0, std::clamp(volume, 0.0F, 1.0F), true};
}

// Called every frame by updateDoom(). rainVolume: rain loudness (0 when the storm is off).
// audible: false outside the Library, which fades everything out. mix() does the actual fading.
void StormAudio::update(float rainVolume, bool audible) {
    if (!impl_->running) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->rainTarget = std::clamp(rainVolume, 0.0F, 1.0F);
    impl_->masterTarget = audible ? 1.0F : 0.0F;
    // Once faded out, forget the claps so none resumes on the way back.
    if (!audible && impl_->masterLevel < 0.01F) {
        for (Impl::Voice& voice : impl_->voices) voice.active = false;
    }
}

// Sets the player's master volume (0 = muted). Called every frame by main().
void StormAudio::setMasterVolume(float volume) {
    if (!impl_->running) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->userVolume = std::clamp(volume, 0.0F, 1.0F);
}

} // namespace sanctum
