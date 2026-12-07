Finish Parts 1 and 4 of prompts/audit-fixes.md with the new downloads. Commit the current uncommitted work first as "Spec audit fixes part 1: textures, scene switch, Relic moonlight, audio hooks" if you haven't yet.

PART A: Antique chandelier in the Library (assets/models/antique_chandelier)
1. Print its bounds, triangle count and textures at load. If the textures are over 2048 px they're already halved; if it's over ~150k triangles, tell me.
2. Add it to libraryModels(). Hang it from the nave vault above the reading table (centred over the table, x 0, z libraryDeskZ()), about 1.0–1.3 m across, its bottom about 3.5–4 m above the floor, with a thin code-built chain (textured with assets/textures/props/iron.jpg) up to the vault so it doesn't float. It must not block the moon beam through the medieval window or the reading-table spotlight.
3. Light: give its candles one warm flickering point light (merge them into one light; the shader allows at most 8 point lights, so respect the existing priority in libraryLights()). Its flames get a small emissive glow, they dim and flicker in horror mode, and the L key recolours it like the other candles.
4. Hide it in the Top view (ceilingFeature) so it doesn't cover the room.
5. In horror mode it sways slowly on its own (small rotation about the chain point, a few degrees, time-based). Add it to the horror object-drift list.
6. The startup line must show "Library: 8 unique imported models".

PART B: Treasure chest in the Relic Room, interactive (assets/models/treasure_chest)
1. Print its bounds, triangle count, textures and node names at load. If the lid is a separate node or mesh, say which.
2. Add it to relicRoomModels(). Place it on the floor in an open spot off the walking routes and away from the rotunda columns, the altar, the spellbook and the 4 picture frames (for example against a cave wall, turned to face the room), about 0.9–1.0 m wide. Add a blocked box for it in makeRelicRoomLayout() so the player can't walk through it, and make sure the spawn point and every other interaction target are still reachable.
3. Make it a fifth Relic Room E target, on the same Interactable and InteractionConfig system as the other 8 (do not remove any of the existing 4): add InteractionId::RelicChest with its own range (about 2.5 m), angle (about 40°), duration, and camera preset that frames the chest so it fills about 70% of the view.
4. On E: the lid opens (rotate the lid node about its hinge if it is separate; if the chest is one mesh, instead lift and tilt the whole chest slightly), a green-gold glow rises from inside (emissive tint and a short-lived warm point light or emissive quad), and the chest scales up a little and back. That is rotation + colour + scale. Then the camera returns, and the lid, colour and size reset exactly to the start. In horror mode the glow is green and it follows the same rules as the other interactions (no camera shake during the close-up, lightning-style green tint).
5. Play the interaction sound on E like the others.
6. The startup line must show "Relic Room: 8 unique imported models". Neither model may be used in the other scene; extend the uniqueness test to include both new paths.

PART C: Sound effects (assets/audio/sfx)
1. List every file in assets/audio/sfx with its duration.
2. Map them to the hooks you already added: footsteps (looped only while walking), interaction (E), scene switch (Tab / room buttons), boundary hit (once per contact). Rename or point the paths at the files; tell me which file you used for which, and if one is missing, which hook is left silent.
3. Check: footsteps stop within 0.2 s of releasing WASD and don't play during an interaction close-up; the boundary thud doesn't repeat while you keep walking into a wall; the scene-switch sound plays once per switch. Volumes go in one config struct.
4. Add the files to assets/CREDITS.md (source: added by team, check licence) and the new models with their license.txt info.
5. The CMake post-build copy must copy the new folders too.

Then update README.md (model lists, the chest as the Relic Room's fifth interaction, the sounds) and the tests (placedLibrary / placedRelic counts, the chest's range and angle, the new blocked box).

Build x64-Debug, run, and check both scenes in first person, third person and all 4 views: startup shows 8 unique models in each scene; the chandelier hangs over the table and sways only in horror mode; E on the chest opens it, the camera frames it and everything resets; all other 8 interactions still work; the sounds play as described. Run ctest, commit "Chandelier, interactive treasure chest and sound effects", and push to origin main.
