#include "sanctum/NavigationController.hpp"
#include "sanctum/ViewOverlay.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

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

void movementIsTimeBasedAndAvailableInFixedViews() {
    // Simulate the same one-second key hold using two different frame rates.
    sanctum::NavigationController slowFrames;
    sanctum::NavigationController fastFrames;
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
    // Hold D long enough to reach the Library's right edge.
    sanctum::NavigationController navigation;
    stepMovement(navigation, sanctum::Key::D, 80);
    expect(close(navigation.playerPosition().x, 9.0F), "player should stop at the library edge");

    // Switching to Relic Room spawns at (0, 0, 8) facing -Z (yaw 0).
    navigation.selectScene(sanctum::SceneId::RelicRoom);
    expect(close(navigation.playerPosition().x, 0.0F) &&
               close(navigation.playerPosition().y, 0.0F) &&
               close(navigation.playerPosition().z, 8.0F),
           "entering Relic Room should spawn at (0, 0, 8)");
    expect(close(navigation.playerYawRadians(), 0.0F),
           "Relic Room spawn yaw should face -Z");

    // Switching back restores Library position and yaw; selecting the active scene is a no-op.
    navigation.selectScene(sanctum::SceneId::Library);
    expect(navigation.scene() == sanctum::SceneId::Library &&
               close(navigation.playerPosition().x, 9.0F),
           "direct scene selection should restore Library position");
    navigation.toggleScene();
    expect(navigation.scene() == sanctum::SceneId::RelicRoom &&
               close(navigation.playerPosition().z, 8.0F),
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
        expect(close(nav.playerPosition().z, 8.0F) && close(nav.playerYawRadians(), 0.0F),
               "first entry to Relic Room should use spawn (0, 0, 8) yaw 0");
        stepMovement(nav, sanctum::Key::W, 10); // z = 6.5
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

    // Move clear of the center pedestal (x = 2.1), then test all four walkable wall limits.
    stepMovement(navigation, sanctum::Key::D, 14); // x = 2.1, z = 8.0
    stepMovement(navigation, sanctum::Key::S, 20);
    expect(close(navigation.playerPosition().z, 9.2F), "Relic Room +Z limit should be 9.2");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on +Z wall contact");
    navigation.update(0.05F);
    expect(!navigation.hitBoundaryThisFrame(),
           "boundary flag should clear on the next frame when not touching");

    stepMovement(navigation, sanctum::Key::W, 120);
    expect(close(navigation.playerPosition().z, -7.0F), "Relic Room -Z limit should be -7.0");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on -Z wall contact");

    stepMovement(navigation, sanctum::Key::D, 40);
    expect(close(navigation.playerPosition().x, 5.3F), "Relic Room +X limit should be 5.3");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on +X wall contact");

    stepMovement(navigation, sanctum::Key::A, 90);
    expect(close(navigation.playerPosition().x, -5.3F), "Relic Room -X limit should be -5.3");
    expect(navigation.hitBoundaryThisFrame(), "boundary flag should be true on -X wall contact");

    // Test central pedestal (radius 1.0 at (0, 0)) push-out from all 4 cardinal directions.
    // 1) From +Z (south): walk north from spawn (0, 0, 8) into the pedestal.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 40); // z = 8.0 - 6.0 = 2.0
        stepMovement(nav, sanctum::Key::W, 10); // pushes to (0, 0, 1.0)
        expect(close(nav.playerPosition().x, 0.0F) && close(nav.playerPosition().z, 1.0F),
               "pedestal should push player out to +Z edge (0, 0, 1.0)");
        expect(nav.hitBoundaryThisFrame(), "boundary flag should be true on pedestal contact");
        nav.update(0.05F);
        expect(!nav.hitBoundaryThisFrame(),
               "boundary flag should be false on next frame after releasing key");
    }

    // 2) From -Z (north): sidestep around pedestal, reach (0, 0, -2.0), walk +Z (S).
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::D, 20); // x = 3.0, z = 8.0
        stepMovement(nav, sanctum::Key::W, 66); // z = 8.0 - 9.9 = -1.9
        nav.onKey(sanctum::Key::W, true);
        nav.update(0.1F / 3.0F); // z = -2.0
        nav.onKey(sanctum::Key::W, false);
        stepMovement(nav, sanctum::Key::A, 20); // x = 0.0, z = -2.0
        stepMovement(nav, sanctum::Key::S, 10); // into pedestal from north
        expect(close(nav.playerPosition().x, 0.0F) && close(nav.playerPosition().z, -1.0F),
               "pedestal should push player out to -Z edge (0, 0, -1.0)");
    }

    // 3) From +X (east) and 4) From -X (west): reach (2.0, 0, 0) and (-2.0, 0, 0).
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::D, 20); // x = 3.0, z = 8.0
        stepMovement(nav, sanctum::Key::W, 53); // z = 0.05
        nav.onKey(sanctum::Key::W, true);
        nav.update(0.05F / 3.0F); // z = 0.0
        nav.onKey(sanctum::Key::W, false);
        stepMovement(nav, sanctum::Key::A, 20); // into pedestal from +X -> stops at x = 1.0
        expect(close(nav.playerPosition().x, 1.0F) && close(nav.playerPosition().z, 0.0F),
               "pedestal should push player out to +X edge (1.0, 0, 0)");

        // Walk around to (-2.0, 0, 0) and approach from -X
        stepMovement(nav, sanctum::Key::D, 10); // x = 2.5
        stepMovement(nav, sanctum::Key::W, 20); // z = -3.0
        stepMovement(nav, sanctum::Key::A, 30); // x = -2.0
        stepMovement(nav, sanctum::Key::S, 20); // z = 0.0
        stepMovement(nav, sanctum::Key::D, 10); // into pedestal from -X -> stops at x = -1.0
        expect(close(nav.playerPosition().x, -1.0F) && close(nav.playerPosition().z, 0.0F),
               "pedestal should push player out to -X edge (-1.0, 0, 0)");
    }

    // A 1-second dt spike right in front of the pedestal must not tunnel through it.
    {
        sanctum::NavigationController nav;
        nav.selectScene(sanctum::SceneId::RelicRoom);
        stepMovement(nav, sanctum::Key::W, 45); // z = 8.0 - 6.75 = 1.25
        nav.onKey(sanctum::Key::W, true);
        nav.update(1.0F); // clamped to 0.05s => max 0.15m step (1.25 -> 1.10)
        nav.update(1.0F); // 1.10 -> 0.95 => pushed back to 1.0, never tunnels to z < 0
        nav.onKey(sanctum::Key::W, false);
        expect(nav.playerPosition().z >= 1.0F - 0.001F,
               "1-second dt spike should not tunnel through the central pedestal");
    }
}

void fixedViewTurningAndThirdPersonCameraWork() {
    // 1. ArrowLeft/ArrowRight turn in ALL views; Up/Down pitch only in Perspective;
    //    nothing turns while cameraOverride is active; WASD stays player-facing-relative.
    for (sanctum::ViewMode mode : {sanctum::ViewMode::Perspective, sanctum::ViewMode::Top,
                                   sanctum::ViewMode::Front, sanctum::ViewMode::Side}) {
        sanctum::NavigationController nav;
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

    // 2. At Relic Room spawn (0, 0, 8), third-person eye is clamped inside the room extents.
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
               "Relic Room spawn (0,0,8) third-person eye should stay inside the room");
    }

    // 3. Yaw 0, 90, 180, 270 degrees keep the camera on the player's right shoulder,
    //    and exponential smoothing converges smoothly without swooping on scene/view switch.
    {
        constexpr float halfPi = 1.5707963267948966F;
        sanctum::NavigationConfig exactQuarterTurn{3.0F, halfPi, 1.4F};
        sanctum::NavigationController nav(exactQuarterTurn);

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

        // Switching to Relic Room snaps immediately to the new room's eye (no swoop).
        nav.selectScene(sanctum::SceneId::RelicRoom);
        const auto switchedCam = nav.camera(16.0F / 9.0F);
        expect(close(switchedCam.eye.x, 0.45F) && close(switchedCam.eye.z, 9.75F),
               "switching scenes should snap third-person eye immediately without swooping");
    }
}

void mouseLookWorksAcrossViewsAndRespectsOverride() {
    sanctum::NavigationController nav;

    // 1. No movement when the right mouse button isn't held.
    nav.onMouseMove(100.0F, -50.0F);
    expect(close(nav.playerYawRadians(), 0.0F) &&
               close(nav.camera(16.0F / 9.0F).target.y, 1.35F),
           "mouse move without right-button capture should do nothing");

    // 2. First delta after capture is ignored; +100 px turns right by 0.25 rad.
    nav.onMouseLook(true);
    nav.onMouseMove(500.0F, -500.0F); // ignored first delta on capture start
    expect(close(nav.playerYawRadians(), 0.0F) &&
               close(nav.camera(16.0F / 9.0F).target.y, 1.35F),
           "first mouse delta after capture starts should be ignored");

    nav.onMouseMove(100.0F, 0.0F);
    expect(close(nav.playerYawRadians(), -0.25F),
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
    expect(top.orthographicHalfHeight * 2.0F >= 22.0F,
           "top view should frame the full library depth");

    navigation.selectScene(sanctum::SceneId::RelicRoom);
    const auto relicTop = navigation.camera(16.0F / 9.0F);
    expect(relicTop.orthographicHalfWidth * 2.0F >= 16.0F &&
               relicTop.orthographicHalfHeight * 2.0F >= 20.0F,
           "top view should frame the full 16x20 Relic Room extents");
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
