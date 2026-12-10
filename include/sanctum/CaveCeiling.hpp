// CaveCeiling.hpp
// Declarations for the Relic Room's procedurally generated rock ceiling (see CaveCeiling.cpp).
// Used by NavigationDemoGL.cpp (builds and uploads the mesh) and by the headless tests.
//
#pragma once

#include "sanctum/NavigationController.hpp"

#include <vector>

namespace sanctum {

// The Relic Room's cave ceiling, generated on the CPU (no OpenGL here, so it can be tested):
// a grid over the whole room (one vertex per `step` metres) pushed down into a rough rock
// vault, plus a few hanging rock spikes (stalactites). The demo uploads it with the rocktop
// rock material (RoomBuilder::addMesh).
//
// Height of the rock at (x, z), from the top down:
//  - the vault: `top` in the middle, dipping by `wallDip` towards the walls (smoothly, over
//    `vaultReach` m), so it feels like a cave vault resting on the walls;
//  - layered value noise pushing it further down: large lumps (up to `lumpDepth`, about
//    `lumpScale` m across) and small bumps (up to `bumpDepth`, `bumpScale` m across); both
//    fade to 0 over `wallFade` m at the walls, so the rock meets each wall at exactly
//    top - wallDip;
//  - around the carved wooden ceiling panel (a square of half size `panelHalf` around
//    panelX/panelZ) the rock comes down in a funnel to a lip at `panelLip`, `lipInset` m inside
//    the panel's cut edge, so the rock overlaps that edge; above the rest of the panel it stays
//    at top + 0.05 (out of sight behind the panel).
struct CaveCeilingSpec {
    float minX{-12.0F}, maxX{12.0F}, minZ{-15.0F}, maxZ{15.0F};
    float top{9.0F};
    float step{0.25F};
    float wallDip{0.6F};
    float vaultReach{4.0F};
    float lumpDepth{0.85F};
    float lumpScale{4.0F};
    float bumpDepth{0.1F};
    float bumpScale{0.7F};
    float wallFade{2.5F};
    float panelX{0.0F}, panelZ{0.0F};
    float panelHalf{0.0F};  // 0: no panel
    float panelLip{6.45F};
    float lipInset{0.3F};
    float funnelReach{3.5F};
    float metresPerRepeat{2.0F}; // texture tiling: one repeat per 2 m
    unsigned seed{7U};
};

// A hanging rock spike: where it hangs (x, z), its length below the rock and its base radius.
struct Stalactite {
    float x{}, z{};
    float length{};
    float radius{};
};

// One vertex of the ceiling mesh: position, normal and texture coordinates (u, v).
struct CaveVertex {
    Vec3 position;
    Vec3 normal;   // smooth, pointing out of the rock (down / into the room)
    float u{}, v{};
};

// The finished mesh, ready to upload to the GPU.
struct CaveMesh {
    std::vector<CaveVertex> vertices;
    std::vector<unsigned> indices;      // triangles, front faces seen from the room
    std::size_t ceilingVertexCount{};   // the grid comes first, then the stalactites
    float lowestCeiling{};              // lowest grid point (stalactites excluded)
    float lowestTip{};                  // lowest stalactite tip
};

// Height of the rock above floor point (x, z), and the mesh builder.
[[nodiscard]] float caveCeilingHeight(const CaveCeilingSpec& spec, float x, float z);
[[nodiscard]] CaveMesh buildCaveCeiling(const CaveCeilingSpec& spec, const std::vector<Stalactite>& stalactites);

// The Relic Room's ceiling: its room extents, the carved panel's square (SceneModels.hpp) and
// its stalactites (along the long walls and the end walls, away from the walking routes, all
// tips far above head height).
[[nodiscard]] CaveCeilingSpec relicCaveCeiling();
[[nodiscard]] const std::vector<Stalactite>& relicStalactites();

} // namespace sanctum
