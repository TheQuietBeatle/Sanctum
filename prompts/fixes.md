First `git pull`. Three fixes.

PART 1: The cave wall scan renders as floating rock chunks in the Relic Room
What's wrong (from the code and the file):
- cave_entrance_wall_scan's root node has a tilted rotation matrix (about 66° off, Z-up scan), and its raw mesh is a long strip of about 10 × 13 × 47 m. drawRelicCaveWalls() uses standModel(), which scales by the Y size only and yaws it, so the strip ends up tilted and the wrong way round. Then keepBox and the clip plane at 9 m cut it into the floating pieces you see.
- It's a photogrammetry scan with ragged edges and holes, so the room's clear colour shows through it (that's the purple in the screenshot).
Fix:
1. Print the scan's bounds before and after its node transform. Find its real orientation: the rock face's average normal and its long horizontal axis. Build a fixed "upright" matrix for it so the face points into the room, the long axis runs along the wall and the bottom sits on the floor. Check with a single wall in Front view first.
2. Scale it uniformly so the length along the wall covers each wall (repeat or mirror it along the wall if one copy is too short; it counts as one model). Its height should reach the cave ceiling, slightly overlapping it, with no gap at the floor.
3. Put a solid backing behind each scanned wall: a plain wall quad 0.3 m behind the scan using the rocktop textures and the same lighting. Holes in the scan then show dark rock, never the background.
4. Remove the keepBox and clip tricks once it's placed properly. Only clip what pokes through into another room or outside the cutaway views.
5. The walls must still respect the room cutaways (hideFrontWall, hideRightWall) in the fixed views, and the player's walk bounds must stay inside the scanned walls (no walking into rock).
Check in first person, third person and all 4 views: four continuous rock walls, no floating pieces, no purple or background showing through anywhere.

PART 2: Remove the purple from the controls panel and the backgrounds
- ViewOverlay: replace the purple toolbar styling (active button fill, borders, highlights) with the Sanctum palette: near-black panels (0.06, 0.06, 0.07), dark-grey borders, and a warm gold/amber accent (about 0.85, 0.62, 0.25) for the active button and selected room. Text stays off-white.
- Remove the cyan bar on the left edge of the window if it's part of the overlay.
- glClearColor (both calls, around lines 3323 and 3335) and any purple-grey fallback textures (solidTexture(53, 43, 61)) become neutral near-black (about 0.02, 0.02, 0.025). Check the fog colours in both scenes too: none of them should be purple.
- Green stays reserved for Doom, horror and the interactions.
Take a screenshot description of the panel after the change.

PART 3: Candles everywhere
candle_light is already used once in the Library (the table candle). Use it as the visible candle at every candle light:
1. For every candle/torch point light in the Library (gLibraryLighting.candles) that isn't the wall torch, place a candle_light model at that light, with its flame at the light's position (scale to about 0.25–0.35 m tall, on a shelf, table, pier ledge or floor stand; never floating in the air; give it a simple code-built stand or shelf if needed).
2. Add a few more candles along the shelves and the reading table (about 10–14 in total in the Library), each with a small, short-range warm flickering point light, but at most 8 active lights at once (merge nearby candles into one light if the shader has a limit, and tell me the limit).
3. Relic Room: do the same for its candle lights (gRelicRoomLighting.candles) and around the altar.
   - Grading note: the spec says no model may repeat between scenes. Before putting candle_light into the Relic Room, check how the model count is computed and tell me whether a repeated model would break that rule. If it would, keep the Relic Room's candles code-built (cylinder + flame), styled to look like the candle model, and use candle_light only in the Library.
4. Flames: give each candle's flame a small emissive glow and keep the existing flicker. In horror mode they flicker and dim with the rest of the lights.
5. No allocations per frame. Draw all candle instances from the one loaded model.

Build x64-Debug, check both scenes in first person, third person and all views, run ctest, and commit "Fix cave walls, remove purple UI, add candles". Push to origin main.
