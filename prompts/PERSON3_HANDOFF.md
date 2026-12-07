# Sanctum: handoff for Person 3 (lighting, interactions, horror)

This file explains what's already built in the engine and scenes, so your part fits the same ideas instead of fighting them. Read it before you start, and ask Person 2 (Oga) if anything here doesn't match the code.

Deadline: **merged and tested by Wed Dec 9**, video by Dec 11, submission Sat Dec 12, 11:59 PM.

---

## 1. The idea (keep everything consistent with this)

- **Theme:** Doctor Strange's Sanctum, played as a **horror** game. Dark, foggy, warm candle and torch light, green magic.
- **Colour language:**
  - **Warm orange** (1.0, 0.55, 0.2): candles and torches. Safe light.
  - **Pale blue** (0.45, 0.55, 0.9): moonlight through windows.
  - **Green** (around 0.2–0.5, 1.0, 0.3–0.6): **Doctor Doom and danger**. His halo, the lightning, the scare flash. Don't use green for friendly things.
- **Scene 1, Library:** a dark hall with shelves, a reading table, a wall torch on the west middle pier, and a medieval window. **Doctor Doom stalks this scene**, and a green lightning storm flashes outside.
- **Scene 2, Relic Room:** a cave-like room (rock ceiling, maybe with the carved wooden dome panel set into it) with a **stone column shortened into the central altar**, lit by a narrow spotlight. It has 4 frames on the walls showing photos of other places ("windows to other worlds"). The photos come from `assets/portals/` and glow slightly.
- **Player:** Doctor Strange (rigged model). First and third person.

## 2. What already exists (don't rebuild it, plug into it)

> Some of these were still being finished on Dec 7. Check that the class exists in the code before relying on it, and ask Oga if it's missing.

| System | Where | What it gives you |
|---|---|---|
| Library lighting | Library scene setup | Very dark ambient, fog, warm flickering candle/torch point lights, a spotlight over the reading table, gamma correction, `[` / `]` exposure keys. |
| `RelicRoomLighting` struct | Relic Room | All Relic Room light values in one place: ambient 0.008, fog (0.01, 0.01, 0.015) density 0.07, moonlight, short-range flickering torches, narrow pedestal/altar spotlight (12°/18°), portal picture glow. **Animate these values for your light effects and horror mode instead of hard-coding new ones.** |
| `Interactable` hook | engine | Generic "press E within range X and angle Y" base. Doom already uses it (2.5 m / 40°). **Build your 4 interactive objects per scene on top of it.** |
| `DoomStalker` + `DoomStalkerConfig` | Library | Doom teleports between 8 spawn points, always facing the player, with a green halo and green point light in his hand. Stays 16 s per spot (matches the audio). F7 forces a teleport, F8 turns him on and off. Events: `onDoomSeen`, `playSting()`. |
| `StormSystem` + `StormConfig` | Library | Random green lightning strikes: 2–3 quick flashes, a green directional light through the windows, window glow, a visible bolt outside, and a green screen flash. F9 forces a strike. Every Doom teleport triggers a strike. Hook: `playThunder(delay)`. |
| Doom audio | `assets/audio/doomsquotes/*.mp3`, `assets/audio/ticking clock.mp3` | A random Doom quote from his position plus a ticking clock during each 16 s appearance. |
| Screen vignette | post-process | Darkened screen edges. Strength is in `DoomStalkerConfig`. Can be tinted (it's used for the green flash). |
| Exposure keys | both scenes | `[` and `]`. |

**Keys already taken:** WASD, arrow keys, E, `[`, `]`, F7, F8, F9, plus Person 1's view, perspective and scene-switch keys. Check the key list in the code before picking yours.

## 3. Your part, and how it should fit

### 3.1 Three light types, animating
- **Directional:** moonlight in both scenes (and the green lightning light in the Library). Ideas: a slow moonlight colour/intensity drift, clouds passing (intensity dips).
- **Point:** candles and torches already flicker. Add a key that changes their colour or intensity (for example, cycling warm to cold to green).
- **Spotlight:** the reading-table spot (Library) and the altar spot (Relic Room). Ideas: a slow sweep or pulse, or a key to narrow or widen the cone.
- Requirement: each type must be **clearly visible on the textured models**. Keep the scenes dark, but make each light leave a visible pool.

### 3.2 Four interactive objects per scene (E key)
- Each object needs its own range (distance) and viewing angle, and E outside them does nothing. Use the `Interactable` hook.
- On trigger: the camera moves to that object's preset position and angle, and the object animates using **several** animation types (rotation, translation, scaling, colour change). Then the camera returns and the object resets its position, colour and size.
- **Don't use Doom as one of your 4.** He already uses E to teleport.
- Use objects that are real models already in the scene. Each one must combine several animation types and reset afterwards.

**Interactables:** the book set and the torch were chosen by Oga. The other 6 are recommendations, so confirm them with Oga before building.

| Scene | Object | What happens on E | Animation types |
|---|---|---|---|
| Library | **Magic book set** | One book lifts off the table, spins, opens and glows green, then settles back. | translation, rotation, scale, colour |
| Library | **Wall torch** | The torch is snuffed out: the flame shrinks to nothing, the torch light fades to black and the room gets darker. On reset it relights with a flare. | scale, colour/intensity, small rotation (torch tilts) |
| Library | **Medieval window** | The window flashes and the glass glows; a lightning strike fires outside (`StormSystem` F9 path); the window shakes slightly. | colour, translation (shake), scale (glow pulse) |
| Library | **Wooden reading table** | The table levitates 30–40 cm, slowly turns about 20°, the table spotlight turns green, then it lowers back. | translation, rotation, colour |
| Relic Room | **Stone column altar + relic** | The relic on top rises, spins and pulses green under the altar spotlight, which narrows on it. | translation, rotation, scale, colour |
| Relic Room | **Spell circle** | The circle spins up, grows slightly and changes from gold to green, then winds down. | rotation, scale, colour |
| Relic Room | **Flying spellbook** | It stops circling, flies to the player, flips open and flashes, then returns to its path. | translation, rotation, colour |
| Relic Room | **Pillar portal frame** | Its picture brightens and zooms in slowly (UV scale), and the frame glows. | scale, colour, (translation of the picture UVs) |

- Ranges and angles: small objects (book, relic) about 2 m / 30°, big ones (table, window, frame, spell circle) about 3–3.5 m / 45°. Put them in `InteractionConfig`.

### 3.3 Horror key
Required: camera shake, lights dimming and flickering, objects slowly animating on their own.
- **Reuse what exists:** trigger `StormSystem` strikes more often, push `DoomStalkerConfig` to a shorter stay, and dim and flicker through `RelicRoomLighting` and the Library light values.
- Camera shake: small, time-based (deltaTime), and it must not break movement or Person 1's views.
- Objects animating on their own: books drifting, chairs sliding, frames tilting. Keep it slow and creepy, not chaotic.
- Turning horror mode off restores every value it changed.

### 3.4 Rules (same as the rest of the code)
- Everything is time-based (deltaTime), so it runs at the same speed at any frame rate.
- No allocations per frame.
- Put tunable values in a config struct (`HorrorConfig`, `InteractionConfig`), like `StormConfig` and `DoomStalkerConfig`.
- Run `ctest` before you push, and work on your own branch.

## 4. Things to avoid
- Don't brighten the scenes globally to make lights "visible". Use local pools of light.
- Don't add new models that are already in the other scene (no repeats anywhere, which is graded).
- Don't rename or remove `DoomStalker`, `StormSystem`, `RelicRoomLighting` or `Interactable`. Extend them.

## 5. Open questions (answer with Oga before starting)
1. Which 4 objects per scene? Book set and torch are decided. Confirm the other 6 in the table in 3.2 with Oga.
2. Which key is the horror key, and which keys change the lights? (Must not clash with the list in section 2.)
3. Should horror mode also make Doom more aggressive (shorter stays, more lightning), or stay separate from him?
