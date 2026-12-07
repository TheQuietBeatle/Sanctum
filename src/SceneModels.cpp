#include "sanctum/SceneModels.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace sanctum {
namespace {

// Picture frames stand 1.2 m in from the long walls (inner faces at x = +-12).
constexpr float frameX = 10.8F;

} // namespace

const std::vector<ModelSlot>& relicRoomModels() {
    // name, path, position, yaw (deg), size (m), mode, glow, spin (deg/s)
    static const std::vector<ModelSlot> slots{
        // Frame of Location 1 (see relicRoomPictures()).
        {"Picture frame W-north", "models/medevial_pillar/scene.gltf",
         {-frameX, 0.0F, -7.0F}, 0.0F, 5.0F, SizeMode::Height},
        // Glow 1.0 is scaled by RelicRoomLighting::modelGlow (dim in the dark room).
        {"Spell circle", "models/magic_ring_-_green/scene.gltf",
         {0.0F, 0.03F, 0.0F}, 0.0F, 6.0F, SizeMode::Width, 1.0F, 8.6F},
        {"Gothic rotunda", "models/gothic_structures_-_round_version/scene.gltf",
         {0.0F, 0.0F, 0.0F}, 20.0F, 6.0F, SizeMode::Height},
        // Hovers over its stone block, its pages turned towards the room centre.
        {"Flying spellbook", "models/flying_magic_book/scene.gltf",
         {-6.0F, 1.05F, 9.0F}, -33.7F, 0.7F, SizeMode::Height},
        // The altar in the middle of the room, in place of the old code-built pedestal (same
        // blocked circle, r 1.0): the stone column cut down (scene_altar.gltf: the shaft cut, base
        // and capital unchanged; the original is kept), 1.12 m tall, 1.0 m wide. The pedestal
        // spotlight points at its top.
        {"Stone column altar", "models/stone_column/scene_altar.gltf",
         {0.0F, 0.0F, 0.0F}, 0.0F, relicAltarHeight, SizeMode::Height},
        // Carved wooden ceiling (wooden dome scan, simplified by gltfpack to 126k triangles)
        // as the room's ceiling centrepiece: carved face down, turned -25.5 degrees so its
        // carved square is square with the room, the dragon medallion over the altar. Only
        // the clean carved square (relicCeilingHalfSize each way) is drawn, set into the cave
        // rock ceiling, which overlaps its cut edge. See relicCeilingCenter().
        {"Carved wooden ceiling", "models/wooden_dome_from_longfusi/scene_simplified.gltf",
         relicCeilingCenter(), relicCeilingYawDegrees, relicCeilingWidth, SizeMode::Width, 0.0F, 0.0F, true, false,
         1.0F, true, relicCeilingScaleY},
        // Interactive treasure chest on the floor near the east wall, facing -X into the room.
        {"Treasure chest", "models/treasure_chest/scene.gltf",
         relicChestPosition(), relicChestYawDegrees, relicChestHeight, SizeMode::Height},
    };
    return slots;
}

const std::vector<ModelSlot>& libraryModels() {
    // name, path, position, yaw (deg), size (m), mode, glow, spin (deg/s), placed, room shell
    static const std::vector<ModelSlot> slots{
        // The whole room: 3.0 model units tall, scaled by libraryHallScale and stretched
        // along Z by libraryHallStretchZ, bounding box
        // centred on the origin, lowered so the nave floor (0.0075 units up) is at y = 0.
        // NavigationController's Library layout was measured from it.
        {"Library hall", "models/library/scene.gltf",
         {0.0F, -0.0075F * libraryHallScale, 0.0F}, 0.0F, 3.0F * libraryHallScale, SizeMode::Height, 0.0F, 0.0F,
         true, true, libraryHallStretchZ},
        // On the east wall at gallery level, where the moon (high in the east) shines in: the
        // Library's moonlight mask is this window's opening (LibraryLighting).
        {"Medieval window", "models/stylized_medieval_window/scene.gltf",
         libraryWindowBase(), 90.0F, libraryWindowHeight, SizeMode::Height},
        // On the reading table beside the book set: replaces the procedural table candle.
        {"Table candle", "models/candle_light/scene.gltf",
         libraryTableCandleBase(), 0.0F, libraryTableCandleHeight, SizeMode::Height},
        // Reading table on the rug in the nave (blocked box in the Library layout).
        {"Wooden table", "models/wooden_table/scene.gltf",
         {0.0F, 0.0F, libraryDeskZ()}, 0.0F, libraryTableHeight, SizeMode::Height},
        // On the tabletop: its base (bounding-box min y) at the table's top.
        {"Magic book set", "models/magic_book_set/scene.gltf",
         libraryBookSetPosition(), libraryBookSetYawDegrees, libraryBookSetHeight, SizeMode::Height},
        // Wall torch on the west middle pier's east face, in place of the old code-built
        // sconce: 0.80 m including its flame cards (the torch itself 0.6 m), its wall plate
        // (the model's -Z side) against the pier, so yaw +90 points it into the nave. Its
        // flickering candle light (LibraryLighting candles[3]) sits on the flame.
        {"Wall torch", "models/torch/scene.gltf",
         libraryTorchBase(), 90.0F, libraryTorchHeight, SizeMode::Height},
        // Antique chandelier hung from the nave vault above the reading table (hidden in Top view).
        {"Antique chandelier", "models/antique_chandelier/scene.gltf",
         libraryChandelierCenter(), 0.0F, libraryChandelierWidth, SizeMode::Width, 0.0F, 0.0F,
         true, false, 1.0F, true},
    };
    return slots;
}

Vec3 relicCeilingCenter() {
    // Width mode centres the model's bounding box on this point. Measured from the scan
    // (horizontal scale 0.85, vertical scale relicCeilingScaleY = 0.50): its highest point is
    // 1.934 * 0.50 = 0.967 m above the box centre, so the centre at 8.00 puts the top ~3.3 cm
    // under the 9 m ceiling; inside the drawn square the panel stays above ~7.64 m (1.64 m
    // above the 6.0 m rotunda). The dragon medallion sits 0.13 m off the box centre: after the
    // turn, this offset centres it over the altar at (0, 0).
    return {0.059F, 8.00F, 0.113F};
}

Vec3 libraryWindowBase() {
    // East wall at gallery level: its inner face is at x = 8.66 (measured on the hall model,
    // y 5.1-9.3). The window (0.22 m deep at this size) stands just in front of it.
    return {libraryWindowWallX - 0.13F, libraryWindowSill, libraryWindowZ};
}

Vec3 libraryTableCandleBase() {
    // At the +X end of the reading table beside the magic book set (tabletop at libraryTableHeight).
    return {0.62F, libraryTableHeight, libraryDeskZ() + 0.18F};
}

Vec3 libraryTorchBase() {
    // Measured: the plate (model z = 0) is 0.264 model units behind the bounding box centre,
    // i.e. 0.148 m at this size, and the pier's east face is at x = -6.344 (model -1.220).
    // The bounding box bottom (the plate's lower end) at 1.5 m puts the torch cup at about 2.0 m.
    constexpr float pierFaceX = (-1.287F + 0.067F) * libraryHallScale;
    return {pierFaceX + 0.148F, 1.5F, -0.656F * libraryHallScaleZ};
}

Vec3 libraryTorchFlame() {
    // The model point (0, 0.80, 0.45) above the cup: 0.626 m over the box bottom, 0.107 m out
    // from the box centre.
    const Vec3 b = libraryTorchBase();
    return {b.x + 0.107F, b.y + 0.626F, b.z};
}

Vec3 libraryChandelierCenter() {
    // Width mode centres the bounding box (size 1073.71 x 2135.10 x 934.66). At width 1.20 m,
    // half height is 1.193 m; placing the centre at y = 4.99 m puts the bottom at 3.80 m.
    constexpr float s = libraryChandelierWidth / 1073.7099F;
    constexpr float halfHeight = 0.5F * 2135.1049F * s;
    return {0.0F, libraryChandelierBottomY + halfHeight, libraryDeskZ()};
}

Vec3 libraryChandelierFlame() {
    // The model's flame ring sits at model y = 590 (box midpoint is y = 1176.17).
    constexpr float s = libraryChandelierWidth / 1073.7099F;
    const Vec3 c = libraryChandelierCenter();
    return {c.x, c.y + (590.0F - 1176.1715F) * s, c.z};
}

Vec3 libraryBookSetCenter() {
    // Towards -X so the table candle has room at the +X end; the turned set is 0.925 x 0.722 m
    // on a 1.81 x 0.86 m top, leaving 0.29 m (-X), 0.60 m (+X) and 0.07 m (each Z side).
    return {-0.15F, libraryTableHeight, libraryDeskZ()};
}

Vec3 libraryBookSetPosition() {
    const Vec3 c = libraryBookSetCenter();
    return {c.x + 0.0251F, c.y, c.z + 0.0218F};
}

Interactable makeMagicBookSetInteractable(std::function<void()> onInteract) {
    const Vec3 c = libraryBookSetCenter();
    return {"Magic book set", {c.x, c.y + 0.12F, c.z}, 2.5F, 40.0F, std::move(onInteract)};
}

Interactable makeSpellbookInteractable(std::function<void()> onInteract) {
    return {"Spellbook", {-6.0F, 1.3F, 9.0F}, 2.5F, 40.0F, std::move(onInteract)};
}

Interactable makeRelicChestInteractable(std::function<void()> onInteract) {
    const Vec3 p = relicChestPosition();
    return {"Treasure chest", {p.x, p.y + 0.35F, p.z}, 2.5F, 40.0F, std::move(onInteract)};
}

std::vector<std::filesystem::path> listPortalImages(const std::filesystem::path& folder) {
    auto lower = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    };
    std::vector<std::filesystem::path> images;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return images;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = lower(entry.path().extension().string());
        if (ext == ".jpg" || ext == ".jpeg" || ext == ".png") images.push_back(entry.path());
    }
    std::sort(images.begin(), images.end(), [&](const std::filesystem::path& a, const std::filesystem::path& b) {
        const std::string la = lower(a.filename().string());
        const std::string lb = lower(b.filename().string());
        return la != lb ? la < lb : a.filename().string() < b.filename().string();
    });
    return images;
}

const std::vector<LocationPicture>& relicRoomPictures() {
    // name, frame model, opening centre, normal (into the room), width, height, round top,
    // front offset of the photo. Their images: listPortalImages(assets/portals), in order.
    // Picture 1 is framed by the downloaded pillar gateway; 2-4 by stone arches built in code,
    // whose openings run from the floor to the top of the semicircle (the arch is centred on
    // the picture's centre, so the photo is moved forward to just behind its front face).
    // Picture 1's opening was measured from the pillar model's vertices (placed 5 m tall at
    // (-10.8, 0, -7)): between the jambs' inner faces at z = -7.920 and -6.135, from the floor
    // to the lintel's flat underside at 4.066 m; the jambs' room-side faces are at x = -10.226,
    // and the photo stands pictureInset behind them.
    constexpr float archFront = 0.5F * pictureArchDepth - pictureInset;
    static const std::vector<LocationPicture> pictures{
        {"Location 1", "models/medevial_pillar/scene.gltf",
         {-10.226F - pictureInset, 2.033F, -7.0275F}, {1.0F, 0.0F, 0.0F}, 1.785F, 4.066F, false},
        {"Location 2", "", {frameX, 1.975F, -7.0F}, {-1.0F, 0.0F, 0.0F}, 2.2F, 3.95F, true, archFront},
        {"Location 3", "", {-frameX, 1.875F, 5.0F}, {1.0F, 0.0F, 0.0F}, 2.0F, 3.75F, true, archFront},
        {"Location 4", "", {frameX, 1.675F, 5.0F}, {-1.0F, 0.0F, 0.0F}, 1.8F, 3.35F, true, archFront},
    };
    return pictures;
}

PictureCrop coverPicture(float imageWidth, float imageHeight, float openingWidth, float openingHeight) {
    const bool valid = std::isfinite(imageWidth) && std::isfinite(imageHeight) && std::isfinite(openingWidth) &&
                       std::isfinite(openingHeight) && imageWidth > 0.0F && imageHeight > 0.0F &&
                       openingWidth > 0.0F && openingHeight > 0.0F;
    if (!valid) {
        return {};
    }
    const float imageAspect = imageWidth / imageHeight;
    const float openingAspect = openingWidth / openingHeight;
    if (imageAspect >= openingAspect) {
        return {openingAspect / imageAspect, 1.0F}; // wider than the opening: crop the sides
    }
    return {1.0F, imageAspect / openingAspect};     // taller: crop top and bottom
}

} // namespace sanctum
