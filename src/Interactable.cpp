#include "sanctum/Interactable.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;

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
    return item.enabled && horizontalDistance(player, item.position) <= item.maxDist &&
           facingAngleDegrees(player, playerYawRadians, item.position) <= item.maxAngleDeg;
}

void InteractableRegistry::add(Interactable item) {
    items_.push_back(std::move(item));
}

void InteractableRegistry::place(std::size_t index, Vec3 position, bool enabled) {
    if (index < items_.size()) {
        items_[index].position = position;
        items_[index].enabled = enabled;
    }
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

} // namespace sanctum
