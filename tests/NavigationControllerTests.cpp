// NavigationControllerTests.cpp - automated tests for the GL-free game logic.
//
// What it does: builds the sanctum_navigation library's classes without any window or
// OpenGL and checks them with expect(): movement, collisions and walk limits, scene switching,
// camera views, interaction range/angle, the model tables, the Doom stalker, the storm, the
// view buttons and the Relic Room's cave ceiling. Run with `ctest` (or run the
// sanctum_navigation_tests program); it prints every failed check and returns a non-zero exit
// code if any failed.
//
// How it connects: it includes the public headers in include/sanctum (the same code the
// demo in src/NavigationDemoGL.cpp uses), so a passing run means the rules the demo relies
// on hold. Many checks map to spec items (boundaries, time-based movement, interaction
// range and angle, views framing the whole scene, no repeated models in the tables).
#include "sanctum/NavigationController.hpp"
#include "sanctum/CaveCeiling.hpp"
#include "sanctum/DoomStalker.hpp"
#include "sanctum/StormSystem.hpp"
#include "sanctum/Interactable.hpp"
#include "sanctum/SceneModels.hpp"
#include "sanctum/ViewOverlay.hpp"
#include "../src/InteractionConfig.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <optional>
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

// True if a and b differ by at most `tolerance`.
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

// Holds `key` down for `steps` updates of deltaSeconds each, then releases it. Used by most
// movement tests to simulate the player holding a key.
void stepMovement(sanctum::NavigationController& navigation, sanctum::Key key,
                  int steps, float deltaSeconds = 0.05F) {
    navigation.onKey(key, true);
    for (int i = 0; i < steps; ++i) {
        navigation.update(deltaSeconds);
    }
    navigation.onKey(key, false);
}

// An empty 28 m x 32 m room with the spawn at the origin facing -Z. Generic movement and
// camera tests run in it (entered as a temporary room) so they do not depend on the
// Library's spawn point, piers and desk.
sanctum::SceneLayout openTestRoom() {
    return sanctum::SceneLayout{
        {0.0F, 0.0F, 0.0F}, -14.0F, 14.0F, -16.0F, 16.0F, 8.0F,
        -14.0F, 14.0F, -16.0F, 16.0F, {0.0F, 0.0F, 0.0F}, 0.0F, {}, {}};
}

// Moves `navigation` into the open test room (as a temporary "portal world" room).
void enterOpenTestRoom(sanctum::NavigationController& navigation) {
    navigation.enterPortalWorld(openTestRoom());
}

// Spec, Keyboard navigation: movement must be time-based. Holding W for one second at 20 FPS
// and at 100 FPS must end in the same place. Also checks that W still moves the player in a
// fixed (Top) view (Spec, View Buttons: move the player normally in every view).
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

// Spec, Scenes: switching scenes with a keypress at any time. Checks walking to the walk limit,
// switching scenes and coming back to the saved position.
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

// Checks per-scene position memory, which walls the fixed views cut away, camera shake (horror
// mode) and that movement keys are ignored while an interaction camera override is active.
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

    // 4. View and reset keys ignored while camera override is active; ToggleScene switches at any time.
    {
        sanctum::NavigationController nav;
        sanctum::CameraFrame cut;
        cut.eye = {4.0F, 3.0F, 2.0F};
        nav.setCameraOverride(cut);
        for (sanctum::Key k : {sanctum::Key::Top, sanctum::Key::Front, sanctum::Key::Side,
                               sanctum::Key::Perspective, sanctum::Key::ReturnToNavigation}) {
            nav.onKey(k, true);
            nav.onKey(k, false);
        }
        expect(nav.hasCameraOverride() &&
                   nav.scene() == sanctum::SceneId::Library &&
                   nav.view() == sanctum::ViewMode::Perspective &&
                   nav.perspectiveStyle() == sanctum::PerspectiveStyle::ThirdPerson &&
                   close(nav.camera(1.0F).eye.x, 4.0F),
               "view and reset keys should be ignored during a camera override");

        nav.onKey(sanctum::Key::ToggleScene, true);
        nav.onKey(sanctum::Key::ToggleScene, false);
        expect(!nav.hasCameraOverride() && nav.scene() == sanctum::SceneId::RelicRoom,
               "ToggleScene should switch scenes even during a camera override and clear it");
    }
}

// Spec, Scenes: the player cannot move outside the boundaries. Walks into all four Relic Room
// limits and the central pedestal, and checks the "hit a boundary" flag used for the bump sound.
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

// Checks the Relic Room's size, walk limits, spawn point and obstacle layout.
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
           "the first blocked circle should be the altar: radius 1.0 at (0, 0)");
    expect(room.blockedCircles.size() == 10, "the altar and the nine rotunda columns should be blocked");
    expect(room.blockedBoxes.size() == 1, "the Relic Room should block the treasure chest");
    if (!room.blockedBoxes.empty()) {
        const sanctum::BlockedBox& chestBox = room.blockedBoxes[0];
        const sanctum::Vec3 chestPos = sanctum::relicChestPosition();
        expect(close(chestBox.center.x, chestPos.x) && close(chestBox.center.z, chestPos.z) &&
                   close(chestBox.halfX, sanctum::relicChestHalfX + 0.35F) &&
                   close(chestBox.halfZ, sanctum::relicChestHalfZ + 0.35F),
               "the treasure chest's blocked box should match its position and size plus clearance");
    }

    // No column or box may block the view spot in front of a picture, the spellbook, the chest or the spawn point.
    auto blocked = [&](float x, float z) {
        for (const sanctum::BlockedCircle& c : room.blockedCircles) {
            if (std::hypot(x - c.center.x, z - c.center.z) < c.radius) return true;
        }
        for (const sanctum::BlockedBox& b : room.blockedBoxes) {
            if (std::abs(x - b.center.x) < b.halfX && std::abs(z - b.center.z) < b.halfZ) return true;
        }
        return false;
    };
    for (const sanctum::LocationPicture& picture : sanctum::relicRoomPictures()) {
        const float x = picture.center.x + picture.normal.x * 2.0F;
        const float z = picture.center.z + picture.normal.z * 2.0F;
        expect(!blocked(x, z), "the spot 2 m in front of a picture should not be blocked");
        expect(x >= room.walkMinX - 0.001F && x <= room.walkMaxX + 0.001F, "the spot in front of a picture should be walkable");
    }
    expect(!blocked(-6.0F, 7.5F), "the spellbook's approach should not be blocked");
    expect(!blocked(0.0F, 13.0F), "the spawn point should not be blocked");
    expect(!blocked(7.0F, -1.0F), "the treasure chest's front approach should not be blocked");

    // Walking into the treasure chest's blocked box stops at its edge and sets the boundary flag.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        // Walk from (0, 13) east to x = 6.9, then north to z = -1.0, then east into the chest.
        stepMovement(nav, sanctum::Key::D, 46); // x = 6.9, z = 13.0
        stepMovement(nav, sanctum::Key::W, 93); // z = 13.0 - 13.95 = -0.95
        const sanctum::BlockedBox& chestBox = room.blockedBoxes[0];
        stepMovement(nav, sanctum::Key::D, 20); // push into chest's -X face
        expect(close(nav.playerPosition().x, chestBox.center.x - chestBox.halfX, 0.01F),
               "the player should not walk through the Relic Room treasure chest");
        expect(nav.hitBoundaryThisFrame(), "hitting the treasure chest should trigger the boundary flag");
    }

    // Treasure chest as the fifth Relic Room E target: range ~2.5 m, angle ~40 deg, ~70% view fill.
    {
        const sanctum::InteractionConfig cfg;
        const auto& chestCfg = cfg.objects[static_cast<std::size_t>(sanctum::InteractionId::RelicChest)];
        expect(close(chestCfg.range, 2.5F) && close(chestCfg.angleDegrees, 40.0F),
               "RelicChest interaction config should have 2.5 m range and 40 degree angle");
        expect(chestCfg.camera.targetCoverage >= 0.65F && chestCfg.camera.targetCoverage <= 0.78F,
               "RelicChest camera preset should target ~70% view fill");
        bool opened = false;
        const sanctum::Interactable chest = sanctum::makeRelicChestInteractable([&opened] { opened = true; });
        expect(close(chest.maxDist, 2.5F) && close(chest.maxAngleDeg, 40.0F),
               "treasure chest interactable should have 2.5 m / 40 degree limits");
        sanctum::InteractableRegistry registry;
        registry.add(chest);
        const sanctum::BlockedBox& chestBox = room.blockedBoxes[0];
        const sanctum::Vec3 inFront{chestBox.center.x - chestBox.halfX - 0.1F, 0.0F, chestBox.center.z};
        // Facing +X is yaw = -pi/2.
        expect(registry.interact(inFront, -1.5707963F) && opened,
               "E in front of the treasure chest should trigger it");
        expect(!registry.interact(inFront, 1.5707963F),
               "E while facing away from the treasure chest should not trigger it");
        expect(!registry.interact({inFront.x - 2.5F, 0.0F, inFront.z}, -1.5707963F),
               "E out of range of the treasure chest should not trigger it");
    }
}

// Spec, Object Interactions: an object can be triggered only within its own distance and
// viewing angle, and pressing E outside them does nothing. Also: the closest valid target wins.
void interactableRangeAngleAndClosestTargetWork() {
    // Range and angle: 2.5 m and 35 degrees by default.
    sanctum::Interactable item{"target", {0.0F, 1.5F, -2.0F}, 2.5F, 35.0F, {}};
    const sanctum::Vec3 origin{0.0F, 0.0F, 0.0F};
    expect(sanctum::canInteract(item, origin, 0.0F), "a target 2 m straight ahead should be usable");
    expect(!sanctum::canInteract(item, {0.0F, 0.0F, 0.6F}, 0.0F), "a target 2.6 m away should be out of range");
    const float degreesToRadians = 3.14159265F / 180.0F;
    expect(sanctum::canInteract(item, origin, 34.0F * degreesToRadians), "facing 34 degrees off should be within 35");
    expect(!sanctum::canInteract(item, origin, 36.0F * degreesToRadians), "facing 36 degrees off should be outside 35");
    expect(!sanctum::canInteract(item, origin, 3.14159265F), "a target behind the player should be ignored");
    expect(close(sanctum::facingAngleDegrees(origin, 0.0F, {2.0F, 0.0F, 0.0F}), 90.0F),
           "a target to the side should be 90 degrees off");

    // Closest valid target wins; a nearer target outside the angle does not.
    int fired = -1;
    sanctum::InteractableRegistry registry;
    registry.add({"far", {0.0F, 1.5F, -2.2F}, 2.5F, 35.0F, [&] { fired = 0; }});
    registry.add({"object", {0.3F, 1.0F, -1.2F}, 2.5F, 40.0F, [&] { fired = 1; }});
    registry.add({"behind", {0.0F, 1.0F, 0.5F}, 2.5F, 40.0F, [&] { fired = 2; }});
    expect(registry.findTarget(origin, 0.0F) == 1, "the closer object should win over the farther one");
    expect(registry.interact(origin, 0.0F) && fired == 1, "interact should run the closest target");
    sanctum::InteractableRegistry far;
    far.add({"far", {0.0F, 1.5F, -2.2F}, 2.5F, 35.0F, [&] { fired = 0; }});
    far.add({"object", {2.0F, 1.0F, -0.2F}, 2.5F, 40.0F, [&] { fired = 1; }}); // nearer but 84 deg off
    expect(far.findTarget(origin, 0.0F) == 0, "a target outside its angle should not win");
    expect(far.findTarget({0.0F, 0.0F, 9.0F}, 0.0F) == -1, "nothing in range should give -1");
}

// Checks the four location pictures in the Relic Room frames: sizes, placement on the walls,
// reachable in front, and the "cover" crop that fills each opening without stretching.
void locationPicturesReplaceThePortals() {
    const auto& pictures = sanctum::relicRoomPictures();
    expect(pictures.size() == 4, "the Relic Room should have four location pictures");
    for (std::size_t i = 0; i < pictures.size(); ++i) {
        const sanctum::LocationPicture& p = pictures[i];
        expect(std::abs(p.center.x) > 10.0F && std::abs(p.center.x) < 11.0F && close(std::abs(p.normal.x), 1.0F) &&
                   p.center.x * p.normal.x < 0.0F,
               "each picture should stand about 1.2 m in from a long wall, facing into the room");
        // The photo sits just behind its frame's front face: for the arches, pictureInset
        // behind the front of a pictureArchDepth-deep arch centred on the picture.
        if (p.roundTop) {
            expect(close(p.frontOffset, 0.5F * sanctum::pictureArchDepth - sanctum::pictureInset),
                   "an arch's photo should stand just behind the arch's front face");
        }
        expect(close(p.center.y, p.height * 0.5F) || !p.roundTop,
               "an arch opening should run from the floor to the top of its semicircle");
        expect(p.roundTop == p.frameModel.empty(), "code-built frames are round-topped arches");
    }
    // The frames stay where the portals were: two per long wall, at z = -7 and z = 5. Picture 1
    // fills the pillar gateway's opening as measured from the model (1.785 x 4.066 m, from the
    // floor to the lintel), 1.5 cm behind the jambs' front faces at x = -10.226.
    expect(close(pictures[0].center.x, -10.226F - sanctum::pictureInset) && close(pictures[0].center.z, -7.0275F) &&
               close(pictures[0].width, 1.785F) && close(pictures[0].height, 4.066F) &&
               close(pictures[0].center.y, pictures[0].height * 0.5F) && close(pictures[0].frontOffset, 0.0F) &&
               close(pictures[1].center.x, 10.8F) && close(pictures[1].center.z, -7.0F) &&
               close(pictures[2].center.x, -10.8F) && close(pictures[2].center.z, 5.0F) &&
               close(pictures[3].center.x, 10.8F) && close(pictures[3].center.z, 5.0F),
           "the four frames should keep the old portal positions; picture 1 fills the measured pillar opening");
    // The pictures come from one folder, its images sorted alphabetically (case-insensitive);
    // other files are ignored and a missing folder gives none.
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "sanctum_portal_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        for (const char* name : {"kamar tag.jpg", "Doomstadt.JPG", "notes.txt", "images (1).jpeg", "b.png"}) {
            std::ofstream(dir / name) << "x";
        }
        fs::create_directories(dir / "sub.jpg");
        const std::vector<fs::path> images = sanctum::listPortalImages(dir);
        std::vector<std::string> names;
        for (const fs::path& p : images) names.push_back(p.filename().string());
        expect((names == std::vector<std::string>{"b.png", "Doomstadt.JPG", "images (1).jpeg", "kamar tag.jpg"}),
               "listPortalImages should list the images alphabetically, ignoring case, other files and folders");
        fs::remove_all(dir, ec);
        expect(sanctum::listPortalImages(dir).empty(), "a missing portals folder should give no images");
    }

    // Cover fit: the photo fills the whole opening, never stretched; the overflow is cropped.
    const sanctum::PictureCrop wide = sanctum::coverPicture(1600.0F, 900.0F, 2.0F, 3.75F);
    expect(close(wide.height, 1.0F) && close(wide.width, (2.0F / 3.75F) / (16.0F / 9.0F)),
           "a 16:9 photo in a tall opening should fill the height and crop the sides");
    const sanctum::PictureCrop tall = sanctum::coverPicture(500.0F, 2000.0F, 2.0F, 3.75F);
    expect(close(tall.width, 1.0F) && close(tall.height, 0.25F / (2.0F / 3.75F)),
           "a very tall photo should fill the width and crop top and bottom");
    const sanctum::PictureCrop exact = sanctum::coverPicture(400.0F, 750.0F, 2.0F, 3.75F);
    expect(close(exact.width, 1.0F) && close(exact.height, 1.0F), "a photo with the opening's shape should show whole");
    const sanctum::PictureCrop bad = sanctum::coverPicture(0.0F, 100.0F, 2.0F, 3.0F);
    expect(close(bad.width, 1.0F) && close(bad.height, 1.0F), "an invalid image size should fall back to the whole image");
    // Aspect ratio is kept: the shown part of the image has the opening's aspect ratio.
    const float shownAspect = (wide.width * 1600.0F) / (wide.height * 900.0F);
    expect(close(shownAspect, 2.0F / 3.75F), "the shown part should have the opening's aspect ratio (no stretching)");
    expect(wide.width <= 1.0F && wide.height <= 1.0F && tall.width <= 1.0F && tall.height <= 1.0F,
           "cover never shows more than the image (no bars)");
}

// True if none of v's components is NaN or infinite.
bool finite(sanctum::Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Spec, View Buttons: in every scene and every view the player can still move, stays inside
// the walk limits, and the camera values stay valid.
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
    // Construct every scene (and the open test room), then update and query the camera in all
    // views and both styles.
    for (int scene = 0; scene < 3; ++scene) {
        sanctum::NavigationController nav;
        if (scene >= 1) nav.selectScene(sanctum::SceneId::RelicRoom);
        if (scene == 2) enterOpenTestRoom(nav);
        const sanctum::SceneLayout& layout = nav.sceneLayout();
        for (sanctum::ViewMode mode : {sanctum::ViewMode::Top, sanctum::ViewMode::Front,
                                       sanctum::ViewMode::Side, sanctum::ViewMode::Perspective,
                                       sanctum::ViewMode::Perspective}) {
            nav.activateView(mode); // the second Perspective toggles to first person
            stepMovement(nav, sanctum::Key::W, 40);
            stepMovement(nav, sanctum::Key::D, 40);
            nav.update(0.016F);
            const sanctum::CameraFrame camera = nav.camera(16.0F / 9.0F);
            const sanctum::Vec3 position = nav.playerPosition();
            expect(finite(camera.eye) && finite(camera.target) && finite(position),
                   "camera and player should stay finite in every scene and view");
            expect(position.x >= layout.walkMinX - 0.001F && position.x <= layout.walkMaxX + 0.001F &&
                       position.z >= layout.walkMinZ - 0.001F && position.z <= layout.walkMaxZ + 0.001F,
                   "the player should stay inside the walk limits in every scene and view");
            if (!camera.orthographic) {
                expect(camera.eye.x >= layout.minX && camera.eye.x <= layout.maxX &&
                           camera.eye.z >= layout.minZ && camera.eye.z <= layout.maxZ,
                       "the perspective eye should stay inside the room in every scene");
            }
        }
    }
}

// Checks that broken room layouts (all zero, min/max swapped) are reported instead of
// silently producing a broken camera.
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

// Spec, Object Interactions: no model may repeat within a scene or between the scenes. Checks
// the Library and Relic Room model tables (SceneModels.cpp), plus placement of some models.
// Note: it checks the tables only; extra copies drawn directly by the demo (the candle_light
// instances in NavigationDemoGL.cpp) are not part of the tables.
void modelTablesHaveNoRepeats() {
    std::set<std::string> relicPaths;
    for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
        expect(!slot.path.empty(), "the Relic Room table should hold real models only (no MISSING stand-ins)");
        expect(relicPaths.insert(slot.path).second, "a model path should appear only once in the Relic Room table");
    }
    std::set<std::string> libraryPaths;
    for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
        expect(!slot.path.empty(), "the Library table should hold real models only (no MISSING stand-ins)");
        expect(slot.path.empty() || relicPaths.count(slot.path) == 0,
               "no model should be used in both the Library and the Relic Room");
        expect(slot.path.empty() || libraryPaths.insert(slot.path).second,
               "a model path should appear only once in the Library table");
    }
    // The player character is drawn separately: it is in neither scene's model table.
    expect(relicPaths.count(sanctum::playerModelPath) == 0 && libraryPaths.count(sanctum::playerModelPath) == 0,
           "the player character model should not be a Library or Relic Room model");
    expect(close(sanctum::playerModelHeight, 1.85F), "the player character should be 1.85 m tall");
    // Exactly one picture frame is a downloaded model; it is the table's only copy of it.
    int modelFrames = 0;
    for (const sanctum::LocationPicture& picture : sanctum::relicRoomPictures()) {
        if (picture.frameModel.empty()) continue;
        ++modelFrames;
        expect(relicPaths.count(picture.frameModel) == 1, "a model picture frame should come from the table");
    }
    expect(modelFrames == 1, "picture 1 uses the pillar model; pictures 2-4 use code-built arches");

    // The models added with the stalker: each used once, in one scene only.
    auto count = [](const std::vector<sanctum::ModelSlot>& slots, const std::string& path) {
        int matches = 0;
        for (const sanctum::ModelSlot& slot : slots) matches += slot.path == path ? 1 : 0;
        return matches;
    };
    const auto& library = sanctum::libraryModels();
    const auto& relic = sanctum::relicRoomModels();
    const std::string dome = "models/wooden_dome_from_longfusi/scene_simplified.gltf";
    const std::string altar = "models/stone_column/scene_altar.gltf";
    const std::string candle = "models/candle_light/scene.gltf";
    const std::string window = "models/stylized_medieval_window/scene.gltf";
    const std::string chandelier = "models/antique_chandelier/scene.gltf";
    const std::string chest = "models/treasure_chest/scene.gltf";
    expect(count(library, "models/torch/scene.gltf") == 1 && count(relic, "models/torch/scene.gltf") == 0,
           "the torch should be used once, in the Library");
    expect(count(library, candle) == 1 && count(relic, candle) == 0,
           "the candle cluster should be used once, in the Library");
    expect(count(library, window) == 1 && count(relic, window) == 0,
           "the medieval window should be placed once, in the Library");
    expect(count(library, chandelier) == 1 && count(relic, chandelier) == 0,
           "the antique chandelier should be used once, in the Library");
    expect(count(relic, chest) == 1 && count(library, chest) == 0,
           "the treasure chest should be used once, in the Relic Room");
    expect(count(relic, dome) == 1 && count(library, dome) == 0 &&
               count(library, "models/wooden_dome_from_longfusi/scene.gltf") == 0 &&
               count(relic, "models/wooden_dome_from_longfusi/scene.gltf") == 0,
           "the carved ceiling (simplified dome) should be used once, in the Relic Room");
    expect(count(relic, altar) == 1 && count(library, altar) == 0 &&
               count(relic, "models/stone_column/scene.gltf") == 0 && count(library, "models/stone_column/scene.gltf") == 0,
           "the altar (cut stone column) should be used once, in the Relic Room");
    expect(count(library, sanctum::doomModelPath) == 0 && count(relic, sanctum::doomModelPath) == 0 &&
               sanctum::playerModelPath != std::string(sanctum::doomModelPath) &&
               chandelier != std::string(sanctum::doomModelPath) && chest != std::string(sanctum::doomModelPath),
           "Doom is drawn by the stalker (Library only), not from a model table");
    expect(count(library, sanctum::relicCaveWallModelPath) == 0 && count(relic, sanctum::relicCaveWallModelPath) == 0 &&
               std::string(sanctum::doomModelPath) != std::string(sanctum::relicCaveWallModelPath) &&
               chandelier != std::string(sanctum::relicCaveWallModelPath) &&
               chest != std::string(sanctum::relicCaveWallModelPath),
           "the cave wall scan is drawn for the Relic Room walls only, never in the Library");
    int placedLibrary = 0;
    for (const sanctum::ModelSlot& slot : library) {
        placedLibrary += slot.placed ? 1 : 0;
        if (slot.path == candle) {
            expect(slot.placed && close(slot.position.y, sanctum::libraryTableHeight, 0.001F),
                   "the table candle should stand on the reading table");
        }
        if (slot.path == window) {
            expect(slot.placed && close(slot.position.z, sanctum::libraryWindowZ) &&
                       slot.position.x < sanctum::libraryWindowWallX && slot.position.x > sanctum::libraryWindowWallX - 0.5F,
                   "the medieval window should be placed on the east wall");
        }
        if (slot.path == chandelier) {
            expect(slot.placed && slot.ceilingFeature && slot.mode == sanctum::SizeMode::Width &&
                       slot.size >= 1.0F && slot.size <= 1.3F &&
                       close(slot.position.x, 0.0F) && close(slot.position.z, sanctum::libraryDeskZ()),
                   "the antique chandelier should hang centred over the reading table and hide in Top view");
        }
    }
    expect(placedLibrary == 7, "the Library table should place 7 models (Doom makes 8)");
    int placedRelic = 0;
    for (const sanctum::ModelSlot& slot : relic) {
        placedRelic += slot.placed ? 1 : 0;
        if (slot.path == altar) {
            expect(close(slot.position.x, 0.0F) && close(slot.position.z, 0.0F) && close(slot.position.y, 0.0F) &&
                       slot.size >= 1.0F && slot.size <= 1.15F,
                   "the altar should stand on the floor at the room centre, about 1.0-1.1 m tall");
        }
        if (slot.path == chest) {
            expect(slot.placed && close(slot.position.y, 0.0F) &&
                       sanctum::relicChestWidth >= 0.9F && sanctum::relicChestWidth <= 1.0F,
                   "the treasure chest should stand on the floor and be 0.9-1.0 m wide");
        }
        if (slot.path == dome) {
            const sanctum::SceneLayout& room = sanctum::NavigationController::layoutFor(sanctum::SceneId::RelicRoom);
            const float metresPerUnit = slot.size / 19.151F;  // Width mode: the widest side, 19.151 model units
            const float top = slot.position.y + metresPerUnit * slot.scaleY * (1.998F + 0.2775F);
            expect(slot.ceilingFeature && top < room.height && top > room.height - 0.2F,
                   "the carved ceiling should sit just under the 9 m ceiling");
            expect(std::hypot(slot.position.x, slot.position.z) < 0.2F, "the carved ceiling should be centred over the altar");
            expect(sanctum::relicCeilingRockLip > 7.0F && sanctum::relicCeilingHalfSize < room.maxX,
                   "the rock lip around the carved ceiling should stay well above the rotunda (6 m), inside the walls");
        }
    }
    expect(placedRelic == 7, "the Relic Room should place 7 models (cave wall scan makes 8)");
    expect(sanctum::libraryTorchFlame().y > sanctum::libraryTorchBase().y + 0.5F &&
               std::abs(sanctum::libraryTorchFlame().y - 2.1F) < 0.2F,
           "the torch flame should be about 2 m up");
}

// Victor von Doom: spawn points and the teleporting stalker.
void doomStalkerWorks() {
    const sanctum::SceneLayout& library = sanctum::NavigationController::layoutFor(sanctum::SceneId::Library);
    const auto& spawns = sanctum::libraryDoomSpawns();
    expect(spawns.size() >= 6 && spawns.size() <= 8, "Doom should have 6-8 spawn points");
    for (const sanctum::DoomSpawn& spawn : spawns) {
        expect(sanctum::horizontalDistance(library.spawnPosition, spawn.position) >= 6.0F,
               "every Doom spawn point should be at least 6 m from the player's spawn");
        expect(spawn.position.y >= 0.0F && spawn.position.y < 0.2F, "every Doom spawn point should be on the floor");
        expect(spawn.position.x > library.minX + 0.8F && spawn.position.x < library.maxX - 0.8F &&
                   spawn.position.z > library.minZ + 0.8F && spawn.position.z < library.maxZ - 0.8F,
               "every Doom spawn point should be inside the hall");
        // Not inside (or touching) a pier, a column or the table: his body is about 0.5 m round.
        for (const sanctum::BlockedCircle& circle : library.blockedCircles) {
            expect(std::hypot(spawn.position.x - circle.center.x, spawn.position.z - circle.center.z) > circle.radius - 0.35F + 0.5F,
                   "a Doom spawn point should be clear of the apse columns");
        }
        for (const sanctum::BlockedBox& box : library.blockedBoxes) {
            const float gapX = std::max(std::abs(spawn.position.x - box.center.x) - (box.halfX - 0.35F), 0.0F);
            const float gapZ = std::max(std::abs(spawn.position.z - box.center.z) - (box.halfZ - 0.35F), 0.0F);
            expect(std::hypot(gapX, gapZ) > 0.5F, "a Doom spawn point should be clear of the piers and the table");
        }
    }

    sanctum::DoomStalkerConfig config;
    config.seed = 1234;
    sanctum::DoomStalker doom(config);
    int wants = 0;
    int moves = 0;
    int appears = 0;
    int seen = 0;
    doom.onWantsTeleport = [&] { ++wants; };
    doom.onTeleport = [&](int from, int to) {
        ++moves;
        expect(from != to, "he should never land on the point he left");
    };
    doom.onAppear = [&](int) { ++appears; };
    doom.onSeen = [&](int) { ++seen; };

    // The player in the middle of the hall looking north (-Z). The first update places him.
    const sanctum::Vec3 player{0.0F, 0.0F, -5.0F};
    const sanctum::DoomView lookNorth{{0.0F, 1.7F, -5.0F}, {0.0F, 0.0F, -1.0F}};
    const sanctum::DoomView lookUp{{0.0F, 1.7F, -5.0F}, {0.0F, 1.0F, 0.0F}};
    expect(!doom.present(), "he is nowhere before the first update");
    doom.update(1.0F / 60.0F, player, lookUp);
    expect(doom.present() && doom.spawnIndex() >= 0, "he should be present from the first update");
    expect(appears == 1 && moves == 0, "first update should fire onAppear once without firing onTeleport");
    expect(close(doom.secondsToTeleport(), 16.0F), "he should stay for 16 s by default");

    // Quotes longer than 16 s extend the stay until quote end + 0.5 s; shorter quotes do not.
    doom.extendStayForAudio(12.0F);
    expect(close(doom.secondsToTeleport(), 16.0F), "a shorter quote should not shorten the 16 s stay");
    doom.extendStayForAudio(18.0F);
    expect(close(doom.secondsToTeleport(), 18.5F), "a longer quote should extend stay to duration + 0.5 s");

    // Left alone, he asks to move after the stay expires and moves only when answered.
    int frames = 0;
    while (wants == 0 && frames < 20 * 60) {
        doom.update(1.0F / 60.0F, player, lookUp);
        ++frames;
    }
    expect(wants == 1 && frames >= 18 * 60 && frames <= 19 * 60, "he should ask to teleport after the extended stay");
    const int first = doom.spawnIndex();
    for (int i = 0; i < 30; ++i) doom.update(1.0F / 60.0F, player, lookUp);
    expect(wants == 1 && moves == 0 && doom.spawnIndex() == first && doom.present(),
           "he should stay put, and ask only once, until the strike moves him");
    expect(doom.commitTeleport(player, lookUp) && moves == 1 && appears == 2 && doom.spawnIndex() != first,
           "the strike should move him to another point");
    expect(!doom.commitTeleport(player, lookUp) && moves == 1, "a strike he did not ask for should not move him");
    expect(seen == 0, "landing out of view should not fire the scare");

    // Many teleports: always present, never the same point twice, never within 2 m, mostly
    // 5-14 m, in view or not. (Looking west, so some landings are in view.)
    const sanctum::DoomView lookWest{{0.0F, 1.7F, -5.0F}, {-1.0F, 0.0F, 0.0F}};
    int preferred = 0;
    std::array<int, sanctum::libraryDoomSpawnCount> visits{};
    int last = doom.spawnIndex();
    for (int i = 0; i < 200; ++i) {
        doom.requestTeleport();
        doom.commitTeleport(player, lookWest);
        const float distance = sanctum::horizontalDistance(player, doom.position());
        expect(doom.present() && doom.spawnIndex() != last, "every teleport should go somewhere new");
        expect(distance >= config.teleportDistance, "he should never land within teleportDistance of the player");
        if (distance >= 5.0F && distance <= 14.0F) ++preferred;
        ++visits[static_cast<std::size_t>(doom.spawnIndex())];
        const float facing = std::atan2(-(player.x - doom.position().x), -(player.z - doom.position().z));
        expect(std::abs(std::remainder(doom.yawRadians() - facing, 6.2831853F)) < 0.01F, "he should land facing the player");
        last = doom.spawnIndex();
    }
    // Only 2 of the 8 points are 5-14 m from here: favoured, but not the only ones used.
    expect(preferred >= 70, "points 5-14 m away should be preferred");
    expect(std::count(visits.begin(), visits.end(), 0) == 0, "he should not just swap between the two nearest points");
    expect(seen > 0 && seen < 200, "the scare should fire for the landings in view, and only those");

    // He keeps turning to face a player who walks round him.
    const sanctum::Vec3 moved{player.x + 3.0F, 0.0F, player.z - 6.0F};
    if (sanctum::horizontalDistance(moved, doom.position()) >= config.teleportDistance) {
        for (int i = 0; i < 120; ++i) doom.update(1.0F / 60.0F, moved, lookUp);
        const float facing = std::atan2(-(moved.x - doom.position().x), -(moved.z - doom.position().z));
        expect(std::abs(std::remainder(doom.yawRadians() - facing, 6.2831853F)) < 0.05F, "he should turn to face the player");
    }
    doom.commitTeleport(player, lookUp);

    // Staring straight at him does NOT make him teleport early (so his voice line isn't cut off).
    doom.requestTeleport();
    doom.commitTeleport(player, lookUp);
    const sanctum::Vec3 eye{0.0F, 1.7F, -5.0F};
    const sanctum::Vec3 chest{doom.position().x, doom.position().y + 1.4F, doom.position().z};
    const float length = std::sqrt((chest.x - eye.x) * (chest.x - eye.x) + (chest.y - eye.y) * (chest.y - eye.y) +
                                (chest.z - eye.z) * (chest.z - eye.z));
    const sanctum::DoomView stare{eye, {(chest.x - eye.x) / length, (chest.y - eye.y) / length, (chest.z - eye.z) / length}};
    wants = 0;
    for (int i = 0; i < 150; ++i) doom.update(1.0F / 60.0F, player, stare);
    expect(wants == 0, "staring at Doom should not trigger an early teleport");

    // Coming within 2 m makes him ask at once, and he lands at least 2 m away.
    const sanctum::Vec3 near{doom.position().x + 1.5F, 0.0F, doom.position().z};
    wants = 0;
    doom.update(1.0F / 60.0F, near, lookUp);
    expect(wants == 1, "coming within 2 m should make him teleport");
    doom.commitTeleport(near, lookUp);
    expect(sanctum::horizontalDistance(near, doom.position()) >= config.teleportDistance,
           "he should never land within 2 m of the player");
    expect(config.interactDistance > config.teleportDistance, "E must reach him from outside the 2 m circle");

    // F8 off and on.
    const int before = doom.spawnIndex();
    doom.setEnabled(false);
    expect(!doom.present() && !doom.requestTeleport(), "F8 off: he is gone and does not teleport");
    doom.setEnabled(true);
    doom.update(1.0F / 60.0F, player, lookUp);
    expect(doom.present() && doom.spawnIndex() != before, "F8 on: he is back, at another point");

    // His moving obstacle pushes the player out, only in the Library.
    // The Library spawn faces -X: put him 1.2 m ahead and walk into him for 0.5 s (1.5 m).
    sanctum::NavigationController navigation;
    const sanctum::Vec3 start = navigation.playerPosition();
    const sanctum::Vec3 doomAt{start.x - 1.2F, 0.0F, start.z};
    navigation.setMovingObstacle(sanctum::BlockedCircle{doomAt, 0.87F}, sanctum::SceneId::Library);
    stepMovement(navigation, sanctum::Key::W, 10);
    expect(navigation.playerPosition().x < start.x - 0.2F &&
               sanctum::horizontalDistance(navigation.playerPosition(), doomAt) >= 0.869F,
           "the player should walk up to Doom but be kept out of his blocked circle");
    navigation.setMovingObstacle(std::nullopt, sanctum::SceneId::Library);
    expect(!navigation.movingObstacle().has_value(), "the obstacle should go when he is switched off");

    // His E target only works while it is enabled.
    sanctum::InteractableRegistry registry;
    int used = 0;
    registry.add({"Victor von Doom", {0.0F, 0.0F, -2.0F}, 2.5F, 40.0F, [&] { ++used; }, false});
    expect(!registry.interact({0.0F, 0.0F, 0.0F}, 0.0F), "a disabled target should not be usable");
    registry.place(0, {0.0F, 0.0F, -1.5F}, true);
    expect(registry.interact({0.0F, 0.0F, 0.0F}, 0.0F) && used == 1, "an enabled target in range and in view should be usable");
}

// The green lightning storm: strike timing, the shape of the flashes, the events and the bolt.
void stormWorks() {
    const float step = 0.005F;
    sanctum::StormConfig config;
    config.seed = 99;
    config.thirdFlashChance = 0.0F;
    sanctum::StormSystem storm(config);
    int flashes = 0;
    std::vector<float> thunder;
    storm.onFirstFlash = [&] {
        ++flashes;
        expect(storm.flash() == 1.0F, "the first-flash event should fire while the flash is lit");
    };
    storm.onThunder = [&](float delay) { thunder.push_back(delay); };
    const sanctum::Vec3 eye{0.0F, 1.7F, -5.0F};
    const sanctum::Vec3 east{0.9F, 0.436F, 0.0F};

    expect(storm.flash() == 0.0F && storm.secondsToNextStrike() >= 6.0F && storm.secondsToNextStrike() <= 15.0F,
           "the storm starts dark, its first strike 6-15 s away");
    storm.setViewer(eye, east);
    float waited = 0.0F;
    while (!storm.striking() && waited < 16.0F) {
        storm.update(step);
        waited += step;
    }
    expect(storm.striking() && waited >= 5.99F && waited <= 15.01F, "a random strike should come after 6-15 s");

    // On 60 ms, off 80 ms, on 120 ms, then a fade, dark again by 0.4 s.
    storm.config().enabled = false;
    storm.strike(eye, east);
    const auto at = [&](float seconds) {
        while (storm.striking() && storm.strikeSeconds() + step * 0.5F < seconds) storm.update(step);
        return storm.flash();
    };
    expect(at(0.0F) == 1.0F && at(0.045F) == 1.0F, "the first flash should be lit");
    expect(at(0.10F) == 0.0F, "then dark");
    expect(at(0.20F) == 1.0F, "then lit again");
    const float fading = at(0.32F);
    expect(fading > 0.0F && fading < 1.0F, "then fading");
    for (int i = 0; i < 40; ++i) storm.update(step);
    expect(!storm.striking() && storm.flash() == 0.0F, "the room should be dark again after the strike");
    expect(storm.flashCount() == 2, "two flashes without the third flicker");

    // A long frame must not skip the first flash.
    flashes = 0;
    storm.strike(eye, east);
    storm.update(0.1F);
    expect(flashes == 1 && storm.flash() == 1.0F, "a slow frame should still show the first flash when the event fires");

    // Thunder 0.5-2.5 s after each strike.
    storm.stop();
    thunder.clear();
    storm.strike(eye, east);
    float elapsed = 0.0F;
    while (thunder.empty() && elapsed < 3.0F) {
        storm.update(step);
        elapsed += step;
    }
    expect(thunder.size() == 1 && thunder[0] >= 0.5F && thunder[0] <= 2.5F && std::abs(elapsed - thunder[0]) < 0.02F,
           "playThunder should be called 0.5-2.5 s after the flash, with that delay");

    // The bolt: behind a window in view, from the sky to the ground, a new shape each time.
    const sanctum::StormWindow& window = sanctum::libraryStormWindows()[static_cast<std::size_t>(storm.windowIndex())];
    expect(window.wall == sanctum::StormWall::East, "looking east, the bolt should be behind an east window");
    expect(storm.bolt().size() >= 64 + 2 * 8 && storm.bolt().size() <= 64 + 3 * 8,
           "6 levels of midpoint displacement plus 2-3 branches");
    float top = 0.0F;
    float bottom = 100.0F;
    for (const sanctum::BoltSegment& segment : storm.bolt()) {
        expect(segment.from.x > window.center.x + 0.5F && segment.to.x > window.center.x + 0.5F, "the whole bolt should be outside the wall");
        top = std::max(top, segment.from.y);
        bottom = std::min(bottom, segment.to.y);
    }
    expect(top > 12.0F && bottom < 0.1F, "the bolt should reach from the sky to the ground");
    const sanctum::Vec3 kink = storm.bolt().front().to;
    storm.strike(eye, east);
    expect(storm.bolt().front().to.x != kink.x || storm.bolt().front().to.z != kink.z, "each strike has a new bolt");

    // A strike carries Doom's teleport.
    sanctum::DoomStalker doom;
    const sanctum::DoomView view{eye, east};
    doom.update(step, eye, view);
    const int from = doom.spawnIndex();
    doom.onWantsTeleport = [&] { storm.strike(eye, east); };
    storm.onFirstFlash = [&] { doom.commitTeleport(eye, view); };
    storm.stop();
    doom.requestTeleport();
    expect(storm.striking() && doom.spawnIndex() == from, "a teleport should start a strike before he moves");
    for (int i = 0; i < 10; ++i) storm.update(step);
    expect(doom.spawnIndex() != from && storm.strikeSeconds() < 0.06F + step,
           "he should move during the first flash");
}

// Checks the Library hall model's placement, its walk limits, the piers / columns / table as
// obstacles, the book set resting on the table, and E reaching the book set.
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
        const sanctum::Vec3 bookSetCenter = sanctum::libraryBookSetCenter();
        constexpr float halfOutlineX = 0.925F * 0.5F; // turned outline, measured from the vertices
        constexpr float halfOutlineZ = 0.722F * 0.5F;
        expect(bookSetCenter.x - halfOutlineX >= box.center.x - sanctum::libraryTableHalfX &&
                   bookSetCenter.x + halfOutlineX <= box.center.x + sanctum::libraryTableHalfX &&
                   bookSetCenter.z - halfOutlineZ >= box.center.z - sanctum::libraryTableHalfZ &&
                   bookSetCenter.z + halfOutlineZ <= box.center.z + sanctum::libraryTableHalfZ,
               "the book set should sit fully on the tabletop without overhanging");

        // The book set is an interactable: 2.5 m, 40 degrees, and it runs its callback.
        bool used = false;
        const sanctum::Interactable book = sanctum::makeMagicBookSetInteractable([&used] { used = true; });
        expect(close(book.maxDist, 2.5F) && close(book.maxAngleDeg, 40.0F) &&
                   close(book.position.x, bookSetCenter.x) && close(book.position.z, bookSetCenter.z),
               "the book set interactable should be at the set with 2.5 m / 40 degree limits");
        sanctum::InteractableRegistry registry;
        registry.add(book);
        // Standing north of the table (outside its box), facing south (+Z: yaw pi) at the books.
        const sanctum::Vec3 player{bookSetCenter.x, 0.0F, box.center.z - box.halfZ - 0.2F};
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

// Checks turning with the arrow keys in all views, pitch only in perspective, no turning during
// an interaction, and the third-person camera behind the player (Spec, Camera).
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

// Checks right-drag mouse look: no turning without the button, turning in every view, and no
// turning while an interaction camera is active.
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

// Spec, View Buttons: the Perspective button toggles third person / first person, and the
// player can always return to normal navigation (N key).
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

// Spec, View Buttons: Top / Front / Side use an orthographic camera that frames the whole room,
// and the four on-screen buttons can be clicked (using a fake canvas, RecordingCanvas).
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

// The Relic Room's cave ceiling: one vertex per 0.25 m over the whole room, meeting every wall
// above the clerestory windows, never near head height, clear of the rotunda, overlapping the
// carved panel's cut edge, and its stalactites hang far above the player.
void caveCeilingIsSafe() {
    const sanctum::CaveCeilingSpec spec = sanctum::relicCaveCeiling();
    const sanctum::SceneLayout& room = sanctum::NavigationController::layoutFor(sanctum::SceneId::RelicRoom);
    const sanctum::CaveMesh cave = sanctum::buildCaveCeiling(spec, sanctum::relicStalactites());
    expect(cave.ceilingVertexCount == 97U * 121U, "the cave grid should have one vertex per 0.25 m over 24 x 30 m");
    expect(!cave.indices.empty() && cave.indices.size() % 3 == 0, "the cave should be a triangle list");
    float wallMin = 99.0F;
    float wallMax = -99.0F;
    bool inside = true;
    bool down = true;
    for (std::size_t i = 0; i < cave.ceilingVertexCount; ++i) {
        const sanctum::Vec3 position = cave.vertices[i].position;
        inside = inside && position.x >= room.minX - 1e-4F && position.x <= room.maxX + 1e-4F && position.z >= room.minZ - 1e-4F &&
                 position.z <= room.maxZ + 1e-4F && position.y <= room.height + 0.06F;
        down = down && cave.vertices[i].normal.y < 0.0F;
        const bool atWall = std::abs(position.x - room.minX) < 1e-3F || std::abs(position.x - room.maxX) < 1e-3F ||
                            std::abs(position.z - room.minZ) < 1e-3F || std::abs(position.z - room.maxZ) < 1e-3F;
        if (atWall) {
            wallMin = std::min(wallMin, position.y);
            wallMax = std::max(wallMax, position.y);
        }
        // Over the rotunda (r <= 5.75, top at 6.0 m) the rock stays at least 1 m above it.
        if (std::hypot(position.x, position.z) <= 5.8F) expect(position.y >= 7.0F, "the cave rock should stay well above the rotunda");
    }
    expect(inside, "the cave grid should stay inside the walls and under the 9 m wall tops");
    expect(down, "the cave's normals should point down into the room");
    expect(std::abs(wallMin - (spec.top - spec.wallDip)) < 1e-3F && std::abs(wallMax - wallMin) < 1e-3F,
           "the rock should meet every wall at one height (no displacement at the walls)");
    expect(wallMin > 8.2F, "the rock should meet the walls above the clerestory windows (tops at 8.2 m)");
    expect(cave.lowestCeiling > 6.5F, "the cave ceiling should never come near head height");
    // Around the carved panel: hidden above it, a lip just inside its cut edge (lower than most
    // of that edge), then the funnel up to the vault.
    const sanctum::Vec3 ceilingCenter = sanctum::relicCeilingCenter();
    expect(sanctum::caveCeilingHeight(spec, ceilingCenter.x, ceilingCenter.z) > room.height, "the rock should stay above the panel's middle");
    const float lip = sanctum::caveCeilingHeight(spec, ceilingCenter.x + spec.panelHalf - spec.lipInset + 0.05F, ceilingCenter.z);
    expect(lip < 8.0F && lip > 7.4F, "the rock should come down over the panel's cut edge");
    // Stalactites: 0.3-1.2 m long, tips at least 2.6 m up, none over the walk area's middle.
    expect(cave.lowestTip >= 2.6F, "every stalactite tip should be at least 2.6 m above the floor");
    for (const sanctum::Stalactite& stalactite : sanctum::relicStalactites()) {
        expect(stalactite.length >= 0.3F && stalactite.length <= 1.2F, "stalactites should be 0.3-1.2 m long");
        expect(std::abs(stalactite.x) >= 9.3F || std::abs(stalactite.z) >= 13.0F, "stalactites should hang along the walls, off the routes");
        expect(stalactite.x - stalactite.radius > room.minX && stalactite.x + stalactite.radius < room.maxX && stalactite.z - stalactite.radius > room.minZ &&
                   stalactite.z + stalactite.radius < room.maxZ,
               "stalactites should not poke through the walls");
    }
}

// Runs every test once and reports the result (exit code 0 = all passed). ctest runs this.
int main() {
    // Keep tests small and independent; report every failure in one run.
    movementIsTimeBasedAndAvailableInFixedViews();
    sceneChangesAndSpawnRestoreWork();
    sceneMemoryCutawayShakeAndOverrideKeysWork();
    relicRoomLimitsPedestalAndBoundaryFlagWork();
    relicRoomLayoutMatchesSpec();
    caveCeilingIsSafe();
    interactableRangeAngleAndClosestTargetWork();
    locationPicturesReplaceThePortals();
    modelTablesHaveNoRepeats();
    doomStalkerWorks();
    stormWorks();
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
    std::cout << "All navigation tests passed.\n";
    return EXIT_SUCCESS;
}
