// Interactable.hpp
// The "press E near an object" system used by both scenes.
//
// An Interactable is one usable thing in the world (Doctor Doom, the magic book, the torch, ...):
// a world position, its own distance and viewing-angle limits, and a callback to run.
// NavigationDemoGL.cpp fills one InteractableRegistry per scene and, when the player presses E,
// asks the registry for the closest valid target and runs its callback. The math here is plain
// C++ (no OpenGL), so the headless tests in tests/NavigationControllerTests.cpp can check it.
//
// Spec, Object Interactions: every interactive object has its own interaction range (a distance
// and a viewing angle), the interaction is started by a key (E), and pressing the key outside
// that range does nothing.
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
    std::function<void()> onInteract; // What happens on E (set by the scene code in NavigationDemoGL.cpp).
    bool enabled{true};          // false: ignored (e.g. a character that is not there right now)
};

// Horizontal distance from the player's feet to the target (y is ignored).
// Called by canInteract() and InteractableRegistry::findTarget().
[[nodiscard]] float horizontalDistance(Vec3 player, Vec3 target);
// Angle, in degrees, between the player's facing (yaw 0 faces -Z) and the target direction.
// 0 means the target is straight ahead, 180 means it is directly behind the player.
[[nodiscard]] float facingAngleDegrees(Vec3 player, float playerYawRadians, Vec3 target);
// True when the target is enabled and within both its distance and angle limits.
// This is the rule that makes E do nothing when the player is too far away or looking elsewhere.
[[nodiscard]] bool canInteract(const Interactable& item, Vec3 player, float playerYawRadians);

// The list of interactable objects in one scene.
class InteractableRegistry {
public:
    // Adds one object (done once, when the scene is set up).
    void add(Interactable item);
    // Removes every object. (The demo does not call this at the moment.)
    void clear();
    // Index of the closest valid target, or -1 when nothing is in range and in view.
    // Also used every frame by the demo to draw the "[E]  name" prompt on the HUD.
    [[nodiscard]] int findTarget(Vec3 player, float playerYawRadians) const;
    // Runs the closest valid target's onInteract; returns false when there is none.
    // Called by the demo when the player presses E.
    bool interact(Vec3 player, float playerYawRadians) const;
    // Read-only access to every registered object (the HUD reads the target's name from here).
    [[nodiscard]] const std::vector<Interactable>& items() const { return items_; }
    // Moves an existing target and turns it on or off (no allocation; for moving targets).
    // Doom teleports, so the demo calls this each time he moves to keep his E target on him.
    void place(std::size_t index, Vec3 position, bool enabled);

private:
    std::vector<Interactable> items_;
};

} // namespace sanctum
