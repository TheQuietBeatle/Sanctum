# Asset credits

## 3D models (`assets/models`)

| Model | Used in | Author | License |
| --- | --- | --- | --- |
| [Medevial Pillar](https://sketchfab.com/3d-models/medevial-pillar-f674051700af47f2a9f77e1e4b68b9b0) | Relic Room (Portal W-north frame) | [Sousinho](https://sketchfab.com/sousinho) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Magic Ring - Green](https://sketchfab.com/3d-models/magic-ring-green-4ed3858327434583b2bb9e8e4a641a9a) | Relic Room (spell circle) | [Noob Model :D](https://sketchfab.com/koontanch) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Gothic Structures - Round Version](https://sketchfab.com/3d-models/gothic-structures-round-version-88cdaa95723449d4ab8ee64632a2c91a) | Relic Room (rotunda) | [Samuel Francis Johnson (Oneironauticus)](https://sketchfab.com/oneironauticus) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Flying Magic Book](https://sketchfab.com/3d-models/flying-magic-book-95ee5c76e08442a5ad00e2b02a8270b9) | Relic Room (spellbook) | [Organization](https://sketchfab.com/organizationx) | [CC-BY-SA-4.0](http://creativecommons.org/licenses/by-sa/4.0/) |
| [Stylized Medieval Window](https://sketchfab.com/3d-models/stylized-medieval-window-d1f123d0f1864c7f8f1a338309d2020a) | Library (reserved, not placed: the hall has its own windows) | [fresherator2](https://sketchfab.com/fresherator2) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Magic book set](https://sketchfab.com/3d-models/magic-book-set-ee1747b4d426446ba5f14bcf2aec8400) | Library (on the reading table) | [evildeer](https://sketchfab.com/evildeer) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [library](https://sketchfab.com/3d-models/library-7fc61f0d65ee49d0b2904e85d1fa520e) | Library (the whole hall) | [Pasha](https://sketchfab.com/Pasha.) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Wooden Table](https://sketchfab.com/3d-models/wooden-table-f4da357d28184679915a50c19128e1db) | Library (reading table) | [Dasamura](https://sketchfab.com/Dasamura) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |
| [Doctor Strange(Textured)(Rigged)](https://sketchfab.com/3d-models/doctor-strangetexturedrigged-f45da068ab5943d290de77eab4986ed6) | Player character (both scenes) | [CAPTAAINR](https://sketchfab.com/CAPTAAINR) | [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/) |

Changes: the Medevial Pillar textures were resized from 4096 px to 2048 px and saved as
JPG (quality 90). The Magic book set's three 4096 px textures (`DefaultMaterial` base colour,
metallic-roughness and normal) were resized the same way and `scene.gltf` was pointed at the
new `.jpg` files; its other textures were already 2048 px. The library model shipped a second, coincident copy of most of its
geometry with one wood material (`material_1` and `auto`, about 102k triangles), which
z-fights with the textured copy; those meshes and their two textures were removed and
`scene.bin` was repacked (17.6 MB -> 8.6 MB). Nothing else in it was changed. The Doctor Strange model is unchanged on disk (its textures are 256-1024 px); the demo
poses it in its rest pose at load time. Flying Magic Book is CC-BY-SA: any modified version of that model must
keep the same license.

## Textures (`assets/textures`)

| Texture | Used for | Source | License |
| --- | --- | --- | --- |
| Medieval Blocks 03 (2K: diff, nor_gl, rough) | Floors | [Poly Haven](https://polyhaven.com/a/medieval_blocks_03) | CC0 |
| Rock Wall 05 (2K: diff, nor_gl, rough) | Relic Room walls, niches, arches, window frames, portal frames | [Poly Haven](https://polyhaven.com/a/rock_wall_05) | CC0 |
