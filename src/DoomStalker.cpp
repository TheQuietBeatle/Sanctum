#include "sanctum/DoomStalker.hpp"

#include <algorithm>
#include <cmath>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;
// Floor of the aisles, door bays and the north crossing: the hall model's raised floor
// (0.0285 model units over the nave floor, x libraryHallScale).
constexpr float aisleFloor = 0.0285F * libraryHallScale;

float horizontal(Vec3 a, Vec3 b) { return std::hypot(b.x - a.x, b.z - a.z); }

// Yaw (player convention) that faces from `from` towards `to` on the floor plane.
float yawFacing(Vec3 from, Vec3 to) { return std::atan2(-(to.x - from.x), -(to.z - from.z)); }

DoomSpawn facingHall(const char* name, float x, float y, float z) {
    const Vec3 p{x, y, z};
    return {name, p, yawFacing(p, {0.0F, 0.0F, -5.0F})}; // towards the middle of the hall
}

} // namespace

const std::array<DoomSpawn, libraryDoomSpawnCount>& libraryDoomSpawns() {
    // Measured on the placed hall model (x = across, z = along; spawn by the east door at
    // (7.69, -15.19)). Clearance = distance to the nearest shelf, pier or wall surface.
    static const std::array<DoomSpawn, libraryDoomSpawnCount> spawns{
        facingHall("west aisle, north end", -7.80F, aisleFloor, -21.20F),        // clearance 1.66 m
        facingHall("behind the west middle pier", -7.85F, aisleFloor, -6.80F),  // 0.76 m
        facingHall("behind the east middle pier", 7.85F, aisleFloor, -6.80F),   // 0.96 m
        facingHall("west aisle, south end", -7.85F, aisleFloor, 9.00F),         // 1.38 m
        facingHall("east aisle, south end", 7.85F, aisleFloor, 9.00F),          // 1.38 m
        facingHall("far end of the nave, north", 0.0F, aisleFloor, -21.00F),    // 1.70 m
        facingHall("far end of the nave, south", 0.0F, 0.0F, 9.20F),            // 1.70 m, before the apse
        facingHall("west door bay", -10.20F, aisleFloor, -15.20F),              // 1.30 m
    };
    return spawns;
}

const char* doomStateName(DoomState state) {
    switch (state) {
    case DoomState::Hidden: return "hidden";
    case DoomState::Appearing: return "appearing";
    case DoomState::Watching: return "watching";
    case DoomState::Vanishing: return "vanishing";
    }
    return "hidden";
}

float viewDot(const DoomView& view, Vec3 target) {
    const float dx = target.x - view.eye.x;
    const float dy = target.y - view.eye.y;
    const float dz = target.z - view.eye.z;
    const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (length < 1e-4F) {
        return 1.0F;
    }
    return (view.forward.x * dx + view.forward.y * dy + view.forward.z * dz) / length;
}

DoomStalker::DoomStalker(DoomStalkerConfig config)
    : config_(config), rng_(config.seed != 0 ? config.seed : std::random_device{}()) {
    startHidden();
}

void DoomStalker::startHidden() {
    state_ = DoomState::Hidden;
    std::uniform_real_distribution<float> hidden(config_.hiddenMinSeconds,
                                                 std::max(config_.hiddenMinSeconds, config_.hiddenMaxSeconds));
    timer_ = hidden(rng_);
    stare_ = 0.0F;
    seen_ = false;
    spawn_ = -1;
}

float DoomStalker::yawTowards(Vec3 player) const { return yawFacing(position_, player); }

bool DoomStalker::qualifies(std::size_t index, Vec3 player, const DoomView& view, bool checkDistance,
                            bool checkView) const {
    const DoomSpawn& s = libraryDoomSpawns()[index];
    if (static_cast<int>(index) == lastSpawn_) return false;
    if (checkDistance) {
        const float d = horizontal(player, s.position);
        if (d < config_.spawnMinDistance || d > config_.spawnMaxDistance) return false;
    }
    if (checkView) {
        const Vec3 chest{s.position.x, s.position.y + config_.chestHeight, s.position.z};
        if (viewDot(view, chest) >= config_.hiddenViewDot) return false;
    }
    return true;
}

bool DoomStalker::appearAt(Vec3 player, const DoomView& view, bool checkDistance, bool checkView) {
    std::array<int, libraryDoomSpawnCount> candidates{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < libraryDoomSpawnCount; ++i) {
        if (qualifies(i, player, view, checkDistance, checkView)) candidates[count++] = static_cast<int>(i);
    }
    if (count == 0) return false;
    std::uniform_int_distribution<std::size_t> pick(0, count - 1);
    spawn_ = candidates[pick(rng_)];
    lastSpawn_ = spawn_;
    const DoomSpawn& s = libraryDoomSpawns()[static_cast<std::size_t>(spawn_)];
    position_ = s.position;
    yaw_ = s.yawRadians;
    state_ = DoomState::Appearing;
    timer_ = 0.0F;
    stare_ = 0.0F;
    seen_ = false;
    if (onAppear) onAppear(spawn_);
    return true;
}

bool DoomStalker::forceAppear(Vec3 player, const DoomView& view) {
    if (!enabled_) return false;
    if (state_ != DoomState::Hidden) {
        state_ = DoomState::Hidden; // restart at a new point
        spawn_ = -1;
    }
    if (appearAt(player, view, true, true) || appearAt(player, view, false, true) ||
        appearAt(player, view, false, false)) {
        return true;
    }
    startHidden();
    return false;
}

void DoomStalker::vanish() {
    if (state_ == DoomState::Appearing || state_ == DoomState::Watching) {
        state_ = DoomState::Vanishing;
        timer_ = 0.0F;
        if (onVanish) onVanish(spawn_);
    }
}

void DoomStalker::hideNow() { startHidden(); }

void DoomStalker::setEnabled(bool enabled) {
    enabled_ = enabled;
    startHidden();
}

float DoomStalker::visibility() const {
    switch (state_) {
    case DoomState::Hidden: return 0.0F;
    case DoomState::Appearing: return std::clamp(timer_ / std::max(config_.appearSeconds, 1e-3F), 0.0F, 1.0F);
    case DoomState::Watching: return 1.0F;
    case DoomState::Vanishing: {
        const float fade = std::max(config_.vanishSeconds - config_.vanishFlareSeconds, 1e-3F);
        return std::clamp(1.0F - (timer_ - config_.vanishFlareSeconds) / fade, 0.0F, 1.0F);
    }
    }
    return 0.0F;
}

float DoomStalker::haloFlare() const {
    switch (state_) {
    case DoomState::Hidden: return 0.0F;
    case DoomState::Appearing: return visibility();
    case DoomState::Watching: return 1.0F;
    case DoomState::Vanishing:
        if (timer_ < config_.vanishFlareSeconds) {
            return 1.0F + (config_.vanishFlare - 1.0F) * timer_ / std::max(config_.vanishFlareSeconds, 1e-3F);
        }
        return config_.vanishFlare * visibility();
    }
    return 0.0F;
}

void DoomStalker::update(float deltaSeconds, Vec3 player, const DoomView& view) {
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) return;
    if (!enabled_) return;
    const float dt = std::min(deltaSeconds, 0.1F);

    if (state_ == DoomState::Hidden) {
        timer_ -= dt;
        if (timer_ <= 0.0F && !appearAt(player, view, true, true)) {
            timer_ = config_.retrySeconds;
        }
        return;
    }

    timer_ += dt;
    // Turn towards the player (yaw only), smoothly along the shorter way.
    float diff = yawTowards(player) - yaw_;
    diff = std::remainder(diff, 2.0F * pi);
    yaw_ += diff * (1.0F - std::exp(-config_.turnRate * dt));

    const Vec3 chest{position_.x, position_.y + config_.chestHeight, position_.z};
    const float dot = viewDot(view, chest);
    if ((state_ == DoomState::Appearing || state_ == DoomState::Watching) && !seen_ && dot >= config_.seenViewDot) {
        seen_ = true;
        if (onSeen) onSeen(spawn_);
    }

    switch (state_) {
    case DoomState::Appearing:
        if (timer_ >= config_.appearSeconds) {
            state_ = DoomState::Watching;
            timer_ = 0.0F;
        }
        break;
    case DoomState::Watching:
        stare_ = dot >= config_.stareViewDot ? stare_ + dt : 0.0F;
        if (stare_ >= config_.stareSeconds || horizontal(player, position_) < config_.vanishDistance ||
            timer_ >= config_.watchMaxSeconds) {
            vanish();
        }
        break;
    case DoomState::Vanishing:
        if (timer_ >= config_.vanishSeconds) startHidden();
        break;
    case DoomState::Hidden:
        break;
    }
}

} // namespace sanctum
