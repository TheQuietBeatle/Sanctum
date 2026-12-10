// StormSystem.cpp
// The green lightning storm over the Library (see StormSystem.hpp): when strikes happen, how
// bright each flash is over time, which window the bolt is seen through, and the bolt's
// zig-zag shape. No drawing here; NavigationDemoGL.cpp reads flash(), windowIndex() and bolt()
// each frame to light the room green, make the window glass glow and draw the bolt.
// Every Doom teleport is carried by a strike (onFirstFlash moves him), and each strike
// schedules a thunder clap (onThunder -> StormAudio).
//
// Spec, Horror: the storm's flashes are part of horror mode's light effects (the storm only
// strikes by itself while horror mode is on; see the demo's lighting update).
#include "sanctum/StormSystem.hpp"

#include <algorithm>
#include <cmath>

namespace sanctum {
namespace {

// Small vector helpers (no glm here, so this file builds without OpenGL for the tests).
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 a) { return std::sqrt(dot(a, a)); }

constexpr int trunkLevels = 5;  // per half: 6 levels from sky to ground
constexpr int branchLevels = 3;

} // namespace

// The 14 Library windows a bolt can be seen through. Built once by an immediately-called lambda.
const std::array<StormWindow, libraryStormWindowCount>& libraryStormWindows() {
    // Gallery windows (arched, with the lunettes above them) on the east and west walls, the
    // three tall apse windows to the south and the three small lunettes high on the north wall.
    static const std::array<StormWindow, libraryStormWindowCount> windows = [] {
        std::array<StormWindow, libraryStormWindowCount> list{};
        std::size_t filled = 0;
        for (const float z : {-15.32F, -9.67F, 1.62F, 7.26F}) {
            list[filled++] = {StormWall::East, {9.29F, 6.92F, z}, {1.0F, 0.0F, 0.0F}, 1.52F, 2.08F};
            list[filled++] = {StormWall::West, {-9.33F, 6.92F, z}, {-1.0F, 0.0F, 0.0F}, 1.52F, 2.08F};
        }
        list[filled++] = {StormWall::South, {-4.15F, 4.93F, 22.75F}, {-0.776F, 0.0F, 0.631F}, 1.60F, 3.95F};
        list[filled++] = {StormWall::South, {0.0F, 4.93F, 24.92F}, {0.0F, 0.0F, 1.0F}, 1.18F, 3.95F};
        list[filled++] = {StormWall::South, {4.11F, 4.93F, 22.75F}, {0.776F, 0.0F, 0.631F}, 1.60F, 3.95F};
        for (const float x : {-6.78F, -0.02F, 6.62F}) {
            list[filled++] = {StormWall::North, {x, 8.47F, -24.47F}, {0.0F, 0.0F, -1.0F}, 0.93F, 0.44F};
        }
        return list;
    }();
    return windows;
}

// Seed 0 = a different random storm every run. The first random strike is scheduled here.
// reserve(): the bolt's storage is allocated once, so building a bolt does not reallocate it.
StormSystem::StormSystem(StormConfig config)
    : config_(config), rng_(config.seed != 0 ? config.seed : std::random_device{}()) {
    next_ = uniform(config_.strikeMinSeconds, config_.strikeMaxSeconds);
    bolt_.reserve(160);
}

// A random float between low and high (high is raised to low if it is smaller).
float StormSystem::uniform(float low, float high) {
    return std::uniform_real_distribution<float>(low, std::max(low, high))(rng_);
}

// Total length of a strike in seconds: two flashes plus either a fade or a third flicker.
float StormSystem::duration() const {
    const float twoFlashSeconds = config_.firstOnSeconds + config_.offSeconds + config_.secondOnSeconds;
    return third_ ? twoFlashSeconds + config_.thirdGapSeconds + config_.thirdOnSeconds + config_.thirdFadeSeconds
                  : twoFlashSeconds + config_.fadeSeconds;
}

// Brightness of the lightning right now, from 0 (dark) to 1 (full flash). Read every frame by
// the demo to scale the green light, the window glow and the screen flash.
// It walks through the strike's phases by subtracting each phase's length from the elapsed time.
float StormSystem::flash() const {
    if (!striking_) return 0.0F;
    float elapsed = age_;
    if (elapsed < config_.firstOnSeconds) return 1.0F;
    elapsed -= config_.firstOnSeconds;
    if (elapsed < config_.offSeconds) return 0.0F;
    elapsed -= config_.offSeconds;
    if (elapsed < config_.secondOnSeconds) return 1.0F;
    elapsed -= config_.secondOnSeconds;
    float peak = 1.0F;
    float fade = config_.fadeSeconds;
    if (third_) {
        if (elapsed < config_.thirdGapSeconds) return 0.0F;
        elapsed -= config_.thirdGapSeconds;
        if (elapsed < config_.thirdOnSeconds) return config_.thirdLevel;
        elapsed -= config_.thirdOnSeconds;
        peak = config_.thirdLevel;
        fade = config_.thirdFadeSeconds;
    }
    const float left = 1.0F - elapsed / std::max(fade, 1e-3F);
    // quadratic fade-out: drops fast at first, then tails off
    return left > 0.0F ? peak * left * left : 0.0F;
}

// Called every frame by updateDoom(), so random strikes pick a window the player can see.
void StormSystem::setViewer(Vec3 eye, Vec3 forward) {
    viewerEye_ = eye;
    viewerForward_ = forward;
}

// Starts a strike now: called by the demo's strikeNow() (Doom wants to teleport, F9) and by
// update() for random strikes. Picks a window, builds a new bolt and schedules its thunder.
void StormSystem::strike(Vec3 eye, Vec3 forward) {
    setViewer(eye, forward);
    striking_ = true;
    firstFlashFired_ = false;
    age_ = 0.0F;
    third_ = uniform(0.0F, 1.0F) < config_.thirdFlashChance;
    chooseWindow(eye, forward);
    buildBolt(eye);

    // Thunder follows. A full queue drops the oldest.
    // NOTE: when all 4 thunder slots are busy this reuses the slot with the least time left (the
    // clap closest to playing), which is not always the oldest strike as the comment above says.
    Thunder* slot = &thunder_[0];
    for (Thunder& thunder : thunder_) {
        if (!thunder.pending) {
            slot = &thunder;
            break;
        }
        if (thunder.left < slot->left) slot = &thunder;
    }
    slot->delay = uniform(config_.thunderMinSeconds, config_.thunderMaxSeconds);
    slot->left = slot->delay;
    slot->pending = true;
}

// Called by the demo when the player leaves or enters the Library.
void StormSystem::stop() {
    striking_ = false;
    age_ = 0.0F;
    for (Thunder& thunder : thunder_) thunder.pending = false;
}

// Called every frame by updateDoom() while the player is in the Library. Time-based: counts
// down the thunder delays, advances the running strike, and starts random strikes when enabled.
void StormSystem::update(float deltaSeconds) {
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) return;
    const float stepSeconds = std::min(deltaSeconds, 0.1F);

    for (Thunder& thunder : thunder_) {
        if (!thunder.pending) continue;
        thunder.left -= stepSeconds;
        if (thunder.left <= 0.0F) {
            thunder.pending = false;
            if (onThunder) onThunder(thunder.delay);
        }
    }

    if (striking_) {
        age_ += stepSeconds;
        // onFirstFlash is where Doom actually teleports, so it happens while the room is lit.
        if (!firstFlashFired_ && age_ >= config_.firstFlashEventSeconds) {
            firstFlashFired_ = true;
            // A long frame must not skip the flash the event belongs to.
            age_ = std::min(age_, config_.firstFlashEventSeconds);
            if (onFirstFlash) onFirstFlash();
        } else if (age_ >= duration()) {
            striking_ = false;
        }
    }

    if (!config_.enabled) return;
    // If horror mode tightens the schedule while the storm is waiting, let the new maximum
    // take effect without waiting out the old, longer interval.
    next_ = std::min(next_, config_.strikeMaxSeconds);
    next_ -= stepSeconds;
    if (next_ <= 0.0F && !striking_) {
        next_ = uniform(config_.strikeMinSeconds, config_.strikeMaxSeconds);
        strike(viewerEye_, viewerForward_);
    }
}

// Picks the window for this strike's bolt: a random one among those in front of the viewer
// (within about 34 degrees of the view direction, since cos 34 = 0.83) and seen from inside;
// if none qualifies, any window.
void StormSystem::chooseWindow(Vec3 eye, Vec3 forward) {
    const auto& windows = libraryStormWindows();
    std::array<int, libraryStormWindowCount> inView{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const Vec3 toWindow = sub(windows[i].center, eye);
        const float distance = length(toWindow);
        // In front of the viewer, and seen from inside.
        if (distance > 0.5F && dot(toWindow, forward) / distance >= 0.83F && dot(toWindow, windows[i].outward) > 0.5F) {
            inView[count++] = static_cast<int>(i);
        }
    }
    if (count > 0) {
        window_ = inView[std::uniform_int_distribution<std::size_t>(0, count - 1)(rng_)];
    } else {
        window_ = static_cast<int>(std::uniform_int_distribution<std::size_t>(0, windows.size() - 1)(rng_));
    }
}

// Midpoint displacement: kinks the line a-b sideways (and a little in depth), recursively.
// Appends the segments to the bolt and, if asked, the points along it after `a`.
void StormSystem::displace(Vec3 a, Vec3 b, Vec3 side, Vec3 out, float spread, int levels, float width,
                           float brightness, std::vector<Vec3>* points) {
    if (levels <= 0) {
        bolt_.push_back({a, b, width, brightness});
        if (points) points->push_back(b);
        return;
    }
    Vec3 mid = mul(add(a, b), 0.5F);
    mid = add(mid, mul(side, uniform(-spread, spread)));
    mid = add(mid, mul(out, uniform(-0.3F, 0.3F) * spread));
    mid.y += uniform(-0.25F, 0.25F) * spread;
    displace(a, mid, side, out, spread * 0.55F, levels - 1, width, brightness, points);
    displace(mid, b, side, out, spread * 0.55F, levels - 1, width, brightness, points);
}

// Builds a new bolt outside the chosen window: a trunk from the sky, through a point the viewer
// sees through the glass, down to the ground, plus 2-3 smaller branches.
void StormSystem::buildBolt(Vec3 eye) {
    bolt_.clear();
    const StormWindow& window = libraryStormWindows()[static_cast<std::size_t>(window_)];
    const Vec3 side{-window.outward.z, 0.0F, window.outward.x}; // along the window

    // The point the bolt must pass through: on the viewer's line of sight through the window,
    // boltBeyondWindow behind the glass.
    const Vec3 toWindow = sub(window.center, eye);
    const float away = dot(toWindow, window.outward);
    const float stretch = away > 0.5F ? std::min(config_.boltBeyondWindow / away, 1.0F) : 0.0F;
    Vec3 through = add(window.center, mul(toWindow, stretch));
    if (stretch <= 0.0F) through = add(window.center, mul(window.outward, config_.boltBeyondWindow));
    through = add(through, mul(side, uniform(-0.4F, 0.4F) * window.halfWidth));

    const Vec3 top = add(add(through, mul(side, uniform(-2.5F, 2.5F))), {0.0F, config_.boltRise, 0.0F});
    const Vec3 ground{through.x + side.x * uniform(-2.0F, 2.0F), 0.0F, through.z + side.z * uniform(-2.0F, 2.0F)};

    std::vector<Vec3> trunk;
    trunk.reserve(65);
    trunk.push_back(top);
    displace(top, through, side, window.outward, config_.boltSpread, trunkLevels, 1.0F, 1.0F, &trunk);
    displace(through, ground, side, window.outward, config_.boltSpread, trunkLevels, 1.0F, 1.0F, &trunk);

    // Branches fork off the upper part and head down and toWindow one side.
    const int branches = std::uniform_int_distribution<int>(
        config_.boltBranchesMin, std::max(config_.boltBranchesMin, config_.boltBranchesMax))(rng_);
    for (int i = 0; i < branches; ++i) {
        const auto fork = static_cast<std::size_t>(
            std::uniform_int_distribution<int>(10, static_cast<int>(trunk.size() / 2) + 8)(rng_));
        const Vec3 start = trunk[std::min(fork, trunk.size() - 1)];
        const float direction = (i % 2 == 0) ? 1.0F : -1.0F;
        Vec3 end = add(start, mul(side, direction * uniform(0.8F, 2.2F)));
        end.y -= uniform(1.2F, 2.8F);
        displace(start, end, side, window.outward, config_.boltSpread * 0.4F, branchLevels, 0.5F, 0.6F, nullptr);
    }
}

} // namespace sanctum
