// SceneModels.hpp
// Which imported models make up each scene and where they are placed (the model tables), plus
// the measured sizes and positions of props that the lighting, interactions and tests also
// need. Implemented in SceneModels.cpp; read by NavigationDemoGL.cpp, CaveCeiling.cpp and the
// tests. Plain data, no OpenGL.
//
#pragma once

#include "sanctum/Interactable.hpp"
#include "sanctum/NavigationController.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace sanctum {

// How a model's target size is applied.
enum class SizeMode {
    Height, // scaled to this height, base centred on `position` (base on the floor)
    Width   // scaled so its widest horizontal side has this width, centred on `position`
};

// One entry in a scene's model table: a downloaded model under assets/ and where it goes.
// (Spec, Scenes: each model is placed by its own model matrix; the demo builds that matrix from
// position, yawDegrees and size.)
struct ModelSlot {
    std::string name;
    std::string path;          // Relative to assets/.
    Vec3 position{};
    float yawDegrees{};        // Turn about +Y (counter-clockwise seen from above).
    float size{1.0F};          // Target size in metres (see SizeMode).
    SizeMode mode{SizeMode::Height};
    float glow{};              // > 0: additive glow with this emissive strength.
    float spinDegreesPerSecond{};
    bool placed{true};         // false: reserved for this scene but not placed yet.
    bool roomShell{false};     // The room's own architecture: the fixed views cut it open
                               // (ceiling / +Z wall / +X wall) like a code-built shell.
    float stretchZ{1.0F};      // Extra scale along the model's Z after sizing (Height mode).
    bool ceilingFeature{false}; // hidden in the Top view, like the ceiling it hangs from
    float scaleY{1.0F};        // Extra vertical scale (Width mode).
};

// The model tables of the two scenes.
[[nodiscard]] const std::vector<ModelSlot>& relicRoomModels();
[[nodiscard]] const std::vector<ModelSlot>& libraryModels();

// The player character (Doctor Strange, rigged glTF; NavigationDemoGL.cpp loads it with its
// skeleton and PlayerRig animates the walk on the GPU). It is not a scene model: it is in neither table above and follows the player in
// every scene. In its rest pose it faces +X, so it is turned by playerModelYawOffsetDegrees
// to face -Z (the player's forward at yaw 0).
inline constexpr const char* playerModelPath = "models/doctor_strangetexturedrigged/scene.gltf";
constexpr float playerModelHeight = 1.85F;
constexpr float playerModelYawOffsetDegrees = 90.0F;

// Magic book set (assets/models/magic_book_set): one model of fourteen books and loose
// papers, modelled 0.943 x 0.252 x 0.650 m with its tallest upright book 0.248 m, so it is
// kept at real size. It lies on the reading table turned 20 degrees, its base on the tabletop.
constexpr float libraryBookSetHeight = 0.2521F;
constexpr float libraryBookSetYawDegrees = 20.0F;
// Where the set's footprint is centred on the tabletop (x/z), and the table top (y).
[[nodiscard]] Vec3 libraryBookSetCenter();

// Relic Room altar: the stone column with its shaft cut down, at the room centre.
constexpr float relicAltarHeight = 1.12F; // 1.0 m wide at this height
// Relic Room carved ceiling (wooden dome scan): scale 0.85 (19.151 model units wide),
// flattened vertically by relicCeilingScaleY so it sits higher above the 6 m rotunda,
// drawn only inside a square of +-relicCeilingHalfSize around its centre (axis-aligned once
// turned), set into the cave rock, which comes down to relicCeilingRockLip over its cut edge
// (the edge's lowest point is about 7.67 m, half of it is below 8.07 m; CaveCeiling.hpp).
constexpr float relicCeilingWidth = 19.151F * 0.85F;
constexpr float relicCeilingScaleY = 0.50F;
constexpr float relicCeilingYawDegrees = -25.5F;
constexpr float relicCeilingHalfSize = 5.8F;
constexpr float relicCeilingRockLip = 7.7F;
[[nodiscard]] Vec3 relicCeilingCenter();
// Cave Entrance Wall Scan: used as the four walls of the Relic Room (drawn separately from the
// table so it can appear on all four sides without repeating in relicRoomModels()).
inline constexpr const char* relicCaveWallModelPath = "models/cave_entrance_wall_scan/scene.gltf";

// Library medieval window: on the east wall at gallery level, 3.6 m tall (1.46 m wide).
constexpr float libraryWindowWallX = 8.66F;
constexpr float libraryWindowSill = 5.4F;
constexpr float libraryWindowHeight = 3.6F;
constexpr float libraryWindowZ = 3.0F;
[[nodiscard]] Vec3 libraryWindowBase();

// Library table candle cluster: on the reading table beside the magic book set.
constexpr float libraryTableCandleHeight = 0.28F;
[[nodiscard]] Vec3 libraryTableCandleBase();
// Library wall torch: bounding-box base on the west middle pier, and its flame (light) point.
constexpr float libraryTorchHeight = 0.80F; // with its flame cards; the torch itself is 0.6 m
[[nodiscard]] Vec3 libraryTorchBase();
[[nodiscard]] Vec3 libraryTorchFlame();
// Library antique chandelier: centred over the reading table, 1.20 m across, bottom ~3.80 m
// above the floor, hung from the nave vault (y = 10.01 m) by a thin iron chain.
constexpr float libraryChandelierWidth = 1.20F;
constexpr float libraryChandelierBottomY = 3.80F;
constexpr float libraryChandelierVaultY = 10.01F;
[[nodiscard]] Vec3 libraryChandelierCenter();
[[nodiscard]] Vec3 libraryChandelierFlame();
// Model placement point: the set's base centre. Turned 20 degrees, the set's real outline
// (measured from its vertices: 0.925 m x 0.722 m) is centred 0.0251 m towards -X and
// 0.0218 m towards -Z of that point, so the point is shifted back by the same amount.
[[nodiscard]] Vec3 libraryBookSetPosition();
// The book set on the reading table (2.5 m, 40 degrees; onInteract is supplied by the caller).
// These three make...Interactable() helpers are only used by the tests; the demo's E targets use
// the per-object ranges and angles in InteractionConfig.hpp.
[[nodiscard]] Interactable makeMagicBookSetInteractable(std::function<void()> onInteract);

// The open spellbook on its stone block (onInteract is supplied by the caller).
[[nodiscard]] Interactable makeSpellbookInteractable(std::function<void()> onInteract);

// The Relic Room treasure chest (2.5 m, 40 degrees; onInteract is supplied by the caller).
[[nodiscard]] Interactable makeRelicChestInteractable(std::function<void()> onInteract);

// A picture in one of the Relic Room's four stone frames (two per long wall): a photo of
// another place, like a window of the Sanctum looking out to another city. The photo is the
// only surface in the opening: it fills the whole opening (an arch's round top too), set
// `frontOffset` m in front of `center` along the normal, 1.5 cm behind the frame's front face,
// and the image covers it without stretching (the overflow is cropped, centred).
struct LocationPicture {
    std::string name;        // "Location 1" .. "Location 4"
    std::string frameModel;  // Model path of the frame, or "" for a stone arch built in code.
    Vec3 center{};           // Centre of the opening (the panel lies in this plane).
    Vec3 normal{0.0F, 0.0F, 1.0F}; // Horizontal; points into the room, where the viewer stands.
    float width{1.0F};       // Opening width, metres.
    float height{1.0F};      // Opening height, metres (floor to top for the arches).
    bool roundTop{false};    // Semicircular top of radius width / 2 (the code-built arches).
    float frontOffset{0.0F}; // The photo's plane: center + normal * frontOffset.
};

// The frames' pictures come from one folder, assets/portals: its images (.jpg, .jpeg, .png,
// any case) sorted alphabetically by file name, the first in frame 1 and so on. Dropping,
// removing or renaming images there changes the frames on the next run, with no code change;
// frames left without an image show a "location N" placeholder.
inline constexpr const char* portalPicturesFolder = "portals";
// The images directly in `folder`, sorted alphabetically (case-insensitive). Empty if the
// folder does not exist.
[[nodiscard]] std::vector<std::filesystem::path> listPortalImages(const std::filesystem::path& folder);
[[nodiscard]] const std::vector<LocationPicture>& relicRoomPictures();

// "Cover" fit: the part of the image shown when it fills the whole opening without
// stretching. Fractions of the image's width and height: one is 1, the other <= 1 (that side
// is cropped, centred). Invalid sizes give {1, 1}.
struct PictureCrop {
    float width{1.0F};
    float height{1.0F};
};
[[nodiscard]] PictureCrop coverPicture(float imageWidth, float imageHeight, float openingWidth, float openingHeight);

// Code-built picture arches: 0.45 m frame, 0.7 m deep, centred on the picture's centre.
constexpr float pictureArchFrameWidth = 0.45F;
constexpr float pictureArchDepth = 0.7F;
// The photo sits this far behind its frame's front face.
constexpr float pictureInset = 0.015F;

} // namespace sanctum
