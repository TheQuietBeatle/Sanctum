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
  door, facing west. Library models are listed in `libraryModels()` (`src/SceneModels.cpp`):
  7 unique models placed (hall, medieval window, table candle cluster `candle_light` drawn at 12 table/candelabra/sconce spots, wooden table, magic book set, wall torch, antique chandelier)
  plus Victor von Doom (drawn by the stalker, below), so 8 unique imported models in all, none shared with the Relic
  Room. The wall torch hangs on the west middle pier at about 2 m (its flickering candle light
  sits on the flame); the medieval window (3.6 m tall) is on the east wall at gallery level
  (x 8.66, z 3, sill 5.4 m), and the moonlight comes in through it; the antique chandelier (1.20 m
  wide, bottom 3.80 m up) hangs over the reading table from the nave vault on a thin iron chain,
  gives off a warm flickering candle light and glowing flames (recoloured by L, dimmed/flickering
  and swaying gently about its vault chain point in horror mode), and hides in the Top view.
  **Victor von Doom stalks the Library** (`DoomStalker`, `include/sanctum/DoomStalker.hpp`):
  he is always at one of 8 hand-picked spawn points (`libraryDoomSpawns()`, printed at startup),
  turned to the player and holding up a green halo in his right hand (an emissive sphere, a
  pulsing, rotating additive glow and a flickering green point light). He stays at each point
  for 16 s (extended to quote duration + 0.5 s if longer) or teleports early when approached
  within 2 m or targeted with E (reach 6 m). On each appearance he speaks a 3D positional
  voice line from `assets/audio/doomsquotes` (shuffled without repeats before cycling) over a
  2D looped ticking clock (`assets/audio/ticking clock.mp3`) via `AudioSystem` (`src/AudioSystem.cpp`,
  miniaudio); early teleports fade his audio out over 0.3 s. Each teleport rides a lightning
  strike: he moves during its first flash, with a 0.3 s green light burst and halo flare both
  where he left and where he landed. Points 5-14 m from the player are 8 times likelier than
  the rest, in view or not; never the same point twice running and never within 2 m. Landing
  on screen logs `[Scare] Doom seen at point N`, calls `playSting()` (routed through
  `AudioSystem`) and pulses the screen vignette's edges green for 0.6 s. The vignette (darkened
  edges, strength 0.35) is always on, in both scenes. His blocked circle (r 0.87) and E target
  move with him. F7 makes him teleport now, F8 turns him on and off (stopping his audio). Every
  timing, distance, volume and colour is in `DoomStalkerConfig`.
  **A green lightning storm** (`StormSystem`, `include/sanctum/StormSystem.hpp`) breaks over the
  Library: strikes of its own every 6-15 s, besides the ones carrying Doom's teleports. A strike
  is 2-3 flashes in about 0.4 s (on 60 ms, off 80 ms, on 120 ms, fade). While lit, a green
  directional light (up to 2.5) comes in steeply through the windows of one wall, ambient rises
  to about 0.06, the outside windows and the medieval window glow green-white, the screen edges
  tint faintly and a new jagged bolt (midpoint displacement, 6 levels, 2-3 branches) shows
  behind a window the player is looking towards. Faint rain falls past the windows. The bolt and
  rain are drawn in the perspective views only. `playThunder(delaySeconds)` is called
  0.5-2.5 s after each strike and plays one of four thunder claps, quieter the longer the wait,
  over a steady rain loop (`StormAudio`, `src/StormAudio.cpp`, miniaudio). Both are cut from
  `assets/audio/jci-21-rain-and-thunder-sfx-12820.mp3` and are heard only in the Library. F9 forces a strike. Every value is in `StormConfig`.
  Lighting is dark and horror-like, and every value lives in one `LibraryLighting` struct
  (`src/LibraryLighting.hpp`, mutable at run time as `gLibraryLighting` for horror mode):
  near-black ambient and exponential fog, four flickering candles (reading table, candelabra
  by the west apse column, the entrance pier sconce, the wall torch), one moon beam through the medieval window (45 degrees up from the east, masked to the
  window's opening, landing as a strip on the nave floor south of the table), a 12/18
  degree spotlight on the book set, and a pulsing green `entranceLight` at the east door
  with an emissive doorframe rim and floor mist. Colours there are display sRGB values,
  converted to linear for lighting. Fog is off in the fixed (orthographic) views.
- **Relic Room** (24 m x 30 m, 9 m tall): cave rock walls (`assets/models/cave_entrance_wall_scan` backed by `rocktop` stone quads) under a
  rough cave-rock ceiling; a gothic
  rotunda around the altar and spell circle; a flying spellbook; four picture frames on
  the long walls (the downloaded pillar gateway and three stone arches built in code), each
  showing a photo of another place, like a window of the Sanctum onto another city. The
  photos come from one folder, `assets/portals`: its images (.jpg, .jpeg, .png) sorted
  alphabetically by file name go into frames 1-4 in order (more than 4: the first 4 are used,
  and the startup log lists which). Dropping, removing or renaming images there changes the
  frames on the next run (the folder is read from the source tree, no rebuild or code
  change); a frame left without an image shows a dark grey "location N" placeholder. Images
  larger than 2048 px are halved at load time. Each photo is the only surface in its
  opening and fills all of it, an arch's round top included (the panel is the opening's box,
  1 cm into the frame, and the shader discards what lies outside the arch), 1.5 cm behind the
  frame's front face. It covers the opening without stretching: the overflow is cropped,
  centred, so there are no black bars (`coverPicture()`). The pillar gateway's opening (1.785
  x 4.066 m, floor to lintel) was measured from the model's vertices. The photos are lit like
  any surface plus a glow of their own (`RelicRoomLighting::pictureEmissive` 0.6, still
  fogged), so they read as glowing windows, with a very slow 0.002 UV shimmer; their textures
  use trilinear mipmaps, 16x anisotropic filtering where the driver has it, and clamp to edge
  (`relicRoomPictures()` and `coverPicture()` in `src/SceneModels.cpp`). Only real downloaded
  models are placed: `relicRoomModels()` lists 7 (pillar frame, spell circle, rotunda,
  spellbook, the stone column altar, the carved wooden ceiling and the treasure chest) plus `cave_entrance_wall_scan` drawn on all 4 walls (8 unique imported models).
  The treasure chest (`0.95 m` wide) stands on the floor near the east wall facing `-X` into the room
  with its own blocked box in `makeRelicRoomLayout()`, and acts as the Relic Room's fifth `E`
  interaction (`InteractionId::RelicChest`): on `E`, its separate `Lid` node opens around its
  hinge, a green-gold glow (pure green in horror mode) and short-lived point light rise from inside,
  and the chest scales up slightly before everything resets cleanly. The altar in the middle
  (blocked circle r 1.0) is the stone column with its shaft cut out, not scaled
  (`scene_altar.gltf`: base and capital keep their shape), 1.12 m tall and 1.0 m wide; it
  replaces the old code-built pedestal. The carved ceiling is the wooden dome scan (gltfpack-
  simplified to 126k triangles) hung carved face down under the 9 m ceiling, turned -25.5
  degrees so its carving is square with the room, the dragon medallion over the altar. The
  rotunda has no dome of its own (it is an open ring of arches, 6 m tall), so the panel
  hangs above it (flattened vertically, lowest point 7.6 m), set into the cave rock like an
  old shrine's ceiling embedded in the cave. Only its clean 11.6 m carved square is drawn
  (the model shader discards the scan's ragged edges outside a world box), and the rock
  comes down to 7.7 m just inside that cut edge, overlapping it.
  The cave ceiling (`src/CaveCeiling.cpp`, `relicCaveCeiling()`) is built in code: a grid over
  the whole room, one vertex per 0.25 m (97 x 121), pushed down by layered value noise
  (lumps up to 0.85 m about 4 m across, bumps of 0.1 m) with smooth normals recomputed after
  the displacement; the rocktop textures (no height map in the set) tile once per 2 m with
  their normal map on top. The noise fades out at the walls and the vault dips 0.6 m towards
  them, so the rock meets every wall at 8.4 m (above the clerestory windows' tops at 8.2 m)
  and rises to about 9 m in the middle; around the carved panel it funnels down to the lip.
  Thirteen code-built stalactites (0.35-1.2 m, same rock texture) hang along the walls, off
  the walking routes; the lowest tip is 7.1 m up. The rock is lit only by the existing
  candles, spotlight and the altar uplight (nothing new), and the fog swallows its far
  parts. The cave and the carved panel are hidden in the Top view.
  Lighting matches the Library's horror mood, with every value in one `RelicRoomLighting`
  struct (`src/RelicRoomLighting.hpp`, mutable at run time as `gRelicRoomLighting`): ambient
  0.008, fog (0.01, 0.01, 0.015) with exponential density 0.07, pale moonlight (0.45, 0.55,
  0.9) x 0.25 through the four east clerestory windows only (strips on the floor and the
  window reveals), four warm flickering candles (1.0, 0.55, 0.2; attenuation 1.0 / 0.7 /
  1.8) in the west niche, beside the altar, by the Location 4 frame and by the spellbook, a
  12/18 degree spotlight down onto the altar, the brightest spot in the room, and a faint warm
  uplight just above the altar (intensity 0.2, attenuation 1 / 0 / 0.012) so the carved
  ceiling is only just readable from below. Same gamma and `[` / `]` exposure as the Library; fog is off in the fixed views.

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
the scene models (`playerModelPath` in `SceneModels.hpp`).
The Library candle props and the Relic Room furniture are still simple boxes and spheres.

Gameplay sound effects in `assets/audio/sfx/` are wired through `AudioSystem` (`src/AudioSystem.cpp`,
miniaudio) with volumes in `AudioSfxConfig`: `footsteps.mp3` loops only while walking with WASD
(stopping immediately on key release and suppressed during interaction close-ups), `interact.mp3`
plays on `E` interactions, `scene_switch.mp3` plays once per scene switch (Tab or room buttons),
and `boundary_hit.mp3` plays once per boundary or obstacle contact.

Dependencies: GLFW 3.4, GLM 1.0.1, Assimp 5.4.3 (OBJ, FBX and glTF importers only) and
miniaudio 0.11.22 are downloaded by CMake on the first configure (needs internet once). glad and stb are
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
| Tab or room buttons | Switch between Library and Relic Room (at any time, including during an E interaction) |
| E | Interact with the closest target in range and in view (Library: Magic book set, Wall torch, Table candle, Wooden reading table, plus Victor von Doom in horror mode; Relic Room: Stone column altar and relic, Spell circle, Flying spellbook, Pillar portal frame, Treasure chest) |
| H | Toggle Horror / Doom stalker mode (camera shake, dimming/flicker, autonomous object drift, Victor von Doom & lightning storm in the Library) |
| L | Toggle candle light colour palette (warm orange / pale blue) |
| F7 / F8 / F9 | Debug: Doom teleports now / the Doom stalker on or off / lightning strikes now (Library) |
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
