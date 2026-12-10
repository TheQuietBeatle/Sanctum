// DoomStalker.cpp
// The Doom stalker's rules (see DoomStalker.hpp): where he can appear, how the next spawn
// point is chosen, when he decides to teleport, and the "is he on screen?" test for the scare.
// NavigationDemoGL.cpp calls update() every frame while the player is in the Library and
// answers onWantsTeleport with a lightning strike, whose first flash calls commitTeleport().
#include "sanctum/DoomStalker.hpp"

#include <algorithm>
#include <cmath>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;
// Floor of the aisles, door bays and the north crossing: the hall model's raised floor
// (0.0285 model units over the nave floor, x libraryHallScale).
constexpr float aisleFloor = 0.0285F * libraryHallScale;

// Distance between two points on the floor plane (height ignored).
float horizontal(Vec3 a, Vec3 b) { return std::hypot(b.x - a.x, b.z - a.z); }

// Yaw (player convention) that faces from `from` towards `to` on the floor plane.
// atan2 of the negated offsets because yaw 0 faces -Z and positive yaw turns toward -X.
float yawFacing(Vec3 from, Vec3 to) { return std::atan2(-(to.x - from.x), -(to.z - from.z)); }

// Builds one spawn point at (x, y, z), turned towards the middle of the hall.
DoomSpawn facingHall(const char* name, float x, float y, float z) {
    const Vec3 spawnPosition{x, y, z};
    return {name, spawnPosition, yawFacing(spawnPosition, {0.0F, 0.0F, -5.0F})}; // towards the middle of the hall
}

} // namespace

// The 8 Library spawn points (built once, on first use).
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

// Cosine of the angle between where the player looks and the direction to `target`.
// 1 = dead ahead, 0 = at 90 degrees, negative = behind. Used for the "Doom seen" scare test.
float viewDot(const DoomView& view, Vec3 target) {
    const float offsetX = target.x - view.eye.x;
    const float offsetY = target.y - view.eye.y;
    const float offsetZ = target.z - view.eye.z;
    const float length = std::sqrt(offsetX * offsetX + offsetY * offsetY + offsetZ * offsetZ);
    if (length < 1e-4F) {
        return 1.0F;
    }
    return (view.forward.x * offsetX + view.forward.y * offsetY + view.forward.z * offsetZ) / length;
}

// Seed 0 picks a different random sequence every run; any other seed repeats the same one (tests).
DoomStalker::DoomStalker(DoomStalkerConfig config)
    : config_(config), appliedStayDuration_(config.stayDuration),
      rng_(config.seed != 0 ? config.seed : std::random_device{}()) {}

// Any point but the current (or last) one and never within teleportDistance of the player.
// Points spawnMinDistance .. spawnMaxDistance away are preferred, not required: from some
// places only two qualify, and he would just swap between them.
int DoomStalker::choosePoint(Vec3 player) {
    std::array<float, libraryDoomSpawnCount> weights{};
    float total = 0.0F;
    for (std::size_t i = 0; i < libraryDoomSpawnCount; ++i) {
        if (static_cast<int>(i) == lastSpawn_) continue;
        const float distance = horizontal(player, libraryDoomSpawns()[i].position);
        if (distance < config_.teleportDistance) continue;
        const bool preferred = distance >= config_.spawnMinDistance && distance <= config_.spawnMaxDistance;
        weights[i] = preferred ? config_.preferredWeight : 1.0F;
        total += weights[i];
    }
    if (total <= 0.0F) return -1;
    // Weighted random pick: point i is chosen with probability weights[i] / total (0 = never).
    std::discrete_distribution<int> pick(weights.begin(), weights.end());
    return pick(rng_);
}

// Moves him to a newly chosen spawn point, facing the player, and restarts the stay timer.
// Called on the first update() and by commitTeleport(). If no point qualifies he stays put.
void DoomStalker::placeSomewhere(Vec3 player) {
    const int point = choosePoint(player);
    timer_ = config_.stayDuration;
    pending_ = false;
    if (point < 0) return;
    spawn_ = point;
    lastSpawn_ = point;
    position_ = libraryDoomSpawns()[static_cast<std::size_t>(point)].position;
    yaw_ = yawFacing(position_, player);
}

// Marks a teleport as wanted and tells the demo (onWantsTeleport), which fades his audio and
// starts a lightning strike. He moves only when the strike's first flash calls commitTeleport().
bool DoomStalker::requestTeleport() {
    if (!present() || pending_) return false;
    pending_ = true;
    if (onWantsTeleport) onWantsTeleport();
    return true;
}

// Called from StormSystem's onFirstFlash. Performs the pending teleport, fires onTeleport and
// onAppear, and fires onSeen if he landed where the player is looking (the scare).
bool DoomStalker::commitTeleport(Vec3 player, const DoomView& view) {
    if (!present() || !pending_) return false;
    const int from = spawn_;
    placeSomewhere(player);
    if (spawn_ == from) return false;
    if (onTeleport) onTeleport(from, spawn_);
    if (onAppear) onAppear(spawn_);
    const Vec3 chest{position_.x, position_.y + config_.chestHeight, position_.z};
    if (viewDot(view, chest) >= config_.seenViewDot && onSeen) onSeen(spawn_);
    return true;
}

// Called by the demo's onAppear handler with the length of the voice line that just started.
void DoomStalker::extendStayForAudio(float audioDurationSeconds) {
    if (audioDurationSeconds > config_.stayDuration) {
        timer_ = std::max(timer_, audioDurationSeconds + config_.quoteEndPadding);
    }
}

// Turns the stalker on or off (F8 and the horror key in the demo).
void DoomStalker::setEnabled(bool enabled) {
    enabled_ = enabled;
    pending_ = false;
    spawn_ = -1; // the next update() places him again, somewhere new
}

// Called every frame by updateDoom() while the player is in the Library.
// Time-based: everything advances by deltaSeconds (capped at 0.1 s per frame).
void DoomStalker::update(float deltaSeconds, Vec3 player, const DoomView& /*view*/) {
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) return;
    if (!enabled_) return;
    const float stepSeconds = std::min(deltaSeconds, 0.1F);
    if (spawn_ < 0) {
        placeSomewhere(player);
        if (spawn_ >= 0 && onAppear) onAppear(spawn_);
        return;
    }

    // Turn towards the player (yaw only), smoothly along the shorter way.
    const float yawDifference = std::remainder(yawFacing(position_, player) - yaw_, 2.0F * pi);
    // Exponential smoothing: each frame closes the same fraction of the remaining angle per unit of
    // time, whatever the frame rate.
    yaw_ += yawDifference * (1.0F - std::exp(-config_.turnRate * stepSeconds));

    if (pending_) return;
    // A live HorrorConfig change can shorten the current appearance immediately without
    // overriding a voice line that legitimately extends a stay.
    if (config_.stayDuration < appliedStayDuration_) timer_ = std::min(timer_, config_.stayDuration);
    appliedStayDuration_ = config_.stayDuration;
    timer_ -= stepSeconds;
    // Teleport when his stay is over, or when the player walks right up to him.
    if (timer_ <= 0.0F || horizontal(player, position_) < config_.teleportDistance) {
        requestTeleport();
    }
}

} // namespace sanctum
