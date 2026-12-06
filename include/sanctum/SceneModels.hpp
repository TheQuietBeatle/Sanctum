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

[[nodiscard]] const std::vector<ModelSlot>& relicRoomModels();
[[nodiscard]] const std::vector<ModelSlot>& libraryModels();

// The player character (Doctor Strange, rigged glTF, drawn in its rest A-pose without
// skinning). It is not a scene model: it is in neither table above and follows the player in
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
// Library medieval window: on the east wall at gallery level, 3.6 m tall (1.46 m wide).
constexpr float libraryWindowWallX = 8.66F;
constexpr float libraryWindowSill = 5.4F;
constexpr float libraryWindowHeight = 3.6F;
constexpr float libraryWindowZ = 3.0F;
[[nodiscard]] Vec3 libraryWindowBase();
// Library wall torch: bounding-box base on the west middle pier, and its flame (light) point.
constexpr float libraryTorchHeight = 0.80F; // with its flame cards; the torch itself is 0.6 m
[[nodiscard]] Vec3 libraryTorchBase();
[[nodiscard]] Vec3 libraryTorchFlame();
// Model placement point: the set's base centre. Turned 20 degrees, the set's real outline
// (measured from its vertices: 0.925 m x 0.722 m) is centred 0.0251 m towards -X and
// 0.0218 m towards -Z of that point, so the point is shifted back by the same amount.
[[nodiscard]] Vec3 libraryBookSetPosition();
// The book set on the reading table (2.5 m, 40 degrees; onInteract is supplied by the caller).
[[nodiscard]] Interactable makeMagicBookSetInteractable(std::function<void()> onInteract);

// The open spellbook on its stone block (onInteract is supplied by the caller).
[[nodiscard]] Interactable makeSpellbookInteractable(std::function<void()> onInteract);

// A picture in one of the Relic Room's four stone frames (two per long wall): a photo of
// another place, like a window of the Sanctum looking out to another city. The panel fills
// the frame's opening; the image is fitted inside it without stretching (black letterbox).
struct LocationPicture {
    std::string name;        // "Location 1" .. "Location 4"
    std::string frameModel;  // Model path of the frame, or "" for a stone arch built in code.
    Vec3 center{};           // Centre of the opening (the panel lies in this plane).
    Vec3 normal{0.0F, 0.0F, 1.0F}; // Horizontal; points into the room, where the viewer stands.
    float width{1.0F};       // Opening width, metres.
    float height{1.0F};      // Opening height, metres (floor to top for the arches).
    bool roundTop{false};    // Semicircular top of radius width / 2 (the code-built arches).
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

// Part of the opening an image covers when fitted inside it without stretching: one of the
// two is 1, the other <= 1 (the rest is the black letterbox). Invalid sizes give {1, 1}.
struct PictureFit {
    float width{1.0F};
    float height{1.0F};
};
[[nodiscard]] PictureFit fitPicture(float imageWidth, float imageHeight, float openingWidth, float openingHeight);

} // namespace sanctum
