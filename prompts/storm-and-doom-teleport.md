Two changes in the Library: a green lightning storm, and Doom teleporting continuously instead of fading in and out.

PART 1: Green lightning storm
1. StormSystem class (all values in a StormConfig struct for the horror teammate):
   - Random strikes every 6–15 s. Each strike is 2–3 quick flashes over about 0.4 s (on 60 ms, off 80 ms, on 120 ms, then fade), not one smooth pulse.
   - During a flash: a green directional "lightning light" (colour (0.35, 1.0, 0.45), intensity up to 2.5) shining in through the windows at a steep angle, and ambient briefly raised to about 0.06. Everything else stays dark between flashes.
   - Windows and the medieval window glass (and any skylight or opening that looks outside) flash bright green-white at the same time (emissive boost), so the light visibly comes from outside.
2. Visible bolt: outside the windows, draw a jagged bolt (recursive midpoint displacement from sky to ground, 5–6 levels, 2–3 small branches) as additive camera-facing quads or GL_LINES with a glow, in green (0.5, 1.0, 0.6) with a white core. A new random shape on every strike, visible only during the flash. It only has to be seen through the windows. If the Library has no windows to the outside, tell me and skip the bolt.
3. Rain and thunder:
   - Optional faint rain streaks seen through the windows (scrolling texture on a quad behind the glass) if it's quick to add.
   - Thunder: leave a playThunder(delaySeconds) hook for the sound teammate, called 0.5–2.5 s after each flash.
4. A subtle green screen flash (the vignette effect, tinted green, low strength) at each strike.
5. Debug key F9 forces a strike now.

PART 2: Doom teleports continuously (replaces Hidden -> Appearing -> Watching -> Vanishing)
1. Doom is always present at one of the 8 spawn points. There is no hidden state and no fade.
2. He teleports to a different spawn point:
   - every 5–10 s, or
   - immediately when the player looks straight at him for 1.5 s, or comes within 3 m, or presses E on him.
3. Each teleport is synced with a lightning strike: trigger a storm strike, and during the first bright flash (the 60 ms "on") move him instantly to the new point, so the player only sees him in a different place when the light comes back. Add a short green flash at both his old and new position (a point light burst of 0.3 s plus the halo flaring) so you can see where he went.
4. Choosing the next point: prefer points 5–14 m from the player. Allow points in view too (he's suddenly somewhere else in front of you). Never the same point twice in a row, and never within 3 m of the player.
5. He always turns to face the player (yaw, smooth). The halo stays on all the time. The blocked circle and E target move with him.
6. Keep onDoomSeen and playSting() firing when he lands somewhere visible. F7 forces a teleport, F8 turns him on or off.
7. The extra random storm strikes from Part 1 still happen on their own, so not every flash means he moved.

Build x64-Debug, run, and check in first person, third person and Top view: lightning flashes green through the windows with a visible bolt, the room goes dark again between strikes, and Doom jumps between points at every one of his teleports without ever fading out, always facing me with the halo on. Run ctest and commit "Green lightning storm and teleporting Doom".
