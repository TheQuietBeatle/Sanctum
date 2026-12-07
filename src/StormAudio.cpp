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

std::size_t framesIn(float seconds) { return static_cast<std::size_t>(seconds * static_cast<float>(sampleRate)); }

} // namespace

struct StormAudio::Impl {
    struct Voice {
        std::size_t clap{0};
        std::size_t position{0};
        float volume{0.0F};
        bool active{false};
    };

    std::array<std::vector<float>, claps.size()> clapSound; // interleaved, faded at both ends
    std::vector<float> rainSound;                           // interleaved, loops without a seam

    ma_device device{};
    bool running{false};

    std::mutex mutex; // guards everything below, shared with the device's thread
    std::array<Voice, 4> voices{};
    std::size_t rainPosition{0};
    float rainTarget{0.0F};
    float rainLevel{0.0F};
    float masterTarget{0.0F};
    float masterLevel{0.0F};

    std::mt19937 rng{std::random_device{}()};
    std::size_t lastClap{claps.size()};

    static void callback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount) {
        static_cast<Impl*>(device->pUserData)->mix(static_cast<float*>(output), frameCount);
    }

    // `out` arrives silent.
    void mix(float* out, ma_uint32 frameCount) {
        const std::lock_guard<std::mutex> lock(mutex);
        constexpr float smoothing = 1.0F / (0.25F * static_cast<float>(sampleRate)); // about 0.25 s
        const std::size_t rainFrames = rainSound.size() / channels;
        for (ma_uint32 f = 0; f < frameCount; ++f) {
            rainLevel += (rainTarget - rainLevel) * smoothing;
            masterLevel += (masterTarget - masterLevel) * smoothing;
            float left = rainSound[rainPosition * channels] * rainLevel;
            float right = rainSound[rainPosition * channels + 1] * rainLevel;
            rainPosition = (rainPosition + 1) % rainFrames;
            for (Voice& v : voices) {
                if (!v.active) continue;
                const std::vector<float>& sound = clapSound[v.clap];
                left += sound[v.position * channels] * v.volume;
                right += sound[v.position * channels + 1] * v.volume;
                if (++v.position >= sound.size() / channels) v.active = false;
            }
            out[f * channels] = std::clamp(left * masterLevel, -1.0F, 1.0F);
            out[f * channels + 1] = std::clamp(right * masterLevel, -1.0F, 1.0F);
        }
    }

    // Cuts the claps and the rain loop out of the whole recording.
    bool cut(const float* data, std::size_t frames) {
        if (framesIn(rain.to) > frames) return false;
        for (std::size_t i = 0; i < claps.size(); ++i) {
            const std::size_t from = framesIn(claps[i].from);
            const std::size_t count = framesIn(claps[i].to) - from;
            std::vector<float>& sound = clapSound[i];
            sound.assign(data + from * channels, data + (from + count) * channels);
            for (std::size_t f = 0; f < count; ++f) {
                const float in = static_cast<float>(f) / static_cast<float>(framesIn(clapFadeIn));
                const float out = static_cast<float>(count - f) / static_cast<float>(framesIn(clapFadeOut));
                const float gain = std::min({1.0F, in, out});
                sound[f * channels] *= gain;
                sound[f * channels + 1] *= gain;
            }
        }
        const std::size_t from = framesIn(rain.from);
        const std::size_t fade = framesIn(rainCrossfade);
        const std::size_t count = framesIn(rain.to) - from - fade;
        rainSound.assign(data + from * channels, data + (from + count) * channels);
        // The first `fade` frames start as the audio just past the loop's end.
        for (std::size_t f = 0; f < fade; ++f) {
            const float t = static_cast<float>(f) / static_cast<float>(fade);
            for (std::size_t c = 0; c < channels; ++c) {
                float& sample = rainSound[f * channels + c];
                sample = sample * t + data[(from + count + f) * channels + c] * (1.0F - t);
            }
        }
        return true;
    }
};

StormAudio::StormAudio() : impl_(std::make_unique<Impl>()) {}

StormAudio::~StormAudio() { shutdown(); }

bool StormAudio::init(const std::string& path) {
    ma_decoder_config decoding = ma_decoder_config_init(ma_format_f32, channels, sampleRate);
    ma_uint64 frames = 0;
    void* data = nullptr;
    if (ma_decode_file(path.c_str(), &decoding, &frames, &data) != MA_SUCCESS) {
        std::printf("[Audio] could not read %s: no storm sound\n", path.c_str());
        return false;
    }
    const bool cut = impl_->cut(static_cast<const float*>(data), static_cast<std::size_t>(frames));
    ma_free(data, nullptr);
    if (!cut) {
        std::printf("[Audio] %s is shorter than expected: no storm sound\n", path.c_str());
        return false;
    }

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

void StormAudio::shutdown() {
    if (!impl_->running) return;
    impl_->running = false;
    ma_device_uninit(&impl_->device);
}

void StormAudio::thunder(float volume) {
    if (!impl_->running) return;
    std::size_t clap = std::uniform_int_distribution<std::size_t>(0, claps.size() - 1)(impl_->rng);
    if (clap == impl_->lastClap) clap = (clap + 1) % claps.size();
    impl_->lastClap = clap;

    const std::lock_guard<std::mutex> lock(impl_->mutex);
    // A free voice, else the one furthest along.
    Impl::Voice* slot = &impl_->voices[0];
    for (Impl::Voice& v : impl_->voices) {
        if (!v.active) {
            slot = &v;
            break;
        }
        if (v.position > slot->position) slot = &v;
    }
    *slot = {clap, 0, std::clamp(volume, 0.0F, 1.0F), true};
}

void StormAudio::update(float rainVolume, bool audible) {
    if (!impl_->running) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->rainTarget = std::clamp(rainVolume, 0.0F, 1.0F);
    impl_->masterTarget = audible ? 1.0F : 0.0F;
    // Once faded out, forget the claps so none resumes on the way back.
    if (!audible && impl_->masterLevel < 0.01F) {
        for (Impl::Voice& v : impl_->voices) v.active = false;
    }
}

} // namespace sanctum
