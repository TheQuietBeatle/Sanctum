// RoomBuilder.cpp
// Generates the code-built parts of the rooms (stone walls with niches and windows, arches,
// boxes, the cave ceiling mesh) as triangles, then uploads them to the GPU (see RoomBuilder.hpp).
// NavigationDemoGL.cpp uses one RoomBuilder while building the Relic Room shell at start-up;
// the meshes are drawn with the same lighting shader as the imported models.
#include "RoomBuilder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sanctum {
namespace {

constexpr float pi = 3.14159265358979323846F;
constexpr int archSegments = 16; // semicircle smoothness
constexpr glm::vec3 up{0.0F, 1.0F, 0.0F};

// World-space texture projection for a flat surface with normal n: floors and ceilings use
// X/-Z, walls facing X use Z/Y, walls facing Z use X/Y. Returns the U and V axes.
// Picks the two world axes to project onto, from whichever axis the surface faces most.
void projectionAxes(glm::vec3 normal, glm::vec3& uAxis, glm::vec3& vAxis) {
    const glm::vec3 absNormal = glm::abs(normal);
    if (absNormal.y >= absNormal.x && absNormal.y >= absNormal.z) {
        uAxis = {1.0F, 0.0F, 0.0F};
        vAxis = {0.0F, 0.0F, -1.0F};
    } else if (absNormal.x >= absNormal.z) {
        uAxis = {0.0F, 0.0F, 1.0F};
        vAxis = {0.0F, 1.0F, 0.0F};
    } else {
        uAxis = {1.0F, 0.0F, 0.0F};
        vAxis = {0.0F, 1.0F, 0.0F};
    }
}

} // namespace

// Adds one flat convex polygon (all points in one plane) to the current material and part.
// Every other shape function ends up here. normal: the side that should face the viewer.
void RoomBuilder::polygon(const glm::vec3* points, int count, glm::vec3 normal) {
    if (count < 3) {
        return;
    }
    // Newell's method gives a robust polygon normal even with a degenerate edge; reverse the
    // order if the polygon would face away from the requested normal (CCW = front face).
    glm::vec3 newell(0.0F);
    for (int i = 0; i < count; ++i) {
        const glm::vec3& point = points[i];
        const glm::vec3& nextPoint = points[(i + 1) % count];
        newell += glm::vec3((point.y - nextPoint.y) * (point.z + nextPoint.z), (point.z - nextPoint.z) * (point.x + nextPoint.x), (point.x - nextPoint.x) * (point.y + nextPoint.y));
    }
    if (glm::dot(newell, newell) < 1e-12F) {
        return; // zero area
    }
    const bool reverse = glm::dot(newell, normal) < 0.0F;

    const glm::vec3 unitNormal = glm::normalize(normal);
    glm::vec3 uAxis;
    glm::vec3 vAxis;
    projectionAxes(unitNormal, uAxis, vAxis);
    // Tangent space for normal mapping: tangent = the U axis; the sign (w) tells the shader whether the
    // bitangent is cross(N, T) or its opposite.
    const float handedness = glm::dot(glm::cross(unitNormal, uAxis), vAxis) < 0.0F ? -1.0F : 1.0F;

    Batch& batch = batches_[static_cast<std::size_t>(material_)];
    std::vector<unsigned>& indices = batch.indices[static_cast<std::size_t>(part_)];
    const auto base = static_cast<unsigned>(batch.vertices.size());
    for (int i = 0; i < count; ++i) {
        const glm::vec3& point = points[reverse ? count - 1 - i : i];
        batch.vertices.push_back({point, unitNormal,
                                  // UV from the world position, so neighbouring surfaces tile seamlessly
                                  glm::vec2(glm::dot(point, uAxis), glm::dot(point, vAxis)) / metresPerRepeat,
                                  glm::vec4(uAxis, handedness)});
    }
    for (int i = 1; i + 1 < count; ++i) { // convex fan
        indices.insert(indices.end(), {base, base + static_cast<unsigned>(i), base + static_cast<unsigned>(i + 1)});
    }
}

// A four-cornered polygon (corners in order around the edge).
void RoomBuilder::quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 normal) {
    const glm::vec3 points[4] = {a, b, c, d};
    polygon(points, 4, normal);
}

// A box whose sides follow three given (perpendicular, unit) axes: six quads, each facing outward.
// half: the half size along each axis. Used by addBox(), addWindow() (mullion) and addArch() (piers).
void RoomBuilder::orientedBox(glm::vec3 center, glm::vec3 axisX, glm::vec3 axisY, glm::vec3 axisZ,
                              glm::vec3 half) {
    const glm::vec3 halfX = axisX * half.x;
    const glm::vec3 halfY = axisY * half.y;
    const glm::vec3 halfZ = axisZ * half.z;
    // corner(+-1, +-1, +-1) = one of the 8 corners
    auto corner = [&](float signX, float signY, float signZ) { return center + signX * halfX + signY * halfY + signZ * halfZ; };
    quad(corner(1, -1, -1), corner(1, 1, -1), corner(1, 1, 1), corner(1, -1, 1), axisX);
    quad(corner(-1, -1, -1), corner(-1, -1, 1), corner(-1, 1, 1), corner(-1, 1, -1), -axisX);
    quad(corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1), corner(1, 1, -1), axisY);
    quad(corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1), corner(-1, -1, 1), -axisY);
    quad(corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1), corner(-1, 1, 1), axisZ);
    quad(corner(-1, -1, -1), corner(-1, 1, -1), corner(1, 1, -1), corner(1, -1, -1), -axisZ);
}

// A box turned `yaw` radians about the vertical axis. Called by the demo while building the Relic Room shell.
void RoomBuilder::addBox(glm::vec3 center, glm::vec3 halfSize, float yaw) {
    // Same turn as glm::rotate about +Y.
    const glm::vec3 axisX{std::cos(yaw), 0.0F, -std::sin(yaw)};
    const glm::vec3 axisZ{std::sin(yaw), 0.0F, std::cos(yaw)};
    orientedBox(center, axisX, up, axisZ, halfSize);
}

// One face of a wall (inner at depth 0, outer at depth = thickness). Holes are cut for every
// opening on the inner face and only for windows on the outer face.
void RoomBuilder::wallFace(const WallSpec& wall, const std::vector<Opening>& openings, float depth,
                           bool outer) {
    const glm::vec3 normal = outer ? -wall.inward : wall.inward;
    // wallPoint(u, y): the point u metres along the wall and y metres up, on this face
    auto wallPoint = [&](float u, float y) { return wall.start + wall.along * u + up * y - wall.inward * depth; };
    auto rect = [&](float u0, float u1, float y0, float y1) {
        if (u1 - u0 > 1e-4F && y1 - y0 > 1e-4F) {
            quad(wallPoint(u0, y0), wallPoint(u1, y0), wallPoint(u1, y1), wallPoint(u0, y1), normal);
        }
    };

    float cursor = 0.0F;
    for (const Opening& opening : openings) {
        if (outer && !opening.through) {
            continue; // niches do not reach the outer face
        }
        const float radius = opening.width * 0.5F;
        const float left = opening.center - radius;
        const float right = opening.center + radius;
        const float top = opening.sill + opening.height;
        // the "spring line": where the straight sides end and the semicircle starts
        const float spring = top - radius;
        rect(cursor, left, 0.0F, wall.height);       // solid wall before the opening
        rect(left, right, 0.0F, opening.sill);                 // below the sill
        rect(left, right, top, wall.height);             // above the arch
        // Spandrels: the strips between the semicircle and the line y = top.
        for (int i = 0; i < archSegments; ++i) {
            const float angle0 = pi * static_cast<float>(i) / archSegments;
            const float angle1 = pi * static_cast<float>(i + 1) / archSegments;
            const float u0 = opening.center + radius * std::cos(angle0);
            const float u1 = opening.center + radius * std::cos(angle1);
            quad(wallPoint(u0, spring + radius * std::sin(angle0)), wallPoint(u1, spring + radius * std::sin(angle1)),
                 wallPoint(u1, top), wallPoint(u0, top), normal);
        }
        cursor = right;
    }
    rect(cursor, wall.length, 0.0F, wall.height);
}

// Builds a complete wall: both faces with their holes, the top and the two ends, then the
// linings inside each opening. The demo calls it for the four rock backing walls behind the
// Relic Room's cave wall scans (with no openings).
void RoomBuilder::addWallWithNiches(const WallSpec& wall, const std::vector<Opening>& openings) {
    std::vector<Opening> sorted = openings;
    std::sort(sorted.begin(), sorted.end(),
              [](const Opening& lhs, const Opening& rhs) { return lhs.center < rhs.center; });

    wallFace(wall, sorted, 0.0F, false);
    wallFace(wall, sorted, wall.thickness, true);

    auto wallPoint = [&](float u, float y, float depth) { return wall.start + wall.along * u + up * y - wall.inward * depth; };
    // wallPoint(u, y, depth) above: u metres along the wall, y up, `depth` metres into the wall.
    const float length = wall.length;
    const float height = wall.height;
    const float thickness = wall.thickness;
    quad(wallPoint(0, height, 0), wallPoint(length, height, 0), wallPoint(length, height, thickness), wallPoint(0, height, thickness), up);                    // top
    quad(wallPoint(0, 0, 0), wallPoint(0, height, 0), wallPoint(0, height, thickness), wallPoint(0, 0, thickness), -wall.along);           // start end
    quad(wallPoint(length, 0, 0), wallPoint(length, 0, thickness), wallPoint(length, height, thickness), wallPoint(length, height, 0), wall.along);            // far end

    // Opening linings: jambs, sill, arch soffit, and the back of each niche.
    for (const Opening& opening : sorted) {
        const float radius = opening.width * 0.5F;
        const float left = opening.center - radius;
        const float right = opening.center + radius;
        const float spring = opening.sill + opening.height - radius;
        const float liningDepth = opening.through ? thickness : opening.depth;
        quad(wallPoint(left, opening.sill, 0), wallPoint(left, spring, 0), wallPoint(left, spring, liningDepth), wallPoint(left, opening.sill, liningDepth), wall.along);
        quad(wallPoint(right, opening.sill, 0), wallPoint(right, opening.sill, liningDepth), wallPoint(right, spring, liningDepth), wallPoint(right, spring, 0), -wall.along);
        quad(wallPoint(left, opening.sill, 0), wallPoint(right, opening.sill, 0), wallPoint(right, opening.sill, liningDepth), wallPoint(left, opening.sill, liningDepth), up);
        for (int i = 0; i < archSegments; ++i) {
            const float angle0 = pi * static_cast<float>(i) / archSegments;
            const float angle1 = pi * static_cast<float>(i + 1) / archSegments;
            const float midAngle = (angle0 + angle1) * 0.5F;
            const glm::vec3 towardCentre = -(wall.along * std::cos(midAngle) + up * std::sin(midAngle));
            const float u0 = opening.center + radius * std::cos(angle0);
            const float u1 = opening.center + radius * std::cos(angle1);
            const float y0 = spring + radius * std::sin(angle0);
            const float y1 = spring + radius * std::sin(angle1);
            quad(wallPoint(u0, y0, 0), wallPoint(u1, y1, 0), wallPoint(u1, y1, liningDepth), wallPoint(u0, y0, liningDepth), towardCentre);
        }
        if (!opening.through) {
            std::array<glm::vec3, archSegments + 3> back{};
            back[0] = wallPoint(left, opening.sill, liningDepth);
            back[1] = wallPoint(right, opening.sill, liningDepth);
            for (int i = 0; i <= archSegments; ++i) {
                const float angle = pi * static_cast<float>(i) / archSegments;
                back[static_cast<std::size_t>(i) + 2] = wallPoint(opening.center + radius * std::cos(angle), spring + radius * std::sin(angle), liningDepth);
            }
            polygon(back.data(), static_cast<int>(back.size()), wall.inward);
        }
    }
}

// Adds a mullion and a sky quad to a window opening. (The demo does not call this at the moment.)
void RoomBuilder::addWindow(const WallSpec& wall, const Opening& window) {
    const float radius = window.width * 0.5F;
    const float top = window.sill + window.height;
    const float thickness = wall.thickness;
    auto wallPoint = [&](float u, float y, float depth) { return wall.start + wall.along * u + up * y - wall.inward * depth; };

    // Vertical stone mullion through the middle of the opening, from sill to arch crown.
    orientedBox(wallPoint(window.center, (window.sill + top) * 0.5F, thickness * 0.5F), wall.along, up, wall.inward,
                {0.07F, (top - window.sill) * 0.5F, thickness * 0.22F});

    // Night sky behind the hole, a little larger than it, facing into the room.
    const RoomMaterial previous = material_;
    // the sky quad goes into the Sky batch, then the previous material is restored
    material_ = RoomMaterial::Sky;
    const float skyDepth = thickness + 0.5F;
    const float margin = 0.5F;
    quad(wallPoint(window.center - radius - margin, window.sill - margin, skyDepth), wallPoint(window.center + radius + margin, window.sill - margin, skyDepth),
         wallPoint(window.center + radius + margin, top + margin, skyDepth), wallPoint(window.center - radius - margin, top + margin, skyDepth), wall.inward);
    material_ = previous;
}

// Builds a free-standing stone arch (used for the code-built picture frames of Locations 2-4).
void RoomBuilder::addArch(glm::vec3 baseCenter, glm::vec3 facing, float openingWidth, float openingHeight,
                          float frameWidth, float depth) {
    const glm::vec3 forward = glm::normalize(glm::vec3(facing.x, 0.0F, facing.z));
    const glm::vec3 along = glm::normalize(glm::cross(up, forward));
    const float innerRadius = openingWidth * 0.5F;
    const float outerRadius = innerRadius + frameWidth;
    const float spring = openingHeight - innerRadius;
    const glm::vec3 half{frameWidth * 0.5F, spring * 0.5F, depth * 0.5F};

    // Piers.
    for (float side : {-1.0F, 1.0F}) {
        orientedBox(baseCenter + along * (side * (innerRadius + frameWidth * 0.5F)) + up * (spring * 0.5F),
                    along, up, forward, half);
    }

    // Semicircular ring: front, back, inner (intrados) and outer (extrados) faces.
    const glm::vec3 archCenter = baseCenter + up * spring;
    const glm::vec3 front = forward * (depth * 0.5F);
    for (int i = 0; i < archSegments; ++i) {
        const float angle0 = pi * static_cast<float>(i) / archSegments;
        const float angle1 = pi * static_cast<float>(i + 1) / archSegments;
        const float midAngle = (angle0 + angle1) * 0.5F;
        const glm::vec3 dir0 = along * std::cos(angle0) + up * std::sin(angle0);
        const glm::vec3 dir1 = along * std::cos(angle1) + up * std::sin(angle1);
        const glm::vec3 radial = along * std::cos(midAngle) + up * std::sin(midAngle);
        const glm::vec3 inner0 = archCenter + dir0 * innerRadius;
        const glm::vec3 inner1 = archCenter + dir1 * innerRadius;
        const glm::vec3 outer0 = archCenter + dir0 * outerRadius;
        const glm::vec3 outer1 = archCenter + dir1 * outerRadius;
        quad(inner0 + front, inner1 + front, outer1 + front, outer0 + front, forward);
        quad(inner0 - front, outer0 - front, outer1 - front, inner1 - front, -forward);
        quad(inner0 + front, inner0 - front, inner1 - front, inner1 + front, -radial);
        quad(outer0 + front, outer1 + front, outer1 - front, outer0 - front, radial);
    }
}

// Adds a finished triangle mesh (the cave ceiling from CaveCeiling.cpp) and computes its tangents.
void RoomBuilder::addMesh(const std::vector<glm::vec3>& positions, const std::vector<glm::vec3>& normals,
                          const std::vector<glm::vec2>& uvs, const std::vector<unsigned>& indices) {
    Batch& batch = batches_[static_cast<std::size_t>(material_)];
    const auto base = static_cast<unsigned>(batch.vertices.size());
    // Per-vertex tangent (direction of +U) and bitangent (+V), accumulated over the triangles.
    std::vector<glm::vec3> tangentSum(positions.size(), glm::vec3(0.0F));
    std::vector<glm::vec3> bitangentSum(positions.size(), glm::vec3(0.0F));
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const unsigned indexA = indices[i];
        const unsigned indexB = indices[i + 1];
        const unsigned indexC = indices[i + 2];
        const glm::vec3 edge1 = positions[indexB] - positions[indexA];
        const glm::vec3 edge2 = positions[indexC] - positions[indexA];
        const glm::vec2 uvDelta1 = uvs[indexB] - uvs[indexA];
        const glm::vec2 uvDelta2 = uvs[indexC] - uvs[indexA];
        // Solve edge = tangent * du + bitangent * dv for both edges (a 2x2 system in the UV deltas).
        const float determinant = uvDelta1.x * uvDelta2.y - uvDelta2.x * uvDelta1.y;
        if (std::abs(determinant) < 1e-12F) continue;
        const float inverseDeterminant = 1.0F / determinant;
        const glm::vec3 tangent = (edge1 * uvDelta2.y - edge2 * uvDelta1.y) * inverseDeterminant;
        const glm::vec3 bitangent = (edge2 * uvDelta1.x - edge1 * uvDelta2.x) * inverseDeterminant;
        for (unsigned vertexIndex : {indexA, indexB, indexC}) {
            tangentSum[vertexIndex] += tangent;
            bitangentSum[vertexIndex] += bitangent;
        }
    }
    for (std::size_t vertex = 0; vertex < positions.size(); ++vertex) {
        const glm::vec3 normal = normals[vertex];
        // (Gram-Schmidt: remove the part along the normal, so the tangent lies in the surface.)
        glm::vec3 tangent = tangentSum[vertex] - normal * glm::dot(normal, tangentSum[vertex]); // Gram-Schmidt against the normal
        if (glm::dot(tangent, tangent) < 1e-12F) {
            // no usable UV direction: pick any direction perpendicular to the normal
            tangent = std::abs(normal.x) < 0.9F ? glm::cross(normal, glm::vec3(1.0F, 0.0F, 0.0F)) : glm::cross(normal, glm::vec3(0.0F, 0.0F, 1.0F));
        }
        tangent = glm::normalize(tangent);
        const float handedness = glm::dot(glm::cross(normal, tangent), bitangentSum[vertex]) < 0.0F ? -1.0F : 1.0F;
        batch.vertices.push_back({positions[vertex], normal, uvs[vertex], glm::vec4(tangent, handedness)});
    }
    auto& partIndices = batch.indices[static_cast<std::size_t>(part_)];
    partIndices.reserve(partIndices.size() + indices.size());
    // the mesh's indices are shifted by the vertices already in this batch
    for (unsigned i : indices) partIndices.push_back(base + i);
}

// Number of triangles collected for a material (printed by the demo at start-up).
std::size_t RoomBuilder::triangleCount(RoomMaterial material) const {
    std::size_t indices = 0;
    for (const auto& part : batches_[static_cast<std::size_t>(material)].indices) {
        indices += part.size();
    }
    return indices / 3;
}

// Copies one material's vertices and indices to the GPU (VAO + VBO + EBO). The indices of each
// cutaway part are stored one after another; first[] / count[] remember where each part starts,
// so the renderer can skip e.g. the ceiling in the Top view. Called once per material.
RoomMesh RoomBuilder::upload(RoomMaterial material) const {
    const Batch& batch = batches_[static_cast<std::size_t>(material)];
    RoomMesh mesh;
    std::vector<unsigned> indices;
    for (std::size_t part = 0; part < batch.indices.size(); ++part) {
        mesh.first[part] = static_cast<GLsizei>(indices.size());
        mesh.count[part] = static_cast<GLsizei>(batch.indices[part].size());
        indices.insert(indices.end(), batch.indices[part].begin(), batch.indices[part].end());
    }
    if (indices.empty()) {
        return mesh;
    }

    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vbo);
    glGenBuffers(1, &mesh.ebo);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.vertices.size() * sizeof(Vertex)),
                 batch.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned)),
                 indices.data(), GL_STATIC_DRAW);
    const auto stride = static_cast<GLsizei>(sizeof(Vertex));
    // Same attribute locations as the models (0 position, 1 normal, 2 uv, 3 tangent), so the same
    // shader draws both.
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, position)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, normal)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, uv)));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, tangent)));
    for (GLuint attribute = 0; attribute < 4; ++attribute) {
        glEnableVertexAttribArray(attribute);
    }
    glBindVertexArray(0);
    return mesh;
}

} // namespace sanctum
