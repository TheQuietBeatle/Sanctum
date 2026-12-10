// NavigationController.hpp
// The core of the "engine" that the rest of the project builds on: the shared Vec3 type, the
// scene ids, the view modes, the abstract keys, each scene's layout (walls, walk limits,
// obstacles, spawn), and the NavigationController class that moves the player and produces
// every camera. It has no OpenGL or GLFW code, so the headless tests can drive it directly.
// Almost every other file includes it. Implemented in NavigationController.cpp.
//
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sanctum {

// Small world-space vector used here to avoid a dependency on a separate math library.
struct Vec3 {
    float x{};
    float y{};
    float z{};
};

// The active room controls which scene is shown and where the player can move.
enum class SceneId {
    Library,
    RelicRoom
};

// Perspective is one view mode; first-/third-person framing is a separate toggle.
enum class ViewMode {
    Top,
    Front,
    Side,
    Perspective
};

enum class PerspectiveStyle {
    FirstPerson,
    ThirdPerson
};

// These abstract keys keep this code independent of GLFW/Win32 key codes.
// The application translates real keyboard events into these values.
enum class Key {
    W,
    A,
    S,
    D,
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    ArrowDown,
    Top,
    Front,
    Side,
    Perspective,
    ToggleScene,
    ReturnToNavigation,
    Count
};

// A round obstacle the player is pushed out of (pedestal, rotunda columns, ...).
struct BlockedCircle {
    Vec3 center{}; // World-space centre; only x and z are used.
    float radius{};
};

// A rectangular obstacle (piers, desks, ...), axis-aligned in x/z. The half sizes already
// include the player's clearance, like BlockedCircle::radius; the player is pushed out
// through the nearest side.
struct BlockedBox {
    Vec3 center{}; // World-space centre; only x and z are used.
    float halfX{};
    float halfZ{};
};

// Everything NavigationController needs to know about one scene: its size, where the player may
// walk, its obstacles, and where the player starts. Built in NavigationController.cpp.
struct SceneLayout {
    Vec3 center; // World-space point the fixed cameras look toward.
    float minX{}; // Left room extent in world space (used for fixed-camera framing).
    float maxX{}; // Right room extent in world space.
    float minZ{}; // Back (-Z) room extent in world space.
    float maxZ{}; // Front (+Z) room extent in world space.
    float height{}; // Wall height, used to aim fixed cameras.
    float walkMinX{}; // Left walkable limit for the player.
    float walkMaxX{}; // Right walkable limit for the player.
    float walkMinZ{}; // North (-Z) walkable limit for the player.
    float walkMaxZ{}; // South (+Z) walkable limit for the player.
    Vec3 spawnPosition{}; // Default player spawn position in this scene.
    float spawnYawRadians{}; // Default player facing in radians (0 faces -Z).
    std::vector<BlockedCircle> blockedCircles; // Round obstacles; empty = none.
    std::vector<BlockedBox> blockedBoxes; // Rectangular obstacles; empty = none.
};

// Scale of the Library hall model (assets/models/library, 3.0 units tall). The Library
// layout, the model's placement and the demo's desk, lights and cutaways all follow it.
constexpr float libraryHallScale = 5.2F;
// Extra stretch along Z (the hall's length) on top of libraryHallScale.
constexpr float libraryHallStretchZ = 2.0F;
constexpr float libraryHallScaleZ = libraryHallScale * libraryHallStretchZ;
// The reading table stands on the hall's rug, centred on x = 0 at this z.
constexpr float libraryDeskZ() { return -0.41F * libraryHallScaleZ; }
// The reading table is the wooden_table model (assets/models/wooden_table), modelled
// 1.9876 m long (X) x 0.8564 m tall x 0.9464 m deep (Z) with a flat top covering its whole
// footprint. It is scaled to a real table height, yaw 0: its long side faces north, towards
// the spawn by the east door. The layout's blocked box, the model table, the book set on top
// and the table candle all use these numbers.
constexpr float libraryTableHeight = 0.78F;
constexpr float libraryTableScale = libraryTableHeight / 0.8564F;
constexpr float libraryTableHalfX = 0.5F * 1.9876F * libraryTableScale;
constexpr float libraryTableHalfZ = 0.5F * 0.9464F * libraryTableScale;

// Relic Room treasure chest (assets/models/treasure_chest): modelled 90.7602 wide (X) x
// 62.1193 tall (Y) x 59.0829 deep (Z). Scaled to 0.95 m wide (0.65 m tall, 0.62 m deep),
// placed on the floor near the east wall between Locations 2 and 4, turned -90 deg to face -X.
constexpr float relicChestWidth = 0.95F;
constexpr float relicChestScale = relicChestWidth / 90.7602F;
constexpr float relicChestHeight = 62.1193F * relicChestScale;
constexpr float relicChestDepth = 59.0829F * relicChestScale;
constexpr float relicChestHalfX = 0.5F * relicChestDepth; // turned +-90 deg: local depth lies along X
constexpr float relicChestHalfZ = 0.5F * relicChestWidth; // local width lies along Z
constexpr float relicChestYawDegrees = -90.0F;
constexpr Vec3 relicChestPosition() { return {8.25F, 0.0F, -1.0F}; }

// The third-person camera keeps this distance from the room extents.
constexpr float cameraWallMargin = 0.25F;

// Returns "" for a usable layout, otherwise a message naming the scene: minX < maxX,
// minZ < maxZ, height > 0, walk limits ordered and inside the extents, and extents wider
// and deeper than 2 x cameraWallMargin; blocked circles and boxes finite with positive sizes;
// the spawn point inside the walk limits and outside every blocked circle and box.
[[nodiscard]] std::string layoutProblem(const SceneLayout& layout, const std::string& sceneName);
// Checked when a scene is created: prints the problem and asserts (Debug builds).
void validateLayout(const SceneLayout& layout, const std::string& sceneName);
// std::clamp that tolerates an inverted range: it returns the range's midpoint and logs a
// warning once instead of tripping MSVC's Debug assertion.
[[nodiscard]] float safeClamp(float value, float low, float high);

// One camera, as the renderer needs it: where it is, what it looks at, which way is up, and its
// projection (perspective field of view, or orthographic size for the fixed views).
struct CameraFrame {
    Vec3 eye; // Camera position in world space.
    Vec3 target; // Point the camera looks toward.
    Vec3 up{0.0F, 1.0F, 0.0F}; // Establishes which direction appears vertical on screen.
    bool orthographic{}; // Fixed views use orthographic; player views use perspective.
    float verticalFieldOfViewDegrees{60.0F}; // Used by perspective projection.
    float orthographicHalfWidth{}; // Half of the visible horizontal span for fixed views.
    float orthographicHalfHeight{}; // Half of the visible vertical span for fixed views.
};

// Tells the renderer which enclosing room faces to omit in fixed orthographic views.
struct RoomCutaway {
    bool hideCeiling{};
    bool hideFrontWall{}; // +Z wall
    bool hideRightWall{}; // +X wall
};

// Movement and look speeds (the demo uses these defaults).
struct NavigationConfig {
    float moveSpeed{3.0F}; // World units traveled per second while moving.
    float turnSpeedRadiansPerSecond{1.8F}; // Horizontal look speed.
    float pitchSpeedRadiansPerSecond{1.4F}; // Vertical look speed.
    float mouseSensitivityRadiansPerPixel{0.0025F}; // Mouse look sensitivity.
};

// Owned by NavigationDemoGL.cpp (the global `navigation`) and created by the tests.
class NavigationController {
public:
    // Starts in the Library, centered in the room, using third-person Perspective.
    explicit NavigationController(NavigationConfig config = {});

    // Call once for each key press/release from the window system. Repeated key-down
    // events are ignored, so one-shot commands (like changing scenes) don't repeat.
    void onKey(Key key, bool isDown);

    // Enable or disable mouse look capture (e.g. while right mouse button is held).
    // Enabling ignores the first subsequent mouse delta to prevent a jump on capture.
    void onMouseLook(bool active);
    // Apply pixel-space mouse deltas when mouse look is active (not scaled by deltaTime).
    void onMouseMove(float deltaX, float deltaY);
    // Adjust third-person camera distance via scroll wheel (clamped to [2.0, 5.0] m).
    void onScroll(float deltaY);

    // Advance movement and view rotation by elapsed seconds (not by frame count).
    void update(float deltaSeconds);

    // Force a view without toggling Perspective's first-/third-person style.
    void selectView(ViewMode view);
    // Activating Perspective repeatedly toggles first-/third-person framing.
    void activateView(ViewMode view);

    // Scene selection works in any order; switching clamps the player into the new room.
    // Both are ignored while the player is inside a portal world.
    void selectScene(SceneId scene);
    void toggleScene();

    // Portal worlds are temporary rooms reached from the Relic Room. Entering one spawns the
    // player at the layout's spawn point; leaving returns to the Relic Room at `position`.
    void enterPortalWorld(const SceneLayout& layout);
    void leavePortalWorld(Vec3 position, float yawRadians);
    [[nodiscard]] bool inPortalWorld() const { return portalWorldLayout_.has_value(); }

    // External camera cuts (for example, an interaction) can temporarily override
    // navigation. Calling this with nullopt or returnToNavigation restores player control.
    void setCameraOverride(std::optional<CameraFrame> camera);
    void returnToNavigation();
    // Optional camera shake (e.g. horror mode), applied on top of any active camera.
    void setCameraShake(Vec3 offset, float rollRadians);

    // One moving round obstacle (a character that comes and goes) in `scene`, on top of the
    // layout's own; nullopt removes it. The player is pushed out of it as from a blocked circle,
    // on the next move. It never applies in another scene or in a temporary room.
    void setMovingObstacle(std::optional<BlockedCircle> circle, SceneId scene);
    [[nodiscard]] const std::optional<BlockedCircle>& movingObstacle() const { return movingObstacle_; }

    // Read-only state getters are used by the renderer and HUD.
    [[nodiscard]] SceneId scene() const { return scene_; }
    [[nodiscard]] ViewMode view() const { return view_; }
    [[nodiscard]] PerspectiveStyle perspectiveStyle() const { return perspectiveStyle_; }
    [[nodiscard]] Vec3 playerPosition() const { return playerPosition_; }
    [[nodiscard]] float playerYawRadians() const { return playerYawRadians_; }
    [[nodiscard]] bool hitBoundaryThisFrame() const { return hitBoundaryThisFrame_; }
    [[nodiscard]] bool hasCameraOverride() const { return cameraOverride_.has_value(); }
    [[nodiscard]] float thirdPersonDistance() const { return thirdPersonDistance_; }
    [[nodiscard]] RoomCutaway cutaway() const;
    [[nodiscard]] const SceneLayout& sceneLayout() const;
    [[nodiscard]] CameraFrame camera(float viewportAspectRatio) const;

    [[nodiscard]] static const SceneLayout& layoutFor(SceneId scene);

private:
    // Count is an array-size marker, not a key that can be pressed.
    static constexpr std::size_t keyCount = static_cast<std::size_t>(Key::Count);

    [[nodiscard]] bool keyDown(Key key) const;
    void setKeyDown(Key key, bool isDown);
    bool clampPlayerToScene();
    void switchPerspectiveStyle();
    [[nodiscard]] CameraFrame fixedCamera(float aspectRatio) const;
    [[nodiscard]] CameraFrame perspectiveCamera() const;
    [[nodiscard]] Vec3 desiredThirdPersonEye() const;
    void snapThirdPersonEye();

    struct ScenePlayerState {
        Vec3 position{};
        float yawRadians{};
    };

    NavigationConfig config_; // Speeds are configurable without changing movement code.
    SceneId scene_{SceneId::Library};
    ViewMode view_{ViewMode::Perspective};
    PerspectiveStyle perspectiveStyle_{PerspectiveStyle::ThirdPerson};
    Vec3 playerPosition_{}; // Player's ground position; y is set from the room center.
    float playerYawRadians_{}; // Horizontal facing direction, in radians.
    float viewPitchRadians_{}; // Vertical look angle, in radians.
    bool hitBoundaryThisFrame_{}; // True on frames when clamping or push-out adjusts position.
    bool mouseLookActive_{};
    bool skipNextMouseDelta_{};
    float thirdPersonDistance_{3.2F};
    Vec3 smoothedThirdPersonEye_{};
    Vec3 shakeOffset_{};
    float shakeRollRadians_{};
    std::array<ScenePlayerState, 2> savedSceneStates_{};
    std::array<bool, keyCount> keysDown_{}; // Held-key state makes movement continuous.
    std::optional<CameraFrame> cameraOverride_; // Temporary close-up or scripted camera.
    std::optional<SceneLayout> portalWorldLayout_; // Set while the player is in a portal world.
    std::optional<BlockedCircle> movingObstacle_;  // See setMovingObstacle().
    SceneId movingObstacleScene_{SceneId::Library};
};

} // namespace sanctum
