First run `git pull`. Then fix these gaps from the spec audit (main at 8be75aa). Don't touch anything else.

PART 1: Unique models (spec: at least 8 imported models per scene, no model repeated between scenes)
Right now the Library has 6 (hall, table candle, wooden table, magic book set, wall torch, Doom), and the Relic Room has 7 (pillar frame, spell circle, rotunda, flying spellbook, stone column altar, carved ceiling, cave wall scan).
1. Remove candle_light from the Relic Room. drawRelicCandleModels() in NavigationDemoGL.cpp (around line 1855) draws the Library's candle model at 7 stands, and that breaks the no-repeat rule. The Relic Room needs its own, different candle model there (see step 3). Keep its 7 candle lights and their flicker.
2. Library: put the stylized_medieval_window model back. It is still in assets/models/stylized_medieval_window, and the window shader path (uWindowKind == 2) is still in the code. Place it on the east wall at gallery level, where the moon mask expects it (LibraryLighting moon.windowCenter / windowPlaneX), and wire it to the storm flash again. That makes 7.
3. List every folder in assets/models and tell me which ones no scene uses. Then I need these new models, so stop and tell me exactly what to download if they aren't in assets yet:
   - Library: at least 1 more (ideas: a globe on a stand, a lectern, an armchair, an iron floor candelabra). If it's a candelabra, it replaces the code-built iron candelabras.
   - Relic Room: at least 2 more. One must be a candle or candle-stand model that is different from candle_light (it replaces the 7 code-built stands plus candles). The other could be an old chest, a skull, or a relic on the altar (it could replace the code-built green gem in the altar interaction).
   Add each new model to libraryModels() / relicRoomModels(), placed sensibly (on the floor, a table or a wall, never floating), with textures. Then update the tests: placedLibrary / placedRelic counts, and add a check that no model path drawn in the Relic Room (including the candle and cave wall draws outside the tables) is also used in the Library.
4. Print a startup line per scene: "Library: N unique imported models: ..." and "Relic Room: N unique imported models: ...". Both must be >= 8.

PART 2: No flat-colour props (spec: "Apply textures to every model. Flat colors alone do not meet this requirement.")
Any code-built prop still drawn with a flat Material colour after Part 1 (iron candle brackets in drawLibrary(), the rising book in drawRisingLibraryBook(), the relic gem in drawRelicRoomCandles(), the door rim) must get a texture: for example the walls/rocktop textures, or a small metal or leather texture added to assets/textures. Emissive glow on top is fine. List each prop and what texture it got.

PART 3: Scene switch during an interaction (spec: switching is done "at any time")
Right now Tab and the room buttons are ignored while an interaction close-up runs (NavigationController::onKey, Key::ToggleScene, and the cameraOverride check in onMouseButton). Make Tab work then too: end the interaction cleanly first (clear the camera override, gActiveInteraction = -1, the object back to its rest state), then switch. Add a test.

PART 4: Bonus sounds (spec: five different sound effects)
We have 4 (Doom quotes, ticking clock, thunder, rain), and they only play in horror mode. Add through AudioSystem: footsteps while the player is walking (loop only while moving), a short sound on each E interaction, and a scene-switch whoosh. A boundary-hit thud is optional: use navigation.hitBoundaryThisFrame(), play it once per contact, not every frame. If there are no sound files in assets/audio for these, stop and tell me what to download. Missing files must log a warning and never crash. Add them to CREDITS.md.

PART 5: Small fixes
- Relic Room has no directional light: RelicMoonLight::enabled is false (RelicRoomLighting.hpp:37) since the cave walls replaced the windowed walls. The spec needs a directional, a point and a spot light, each clearly visible. Turn on a directional light there: for example faint pale-blue moonlight through a crack or opening in the cave ceiling (update the sun mask to that opening), or unmasked dim moonlight. It must leave a visible patch on textured surfaces and dim with the other lights in horror mode.
- The torch interaction: at the end of the animation the torch is still about 17% smaller and snaps back when the camera returns (placeSlot, LibraryTorch snuff). Make snuff reach 0 by u = 1.
- The HUD subtitle "PERSON 1 / VIEW + SCENE NAVIGATION DEMO" and the window title "...Navigation Demo" show in the video. Change them to "Doctor Strange's Sanctum" (and the subtitle to "DMET 502 - Project 2").
- Update README.md: the model lists per scene, the 8 interactive objects, and the controls table (add H horror and L light colour).

Don't change: the 12 Library candle copies, the 4 cave wall copies, or prompts/ and audit.md. I'm asking the instructor about those.

Build x64-Debug from scratch, run it, and check both scenes in first person, third person and all 4 views: the startup lines show >= 8 unique models per scene, there is no candle_light in the Relic Room, all 8 E interactions still work, Tab works during an interaction, and the new sounds play. Run ctest and commit "Spec audit fixes: 8 unique models per scene, textures, scene switch, sounds". Push to origin main.
