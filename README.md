# Sanctum navigation module

This clean project implements Person 1's navigation and view-control portion for
the Library and Relic Room. The controller is independent of GLFW/GLM so it can
be unit-tested now and connected to those libraries by the application layer.

It also includes a runnable OpenGL 3.3 demo (GLFW + glad + GLM). The floor uses
the PBR maps in `assets/textures/floor` (diffuse, normal, roughness) loaded with
`sanctum::loadTexture` (`src/Texture.cpp`, stb_image). The models in
`assets/models` are loaded by `sanctum::loadModel` (`src/Model.cpp`, Assimp) and
placed by their measured bounding boxes:

- **Library** (23.3 m wide, 50.1 m long, 15.6 m tall): the imported gothic library hall
  (`assets/models/library`, scaled 5.2x by `libraryHallScale` so the aisles under the
  galleries have a 4 m ceiling, stretched 2.0x along Z by `libraryHallStretchZ`, centred
  on the origin). A wooden reading table (`assets/models/wooden_table`, scaled to 0.78 m)
  stands on the rug in the nave with the magic book set (`assets/models/magic_book_set`, real
  size, turned 20 degrees) resting on its top; the demo checks at startup that the set's base
  is at the tabletop within 1 mm, and E near the table logs `magic_book_set` (placeholder for
  the book animation). Its walk limits, eight piers, two columns and the table were measured
  from the models (see
  `makeLibraryLayout()` in `src/NavigationController.cpp`). The Top, Front and Side views
  cut the hall open with a plane (ceiling, +Z wall, +X wall). The player starts by the east
  door, facing west. Library models are listed in `libraryModels()` (`src/PortalScene.cpp`):
  3 unique models placed (hall, wooden table, magic book set), none shared with the Relic
  Room; the medieval window is reserved but not placed (the hall has its own windows), and
  nothing is missing.
  Lighting is dark and horror-like, and every value lives in one `LibraryLighting` struct
  (`src/LibraryLighting.hpp`, mutable at run time as `gLibraryLighting` for horror mode):
  near-black ambient and exponential fog, four flickering candles (reading table, candelabra
  by the west apse column, two pier sconces), one masked moon beam across the nave, a 12/18
  degree spotlight on the book set, and a pulsing green `entranceLight` at the east door
  with an emissive doorframe rim and floor mist. Colours there are display sRGB values,
  converted to linear for lighting. Fog is off in the fixed (orthographic) views.
- **Relic Room** (24 m x 30 m, 9 m tall): stone walls built in code (`src/RoomBuilder.cpp`)
  with burial niches, clerestory windows onto a night sky and an entrance recess; a gothic
  rotunda around the relic pedestal and spell circle; four portals to placeholder worlds;
  a flying spellbook. Models that are not on disk yet are drawn as magenta stand-ins
  (see `relicRoomModels()` in `src/PortalScene.cpp`).

Model textures larger than 2048 px are halved at load time to save GPU memory.
The player is Doctor Strange (`assets/models/doctor_strangetexturedrigged`, rigged glTF,
195-bone 3ds Max Biped, no animations of its own), skinned on the GPU (`loadModel(..., keepSkin)`
keeps bone ids/weights, bones and the node tree; `skinnedModelVertexShader` applies up to 200
bone matrices). Other skinned models (the flying spellbook) are still posed on the CPU at load.
He is scaled to 1.85 m with his feet at y = 0, turned 90 degrees so that yaw 0 faces -Z, and
follows the player's position and yaw in every scene and view (hidden in first person).
`src/Animator.cpp` poses him procedurally each frame (`PlayerRig`), driven by his actual speed
(eased, 0 standing .. 1 at 3 m/s): a walk cycle at 1.6 steps per second (thighs +-28 degrees,
knees bending on the back swing, arms +-18 degrees against the legs, elbows 15 degrees, hips and
shoulders twisting +-4 degrees against each other) and, when standing, slow breathing (spine
+-1.5 degrees at 0.25 Hz); arms hang 10 degrees closer to the body than the A-pose. The lowest
heel or toe is kept on the floor, which gives the walk bounce (up to about 7 cm, twice per
stride). Each limb's rotation axis is worked out from its rest orientation. He is not one of
the scene models (`playerModelPath` in `PortalScene.hpp`).
The Library candle props and the Relic Room furniture are still simple boxes and spheres.

Dependencies: GLFW 3.4, GLM 1.0.1 and Assimp 5.4.3 (OBJ, FBX and glTF importers only)
are downloaded by CMake on the first configure (needs internet once). glad and stb are
vendored in `third_party/`.
Configure with `-DSANCTUM_BUILD_DEMO=OFF` to build only the library and tests.

## Controls

| Input | Action |
| --- | --- |
| W / A / S / D | Move the player (held movement is elapsed-time based) |
| Arrow keys or Right-mouse hold | Left / Right (or mouse X) turn in all views; Up / Down (or mouse Y) look in Perspective mode (cursor hidden while held) |
| Scroll wheel | Zoom third-person camera distance (2.0–5.0 m) |
| 1 / 2 / 3 / 4 or F1 / F2 / F3 / F4 | Top / Front / Side / Perspective |
| 4, F4, or Perspective button | Enter Perspective; activate again to toggle first-/third-person |
| Tab or room buttons | Switch between Library and Relic Room (not available inside a portal world) |
| E | Interact with the closest target in range and in view: enter a portal, use the return portal, or touch the spellbook |
| N | Return to normal third-person navigation; Esc closes the demo |
| [ and ] | Lower / raise exposure (default 1.00, shown in the status line) |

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

## Credits

Model and texture credits are listed in [assets/CREDITS.md](assets/CREDITS.md).
