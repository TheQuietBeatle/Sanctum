#include "sanctum/StormSystem.hpp"

#include <algorithm>
#include <cmath>

namespace sanctum {
namespace {

Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 a) { return std::sqrt(dot(a, a)); }

constexpr int trunkLevels = 5;  // per half: 6 levels from sky to ground
constexpr int branchLevels = 3;

} // namespace

const std::array<StormWindow, libraryStormWindowCount>& libraryStormWindows() {
    // Gallery windows (arched, with the lunettes above them) on the east and west walls, the
    // three tall apse windows to the south and the three small lunettes high on the north wall.
    static const std::array<StormWindow, libraryStormWindowCount> windows = [] {
        std::array<StormWindow, libraryStormWindowCount> w{};
        std::size_t n = 0;
        for (const float z : {-15.32F, -9.67F, 1.62F, 7.26F}) {
            w[n++] = {StormWall::East, {9.29F, 6.92F, z}, {1.0F, 0.0F, 0.0F}, 1.52F, 2.08F};
            w[n++] = {StormWall::West, {-9.33F, 6.92F, z}, {-1.0F, 0.0F, 0.0F}, 1.52F, 2.08F};
        }
        w[n++] = {StormWall::South, {-4.15F, 4.93F, 22.75F}, {-0.776F, 0.0F, 0.631F}, 1.60F, 3.95F};
        w[n++] = {StormWall::South, {0.0F, 4.93F, 24.92F}, {0.0F, 0.0F, 1.0F}, 1.18F, 3.95F};
        w[n++] = {StormWall::South, {4.11F, 4.93F, 22.75F}, {0.776F, 0.0F, 0.631F}, 1.60F, 3.95F};
        for (const float x : {-6.78F, -0.02F, 6.62F}) {
            w[n++] = {StormWall::North, {x, 8.47F, -24.47F}, {0.0F, 0.0F, -1.0F}, 0.93F, 0.44F};
        }
        return w;
    }();
    return windows;
}

StormSystem::StormSystem(StormConfig config)
    : config_(config), rng_(config.seed != 0 ? config.seed : std::random_device{}()) {
    next_ = uniform(config_.strikeMinSeconds, config_.strikeMaxSeconds);
    bolt_.reserve(160);
}

float StormSystem::uniform(float low, float high) {
    return std::uniform_real_distribution<float>(low, std::max(low, high))(rng_);
}

float StormSystem::duration() const {
    const float two = config_.firstOnSeconds + config_.offSeconds + config_.secondOnSeconds;
    return third_ ? two + config_.thirdGapSeconds + config_.thirdOnSeconds + config_.thirdFadeSeconds
                  : two + config_.fadeSeconds;
}

float StormSystem::flash() const {
    if (!striking_) return 0.0F;
    float t = age_;
    if (t < config_.firstOnSeconds) return 1.0F;
    t -= config_.firstOnSeconds;
    if (t < config_.offSeconds) return 0.0F;
    t -= config_.offSeconds;
    if (t < config_.secondOnSeconds) return 1.0F;
    t -= config_.secondOnSeconds;
    float peak = 1.0F;
    float fade = config_.fadeSeconds;
    if (third_) {
        if (t < config_.thirdGapSeconds) return 0.0F;
        t -= config_.thirdGapSeconds;
        if (t < config_.thirdOnSeconds) return config_.thirdLevel;
        t -= config_.thirdOnSeconds;
        peak = config_.thirdLevel;
        fade = config_.thirdFadeSeconds;
    }
    const float left = 1.0F - t / std::max(fade, 1e-3F);
    return left > 0.0F ? peak * left * left : 0.0F;
}

void StormSystem::setViewer(Vec3 eye, Vec3 forward) {
    viewerEye_ = eye;
    viewerForward_ = forward;
}

void StormSystem::strike(Vec3 eye, Vec3 forward) {
    setViewer(eye, forward);
    striking_ = true;
    firstFlashFired_ = false;
    age_ = 0.0F;
    third_ = uniform(0.0F, 1.0F) < config_.thirdFlashChance;
    chooseWindow(eye, forward);
    buildBolt(eye);

    // Thunder follows. A full queue drops the oldest.
    Thunder* slot = &thunder_[0];
    for (Thunder& t : thunder_) {
        if (!t.pending) {
            slot = &t;
            break;
        }
        if (t.left < slot->left) slot = &t;
    }
    slot->delay = uniform(config_.thunderMinSeconds, config_.thunderMaxSeconds);
    slot->left = slot->delay;
    slot->pending = true;
}

void StormSystem::stop() {
    striking_ = false;
    age_ = 0.0F;
    for (Thunder& t : thunder_) t.pending = false;
}

void StormSystem::update(float deltaSeconds) {
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) return;
    const float dt = std::min(deltaSeconds, 0.1F);

    for (Thunder& t : thunder_) {
        if (!t.pending) continue;
        t.left -= dt;
        if (t.left <= 0.0F) {
            t.pending = false;
            if (onThunder) onThunder(t.delay);
        }
    }

    if (striking_) {
        age_ += dt;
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
    next_ -= dt;
    if (next_ <= 0.0F && !striking_) {
        next_ = uniform(config_.strikeMinSeconds, config_.strikeMaxSeconds);
        strike(viewerEye_, viewerForward_);
    }
}

void StormSystem::chooseWindow(Vec3 eye, Vec3 forward) {
    const auto& windows = libraryStormWindows();
    std::array<int, libraryStormWindowCount> inView{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const Vec3 to = sub(windows[i].center, eye);
        const float d = length(to);
        // In front of the viewer, and seen from inside.
        if (d > 0.5F && dot(to, forward) / d >= 0.83F && dot(to, windows[i].outward) > 0.5F) {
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

void StormSystem::buildBolt(Vec3 eye) {
    bolt_.clear();
    const StormWindow& w = libraryStormWindows()[static_cast<std::size_t>(window_)];
    const Vec3 side{-w.outward.z, 0.0F, w.outward.x}; // along the window

    // The point the bolt must pass through: on the viewer's line of sight through the window,
    // boltBeyondWindow behind the glass.
    const Vec3 to = sub(w.center, eye);
    const float away = dot(to, w.outward);
    const float stretch = away > 0.5F ? std::min(config_.boltBeyondWindow / away, 1.0F) : 0.0F;
    Vec3 through = add(w.center, mul(to, stretch));
    if (stretch <= 0.0F) through = add(w.center, mul(w.outward, config_.boltBeyondWindow));
    through = add(through, mul(side, uniform(-0.4F, 0.4F) * w.halfWidth));

    const Vec3 top = add(add(through, mul(side, uniform(-2.5F, 2.5F))), {0.0F, config_.boltRise, 0.0F});
    const Vec3 ground{through.x + side.x * uniform(-2.0F, 2.0F), 0.0F, through.z + side.z * uniform(-2.0F, 2.0F)};

    std::vector<Vec3> trunk;
    trunk.reserve(65);
    trunk.push_back(top);
    displace(top, through, side, w.outward, config_.boltSpread, trunkLevels, 1.0F, 1.0F, &trunk);
    displace(through, ground, side, w.outward, config_.boltSpread, trunkLevels, 1.0F, 1.0F, &trunk);

    // Branches fork off the upper part and head down and to one side.
    const int branches = std::uniform_int_distribution<int>(
        config_.boltBranchesMin, std::max(config_.boltBranchesMin, config_.boltBranchesMax))(rng_);
    for (int i = 0; i < branches; ++i) {
        const auto fork = static_cast<std::size_t>(
            std::uniform_int_distribution<int>(10, static_cast<int>(trunk.size() / 2) + 8)(rng_));
        const Vec3 start = trunk[std::min(fork, trunk.size() - 1)];
        const float direction = (i % 2 == 0) ? 1.0F : -1.0F;
        Vec3 end = add(start, mul(side, direction * uniform(0.8F, 2.2F)));
        end.y -= uniform(1.2F, 2.8F);
        displace(start, end, side, w.outward, config_.boltSpread * 0.4F, branchLevels, 0.5F, 0.6F, nullptr);
    }
}

} // namespace sanctum
