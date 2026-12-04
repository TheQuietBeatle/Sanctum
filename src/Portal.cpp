#include "sanctum/Portal.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;

Vec3 lerp(Vec3 a, Vec3 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

} // namespace

float horizontalDistance(Vec3 player, Vec3 target) {
    return std::hypot(target.x - player.x, target.z - player.z);
}

float facingAngleDegrees(Vec3 player, float playerYawRadians, Vec3 target) {
    const float dx = target.x - player.x;
    const float dz = target.z - player.z;
    const float length = std::hypot(dx, dz);
    if (length < 1e-4F) {
        return 0.0F; // standing on the target: any facing counts
    }
    const float forwardX = -std::sin(playerYawRadians);
    const float forwardZ = -std::cos(playerYawRadians);
    const float cosine = std::clamp((dx * forwardX + dz * forwardZ) / length, -1.0F, 1.0F);
    return std::acos(cosine) * 180.0F / pi;
}

bool canInteract(const Interactable& item, Vec3 player, float playerYawRadians) {
    return horizontalDistance(player, item.position) <= item.maxDist &&
           facingAngleDegrees(player, playerYawRadians, item.position) <= item.maxAngleDeg;
}

void InteractableRegistry::add(Interactable item) {
    items_.push_back(std::move(item));
}

void InteractableRegistry::clear() {
    items_.clear();
}

int InteractableRegistry::findTarget(Vec3 player, float playerYawRadians) const {
    int best = -1;
    float bestDistance = 0.0F;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (!canInteract(items_[i], player, playerYawRadians)) {
            continue;
        }
        const float distance = horizontalDistance(player, items_[i].position);
        if (best < 0 || distance < bestDistance) {
            best = static_cast<int>(i);
            bestDistance = distance;
        }
    }
    return best;
}

bool InteractableRegistry::interact(Vec3 player, float playerYawRadians) const {
    const int target = findTarget(player, playerYawRadians);
    if (target < 0) {
        return false;
    }
    const Interactable& item = items_[static_cast<std::size_t>(target)];
    if (item.onInteract) {
        item.onInteract();
    }
    return true;
}

Interactable makeInteractable(const Portal& portal, std::function<void()> onInteract) {
    return {portal.name, portal.surface.center, portal.maxDist, portal.maxAngleDeg,
            std::move(onInteract)};
}

Vec3 returnPosition(const Portal& portal, float distance) {
    const PortalSurface& s = portal.surface;
    return {s.center.x + s.normal.x * distance, 0.0F, s.center.z + s.normal.z * distance};
}

float yawFacing(Vec3 direction) {
    return std::atan2(-direction.x, -direction.z);
}

void PortalTransition::start(const CameraFrame& from, const PortalSurface& surface, float duration) {
    from_ = from;
    to_ = {};
    to_.orthographic = false;
    to_.verticalFieldOfViewDegrees = from.orthographic ? 60.0F : from.verticalFieldOfViewDegrees;
    // End just in front of the surface, looking straight through it.
    to_.eye = {surface.center.x + surface.normal.x * 0.15F, surface.center.y,
               surface.center.z + surface.normal.z * 0.15F};
    to_.target = {surface.center.x - surface.normal.x * 2.0F, surface.center.y,
                  surface.center.z - surface.normal.z * 2.0F};
    duration_ = std::max(duration, 0.01F);
    elapsed_ = 0.0F;
    active_ = true;
}

bool PortalTransition::update(float deltaSeconds) {
    if (!active_ || !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) {
        return false;
    }
    elapsed_ += deltaSeconds;
    if (elapsed_ >= duration_) {
        elapsed_ = duration_;
        active_ = false;
        return true;
    }
    return false;
}

float PortalTransition::progress() const {
    return std::clamp(elapsed_ / duration_, 0.0F, 1.0F);
}

CameraFrame PortalTransition::frame() const {
    const float t = progress();
    const float eased = t * t * (3.0F - 2.0F * t); // smoothstep: gentle start and stop
    CameraFrame result = to_;
    result.eye = lerp(from_.eye, to_.eye, eased);
    result.target = lerp(from_.target, to_.target, eased);
    result.verticalFieldOfViewDegrees =
        from_.verticalFieldOfViewDegrees + (to_.verticalFieldOfViewDegrees - from_.verticalFieldOfViewDegrees) * eased;
    return result;
}

} // namespace sanctum
