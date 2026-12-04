# Sanctum navigation module

This clean project implements Person 1's navigation and view-control portion for
the Library and Relic Room. The controller is independent of GLFW/GLM so it can
be unit-tested now and connected to those libraries by the application layer.

It also includes a runnable OpenGL 3.3 demo (GLFW + glad + GLM). The rooms are
built from placeholder boxes and spheres with simple lighting, and the floor
uses the PBR maps in `assets/textures/floor` (diffuse, normal, roughness) loaded
with `sanctum::loadTexture` (`src/Texture.cpp`, stb_image). It is not a
replacement for the final 3D models.

Dependencies: GLFW 3.4 and GLM 1.0.1 are downloaded by CMake on the first
configure (needs internet once). glad and stb are vendored in `third_party/`.
Configure with `-DSANCTUM_BUILD_DEMO=OFF` to build only the library and tests.

## Controls

| Input | Action |
| --- | --- |
| W / A / S / D | Move the player (held movement is elapsed-time based) |
| Arrow keys or Right-mouse hold | Left / Right (or mouse X) turn in all views; Up / Down (or mouse Y) look in Perspective mode (cursor hidden while held) |
| Scroll wheel | Zoom third-person camera distance (2.0–5.0 m) |
| 1 / 2 / 3 / 4 or F1 / F2 / F3 / F4 | Top / Front / Side / Perspective |
| 4, F4, or Perspective button | Enter Perspective; activate again to toggle first-/third-person |
| Tab or room buttons | Switch between Library and Relic Room |
| N | Return to normal third-person navigation; Esc closes the demo |

Fixed cameras use the active scene's bounds and frame its full width/depth or
width/height. The player remains movable in all four views. Perspective is
player-following; first person places the camera at eye height and third person
places it behind the player's shoulder.

## Hooking up the application

1. Translate GLFW key press/release events to `sanctum::Key` and call
   `NavigationController::onKey(key, isDown)`. Forward right-mouse capture state
   via `onMouseLook(active)`, cursor deltas via `onMouseMove(dx, dy)`, and
   scroll offsets via `onScroll(dy)`. Map `GLFW_KEY_1..GLFW_KEY_4` (and
   `GLFW_KEY_F1..GLFW_KEY_F4`) to `Top`, `Front`, `Side`, and `Perspective`,
   and map `GLFW_KEY_TAB` to `ToggleScene`. Call `update(deltaSeconds)` once per
   frame, using elapsed seconds.
2. Use `playerPosition()` and `playerYawRadians()` for the player transform.
   The renderer builds its view/projection matrices from `camera(aspectRatio)`.
3. Implement `OverlayCanvas` with the renderer's 2D drawing methods. Call
   `ViewOverlay::draw(canvas, windowWidth, navigation.view())` after the 3D
   scene. On a pointer click, call `ViewOverlay::handleClick(navigation, x, y,
   windowWidth)` to hit-test and activate a view.
4. An interaction can temporarily call `setCameraOverride(cameraFrame)`;
   call `returnToNavigation()` when it is finished.

The UI expects logical-pixel coordinates with a top-left origin, which is what
`glfwGetCursorPos` already returns (see `onMouseButton` in the demo).

## Build and test

```powershell
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

In Visual Studio, open the `Sanctum` folder, pick `sanctum_navigation_demo.exe`
as the startup item and press Play. From the command line, after building:

```powershell
.\build\sanctum_navigation_demo.exe
```
