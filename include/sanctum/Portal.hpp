#pragma once

#include "sanctum/NavigationController.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace sanctum {

// Anything the player can use with E. Portals and objects share one registry, and the
// closest valid target wins.
struct Interactable {
    std::string name;
    Vec3 position{};             // World point the player must be near and facing.
    float maxDist{2.5F};         // Horizontal distance limit, metres.
    float maxAngleDeg{35.0F};    // Limit between the player's facing and the target direction.
    std::function<void()> onInteract;
};

// Horizontal distance from the player's feet to the target (y is ignored).
[[nodiscard]] float horizontalDistance(Vec3 player, Vec3 target);
// Angle, in degrees, between the player's facing (yaw 0 faces -Z) and the target direction.
[[nodiscard]] float facingAngleDegrees(Vec3 player, float playerYawRadians, Vec3 target);
// True when the target is within both its distance and angle limits.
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

private:
    std::vector<Interactable> items_;
};

// The glowing surface inside a portal frame. `normal` points to where the player stands.
struct PortalSurface {
    Vec3 center{};
    Vec3 normal{0.0F, 0.0F, 1.0F};
    float width{1.8F};
    float height{3.4F};
};

struct Portal {
    std::string name;
    std::string frameModel;              // Model path under assets/, or "" for a frame built in code.
    PortalSurface surface;
    std::array<float, 3> color{1.0F, 1.0F, 1.0F}; // Linear RGB of the swirl and its light.
    std::string destination;             // Scene id of the world it leads to.
    float maxDist{2.5F};
    float maxAngleDeg{35.0F};
};

// An Interactable at the portal surface with the portal's limits.
[[nodiscard]] Interactable makeInteractable(const Portal& portal, std::function<void()> onInteract);
// Where a player coming back through `portal` stands: on the floor, `distance` m in front of it.
[[nodiscard]] Vec3 returnPosition(const Portal& portal, float distance = 2.0F);
// Yaw that makes the player face along `direction` (forward = (-sin yaw, 0, -cos yaw)).
[[nodiscard]] float yawFacing(Vec3 direction);

// Moves a camera from where it is to just in front of a portal surface over `duration`
// seconds, driven by deltaTime. The caller switches scene when update() reports done.
class PortalTransition {
public:
    void start(const CameraFrame& from, const PortalSurface& surface, float duration = 0.8F);
    // Advances the move; returns true once, on the update that completes it.
    bool update(float deltaSeconds);
    void cancel() { active_ = false; }
    [[nodiscard]] bool active() const { return active_; }
    [[nodiscard]] float progress() const;
    [[nodiscard]] CameraFrame frame() const;

private:
    CameraFrame from_{};
    CameraFrame to_{};
    float elapsed_{};
    float duration_{0.8F};
    bool active_{};
};

} // namespace sanctum
