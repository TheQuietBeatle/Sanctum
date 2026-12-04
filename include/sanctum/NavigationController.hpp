#pragma once

#include <array>
#include <cstddef>
#include <optional>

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
    float obstacleRadius{}; // Optional circular obstacle radius (> 0 enables push-out).
    Vec3 obstacleCenter{}; // World-space center of the circular obstacle.
};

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

struct NavigationConfig {
    float moveSpeed{3.0F}; // World units traveled per second while moving.
    float turnSpeedRadiansPerSecond{1.8F}; // Horizontal look speed.
    float pitchSpeedRadiansPerSecond{1.4F}; // Vertical look speed.
    float mouseSensitivityRadiansPerPixel{0.0025F}; // Mouse look sensitivity.
};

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
    void selectScene(SceneId scene);
    void toggleScene();

    // External camera cuts (for example, an interaction) can temporarily override
    // navigation. Calling this with nullopt or returnToNavigation restores player control.
    void setCameraOverride(std::optional<CameraFrame> camera);
    void returnToNavigation();
    // Optional camera shake (e.g. horror mode), applied on top of any active camera.
    void setCameraShake(Vec3 offset, float rollRadians);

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
};

} // namespace sanctum
