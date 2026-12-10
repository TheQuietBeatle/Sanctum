// StormSystem.hpp
// The Library's green lightning storm: its settings (StormConfig), the windows a bolt can be
// seen through, and the StormSystem class that times the strikes and builds each bolt.
// Logic only (no OpenGL), implemented in StormSystem.cpp; NavigationDemoGL.cpp owns one
// instance (gStorm), draws its effects and plays its thunder.
//
#pragma once

#include "sanctum/NavigationController.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <random>
#include <vector>

namespace sanctum {

// Every timing, colour and size of the green lightning storm over the Library in one place,
// for the horror-mode teammate. Colours are display sRGB 0..1 (converted to linear for
// lighting, like LibraryLighting); times in seconds, distances in metres.
struct StormConfig {
    bool enabled{true}; // false: no random strikes (forced ones still happen)

    // Random strikes of its own, besides the ones that carry Doom's teleports.
    float strikeMinSeconds{6.0F};
    float strikeMaxSeconds{15.0F};

    // The flashes of one strike: on, off, on, then a fade; sometimes a third short flicker
    // before the fade.
    float firstOnSeconds{0.06F};
    float offSeconds{0.08F};
    float secondOnSeconds{0.12F};
    float fadeSeconds{0.14F};
    float thirdFlashChance{0.4F};
    float thirdGapSeconds{0.03F};
    float thirdOnSeconds{0.04F};
    float thirdLevel{0.7F};
    float thirdFadeSeconds{0.10F};
    float firstFlashEventSeconds{0.03F}; // onFirstFlash fires this far into the first flash

    // Lightning light: directional, through the windows of the wall the bolt is behind.
    std::array<float, 3> lightColor{0.35F, 1.0F, 0.45F};
    float lightIntensity{2.5F};
    float lightOutward{0.55F};  // towards the light: this far out through the wall per 1 up (steep)
    float lightAlong{0.15F};    // and this far along the wall
    std::array<float, 3> ambient{0.045F, 0.06F, 0.048F}; // linear, at the peak of a flash

    // Window glass during a flash.
    std::array<float, 3> windowColor{0.55F, 1.0F, 0.68F};
    float windowEmissive{0.28F};
    float windowAlpha{0.65F};   // see-through glass turns this opaque at the peak

    // The bolt outside.
    std::array<float, 3> boltColor{0.5F, 1.0F, 0.6F};
    std::array<float, 3> boltCoreColor{1.0F, 1.0F, 1.0F};
    float boltBeyondWindow{3.0F};  // behind the glass it is seen through
    float boltRise{9.0F};          // its top this far above the point seen through the window
    float boltSpread{1.1F};        // sideways kink at the first midpoint (halves roughly each level)
    float boltWidth{0.8F};         // glow width of the trunk
    int boltBranchesMin{2};
    int boltBranchesMax{3};

    // Rain seen through the windows (0 = none).
    float rainAlpha{0.07F};
    float rainFlashAlpha{0.35F};   // brighter against a flash
    float rainSpeed{9.0F};         // m/s

    // Subtle green screen flash at the edges.
    std::array<float, 3> vignetteColor{0.2F, 1.0F, 0.3F};
    float vignetteStrength{0.16F};

    // playThunder() is called this long after each strike.
    float thunderMinSeconds{0.5F};
    float thunderMaxSeconds{2.5F};
    float thunderNearVolume{0.2F}; // 0..1, for the shortest delay,
    float thunderFarVolume{0.05F};  // and for the longest
    float rainVolume{0.1F};        // the steady rain heard in the Library (0 = none)

    unsigned seed{0}; // 0 = random each run
};

// A glazed opening of the Library that looks outside (measured on the hall model's glass).
// `wall` groups the openings that share one lightning-light mask.
enum class StormWall { East, West, South, North };
// One window: its centre, the direction pointing out of the building, and its half size.
struct StormWindow {
    StormWall wall;
    Vec3 center;
    Vec3 outward;     // unit, horizontal
    float halfWidth;
    float halfHeight;
};
constexpr std::size_t libraryStormWindowCount = 14;
[[nodiscard]] const std::array<StormWindow, libraryStormWindowCount>& libraryStormWindows();

// One straight piece of the bolt. `width` and `brightness` are relative to the trunk (1).
struct BoltSegment {
    Vec3 from;
    Vec3 to;
    float width;
    float brightness;
};

// The storm: schedules strikes, shapes their flashes, picks the window the bolt shows through
// and builds a new bolt for each. No drawing; driven by deltaTime.
class StormSystem {
public:
    explicit StormSystem(StormConfig config = {});

    // Advances the storm. Call every frame while the player is in the Library.
    void update(float deltaSeconds);
    // A strike now (debug key, or Doom teleporting). Restarts a strike already running.
    // The bolt goes behind a window `eye` is looking towards (`forward`), else any window.
    void strike(Vec3 eye, Vec3 forward);
    // Where the random strikes aim their bolts: set once per frame before update().
    void setViewer(Vec3 eye, Vec3 forward);
    // Drops the running strike and any thunder still on its way (scene switch).
    void stop();

    [[nodiscard]] bool striking() const { return striking_; }
    [[nodiscard]] float flash() const;          // 0 dark .. 1 full flash, this frame
    [[nodiscard]] int flashCount() const { return third_ ? 3 : 2; }
    [[nodiscard]] float strikeSeconds() const { return age_; }
    [[nodiscard]] float duration() const;       // of the running (or last) strike
    [[nodiscard]] float secondsToNextStrike() const { return next_; }
    void setSecondsToNextStrike(float seconds) { next_ = seconds > 0.0F ? seconds : 0.0F; }
    [[nodiscard]] int windowIndex() const { return window_; }
    [[nodiscard]] const std::vector<BoltSegment>& bolt() const { return bolt_; }

    [[nodiscard]] StormConfig& config() { return config_; }
    [[nodiscard]] const StormConfig& config() const { return config_; }

    // Fired once per strike, while its first flash is lit (never skipped by a long frame).
    std::function<void()> onFirstFlash;
    // Thunder: fired `delaySeconds` after a strike's flash. Play it at once; the delay is
    // passed on only as how far off the strike was (longer = farther, quieter).
    std::function<void(float delaySeconds)> onThunder;

private:
    float uniform(float low, float high);
    void chooseWindow(Vec3 eye, Vec3 forward);
    void buildBolt(Vec3 eye);
    void displace(Vec3 a, Vec3 b, Vec3 side, Vec3 out, float spread, int levels, float width, float brightness,
                  std::vector<Vec3>* points);

    struct Thunder {
        float left{0.0F};
        float delay{0.0F};
        bool pending{false};
    };

    StormConfig config_;
    std::mt19937 rng_;
    bool striking_{false};
    bool firstFlashFired_{false};
    bool third_{false};
    float age_{0.0F};
    float next_{0.0F};
    int window_{0};
    Vec3 viewerEye_{};
    Vec3 viewerForward_{0.0F, 0.0F, -1.0F};
    std::vector<BoltSegment> bolt_;
    std::array<Thunder, 4> thunder_{};
};

} // namespace sanctum
