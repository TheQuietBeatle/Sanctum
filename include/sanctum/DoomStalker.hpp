#pragma once

#include "sanctum/NavigationController.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <random>

namespace sanctum {

// Victor von Doom is drawn by the stalker, not from a scene's model table; he belongs to the
// Library only.
constexpr const char* doomModelPath = "models/victor_von_doom/scene.gltf";

// A hand-picked place in the Library where Victor von Doom can appear. `yawRadians` uses the
// player's convention (0 faces -Z, forward = (-sin yaw, 0, -cos yaw)); it is his facing as
// he fades in, before he turns to the player. `position.y` is the floor under him.
struct DoomSpawn {
    const char* name;
    Vec3 position;
    float yawRadians;
};

// 8 points, each on the floor (the aisles and door bays are 0.148 m up, the nave at 0), at
// least 0.75 m from any shelf, pier or wall (measured from the hall model's triangles between
// 0.25 and 2.2 m up) and at least 6 m from the Library spawn.
constexpr std::size_t libraryDoomSpawnCount = 8;
[[nodiscard]] const std::array<DoomSpawn, libraryDoomSpawnCount>& libraryDoomSpawns();

// Every timing, distance and colour of the stalker in one place, for the horror-mode
// teammate. Colours are display sRGB 0..1 (converted to linear for lighting, like
// LibraryLighting); times in seconds, distances in metres.
struct DoomStalkerConfig {
    // Hidden -> Appearing -> Watching -> Vanishing -> Hidden.
    float hiddenMinSeconds{20.0F};
    float hiddenMaxSeconds{45.0F};
    float retrySeconds{1.0F};       // no spawn point qualified: try again after this
    float appearSeconds{0.6F};
    float watchMaxSeconds{8.0F};
    float stareSeconds{1.5F};       // looking straight at him this long makes him vanish
    float vanishSeconds{0.4F};
    float vanishFlareSeconds{0.15F}; // first part of vanishing: the halo flares, he stays solid

    // Where he may appear: this far from the player (horizontally), and out of view.
    float spawnMinDistance{5.0F};
    float spawnMaxDistance{14.0F};
    float vanishDistance{3.0F};     // the player comes this close: he vanishes

    // View tests use dot(viewForward, normalize(his chest - viewer eye)).
    float hiddenViewDot{0.3F};      // spawn only where the dot is below this
    float seenViewDot{0.5F};        // at or above: he is in view (scare event, once per appearance)
    float stareViewDot{0.97F};      // at or above: the player looks straight at him (about 14 degrees)
    float chestHeight{1.4F};        // the point the view tests aim at, above his feet

    float turnRate{4.0F};           // yaw smoothing towards the player, 1/s (exponential)
    float height{2.0F};             // model height
    float blockRadius{0.87F};       // blocked circle while visible (his body plus player clearance)
    float interactDistance{2.5F};
    float interactAngleDegrees{40.0F};

    // The green halo in his right hand.
    std::array<float, 3> haloColor{0.2F, 1.0F, 0.3F};
    float haloRadius{0.12F};
    float haloEmissive{3.0F};
    float glowSize{0.6F};           // camera-facing additive glow quad, metres across
    float glowIntensity{1.2F};
    float pulseAmount{0.15F};       // scale 1 +- this
    float pulseHz{1.2F};
    float glowSpinDegreesPerSecond{35.0F};
    float vanishFlare{2.5F};        // halo brightness at the peak of the vanish flare (1 = normal)
    float haloAbovePalm{0.16F};     // halo centre above the palm
    float haloInFrontOfPalm{0.06F}; // and this far forward of it
    float upperArmRaiseDegrees{30.0F}; // arm pose: upper arm swung forward
    float forearmBendDegrees{55.0F};   // and the forearm bent up at the elbow

    // Green point light at the halo.
    float lightIntensity{3.0F};
    std::array<float, 3> lightAttenuation{1.0F, 0.35F, 0.9F}; // constant, linear, quadratic
    float lightFlicker{0.08F};      // +- fraction

    // Dissolve edge while fading in or out.
    std::array<float, 3> dissolveEdgeColor{0.2F, 1.0F, 0.3F};
    float dissolveEdgeEmissive{2.5F};

    // Screen vignette (always on, both scenes): edges darkened by this much (0 = off, 1 = black).
    float vignetteStrength{0.35F};
    float vignetteInner{0.45F};     // radius (0 centre .. 1 corner) where the darkening starts
    // Scare event: the vignette's edges pulse green (up in the first third, then fade).
    std::array<float, 3> vignetteColor{0.2F, 1.0F, 0.3F};
    float vignetteSeconds{0.6F};
    float vignettePulseStrength{0.55F}; // peak green added at the edges

    unsigned seed{0}; // 0 = random each run
};

enum class DoomState { Hidden, Appearing, Watching, Vanishing };
[[nodiscard]] const char* doomStateName(DoomState state);

// Where the player is looking from, and the unit direction they look in.
struct DoomView {
    Vec3 eye;
    Vec3 forward;
};

// dot(view.forward, normalize(target - view.eye)); 1 when the target is dead ahead.
[[nodiscard]] float viewDot(const DoomView& view, Vec3 target);

// Victor von Doom as a stalker: hidden for a while, then he fades in at a spawn point out of
// the player's view, watches (turning to face the player), and vanishes when stared at,
// approached, interacted with or after a while. Driven by deltaTime; no allocation after
// construction.
class DoomStalker {
public:
    explicit DoomStalker(DoomStalkerConfig config = {});

    // Advances the state machine. Call every frame while the player is in the Library.
    void update(float deltaSeconds, Vec3 player, const DoomView& view);
    // Appear now (debug key): the usual rules first; if no point qualifies, out of view at any
    // distance; then any point but the last. Returns false only when disabled.
    bool forceAppear(Vec3 player, const DoomView& view);
    // Starts vanishing (E interaction). Ignored when hidden or already vanishing.
    void vanish();
    // Gone at once, with a fresh hidden timer (scene switch, disabling).
    void hideNow();
    void setEnabled(bool enabled);
    [[nodiscard]] bool enabled() const { return enabled_; }

    [[nodiscard]] DoomState state() const { return state_; }
    [[nodiscard]] bool visible() const { return state_ != DoomState::Hidden; }
    [[nodiscard]] int spawnIndex() const { return spawn_; }
    [[nodiscard]] Vec3 position() const { return position_; }
    [[nodiscard]] float yawRadians() const { return yaw_; }
    [[nodiscard]] float visibility() const;  // 0 gone .. 1 solid (dissolve amount)
    [[nodiscard]] float haloFlare() const;   // 0 .. vanishFlare (1 while watching)
    [[nodiscard]] float hiddenSecondsLeft() const { return state_ == DoomState::Hidden ? timer_ : 0.0F; }
    [[nodiscard]] bool seenThisAppearance() const { return seen_; }
    [[nodiscard]] float stareSeconds() const { return stare_; }

    [[nodiscard]] DoomStalkerConfig& config() { return config_; }
    [[nodiscard]] const DoomStalkerConfig& config() const { return config_; }

    // Fired once per appearance, the first time he is in the player's view (spawn index).
    std::function<void(int)> onSeen;
    // Fired when he starts to appear and when he starts to vanish (spawn index).
    std::function<void(int)> onAppear;
    std::function<void(int)> onVanish;

private:
    [[nodiscard]] bool qualifies(std::size_t index, Vec3 player, const DoomView& view, bool checkDistance,
                                 bool checkView) const;
    bool appearAt(Vec3 player, const DoomView& view, bool checkDistance, bool checkView);
    void startHidden();
    [[nodiscard]] float yawTowards(Vec3 player) const;

    DoomStalkerConfig config_;
    std::mt19937 rng_;
    DoomState state_{DoomState::Hidden};
    bool enabled_{true};
    float timer_{0.0F};   // time left hidden, or time spent in the current state
    float stare_{0.0F};   // continuous time the player has looked straight at him
    bool seen_{false};
    int spawn_{-1};
    int lastSpawn_{-1};
    Vec3 position_{};
    float yaw_{0.0F};
};

} // namespace sanctum
