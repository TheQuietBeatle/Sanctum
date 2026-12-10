// NavigationController.cpp
// The player's movement and every camera, independent of OpenGL and GLFW (see
// NavigationController.hpp). It holds the two scene layouts (room size, walkable limits,
// obstacles, spawn point), moves the player with W/A/S/D and the arrow keys (time-based),
// keeps them inside the walls and out of obstacles, switches scenes, and computes the camera
// for the first-person, third-person, Top, Front and Side views.
// NavigationDemoGL.cpp owns one global instance (`navigation`): its key callback translates GLFW
// keys into Key values for onKey(), main() calls update() every frame, and the renderer asks
// camera() for the view to draw. The headless tests drive the same class without a window.
//
// Spec items implemented here: keyboard-only navigation with time-based movement (Keyboard
// navigation), scene boundaries the player cannot leave (Scenes), switching scenes with a key
// at any time and in any order (Object Interactions), a camera attached to the player with
// first- and third-person perspectives (Camera), and the Top / Front / Side views that frame
// the whole scene with the player still movable (View Buttons).
#include "sanctum/NavigationController.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;
constexpr float maxPitchRadians = 1.483529864F; // 85 degrees, just short of looking straight up.

// update() never advances more than 0.05 s at once, so a long frame cannot push the player
// through a wall.
constexpr float maxDeltaSeconds = 0.05F;
constexpr float minThirdPersonDistance = 2.0F;
constexpr float maxThirdPersonDistance = 5.0F;
constexpr float scrollZoomStep = 0.35F;
constexpr float playerClearance = 0.35F; // added around measured obstacle footprints

// Room dimensions are world units; extents frame the room while walk* bounds limit movement.
// The layouts hold a std::vector, so they are built on first use (function-local statics):
// a NavigationController at namespace scope in another file (the demo's global) would
// otherwise read them before their dynamic initialisation and see all zeros.
// Builds the Library's layout once (called by libraryLayout()). The SceneLayout fields, in order:
// centre, room extents (minX, maxX, minZ, maxZ), height, walk limits (walkMinX, walkMaxX,
// walkMinZ, walkMaxZ), spawn position, spawn yaw, blocked circles, blocked boxes.
SceneLayout makeLibraryLayout() {
// The Library is the "library" model (assets/models/library): a gothic hall with a vaulted
// nave, two rows of piers, wall bookcases under side galleries, an apse at +Z and a double
// door in each side bay. It is scaled by libraryHallScale (5.2: the aisles under the
// galleries get a 4 m ceiling) and stretched along Z by libraryHallStretchZ (2.0), so the
// hall is about 23 m wide, 50 m long and 15.6 m tall; its
// bounding box is centred on the origin; the extents are that box (the outermost walls:
// apse and door bays included). Numbers below are in model units, measured from the
// model's vertices relative to the box centre, and scaled here (z by libraryHallScaleZ):
// - inner wall faces (bookcase fronts): x = -1.719 / +1.710, z = -2.180 (north) / +1.418
//   (south); walk limits are 0.8 m inside them.
// - blocked: eight piers (boxes), two small columns by the apse (circles) and the reading
//   table (wooden_table model) on the rug in the nave; each grows by 0.35 m of clearance.
// The player starts by the east door (model z = -1.461), facing west into the hall.
constexpr float hallScale = libraryHallScale;
constexpr float hallScaleZ = libraryHallScaleZ;
const auto pier = [](float x, float z, float halfX, float halfZ) {
    constexpr float pierScale = libraryHallScale;
    constexpr float pierScaleZ = libraryHallScaleZ;
    return BlockedBox{{x * pierScale, 0.0F, z * pierScaleZ}, halfX * pierScale + playerClearance, halfZ * pierScaleZ + playerClearance};
};
const float walkMaxX = 1.710F * hallScale - 0.8F;
return SceneLayout{
    {0.0F, 0.0F, 0.0F},
    -2.2392F * hallScale, 2.2392F * hallScale,
    -2.4079F * hallScaleZ, 2.4079F * hallScaleZ,
    3.0F * hallScale,
    -1.719F * hallScale + 0.8F, walkMaxX,
    -2.180F * hallScaleZ + 0.8F, 1.418F * hallScaleZ - 0.8F,
    {walkMaxX - 0.4F, 0.0F, -1.461F * hallScaleZ},
    pi * 0.5F, // facing -X
    {
        // small columns at the apse (stretched to ovals: the circle covers the long side)
        {{-1.072F * hallScale, 0.0F, 1.033F * hallScaleZ}, 0.044F * hallScaleZ + playerClearance},
        {{1.064F * hallScale, 0.0F, 1.033F * hallScaleZ}, 0.044F * hallScaleZ + playerClearance},
    },
    {
        pier(-1.287F, 0.428F, 0.067F, 0.115F), // west row, south to north
        pier(-1.287F, -0.656F, 0.067F, 0.115F),
        pier(-1.269F, -1.721F, 0.085F, 0.092F),
        pier(-0.546F, -1.749F, 0.115F, 0.067F), // the two piers in front of the north bookcases
        pier(0.538F, -1.749F, 0.115F, 0.067F),
        pier(1.262F, -1.721F, 0.085F, 0.092F), // east row, north to south
        pier(1.279F, -0.654F, 0.067F, 0.113F),
        pier(1.279F, 0.428F, 0.067F, 0.115F),
        // Reading table (wooden_table model, 1.81 m x 0.86 m), centred on the rug (model z = -0.41).
        BlockedBox{{0.0F, 0.0F, libraryDeskZ()}, libraryTableHalfX + playerClearance,
                   libraryTableHalfZ + playerClearance},
    }
};
}

// The Relic Room is 24 m x 30 m and 9 m tall (inner wall faces at the extents).
// Blocked circles: the central altar, then the nine columns of the gothic rotunda
// (model scaled to 6 m, turned 20 degrees so a gap faces the spawn point). Column centres
// were measured from the model's vertices at floor level; their plinths are 0.68 m wide.
// Builds the Relic Room's layout once (called by relicRoomLayout()); same field order as above.
SceneLayout makeRelicRoomLayout() {
return SceneLayout{
    {0.0F, 0.0F, 0.0F},
    -12.0F, 12.0F,
    -15.0F, 15.0F,
    9.0F,
    -9.0F, 9.0F,
    -11.0F, 13.5F,
    {0.0F, 0.0F, 13.0F},
    0.0F,
    {
        {{0.0F, 0.0F, 0.0F}, 1.0F},     // central altar (the cut-down stone column, 1.0 m wide)
        {{4.79F, 0.0F, -1.08F}, 0.7F},  // rotunda columns, anticlockwise seen from above
        {{4.22F, 0.0F, 2.29F}, 0.7F},
        {{1.67F, 0.0F, 4.49F}, 0.7F},
        {{-1.70F, 0.0F, 4.53F}, 0.7F},
        {{-4.31F, 0.0F, 2.38F}, 0.7F},
        {{-4.96F, 0.0F, -0.93F}, 0.7F},
        {{-3.32F, 0.0F, -3.88F}, 0.7F},
        {{-0.12F, 0.0F, -5.08F}, 0.7F},
        {{3.07F, 0.0F, -3.97F}, 0.7F},
    },
    {
        // Treasure chest near the east wall (off the walking routes, facing -X into the room).
        BlockedBox{relicChestPosition(), relicChestHalfX + playerClearance,
                   relicChestHalfZ + playerClearance},
    }
};
}

// The Library layout, built and checked on first use and then kept (function-local static).
const SceneLayout& libraryLayout() {
    static const SceneLayout layout = [] {
        SceneLayout built = makeLibraryLayout();
        validateLayout(built, "Library");
        return built;
    }();
    return layout;
}

const SceneLayout& relicRoomLayout() {
    static const SceneLayout layout = [] {
        SceneLayout built = makeRelicRoomLayout();
        validateLayout(built, "Relic Room");
        return built;
    }();
    return layout;
}

// Returns a usable aspect ratio (width / height); called by orthographicCamera().
float clampFiniteAspect(float aspectRatio) {
    // A minimized or not-yet-sized window can briefly report an invalid aspect ratio.
    if (!std::isfinite(aspectRatio) || aspectRatio <= 0.0F) {
        return 1.0F;
    }
    return aspectRatio;
}

Vec3 add(Vec3 a, Vec3 b) {
    // Tiny vector helpers keep this module independent of GLM.
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 scale(Vec3 value, float amount) {
    return {value.x * amount, value.y * amount, value.z * amount};
}

Vec3 cross(Vec3 a, Vec3 b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Rotates vector v by angleRadians around unitAxis. Used to roll the camera's up vector for the
// horror-mode camera shake.
Vec3 rotateAroundAxis(Vec3 v, Vec3 unitAxis, float angleRadians) {
    // Rodrigues' rotation formula around `unitAxis`.
    const float cosAngle = std::cos(angleRadians);
    const float sinAngle = std::sin(angleRadians);
    const Vec3 term1 = scale(v, cosAngle);
    const Vec3 term2 = scale(cross(unitAxis, v), sinAngle);
    const Vec3 term3 = scale(unitAxis, dot(unitAxis, v) * (1.0F - cosAngle));
    return add(add(term1, term2), term3);
}

// Unit direction the player looks in, from yaw (left/right) and pitch (up/down), in radians.
Vec3 forwardFor(float yaw, float pitch) {
    // At yaw=0 and pitch=0, forward points along negative Z.
    // Yaw turns left/right; pitch tilts the viewing direction up/down.
    const float horizontal = std::cos(pitch);
    return {
        -std::sin(yaw) * horizontal,
        std::sin(pitch),
        -std::cos(yaw) * horizontal
    };
}

// Builds a fixed-view camera (no perspective: parallel projection) whose visible area covers
// horizontalExtent x verticalExtent metres of the room, whatever the window's shape.
// Called by NavigationController::fixedCamera() for the Top, Front and Side views.
CameraFrame orthographicCamera(Vec3 eye, Vec3 target, Vec3 up,
                               float horizontalExtent, float verticalExtent,
                               float aspectRatio) {
    // Fit the requested room extents to the viewport, with a little breathing room.
    constexpr float framingMargin = 1.12F;
    const float aspect = clampFiniteAspect(aspectRatio);
    // Pick the half-height so that BOTH the room's height and its width fit on screen
    // (Spec, View Buttons: each view frames the whole scene).
    const float halfHeight = std::max(verticalExtent * 0.5F,
                                      horizontalExtent * 0.5F / aspect) * framingMargin;
    const float halfWidth = halfHeight * aspect;

    CameraFrame result;
    result.eye = eye;
    result.target = target;
    result.up = up;
    result.orthographic = true;
    result.orthographicHalfWidth = halfWidth;
    result.orthographicHalfHeight = halfHeight;
    return result;
}

} // namespace

// Checks a layout for mistakes (see the .hpp). Returns "" when the layout is fine.
// Called by validateLayout() and by the tests.
std::string layoutProblem(const SceneLayout& layout, const std::string& sceneName) {
    auto fail = [&](const char* what) { return "Scene '" + sceneName + "': " + what; };
    const bool finite = std::isfinite(layout.minX) && std::isfinite(layout.maxX) && std::isfinite(layout.minZ) &&
                        std::isfinite(layout.maxZ) && std::isfinite(layout.walkMinX) && std::isfinite(layout.walkMaxX) &&
                        std::isfinite(layout.walkMinZ) && std::isfinite(layout.walkMaxZ) && std::isfinite(layout.height);
    if (!finite) return fail("extents and walk limits must be finite");
    if (!(layout.minX < layout.maxX)) return fail("minX must be less than maxX");
    if (!(layout.minZ < layout.maxZ)) return fail("minZ must be less than maxZ");
    if (!(layout.height > 0.0F)) return fail("height must be greater than 0");
    if (!(layout.maxX - layout.minX > 2.0F * cameraWallMargin) || !(layout.maxZ - layout.minZ > 2.0F * cameraWallMargin)) {
        return fail("extents must be larger than 2 x the camera wall margin");
    }
    if (!(layout.walkMinX <= layout.walkMaxX) || !(layout.walkMinZ <= layout.walkMaxZ)) {
        return fail("walk limits must have min <= max");
    }
    if (layout.walkMinX < layout.minX || layout.walkMaxX > layout.maxX || layout.walkMinZ < layout.minZ || layout.walkMaxZ > layout.maxZ) {
        return fail("walk limits must lie inside the room extents");
    }
    for (const BlockedCircle& circle : layout.blockedCircles) {
        if (!std::isfinite(circle.center.x) || !std::isfinite(circle.center.z) || !(circle.radius > 0.0F)) {
            return fail("blocked circles must be finite with a positive radius");
        }
    }
    for (const BlockedBox& box : layout.blockedBoxes) {
        if (!std::isfinite(box.center.x) || !std::isfinite(box.center.z) || !(box.halfX > 0.0F) ||
            !(box.halfZ > 0.0F)) {
            return fail("blocked boxes must be finite with positive half sizes");
        }
    }
    const Vec3 spawn = layout.spawnPosition;
    if (!(spawn.x >= layout.walkMinX && spawn.x <= layout.walkMaxX && spawn.z >= layout.walkMinZ && spawn.z <= layout.walkMaxZ)) {
        return fail("the spawn point must lie inside the walk limits");
    }
    for (const BlockedCircle& circle : layout.blockedCircles) {
        const float offsetX = spawn.x - circle.center.x;
        const float offsetZ = spawn.z - circle.center.z;
        if (offsetX * offsetX + offsetZ * offsetZ < circle.radius * circle.radius) return fail("the spawn point is inside a blocked circle");
    }
    for (const BlockedBox& box : layout.blockedBoxes) {
        if (std::abs(spawn.x - box.center.x) < box.halfX && std::abs(spawn.z - box.center.z) < box.halfZ) {
            return fail("the spawn point is inside a blocked box");
        }
    }
    return {};
}

// Called when each layout is first built. In a Release build assert() is removed, so a bad
// layout only prints the message.
void validateLayout(const SceneLayout& layout, const std::string& sceneName) {
    const std::string problem = layoutProblem(layout, sceneName);
    if (!problem.empty()) {
        std::fprintf(stderr, "Invalid SceneLayout: %s\n", problem.c_str());
    }
    assert(problem.empty() && "Invalid SceneLayout (see message above)");
}

// Used everywhere the player or the camera is clamped to the room.
float safeClamp(float value, float low, float high) {
    if (low > high) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            std::fprintf(stderr, "Warning: clamp range [%g, %g] is inverted; using its midpoint.\n",
                         static_cast<double>(low), static_cast<double>(high));
        }
        return (low + high) * 0.5F;
    }
    return std::clamp(value, low, high);
}

// Starts the player at the Library spawn point; each scene remembers its own spawn until visited.
NavigationController::NavigationController(NavigationConfig config)
    : config_(config),
      playerPosition_(libraryLayout().spawnPosition),
      playerYawRadians_(libraryLayout().spawnYawRadians),
      savedSceneStates_{{
          {libraryLayout().spawnPosition, libraryLayout().spawnYawRadians},
          {relicRoomLayout().spawnPosition, relicRoomLayout().spawnYawRadians}
      }} {
    // Invalid speeds would make movement unpredictable, so reject them up front.
    if (!std::isfinite(config_.moveSpeed) || config_.moveSpeed < 0.0F ||
        !std::isfinite(config_.turnSpeedRadiansPerSecond) ||
        config_.turnSpeedRadiansPerSecond < 0.0F ||
        !std::isfinite(config_.pitchSpeedRadiansPerSecond) ||
        config_.pitchSpeedRadiansPerSecond < 0.0F ||
        !std::isfinite(config_.mouseSensitivityRadiansPerPixel) ||
        config_.mouseSensitivityRadiansPerPixel < 0.0F) {
        throw std::invalid_argument("Navigation speeds must be finite and non-negative.");
    }
    snapThirdPersonEye();
}

// Called by the demo for every key press and release (already translated from GLFW).
// Held keys (W/A/S/D, arrows) are only recorded here; update() moves the player while they are
// down. View and scene keys act once, on the press.
void NavigationController::onKey(Key key, bool isDown) {
    // Count is an array-size marker, not a physical key.
    if (key == Key::Count) {
        return;
    }

    // One-shot actions run only on a fresh press, not repeatedly while held.
    const bool wasDown = keyDown(key);
    setKeyDown(key, isDown);
    if (!isDown || wasDown) {
        return;
    }

    switch (key) {
    // The app maps actual keyboard keys to these abstract navigation commands.
    // While an interaction override is active, ignore view/scene/reset keys so it isn't cancelled.
    case Key::Top:
        if (!cameraOverride_) activateView(ViewMode::Top);
        break;
    case Key::Front:
        if (!cameraOverride_) activateView(ViewMode::Front);
        break;
    case Key::Side:
        if (!cameraOverride_) activateView(ViewMode::Side);
        break;
    case Key::Perspective:
        if (!cameraOverride_) activateView(ViewMode::Perspective);
        break;
    // Spec, Object Interactions: a keypress switches scenes, at any time, without a restart.
    case Key::ToggleScene:
        toggleScene();
        break;
    case Key::ReturnToNavigation:
        if (!cameraOverride_) returnToNavigation();
        break;
    default:
        break;
    }
}

// Called by the demo when the right mouse button is pressed or released.
void NavigationController::onMouseLook(bool active) {
    if (active && !mouseLookActive_) {
        mouseLookActive_ = true;
        skipNextMouseDelta_ = true;
    } else if (!active) {
        mouseLookActive_ = false;
        skipNextMouseDelta_ = false;
    }
}

// Called by the demo's cursor callback with how far the mouse moved, in pixels.
void NavigationController::onMouseMove(float deltaX, float deltaY) {
    if (!mouseLookActive_) {
        return;
    }
    if (skipNextMouseDelta_) {
        skipNextMouseDelta_ = false;
        return;
    }
    if (cameraOverride_ || !std::isfinite(deltaX) || !std::isfinite(deltaY)) {
        return;
    }
    const float sensitivity = config_.mouseSensitivityRadiansPerPixel;
    playerYawRadians_ -= deltaX * sensitivity;
    playerYawRadians_ = std::remainder(playerYawRadians_, 2.0F * pi);

    if (view_ == ViewMode::Perspective) {
        // Screen Y increases downward, so moving the mouse up (deltaY < 0) increases pitch.
        viewPitchRadians_ = std::clamp(
            viewPitchRadians_ - deltaY * sensitivity,
            -maxPitchRadians, maxPitchRadians);
    }
}

// Called by the demo's scroll callback: zooms the third-person camera in or out.
void NavigationController::onScroll(float deltaY) {
    if (cameraOverride_ || !std::isfinite(deltaY) || deltaY == 0.0F) {
        return;
    }
    thirdPersonDistance_ = std::clamp(
        thirdPersonDistance_ - deltaY * scrollZoomStep,
        minThirdPersonDistance, maxThirdPersonDistance);
}

// Called once per frame by main(). Turns the view with the arrow keys, moves the player with
// W/A/S/D, keeps them inside the scene, and smooths the third-person camera.
// Spec, Keyboard navigation: movement is time-based (speed x deltaSeconds), so it is the same
// at any frame rate.
void NavigationController::update(float deltaSeconds) {
    hitBoundaryThisFrame_ = false;
    // The caller supplies elapsed seconds since the previous frame.
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) {
        return;
    }
    deltaSeconds = std::min(deltaSeconds, maxDeltaSeconds);

    if (!cameraOverride_) {
        // Arrows rotate player yaw in every view; pitch only applies in Perspective.
        // Because forwardFor(yaw, 0) = (-sin(yaw), 0, -cos(yaw)), decreasing yaw turns right (+X).
        const float turnInput = static_cast<float>(keyDown(Key::ArrowRight)) -
                                static_cast<float>(keyDown(Key::ArrowLeft));
        playerYawRadians_ -= turnInput * config_.turnSpeedRadiansPerSecond * deltaSeconds;
        playerYawRadians_ = std::remainder(playerYawRadians_, 2.0F * pi);

        if (view_ == ViewMode::Perspective) {
            const float pitchInput = static_cast<float>(keyDown(Key::ArrowUp)) -
                                     static_cast<float>(keyDown(Key::ArrowDown));
            viewPitchRadians_ = std::clamp(
                viewPitchRadians_ + pitchInput * config_.pitchSpeedRadiansPerSecond * deltaSeconds,
                -maxPitchRadians, maxPitchRadians);
        }
    }

    if (cameraOverride_) {
        // An interaction close-up owns the camera and temporarily locks navigation.
        return;
    }

    // Convert held movement keys into signed forward/back and right/left inputs.
    const float forwardInput = static_cast<float>(keyDown(Key::W)) -
                               static_cast<float>(keyDown(Key::S));
    const float rightInput = static_cast<float>(keyDown(Key::D)) -
                             static_cast<float>(keyDown(Key::A));
    const float magnitude = std::sqrt(forwardInput * forwardInput + rightInput * rightInput);
    if (magnitude > 0.0F) {
        // Project movement onto the player's forward and right directions.
        const float forwardX = -std::sin(playerYawRadians_);
        const float forwardZ = -std::cos(playerYawRadians_);
        const float rightX = std::cos(playerYawRadians_);
        const float rightZ = -std::sin(playerYawRadians_);
        // Normalize diagonals so holding W and D is not faster than holding only W.
        const float distance = config_.moveSpeed * deltaSeconds / std::max(1.0F, magnitude);

        playerPosition_.x += (forwardX * forwardInput + rightX * rightInput) * distance;
        playerPosition_.z += (forwardZ * forwardInput + rightZ * rightInput) * distance;
        // Spec, Scenes: the player cannot move past the room's boundaries or through obstacles.
        hitBoundaryThisFrame_ = clampPlayerToScene();
    }

    if (view_ == ViewMode::Perspective &&
        perspectiveStyle_ == PerspectiveStyle::ThirdPerson) {
        const Vec3 targetEye = desiredThirdPersonEye();
        // Exponential smoothing: the camera covers the same fraction of the remaining gap per second at
        // any frame rate, so it follows the player softly instead of snapping.
        const float smoothing = 1.0F - std::exp(-10.0F * deltaSeconds);
        smoothedThirdPersonEye_.x += (targetEye.x - smoothedThirdPersonEye_.x) * smoothing;
        smoothedThirdPersonEye_.y += (targetEye.y - smoothedThirdPersonEye_.y) * smoothing;
        smoothedThirdPersonEye_.z += (targetEye.z - smoothedThirdPersonEye_.z) * smoothing;
    }
}

// Switches to a view directly. Called by activateView().
void NavigationController::selectView(ViewMode view) {
    // Force a view and clear any camera cut that might otherwise override it.
    view_ = view;
    cameraOverride_.reset();
    snapThirdPersonEye();
}

// Called when a view button is pressed (keys 1-4 / F1-F4 or a mouse click on the overlay).
// Spec, View Buttons: Perspective toggles between the two perspective views.
void NavigationController::activateView(ViewMode view) {
    // Pressing Perspective again toggles first-/third-person without leaving that mode.
    if (view == ViewMode::Perspective && view_ == ViewMode::Perspective) {
        switchPerspectiveStyle();
        cameraOverride_.reset();
        snapThirdPersonEye();
        return;
    }
    selectView(view);
}

// Switches to `scene`, saving where the player was in the old one and restoring where they were
// in the new one (clamped into its limits). Called by toggleScene() and by the demo's scene buttons.
void NavigationController::selectScene(SceneId scene) {
    if (scene == scene_ || portalWorldLayout_) {
        return;
    }
    const auto indexFor = [](SceneId id) -> std::size_t {
        return id == SceneId::Library ? 0U : 1U;
    };
    savedSceneStates_[indexFor(scene_)] = {playerPosition_, playerYawRadians_};
    scene_ = scene;
    const ScenePlayerState& restored = savedSceneStates_[indexFor(scene_)];
    playerPosition_ = restored.position;
    playerYawRadians_ = restored.yawRadians;
    cameraOverride_.reset();
    hitBoundaryThisFrame_ = false;
    clampPlayerToScene();
    snapThirdPersonEye();
}

void NavigationController::toggleScene() {
    // This convenience shortcut alternates rooms; direct selection is also available.
    selectScene(scene_ == SceneId::Library ? SceneId::RelicRoom : SceneId::Library);
}

// (Portal worlds are only exercised by the tests; the demo does not call these two functions.)
void NavigationController::enterPortalWorld(const SceneLayout& layout) {
    validateLayout(layout, "portal world");
    portalWorldLayout_ = layout;
    playerPosition_ = layout.spawnPosition;
    playerYawRadians_ = layout.spawnYawRadians;
    cameraOverride_.reset();
    hitBoundaryThisFrame_ = false;
    clampPlayerToScene();
    snapThirdPersonEye();
}

void NavigationController::leavePortalWorld(Vec3 position, float yawRadians) {
    if (!portalWorldLayout_) {
        return;
    }
    portalWorldLayout_.reset();
    scene_ = SceneId::RelicRoom;
    playerPosition_ = position;
    playerYawRadians_ = std::remainder(yawRadians, 2.0F * pi);
    cameraOverride_.reset();
    hitBoundaryThisFrame_ = false;
    clampPlayerToScene();
    snapThirdPersonEye();
}

// Called every frame by the demo with Doom's position, so the player cannot walk through him.
void NavigationController::setMovingObstacle(std::optional<BlockedCircle> circle, SceneId scene) {
    movingObstacle_ = circle;
    movingObstacleScene_ = scene;
}

// Called by the demo's interaction code: while an E interaction runs, its camera flies to the
// object's preset position and back, and the player cannot move (Spec, Object Interactions:
// the camera moves automatically to the object's predefined position, then returns).
void NavigationController::setCameraOverride(std::optional<CameraFrame> camera) {
    // Supplying a frame enables a cutaway; nullopt removes the temporary camera.
    cameraOverride_ = camera;
    if (!cameraOverride_) {
        snapThirdPersonEye();
    }
}

// Called for the N key: back to the normal third-person camera from any view
// (Spec, View Buttons: the player can return to normal navigation).
void NavigationController::returnToNavigation() {
    // Restore the standard camera, but deliberately keep player position and direction.
    cameraOverride_.reset();
    view_ = ViewMode::Perspective;
    perspectiveStyle_ = PerspectiveStyle::ThirdPerson;
    snapThirdPersonEye();
}

// Called every frame by the demo's lighting update: a small offset and roll while horror mode is
// on (Spec, Horror: the camera shakes), zero otherwise. Bad (NaN / infinite) values clear it.
void NavigationController::setCameraShake(Vec3 offset, float rollRadians) {
    if (!std::isfinite(offset.x) || !std::isfinite(offset.y) ||
        !std::isfinite(offset.z) || !std::isfinite(rollRadians)) {
        shakeOffset_ = {};
        shakeRollRadians_ = 0.0F;
        return;
    }
    shakeOffset_ = offset;
    shakeRollRadians_ = rollRadians;
}

// Tells the renderer which room surface to leave out so a fixed view can see inside: the ceiling
// from the Top, the +Z wall from the Front, the +X wall from the Side.
RoomCutaway NavigationController::cutaway() const {
    if (cameraOverride_) {
        return {};
    }
    switch (view_) {
    case ViewMode::Top:
        return {true, false, false};
    case ViewMode::Front:
        return {false, true, false};
    case ViewMode::Side:
        return {false, false, true};
    case ViewMode::Perspective:
        break;
    }
    return {};
}

const SceneLayout& NavigationController::sceneLayout() const {
    if (portalWorldLayout_) {
        return *portalWorldLayout_;
    }
    return layoutFor(scene_);
}

// Static: lets other files (CaveCeiling, the demo) read a scene's layout without an instance.
const SceneLayout& NavigationController::layoutFor(SceneId scene) {
    // One layout lookup is shared by camera framing and edge clamping.
    switch (scene) {
    case SceneId::Library:
        return libraryLayout();
    case SceneId::RelicRoom:
        return relicRoomLayout();
    }
    return libraryLayout();
}

// The camera to draw with this frame. Called by the demo's renderer every frame.
CameraFrame NavigationController::camera(float viewportAspectRatio) const {
    // Scripted camera takes priority; otherwise choose player-following or fixed framing.
    CameraFrame frame;
    if (cameraOverride_) {
        frame = *cameraOverride_;
    } else if (view_ == ViewMode::Perspective) {
        frame = perspectiveCamera();
    } else {
        frame = fixedCamera(viewportAspectRatio);
    }

    // Horror-mode shake: move the eye and target together, so the whole view jolts.
    if (shakeOffset_.x != 0.0F || shakeOffset_.y != 0.0F || shakeOffset_.z != 0.0F) {
        frame.eye = add(frame.eye, shakeOffset_);
        frame.target = add(frame.target, shakeOffset_);
    }

    // Horror-mode roll: tilt the camera's up vector around the viewing direction.
    if (shakeRollRadians_ != 0.0F) {
        const Vec3 viewDir{
            frame.target.x - frame.eye.x,
            frame.target.y - frame.eye.y,
            frame.target.z - frame.eye.z
        };
        const float viewLength = std::sqrt(dot(viewDir, viewDir));
        if (viewLength > 1e-6F) {
            const Vec3 unitView = scale(viewDir, 1.0F / viewLength);
            frame.up = rotateAroundAxis(frame.up, unitView, shakeRollRadians_);
            const float upLength = std::sqrt(dot(frame.up, frame.up));
            if (upLength > 1e-6F) {
                frame.up = scale(frame.up, 1.0F / upLength);
            }
        }
    }

    return frame;
}

bool NavigationController::keyDown(Key key) const {
    // Check the sentinel before converting an enum value into an array index.
    return key != Key::Count && keysDown_[static_cast<std::size_t>(key)];
}

void NavigationController::setKeyDown(Key key, bool isDown) {
    if (key != Key::Count) {
        keysDown_[static_cast<std::size_t>(key)] = isDown;
    }
}

// Pushes the player back inside the walk limits and out of every obstacle. Returns true if the
// position had to change (the demo plays the boundary-hit sound on the first such frame).
// Called by update() after each move, and after scene changes.
bool NavigationController::clampPlayerToScene() {
    // Keep the player on the floor and clamp horizontal coordinates to walkable limits.
    const SceneLayout& layout = sceneLayout();
    const float initialX = playerPosition_.x;
    const float initialZ = playerPosition_.z;

    playerPosition_.x = safeClamp(playerPosition_.x, layout.walkMinX, layout.walkMaxX);
    playerPosition_.z = safeClamp(playerPosition_.z, layout.walkMinZ, layout.walkMaxZ);

    // If the player is inside the circle, move them to its edge along the line from its centre.
    const auto pushOutOf = [&](const BlockedCircle& circle) {
        const float offsetX = playerPosition_.x - circle.center.x;
        const float offsetZ = playerPosition_.z - circle.center.z;
        const float distanceSquared = offsetX * offsetX + offsetZ * offsetZ;
        const float radius = circle.radius;
        if (radius > 0.0F && distanceSquared < radius * radius) {
            const float distance = std::sqrt(distanceSquared);
            if (distance > 1e-5F) {
                playerPosition_.x = circle.center.x + (offsetX / distance) * radius;
                playerPosition_.z = circle.center.z + (offsetZ / distance) * radius;
            } else {
                playerPosition_.z = circle.center.z + radius;
            }
            playerPosition_.x = safeClamp(playerPosition_.x, layout.walkMinX, layout.walkMaxX);
            playerPosition_.z = safeClamp(playerPosition_.z, layout.walkMinZ, layout.walkMaxZ);
        }
    };
    for (const BlockedCircle& circle : layout.blockedCircles) {
        pushOutOf(circle);
    }
    if (movingObstacle_ && !portalWorldLayout_ && movingObstacleScene_ == scene_) {
        pushOutOf(*movingObstacle_);
    }

    for (const BlockedBox& box : layout.blockedBoxes) {
        const float offsetX = playerPosition_.x - box.center.x;
        const float offsetZ = playerPosition_.z - box.center.z;
        const float overlapX = box.halfX - std::abs(offsetX);
        const float overlapZ = box.halfZ - std::abs(offsetZ);
        if (overlapX > 0.0F && overlapZ > 0.0F) {
            // Leave through the side the player is closest to.
            if (overlapX < overlapZ) {
                playerPosition_.x = box.center.x + (offsetX < 0.0F ? -box.halfX : box.halfX);
            } else {
                playerPosition_.z = box.center.z + (offsetZ < 0.0F ? -box.halfZ : box.halfZ);
            }
            playerPosition_.x = safeClamp(playerPosition_.x, layout.walkMinX, layout.walkMaxX);
            playerPosition_.z = safeClamp(playerPosition_.z, layout.walkMinZ, layout.walkMaxZ);
        }
    }

    playerPosition_.y = layout.center.y;
    return playerPosition_.x != initialX || playerPosition_.z != initialZ;
}

void NavigationController::switchPerspectiveStyle() {
    // Perspective style is remembered separately from the active view mode.
    perspectiveStyle_ = perspectiveStyle_ == PerspectiveStyle::ThirdPerson
                            ? PerspectiveStyle::FirstPerson
                            : PerspectiveStyle::ThirdPerson;
}

// The Top, Front and Side views: orthographic cameras placed outside the room that frame the
// whole scene (Spec, View Buttons: Top = from directly above, Front = from the front, Side = from
// the side). The player keeps moving normally in these views.
CameraFrame NavigationController::fixedCamera(float aspectRatio) const {
    const SceneLayout& layout = sceneLayout();
    const float width = layout.maxX - layout.minX;
    const float depth = layout.maxZ - layout.minZ;
    const Vec3 center{layout.center.x, layout.center.y + layout.height * 0.5F,
                      layout.center.z};

    switch (view_) {
    case ViewMode::Top:
        // Looking down from above; this up vector keeps room depth oriented on screen.
        return orthographicCamera(
            {layout.center.x, layout.center.y + 28.0F, layout.center.z},
            {layout.center.x, layout.center.y, layout.center.z},
            {0.0F, 0.0F, -1.0F}, width, depth, aspectRatio);
    case ViewMode::Front:
        // Stand outside the positive-Z wall and aim at the room center.
        return orthographicCamera(
            {layout.center.x, center.y, layout.maxZ + 24.0F},
            center, {0.0F, 1.0F, 0.0F}, width, layout.height, aspectRatio);
    case ViewMode::Side:
        // Stand outside the positive-X wall and aim at the room center.
        return orthographicCamera(
            {layout.maxX + 24.0F, center.y, layout.center.z},
            center, {0.0F, 1.0F, 0.0F}, depth, layout.height, aspectRatio);
    case ViewMode::Perspective:
        break;
    }

    return perspectiveCamera();
}

// Where the third-person camera wants to be: behind the player (thirdPersonDistance_), 0.45 m to
// the right (over the shoulder) and 2.25 m up, kept inside the room's walls.
// Spec, Camera: third-person view floats behind / over the shoulder with the upper body visible.
Vec3 NavigationController::desiredThirdPersonEye() const {
    const SceneLayout& layout = sceneLayout();
    const Vec3 horizontalForward = forwardFor(playerYawRadians_, 0.0F);
    // Right is 90 degrees clockwise from forward = (-sin(yaw), 0, -cos(yaw)) when seen from +Y.
    const Vec3 right{std::cos(playerYawRadians_), 0.0F, -std::sin(playerYawRadians_)};
    Vec3 eye = add(add(playerPosition_, scale(horizontalForward, -thirdPersonDistance_)),
                   add(scale(right, 0.45F), {0.0F, 2.25F, 0.0F}));
    eye.x = safeClamp(eye.x, layout.minX + cameraWallMargin, layout.maxX - cameraWallMargin);
    eye.z = safeClamp(eye.z, layout.minZ + cameraWallMargin, layout.maxZ - cameraWallMargin);
    eye.y = std::max(eye.y, layout.center.y + 0.5F);
    return eye;
}

// Jumps the smoothed camera straight to its target (after a cut, so it does not glide across the room).
void NavigationController::snapThirdPersonEye() {
    smoothedThirdPersonEye_ = desiredThirdPersonEye();
}

// The two player cameras. Spec, Camera: first person = the camera is the player's eyes (1.65 m
// up); third person = behind and above the player, looking past their shoulder.
CameraFrame NavigationController::perspectiveCamera() const {
    // Camera direction shares player yaw, so turning also changes movement direction.
    const Vec3 lookDirection = forwardFor(playerYawRadians_, viewPitchRadians_);
    const Vec3 right{std::cos(playerYawRadians_), 0.0F, -std::sin(playerYawRadians_)};
    const Vec3 eyeHeight{0.0F, 1.65F, 0.0F};
    CameraFrame result;
    result.orthographic = false;
    result.verticalFieldOfViewDegrees = 60.0F;

    if (perspectiveStyle_ == PerspectiveStyle::FirstPerson) {
        // Eye-height camera; the target is ahead along the current yaw/pitch direction.
        result.eye = add(playerPosition_, eyeHeight);
        result.target = add(result.eye, scale(lookDirection, 8.0F));
    } else {
        result.eye = smoothedThirdPersonEye_;
        result.target = add(add(playerPosition_, add(scale(right, 0.25F), {0.0F, 1.35F, 0.0F})),
                            scale(lookDirection, 8.0F));
    }
    return result;
}

} // namespace sanctum
