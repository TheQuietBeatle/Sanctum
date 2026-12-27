# LinkedIn notes: Doctor Strange's Sanctum

Raw material only, not the post. `[VERIFY]` marks anything to confirm before publishing.

## In one sentence

- A small 3D world where you walk through two rooms of Doctor Strange's Sanctum, interact with magical objects, and switch on a horror mode in which Doctor Doom stalks you.

## Problem and audience

- A course project: DMET 502 Computer Graphics, Project 2. It puts rendering, cameras, interaction, animation and audio together in one explorable application.
- Audience for the app: course evaluators. Audience for the post: recruiters and people interested in graphics or C++. [VERIFY: your target audience]
- It does not solve a real-world user problem, and there are no users or usage figures to report.
- University: audit notes in the repo say GUC. [VERIFY before naming it]

## Strongest features and technical decisions

- **Character animation written in code.** The player model ships with no animations, so walking, arm swing and breathing are computed every frame from its skeleton, with GPU skinning.
  - Why interesting: it needs bone hierarchies, quaternions and matrix math, not just playing a clip (`src/Animator.cpp`).
- **Navigation logic separated from rendering.** `sanctum_navigation` has no window or OpenGL dependency.
  - Why interesting: movement, cameras and collisions are testable headlessly (`tests/NavigationControllerTests.cpp`, `CMakeLists.txt`).
- **Own OpenGL 3.3 core shaders.** Blinn-Phong lighting, spotlight, masked moonlight, fog, normal maps and exposure.
  - Why interesting: no game engine (`src/NavigationDemoGL.cpp`).
- **Horror mode that changes the whole scene.** Flicker, camera shake, drifting objects, a teleporting Doctor Doom with positional voice lines, and a green lightning storm synced to his teleports.
  - Why interesting: graphics, timing and audio work together (`src/DoomStalker.cpp`, `src/StormSystem.cpp`, `src/AudioSystem.cpp`).
- **Interactions driven by one config file.** 9 objects, each with its own range, angle, timing and camera position.
  - Why interesting: behaviour is tuned without rewriting logic (`src/InteractionConfig.hpp`).

## Hardest technical challenge

Which one was hardest is your call. [VERIFY]

- **Suggested: animating a rigged model that has no animations** (commit `23f7962`, `src/Animator.cpp`, co-authored with Claude).
  - Matched bones by normalising exporter-specific names such as `Bip001-L-Thigh_0129`.
  - Derived forward, left and each limb's swing axis from the rest pose.
  - Offset the pelvis each frame so the lowest heel or toe stays on the floor, which also produces the walk bounce.
  - Skinned in the vertex shader, with room for 200 bone matrices.
- **Alternative, a clean debugging story: a dangling pointer** (commit `8be75aa`).
  - A pointer to a loaded model was stored while the list holding it was still growing.
  - Fixed by storing the model's index instead.
- **Alternative: heavy source models** (`assets/CREDITS.md`).
  - A ceiling scan was cut from 664,280 to 126,185 triangles with gltfpack.
  - Duplicate geometry causing z-fighting was removed from the library model.

## My contribution vs teammates'

Lines at HEAD that each author last changed (`git blame` on `src`, `include`, `tests`, `CMakeLists.txt`), measured before the comment-only commits (`0f0182d`):

| Author | Lines | Share |
| --- | --- | --- |
| TheQuietBeatle (me) | 9,782 | 89% |
| Nourihabadel | 697 | 6% |
| sarafady2005-hub | 507 | 5% |

- Line share is not effort or design credit. [VERIFY with teammates]
- **Mine, from commit messages:** scene memory and room cutaways, mouse look and zoom, procedural player animation, imported models and both rooms' look, cave ceiling and portal pictures, Doom stalker, lightning storm, voice lines, treasure chest, sound effects, fixes.
- **Nourihabadel:** the initial navigation demo (`f3569ac`, co-authored with Copilot). Likely the "Person 1" navigation role. [VERIFY]
- **sarafady2005-hub:** lighting animations, 8 interactive objects, camera framing and horror mode (`65d97cc`). I later reworked horror mode around Doom (`57c42e6`).
- **AI assistance:**
  - 6 of my commits are co-authored by Claude, including the player animation and the storm and Doom teleport work.
  - 16 further commits authored by Claude added code comments and renamed local variables.
  - `prompts/` holds the task and audit prompts.
  - Be open about this, and only claim what you can explain in an interview.
- 3D models, textures and audio are third-party. Do not claim to have made them.

## Numbers

- **Code:** 12,256 lines (11,202 non-blank) across `src`, `include`, `tests` and `CMakeLists.txt`.
  - Includes comments (about 2,100 comment-only lines), tests (1,510 lines) and inline shaders.
  - Excludes `third_party`, downloaded dependencies and build output.
- **Content:** 2 rooms, 4 camera views, 9 interactive objects plus Doom in horror mode, 8 unique imported models per room, 8 Doom spawn points.
- **Pages or endpoints:** none (desktop app).
- **Commits:** 41 (40 excluding the merge): 23 mine, 16 Claude, 1 each for the two teammates.
- **Timeline:** 23 November to 12 December 2026, under three weeks.
- **Team:** 3 people in the git history. [VERIFY that nobody else contributed]
- **Tests:** 1 CTest target, passing on a clean MinGW build of the last commit.

## Hashtag candidates

- #Cpp #OpenGL #GLSL #ComputerGraphics #CMake #GameDev #3DGraphics #RealTimeRendering #StudentProject

## Screenshots to attach

The screenshots are not committed yet.

1. `docs/screenshots/01-relic-interaction.png`: the brightest and clearest image; shows interaction, lighting and the glowing spell circle. Use it first.
2. `docs/screenshots/03-doom-stalker.png`: tells the horror-mode story. It is dark, so check it on a phone.
3. `docs/screenshots/05-relic-room.png`: shows the scale of the environment. `04-lightning-storm.png` is the alternative.

- A short screen recording would show animation, teleporting and lightning better than stills.
- If you post images, credit the model authors listed in `assets/CREDITS.md`, and say it is a fan-made student project not affiliated with Marvel.

## Hook ideas

1. "Doctor Doom is hiding in my library, and I wrote the code that lets him."
2. "The character in my graphics project had no animations, so his walk had to be written in math."
3. "Three students, under three weeks, C++ and OpenGL: a walkable Sanctum with a horror mode."

## Unfinished or next

- Check the audio licences; the background music is copyrighted. This matters before sharing the repo or a video with sound.
- Record the sources of the portal pictures.
- Several models are licensed for non-commercial use only.
- No licence file for the code.
- `src/NavigationDemoGL.cpp` is about 4,600 lines; splitting it into renderer, input and game-state files is a sensible next step (my suggestion, not a recorded TODO).
- Uncommitted work: a wooden table being added to the Relic Room (`src/SceneModels.cpp`). [VERIFY whether to keep it]
- Public repo link: [VERIFY that `github.com/TheQuietBeatle/Sanctum` is public and ready]
