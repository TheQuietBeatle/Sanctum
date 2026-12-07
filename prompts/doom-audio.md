Add Doom's voice lines and a ticking clock, and make each of his appearances last 16 s to match the audio.

0. Audio setup: check which audio library the project already uses (Person 1's sound part: irrKlang, miniaudio, OpenAL, or none). Use that one. If there is none, add miniaudio (single header, supports MP3 and 3D sound) and make a small AudioSystem wrapper the sound teammate can extend. Tell me which you used.

1. Files:
   - Voice lines: every .mp3 in assets/audio/doomsquotes (list them and their durations at startup).
   - Clock: "assets/audio/ticking clock.mp3" (the file name has a space, so handle the path correctly, or rename it to ticking_clock.mp3 and update any references).
   - A missing or broken file logs a warning and is skipped. It must never crash the game.

2. Timing: Doom now stays at each spawn point for 16 s (put it in DoomStalkerConfig as stayDuration = 16.0). If a quote is longer than 16 s, he stays until it finishes plus 0.5 s.
   - Remove the early teleport when the player looks at him for 1.5 s, so his line isn't cut off. He still teleports early if the player comes within 2 m or presses E. Then fade the audio out over 0.3 s.
   - Keep the green lightning strike synced to every teleport.

3. On each appearance (right after the lightning flash that puts him at a new point):
   - Play one voice line, in shuffled order: go through all of them before any repeats, and never play the same one twice in a row.
   - Make it 3D positional at Doom's position (min distance about 3 m, so it's still clearly audible across the hall, max about 25 m) if the library supports it. Otherwise play it in 2D at full volume.
   - Start the ticking clock (2D, looped, volume about 0.5) at the same time, and keep it playing for the whole 16 s.
   - When he teleports: stop the clock (fade 0.3 s) and stop any line still playing. The next appearance starts both again.

4. When Doom is switched off (F8), stop all his audio. F7 (force teleport) plays a new line normally.
5. Volumes for voice and clock go in DoomStalkerConfig. Fill the existing playSting() hook with the clock start, or route it through AudioSystem.
6. Copy the audio files to the build output like the other assets (CMake post-build copy), so the exe finds them when run from Visual Studio.
7. Add the audio files to CREDITS.md with a "source: added by team, check licence" line if you don't know where they're from.

Build x64-Debug, run, and check: Doom appears, a voice line plays from his direction with the clock ticking, he stays 16 s, then the lightning flashes and he jumps with a new line. Walking up to him or pressing E makes him jump early and cuts the audio cleanly. Run ctest and commit "Doom voice lines and ticking clock".
