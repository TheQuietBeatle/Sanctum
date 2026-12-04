#include "sanctum/PortalScene.hpp"

#include <utility>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;

// Portal surfaces stand 1.2 m in from the long walls (inner faces at x = +-12).
constexpr float portalX = 10.8F;

// Placeholder world: 12 m x 12 m, 5 m tall. The return portal is on the north wall and the
// player arrives in front of it, facing into the room.
PortalWorld makePlaceholderWorld(const std::string& id, const std::string& label,
                                 std::array<float, 3> tint) {
    PortalWorld world;
    world.id = id;
    world.label = label;
    world.tint = tint;
    world.layout = SceneLayout{
        {0.0F, 0.0F, 0.0F},
        -6.0F, 6.0F,
        -6.0F, 6.0F,
        5.0F,
        -5.0F, 5.0F,
        -5.0F, 5.0F,
        {0.0F, 0.0F, -3.4F}, // 2.2 m in front of the return portal (z = -5.6)
        pi,                  // facing +Z, into the room
        {}
    };
    validateLayout(world.layout, id);
    world.lightPosition = {0.0F, 4.2F, 0.0F};
    world.lightColor = {tint[0] * 3.0F, tint[1] * 3.0F, tint[2] * 3.0F};
    world.returnPortal.name = "Return portal";
    world.returnPortal.surface = {{0.0F, 1.7F, -5.6F}, {0.0F, 0.0F, 1.0F}, 1.8F, 3.4F};
    world.returnPortal.color = tint;
    world.returnPortal.destination = "RelicRoom";
    return world;
}

PortalWorld makePortalWorld1() {
    return makePlaceholderWorld("PortalWorld1", "PORTAL WORLD 1  |  violet placeholder", {0.55F, 0.25F, 1.0F});
}
PortalWorld makePortalWorld2() {
    return makePlaceholderWorld("PortalWorld2", "PORTAL WORLD 2  |  cyan placeholder", {0.15F, 0.75F, 1.0F});
}
PortalWorld makePortalWorld3() {
    return makePlaceholderWorld("PortalWorld3", "PORTAL WORLD 3  |  amber placeholder", {1.0F, 0.5F, 0.1F});
}
PortalWorld makePortalWorld4() {
    return makePlaceholderWorld("PortalWorld4", "PORTAL WORLD 4  |  crimson placeholder", {1.0F, 0.15F, 0.25F});
}

} // namespace

const std::vector<ModelSlot>& relicRoomModels() {
    // name, path, position, yaw (deg), size (m), mode, glow, spin (deg/s), stand-in size
    static const std::vector<ModelSlot> slots{
        {"Portal W-north frame", "models/medevial_pillar/scene.gltf",
         {-portalX, 0.0F, -7.0F}, 0.0F, 5.0F, SizeMode::Height},
        {"Spell circle", "models/magic_ring_-_green/scene.gltf",
         {0.0F, 0.03F, 0.0F}, 0.0F, 6.0F, SizeMode::Width, 1.8F, 8.6F},
        {"Gothic rotunda", "models/gothic_structures_-_round_version/scene.gltf",
         {0.0F, 0.0F, 0.0F}, 20.0F, 6.0F, SizeMode::Height},
        // Hovers over its stone block, its pages turned towards the room centre.
        {"Flying spellbook", "models/flying_magic_book/scene.gltf",
         {-6.0F, 1.05F, 9.0F}, -33.7F, 0.7F, SizeMode::Height},
        // TODO(assets): relic models are not in assets/models yet; magenta stand-ins until then.
        {"Relic on pedestal", "", {0.0F, 1.07F, 0.0F}, 0.0F, 0.5F, SizeMode::Height, 0.0F, 0.0F,
         {0.35F, 0.5F, 0.35F}},
        {"Relic display A (cloak stand)", "", {-5.0F, 0.0F, -12.5F}, 0.0F, 2.0F, SizeMode::Height, 0.0F, 0.0F,
         {0.8F, 2.0F, 0.5F}},
        {"Relic display B (orb on stand)", "", {5.0F, 0.0F, -12.5F}, 0.0F, 1.3F, SizeMode::Height, 0.0F, 0.0F,
         {0.6F, 1.3F, 0.6F}},
        {"Relic display C (chest)", "", {6.0F, 0.0F, 11.0F}, 180.0F, 0.9F, SizeMode::Height, 0.0F, 0.0F,
         {1.2F, 0.9F, 0.7F}},
        // TODO(assets): sling-ring portal model on the north wall.
        {"Sling-ring portal", "", {0.0F, 2.4F, -14.85F}, 0.0F, 2.6F, SizeMode::Width, 0.0F, 0.0F,
         {2.6F, 2.6F, 0.15F}},
    };
    return slots;
}

const std::vector<ModelSlot>& libraryModels() {
    // name, path, position, yaw (deg), size (m), mode, glow, spin (deg/s), stand-in size, placed,
    // room shell
    static const std::vector<ModelSlot> slots{
        // The whole room: 3.0 model units tall, scaled by libraryHallScale and stretched
        // along Z by libraryHallStretchZ, bounding box
        // centred on the origin, lowered so the nave floor (0.0075 units up) is at y = 0.
        // NavigationController's Library layout was measured from it.
        {"Library hall", "models/library/scene.gltf",
         {0.0F, -0.0075F * libraryHallScale, 0.0F}, 0.0F, 3.0F * libraryHallScale, SizeMode::Height, 0.0F, 0.0F, {1.0F, 1.0F, 1.0F},
         true, true, libraryHallStretchZ},
        // Reserved for the Library; not placed. Its old spot (the code-built back wall at
        // z = -15.9) is outside the hall, which has its own windows.
        {"Medieval window", "models/stylized_medieval_window/scene.gltf",
         {}, 0.0F, 5.5F, SizeMode::Height, 0.0F, 0.0F, {1.0F, 1.0F, 1.0F}, false},
        // Reading table on the rug in the nave (blocked box in the Library layout).
        {"Wooden table", "models/wooden_table/scene.gltf",
         {0.0F, 0.0F, libraryDeskZ()}, 0.0F, libraryTableHeight, SizeMode::Height},
        // On the tabletop: its base (bounding-box min y) at the table's top.
        {"Magic book set", "models/magic_book_set/scene.gltf",
         libraryBookSetPosition(), libraryBookSetYawDegrees, libraryBookSetHeight, SizeMode::Height},
    };
    return slots;
}

Vec3 libraryBookSetCenter() {
    // Towards -X so the table candle has room at the +X end; the turned set is 0.925 x 0.722 m
    // on a 1.81 x 0.86 m top, leaving 0.29 m (-X), 0.60 m (+X) and 0.07 m (each Z side).
    return {-0.15F, libraryTableHeight, libraryDeskZ()};
}

Vec3 libraryBookSetPosition() {
    const Vec3 c = libraryBookSetCenter();
    return {c.x + 0.0251F, c.y, c.z + 0.0218F};
}

Interactable makeMagicBookSetInteractable(std::function<void()> onInteract) {
    const Vec3 c = libraryBookSetCenter();
    return {"Magic book set", {c.x, c.y + 0.12F, c.z}, 2.5F, 40.0F, std::move(onInteract)};
}

const std::vector<Portal>& relicRoomPortals() {
    // name, frame model, surface {centre, normal, width, height}, colour, destination.
    // Portal 1 is framed by the downloaded pillar gateway; 2-4 by stone arches built in code.
    static const std::vector<Portal> portals{
        {"Portal W-north", "models/medevial_pillar/scene.gltf",
         {{-portalX, 1.8F, -7.0F}, {1.0F, 0.0F, 0.0F}, 1.6F, 3.6F},
         {0.55F, 0.25F, 1.0F}, "PortalWorld1"},
        {"Portal E-north", "",
         {{portalX, 1.95F, -7.0F}, {-1.0F, 0.0F, 0.0F}, 2.1F, 3.9F},
         {0.15F, 0.75F, 1.0F}, "PortalWorld2"},
        {"Portal W-south", "",
         {{-portalX, 1.85F, 5.0F}, {1.0F, 0.0F, 0.0F}, 1.9F, 3.7F},
         {1.0F, 0.5F, 0.1F}, "PortalWorld3"},
        {"Portal E-south", "",
         {{portalX, 1.65F, 5.0F}, {-1.0F, 0.0F, 0.0F}, 1.7F, 3.3F},
         {1.0F, 0.15F, 0.25F}, "PortalWorld4"},
    };
    return portals;
}

Interactable makeSpellbookInteractable(std::function<void()> onInteract) {
    return {"Spellbook", {-6.0F, 1.3F, 9.0F}, 2.5F, 40.0F, std::move(onInteract)};
}

void DestinationRegistry::add(const std::string& portalName, SceneFactory factory) {
    factories_[portalName] = std::move(factory);
}

const SceneFactory* DestinationRegistry::find(const std::string& portalName) const {
    const auto it = factories_.find(portalName);
    return it == factories_.end() ? nullptr : &it->second;
}

DestinationRegistry defaultDestinations() {
    DestinationRegistry registry;
    registry.add("Portal W-north", &makePortalWorld1);
    registry.add("Portal E-north", &makePortalWorld2);
    registry.add("Portal W-south", &makePortalWorld3);
    registry.add("Portal E-south", &makePortalWorld4);
    return registry;
}

} // namespace sanctum
