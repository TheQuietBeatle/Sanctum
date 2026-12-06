#include "sanctum/CaveCeiling.hpp"

#include "sanctum/SceneModels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979F;

float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

float hash(int x, int z, unsigned seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(z) * 668265263U +
                      seed * 2246822519U;
    h = (h ^ (h >> 13U)) * 1274126177U;
    h ^= h >> 16U;
    return static_cast<float>(h & 0xFFFFFFU) / static_cast<float>(0xFFFFFF);
}

// Smooth value noise in [0, 1].
float valueNoise(float x, float z, unsigned seed) {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    const float tx = smooth(0.0F, 1.0F, x - fx);
    const float tz = smooth(0.0F, 1.0F, z - fz);
    const float a = hash(ix, iz, seed);
    const float b = hash(ix + 1, iz, seed);
    const float c = hash(ix, iz + 1, seed);
    const float d = hash(ix + 1, iz + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
}

Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 normalized(Vec3 a) {
    const float l = std::sqrt(dot(a, a));
    return l > 1e-12F ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0.0F, -1.0F, 0.0F};
}

// Accumulates area-weighted face normals into the vertices of [firstIndex, end).
void smoothNormals(CaveMesh& mesh, std::size_t firstVertex, std::size_t firstIndex) {
    for (std::size_t v = firstVertex; v < mesh.vertices.size(); ++v) mesh.vertices[v].normal = {};
    for (std::size_t i = firstIndex; i + 2 < mesh.indices.size(); i += 3) {
        CaveVertex& a = mesh.vertices[mesh.indices[i]];
        CaveVertex& b = mesh.vertices[mesh.indices[i + 1]];
        CaveVertex& c = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 n = cross(sub(b.position, a.position), sub(c.position, a.position));
        a.normal = add(a.normal, n);
        b.normal = add(b.normal, n);
        c.normal = add(c.normal, n);
    }
    for (std::size_t v = firstVertex; v < mesh.vertices.size(); ++v) {
        mesh.vertices[v].normal = normalized(mesh.vertices[v].normal);
    }
}

} // namespace

float caveCeilingHeight(const CaveCeilingSpec& s, float x, float z) {
    const float d = std::max(0.0F, std::min({x - s.minX, s.maxX - x, z - s.minZ, s.maxZ - z}));
    const float vault = s.top - s.wallDip * (1.0F - smooth(0.0F, s.vaultReach, d));
    const float fade = smooth(0.0F, s.wallFade, d);
    const float lumps = s.lumpDepth * (0.7F * valueNoise(x / s.lumpScale, z / s.lumpScale, s.seed) +
                                       0.3F * valueNoise(2.1F * x / s.lumpScale, 2.1F * z / s.lumpScale, s.seed + 1U));
    const float bumps = s.bumpDepth * valueNoise(x / s.bumpScale, z / s.bumpScale, s.seed + 2U);
    const float rock = vault - fade * (lumps + bumps);
    if (s.panelHalf <= 0.0F) return rock;

    // Around the carved panel: hidden above it, a lip over its cut edge, then a funnel up to
    // the rough vault.
    const float square = std::max(std::abs(x - s.panelX), std::abs(z - s.panelZ));
    const float lip = s.panelHalf - s.lipInset;
    if (square < lip - 0.01F) return s.top + 0.05F;
    const float funnel = smooth(lip, lip + s.funnelReach, square);
    const float lipRock = s.panelLip - fade * bumps;
    return lipRock + (rock - lipRock) * funnel;
}

CaveMesh buildCaveCeiling(const CaveCeilingSpec& s, const std::vector<Stalactite>& stalactites) {
    CaveMesh mesh;
    const int nx = static_cast<int>(std::lround((s.maxX - s.minX) / s.step));
    const int nz = static_cast<int>(std::lround((s.maxZ - s.minZ) / s.step));
    const float dx = (s.maxX - s.minX) / static_cast<float>(nx);
    const float dz = (s.maxZ - s.minZ) / static_cast<float>(nz);
    mesh.vertices.reserve(static_cast<std::size_t>((nx + 1) * (nz + 1)));
    mesh.lowestCeiling = s.top + 1.0F;
    for (int j = 0; j <= nz; ++j) {
        for (int i = 0; i <= nx; ++i) {
            const float x = s.minX + dx * static_cast<float>(i);
            const float z = s.minZ + dz * static_cast<float>(j);
            const float y = caveCeilingHeight(s, x, z);
            mesh.lowestCeiling = std::min(mesh.lowestCeiling, y);
            mesh.vertices.push_back({{x, y, z}, {}, x / s.metresPerRepeat, z / s.metresPerRepeat});
        }
    }
    auto at = [nx](int i, int j) { return static_cast<unsigned>(j * (nx + 1) + i); };
    for (int j = 0; j < nz; ++j) {
        for (int i = 0; i < nx; ++i) {
            // (i, j) -> (i + 1, j) -> (i, j + 1) has its normal pointing down: front face from below.
            mesh.indices.insert(mesh.indices.end(), {at(i, j), at(i + 1, j), at(i, j + 1)});
            mesh.indices.insert(mesh.indices.end(), {at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    }
    smoothNormals(mesh, 0, 0);
    mesh.ceilingVertexCount = mesh.vertices.size();

    // Stalactites: slightly irregular cones, the base ring 0.2 m up inside the rock, three
    // rings narrowing to the tip. Cylindrical UVs (around and down, 2 m per repeat).
    constexpr int sides = 10;
    constexpr int rings = 4;
    mesh.lowestTip = s.top;
    unsigned k = 0;
    for (const Stalactite& st : stalactites) {
        ++k;
        const float surface = caveCeilingHeight(s, st.x, st.z);
        const float baseY = surface + 0.2F;
        const float tipY = surface - st.length;
        const std::size_t firstVertex = mesh.vertices.size();
        const std::size_t firstIndex = mesh.indices.size();
        for (int r = 0; r < rings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(rings); // 0 base .. tip
            const float y = baseY + (tipY - baseY) * t;
            const float radius = st.radius * std::pow(1.0F - t, 1.3F);
            // Tips lean a little, like dripping rock.
            const float leanX = 0.08F * st.length * t * (hash(static_cast<int>(k), 1, s.seed) - 0.5F);
            const float leanZ = 0.08F * st.length * t * (hash(static_cast<int>(k), 2, s.seed) - 0.5F);
            for (int a = 0; a <= sides; ++a) {
                const float ang = 2.0F * pi * static_cast<float>(a) / static_cast<float>(sides);
                const float jitter = 1.0F + 0.25F * (hash(static_cast<int>(k * 31U) + a % sides, r, s.seed + 5U) - 0.5F);
                const float rr = radius * jitter;
                mesh.vertices.push_back({{st.x + leanX + rr * std::cos(ang), y, st.z + leanZ + rr * std::sin(ang)},
                                         {},
                                         ang * st.radius / s.metresPerRepeat,
                                         y / s.metresPerRepeat});
            }
        }
        const unsigned tip = static_cast<unsigned>(mesh.vertices.size());
        mesh.vertices.push_back({{st.x + 0.04F * st.length * (hash(static_cast<int>(k), 1, s.seed) - 0.5F), tipY,
                                  st.z + 0.04F * st.length * (hash(static_cast<int>(k), 2, s.seed) - 0.5F)},
                                 {},
                                 0.0F,
                                 tipY / s.metresPerRepeat});
        mesh.lowestTip = std::min(mesh.lowestTip, tipY);
        auto ring = [&](int r, int a) { return static_cast<unsigned>(firstVertex) + static_cast<unsigned>(r * (sides + 1) + a); };
        auto addOutward = [&](unsigned a, unsigned b, unsigned c) {
            // Keep the winding whose face normal points away from the cone's axis.
            const Vec3 pa = mesh.vertices[a].position;
            const Vec3 n = cross(sub(mesh.vertices[b].position, pa), sub(mesh.vertices[c].position, pa));
            const Vec3 out{pa.x - st.x, 0.0F, pa.z - st.z};
            if (dot(n, out) >= 0.0F) {
                mesh.indices.insert(mesh.indices.end(), {a, b, c});
            } else {
                mesh.indices.insert(mesh.indices.end(), {a, c, b});
            }
        };
        for (int r = 0; r + 1 < rings; ++r) {
            for (int a = 0; a < sides; ++a) {
                addOutward(ring(r, a), ring(r, a + 1), ring(r + 1, a));
                addOutward(ring(r, a + 1), ring(r + 1, a + 1), ring(r + 1, a));
            }
        }
        for (int a = 0; a < sides; ++a) addOutward(ring(rings - 1, a), ring(rings - 1, a + 1), tip);
        smoothNormals(mesh, firstVertex, firstIndex);
    }
    return mesh;
}

CaveCeilingSpec relicCaveCeiling() {
    const SceneLayout& room = NavigationController::layoutFor(SceneId::RelicRoom);
    CaveCeilingSpec s;
    s.minX = room.minX;
    s.maxX = room.maxX;
    s.minZ = room.minZ;
    s.maxZ = room.maxZ;
    s.top = room.height;
    const Vec3 c = relicCeilingCenter();
    s.panelX = c.x;
    s.panelZ = c.z;
    s.panelHalf = relicCeilingHalfSize;
    s.panelLip = relicCeilingRockLip;
    return s;
}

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
