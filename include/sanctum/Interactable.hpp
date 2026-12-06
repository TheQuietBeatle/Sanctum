#pragma once

#include "sanctum/NavigationController.hpp"

#include <functional>
#include <string>
#include <vector>

namespace sanctum {

// Anything the player can use with E. Objects share one registry per scene, and the closest
// valid target wins.
struct Interactable {
    std::string name;
    Vec3 position{};             // World point the player must be near and facing.
    float maxDist{2.5F};         // Horizontal distance limit, metres.
    float maxAngleDeg{35.0F};    // Limit between the player's facing and the target direction.
    std::function<void()> onInteract;
    bool enabled{true};          // false: ignored (e.g. a character that is not there right now)
};

// Horizontal distance from the player's feet to the target (y is ignored).
[[nodiscard]] float horizontalDistance(Vec3 player, Vec3 target);
// Angle, in degrees, between the player's facing (yaw 0 faces -Z) and the target direction.
[[nodiscard]] float facingAngleDegrees(Vec3 player, float playerYawRadians, Vec3 target);
// True when the target is enabled and within both its distance and angle limits.
[[nodiscard]] bool canInteract(const Interactable& item, Vec3 player, float playerYawRadians);

class InteractableRegistry {
public:
    void add(Interactable item);
    void clear();
    // Index of the closest valid target, or -1 when nothing is in range and in view.
    [[nodiscard]] int findTarget(Vec3 player, float playerYawRadians) const;
    // Runs the closest valid target's onInteract; returns false when there is none.
    bool interact(Vec3 player, float playerYawRadians) const;
    [[nodiscard]] const std::vector<Interactable>& items() const { return items_; }
    // Moves an existing target and turns it on or off (no allocation; for moving targets).
    void place(std::size_t index, Vec3 position, bool enabled);

private:
    std::vector<Interactable> items_;
};

} // namespace sanctum
