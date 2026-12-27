# Doctor Strange's Sanctum

A walkable two-room 3D world with a horror mode, written in C++17 and OpenGL 3.3.

![Relic Room: the altar interaction, with a glowing relic rising above the spell circle](docs/screenshots/01-relic-interaction.png)

## About

Sanctum is a course project (DMET 502 Computer Graphics, Project 2) that asks for an explorable 3D world with several camera views, object interactions and a horror mode. It builds that world as two rooms of Doctor Strange's Sanctum, a gothic **Library** and a cave-walled **Relic Room**, rendered with the project's own GLSL shaders. It is a fan-made student project and is not affiliated with Marvel.

## Features

### Two rooms to explore

Walk as Doctor Strange and switch rooms at any time with `Tab` or the on-screen buttons. Each room has its own walk limits and obstacles (`makeLibraryLayout()` and `makeRelicRoomLayout()` in [`src/NavigationController.cpp`](src/NavigationController.cpp)).

| Library (about 23 × 50 × 16 m) | Relic Room (24 × 30 × 9 m) |
| --- | --- |
| ![The Library hall with the player in third person](docs/screenshots/02-library.png) | ![The Relic Room with its gothic rotunda, altar and picture frames](docs/screenshots/05-relic-room.png) |

The Relic Room's four frames show the images in [`assets/portals`](assets/portals), read at startup, so changing them needs no rebuild.

### Camera views

Top, Front, Side and Perspective views, selected with on-screen buttons or the keyboard. Perspective switches between third and first person. The fixed views cut away the ceiling or a wall, and the player can still move in them.

![Top view of the Library](docs/screenshots/06-top-view.png)

### Object interactions

Press `E` near a highlighted object: the camera moves to it, the object animates (movement, rotation, scale or colour), then everything resets.

- **Library:** magic book set, wall torch, table candle, reading table, and Victor von Doom while horror mode is on.
- **Relic Room:** altar and relic, spell circle, flying spellbook, portal frame, treasure chest.

Ranges, timings and camera presets are in [`src/InteractionConfig.hpp`](src/InteractionConfig.hpp).

### Horror mode

`H` toggles dimmed, flickering lights, thicker fog, camera shake and drifting objects ([`src/HorrorConfig.hpp`](src/HorrorConfig.hpp)). In the Library it also brings:

- **Victor von Doom**, who teleports between 8 spawn points and speaks a positional voice line ([`src/DoomStalker.cpp`](src/DoomStalker.cpp)).
- **A green lightning storm** with flashes, bolts outside the windows, rain and thunder ([`src/StormSystem.cpp`](src/StormSystem.cpp), [`src/StormAudio.cpp`](src/StormAudio.cpp)).

![Victor von Doom holding a green orb between the Library bookcases](docs/screenshots/03-doom-stalker.png)

![A lightning strike outside the Library windows](docs/screenshots/04-lightning-storm.png)

### Rendering and audio

- Blinn-Phong lighting with point lights, a spotlight, masked moonlight, exponential fog and adjustable exposure, plus normal-mapped surfaces.
- glTF models loaded with Assimp. The player is skinned on the GPU and animated procedurally ([`src/Animator.cpp`](src/Animator.cpp)).
- Background music, footsteps, interaction, room-switch and boundary sounds, with mute and volume controls ([`src/AudioSystem.cpp`](src/AudioSystem.cpp)).

## Controls

| Input | Action |
| --- | --- |
| `W` `A` `S` `D` | Move |
| Arrow keys, or hold right mouse | Turn; look up and down in Perspective |
| Scroll wheel | Zoom the third-person camera |
| `1`–`4` or `F1`–`F4` | Top, Front, Side, Perspective |
| `4` / `F4` while in Perspective | Toggle first and third person |
| `N` | Return to third-person navigation |
| `Tab` | Switch room |
| `E` | Interact |
| `H` | Horror mode |
| `L` | Candle colour: warm orange or pale blue |
| `[` `]` | Lower or raise exposure |
| `M`, `-`, `=` | Mute, volume down, volume up |
| `F7` `F8` `F9` | Debug: teleport Doom, turn Doom on or off, force lightning |
| `Esc` | Quit |

## Tech stack

![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![OpenGL 3.3 Core](https://img.shields.io/badge/OpenGL-3.3%20Core-5586A4?logo=opengl&logoColor=white)
![CMake 3.22+](https://img.shields.io/badge/CMake-3.22%2B-064F8C?logo=cmake&logoColor=white)
![GLFW 3.4](https://img.shields.io/badge/GLFW-3.4-555555)
![GLM 1.0.1](https://img.shields.io/badge/GLM-1.0.1-555555)
![Assimp 5.4.3](https://img.shields.io/badge/Assimp-5.4.3-555555)
![miniaudio 0.11.22](https://img.shields.io/badge/miniaudio-0.11.22-555555)

GLFW, GLM, Assimp and miniaudio are downloaded by CMake. glad and stb are included in `third_party/`.

## Architecture

```text
Sanctum/
├── include/sanctum/   Public headers of the window-independent library
├── src/               Library sources, renderer, models, audio and tuning values
├── tests/             Headless behaviour tests
├── assets/            Models, textures, portal pictures, audio, CREDITS.md
├── third_party/       glad and stb
└── CMakeLists.txt
```

```mermaid
flowchart LR
    demo["sanctum_navigation_demo<br/>window, input, OpenGL, models, audio"] --> lib["sanctum_navigation<br/>navigation, view overlay, interactions,<br/>Doom, storm, scene layouts"]
    tests["sanctum_navigation_tests"] --> lib
    demo --> deps["GLFW, glad, GLM,<br/>Assimp, stb, miniaudio"]
```

The `sanctum_navigation` library does not depend on a window system or OpenGL, which is why it can be tested headlessly.

## Getting started

### Prerequisites

- CMake 3.22 or newer. `CMakeLists.txt` declares 3.16, but the pinned Assimp 5.4.3 needs 3.22.
- A C++17 compiler. Verified with MinGW-w64 GCC 14.2 and Ninja on Windows 11. Other toolchains: [VERIFY]
- A GPU and driver with OpenGL 3.3
- An internet connection for the first configure

No environment variables are needed.

### Build, test and run

```powershell
git clone https://github.com/TheQuietBeatle/Sanctum.git
```

```powershell
cd Sanctum
```

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```powershell
cmake --build build
```

```powershell
ctest --test-dir build --output-on-failure
```

```powershell
.\build\sanctum_navigation_demo.exe
```

The build copies `assets/` next to the executable. In Visual Studio, open the folder and choose `sanctum_navigation_demo.exe` as the startup item. To build only the library and tests, configure with `-DSANCTUM_BUILD_DEMO=OFF`.

## Challenges and what I learned

Challenges visible in the commit history and asset notes:

- **Heavy or flawed source models.** A 664,280-triangle ceiling scan was simplified to 126,185 triangles, large textures were resized, and duplicate geometry that caused z-fighting was removed from the library model (details in [`assets/CREDITS.md`](assets/CREDITS.md)).
- **Rendering and memory bugs.** Commits fix the cave walls, candle rendering, and a dangling pointer in the Relic Room.
- **Fitting imported models into a playable space.** Walk limits and obstacles were measured from model geometry.

What I learned: [VERIFY]

## Roadmap

Open items recorded in [`assets/CREDITS.md`](assets/CREDITS.md):

- Check the licences of the audio files before publishing.
- Record the original sources of the portal pictures.

## Author and contributors

**George Sameh** ([@TheQuietBeatle](https://github.com/TheQuietBeatle))

Contributors, from the git history:

- [@Nourihabadel](https://github.com/Nourihabadel): initial navigation demo
- [@sarafady2005-hub](https://github.com/sarafady2005-hub): lighting animations, interactive objects, camera framing and horror mode

AI assistance is part of the history too: several feature commits are co-authored by Claude (including the player animation and the lightning storm), Claude authored the code-comment commits, and the initial navigation demo is co-authored by GitHub Copilot.

## Credits and licensing

Model, texture and audio credits are in [`assets/CREDITS.md`](assets/CREDITS.md). Some assets restrict reuse:

- Several models are **non-commercial** (CC BY-NC or CC BY-NC-SA).
- The background music, "Library Fight" by Alan Silvestri, is copyrighted.
- The licences of the other audio files and the sources of the portal pictures are not recorded.

The repository has no licence file for its code.
