#pragma once

#include "sanctum/NavigationController.hpp"
#include "sanctum/Portal.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sanctum {

// How a model's target size is applied.
enum class SizeMode {
    Height, // scaled to this height, base centred on `position` (base on the floor)
    Width   // scaled so its widest horizontal side has this width, centred on `position`
};

// One entry in a scene's model table. A model that is not on disk yet has an empty path:
// the renderer then draws a magenta "MISSING" stand-in box of `standInSize`. When the real
// model arrives, only its table entry changes.
struct ModelSlot {
    std::string name;
    std::string path;          // Relative to assets/; "" = MISSING.
    Vec3 position{};
    float yawDegrees{};        // Turn about +Y (counter-clockwise seen from above).
    float size{1.0F};          // Target size in metres (see SizeMode).
    SizeMode mode{SizeMode::Height};
    float glow{};              // > 0: additive glow with this emissive strength.
    float spinDegreesPerSecond{};
    Vec3 standInSize{1.0F, 1.0F, 1.0F};
    bool placed{true};         // false: reserved for this scene but not placed yet.
    bool roomShell{false};     // The room's own architecture: the fixed views cut it open
                               // (ceiling / +Z wall / +X wall) like a code-built shell.
    float stretchZ{1.0F};      // Extra scale along the model's Z after sizing (Height mode).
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
// Model placement point: the set's base centre. Turned 20 degrees, the set's real outline
// (measured from its vertices: 0.925 m x 0.722 m) is centred 0.0251 m towards -X and
// 0.0218 m towards -Z of that point, so the point is shifted back by the same amount.
[[nodiscard]] Vec3 libraryBookSetPosition();
// The book set on the reading table (2.5 m, 40 degrees; onInteract is supplied by the caller).
[[nodiscard]] Interactable makeMagicBookSetInteractable(std::function<void()> onInteract);

// The four pillar portals of the Relic Room (two per long wall).
[[nodiscard]] const std::vector<Portal>& relicRoomPortals();
// The open spellbook on its stone block (onInteract is supplied by the caller).
[[nodiscard]] Interactable makeSpellbookInteractable(std::function<void()> onInteract);

// A placeholder world behind a portal: a 12 m x 12 m room with one light, a tint and a
// return portal.
struct PortalWorld {
    std::string id;                 // Destination scene id (matches Portal::destination).
    std::string label;              // Shown in the HUD.
    std::array<float, 3> tint{1.0F, 1.0F, 1.0F};
    SceneLayout layout;
    Vec3 lightPosition{};
    std::array<float, 3> lightColor{1.0F, 1.0F, 1.0F};
    Portal returnPortal;
};

using SceneFactory = std::function<PortalWorld()>;

// Portal name -> factory for the scene behind it. Swapping a placeholder for a real world
// is one line: registry.add("Portal E-north", &makeMyRealWorld);
class DestinationRegistry {
public:
    void add(const std::string& portalName, SceneFactory factory);
    [[nodiscard]] const SceneFactory* find(const std::string& portalName) const;
    [[nodiscard]] std::size_t size() const { return factories_.size(); }

private:
    std::map<std::string, SceneFactory> factories_;
};

[[nodiscard]] DestinationRegistry defaultDestinations();

} // namespace sanctum
