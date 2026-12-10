// RoomBuilder.hpp
// Code-built room geometry (see RoomBuilder.cpp). Used by NavigationDemoGL.cpp to build the
// Relic Room's rock backing walls, rims, picture arches and cave ceiling as GPU meshes.
//
#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace sanctum {

// Builds room-shell geometry in code (walls with niches and windows, arches, boxes).
// Every surface gets UVs from its world position (1 texture repeat = 2 m) and a generated
// tangent, so one tiling stone material covers everything. Geometry is collected per
// material, and inside each material per cutaway part, so the shell uploads as one mesh
// per material and the Top/Front/Side views can still hide the ceiling and near walls.

// Which texture set a surface uses, and which cutaway part it belongs to (the fixed views hide
// the Ceiling in Top, the FrontWall in Front and the RightWall in Side).
enum class RoomMaterial { Stone, Sky, Rock, Count };
enum class ShellPart { Always, Ceiling, FrontWall, RightWall, Count };

// A straight wall. `start` is on the inner (room-side) face at floor level; the wall runs
// `length` m along `along` and its thickness extends away from `inward`.
struct WallSpec {
    glm::vec3 start{};
    glm::vec3 along{1.0F, 0.0F, 0.0F};
    glm::vec3 inward{0.0F, 0.0F, 1.0F};
    float length{};
    float height{};
    float thickness{};
};

// An arch-topped hole in a wall: a rectangle from `sill` up to the spring line, then a
// semicircle of radius width / 2. Niches are `depth` m deep; windows go through the wall.
// (The demo currently passes no openings; the stone arches are made with addArch().)
struct Opening {
    float center{};    // Position along the wall, metres from WallSpec::start.
    float width{};
    float sill{};
    float height{};    // Total, including the semicircular top.
    float depth{};     // Niche depth (ignored for windows).
    bool through{};    // true = window (open on both faces).
};

// One uploaded mesh. Draw the index range of every part the cutaway does not hide.
struct RoomMesh {
    GLuint vao{};
    GLuint vbo{};
    GLuint ebo{};
    std::array<GLsizei, static_cast<std::size_t>(ShellPart::Count)> first{};
    std::array<GLsizei, static_cast<std::size_t>(ShellPart::Count)> count{};
};

class RoomBuilder {
public:
    static constexpr float metresPerRepeat = 2.0F; // UV = world metres / 2

    // Later geometry goes into this cutaway part (default: always drawn).
    void setPart(ShellPart part) { part_ = part; }
    // Later geometry (from addMesh) uses this material; the shapes above pick their own.
    void setMaterial(RoomMaterial material) { material_ = material; }

    // A ready-made triangle mesh (positions, smooth normals, UVs; front faces counter-clockwise
    // seen from where the normals point), added to the current material and part. Tangents are
    // generated from the UVs, so a normal map works on it like on the rest of the shell.
    void addMesh(const std::vector<glm::vec3>& positions, const std::vector<glm::vec3>& normals,
                 const std::vector<glm::vec2>& uvs, const std::vector<unsigned>& indices);

    // Box from its centre and half extents, turned `yaw` radians about +Y.
    void addBox(glm::vec3 center, glm::vec3 halfSize, float yaw = 0.0F);
    // Wall slab (inner face, outer face, top and end caps) with niches and window holes.
    // Openings must not overlap along the wall.
    void addWallWithNiches(const WallSpec& wall, const std::vector<Opening>& openings);
    // Free-standing round arch: two piers and a semicircular ring. `baseCenter` is the floor
    // point in the middle of the opening; `facing` is the horizontal direction it faces.
    void addArch(glm::vec3 baseCenter, glm::vec3 facing, float openingWidth, float openingHeight,
                 float frameWidth, float depth);
    // For a window opening already cut by addWallWithNiches: a vertical stone mullion in the
    // middle and an emissive night-sky quad behind the hole (Sky material).
    void addWindow(const WallSpec& wall, const Opening& window);

    [[nodiscard]] std::size_t triangleCount(RoomMaterial material) const;
    // Uploads one material's geometry (pos3 normal3 uv2 tangent4, like the models).
    [[nodiscard]] RoomMesh upload(RoomMaterial material) const;

private:
    struct Vertex {
        glm::vec3 position;
        glm::vec3 normal;
        glm::vec2 uv;
        glm::vec4 tangent;
    };
    struct Batch {
        std::vector<Vertex> vertices;
        std::array<std::vector<unsigned>, static_cast<std::size_t>(ShellPart::Count)> indices;
    };

    void polygon(const glm::vec3* points, int count, glm::vec3 normal);
    void quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 normal);
    void orientedBox(glm::vec3 center, glm::vec3 axisX, glm::vec3 axisY, glm::vec3 axisZ, glm::vec3 half);
    void wallFace(const WallSpec& wall, const std::vector<Opening>& openings, float depth, bool outer);

    std::array<Batch, static_cast<std::size_t>(RoomMaterial::Count)> batches_;
    ShellPart part_{ShellPart::Always};
    RoomMaterial material_{RoomMaterial::Stone};
};

} // namespace sanctum
