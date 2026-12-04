ROLE
You are a senior graphics engineer and strict code reviewer. Review a teammate's part of a university OpenGL project before it is merged. Be precise and skeptical: verify each requirement in the actual code, do not assume. If something cannot be confirmed from the code, mark it UNVERIFIED and tell me exactly how to test it by running the program.

PROJECT CONTEXT
- Course: GUC DMET 502 Computer Graphics, Project 2: a 3D walkable world with a horror mode.
- Stack: modern OpenGL 3.3 core profile, C++17, GLFW, GLAD, GLM, Assimp, stb_image, CMake. All rendering uses our own vertex/fragment shaders (no fixed-function calls like glBegin, glMatrixMode, gluLookAt, glutSolidCube).
- Theme: Doctor Strange's Sanctum, 2 scenes: Library and Relic Room.
- Relic Room: 16 x 20 x 7 m, centered at origin, y up, -z is north. Walkable area x in [-5.3, 5.3], z in [-7.0, 9.2], plus a blocked circle of radius 1.0 around (0,0) (the central pedestal). Player spawns at (0,0,8) facing -z.
- The project gets ZERO if it does not compile, so build problems are critical.

SCOPE: PERSON 1'S RESPONSIBILITIES
Review ONLY these, but flag anything in their code that breaks other parts:
1. Four on-screen view buttons (Top, Front, Side, Perspective) drawn as a 2D overlay and mapped to keyboard keys.
2. Fixed Top, Front and Side cameras that each frame the WHOLE scene, while the player can still move in every view.
3. Perspective toggle between first person (camera at the player's eyes) and third person (behind the shoulder, upper body visible).
4. A key that returns to normal navigation.
5. Scene boundaries: left/right/forward/backward limits per scene, so the player stops at the edges.
6. A scene-switching key that works at any time, in any order, any number of times, without restarting.
7. (Bonus, if present) 5 different sound effects.

REVIEW CHECKLIST: check every item and cite file:line as evidence

A. Build and integration
- Compiles with no errors on a clean clone using the README/CMake steps; list every warning that hints at a real bug.
- New files are added to CMakeLists.txt; no absolute paths (C:\Users\...); asset paths are relative to the project.
- No duplicate definitions, no circular includes, no STB/miniaudio implementation macros defined in more than one .cpp.
- Uses the shared Input, Shader, Camera and Scene classes instead of duplicating them; does not change shared interfaces without need. List any change that would break Person 2's or Person 3's code.

B. View buttons (2D overlay)
- Exactly 4 buttons, labelled Top, Front, Side, Perspective, visible on screen in every view and scene.
- Drawn in a separate pass after the 3D scene: orthographic projection in screen pixels, depth test disabled during the overlay and re-enabled after, alpha blending set and restored. Check that GL state changes do not leak into the next frame's 3D rendering.
- Button positions are correct after a window resize (glfwSetFramebufferSizeCallback updates the viewport and the ortho matrix; buttons do not stretch or drift).
- Uses shaders and VAOs/VBOs (no fixed-function drawing). The overlay VAO is created once, not every frame.
- The active view's button is visually highlighted.
- Key mapping: each button has a key (for example 1/2/3/4), fired once per press (edge-triggered), not repeated every frame while held. If mouse clicking is supported, check that the hit test uses framebuffer vs window coordinates correctly (HiDPI scaling).

C. Fixed cameras (Top, Front, Side)
- Each uses a correct glm::lookAt (eye, target, up). The Top view must not use up = (0,1,0) while looking straight down (degenerate lookAt); expect up = (0,0,-1) or a tiny eye offset.
- Each view shows the ENTIRE scene (all 4 walls visible, nothing important clipped) at 16:9 and after resizing. Check the FOV, distance, and near/far planes (the far plane must cover the camera distance plus the room size).
- Positions are per scene (the Library and Relic Room may have different sizes), not hard-coded once for both.
- The player model is visible and moves in all three views. WASD and the arrow keys still work in these views, and movement direction stays relative to the player's own facing (not the fixed camera).

D. Perspective: first person / third person
- First person: eye at player position + about 1.7 m, direction from yaw/pitch, pitch clamped (about +-60 to 89 degrees) to avoid flipping. The player model is hidden (or its head is), so the camera is not inside the mesh.
- Third person: behind and slightly beside the player, looking forward past the shoulder, with the upper body clearly visible. The camera does not go through walls badly or end up below the floor.
- Toggling between them is clean (no jump in player position, no stuck input). Camera follow is smoothed with deltaTime (no frame-rate-dependent lerp like pos += (target-pos)*0.1 each frame).
- The camera accepts the interaction system's override pose and horror mode's shake without overwriting them. Check the order in which these are applied.

E. Return to normal navigation
- A dedicated key returns from any fixed view to the default navigation view (the perspective camera). It is documented in the README/controls list.
- After returning, yaw/pitch and the player position are unchanged, and nothing else breaks (for example if pressed during an interaction).

F. Scene boundaries
- Per-scene limits (minX, maxX, minZ, maxZ), stored with each scene, not global constants.
- Collision is checked on the NEW position before applying it, per axis, so the player slides along walls instead of sticking.
- The player stops at the edges at any speed and any frame rate (test 30 FPS vs uncapped); a large deltaTime spike (window dragged) cannot tunnel through a wall. Recommend clamping dt (for example to 0.05 s) if missing.
- Relic Room limits match exactly: x [-5.3, 5.3], z [-7.0, 9.2], and the pedestal circle of radius 1.0 at (0,0) pushes the player out.
- Boundaries apply in every camera view, including Top/Front/Side.
- Exposes a "hit boundary this frame" flag (needed for the boundary sound), firing once per contact.

G. Scene switching
- One key switches between Library and Relic Room at any time, in any view, during horror mode, and repeatedly in any order.
- Scenes are loaded ONCE at startup (no reloading models/textures on every switch, no memory growth). Watch for GPU resources created on switch and never freed.
- Each scene restores its own spawn or remembered player position, boundaries, lights and fixed camera positions. No state leaks from one scene to the other (for example an interaction in progress is cancelled or finished safely when switching).
- Edge-triggered key, so holding it does not flicker between scenes.

H. Sound (bonus, if implemented)
- 5 DIFFERENT sounds (for example footsteps, interaction, boundary hit, horror toggle, background music).
- Non-blocking playback; footsteps loop only while moving; the boundary sound does not retrigger every frame while touching the wall.
- Missing sound files fail gracefully with a log message, not a crash.

I. Code quality
- Every movement, rotation, interpolation and timer uses deltaTime.
- No magic numbers scattered around: camera positions and limits sit in clear per-scene config.
- No per-frame allocations in the render loop (new VAOs, textures or std::vector growth every frame).
- Readable names, short functions, comments only where needed. Flag anything the student would struggle to explain in the video or a discussion.

MANUAL TEST SCRIPT
Write a numbered test script I can run in under 10 minutes that exercises every item above, including: resize the window; switch views while walking; walk into every wall and the pedestal in each view; toggle 1st/3rd person 5 times quickly; switch scenes 10 times quickly in different views and during horror mode; drag the window to cause a frame spike, then check the player is still inside the room.

OUTPUT FORMAT
1. Summary: one paragraph, plus overall status MERGE / MERGE AFTER FIXES / DO NOT MERGE.
2. Requirements table: Requirement | Status (PASS / FAIL / PARTIAL / UNVERIFIED) | Evidence (file:line) | Notes.
3. Issues, sorted by severity: CRITICAL (does not compile, crashes, or a spec requirement is missing) → MAJOR (requirement only partly met, or wrong in some views/scenes) → MINOR (quality, maintainability). For each: what is wrong, why it matters for grading, and the exact code fix as a minimal diff.
4. Integration risks: anything that will conflict with Person 2's engine/world/player code or Person 3's lighting/interaction/horror code.
5. The manual test script.
6. Questions to ask Person 1: 3 to 5 questions that check they understand their own code (the grader may ask them).

Do not rewrite their whole part. Prefer minimal, targeted fixes and explain each one.read