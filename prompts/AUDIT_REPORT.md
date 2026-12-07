# AUDIT REPORT — Sanctum vs DMET 502 Project 2 spec

Repo: `TheQuietBeatle/Sanctum`, `main` at `8be75aa` (2026-12-07 21:17 +0200, includes Sara's Person 3 commit `65d97cc` and the later fixes). Read-only clone; requirement IDs are from `REQUIREMENTS.md`.
Line numbers refer to that commit. `Demo` = `src/NavigationDemoGL.cpp`, `Nav` = `src/NavigationController.cpp`.

What I ran: an out-of-tree build of the library and tests (`cmake -S . -B /tmp/sanctum-build -DSANCTUM_BUILD_DEMO=OFF`, g++ on Linux, no downloads) and `ctest`: **1/1 test target passed, no compiler warnings**. I did **not** build the OpenGL demo: it downloads GLFW, GLM, Assimp and miniaudio on first configure, which counts as installing dependencies, and it needs a GL display. So all runtime behaviour is marked Unverified where code alone cannot prove it. `git status --porcelain` on the clone was empty after the build (no file changed).

## 1. Summary

| Status | Count |
|---|---|
| Done | 63 |
| Partial | 5 |
| Wrong | 2 |
| Missing | 0 |
| Unverified | 27 (19 of them are video/submission items that live outside the repo) |
| **Total** | **97** |

### Top 10 highest-risk gaps

| # | ID | Gap | Why it matters |
|---|---|---|---|
| 1 | R11 | **Wrong:** the Library's `candle_light` model is also drawn 7 times in the Relic Room (`Demo:1855-1875`, using `models.libraryModels[candleClusterIndex]`). | The spec says no model may be repeated between scenes. The unit test only checks the two model tables (`tests/NavigationControllerTests.cpp:592-593`), so it passes while the rule is broken. |
| 2 | R09 | **Partial:** the Library has 6 distinct imported models (hall, table candle, wooden table, magic book set, wall torch, plus Doom), not 8. The test even pins it at 5 + Doom (`tests:618`). The medieval window was removed (`tests:595-597`). | Hard minimum of 8 per scene. Two more unique, textured models are needed. |
| 3 | R10 | **Partial:** the Relic Room has 7 distinct imported models (pillar frame, spell circle, rotunda, flying spellbook, stone column altar, carved ceiling, cave wall scan) (`SceneModels.cpp:16-49`, `Demo:1261`). | One more is needed, and two more if the candle model is taken out (R11). |
| 4 | R12 | **Unverified (depends on OQ-1):** the same model is drawn many times inside one scene: 12 `candle_light` copies in the Library (`Demo:1479-1495, 2140-2149`), 7 in the Relic Room, and the cave wall scan on 4 walls (`Demo:1904-1916`). | Under the strict reading this is a second rule break. Ask the instructor. |
| 5 | R76 / R95 | **Unverified:** the full OpenGL demo was not compiled here, and the zip rule (only .h/.cpp) would drop `CMakeLists.txt`. | A compile error means a zero. Build from a fresh clone on a clean Windows machine before submitting, and settle OQ-7. |
| 6 | R74 | **Unverified / process risk:** the spec says "AI is strictly not allowed", but the repo commits AI prompt files (`prompts/*.md`, `audit.md`), and a team note says AI use was allowed. | Academic-integrity risk; a decision for the team (OQ-6). At minimum, these files should not be in the submitted zip. |
| 7 | R03 | **Partial:** imported models are textured (`Model.cpp:89`), but some visible scene objects are code-built with flat colours: iron candle stands and candelabras (`Demo:1633-1648, 1835-1844`), the green relic gem shown in the altar interaction (`Demo:1845-1851`) and the flying book in the book-set interaction (`Demo:1671-1691`). | "Flat colors alone do not meet this requirement." The two interaction props are the most visible. |
| 8 | R38 | **Partial:** Tab and the room buttons are ignored while an interaction close-up runs (about 4.3 s) (`Nav:312-314`, `Demo:3733-3735`). | Spec says switching works "at any time" (OQ-4). |
| 9 | R70 | **Partial (bonus):** 4 distinct sounds (Doom voice lines, ticking clock, thunder, rain), and all of them only play in horror mode. There are no footstep, interaction, boundary, view or scene-switch sounds; `hitBoundaryThisFrame()` is never used by the demo. | Bonus needs 5 different sound effects. |
| 10 | R77–R86 | **Unverified:** the video (2–5 min, voiceover, fixed opening sequence, thank-you) is not in the repo. | Must-have deliverable with a fixed order; deadline Sat Dec 12, 11:59 PM. |

**Correction (19:50):** R62 is Wrong, not Done: the Relic Room has no active directional light (`src/RelicRoomLighting.hpp:37`). Spotted by the terminal agent's review. It ranks with R11 at the top.

Also worth knowing (not in the top 10): R60 lighting visibility is unverified in very dark scenes (Relic ambient 0.008); the README is out of date (it says the medieval window is placed and lists only 3 E targets; controls table omits H and L).

## 2. Full traceability table

Effort: S = under an hour, M = a few hours, L = a day or more.

| ID | Requirement | Status | Evidence (file:line) | Gap / what's needed | Effort |
|---|---|---|---|---|---|
| R01 | World built from imported models | Done | `SceneModels.cpp:16-49, 52-74`; loaded once in `Demo:1243-1261` | — | — |
| R02 | Models loaded from external files | Done | Assimp `importer.ReadFile` in `Model.cpp:381-387`; glTF files under `assets/models/*/scene.gltf` | glTF, not .obj/.fbx; the spec says "such as", so this is fine. | — |
| R03 | Every model textured | Partial | Imported: `Model.cpp:89` (base colour map), `Demo:406` samples it. Flat-colour code-built props: `Demo:1633-1648` (candelabras, brackets), `Demo:1835-1844` (Relic candle stands), `Demo:1845-1851` (relic gem), `Demo:1682-1690` (rising book), `Demo:1654` (door rim) | Texture the code-built props, or swap them for textured imported models. Check at run time that every imported mesh actually shows a texture (`magic_ring_-_green` has a single texture file). | M |
| R04 | Own model matrix (T, R, S) per model | Done | `standModel` `Demo:1415-1424`, `centerModel` `Demo:1428-1436`, `placeSlot` `Demo:1969-2037` | — | — |
| R05 | Ground surface | Done | Relic: textured floor `Demo:3547` (`FloorRenderer` `Demo:1068`); Library: the hall model's own nave floor (`SceneModels.cpp:47-52`) | — | — |
| R06 | Scene boundaries | Done | Walk limits `Nav:46-53` (Library), `Nav:84-88` (Relic); clamp `Nav:605-657`; tests `tests:270-285` | — | — |
| R07 | Two different scenes | Done | `SceneId` `include/sanctum/NavigationController.hpp:19-22`; two layouts `Nav:25-104` | — | — |
| R08 | One theme | Done | Doctor Strange's Sanctum: HUD title `Demo:3382`, README | — | — |
| R09 | Library ≥ 8 imported models | Partial | `SceneModels.cpp:52-74` (5 entries) + Doom `include/sanctum/DoomStalker.hpp:14`; test pins 5 `tests:618` | Add at least 2 more unique, textured, sensibly placed models (more if OQ-2 excludes the hall or Doom). Update the test count. | M |
| R10 | Relic Room ≥ 8 imported models | Partial | `SceneModels.cpp:16-49` (6) + cave wall `SceneModels.hpp:73`, `Demo:1261`; test pins 6 `tests:638` | Add at least 1 more unique model (2 if the candle model is removed for R11). | M |
| R11 | No model shared between scenes | Wrong | Spec: "No repeated models are allowed between scenes". Code: `Demo:1855-1875` draws the Library's `candle_light` (`SceneModels.cpp:59`) at 7 Relic Room stands; commit `4c87584` "Use candle_light model in Relic Room". | Use a different candle model in the Relic Room (it would also count towards R10), or go back to code-built candles there. Extend the test to cover models drawn outside the tables. | S |
| R12 | No model repeated within a scene | Unverified | 12 candle copies `Demo:1479-1495, 2140-2149`; 7 Relic copies `Demo:1861-1875`; cave wall ×4 `Demo:1904-1916` | Depends on OQ-1. Under the strict reading, use one copy per scene. | M |
| R13 | Scenes look realistic | Unverified | Placement is measured and documented (`SceneModels.cpp`, README), but realism is visual | Manual test MT-13 | — |
| R14 | Player model | Done | Doctor Strange `SceneModels.hpp:31-33`; drawn `Demo:3201-3221`; walk/idle `src/Animator.cpp` | — | — |
| R15 | Keyboard-only navigation | Done | `Demo:3613-3686` (all movement, look, views, scenes, E, H on keys) | — | — |
| R16 | W/S forward/back | Done | `Demo:3619, 3621`; `Nav:396-411` | — | — |
| R17 | A/D left/right | Done | `Demo:3620, 3622`; `Nav:398-411` | — | — |
| R18 | Arrows turn view | Done | `Demo:3623-3626`; yaw `Nav:376-379`, pitch `Nav:381-387` | Up/Down only pitch in Perspective (OQ-10). | — |
| R19 | E interacts with nearest | Done | `Demo:3643, 3169-3172`; closest target `src/Interactable.cpp:48-62` | — | — |
| R20 | Time-based movement | Done | `Nav:408` (speed × deltaSeconds), dt clamp `Nav:15, 371`; frame-rate test `tests:76-94` (passed) | — | — |
| R21 | [implicit] Boundaries in every view | Done | Movement and clamp do not depend on `view_` (`Nav:395-412`) | — | — |
| R22 | Four interactive imported models | Done | Library 4 + Relic 4 targets `Demo:2624-2631` | Per-scene reading (OQ-3). | — |
| R23 | [implicit] Library has 4 | Done | Book set, wall torch, table candle, reading table `Demo:2624-2627` (Doom is a 5th, horror-only, `Demo:2618-2623`) | — | — |
| R24 | [implicit] Relic Room has 4 | Done | Altar, spell circle, flying spellbook, pillar frame `Demo:2628-2631` | — | — |
| R25 | Only when close | Done | `canInteract` `src/Interactable.cpp:29-32` | — | — |
| R26 | Own distance per object | Done | `InteractionConfig.hpp:59-80` (2.0–3.5 m), passed in `Demo:2608-2612` | — | — |
| R27 | Own viewing angle per object | Done | Same config (30°/45°); angle test `src/Interactable.cpp:16-27`; tests `tests:391-397` | — | — |
| R28 | Designated key | Done | E `Demo:3643` | — | — |
| R29 | Out of range does nothing | Done | `interact` returns false `src/Interactable.cpp:64-74`; tests `tests:392, 395-396, 411-412` | — | — |
| R30 | Object visibly responds | Done | Transforms `Demo:1984-2016`; tints/glow `Demo:2120-2153, 2176-2193`; light changes `Demo:2707-2726` | The visual strength is checked in MT-30 in section 6. | — |
| R31 | Multiple animation types | Done | Per object rise/rotation/scale/glow `InteractionConfig.hpp:68-79`; applied `Demo:1992-2015, 2031-2034` | Note: the altar model itself only changes colour (`Demo:1995-2000`); its translation/rotation/scale is on a code-built gem. | — |
| R32 | Own camera preset per object | Done | `InteractionCameraPreset` per object `InteractionConfig.hpp:20-41, 68-79`; `Demo:2556-2572` | — | — |
| R33 | Camera moves to preset | Done | `startInteraction` `Demo:2589-2601`; blend in `Demo:2654-2657` | — | — |
| R34 | Object fills most of view | Unverified | Distance from bounds and FOV with `targetCoverage` 0.72 `InteractionConfig.hpp:22-41` | Bounds are hand-entered; check each of the 8 visually (MT-34). | — |
| R35 | Camera returns to navigation | Done | `Demo:2658-2673` (blend back, then override cleared and saved view restored) | — | — |
| R36 | Object resets | Done | Effects scale with `interactionEnvelope()` = sin(πu), 0 at the end (`Demo:1932-1938`); `gActiveInteraction = -1` `Demo:2671` | Minor: the torch stays about 17% shrunk during the 0.42 s camera return, then snaps back (`Demo:2008-2010`). In horror mode a drifting object goes back to drifting (OQ-9). | S |
| R96 | [implicit] Objects reachable | Done | Checked against limits: Relic frame at x −10.23 vs walk limit −9.0 (1.23 m < 3.5 m range); torch on the pier face reachable from x −5.99 (`Nav:44, 62-63`, `SceneModels.cpp:92-106`) | — | — |
| R37 | Keypress switches scenes | Done | Tab `Demo:3641` → `Nav:461-464`; room buttons `Demo:3751-3756` | — | — |
| R38 | Switch at any time | Partial | Ignored during an interaction override: `Nav:312-314`, `Demo:3733-3735` | Decide OQ-4. If "always", cancel the interaction and switch. | S |
| R39 | Free choice, any order | Done | `selectScene` `Nav:443-459`; tests `tests:115-152` | — | — |
| R40 | No restart | Done | Everything loaded once at startup `Demo:3854-3869`; switch only swaps state | — | — |
| R41 | [implicit] Valid placement after switch | Done | Saved per-scene position/yaw and clamp `Nav:450-458` | — | — |
| R42 | Camera attached to player | Done | `perspectiveCamera` follows player `Nav:714-733` | — | — |
| R43 | First person | Done | Eye at +1.65 m `Nav:718-726`; player hidden `Demo:3507-3508` | — | — |
| R44 | Third person, upper body visible | Unverified | Eye 3.2 m back, 0.45 m right, 2.25 m up `Nav:697-708`, target over shoulder `Nav:727-731` | Visual check MT-44 (and camera clipping into Library bookcases, AP-16). | — |
| R45 | Four on-screen buttons | Done | `ViewOverlay.cpp:17-23, 53-61`; drawn `Demo:3399-3400` | — | — |
| R46 | Buttons pressable by keys | Done | 1–4 and F1–F4 `Demo:3633-3640`; mouse `Demo:3748` | — | — |
| R47 | Top view | Done | `Nav:674-679` (eye 28 m above, up = −Z) | — | — |
| R48 | Front view | Done | `Nav:680-684` | — | — |
| R49 | Side view | Done | `Nav:685-689` | — | — |
| R50 | Perspective toggles 1st/3rd | Done | `Nav:432-439`; tests `tests:1216-1221, 1285-1286` | — | — |
| R51 | Each view frames whole scene | Unverified | Ortho fit with 1.12 margin `Nav:174-191`; cutaway planes `Demo:2083-2088` | Visual check MT-51 in both scenes and after resizing. | — |
| R52 | Return to normal navigation | Done | N `Demo:3642` → `Nav:504-510`; also the Perspective button | — | — |
| R53 | Move normally in every view | Done | Movement path ignores the view `Nav:395-412` | — | — |
| R54 | [implicit] Player visible in fixed views | Done | `showPlayer` true outside first person `Demo:3507-3508`; cut planes sit outside the walk limits `Demo:2085-2086` | — | — |
| R55 | ≥ 3 lights of different types | Done | Shader has directional, 8 point, 1 spot `Demo:127-235` | — | — |
| R56 | Directional | Done | Library moon `Demo:1554-1561`; green lightning light `Demo:1592-1620` | Library only; see R62 for the Relic Room. | — |
| R57 | Point | Done | Candles `Demo:1505-1548`, `Demo:1792-1803`; shader `Demo:222-226` | — | — |
| R58 | Spotlight | Done | `Demo:1562-1567`, `Demo:1821-1826`; shader cone `Demo:227-233` | — | — |
| R59 | Lighting in shaders | Done | `lightingGlsl` `Demo:127-248` used by all lit fragment shaders `Demo:445-447` | — | — |
| R60 | Each light clearly visible | Unverified | Relic ambient 0.008, fog 0.07 (`src/RelicRoomLighting.hpp`); moon is masked to window openings `Demo:171-187` | Check each light's pool on textured models in both scenes (MT-60). | — |
| R61 | Light changes by key or automatically | Done | L key palette `Demo:3672-3676` → `Demo:2683-2694`; automatic moon drift, spot sweep, cone pulse `Demo:2696-2705`; candle flicker `Demo:1454` | — | — |
| R62 | [implicit] All 3 types in both scenes | Wrong | Spec p3: "at least 3 light sources, each of a different type." Code: the Relic Room moon is switched off, `src/RelicRoomLighting.hpp:37` `enabled{false}` (since the cave walls replaced the windowed walls), so `Demo:1811` sends a zero sun colour; the lightning light only runs in the Library (`Demo:2861-2865`). The Relic Room has point lights and a spotlight but no directional light. | Turn on a directional light in the Relic Room (for example faint moonlight through a gap in the cave ceiling, or unmasked dim moonlight) and make it visibly light textured surfaces. | S |
| R63 | Horror toggle key | Done | H `Demo:3669-3671` → `setHorrorEnabled` `Demo:2902-2926` | — | — |
| R64 | Works in any scene | Done | Horror branch is scene-independent `Demo:2728-2758` | Doom and the storm only appear in the Library (`Demo:2847-2865`); the Relic Room gets shake, flicker and drift. | — |
| R65 | At any point | Done | H is never gated (`Demo:3669-3671`) | — | — |
| R66 | Camera movement | Done | Shake `Demo:2747-2752`; applied `Nav:569-589` | — | — |
| R67 | Light effects and animation | Done | Dimming and flicker of ambient, candles, moon, spot, pictures `Demo:2729-2742` | — | — |
| R68 | Objects animate on their own | Done | Drift/tilt of book set, flying book, table, pillar frame `Demo:2018-2025` | — | — |
| R69 | [implicit] Toggle off restores | Done | `Demo:2909-2921` | — | — |
| R97 | [implicit] No key clash | Done | H is used once in `Demo:3618-3685`; HUD lists it `Demo:3453` | — | — |
| R70 | Five sound effects (bonus) | Partial | Voice lines + clock `Demo:3869`, `src/AudioSystem.hpp:36-46`; rain + thunder from one file `Demo:3868`, `Demo:1581-1586` | One more distinct effect is needed, and some sound outside horror mode helps the video (footsteps, interaction, boundary hit via `hitBoundaryThisFrame()`, scene switch). | M |
| R71 | [implicit] Audio failures don't crash | Done | Warnings and skips `src/AudioSystem.cpp:162-199`; no-op wrapper `src/StormAudio.hpp:4` | — | — |
| R72 | OpenGL 3.3 core | Done | `Demo:3814-3817`; every shader is `#version 330 core` (`Demo:251-705`) | — | — |
| R73 | Own shaders | Done | `compileShader`/`linkProgram` `Demo:708-743` with the team's sources | — | — |
| R74 | No AI | Unverified | Process item. Repo contains `prompts/PERSON3_HANDOFF.md`, `prompts/doom-audio.md`, `prompts/storm-and-doom-teleport.md`, `audit.md` | Team decision (OQ-6). Keep these out of the zip at minimum. | — |
| R75 | Extra libraries allowed | Done | GLFW, GLM, Assimp, miniaudio `CMakeLists.txt:38-70` | — | — |
| R76 | Compiles without errors | Unverified | Library and tests compiled with no warnings and ctest passed (this audit). Demo not built. | Clean-clone build of `sanctum_navigation_demo` in Visual Studio x64 (MT-76). | — |
| R77 | Video 2–5 min | Unverified | Not in repo | MT-77 | — |
| R78 | Voiceover: description | Unverified | Not in repo | MT-77 | — |
| R79 | Voiceover: aim | Unverified | Not in repo | MT-77 | — |
| R80 | Voiceover: how to play | Unverified | Not in repo | MT-77 | — |
| R81 | Opens with uni name and logo | Unverified | Not in repo | MT-77 | — |
| R82 | Course and semester | Unverified | Not in repo | MT-77 | — |
| R83 | Project name | Unverified | Not in repo | MT-77 | — |
| R84 | Students' names | Unverified | Not in repo | MT-77 | — |
| R85 | Rest of content | Unverified | Not in repo | MT-77 | — |
| R86 | Thank you | Unverified | Not in repo | MT-77 | — |
| R87 | Publishable quality | Unverified | HUD still says "PERSON 1 / VIEW + SCENE NAVIGATION DEMO" `Demo:3384` and the window title says "Navigation Demo" `Demo:3820`; both will show in the recording | Consider renaming before recording. | S |
| R88 | Submit via form | Unverified | Process | MT-88 | — |
| R89 | Zip of sources only | Unverified | Repo also holds `assets/`, `prompts/`, `audit.md`, README | Build the zip from source files only (and see OQ-7). | — |
| R90 | Upload to drive | Unverified | Process | MT-88 | — |
| R91 | Zip naming | Unverified | Process | MT-88 | — |
| R92 | Video as separate link | Unverified | Process | MT-88 | — |
| R93 | Grant drive access | Unverified | Process | MT-88 | — |
| R94 | Deadline Dec 12, 11:59 PM | Unverified | Process; team handoff targets merge by Dec 9, video by Dec 11 | — | — |
| R95 | [implicit] Zip alone compiles | Unverified | Sources need `CMakeLists.txt` and `third_party/glad/src/gl.c` to build | MT-76 from the unzipped submission, not the repo. | — |

## 3. `audit prompts.md` check results

No file named `audit prompts.md` exists in the repo or in the project folder. The closest match is **`audit.md`** in the repo root: a code-review prompt for **Person 1's part** (view buttons, fixed cameras, perspective toggle, return key, boundaries, scene switching, bonus sound, code quality). I treated it as the extra-check file and ran every check against current `main`.

Conflicts with the hard rules: `audit.md` asks for "the exact code fix as a minimal diff" and a MERGE verdict. The hard rules forbid fixing, so below I name what would need to change but write no diffs. Person 1's work is already merged into `main`, so the verdict is given for information only.

| ID | Check (from `audit.md`) | Result | Evidence | Note |
|---|---|---|---|---|
| AP-1 | A: compiles on a clean clone with README/CMake steps | Unverified (partial pass) | Library + tests built, 0 warnings, ctest passed | Demo not built here (dependency downloads + GL). |
| AP-2 | A: new files in CMakeLists, no absolute paths | Pass | All 14 `.cpp` files listed `CMakeLists.txt:5-13, 75-83`; no `C:\`/`F:\` paths in `src`, `include` | `SANCTUM_SOURCE_ASSETS_DIR` is built from `CMAKE_CURRENT_SOURCE_DIR` (fine). |
| AP-3 | A: no duplicate STB/miniaudio implementation macros | Pass | `STB_IMAGE_IMPLEMENTATION` only `src/Texture.cpp:3`; `MINIAUDIO_IMPLEMENTATION` only `src/StormAudio.cpp:2` | — |
| AP-4 | A: uses shared Input/Shader/Camera/Scene classes | Partial | No separate Shader/Camera/Scene classes; most rendering lives in the 3,895-line `Demo` file | Not a spec item; a viva/explainability risk. |
| AP-5 | B: exactly 4 labelled buttons, visible in every view and scene | Pass | `ViewOverlay.cpp:17-23`; drawn every frame `Demo:3399-3400` | — |
| AP-6 | B: separate 2D pass, depth off, blend set and restored | Pass | `Demo:3577-3591` | — |
| AP-7 | B: correct after resize | Pass (code) / Unverified (visual) | `Demo:3782-3792`; layout from window size each frame `Demo:3490-3496` | MT-AP7. |
| AP-8 | B: shaders + VAO, VAO created once | Pass | HUD VAO/VBO generated in `init` (`Demo:3251-3255`); per-frame `glBufferData` only | — |
| AP-9 | B: active view highlighted | Pass | `ViewOverlay.cpp:56-57` | — |
| AP-10 | B: edge-triggered keys; HiDPI-safe clicks | Pass | `GLFW_REPEAT` ignored `Demo:3614-3616`; `Nav:290-295`; logical coordinates `Demo:3738-3748` | — |
| AP-11 | C: correct lookAt, Top view not degenerate | Pass | Top up = (0,0,−1) `Nav:679` | — |
| AP-12 | C: whole scene framed, near/far cover it | Pass (far plane) / Unverified (framing) | far 200 m `Demo:940-943` vs Library Front eye at z ≈ 49 m and 50 m depth | MT-51. |
| AP-13 | C: per-scene camera positions | Pass | `fixedCamera` uses `sceneLayout()` `Nav:666-689` | — |
| AP-14 | C: player visible and movable in fixed views, movement relative to player facing | Pass | `Demo:3507`; `Nav:403-411` | — |
| AP-15 | D: first person at ~1.7 m, pitch clamped, model hidden | Pass | 1.65 m `Nav:718`; ±85° `Nav:13`; hidden `Demo:3507-3508` | — |
| AP-16 | D: third person behind shoulder, not through walls or below floor | Partial | Eye is clamped to room extents only (`Nav:704-706`); in the Library the extents include door bays, so the camera can sit inside bookcases or piers | MT-AP16. |
| AP-17 | D: smoothing uses deltaTime | Pass | `1 - exp(-10·dt)` `Nav:418` | — |
| AP-18 | D: override and shake order | Pass | Override then shake `Nav:558-589`; shake zeroed during interactions `Demo:2592, 2747-2755` | — |
| AP-19 | E: return key documented; state kept; safe during interaction | Pass | N `Demo:3642`, HUD `Demo:3453`, README controls; `Nav:504-510`; ignored during override `Nav:315-316` | — |
| AP-20 | F: per-scene limits stored with each scene | Pass | `SceneLayout` walk fields `NavigationController.hpp:79-82` | — |
| AP-21 | F: collision checked on the new position before applying, per axis, sliding | Partial (style) | Moves first, then clamps per axis and pushes out (`Nav:410-412, 611-655`) | Behaviour slides along walls; only the "check before apply" style differs. |
| AP-22 | F: no tunnelling on dt spikes | Pass | dt clamped to 0.05 s `Nav:15, 371` → max 0.15 m step; thinnest blocker about 1.4 m | — |
| AP-23 | F: Relic Room limits x [−5.3, 5.3], z [−7.0, 9.2], pedestal r 1.0 | Fail vs `audit.md` | Actual x [−9, 9], z [−11, 13.5], spawn (0,0,13) `Nav:84-89`; altar r 1.0 `Nav:92` | `audit.md` is stale: the room grew to 24 × 30 m (OQ-11). |
| AP-24 | F: boundaries in every view | Pass | Same as R21 | — |
| AP-25 | F: "hit boundary" flag, once per contact | Partial | Flag exists `Nav:234, 412`, but it is true every frame of contact, and the demo never reads it | Needed only for a boundary sound (R70). |
| AP-26 | G: switch at any time, any view, in horror mode, repeatedly | Partial | Works in every view and in horror mode; blocked during interactions `Nav:312-314` | Same as R38. |
| AP-27 | G: scenes loaded once, no GPU leaks on switch | Pass | All loads in `init` `Demo:3854-3869`; nothing created in `selectScene` | — |
| AP-28 | G: per-scene state restored, no leaks | Pass | `Nav:450-458`; storm/Doom/audio reset on switch `Demo:2848-2857` | — |
| AP-29 | G: edge-triggered switch key | Pass | `Demo:3614-3616, 3641` | — |
| AP-30 | H: 5 different sounds | Fail | 4 kinds (R70) | — |
| AP-31 | H: non-blocking; footsteps only while moving; boundary sound not retriggering; missing files graceful | Partial | miniaudio async playback; no footstep or boundary sounds exist; graceful failure `src/AudioSystem.cpp:162-199` | — |
| AP-32 | I: deltaTime everywhere | Pass | `Demo:3876-3886`; timers use `dt` (`Demo:2643, 2677, 2858-2859`) | — |
| AP-33 | I: no scattered magic numbers | Partial | Many inline constants: candle positions `Demo:1463-1494`, cave wall placement `Demo:1882-1915`, light animation `Demo:2696-2705` | Quality only. |
| AP-34 | I: no per-frame allocations in render loop | Partial | `std::string` built each frame in `buildHud` `Demo:3435-3442`; lights use static arrays (good) | Minor. |
| AP-35 | I: explainable code | Partial | 3,895-line single file | Viva risk; see AP-37. |
| AP-36 | Output: manual test script under 10 minutes | Done | Section 6, MT-AP script | — |
| AP-37 | Output: 3–5 questions for Person 1 | Done | (1) Why does the Top view use up = (0,0,−1)? (2) How does `orthographicCamera` fit the room for any aspect ratio? (3) Why is dt clamped to 0.05 s, and what would happen without it? (4) How does the third-person smoothing stay frame-rate independent? (5) Why are view keys ignored while a camera override is active? | — |
| AP-38 | Output: overall verdict | Done | For Person 1's scope: **MERGE AFTER FIXES** (AP-16 camera clipping, AP-25 boundary flag for sound, AP-26 scene switch during interactions). Already merged. | No diffs written (hard rule). |

## 4. Extras / out-of-spec code

| Extra | Where | Comment |
|---|---|---|
| Doctor Doom stalker (teleports, faces the player, green halo, E makes him teleport) | `src/DoomStalker.cpp`, `Demo:2462-2947` | Supports horror mode (team decision: horror = Doom stalker mode). Not asked for by the spec. Doom only exists in the Library. |
| Green lightning storm, bolt, rain, screen flash | `src/StormSystem.cpp`, `Demo:3008-3118` | Supports horror; Library only. |
| Doom voice lines, ticking clock, thunder and rain audio | `src/AudioSystem.cpp`, `src/StormAudio.cpp` | Counts towards the bonus (R70). |
| Exposure keys `[` `]` | `Demo:3677-3682` | Not a light change; a tone-mapping control. |
| Mouse look and scroll zoom | `Demo:3724-3780`, `Nav:333-363` | Allowed ("combination of keyboard and mouse is acceptable"). |
| Portal-world API (`enterPortalWorld`, `leavePortalWorld`) | `Nav:466-489` | Dead code: never called by the demo. |
| Medieval window glass shader path (`uWindowKind == 2`) | `Demo:395-396, 433-439` | Dead code: the window model was removed (`tests:595-597`). The README still says it is placed. |
| Location pictures read from `assets/portals` at run time | `SceneModels.cpp:127-148`, `Demo:2280-2460` | Nice touch; not required. |
| Procedural cave ceiling and stalactites | `src/CaveCeiling.cpp` | Code-built geometry (textured with rocktop). |
| F7 / F8 / F9 debug keys | `Demo:3644-3668` | Keep out of the video or explain them. |
| Room buttons (LIBRARY / RELIC ROOM) on the HUD | `Demo:3356-3396` | Extra UI for scene switching. |
| Startup placement self-checks and logs | `Demo:2055-2077`, `Demo:1263-1267` | Debug output. |
| Green entrance light, door rim and floor mist | `Demo:1650-1668`, `Demo:3538` | Atmosphere. |
| Leftover "Person 1 / Navigation Demo" labels | `Demo:3384, 3820` | Will appear in the recording. |

## 5. Open Questions for you

1. **OQ-1 (repeats within a scene):** do the 12 Library candles and 4 Relic cave walls count as repeated models? This decides R12.
2. **OQ-2 (what counts towards 8):** do the room shell (library hall), Doom and the cave wall scan count? This decides how many models R09/R10 still need.
3. **OQ-3:** four interactive objects per scene, or four in total? The code does four per scene.
4. **OQ-4:** must Tab work even during a 4-second interaction close-up?
5. **OQ-5:** all three light types in each scene, or across the world? Both scenes have all three, so this is only a risk if the team removes one.
6. **OQ-6 (AI):** the spec says "AI is strictly not allowed", an earlier project note says AI use was allowed. Which applies, and should `prompts/` and `audit.md` stay in the repo?
7. **OQ-7 (zip contents):** may the zip include `CMakeLists.txt` and `third_party/`, which the build needs?
8. **OQ-8 (bonus sounds):** do 11 Doom quotes count as one effect or many?
9. **OQ-9:** in horror mode, should an interacted object reset to its true rest pose or carry on drifting?
10. **OQ-10:** must Up/Down arrows do anything in the fixed views?
11. **OQ-11:** is `audit.md` the "audit prompts.md" you meant? Its Relic Room numbers are out of date.

## 6. Manual test checklist (every Unverified item)

There are no accounts or roles: run everything as the player on the Windows machine with the x64-Debug build, starting from a fresh launch.

| Test | Covers | Steps | Expected result |
|---|---|---|---|
| MT-76 | R76, R95, AP-1 | 1. Make the submission zip exactly as you will hand it in. 2. Unzip into a new folder on a machine (or a new folder) that has never built the project. 3. Configure and build `sanctum_navigation_demo` x64-Debug and x64-Release in Visual Studio. 4. Run `ctest`. | Both builds finish with 0 errors; the demo starts; ctest passes. |
| MT-13 | R13 | Walk the whole Library and Relic Room in third person. Take one screenshot from each corner. | Objects stand on floors or tables, nothing floats or intersects, the layout reads as a library and a relic chamber. |
| MT-12 | R12 | Count the visible copies of each model in each scene (candles, cave walls). | Record the counts for OQ-1. |
| MT-03 | R03 | In each scene, look closely at every model and code-built prop (candle stands, candelabras, relic gem during the altar E, flying book during the book-set E). | Every object shows a texture; note any that is a flat colour. |
| MT-30 / MT-34 | R30, R34 | For each of the 8 objects: stand within range, face it, press E. Watch the close-up. Repeat once with H on. | The camera moves to the object; the object fills most of the frame (about 70%); it visibly moves/rotates/scales and changes colour; then the camera returns and the object is back where it started. In horror mode the screen does not shake during the close-up. |
| MT-29 | R29 | For each object, press E from just outside its range (books/candle/altar/spellbook 2 m, others 3–3.5 m) and while facing 60° away. | Nothing happens and no "[E]" prompt shows. |
| MT-44 | R44, AP-16 | Third person (press 4 until the HUD says THIRD PERSON). Walk along every Library bookcase and pier, turn 360°. Scroll to 2.0 m and 5.0 m. | Upper body always visible; camera never inside a bookcase, pier or wall, never below the floor. |
| MT-51 | R51, AP-7, AP-12 | In each scene press 1, 2, 3. Then resize the window to narrow, wide and maximised, and repeat. Walk with WASD in each view. | All four walls and every object are inside the frame; nothing important is cut off; the buttons stay in place; the player moves and stays visible. |
| MT-60 | R60 | In each scene, with H off: find the moon strip, a candle pool and the spotlight pool. Press L to swap the palette. | Each of the three lights leaves a clearly visible patch on textured surfaces; L changes the candle colour. |
| MT-38 | R38 | Start any interaction with E and press Tab during the close-up. | Records current behaviour (Tab is ignored) for OQ-4. |
| MT-70 | R70 | Play 2 minutes with H off, then 2 minutes with H on in the Library. List every distinct sound heard. | Note the count; the bonus needs 5 different effects. |
| MT-77 | R77–R87 | Watch the final video with a stopwatch and this list: uni name and logo → course and semester → project name → students' names → content with voiceover (description, aim, how to play) → thank you. | Length 2:00–5:00; all items in that order; voiceover covers the three topics; no debug text or "Navigation Demo" labels unless intended. |
| MT-88 | R74, R88–R94 | Before submitting: check the zip name is `[Team name]-[Member name].zip`, it holds only the agreed files (no `prompts/`, `audit.md`, assets), it is on a drive link shared with the graders, the video link is separate, and the form is sent before Sat Dec 12, 11:59 PM. | All items ticked. |
| MT-AP (under 10 min) | AP-5 to AP-31 | 1. Resize the window three times; buttons stay put. 2. Walk while pressing 1, 2, 3, 4 in turn. 3. In every view walk into all four walls and the Relic altar. 4. Press 4 five times quickly (1st/3rd toggle). 5. Press Tab 10 times quickly, in different views and with H on. 6. Drag the window for 3 s while holding W, then release. 7. Press N from each fixed view. | Buttons never drift; the active button is highlighted; the player stops at every wall in every view; toggles never stick; scenes switch cleanly every time; after the drag the player is still inside the room; N always returns to third person with the same position and facing. |
