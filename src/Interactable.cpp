// Interactable.cpp
// Implements the distance / viewing-angle test behind the E key (see Interactable.hpp).
// NavigationDemoGL.cpp owns one InteractableRegistry per scene and calls findTarget() every
// frame (for the on-screen prompt) and interact() when E is pressed.
#include "sanctum/Interactable.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;

} // namespace

// Distance on the floor plane (x and z only), so a tall target such as Doom's head still counts
// as "close" when the player stands next to him. Spec, Object Interactions: the distance part
// of each object's interaction range.
float horizontalDistance(Vec3 player, Vec3 target) {
    return std::hypot(target.x - player.x, target.z - player.z); // sqrt(dx^2 + dz^2)
}

// Angle between where the player faces and where the target is, in degrees.
// Spec, Object Interactions: the viewing-angle part of each object's interaction range.
// Called by canInteract().
float facingAngleDegrees(Vec3 player, float playerYawRadians, Vec3 target) {
    // Vector from the player to the target, on the floor plane.
    const float offsetX = target.x - player.x;
    const float offsetZ = target.z - player.z;
    const float length = std::hypot(offsetX, offsetZ);
    if (length < 1e-4F) {
        return 0.0F; // standing on the target: any facing counts
    }
    // Unit vector the player faces. Yaw 0 looks down -Z, and positive yaw turns toward -X.
    const float forwardX = -std::sin(playerYawRadians);
    const float forwardZ = -std::cos(playerYawRadians);
    // Dot product of the two directions divided by the length = cos(angle).
    // The clamp guards acos() against values slightly outside [-1, 1] from rounding.
    const float cosine = std::clamp((offsetX * forwardX + offsetZ * forwardZ) / length, -1.0F, 1.0F);
    return std::acos(cosine) * 180.0F / pi; // radians -> degrees
}

// The core interaction rule: the object must be enabled, close enough AND inside its viewing
// angle. If any of the three fails, E does nothing for this object (Spec: pressing the key
// outside the range must not trigger any action).
bool canInteract(const Interactable& item, Vec3 player, float playerYawRadians) {
    return item.enabled && horizontalDistance(player, item.position) <= item.maxDist &&
           facingAngleDegrees(player, playerYawRadians, item.position) <= item.maxAngleDeg;
}

// Stores a new interactable object (moved in, so its name string and callback are not copied).
void InteractableRegistry::add(Interactable item) {
    items_.push_back(std::move(item));
}

// Updates an existing object's position and on/off state in place. An out-of-range index is
// ignored. Used for Doom, whose E target follows him from spawn point to spawn point.
void InteractableRegistry::place(std::size_t index, Vec3 position, bool enabled) {
    if (index < items_.size()) {
        items_[index].position = position;
        items_[index].enabled = enabled;
    }
}

// Removes every registered object.
void InteractableRegistry::clear() {
    items_.clear();
}

// Returns the index of the closest object that passes canInteract(), or -1 if none does.
// When two objects are both valid, the nearer one wins.
int InteractableRegistry::findTarget(Vec3 player, float playerYawRadians) const {
    int best = -1;
    float bestDistance = 0.0F;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (!canInteract(items_[i], player, playerYawRadians)) {
            continue; // too far, outside the angle, or disabled
        }
        const float distance = horizontalDistance(player, items_[i].position);
        if (best < 0 || distance < bestDistance) {
            best = static_cast<int>(i);
            bestDistance = distance;
        }
    }
    return best;
}

// Called when E is pressed: finds the valid target and runs its callback.
// Returns true if something was triggered, false if nothing was in range.
bool InteractableRegistry::interact(Vec3 player, float playerYawRadians) const {
    const int target = findTarget(player, playerYawRadians);
    if (target < 0) {
        return false;
    }
    const Interactable& item = items_[static_cast<std::size_t>(target)];
    if (item.onInteract) {
        item.onInteract(); // the reaction the scene code registered for this object
    }
    return true;
}

} // namespace sanctum
