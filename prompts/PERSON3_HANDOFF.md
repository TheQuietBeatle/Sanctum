First run `git pull` so you have Sara's Person 3 commit (65d97cc: lighting animations, 8 interactive objects, horror mode on H).

Then make three fixes to her horror mode so it matches what we decided:

1. Horror mode = Doom stalker mode.
   - Normal mode (H off): Doom is switched off (no appearances, no voice lines, no clock) and the lightning storm is off. The scenes stay dark and calm with only the normal light animations.
   - Horror mode (H on): Doom and the storm switch on, plus Sara's existing shake, flicker, dimming and object drift.
   - Turning H off again switches Doom and the storm off and restores everything (her restore code already handles the light values).
   - F7, F8 and F9 still work as debug keys in either mode.

2. Don't cut Doom's voice lines short.
   - In HorrorConfig, set doomStaySeconds to 16, and keep extendStayForAudio() active in horror mode too (remove the `if (!gHorrorEnabled)` around it), so a quote always finishes.
   - Keep her faster storm timing (2.5–5 s) for the extra random strikes.

3. No camera shake during an interaction close-up: while the interaction camera override is active (moving in, holding, returning), set the camera shake to zero, then resume it afterwards.

Also check that an object drifting in horror mode resets to its original position (not the drifted one) after its E interaction ends.

Build x64-Debug, run, and check both scenes: with H off there's no Doom and no storm; with H on Doom appears with the lightning, his quote plays fully, the room shakes and flickers, and the E close-ups are steady. Run ctest and commit "Horror mode is Doom stalker mode". Push to origin main.
