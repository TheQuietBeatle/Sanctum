// CaveCeiling.cpp
// Builds the Relic Room's rock ceiling mesh in code (see CaveCeiling.hpp): a height-field grid
// shaped by smooth noise, plus cone-shaped stalactites. Pure maths (no OpenGL), so the tests
// can check it; NavigationDemoGL.cpp uploads the result once while building the Relic Room.
#include "sanctum/CaveCeiling.hpp"

#include "sanctum/SceneModels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979F;

// "Smoothstep": 0 below edge0, 1 above edge1, and an S-shaped curve in between (3t^2 - 2t^3),
// so changes start and end gently.
float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

// A repeatable pseudo-random number in [0, 1] for the integer grid point (x, z): the same inputs
// always give the same output, so the cave has the same shape on every run.
float hash(int x, int z, unsigned seed) {
    std::uint32_t bits = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(z) * 668265263U +
                      seed * 2246822519U;
    // mix the bits (xor-shift and multiply) so nearby points give unrelated values
    bits = (bits ^ (bits >> 13U)) * 1274126177U;
    bits ^= bits >> 16U;
    return static_cast<float>(bits & 0xFFFFFFU) / static_cast<float>(0xFFFFFF);
}

// Smooth value noise in [0, 1].
float valueNoise(float x, float z, unsigned seed) {
    // Value noise: a random value at every integer grid corner, blended smoothly in between.
    const float floorX = std::floor(x);
    const float floorZ = std::floor(z);
    const int cellX = static_cast<int>(floorX);
    const int cellZ = static_cast<int>(floorZ);
    const float blendX = smooth(0.0F, 1.0F, x - floorX);
    const float blendZ = smooth(0.0F, 1.0F, z - floorZ);
    // The random values at the 4 corners of the grid cell that contains (x, z).
    const float corner00 = hash(cellX, cellZ, seed);
    const float corner10 = hash(cellX + 1, cellZ, seed);
    const float corner01 = hash(cellX, cellZ + 1, seed);
    const float corner11 = hash(cellX + 1, cellZ + 1, seed);
    // Bilinear interpolation: blend along x on both cell edges, then blend those two along z.
    return (corner00 + (corner10 - corner00) * blendX) + ((corner01 + (corner11 - corner01) * blendX) - (corner00 + (corner10 - corner00) * blendX)) * blendZ;
}

// Small vector helpers (this file does not use glm, so the library stays OpenGL-free).
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 normalized(Vec3 a) {
    const float length = std::sqrt(dot(a, a));
    return length > 1e-12F ? Vec3{a.x / length, a.y / length, a.z / length} : Vec3{0.0F, -1.0F, 0.0F};
}

// Accumulates area-weighted face normals into the vertices of [firstIndex, end).
// Gives each vertex the average direction of the triangles around it, so the rock is lit smoothly.
// The cross product of two triangle edges is longer for bigger triangles, so bigger faces count more.
void smoothNormals(CaveMesh& mesh, std::size_t firstVertex, std::size_t firstIndex) {
    for (std::size_t vertex = firstVertex; vertex < mesh.vertices.size(); ++vertex) mesh.vertices[vertex].normal = {};
    for (std::size_t i = firstIndex; i + 2 < mesh.indices.size(); i += 3) {
        CaveVertex& vertexA = mesh.vertices[mesh.indices[i]];
        CaveVertex& vertexB = mesh.vertices[mesh.indices[i + 1]];
        CaveVertex& vertexC = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 faceNormal = cross(sub(vertexB.position, vertexA.position), sub(vertexC.position, vertexA.position));
        vertexA.normal = add(vertexA.normal, faceNormal);
        vertexB.normal = add(vertexB.normal, faceNormal);
        vertexC.normal = add(vertexC.normal, faceNormal);
    }
    for (std::size_t vertex = firstVertex; vertex < mesh.vertices.size(); ++vertex) {
        mesh.vertices[vertex].normal = normalized(mesh.vertices[vertex].normal);
    }
}

} // namespace

// Returns the height (y) of the rock ceiling above the floor point (x, z); the rule is described in
// CaveCeiling.hpp. Called for every grid vertex and every stalactite base by buildCaveCeiling().
float caveCeilingHeight(const CaveCeilingSpec& spec, float x, float z) {
    // distance from (x, z) to the nearest wall
    const float wallDistance = std::max(0.0F, std::min({x - spec.minX, spec.maxX - x, z - spec.minZ, spec.maxZ - z}));
    const float vault = spec.top - spec.wallDip * (1.0F - smooth(0.0F, spec.vaultReach, wallDistance));
    const float fade = smooth(0.0F, spec.wallFade, wallDistance);
    const float lumps = spec.lumpDepth * (0.7F * valueNoise(x / spec.lumpScale, z / spec.lumpScale, spec.seed) +
                                       0.3F * valueNoise(2.1F * x / spec.lumpScale, 2.1F * z / spec.lumpScale, spec.seed + 1U));
    const float bumps = spec.bumpDepth * valueNoise(x / spec.bumpScale, z / spec.bumpScale, spec.seed + 2U);
    const float rock = vault - fade * (lumps + bumps);
    if (spec.panelHalf <= 0.0F) return rock;

    // Around the carved panel: hidden above it, a lip over its cut edge, then a funnel up to
    // the rough vault.
    // "Square distance" from the panel's centre (max of |dx| and |dz|), because the panel is square.
    const float square = std::max(std::abs(x - spec.panelX), std::abs(z - spec.panelZ));
    const float lip = spec.panelHalf - spec.lipInset;
    if (square < lip - 0.01F) return spec.top + 0.05F;
    const float funnel = smooth(lip, lip + spec.funnelReach, square);
    const float lipRock = spec.panelLip - fade * bumps;
    // blend from the lip height (at the panel) to the rough rock (further away)
    return lipRock + (rock - lipRock) * funnel;
}

// Builds the whole ceiling mesh: the grid first, then one cone per stalactite.
// Called once when the Relic Room is built (and by the tests).
CaveMesh buildCaveCeiling(const CaveCeilingSpec& spec, const std::vector<Stalactite>& stalactites) {
    CaveMesh mesh;
    const int cellsX = static_cast<int>(std::lround((spec.maxX - spec.minX) / spec.step));
    const int cellsZ = static_cast<int>(std::lround((spec.maxZ - spec.minZ) / spec.step));
    const float cellSizeX = (spec.maxX - spec.minX) / static_cast<float>(cellsX);
    const float cellSizeZ = (spec.maxZ - spec.minZ) / static_cast<float>(cellsZ);
    mesh.vertices.reserve(static_cast<std::size_t>((cellsX + 1) * (cellsZ + 1)));
    mesh.lowestCeiling = spec.top + 1.0F;
    for (int j = 0; j <= cellsZ; ++j) {
        for (int i = 0; i <= cellsX; ++i) {
            const float x = spec.minX + cellSizeX * static_cast<float>(i);
            const float z = spec.minZ + cellSizeZ * static_cast<float>(j);
            const float y = caveCeilingHeight(spec, x, z);
            mesh.lowestCeiling = std::min(mesh.lowestCeiling, y);
            mesh.vertices.push_back({{x, y, z}, {}, x / spec.metresPerRepeat, z / spec.metresPerRepeat});
        }
    }
    // vertex index of grid point (i, j): the grid is stored row by row
    auto gridIndex = [cellsX](int i, int j) { return static_cast<unsigned>(j * (cellsX + 1) + i); };
    for (int j = 0; j < cellsZ; ++j) {
        for (int i = 0; i < cellsX; ++i) {
            // (i, j) -> (i + 1, j) -> (i, j + 1) has its normal pointing down: front face from below.
            mesh.indices.insert(mesh.indices.end(), {gridIndex(i, j), gridIndex(i + 1, j), gridIndex(i, j + 1)});
            mesh.indices.insert(mesh.indices.end(), {gridIndex(i + 1, j), gridIndex(i + 1, j + 1), gridIndex(i, j + 1)});
        }
    }
    smoothNormals(mesh, 0, 0);
    mesh.ceilingVertexCount = mesh.vertices.size();

    // Stalactites: slightly irregular cones, the base ring 0.2 m up inside the rock, three
    // rings narrowing to the tip. Cylindrical UVs (around and down, 2 m per repeat).
    constexpr int sides = 10;
    constexpr int rings = 4;
    mesh.lowestTip = spec.top;
    unsigned spikeNumber = 0;
    for (const Stalactite& spike : stalactites) {
        ++spikeNumber;
        const float surface = caveCeilingHeight(spec, spike.x, spike.z);
        const float baseY = surface + 0.2F;
        const float tipY = surface - spike.length;
        const std::size_t firstVertex = mesh.vertices.size();
        const std::size_t firstIndex = mesh.indices.size();
        for (int ringIndex = 0; ringIndex < rings; ++ringIndex) {
            // along: 0 at the base ring, growing toward the tip.
            const float along = static_cast<float>(ringIndex) / static_cast<float>(rings); // 0 base .. tip
            const float y = baseY + (tipY - baseY) * along;
            // the radius shrinks toward the tip (power 1.3: a slightly concave cone)
            const float radius = spike.radius * std::pow(1.0F - along, 1.3F);
            // Tips lean side little, like dripping rock.
            const float leanX = 0.08F * spike.length * along * (hash(static_cast<int>(spikeNumber), 1, spec.seed) - 0.5F);
            const float leanZ = 0.08F * spike.length * along * (hash(static_cast<int>(spikeNumber), 2, spec.seed) - 0.5F);
            for (int side = 0; side <= sides; ++side) {
                const float angle = 2.0F * pi * static_cast<float>(side) / static_cast<float>(sides);
                // Each point on the ring gets a repeatable random radius change of up to +-12.5%, so the cone
                // is not perfectly round. (side % sides: the last point repeats the first, closing the ring.)
                const float jitter = 1.0F + 0.25F * (hash(static_cast<int>(spikeNumber * 31U) + side % sides, ringIndex, spec.seed + 5U) - 0.5F);
                const float jitteredRadius = radius * jitter;
                mesh.vertices.push_back({{spike.x + leanX + jitteredRadius * std::cos(angle), y, spike.z + leanZ + jitteredRadius * std::sin(angle)},
                                         {},
                                         angle * spike.radius / spec.metresPerRepeat,
                                         y / spec.metresPerRepeat});
            }
        }
        const unsigned tip = static_cast<unsigned>(mesh.vertices.size());
        mesh.vertices.push_back({{spike.x + 0.04F * spike.length * (hash(static_cast<int>(spikeNumber), 1, spec.seed) - 0.5F), tipY,
                                  spike.z + 0.04F * spike.length * (hash(static_cast<int>(spikeNumber), 2, spec.seed) - 0.5F)},
                                 {},
                                 0.0F,
                                 tipY / spec.metresPerRepeat});
        mesh.lowestTip = std::min(mesh.lowestTip, tipY);
        // vertex index of point `side` on ring `ringIndex` of this stalactite
        auto ring = [&](int ringIndex, int side) { return static_cast<unsigned>(firstVertex) + static_cast<unsigned>(ringIndex * (sides + 1) + side); };
        auto addOutward = [&](unsigned indexA, unsigned indexB, unsigned indexC) {
            // Keep the winding whose face normal points away from the cone'spec axis.
            const Vec3 positionA = mesh.vertices[indexA].position;
            const Vec3 faceNormal = cross(sub(mesh.vertices[indexB].position, positionA), sub(mesh.vertices[indexC].position, positionA));
            const Vec3 outward{positionA.x - spike.x, 0.0F, positionA.z - spike.z};
            if (dot(faceNormal, outward) >= 0.0F) {
                mesh.indices.insert(mesh.indices.end(), {indexA, indexB, indexC});
            } else {
                mesh.indices.insert(mesh.indices.end(), {indexA, indexC, indexB});
            }
        };
        for (int ringIndex = 0; ringIndex + 1 < rings; ++ringIndex) {
            for (int side = 0; side < sides; ++side) {
                addOutward(ring(ringIndex, side), ring(ringIndex, side + 1), ring(ringIndex + 1, side));
                addOutward(ring(ringIndex, side + 1), ring(ringIndex + 1, side + 1), ring(ringIndex + 1, side));
            }
        }
        for (int side = 0; side < sides; ++side) addOutward(ring(rings - 1, side), ring(rings - 1, side + 1), tip);
        smoothNormals(mesh, firstVertex, firstIndex);
    }
    return mesh;
}

// The ceiling settings for the Relic Room: the room's extents and height from the Relic Room's
// SceneLayout (NavigationController), and the carved wooden panel's position and size from SceneModels.
CaveCeilingSpec relicCaveCeiling() {
    const SceneLayout& room = NavigationController::layoutFor(SceneId::RelicRoom);
    CaveCeilingSpec spec;
    spec.minX = room.minX;
    spec.maxX = room.maxX;
    spec.minZ = room.minZ;
    spec.maxZ = room.maxZ;
    spec.top = room.height;
    const Vec3 center = relicCeilingCenter();
    spec.panelX = center.x;
    spec.panelZ = center.z;
    spec.panelHalf = relicCeilingHalfSize;
    spec.panelLip = relicCeilingRockLip;
    return spec;
}

// Each entry: {x, z, length, base radius}, in metres.
const std::vector<Stalactite>& relicStalactites() {
    // Over the strips along the long walls (|x| >= 9.4, outside the walk bounds x +-9) between
    // the clerestory windows (z = +-3.5, +-10.5), and along the end walls; none over the
    // routes from the entrance to the altar.
    static const std::vector<Stalactite> spikes{
        {-9.6F, -13.2F, 1.1F, 0.32F}, {-9.8F, -7.0F, 0.6F, 0.2F},  {-9.5F, 0.2F, 0.85F, 0.26F},
        {-9.7F, 7.2F, 0.45F, 0.16F},  {-9.4F, 13.4F, 0.7F, 0.22F}, {9.6F, -13.4F, 1.2F, 0.34F},
        {9.7F, -7.1F, 0.5F, 0.18F},   {9.5F, -0.1F, 0.9F, 0.27F},  {9.8F, 7.0F, 0.65F, 0.2F},
        {9.4F, 13.3F, 0.4F, 0.15F},   {-4.0F, -13.8F, 0.75F, 0.24F}, {4.2F, -13.6F, 0.55F, 0.2F},
        {-3.5F, 14.0F, 0.35F, 0.13F},
    };
    return spikes;
}

} // namespace sanctum
