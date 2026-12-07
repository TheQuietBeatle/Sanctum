# REQUIREMENTS — DMET 502 Project 2 (3D World Navigation), Sanctum

Spec file: `DMET502 - Project 2 Description Project 1.pdf` (5 pages, uploaded to the project thread; no spec file exists in the repo).
Repo audited: `TheQuietBeatle/Sanctum`, branch `main` + local `audit-fixes.md` updates (2026-12-07).
Status key: <span style="color: #2ea043">**Green**</span> = Done (`68`), <span style="color: #cf222e">**Red**</span> = Not Done / Partial / Unverified (`29`).
Page map: p1 Overview, Scenes, Keyboard navigation · p2 Object Interactions, player model, scene switching · p3 Camera, View buttons, Lighting · p4 Horror effect, Bonus, Video · p5 Video sequence, Technical constraints, Submission.

Roles: the spec has one actor, the **Player** (the person running the game). The **Team** is the actor for deliverables. There are no accounts, logins or permissions in this project, so the Permissions category is empty (see note at the end).

## Requirements

| ID | Category | Requirement (one testable sentence) | Status | Role | Source (section/page + quote under 15 words) | Priority |
|---|---|---|---|---|---|---|
| R01 | Scenes / data | <span style="color: #2ea043">The world is built from imported 3D models.</span> | <span style="color: #2ea043">Done</span> | Team | Scenes p1: "The world must be built from imported 3D models." | Must |
| R02 | Scenes / data | <span style="color: #2ea043">Models are loaded at run time from external model files (.obj, .fbx or similar).</span> | <span style="color: #2ea043">Done</span> | Team | Scenes p1: "Load models from external files, such as .obj or .fbx." | Must |
| R03 | Scenes / data | <span style="color: #2ea043">Every model in the scenes is textured; flat colours alone do not count.</span> | <span style="color: #2ea043">Done</span> | Team | Scenes p1: "Apply textures to every model. Flat colors alone do not meet" | Must |
| R04 | Scenes / data | <span style="color: #2ea043">Each model is placed by its own model matrix (translation, rotation, scale).</span> | <span style="color: #2ea043">Done</span> | Team | Scenes p1: "Place each model using its own model matrix" | Must |
| R05 | Scenes / data | <span style="color: #2ea043">Each scene has a ground surface the player moves across.</span> | <span style="color: #2ea043">Done</span> | Player | Scenes p1: "Include a ground surface so the player has something to move across." | Must |
| R06 | Scenes / data | <span style="color: #2ea043">In each scene the player cannot move past the left, right, forward or backward boundary.</span> | <span style="color: #2ea043">Done</span> | Player | Scenes p1: "the player cannot move outside of these boundaries" | Must |
| R07 | Scenes / data | <span style="color: #2ea043">The world has two different rooms (scenes) from the same theme.</span> | <span style="color: #2ea043">Done</span> | Team | Overview p1: "Build two different rooms (venues or scenes) from the chosen theme." | Must |
| R08 | Scenes / data | <span style="color: #2ea043">The team chose one theme for the world.</span> | <span style="color: #2ea043">Done</span> | Team | Overview p1: "Choose the theme, such as a museum, a garden" | Must |
| R09 | Scenes / data | <span style="color: #cf222e">Scene 1 (Library) contains at least 8 imported 3D models.</span> | <span style="color: #cf222e">Not Done (7/8)</span> | Team | Object Interactions p2: "Each scene must consist of a minimum of 8 imported 3D models." | Must |
| R10 | Scenes / data | <span style="color: #cf222e">Scene 2 (Relic Room) contains at least 8 imported 3D models.</span> | <span style="color: #cf222e">Not Done (7/8)</span> | Team | Object Interactions p2: "Each scene must consist of a minimum of 8 imported 3D models." | Must |
| R11 | Scenes / data | <span style="color: #2ea043">No model file is used in both scenes.</span> | <span style="color: #2ea043">Done</span> | Team | Object Interactions p2: "No repeated models are allowed between scenes" | Must |
| R12 | Scenes / data | <span style="color: #cf222e">No model is repeated within the same scene.</span> | <span style="color: #cf222e">Not Done (OQ-1)</span> | Team | Object Interactions p2: "or within the same scene." | Must |
| R13 | Scenes / data | <span style="color: #cf222e">Each scene looks realistic, not a random arrangement of objects.</span> | <span style="color: #cf222e">Unverified (MT-13)</span> | Team | Object Interactions p2: "Each scene must look realistic, not just a random arrangement" | Must |
| R14 | Scenes / data | <span style="color: #2ea043">A player model that fits the theme navigates the scenes.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "a model for the player is required." | Must |
| R15 | Navigation | <span style="color: #2ea043">The player can move around the whole scene using only the keyboard.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard navigation p1: "move around the whole scene using only the keyboard." | Must |
| R16 | Navigation | <span style="color: #2ea043">W / S move the player forward / backward.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard table p1: "W/S Move forward / backward" (given as an example) | Should |
| R17 | Navigation | <span style="color: #2ea043">A / D move the player left / right.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard table p1: "A/D Move left / right" (example) | Should |
| R18 | Navigation | <span style="color: #2ea043">Arrow keys turn the view left, right, up and down.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard table p1: "Arrow keys Turn the view left, right, up, and down" | Should |
| R19 | Navigation | <span style="color: #2ea043">E interacts with the nearest object.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard table p1: "E Interact with the nearest object" | Should |
| R20 | Navigation | <span style="color: #2ea043">Movement is time-based, so speed is the same at any frame rate.</span> | <span style="color: #2ea043">Done</span> | Player | Keyboard navigation p1: "Movement must be time-based" | Must |
| R21 | Navigation | <span style="color: #2ea043">[implicit] Boundaries hold in every camera view. Follows from R06 + R53: movement is allowed in every view, so limits must apply there too.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p1 boundaries and p3 "move the player normally in every view" | Must |
| R22 | Interaction | <span style="color: #2ea043">Four imported models are interactive (read here as four per scene; see OQ-3).</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "Four objects (imported models) must be interactive" | Must |
| R23 | Interaction | <span style="color: #2ea043">[implicit] The Library has four interactive imported models. Follows from the per-scene reading of R22.</span> | <span style="color: #2ea043">Done</span> | Player | p2, per-scene reading | Must |
| R24 | Interaction | <span style="color: #2ea043">[implicit] The Relic Room has four interactive imported models. Follows from the per-scene reading of R22.</span> | <span style="color: #2ea043">Done</span> | Player | p2, per-scene reading | Must |
| R25 | Interaction | <span style="color: #2ea043">An interaction can only start when the player is close to the object.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "triggers an interaction when it comes close to an object." | Must |
| R26 | Interaction | <span style="color: #2ea043">Each interactive object has its own interaction distance.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "Each object must have its own interaction range" | Must |
| R27 | Interaction | <span style="color: #2ea043">Each interactive object has its own required viewing angle.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "defined by a specific distance and viewing angle." | Must |
| R28 | Interaction | <span style="color: #2ea043">An interaction is triggered by pressing a designated key.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "triggered by pressing a designated key" | Must |
| R29 | Interaction | <span style="color: #2ea043">Pressing the interaction key outside the object's distance or angle does nothing.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "outside this range must not trigger any action." | Must |
| R30 | Interaction | <span style="color: #2ea043">The object visibly responds when triggered (moves, rotates, scales or changes colour).</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "The object must visibly respond" | Must |
| R31 | Interaction | <span style="color: #2ea043">The interactions use more than one type of animation.</span> | <span style="color: #2ea043">Done</span> | Team | Object Interactions p2: "Using multiple types of animation is mandatory." | Must |
| R32 | Interaction | <span style="color: #2ea043">Each interactive object has its own predefined camera position and angle.</span> | <span style="color: #2ea043">Done</span> | Team | Object Interactions p2: "its own interaction range and camera position" | Must |
| R33 | Interaction | <span style="color: #2ea043">On trigger, the camera moves automatically to that object's predefined position and angle.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "the camera must automatically move to the predefined position" | Must |
| R34 | Interaction | <span style="color: #cf222e">In the interaction camera, the object occupies most of the view.</span> | <span style="color: #cf222e">Unverified (MT-34)</span> | Player | Object Interactions p2: "the object occupies most of the camera's view." | Must |
| R35 | Interaction | <span style="color: #2ea043">After the interaction, the camera returns to normal navigation.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "the camera must return to normal navigation" | Must |
| R36 | Interaction | <span style="color: #2ea043">After the interaction, the object returns to its initial position, colour and size.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "return to its initial state (reset position, color or size)." | Must |
| R96 | Interaction | <span style="color: #2ea043">[implicit] Every interactive object can be reached within its range from inside the walk boundaries. Otherwise R25 could never be met.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p1 boundaries + p2 interaction range | Must |
| R37 | Scene switching | <span style="color: #2ea043">A keypress switches between the scenes.</span> | <span style="color: #2ea043">Done</span> | Player | Object Interactions p2: "switching between different scenes is done using a keypress." | Must |
| R38 | Scene switching | <span style="color: #2ea043">Scene switching works at any time while the project runs.</span> | <span style="color: #2ea043">Done</span> | Player | p2: "Switching between scenes is done at any time" | Must |
| R39 | Scene switching | <span style="color: #2ea043">The player chooses which scene to go to, with no fixed sequence.</span> | <span style="color: #2ea043">Done</span> | Player | p2: "without following a predefined sequence" | Must |
| R40 | Scene switching | <span style="color: #2ea043">Switching scenes does not need a restart of the application.</span> | <span style="color: #2ea043">Done</span> | Player | p2: "or restarting the application." | Must |
| R41 | Scene switching | <span style="color: #2ea043">[implicit] After a switch the player is placed validly inside the new scene's boundaries. Follows from R06 holding after R37.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p1 + p2 | Must |
| R42 | Camera / UI | <span style="color: #2ea043">A camera is attached to the player character.</span> | <span style="color: #2ea043">Done</span> | Player | Camera p3: "This character has a camera attached to it." | Must |
| R43 | Camera / UI | <span style="color: #2ea043">First-person perspective puts the camera at the player's eyes.</span> | <span style="color: #2ea043">Done</span> | Player | Camera p3: "First-Person Perspective (the camera is the player's eyes)" | Must |
| R44 | Camera / UI | <span style="color: #cf222e">Third-person perspective floats behind or over the shoulder with the upper body visible.</span> | <span style="color: #cf222e">Unverified (MT-44)</span> | Player | Camera p3: "the upper part of the player is visible" | Must |
| R45 | Camera / UI | <span style="color: #2ea043">The screen shows four separate buttons: Top, Front, Side, Perspective.</span> | <span style="color: #2ea043">Done</span> | Player | View Buttons p3: "The screen must show four separate buttons" | Must |
| R46 | Camera / UI | <span style="color: #2ea043">Each view button can be pressed with a keyboard key (mouse in combination is acceptable).</span> | <span style="color: #2ea043">Done</span> | Player | View Buttons p3: "can be pressed using the keyboard keys" | Must |
| R47 | Camera / UI | <span style="color: #2ea043">The Top button shows the scene from directly above.</span> | <span style="color: #2ea043">Done</span> | Player | Table p3: "Top The scene from directly above" | Must |
| R48 | Camera / UI | <span style="color: #2ea043">The Front button shows the scene from the front.</span> | <span style="color: #2ea043">Done</span> | Player | Table p3: "Front The scene from the front" | Must |
| R49 | Camera / UI | <span style="color: #2ea043">The Side button shows the scene from the side.</span> | <span style="color: #2ea043">Done</span> | Player | Table p3: "Side The scene from the side" | Must |
| R50 | Camera / UI | <span style="color: #2ea043">The Perspective button toggles the camera between the two perspective views.</span> | <span style="color: #2ea043">Done</span> | Player | Table p3: "The Camera toggles between two perspective views" | Must |
| R51 | Camera / UI | <span style="color: #cf222e">Each fixed view frames the whole scene.</span> | <span style="color: #cf222e">Unverified (MT-51)</span> | Player | View Buttons p3: "Each view must frame the whole scene." | Must |
| R52 | Camera / UI | <span style="color: #2ea043">The player can return to normal navigation from any view.</span> | <span style="color: #2ea043">Done</span> | Player | View Buttons p3: "The player must also be able to return to normal navigation" | Must |
| R53 | Camera / UI | <span style="color: #2ea043">The player can be moved normally in every view.</span> | <span style="color: #2ea043">Done</span> | Player | View Buttons p3: "move the player normally in every view." | Must |
| R54 | Camera / UI | <span style="color: #2ea043">[implicit] The player model is visible in the fixed views, so movement in those views can be seen. Follows from R53.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p3 | Must |
| R55 | Lighting | <span style="color: #2ea043">The scene uses at least three light sources, each of a different type.</span> | <span style="color: #2ea043">Done</span> | Team | Lighting p3: "at least 3 light sources, each of a different type." | Must |
| R56 | Lighting | <span style="color: #2ea043">One light is directional (e.g. sun or moon).</span> | <span style="color: #2ea043">Done</span> | Team | Lighting table p3: "Directional Sunlight or moonlight across the whole scene" | Must |
| R57 | Lighting | <span style="color: #2ea043">One light is a point light (e.g. lamp or fire).</span> | <span style="color: #2ea043">Done</span> | Team | Lighting table p3: "Point A lamp or fire" | Must |
| R58 | Lighting | <span style="color: #2ea043">One light is a spotlight.</span> | <span style="color: #2ea043">Done</span> | Team | Lighting table p3: "Spotlight A flashlight or stage light" | Must |
| R59 | Lighting | <span style="color: #2ea043">Lighting is calculated in the team's shaders.</span> | <span style="color: #2ea043">Done</span> | Team | Lighting p3: "Lighting must be calculated in your shaders" | Must |
| R60 | Lighting | <span style="color: #cf222e">Each light's effect is clearly visible on the textured models.</span> | <span style="color: #cf222e">Unverified (MT-60)</span> | Player | Lighting p3: "each light's effect must be clearly visible on the textured models" | Must |
| R61 | Lighting | <span style="color: #2ea043">Light colour/intensity changes with keyboard keys or automatically.</span> | <span style="color: #2ea043">Done</span> | Player | Lighting p3: "change their color intensities using keyboard keys, or automatically" | Must |
| R62 | Lighting | <span style="color: #2ea043">[implicit] Both scenes have all three light types. "The scene" in the lighting section applies to each scene.</span> | <span style="color: #2ea043">Done</span> | Team | Derived from p3 (see OQ-5) | Must |
| R63 | Horror | <span style="color: #2ea043">One chosen key toggles the horror effect.</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "Select a keyboard key of your choice that toggles a horror effect" | Must |
| R64 | Horror | <span style="color: #2ea043">The horror effect works in any scene.</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "in any scene" | Must |
| R65 | Horror | <span style="color: #2ea043">The horror effect can be toggled at any point in the game.</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "and at any point throughout the game." | Must |
| R66 | Horror | <span style="color: #2ea043">Horror mode includes camera movement (e.g. shake).</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "Camera movement (for example: the camera shakes)" | Must |
| R67 | Horror | <span style="color: #2ea043">Horror mode includes light effects and animations (e.g. dimming).</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "Light effects & animations (for example: the light dims" | Must |
| R68 | Horror | <span style="color: #2ea043">Horror mode includes objects animating on their own.</span> | <span style="color: #2ea043">Done</span> | Player | Horror p4: "objects animate slowly on their own without interaction" | Must |
| R69 | Horror | <span style="color: #2ea043">[implicit] Pressing the horror key again turns horror mode off and restores the scene. "Toggles" implies a reversible on/off.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p4 "toggles" | Must |
| R97 | Horror | <span style="color: #2ea043">[implicit] The horror key does not clash with any other control key. Otherwise toggling would trigger another action.</span> | <span style="color: #2ea043">Done</span> | Player | Derived from p4 | Must |
| R70 | Audio (bonus) | <span style="color: #cf222e">Five different sound effects are added to the world.</span> | <span style="color: #cf222e">Not Done (missing SFX files)</span> | Team | Bonus p4: "Five different sound effects are added to the 3D world." | Could |
| R71 | Audio (bonus) | <span style="color: #2ea043">[implicit] A missing or broken sound file does not crash the game. A crash would break the graded build.</span> | <span style="color: #2ea043">Done</span> | Team | Derived from p4 + p5 | Could |
| R72 | Non-functional / technical | <span style="color: #2ea043">The renderer uses OpenGL 3.3 or later in the core profile.</span> | <span style="color: #2ea043">Done</span> | Team | Technical p5: "Use OpenGL 3.3 or later in the core profile" | Must |
| R73 | Non-functional / technical | <span style="color: #2ea043">The project uses its own vertex and fragment shaders.</span> | <span style="color: #2ea043">Done</span> | Team | Technical p5: "with your own vertex and fragment shaders." | Must |
| R74 | Non-functional / technical | <span style="color: #cf222e">AI is not used (see OQ-6).</span> | <span style="color: #cf222e">Unverified (process)</span> | Team | Technical p5: "AI is strictly not allowed." | Must |
| R75 | Non-functional / technical | <span style="color: #2ea043">Additional libraries may be used.</span> | <span style="color: #2ea043">Done</span> | Team | Technical p5: "You may use any additional libraries." | Could |
| R76 | Non-functional / technical | <span style="color: #2ea043">The submitted project compiles with no errors.</span> | <span style="color: #2ea043">Done</span> | Team | Submission p5: "Files with compilation errors will not be graded. It is zero." | Must |
| R77 | Deliverables | <span style="color: #cf222e">A screen recording of the game being played is submitted, 2 to 5 minutes long.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "Your video should be from 2 – 5 minutes" | Must |
| R78 | Deliverables | <span style="color: #cf222e">The video's voiceover describes the game.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "Description of the game" | Must |
| R79 | Deliverables | <span style="color: #cf222e">The voiceover explains the aim of the game.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "The aim of the game" | Must |
| R80 | Deliverables | <span style="color: #cf222e">The voiceover explains how to play.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "How to play it" | Must |
| R81 | Deliverables | <span style="color: #cf222e">The video opens with the university name and logo.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "University name & logo" | Must |
| R82 | Deliverables | <span style="color: #cf222e">Next comes the course name and semester.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "Course name and semester" | Must |
| R83 | Deliverables | <span style="color: #cf222e">Next comes the project name.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "Project name" | Must |
| R84 | Deliverables | <span style="color: #cf222e">Next come the students' names.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p4: "Students' names" | Must |
| R85 | Deliverables | <span style="color: #cf222e">Then the rest of the video content.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p5: "Rest of the video content" | Must |
| R86 | Deliverables | <span style="color: #cf222e">The video ends with a thank-you.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p5: "Thank you" | Must |
| R87 | Deliverables | <span style="color: #cf222e">The video is good enough to be published online.</span> | <span style="color: #cf222e">Not Done</span> | Team | Video p5: "your video can be published online, so do a good job." | Should |
| R88 | Deliverables | <span style="color: #cf222e">Project files are submitted through the course form.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "Submit your project files through this form." | Must |
| R89 | Deliverables | <span style="color: #cf222e">Only source files (.h, .cpp, …) go into a .zip; assets are not required.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "Only .h, .cpp, … files should be submitted in a .zip" | Must |
| R90 | Deliverables | <span style="color: #cf222e">The .zip is uploaded to a drive link.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "uploaded to a drive link." | Must |
| R91 | Deliverables | <span style="color: #cf222e">The zip is named `[Team name]-[Name of one team member].zip`.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "[Team name]-[Name of one team member].zip" | Must |
| R92 | Deliverables | <span style="color: #cf222e">The video is submitted as a separate link in the same form.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "preferable to submit the video as a separate link" | Should |
| R93 | Deliverables | <span style="color: #cf222e">The graders are given access to the drive link.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "Grant us access to the drive link." | Must |
| R94 | Deliverables | <span style="color: #cf222e">Everything is submitted by Saturday, 12 Dec 2026, 11:59 PM.</span> | <span style="color: #cf222e">Not Done</span> | Team | Submission p5: "deadline is on Saturday, December 12, 2026 @ 11:59 PM" | Must |
| R95 | Deliverables | <span style="color: #cf222e">[implicit] The submitted zip alone compiles. R76 is judged on what is submitted (R89), so the build files it needs must be in the zip.</span> | <span style="color: #cf222e">Unverified (MT-76)</span> | Team | Derived from p5 (see OQ-7) | Must |

## Requirement count per category

| Category | Count |
|---|---|
| Scenes / data | 14 (R01–R14) |
| Navigation | 7 (R15–R21) |
| Interaction | 16 (R22–R36, R96) |
| Scene switching | 5 (R37–R41) |
| Camera / UI | 13 (R42–R54) |
| Lighting | 8 (R55–R62) |
| Horror | 8 (R63–R69, R97) |
| Audio (bonus) | 2 (R70–R71) |
| Non-functional / technical | 5 (R72–R76) |
| Deliverables / process | 19 (R77–R95) |
| Permissions | 0 (single-player desktop app, no roles or accounts) |
| Notifications / integrations | 0 (none in the spec) |
| **Total** | **97** (10 tagged `[implicit]`) |

Note on numbering: R96 and R97 were added after the first pass and kept their numbers so the IDs in the audit report stay stable.

## Open Questions

| # | Ambiguity | Reading A | Reading B |
|---|---|---|---|
| OQ-1 | "No repeated models … within the same scene" (p2). | One model file may be drawn several times in a scene (the Library's 12 `candle_light` copies, the Relic Room's 4 cave-wall copies are fine). | Every drawn copy counts as a repeat, so a model may appear only once per scene. |
| OQ-2 | Which models count towards the "minimum of 8 imported 3D models" per scene (p2). | Any imported model drawn in the scene counts, including the room shell (library hall), the stalker (Doom) and the cave wall scan. | Only distinct furniture/objects count; the player model, the room shell or a character like Doom may not count. |
| OQ-3 | "Four objects (imported models) must be interactive" (p2). | Four per scene (8 in total). The repo follows this reading. | Four in total across the world. |
| OQ-4 | "Switching between scenes is done at any time" (p2). | Literally always, including during an interaction close-up. | Any time the player is in normal navigation; blocking it during a 4-second close-up is fine. |
| OQ-5 | "The scene must use at least 3 light sources" (p3). | Each scene needs a directional, a point and a spotlight. | The world as a whole needs the three types. |
| OQ-6 | "AI is strictly not allowed" (p5) versus an earlier project note that "AI use is allowed as long as the team understands the work". | The written spec wins: no AI help in the submitted work. | The instructor allowed AI separately (written or verbal), and that permission applies. The repo holds AI prompt files (`prompts/`, `audit.md`). |
| OQ-7 | "Only .h, .cpp, … files … No assets … are required" (p5) versus "Files with compilation errors will not be graded". | Submit sources plus whatever build files are needed (CMakeLists.txt, `third_party/`), no assets; graders read the code and watch the video. | Strictly only .h/.cpp; graders build it their own way. |
| OQ-8 | Bonus "Five different sound effects" (p4). | Each audio file/clip counts (11 Doom lines, clock, thunder, rain = many). | Each kind of event counts (voice, clock, thunder, rain = 4). |
| OQ-9 | "The object must return to its initial state" (p2) when horror mode makes that object drift on its own. | Back to its true rest pose. | Back to its pre-interaction (drifting) state, so the drift carries on. |
| OQ-10 | Arrow keys "turn the view … up and down" (p1) in the Top/Front/Side views. | Up/Down only need to work in Perspective. | Up/Down must also do something in the fixed views. |
| OQ-11 | `audit.md` in the repo is a review prompt for Person 1's part with Relic Room numbers (x [-5.3, 5.3], z [-7.0, 9.2], spawn (0,0,8)) that no longer match the code. | It is the intended `audit prompts.md`; its checks apply as written. | It is out of date; its checks apply but its numbers are stale. |
