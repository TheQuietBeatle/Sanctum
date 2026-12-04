#include "sanctum/NavigationController.hpp"
#include "sanctum/Portal.hpp"
#include "sanctum/PortalScene.hpp"
#include "sanctum/ViewOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <string_view>

// Constructed during static initialisation, like the demo's global controller. It must not
// see unbuilt (all-zero) layouts: that inverted the camera clamp and crashed Debug builds.
sanctum::NavigationController gStaticNavigation;

namespace {

// Simple test counter: failed expectations print a message and are reported at the end.
int failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

bool close(float a, float b, float tolerance = 0.001F) {
    // Floating-point movement is compared with a small tolerance, not exact equality.
    return std::abs(a - b) <= tolerance;
}

// Fake renderer used to verify that the overlay requests the expected number of draws.
class RecordingCanvas final : public sanctum::OverlayCanvas {
public:
    void fillRect(sanctum::Rect, sanctum::Color) override { ++rectangles; }
    void drawText(std::string_view, float, float, sanctum::Color) override { ++texts; }
    float measureText(std::string_view text) const override {
        return static_cast<float>(text.size()) * 8.0F;
    }
    int rectangles{};
    int texts{};
};

void stepMovement(sanctum::NavigationController& navigation, sanctum::Key key,
                  int steps, float dt = 0.05F) {
    navigation.onKey(key, true);
    for (int i = 0; i < steps; ++i) {
        navigation.update(dt);
    }
    navigation.onKey(key, false);
}

// An empty 28 m x 32 m room with the spawn at the origin facing -Z. Generic movement and
// camera tests run in it (entered like a portal world) so they do not depend on the
// Library's spawn point, piers and desk.
sanctum::SceneLayout openTestRoom() {
    return sanctum::SceneLayout{
        {0.0F, 0.0F, 0.0F}, -14.0F, 14.0F, -16.0F, 16.0F, 8.0F,
        -14.0F, 14.0F, -16.0F, 16.0F, {0.0F, 0.0F, 0.0F}, 0.0F, {}, {}};
}

void enterOpenTestRoom(sanctum::NavigationController& navigation) {
    navigation.enterPortalWorld(openTestRoom());
}

void movementIsTimeBasedAndAvailableInFixedViews() {
    // Simulate the same one-second key hold using two different frame rates.
    sanctum::NavigationController slowFrames;
    sanctum::NavigationController fastFrames;
    enterOpenTestRoom(slowFrames);
    enterOpenTestRoom(fastFrames);
    slowFrames.selectView(sanctum::ViewMode::Top);
    fastFrames.selectView(sanctum::ViewMode::Top);
    slowFrames.onKey(sanctum::Key::W, true);
    fastFrames.onKey(sanctum::Key::W, true);

    for (int i = 0; i < 20; ++i) {
        slowFrames.update(0.05F);
    }
    for (int i = 0; i < 100; ++i) {
        fastFrames.update(0.01F);
    }

    expect(close(slowFrames.playerPosition().z, fastFrames.playerPosition().z),
           "movement should be independent of frame rate");
    // A fixed camera does not disable player movement.
    expect(slowFrames.playerPosition().z < 0.0F,
           "W movement should work while a fixed camera view is selected");
}

void sceneChangesAndSpawnRestoreWork() {
    // The Library spawn faces -X (west) by the east door; hold W long enough to cross the
    // hall (the row z = -5.5 is clear of piers and the desk) and stop at the west limit.
    sanctum::NavigationController navigation;
    const sanctum::SceneLayout& library = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);
    expect(close(navigation.playerPosition().x, library.spawnPosition.x) &&
               close(navigation.playerPosition().z, library.spawnPosition.z) &&
               close(navigation.playerYawRadians(), library.spawnYawRadians),
           "a new controller should start at the Library spawn");
    stepMovement(navigation, sanctum::Key::W, 160);
    expect(close(navigation.playerPosition().x, library.walkMinX) &&
               close(navigation.playerPosition().z, library.spawnPosition.z),
           "player should stop at the library's west walk limit");

    // Switching to Relic Room spawns at (0, 0, 13) facing -Z (yaw 0).
    navigation.selectScene(sanctum::SceneId::RelicRoom);
    expect(close(navigation.playerPosition().x, 0.0F) &&
               close(navigation.playerPosition().y, 0.0F) &&
               close(navigation.playerPosition().z, 13.0F),
           "entering Relic Room should spawn at (0, 0, 13)");
    expect(close(navigation.playerYawRadians(), 0.0F),
           "Relic Room spawn yaw should face -Z");

    // Switching back restores Library position and yaw; selecting the active scene is a no-op.
    navigation.selectScene(sanctum::SceneId::Library);
    expect(navigation.scene() == sanctum::SceneId::Library &&
               close(navigation.playerPosition().x, library.walkMinX),
           "direct scene selection should restore Library position");
    navigation.toggleScene();
    expect(navigation.scene() == sanctum::SceneId::RelicRoom &&
               close(navigation.playerPosition().z, 13.0F),
           "scene toggle should work and restore Relic Room position");
}

void sceneMemoryCutawayShakeAndOverrideKeysWork() {
    // 1. Scene memory: saves/restores position & yaw per scene, ignores same-scene call,
    //    and clears any camera override when switching scenes.
    {
        sanctum::NavigationController nav;
        stepMovement(nav, sanctum::Key::D, 10); // x = 1.5
        stepMovement(nav, sanctum::Key::ArrowLeft, 5);
        const float libX = nav.playerPosition().x;
        const float libYaw = nav.playerYawRadians();

        nav.selectScene(sanctum::SceneId::RelicRoom);
        expect(close(nav.playerPosition().z, 13.0F) && close(nav.playerYawRadians(), 0.0F),
               "first entry to Relic Room should use spawn (0, 0, 13) yaw 0");
        stepMovement(nav, sanctum::Key::W, 10); // z = 11.5
        stepMovement(nav, sanctum::Key::ArrowRight, 5);
        const float relicZ = nav.playerPosition().z;
        const float relicYaw = nav.playerYawRadians();

        nav.selectScene(sanctum::SceneId::RelicRoom); // same scene: no-op
        expect(close(nav.playerPosition().z, relicZ) &&
                   close(nav.playerYawRadians(), relicYaw),
               "selecting the already-active scene should be a no-op");

        sanctum::CameraFrame cut;
        cut.eye = {1.0F, 2.0F, 3.0F};
        nav.setCameraOverride(cut);
        nav.selectScene(sanctum::SceneId::Library);
        expect(!nav.hasCameraOverride(),
               "selectScene should clear any active camera override");
        expect(close(nav.playerPosition().x, libX) &&
                   close(nav.playerYawRadians(), libYaw),
               "switching back to Library should restore saved position and yaw");

        nav.selectScene(sanctum::SceneId::RelicRoom);
        expect(close(nav.playerPosition().z, relicZ) &&
                   close(nav.playerYawRadians(), relicYaw),
               "switching back to Relic Room should restore saved position and yaw");
    }

    // 2. Cutaway per view: Top hides ceiling, Front hides +Z, Side hides +X, Perspective none.
    {
        sanctum::NavigationController nav;
        auto checkCut = [&](sanctum::RoomCutaway c, bool ceil, bool front, bool right,
                            std::string_view label) {
            expect(c.hideCeiling == ceil && c.hideFrontWall == front &&
                       c.hideRightWall == right,
                   label);
        };
        checkCut(nav.cutaway(), false, false, false, "Perspective should hide nothing");
        nav.selectView(sanctum::ViewMode::Top);
        checkCut(nav.cutaway(), true, false, false, "Top should hide only ceiling");
        nav.selectView(sanctum::ViewMode::Front);
        checkCut(nav.cutaway(), false, true, false, "Front should hide only +Z wall");
        nav.selectView(sanctum::ViewMode::Side);
        checkCut(nav.cutaway(), false, false, true, "Side should hide only +X wall");
        sanctum::CameraFrame cut;
        nav.setCameraOverride(cut);
        checkCut(nav.cutaway(), false, false, false, "override should hide nothing");
    }

    // 3. Camera shake: applies offset + roll around view direction across views & override,
    //    does not freeze movement, and clears when set to ({0,0,0}, 0).
    {
        sanctum::NavigationController nav;
        enterOpenTestRoom(nav);
        const auto basePersp = nav.camera(16.0F / 9.0F);
        constexpr float roll = 0.5F;
        nav.setCameraShake({0.2F, -0.1F, 0.3F}, roll);
        const auto shakenPersp = nav.camera(16.0F / 9.0F);
        expect(close(shakenPersp.eye.x, basePersp.eye.x + 0.2F) &&
                   close(shakenPersp.eye.y, basePersp.eye.y - 0.1F) &&
                   close(shakenPersp.eye.z, basePersp.eye.z + 0.3F),
               "shake offset should apply to Perspective eye");
        expect(close(shakenPersp.target.x, basePersp.target.x + 0.2F),
               "shake offset should apply to Perspective target");
        const float upLen = std::sqrt(shakenPersp.up.x * shakenPersp.up.x +
                                      shakenPersp.up.y * shakenPersp.up.y +
                                      shakenPersp.up.z * shakenPersp.up.z);
        expect(close(upLen, 1.0F) && std::abs(shakenPersp.up.x) > 0.1F,
               "shake roll should rotate up vector around view direction");

        // Movement must still work while shake is active.
        stepMovement(nav, sanctum::Key::W, 5);
        expect(nav.playerPosition().z < 0.0F,
               "camera shake must not freeze player movement");

        // Shake also applies on top of fixed views and camera overrides.
        nav.selectView(sanctum::ViewMode::Top);
        const auto shakenTop = nav.camera(16.0F / 9.0F);
        expect(close(shakenTop.eye.y, 28.0F - 0.1F),
               "shake should apply in fixed views");

        sanctum::CameraFrame cut;
        cut.eye = {0.0F, 2.0F, 5.0F};
        cut.target = {0.0F, 2.0F, 0.0F};
        nav.setCameraOverride(cut);
        const auto shakenCut = nav.camera(16.0F / 9.0F);
        expect(close(shakenCut.eye.x, 0.2F) && std::abs(shakenCut.up.x) > 0.1F,
               "shake should apply during a camera override");

        nav.setCameraShake({0.0F, 0.0F, 0.0F}, 0.0F);
        const auto unshakenCut = nav.camera(16.0F / 9.0F);
        expect(close(unshakenCut.eye.x, 0.0F) && close(unshakenCut.up.y, 1.0F),
               "zero shake should disable offset and roll");
    }

    // 4. Keys ignored while camera override is active.
    {
        sanctum::NavigationController nav;
        sanctum::CameraFrame cut;
        cut.eye = {4.0F, 3.0F, 2.0F};
        nav.setCameraOverride(cut);
        for (sanctum::Key k : {sanctum::Key::Top, sanctum::Key::Front, sanctum::Key::Side,
                               sanctum::Key::Perspective, sanctum::Key::ToggleScene,
                               sanctum::Key::ReturnToNavigation}) {
            nav.onKey(k, true);
            nav.onKey(k, false);
        }
        expect(nav.hasCameraOverride() &&
                   nav.scene() == sanctum::SceneId::Library &&
                   nav.view() == sanctum::ViewMode::Perspective &&
                   nav.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson &&
                   close(nav.camera(1.0F).eye.x, 4.0F),
               "view, scene, and reset keys should be ignored during a camera override");
    }
}

void relicRoomLimitsPedestalAndBoundaryFlagWork() {
    sanctum::NavigationController navigation;
    navigation.selectScene(sanctum::SceneId::RelicRoom);

    // Walk to x = 6.9 (outside the rotunda, whose columns reach r = 5.8), then test all four
    // walkable limits: x [-9, 9], z [-11, 13.5].
    stepMovement(navigation, sanctum::Key::D, 46); // x = 6.9, z = 13.0
    stepMovement(navigation, sanctum::Key::S, 20);
    expect(close(navigation.playerPosition().z, 13.5F), "Relic Room +Z limit should be 13.5");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on +Z wall contact");
    navigation.update(0.05F);
    expect(!navigation.hitBoundaryThisFrame(),
           "boundary flag should clear on the next frame when not touching");

    stepMovement(navigation, sanctum::Key::W, 170);
    expect(close(navigation.playerPosition().z, -11.0F), "Relic Room -Z limit should be -11.0");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on -Z wall contact");

    stepMovement(navigation, sanctum::Key::D, 40);
    expect(close(navigation.playerPosition().x, 9.0F), "Relic Room +X limit should be 9.0");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on +X wall contact");

    stepMovement(navigation, sanctum::Key::A, 130);
    expect(close(navigation.playerPosition().x, -9.0F), "Relic Room -X limit should be -9.0");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on -X wall contact");

    // Central pedestal (radius 1.0 at (0, 0)) push-out from all 4 cardinal directions.
    // 1) From +Z: walk north from spawn (0, 0, 13) through the rotunda's south gap.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 70); // z = 13.0 - 10.5 = 2.5, x stays 0
        expect(close(nav.playerPosition().x, 0.0F) && close(nav.playerPosition().z, 2.5F),
               "the rotunda should leave the spawn-to-pedestal path clear");
        stepMovement(nav, sanctum::Key::W, 11); // the last step pushes back to (0, 0, 1.0)
        expect(close(nav.playerPosition().x, 0.0F) && close(nav.playerPosition().z, 1.0F),
               "pedestal should push player out to +Z edge (0, 0, 1.0)");
        expect(nav.hitBoundaryThisFrame(), "boundary flag should be true on pedestal contact");
        nav.update(0.05F);
        expect(!nav.hitBoundaryThisFrame(),
               "boundary flag should be false on next frame after releasing key");
    }

    // 2) From -Z: inside the ring, go round the pedestal to (0, 0, -2.0), then walk +Z (S).
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 70); // (0, 2.5)
        stepMovement(nav, sanctum::Key::D, 17); // (2.55, 2.5)
        stepMovement(nav, sanctum::Key::W, 30); // (2.55, -2.0)
        stepMovement(nav, sanctum::Key::A, 17); // (0, -2.0)
        stepMovement(nav, sanctum::Key::S, 10); // into pedestal from north
        expect(close(nav.playerPosition().x, 0.0F) && close(nav.playerPosition().z, -1.0F),
               "pedestal should push player out to -Z edge (0, 0, -1.0)");
    }

    // 3) From +X and 4) from -X.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 70); // (0, 2.5)
        stepMovement(nav, sanctum::Key::D, 13); // (1.95, 2.5)
        stepMovement(nav, sanctum::Key::W, 16); // (1.95, 0.1)
        nav.onKey(sanctum::Key::W, true);
        nav.update(0.1F / 3.0F); // z = 0.0
        nav.onKey(sanctum::Key::W, false);
        stepMovement(nav, sanctum::Key::A, 10); // into pedestal from +X -> stops at x = 1.0
        expect(close(nav.playerPosition().x, 1.0F) && close(nav.playerPosition().z, 0.0F),
               "pedestal should push player out to +X edge (1.0, 0, 0)");

        stepMovement(nav, sanctum::Key::D, 7);  // x = 2.05
        stepMovement(nav, sanctum::Key::W, 20); // z = -3.0
        stepMovement(nav, sanctum::Key::A, 27); // x = -2.0
        stepMovement(nav, sanctum::Key::S, 20); // z = 0.0
        stepMovement(nav, sanctum::Key::D, 10); // into pedestal from -X -> stops at x = -1.0
        expect(close(nav.playerPosition().x, -1.0F) && close(nav.playerPosition().z, 0.0F),
               "pedestal should push player out to -X edge (-1.0, 0, 0)");
    }

    // A 1-second dt spike right in front of the pedestal must not tunnel through it.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 78); // z = 13.0 - 11.7 = 1.3
        nav.onKey(sanctum::Key::W, true);
        nav.update(1.0F); // clamped to 0.05s => max 0.15m step (1.3 -> 1.15)
        nav.update(1.0F); // 1.15 -> 1.0 at most, never tunnels to z < 0
        nav.onKey(sanctum::Key::W, false);
        expect(nav.playerPosition().z >= 1.0F - 0.001F,
               "1-second dt spike should not tunnel through the central pedestal");
    }
}

void relicRoomLayoutMatchesSpec() {
    const sanctum::SceneLayout& room = sanctum::NavigationController::layoutFor(sanctum::SceneId::RelicRoom);
    expect(close(room.minX, -12.0F) && close(room.maxX, 12.0F) && close(room.minZ, -15.0F) &&
               close(room.maxZ, 15.0F) && close(room.height, 9.0F),
           "Relic Room extents should be x [-12, 12], z [-15, 15], height 9");
    expect(close(room.walkMinX, -9.0F) && close(room.walkMaxX, 9.0F) &&
               close(room.walkMinZ, -11.0F) && close(room.walkMaxZ, 13.5F),
           "Relic Room walkable area should be x [-9, 9], z [-11, 13.5]");
    expect(close(room.spawnPosition.x, 0.0F) && close(room.spawnPosition.z, 13.0F) &&
               close(room.spawnYawRadians, 0.0F),
           "Relic Room spawn should be (0, 0, 13) facing -Z");
    expect(!room.blockedCircles.empty() && close(room.blockedCircles[0].center.x, 0.0F) &&
               close(room.blockedCircles[0].center.z, 0.0F) && close(room.blockedCircles[0].radius, 1.0F),
           "the first blocked circle should be the pedestal: radius 1.0 at (0, 0)");
    expect(room.blockedCircles.size() == 10, "pedestal + nine rotunda columns should be blocked");

    // No column may block a portal approach, the spellbook or the spawn point.
    auto blocked = [&](float x, float z) {
        for (const sanctum::BlockedCircle& c : room.blockedCircles) {
            if (std::hypot(x - c.center.x, z - c.center.z) < c.radius) return true;
        }
        return false;
    };
    for (const sanctum::Portal& portal : sanctum::relicRoomPortals()) {
        const sanctum::Vec3 stand = sanctum::returnPosition(portal);
        expect(!blocked(stand.x, stand.z), "a portal's approach point should not be blocked");
    }
    expect(!blocked(-6.0F, 7.5F), "the spellbook's approach should not be blocked");
    expect(!blocked(0.0F, 13.0F), "the spawn point should not be blocked");
}

void portalRangeAngleAndClosestTargetWork() {
    // Range and angle: 2.5 m and 35 degrees by default.
    sanctum::Interactable item{"target", {0.0F, 1.5F, -2.0F}, 2.5F, 35.0F, {}};
    const sanctum::Vec3 origin{0.0F, 0.0F, 0.0F};
    expect(sanctum::canInteract(item, origin, 0.0F), "a target 2 m straight ahead should be usable");
    expect(!sanctum::canInteract(item, {0.0F, 0.0F, 0.6F}, 0.0F), "a target 2.6 m away should be out of range");
    const float deg = 3.14159265F / 180.0F;
    expect(sanctum::canInteract(item, origin, 34.0F * deg), "facing 34 degrees off should be within 35");
    expect(!sanctum::canInteract(item, origin, 36.0F * deg), "facing 36 degrees off should be outside 35");
    expect(!sanctum::canInteract(item, origin, 3.14159265F), "a target behind the player should be ignored");
    expect(close(sanctum::facingAngleDegrees(origin, 0.0F, {2.0F, 0.0F, 0.0F}), 90.0F),
           "a target to the side should be 90 degrees off");

    // Relic Room portals use 2.5 m / 35 degrees and are reachable from the walkable area.
    for (const sanctum::Portal& portal : sanctum::relicRoomPortals()) {
        expect(close(portal.maxDist, 2.5F) && close(portal.maxAngleDeg, 35.0F),
               "portals should use maxDist 2.5 m and maxAngle 35 degrees");
        const sanctum::Interactable target = sanctum::makeInteractable(portal, {});
        const float edgeX = portal.surface.normal.x > 0.0F ? -9.0F : 9.0F;
        const float yawTowardPortal = sanctum::yawFacing({-portal.surface.normal.x, 0.0F, -portal.surface.normal.z});
        expect(sanctum::canInteract(target, {edgeX, 0.0F, portal.surface.center.z}, yawTowardPortal),
               "each portal should be usable from the walkable edge in front of it");
        expect(!sanctum::canInteract(target, {0.0F, 0.0F, portal.surface.center.z}, yawTowardPortal),
               "a portal should not be usable from the middle of the room");
    }

    // Closest valid target wins; a nearer target outside the angle does not.
    int fired = -1;
    sanctum::InteractableRegistry registry;
    registry.add({"portal", {0.0F, 1.5F, -2.2F}, 2.5F, 35.0F, [&] { fired = 0; }});
    registry.add({"object", {0.3F, 1.0F, -1.2F}, 2.5F, 40.0F, [&] { fired = 1; }});
    registry.add({"behind", {0.0F, 1.0F, 0.5F}, 2.5F, 40.0F, [&] { fired = 2; }});
    expect(registry.findTarget(origin, 0.0F) == 1, "the closer object should win over the portal");
    expect(registry.interact(origin, 0.0F) && fired == 1, "interact should run the closest target");
    sanctum::InteractableRegistry far;
    far.add({"portal", {0.0F, 1.5F, -2.2F}, 2.5F, 35.0F, [&] { fired = 0; }});
    far.add({"object", {2.0F, 1.0F, -0.2F}, 2.5F, 40.0F, [&] { fired = 1; }}); // nearer but 84 deg off
    expect(far.findTarget(origin, 0.0F) == 0, "a target outside its angle should not win");
    expect(far.findTarget({0.0F, 0.0F, 9.0F}, 0.0F) == -1, "nothing in range should give -1");
}

void portalWorldsAndReturnWork() {
    const auto& relicPortals = sanctum::relicRoomPortals();
    expect(relicPortals.size() == 4, "the Relic Room should have four portals");
    const sanctum::DestinationRegistry destinations = sanctum::defaultDestinations();
    std::set<std::string> worldIds;
    for (const sanctum::Portal& portal : relicPortals) {
        const sanctum::SceneFactory* factory = destinations.find(portal.name);
        expect(factory != nullptr, "every portal should have a registered destination");
        if (!factory) continue;
        const sanctum::PortalWorld world = (*factory)();
        expect(world.id == portal.destination, "the factory should build the portal's destination scene");
        expect(close(world.layout.maxX - world.layout.minX, 12.0F) &&
                   close(world.layout.maxZ - world.layout.minZ, 12.0F),
               "placeholder worlds should be 12 m x 12 m");
        worldIds.insert(world.id);
    }
    expect(worldIds.size() == 4, "the four portals should lead to four different worlds");

    // Return portal position: 2 m in front of the portal used, on the floor, inside the walk area.
    const sanctum::Portal& westNorth = relicPortals[0];
    const sanctum::Vec3 back = sanctum::returnPosition(westNorth);
    expect(close(back.x, -8.8F) && close(back.y, 0.0F) && close(back.z, -7.0F),
           "returning through Portal W-north should place the player at (-8.8, 0, -7)");

    sanctum::NavigationController nav;
    nav.selectScene(sanctum::SceneId::RelicRoom);
    const sanctum::PortalWorld world = (*destinations.find(westNorth.name))();
    nav.enterPortalWorld(world.layout);
    expect(nav.inPortalWorld() && close(nav.sceneLayout().maxX, 6.0F) &&
               close(nav.playerPosition().z, world.layout.spawnPosition.z),
           "entering a portal world should use its layout and spawn point");
    stepMovement(nav, sanctum::Key::W, 200);
    expect(nav.playerPosition().z <= world.layout.walkMaxZ + 0.001F, "portal world walls should clamp movement");
    nav.onKey(sanctum::Key::ToggleScene, true);
    nav.onKey(sanctum::Key::ToggleScene, false);
    expect(nav.inPortalWorld() && nav.scene() == sanctum::SceneId::RelicRoom,
           "Tab should not leave a portal world (Tab is Library <-> Relic Room only)");
    for (const sanctum::Portal& portal : relicPortals) {
        nav.enterPortalWorld(world.layout);
        const sanctum::Vec3 front = sanctum::returnPosition(portal);
        nav.leavePortalWorld(front, sanctum::yawFacing(portal.surface.normal));
        expect(!nav.inPortalWorld() && nav.scene() == sanctum::SceneId::RelicRoom &&
                   close(nav.playerPosition().x, front.x) && close(nav.playerPosition().z, front.z),
               "leaving a world should put the player in front of the portal they used");
        const float facing = sanctum::facingAngleDegrees(nav.playerPosition(), nav.playerYawRadians(),
                                                         {front.x + portal.surface.normal.x, 0.0F,
                                                          front.z + portal.surface.normal.z});
        expect(close(facing, 0.0F, 0.01F), "after returning the player should face into the room");
    }

    // The camera move takes 0.8 s of deltaTime and ends just in front of the surface.
    sanctum::PortalTransition move;
    sanctum::CameraFrame from;
    from.eye = {-8.0F, 1.65F, -7.0F};
    from.target = {-10.8F, 1.8F, -7.0F};
    move.start(from, westNorth.surface, 0.8F);
    bool done = false;
    for (int i = 0; i < 7 && !done; ++i) done = move.update(0.1F);
    expect(!done && move.active(), "the portal move should still be running after 0.7 s");
    done = move.update(0.1F);
    expect(done && !move.active(), "the portal move should finish after 0.8 s");
    expect(close(move.frame().eye.x, westNorth.surface.center.x + 0.15F) &&
               close(move.frame().eye.z, -7.0F),
           "the portal move should end at the portal surface");
}

bool finite(sanctum::Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

void everySceneWorksInEveryView() {
    // The controller built before main() has a valid third-person eye inside the Library.
    const auto& library = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);
    const auto staticEye = gStaticNavigation.camera(16.0F / 9.0F).eye;
    expect(staticEye.x >= library.minX && staticEye.x <= library.maxX &&
               staticEye.z >= library.minZ && staticEye.z <= library.maxZ,
           "a controller constructed during static initialisation should see the real Library layout");

    // Every layout passes validation.
    expect(sanctum::layoutProblem(library, "Library").empty(), "the Library layout should be valid");
    expect(sanctum::layoutProblem(sanctum::NavigationController::layoutFor(sanctum::SceneId::RelicRoom),
                                  "Relic Room").empty(),
           "the Relic Room layout should be valid");
    const sanctum::DestinationRegistry destinations = sanctum::defaultDestinations();
    for (const sanctum::Portal& portal : sanctum::relicRoomPortals()) {
        const sanctum::PortalWorld world = (*destinations.find(portal.name))();
        const sanctum::SceneLayout& l = world.layout;
        expect(sanctum::layoutProblem(l, world.id).empty(), "every portal world layout should be valid");
        expect(close(l.minX, -6.0F) && close(l.maxX, 6.0F) && close(l.minZ, -6.0F) && close(l.maxZ, 6.0F) &&
                   close(l.height, 5.0F) && close(l.walkMinX, -5.0F) && close(l.walkMaxX, 5.0F) &&
                   close(l.walkMinZ, -5.0F) && close(l.walkMaxZ, 5.0F),
               "portal worlds should be x/z [-6, 6], height 5, walkable [-5, 5]");
        const sanctum::PortalSurface& r = world.returnPortal.surface;
        expect(l.spawnPosition.z > r.center.z && close(l.spawnPosition.x, r.center.x),
               "portal world spawn should be in front of the return portal");
    }

    // Construct every scene, then update and query the camera in all views and both styles.
    const sanctum::PortalWorld world = (*destinations.find("Portal W-north"))();
    for (int scene = 0; scene < 3; ++scene) {
        sanctum::NavigationController nav;
        if (scene >= 1) nav.selectScene(sanctum::SceneId::RelicRoom);
        if (scene == 2) nav.enterPortalWorld(world.layout);
        const sanctum::SceneLayout& layout = nav.sceneLayout();
        for (sanctum::ViewMode mode : {sanctum::ViewMode::Top, sanctum::ViewMode::Front,
                                       sanctum::ViewMode::Side, sanctum::ViewMode::Perspective,
                                       sanctum::ViewMode::Perspective}) {
            nav.activateView(mode); // the second Perspective toggles to first person
            stepMovement(nav, sanctum::Key::W, 40);
            stepMovement(nav, sanctum::Key::D, 40);
            nav.update(0.016F);
            const sanctum::CameraFrame cam = nav.camera(16.0F / 9.0F);
            const sanctum::Vec3 p = nav.playerPosition();
            expect(finite(cam.eye) && finite(cam.target) && finite(p),
                   "camera and player should stay finite in every scene and view");
            expect(p.x >= layout.walkMinX - 0.001F && p.x <= layout.walkMaxX + 0.001F &&
                       p.z >= layout.walkMinZ - 0.001F && p.z <= layout.walkMaxZ + 0.001F,
                   "the player should stay inside the walk limits in every scene and view");
            if (!cam.orthographic) {
                expect(cam.eye.x >= layout.minX && cam.eye.x <= layout.maxX &&
                           cam.eye.z >= layout.minZ && cam.eye.z <= layout.maxZ,
                       "the perspective eye should stay inside the room in every scene");
            }
        }
    }
}

void invalidLayoutsAndInvertedClampsAreCaught() {
    sanctum::SceneLayout empty{}; // everything left at 0
    expect(sanctum::layoutProblem(empty, "Empty").find("Empty") != std::string::npos,
           "an all-zero layout should be rejected with the scene's name");
    sanctum::SceneLayout swapped = sanctum::NavigationController::layoutFor(sanctum::SceneId::RelicRoom);
    swapped.walkMinX = 3.0F;
    swapped.walkMaxX = -3.0F;
    expect(!sanctum::layoutProblem(swapped, "Swapped").empty(), "walk min > max should be rejected");
    sanctum::SceneLayout outside = swapped;
    outside.walkMinX = -20.0F;
    outside.walkMaxX = 20.0F;
    expect(!sanctum::layoutProblem(outside, "Outside").empty(), "walk limits outside the extents should be rejected");
    sanctum::SceneLayout tiny = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);
    tiny.minX = -0.2F;
    tiny.maxX = 0.2F;
    tiny.walkMinX = -0.1F;
    tiny.walkMaxX = 0.1F;
    expect(!sanctum::layoutProblem(tiny, "Tiny").empty(), "extents under 2 x the wall margin should be rejected");

    expect(close(sanctum::safeClamp(5.0F, 0.0F, 2.0F), 2.0F), "safeClamp should clamp a normal range");
    expect(close(sanctum::safeClamp(5.0F, 0.25F, -0.25F), 0.0F),
           "safeClamp should use the midpoint of an inverted range instead of asserting");
}

void modelTablesHaveNoRepeats() {
    std::set<std::string> relicPaths;
    for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
        if (slot.path.empty()) continue; // MISSING stand-in
        expect(relicPaths.insert(slot.path).second, "a model path should appear only once in the Relic Room table");
    }
    std::set<std::string> libraryPaths;
    for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
        expect(slot.path.empty() || relicPaths.count(slot.path) == 0,
               "no model should be used in both the Library and the Relic Room");
        expect(slot.path.empty() || libraryPaths.insert(slot.path).second,
               "a model path should appear only once in the Library table");
    }
    // The player character is drawn separately: it is in neither scene's model table.
    expect(relicPaths.count(sanctum::playerModelPath) == 0 && libraryPaths.count(sanctum::playerModelPath) == 0,
           "the player character model should not be a Library or Relic Room model");
    expect(close(sanctum::playerModelHeight, 1.85F), "the player character should be 1.85 m tall");
    // Exactly one portal frame is a downloaded model; it is the table's only copy of it.
    int modelFrames = 0;
    for (const sanctum::Portal& portal : sanctum::relicRoomPortals()) {
        if (portal.frameModel.empty()) continue;
        ++modelFrames;
        expect(relicPaths.count(portal.frameModel) == 1, "a model portal frame should come from the table");
    }
    expect(modelFrames == 1, "portal 1 uses the pillar model; portals 2-4 use code-built arches");
}

void libraryHallLayoutAndObstaclesWork() {
    const sanctum::SceneLayout& library = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);

    // The hall model is the Library's only room shell, placed, and as tall as the layout.
    int shells = 0;
    for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
        if (!slot.roomShell) continue;
        ++shells;
        expect(slot.placed && slot.path == "models/library/scene.gltf" &&
                   slot.mode == sanctum::SizeMode::Height && close(slot.size, library.height) &&
                   close(slot.position.x, library.center.x) && close(slot.position.z, library.center.z),
               "the library hall model should be centred on the layout and as tall as it");
    }
    expect(shells == 1, "the Library table should have exactly one room-shell model");

    // Walk limits are at least 0.8 m inside the extents; the spawn is by the east door facing -X.
    expect(library.walkMinX - library.minX >= 0.8F && library.maxX - library.walkMaxX >= 0.8F &&
               library.walkMinZ - library.minZ >= 0.8F && library.maxZ - library.walkMaxZ >= 0.8F,
           "Library walk limits should be at least 0.8 m inside the walls");
    expect(library.spawnPosition.x > 5.0F && close(library.spawnYawRadians, 1.5707963F),
           "the Library spawn should be by the east door, facing west into the hall");
    expect(library.blockedBoxes.size() == 9 && library.blockedCircles.size() == 2,
           "the Library should block eight piers and the table (boxes) and two columns (circles)");

    // The reading table model, its blocked box and the book set on it stay in step.
    {
        const sanctum::ModelSlot* table = nullptr;
        const sanctum::ModelSlot* books = nullptr;
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            if (slot.path == "models/wooden_table/scene.gltf") table = &slot;
            if (slot.path == "models/magic_book_set/scene.gltf") books = &slot;
        }
        expect(table && table->placed && table->mode == sanctum::SizeMode::Height &&
                   close(table->size, sanctum::libraryTableHeight) && close(table->position.y, 0.0F),
               "the wooden table should be placed, scaled to its real height, standing on the floor");
        expect(table && close(table->size, 0.78F, 0.05F), "the table should be about 0.78 m tall");
        const sanctum::BlockedBox& box = library.blockedBoxes.back();
        expect(table && close(box.center.x, table->position.x) && close(box.center.z, table->position.z) &&
                   close(box.halfX, sanctum::libraryTableHalfX + 0.35F) &&
                   close(box.halfZ, sanctum::libraryTableHalfZ + 0.35F),
               "the table's blocked box should match the table's position and size (plus clearance)");
        // At least 1.5 m of floor between the table and every wall face and pier.
        const float tableMinX = box.center.x - sanctum::libraryTableHalfX;
        const float tableMaxX = box.center.x + sanctum::libraryTableHalfX;
        const float tableMinZ = box.center.z - sanctum::libraryTableHalfZ;
        const float tableMaxZ = box.center.z + sanctum::libraryTableHalfZ;
        expect(tableMinX - (library.walkMinX - 0.8F) >= 1.5F && (library.walkMaxX + 0.8F) - tableMaxX >= 1.5F &&
                   tableMinZ - (library.walkMinZ - 0.8F) >= 1.5F && (library.walkMaxZ + 0.8F) - tableMaxZ >= 1.5F,
               "the table should stand at least 1.5 m from the walls and shelves");
        for (std::size_t i = 0; i + 1 < library.blockedBoxes.size(); ++i) {
            const sanctum::BlockedBox& pier = library.blockedBoxes[i];
            const float gapX = std::max({0.0F, (pier.center.x - pier.halfX + 0.35F) - tableMaxX,
                                         tableMinX - (pier.center.x + pier.halfX - 0.35F)});
            const float gapZ = std::max({0.0F, (pier.center.z - pier.halfZ + 0.35F) - tableMaxZ,
                                         tableMinZ - (pier.center.z + pier.halfZ - 0.35F)});
            expect(std::hypot(gapX, gapZ) >= 1.5F, "the table should stand at least 1.5 m from every pier");
        }
        // Walkable all the way round: a path wider than the player's clearance on every side.
        expect(box.center.x - box.halfX - library.walkMinX > 1.0F && library.walkMaxX - (box.center.x + box.halfX) > 1.0F &&
                   box.center.z - box.halfZ - library.walkMinZ > 1.0F && library.walkMaxZ - (box.center.z + box.halfZ) > 1.0F,
               "the player should be able to walk all the way around the table");

        // The book set lies on the tabletop: its base at the table's top, its footprint inside it.
        expect(books && books->placed && books->mode == sanctum::SizeMode::Height &&
                   close(books->position.y, sanctum::libraryTableHeight, 0.001F),
               "the book set's base should be at the tabletop height (within 1 mm)");
        expect(books && close(books->yawDegrees, 20.0F) && close(books->size, sanctum::libraryBookSetHeight),
               "the book set should be turned 20 degrees and kept at real size (books about 0.25 m)");
        const sanctum::Vec3 c = sanctum::libraryBookSetCenter();
        constexpr float halfOutlineX = 0.925F * 0.5F; // turned outline, measured from the vertices
        constexpr float halfOutlineZ = 0.722F * 0.5F;
        expect(c.x - halfOutlineX >= box.center.x - sanctum::libraryTableHalfX &&
                   c.x + halfOutlineX <= box.center.x + sanctum::libraryTableHalfX &&
                   c.z - halfOutlineZ >= box.center.z - sanctum::libraryTableHalfZ &&
                   c.z + halfOutlineZ <= box.center.z + sanctum::libraryTableHalfZ,
               "the book set should sit fully on the tabletop without overhanging");

        // The book set is an interactable: 2.5 m, 40 degrees, and it runs its callback.
        bool used = false;
        const sanctum::Interactable book = sanctum::makeMagicBookSetInteractable([&used] { used = true; });
        expect(close(book.maxDist, 2.5F) && close(book.maxAngleDeg, 40.0F) &&
                   close(book.position.x, c.x) && close(book.position.z, c.z),
               "the book set interactable should be at the set with 2.5 m / 40 degree limits");
        sanctum::InteractableRegistry registry;
        registry.add(book);
        // Standing north of the table (outside its box), facing south (+Z: yaw pi) at the books.
        const sanctum::Vec3 player{c.x, 0.0F, box.center.z - box.halfZ - 0.2F};
        expect(registry.interact(player, 3.14159265F) && used, "E in front of the table should use the book set");
    }

    // Walking into the reading desk (the last blocked box) stops at its edge.
    {
        sanctum::SceneLayout start = library;
        start.spawnPosition = {0.0F, 0.0F, 2.5F};
        start.spawnYawRadians = 0.0F; // facing -Z, towards the desk
        sanctum::NavigationController nav;
        nav.enterPortalWorld(start);
        stepMovement(nav, sanctum::Key::W, 40);
        const sanctum::BlockedBox& desk = library.blockedBoxes.back();
        expect(close(nav.playerPosition().z, desk.center.z + desk.halfZ) && close(nav.playerPosition().x, 0.0F),
               "the player should stop at the reading desk");
        expect(nav.hitBoundaryThisFrame(), "the boundary flag should be set against a blocked box");
    }
    // A box pushes out through its nearest side: step into a pier from its west face.
    {
        const sanctum::BlockedBox& pier = library.blockedBoxes[1]; // west row, second from the south
        sanctum::SceneLayout start = library;
        start.spawnPosition = {pier.center.x + pier.halfX + 0.5F, 0.0F, pier.center.z};
        start.spawnYawRadians = 1.5707963F; // facing -X, towards the pier
        sanctum::NavigationController nav;
        nav.enterPortalWorld(start);
        stepMovement(nav, sanctum::Key::W, 20);
        expect(close(nav.playerPosition().x, pier.center.x + pier.halfX) &&
                   close(nav.playerPosition().z, pier.center.z),
               "a pier should stop the player at its face");
    }

    // Validation catches a spawn inside a box and boxes without size.
    sanctum::SceneLayout bad = library;
    bad.spawnPosition = {0.0F, 0.0F, sanctum::libraryDeskZ()}; // inside the desk
    expect(!sanctum::layoutProblem(bad, "Bad").empty(), "a spawn inside a blocked box should be rejected");
    bad = library;
    bad.blockedBoxes[0].halfX = 0.0F;
    expect(!sanctum::layoutProblem(bad, "Bad").empty(), "a blocked box without size should be rejected");
}

void fixedViewTurningAndThirdPersonCameraWork() {
    // 1. ArrowLeft/ArrowRight turn in ALL views; Up/Down pitch only in Perspective;
    //    nothing turns while cameraOverride is active; WASD stays player-facing-relative.
    for (sanctum::ViewMode mode : {sanctum::ViewMode::Perspective, sanctum::ViewMode::Top,
                                   sanctum::ViewMode::Front, sanctum::ViewMode::Side}) {
        sanctum::NavigationController nav;
        enterOpenTestRoom(nav);
        nav.selectView(mode);
        stepMovement(nav, sanctum::Key::ArrowRight, 10);
        expect(nav.playerYawRadians() < 0.0F,
               "ArrowRight should turn clockwise in every view");

        const float beforeOverrideYaw = nav.playerYawRadians();
        sanctum::CameraFrame cut;
        cut.eye = {0.0F, 5.0F, 5.0F};
        nav.setCameraOverride(cut);
        stepMovement(nav, sanctum::Key::ArrowLeft, 5);
        expect(close(nav.playerYawRadians(), beforeOverrideYaw),
               "arrows should not turn the player while a camera override is active");
        nav.setCameraOverride(std::nullopt);

        // W moves along the player's turned facing (+X, -Z), not fixed camera axes.
        stepMovement(nav, sanctum::Key::W, 10);
        expect(nav.playerPosition().x > 0.0F && nav.playerPosition().z < 0.0F,
               "WASD movement should stay relative to player facing in every view");
    }

    // Pitch only changes in Perspective, not in fixed views.
    {
        sanctum::NavigationController nav;
        nav.selectView(sanctum::ViewMode::Top);
        stepMovement(nav, sanctum::Key::ArrowUp, 10);
        nav.selectView(sanctum::ViewMode::Perspective);
        const auto pCam = nav.camera(16.0F / 9.0F);
        expect(close(pCam.target.y, 1.35F),
               "ArrowUp in Top view should not change Perspective pitch");
        stepMovement(nav, sanctum::Key::ArrowUp, 10);
        expect(nav.camera(16.0F / 9.0F).target.y > 1.35F,
               "ArrowUp in Perspective view should pitch target upward");
    }

    // 2. At Relic Room spawn (0, 0, 13), third-person eye is clamped inside the room extents.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        const auto& layout = nav.sceneLayout();
        const auto spawnCam = nav.camera(16.0F / 9.0F);
        expect(spawnCam.eye.x >= layout.minX + 0.25F - 0.001F &&
                   spawnCam.eye.x <= layout.maxX - 0.25F + 0.001F &&
                   spawnCam.eye.z >= layout.minZ + 0.25F - 0.001F &&
                   spawnCam.eye.z <= layout.maxZ - 0.25F + 0.001F &&
                   spawnCam.eye.y >= layout.center.y + 0.5F - 0.001F,
               "Relic Room spawn (0,0,13) third-person eye should stay inside the room");
    }

    // 3. Yaw 0, 90, 180, 270 degrees keep the camera on the player's right shoulder,
    //    and exponential smoothing converges smoothly without swooping on scene/view switch.
    {
        constexpr float halfPi = 1.5707963267948966F;
        sanctum::NavigationConfig exactQuarterTurn{3.0F, halfPi, 1.4F};
        sanctum::NavigationController nav(exactQuarterTurn);
        enterOpenTestRoom(nav);

        auto settle = [&]() {
            for (int i = 0; i < 30; ++i) {
                nav.update(0.05F);
            }
        };

        // 0 deg: forward=(0,0,-1), right=(+1,0,0) -> eye=(+0.45, 2.25, +3.2)
        auto cam0 = nav.camera(16.0F / 9.0F);
        expect(close(cam0.eye.x, 0.45F) && close(cam0.eye.y, 2.25F) && close(cam0.eye.z, 3.2F),
               "yaw 0 deg should place third-person eye behind (-Z -> +Z) and on right shoulder (+X)");

        // 90 deg CCW (ArrowLeft for 1s): forward=(-1,0,0), right=(0,0,-1) -> eye=(+3.2, 2.25, -0.45)
        stepMovement(nav, sanctum::Key::ArrowLeft, 20);
        const float midEyeX = nav.camera(16.0F / 9.0F).eye.x;
        expect(midEyeX > 0.45F && midEyeX < 3.2F,
               "third-person eye should smooth gradually during turn rather than snapping instantly");
        settle();
        auto cam90 = nav.camera(16.0F / 9.0F);
        expect(close(cam90.eye.x, 3.2F, 0.01F) && close(cam90.eye.z, -0.45F, 0.01F),
               "yaw 90 deg should place eye behind (+X) and on right shoulder (-Z)");

        // 180 deg: forward=(0,0,+1), right=(-1,0,0) -> eye=(-0.45, 2.25, -3.2)
        stepMovement(nav, sanctum::Key::ArrowLeft, 20);
        settle();
        auto cam180 = nav.camera(16.0F / 9.0F);
        expect(close(cam180.eye.x, -0.45F, 0.01F) && close(cam180.eye.z, -3.2F, 0.01F),
               "yaw 180 deg should place eye behind (-Z) and on right shoulder (-X)");

        // 270 deg: forward=(+1,0,0), right=(0,0,+1) -> eye=(-3.2, 2.25, +0.45)
        stepMovement(nav, sanctum::Key::ArrowLeft, 20);
        settle();
        auto cam270 = nav.camera(16.0F / 9.0F);
        expect(close(cam270.eye.x, -3.2F, 0.01F) && close(cam270.eye.z, 0.45F, 0.01F),
               "yaw 270 deg should place eye behind (-X) and on right shoulder (+Z)");

        // Leaving the room for the Relic Room at (0, 0, 13), yaw 0, snaps the eye at once.
        nav.leavePortalWorld({0.0F, 0.0F, 13.0F}, 0.0F);
        const auto switchedCam = nav.camera(16.0F / 9.0F);
        expect(close(switchedCam.eye.x, 0.45F) && close(switchedCam.eye.z, 14.75F),
               "switching scenes should snap third-person eye immediately without swooping");
        // Tab to the Library: the eye is already where it settles (no swoop from the Relic Room).
        nav.selectScene(sanctum::SceneId::Library);
        const auto libraryCam = nav.camera(16.0F / 9.0F);
        settle();
        const auto settledLibraryCam = nav.camera(16.0F / 9.0F);
        expect(close(libraryCam.eye.x, settledLibraryCam.eye.x, 0.01F) &&
                   close(libraryCam.eye.z, settledLibraryCam.eye.z, 0.01F),
               "switching to the Library should snap the third-person eye without swooping");
    }
}

void mouseLookWorksAcrossViewsAndRespectsOverride() {
    sanctum::NavigationController nav;
    const float startYaw = nav.playerYawRadians();

    // 1. No movement when the right mouse button isn't held.
    nav.onMouseMove(100.0F, -50.0F);
    expect(close(nav.playerYawRadians(), startYaw) &&
               close(nav.camera(16.0F / 9.0F).target.y, 1.35F),
           "mouse move without right-button capture should do nothing");

    // 2. First delta after capture is ignored; +100 px turns right by 0.25 rad.
    nav.onMouseLook(true);
    nav.onMouseMove(500.0F, -500.0F); // ignored first delta on capture start
    expect(close(nav.playerYawRadians(), startYaw) &&
               close(nav.camera(16.0F / 9.0F).target.y, 1.35F),
           "first mouse delta after capture starts should be ignored");

    nav.onMouseMove(100.0F, 0.0F);
    expect(close(nav.playerYawRadians(), startYaw - 0.25F),
           "moving right +100 px should turn right by 0.25 rad");

    // 3. Pitch clamps to +-85 degrees (same limit as arrow keys).
    nav.onMouseMove(0.0F, -10000.0F);
    const float targetUpY = nav.camera(16.0F / 9.0F).target.y;
    nav.onMouseMove(0.0F, -10000.0F);
    expect(close(nav.camera(16.0F / 9.0F).target.y, targetUpY),
           "upward mouse pitch should clamp at maxPitchRadians");
    nav.onMouseMove(0.0F, 20000.0F);
    const float targetDownY = nav.camera(16.0F / 9.0F).target.y;
    nav.onMouseMove(0.0F, 10000.0F);
    expect(close(nav.camera(16.0F / 9.0F).target.y, targetDownY) &&
               targetDownY < 1.35F,
           "downward mouse pitch should clamp at -maxPitchRadians");

    // 4. In Top/Front/Side views, mouse X turns yaw and mouse Y is ignored.
    nav.onMouseMove(0.0F, -5000.0F); // back to max upward pitch
    const float savedUpY = nav.camera(16.0F / 9.0F).target.y;
    for (sanctum::ViewMode mode : {sanctum::ViewMode::Top, sanctum::ViewMode::Front,
                                   sanctum::ViewMode::Side}) {
        nav.selectView(mode);
        const float yawBefore = nav.playerYawRadians();
        nav.onMouseMove(-40.0F, 2000.0F);
        expect(close(nav.playerYawRadians(), yawBefore + 0.1F),
               "mouse X should turn player yaw in fixed views");
    }
    nav.selectView(sanctum::ViewMode::Perspective);
    expect(close(nav.camera(16.0F / 9.0F).target.y, savedUpY),
           "mouse Y in fixed views should not alter Perspective pitch");

    // 5. Arrow keys keep working alongside mouse look.
    const float yawBeforeArrows = nav.playerYawRadians();
    stepMovement(nav, sanctum::Key::ArrowRight, 5);
    expect(nav.playerYawRadians() < yawBeforeArrows,
           "arrow keys should continue turning alongside mouse look");

    // 6. Camera override blocks mouse look and scroll.
    sanctum::CameraFrame cut;
    cut.eye = {1.0F, 2.0F, 3.0F};
    nav.setCameraOverride(cut);
    const float yawDuringOverride = nav.playerYawRadians();
    nav.onMouseMove(200.0F, 200.0F);
    nav.onScroll(5.0F);
    expect(close(nav.playerYawRadians(), yawDuringOverride) &&
               close(nav.thirdPersonDistance(), 3.2F),
           "mouse look and scroll should be ignored during a camera override");
    nav.setCameraOverride(std::nullopt);

    // 7. Releasing right button disables mouse look.
    nav.onMouseLook(false);
    const float yawAfterRelease = nav.playerYawRadians();
    nav.onMouseMove(100.0F, 0.0F);
    expect(close(nav.playerYawRadians(), yawAfterRelease),
           "mouse move after releasing right button should do nothing");

    // 8. Scroll wheel adjusts third-person distance in [2.0, 5.0] m.
    nav.onScroll(10.0F);
    expect(close(nav.thirdPersonDistance(), 2.0F),
           "scrolling in should clamp third-person distance at 2.0 m");
    nav.onScroll(-20.0F);
    expect(close(nav.thirdPersonDistance(), 5.0F),
           "scrolling out should clamp third-person distance at 5.0 m");
}

void perspectiveToggleAndNavigationResetWork() {
    // Perspective starts third-person, and pressing the same view toggles to first-person.
    sanctum::NavigationController navigation;
    expect(navigation.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson,
           "third-person perspective should be the initial navigation view");
    navigation.onKey(sanctum::Key::Perspective, true);
    expect(navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson,
           "Perspective should switch to first person when already selected");
    navigation.onKey(sanctum::Key::Perspective, false);
    navigation.onKey(sanctum::Key::Perspective, true);
    expect(navigation.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson,
           "Perspective should switch back to third person");

    // A scripted interaction can temporarily supply its own camera frame.
    sanctum::CameraFrame cut;
    cut.eye = {10.0F, 10.0F, 10.0F};
    navigation.setCameraOverride(cut);
    expect(close(navigation.camera(1.0F).eye.x, 10.0F),
           "camera override should be available to interaction code");
    navigation.returnToNavigation();
    expect(navigation.view() == sanctum::ViewMode::Perspective &&
               navigation.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson,
           "navigation reset should restore normal third-person controls");
    expect(!close(navigation.camera(1.0F).eye.x, 10.0F),
           "navigation reset should clear the camera override");
}

void fixedViewsFrameTheirSceneAndOverlayButtonsCanBeClicked() {
    // Fixed views use orthographic camera framing for the complete room.
    sanctum::NavigationController navigation;
    navigation.selectView(sanctum::ViewMode::Top);
    const auto top = navigation.camera(16.0F / 9.0F);
    expect(top.orthographic, "top view should use orthographic projection");
    const sanctum::SceneLayout& library = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);
    expect(top.orthographicHalfHeight * 2.0F >= library.maxZ - library.minZ &&
               top.orthographicHalfWidth * 2.0F >= library.maxX - library.minX,
           "top view should frame the full library hall");

    navigation.selectScene(sanctum::SceneId::RelicRoom);
    const auto relicTop = navigation.camera(16.0F / 9.0F);
    expect(relicTop.orthographicHalfWidth * 2.0F >= 24.0F &&
               relicTop.orthographicHalfHeight * 2.0F >= 30.0F,
           "top view should frame the full 24x30 Relic Room extents");
    navigation.selectView(sanctum::ViewMode::Front);
    const auto relicFront = navigation.camera(16.0F / 9.0F);
    expect(relicFront.orthographicHalfWidth * 2.0F >= 24.0F &&
               relicFront.orthographicHalfHeight * 2.0F >= 9.0F && relicFront.eye.z > 15.0F,
           "front view should frame the 24 m width and 9 m height from outside the +Z wall");
    navigation.selectView(sanctum::ViewMode::Side);
    const auto relicSide = navigation.camera(16.0F / 9.0F);
    expect(relicSide.orthographicHalfWidth * 2.0F >= 30.0F && relicSide.eye.x > 12.0F,
           "side view should frame the 30 m depth from outside the +X wall");
    navigation.selectView(sanctum::ViewMode::Top);
    navigation.selectScene(sanctum::SceneId::Library);

    // The overlay shares its button rectangles between drawing and click detection.
    sanctum::ViewOverlay overlay;
    const auto buttons = overlay.buttons(800.0F);
    const auto clicked = overlay.viewAt(buttons[3].bounds.x + 2.0F,
                                        buttons[3].bounds.y + 2.0F, 800.0F);
    expect(clicked == sanctum::ViewMode::Perspective,
           "clicking the Perspective overlay button should select that view");
    expect(overlay.handleClick(navigation, buttons[3].bounds.x + 2.0F,
                               buttons[3].bounds.y + 2.0F, 800.0F),
           "clicking a view button should activate it");
    expect(navigation.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson,
           "entering Perspective from a fixed view should use third-person framing");
    expect(overlay.handleClick(navigation, buttons[3].bounds.x + 2.0F,
                               buttons[3].bounds.y + 2.0F, 800.0F),
           "clicking Perspective again should remain an accepted button action");
    expect(navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson,
           "activating Perspective again should toggle first-person framing");

    expect(!overlay.handleClick(navigation, 0.0F, 0.0F, 800.0F),
           "clicking outside the controls should not change the view");

    RecordingCanvas canvas;
    overlay.draw(canvas, 800.0F, sanctum::ViewMode::Perspective);
    expect(canvas.rectangles == 4 && canvas.texts == 4,
           "overlay should draw four 2D buttons and their labels");
}

} // namespace

int main() {
    // Keep tests small and independent; report every failure in one run.
    movementIsTimeBasedAndAvailableInFixedViews();
    sceneChangesAndSpawnRestoreWork();
    sceneMemoryCutawayShakeAndOverrideKeysWork();
    relicRoomLimitsPedestalAndBoundaryFlagWork();
    relicRoomLayoutMatchesSpec();
    portalRangeAngleAndClosestTargetWork();
    portalWorldsAndReturnWork();
    modelTablesHaveNoRepeats();
    libraryHallLayoutAndObstaclesWork();
    everySceneWorksInEveryView();
    invalidLayoutsAndInvertedClampsAreCaught();
    fixedViewTurningAndThirdPersonCameraWork();
    mouseLookWorksAcrossViewsAndRespectsOverride();
    perspectiveToggleAndNavigationResetWork();
    fixedViewsFrameTheirSceneAndOverlayButtonsCanBeClicked();

    if (failures != 0) {
        std::cerr << failures << " test(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All navigation and portal tests passed.\n";
    return EXIT_SUCCESS;
}
