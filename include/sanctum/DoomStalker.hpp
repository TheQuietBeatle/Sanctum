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
// player's convention (0 faces -Z, forward = (-sin yaw, 0, -cos yaw)); on landing he is turned
// to the player instead. `position.y` is the floor under him.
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
    // He is always at one of the spawn points and jumps to another one:
    float teleportMinSeconds{5.0F}; // after this long (random in the range),
    float teleportMaxSeconds{10.0F};
    float stareSeconds{1.5F};       // or when looked straight at for this long,
    float teleportDistance{3.0F};   // or when the player comes this close (or presses E on him).

    // Where he goes: preferably this far from the player (horizontally), in view or not;
    // never closer than teleportDistance.
    float spawnMinDistance{5.0F};
    float spawnMaxDistance{14.0F};
    float preferredWeight{8.0F};    // how much likelier such a point is than any other

    // View tests use dot(viewForward, normalize(his chest - viewer eye)).
    float seenViewDot{0.7F};        // at or above on landing: he is on screen (scare event)
    float stareViewDot{0.97F};      // at or above: the player looks straight at him (about 14 degrees)
    float chestHeight{1.4F};        // the point the view tests aim at, above his feet

    float turnRate{4.0F};           // yaw smoothing towards the player, 1/s (exponential)
    float height{2.0F};             // model height
    float blockRadius{0.87F};       // blocked circle (his body plus player clearance)
    float interactDistance{6.0F};   // longer than teleportDistance, so E can reach him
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
    float haloAbovePalm{0.16F};     // halo centre above the palm
    float haloInFrontOfPalm{0.06F}; // and this far forward of it
    float upperArmRaiseDegrees{30.0F}; // arm pose: upper arm swung forward
    float forearmBendDegrees{55.0F};   // and the forearm bent up at the elbow

    // Green point light at the halo.
    float lightIntensity{3.0F};
    std::array<float, 3> lightAttenuation{1.0F, 0.35F, 0.9F}; // constant, linear, quadratic
    float lightFlicker{0.08F};      // +- fraction

    // Teleport burst, at both the place he left and the place he lands: a green point light
    // and a flaring halo that die away.
    float burstSeconds{0.3F};
    float burstFlare{3.0F};         // halo brightness at the start of the burst (1 = normal)
    float burstLightIntensity{4.5F};
    std::array<float, 3> burstAttenuation{1.0F, 0.22F, 0.2F};

    // Screen vignette (always on, both scenes): edges darkened by this much (0 = off, 1 = black).
    float vignetteStrength{0.35F};
    float vignetteInner{0.45F};     // radius (0 centre .. 1 corner) where the darkening starts
    // Scare event: the vignette's edges pulse green (up in the first third, then fade).
    std::array<float, 3> vignetteColor{0.2F, 1.0F, 0.3F};
    float vignetteSeconds{0.6F};
    float vignettePulseStrength{0.55F}; // peak green added at the edges

    unsigned seed{0}; // 0 = random each run
};

// Where the player is looking from, and the unit direction they look in.
struct DoomView {
    Vec3 eye;
    Vec3 forward;
};

// dot(view.forward, normalize(target - view.eye)); 1 when the target is dead ahead.
[[nodiscard]] float viewDot(const DoomView& view, Vec3 target);

// Victor von Doom as a stalker: always present at one of the spawn points, turned to the
// player, and jumping to another point from time to time or when disturbed. He does not move
// the moment he decides to: he asks (onWantsTeleport), and the host answers with a lightning
// strike whose first flash calls commitTeleport(). Driven by deltaTime; no allocation after
// construction.
class DoomStalker {
public:
    explicit DoomStalker(DoomStalkerConfig config = {});

    // Turns him, runs the timer and watches the player. Call every frame while the player is
    // in the Library; the first call puts him at a spawn point.
    void update(float deltaSeconds, Vec3 player, const DoomView& view);
    // Ask to teleport now (E, debug key). Returns false when disabled, not placed yet or
    // already waiting for commitTeleport().
    bool requestTeleport();
    // Moves him, if he asked to. Returns true when he moved.
    bool commitTeleport(Vec3 player, const DoomView& view);
    // Forgets a request that will not be answered (scene switch).
    void cancelTeleport() { pending_ = false; }
    void setEnabled(bool enabled);
    [[nodiscard]] bool enabled() const { return enabled_; }

    [[nodiscard]] bool present() const { return enabled_ && spawn_ >= 0; }
    [[nodiscard]] bool teleportPending() const { return pending_; }
    [[nodiscard]] int spawnIndex() const { return spawn_; }
    [[nodiscard]] Vec3 position() const { return position_; }
    [[nodiscard]] float yawRadians() const { return yaw_; }
    [[nodiscard]] float secondsToTeleport() const { return timer_; }
    [[nodiscard]] float stareSeconds() const { return stare_; }

    [[nodiscard]] DoomStalkerConfig& config() { return config_; }
    [[nodiscard]] const DoomStalkerConfig& config() const { return config_; }

    // He wants to move (timer, stare, approach, requestTeleport()).
    std::function<void()> onWantsTeleport;
    // He moved from one spawn point to another.
    std::function<void(int from, int to)> onTeleport;
    // He landed somewhere the player can see (spawn index).
    std::function<void(int)> onSeen;

private:
    void placeSomewhere(Vec3 player);
    [[nodiscard]] int choosePoint(Vec3 player);

    DoomStalkerConfig config_;
    std::mt19937 rng_;
    bool enabled_{true};
    bool pending_{false};
    float timer_{0.0F};   // seconds until he moves on his own
    float stare_{0.0F};   // continuous time the player has looked straight at him
    int spawn_{-1};
    int lastSpawn_{-1};
    Vec3 position_{};
    float yaw_{0.0F};
};

} // namespace sanctum
