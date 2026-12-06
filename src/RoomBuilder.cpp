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
void projectionAxes(glm::vec3 n, glm::vec3& uAxis, glm::vec3& vAxis) {
    const glm::vec3 a = glm::abs(n);
    if (a.y >= a.x && a.y >= a.z) {
        uAxis = {1.0F, 0.0F, 0.0F};
        vAxis = {0.0F, 0.0F, -1.0F};
    } else if (a.x >= a.z) {
        uAxis = {0.0F, 0.0F, 1.0F};
        vAxis = {0.0F, 1.0F, 0.0F};
    } else {
        uAxis = {1.0F, 0.0F, 0.0F};
        vAxis = {0.0F, 1.0F, 0.0F};
    }
}

} // namespace

void RoomBuilder::polygon(const glm::vec3* points, int count, glm::vec3 normal) {
    if (count < 3) {
        return;
    }
    // Newell's method gives a robust polygon normal even with a degenerate edge; reverse the
    // order if the polygon would face away from the requested normal (CCW = front face).
    glm::vec3 newell(0.0F);
    for (int i = 0; i < count; ++i) {
        const glm::vec3& p = points[i];
        const glm::vec3& q = points[(i + 1) % count];
        newell += glm::vec3((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y));
    }
    if (glm::dot(newell, newell) < 1e-12F) {
        return; // zero area
    }
    const bool reverse = glm::dot(newell, normal) < 0.0F;

    const glm::vec3 n = glm::normalize(normal);
    glm::vec3 uAxis;
    glm::vec3 vAxis;
    projectionAxes(n, uAxis, vAxis);
    const float handedness = glm::dot(glm::cross(n, uAxis), vAxis) < 0.0F ? -1.0F : 1.0F;

    Batch& batch = batches_[static_cast<std::size_t>(material_)];
    std::vector<unsigned>& indices = batch.indices[static_cast<std::size_t>(part_)];
    const auto base = static_cast<unsigned>(batch.vertices.size());
    for (int i = 0; i < count; ++i) {
        const glm::vec3& p = points[reverse ? count - 1 - i : i];
        batch.vertices.push_back({p, n,
                                  glm::vec2(glm::dot(p, uAxis), glm::dot(p, vAxis)) / metresPerRepeat,
                                  glm::vec4(uAxis, handedness)});
    }
    for (int i = 1; i + 1 < count; ++i) { // convex fan
        indices.insert(indices.end(), {base, base + static_cast<unsigned>(i), base + static_cast<unsigned>(i + 1)});
    }
}

void RoomBuilder::quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 normal) {
    const glm::vec3 points[4] = {a, b, c, d};
    polygon(points, 4, normal);
}

void RoomBuilder::orientedBox(glm::vec3 center, glm::vec3 axisX, glm::vec3 axisY, glm::vec3 axisZ,
                              glm::vec3 half) {
    const glm::vec3 x = axisX * half.x;
    const glm::vec3 y = axisY * half.y;
    const glm::vec3 z = axisZ * half.z;
    auto corner = [&](float sx, float sy, float sz) { return center + sx * x + sy * y + sz * z; };
    quad(corner(1, -1, -1), corner(1, 1, -1), corner(1, 1, 1), corner(1, -1, 1), axisX);
    quad(corner(-1, -1, -1), corner(-1, -1, 1), corner(-1, 1, 1), corner(-1, 1, -1), -axisX);
    quad(corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1), corner(1, 1, -1), axisY);
    quad(corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1), corner(-1, -1, 1), -axisY);
    quad(corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1), corner(-1, 1, 1), axisZ);
    quad(corner(-1, -1, -1), corner(-1, 1, -1), corner(1, 1, -1), corner(1, -1, -1), -axisZ);
}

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
    auto at = [&](float u, float y) { return wall.start + wall.along * u + up * y - wall.inward * depth; };
    auto rect = [&](float u0, float u1, float y0, float y1) {
        if (u1 - u0 > 1e-4F && y1 - y0 > 1e-4F) {
            quad(at(u0, y0), at(u1, y0), at(u1, y1), at(u0, y1), normal);
        }
    };

    float cursor = 0.0F;
    for (const Opening& o : openings) {
        if (outer && !o.through) {
            continue; // niches do not reach the outer face
        }
        const float r = o.width * 0.5F;
        const float a = o.center - r;
        const float b = o.center + r;
        const float top = o.sill + o.height;
        const float spring = top - r;
        rect(cursor, a, 0.0F, wall.height);       // solid wall before the opening
        rect(a, b, 0.0F, o.sill);                 // below the sill
        rect(a, b, top, wall.height);             // above the arch
        // Spandrels: the strips between the semicircle and the line y = top.
        for (int i = 0; i < archSegments; ++i) {
            const float t0 = pi * static_cast<float>(i) / archSegments;
            const float t1 = pi * static_cast<float>(i + 1) / archSegments;
            const float u0 = o.center + r * std::cos(t0);
            const float u1 = o.center + r * std::cos(t1);
            quad(at(u0, spring + r * std::sin(t0)), at(u1, spring + r * std::sin(t1)),
                 at(u1, top), at(u0, top), normal);
        }
        cursor = b;
    }
    rect(cursor, wall.length, 0.0F, wall.height);
}

void RoomBuilder::addWallWithNiches(const WallSpec& wall, const std::vector<Opening>& openings) {
    std::vector<Opening> sorted = openings;
    std::sort(sorted.begin(), sorted.end(),
              [](const Opening& l, const Opening& r) { return l.center < r.center; });

    wallFace(wall, sorted, 0.0F, false);
    wallFace(wall, sorted, wall.thickness, true);

    auto at = [&](float u, float y, float d) { return wall.start + wall.along * u + up * y - wall.inward * d; };
    const float L = wall.length;
    const float H = wall.height;
    const float T = wall.thickness;
    quad(at(0, H, 0), at(L, H, 0), at(L, H, T), at(0, H, T), up);                    // top
    quad(at(0, 0, 0), at(0, H, 0), at(0, H, T), at(0, 0, T), -wall.along);           // start end
    quad(at(L, 0, 0), at(L, 0, T), at(L, H, T), at(L, H, 0), wall.along);            // far end

    // Opening linings: jambs, sill, arch soffit, and the back of each niche.
    for (const Opening& o : sorted) {
        const float r = o.width * 0.5F;
        const float a = o.center - r;
        const float b = o.center + r;
        const float spring = o.sill + o.height - r;
        const float D = o.through ? T : o.depth;
        quad(at(a, o.sill, 0), at(a, spring, 0), at(a, spring, D), at(a, o.sill, D), wall.along);
        quad(at(b, o.sill, 0), at(b, o.sill, D), at(b, spring, D), at(b, spring, 0), -wall.along);
        quad(at(a, o.sill, 0), at(b, o.sill, 0), at(b, o.sill, D), at(a, o.sill, D), up);
        for (int i = 0; i < archSegments; ++i) {
            const float t0 = pi * static_cast<float>(i) / archSegments;
            const float t1 = pi * static_cast<float>(i + 1) / archSegments;
            const float tm = (t0 + t1) * 0.5F;
            const glm::vec3 towardCentre = -(wall.along * std::cos(tm) + up * std::sin(tm));
            const float u0 = o.center + r * std::cos(t0);
            const float u1 = o.center + r * std::cos(t1);
            const float y0 = spring + r * std::sin(t0);
            const float y1 = spring + r * std::sin(t1);
            quad(at(u0, y0, 0), at(u1, y1, 0), at(u1, y1, D), at(u0, y0, D), towardCentre);
        }
        if (!o.through) {
            std::array<glm::vec3, archSegments + 3> back{};
            back[0] = at(a, o.sill, D);
            back[1] = at(b, o.sill, D);
            for (int i = 0; i <= archSegments; ++i) {
                const float t = pi * static_cast<float>(i) / archSegments;
                back[static_cast<std::size_t>(i) + 2] = at(o.center + r * std::cos(t), spring + r * std::sin(t), D);
            }
            polygon(back.data(), static_cast<int>(back.size()), wall.inward);
        }
    }
}

void RoomBuilder::addWindow(const WallSpec& wall, const Opening& window) {
    const float r = window.width * 0.5F;
    const float top = window.sill + window.height;
    const float T = wall.thickness;
    auto at = [&](float u, float y, float d) { return wall.start + wall.along * u + up * y - wall.inward * d; };

    // Vertical stone mullion through the middle of the opening, from sill to arch crown.
    orientedBox(at(window.center, (window.sill + top) * 0.5F, T * 0.5F), wall.along, up, wall.inward,
                {0.07F, (top - window.sill) * 0.5F, T * 0.22F});

    // Night sky behind the hole, a little larger than it, facing into the room.
    const RoomMaterial previous = material_;
    material_ = RoomMaterial::Sky;
    const float d = T + 0.5F;
    const float margin = 0.5F;
    quad(at(window.center - r - margin, window.sill - margin, d), at(window.center + r + margin, window.sill - margin, d),
         at(window.center + r + margin, top + margin, d), at(window.center - r - margin, top + margin, d), wall.inward);
    material_ = previous;
}

void RoomBuilder::addArch(glm::vec3 baseCenter, glm::vec3 facing, float openingWidth, float openingHeight,
                          float frameWidth, float depth) {
    const glm::vec3 f = glm::normalize(glm::vec3(facing.x, 0.0F, facing.z));
    const glm::vec3 along = glm::normalize(glm::cross(up, f));
    const float r = openingWidth * 0.5F;
    const float R = r + frameWidth;
    const float spring = openingHeight - r;
    const glm::vec3 half{frameWidth * 0.5F, spring * 0.5F, depth * 0.5F};

    // Piers.
    for (float side : {-1.0F, 1.0F}) {
        orientedBox(baseCenter + along * (side * (r + frameWidth * 0.5F)) + up * (spring * 0.5F),
                    along, up, f, half);
    }

    // Semicircular ring: front, back, inner (intrados) and outer (extrados) faces.
    const glm::vec3 c = baseCenter + up * spring;
    const glm::vec3 front = f * (depth * 0.5F);
    for (int i = 0; i < archSegments; ++i) {
        const float t0 = pi * static_cast<float>(i) / archSegments;
        const float t1 = pi * static_cast<float>(i + 1) / archSegments;
        const float tm = (t0 + t1) * 0.5F;
        const glm::vec3 d0 = along * std::cos(t0) + up * std::sin(t0);
        const glm::vec3 d1 = along * std::cos(t1) + up * std::sin(t1);
        const glm::vec3 radial = along * std::cos(tm) + up * std::sin(tm);
        const glm::vec3 i0 = c + d0 * r;
        const glm::vec3 i1 = c + d1 * r;
        const glm::vec3 o0 = c + d0 * R;
        const glm::vec3 o1 = c + d1 * R;
        quad(i0 + front, i1 + front, o1 + front, o0 + front, f);
        quad(i0 - front, o0 - front, o1 - front, i1 - front, -f);
        quad(i0 + front, i0 - front, i1 - front, i1 + front, -radial);
        quad(o0 + front, o1 + front, o1 - front, o0 - front, radial);
    }
}

void RoomBuilder::addMesh(const std::vector<glm::vec3>& positions, const std::vector<glm::vec3>& normals,
                          const std::vector<glm::vec2>& uvs, const std::vector<unsigned>& indices) {
    Batch& batch = batches_[static_cast<std::size_t>(material_)];
    const auto base = static_cast<unsigned>(batch.vertices.size());
    // Per-vertex tangent (direction of +U) and bitangent (+V), accumulated over the triangles.
    std::vector<glm::vec3> tan(positions.size(), glm::vec3(0.0F));
    std::vector<glm::vec3> bit(positions.size(), glm::vec3(0.0F));
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const unsigned a = indices[i];
        const unsigned b = indices[i + 1];
        const unsigned c = indices[i + 2];
        const glm::vec3 e1 = positions[b] - positions[a];
        const glm::vec3 e2 = positions[c] - positions[a];
        const glm::vec2 d1 = uvs[b] - uvs[a];
        const glm::vec2 d2 = uvs[c] - uvs[a];
        const float det = d1.x * d2.y - d2.x * d1.y;
        if (std::abs(det) < 1e-12F) continue;
        const float r = 1.0F / det;
        const glm::vec3 t = (e1 * d2.y - e2 * d1.y) * r;
        const glm::vec3 bt = (e2 * d1.x - e1 * d2.x) * r;
        for (unsigned v : {a, b, c}) {
            tan[v] += t;
            bit[v] += bt;
        }
    }
    for (std::size_t v = 0; v < positions.size(); ++v) {
        const glm::vec3 n = normals[v];
        glm::vec3 t = tan[v] - n * glm::dot(n, tan[v]); // Gram-Schmidt against the normal
        if (glm::dot(t, t) < 1e-12F) {
            t = std::abs(n.x) < 0.9F ? glm::cross(n, glm::vec3(1.0F, 0.0F, 0.0F)) : glm::cross(n, glm::vec3(0.0F, 0.0F, 1.0F));
        }
        t = glm::normalize(t);
        const float w = glm::dot(glm::cross(n, t), bit[v]) < 0.0F ? -1.0F : 1.0F;
        batch.vertices.push_back({positions[v], n, uvs[v], glm::vec4(t, w)});
    }
    auto& out = batch.indices[static_cast<std::size_t>(part_)];
    out.reserve(out.size() + indices.size());
    for (unsigned i : indices) out.push_back(base + i);
}

std::size_t RoomBuilder::triangleCount(RoomMaterial material) const {
    std::size_t indices = 0;
    for (const auto& part : batches_[static_cast<std::size_t>(material)].indices) {
        indices += part.size();
    }
    return indices / 3;
}

RoomMesh RoomBuilder::upload(RoomMaterial material) const {
    const Batch& batch = batches_[static_cast<std::size_t>(material)];
    RoomMesh mesh;
    std::vector<unsigned> indices;
    for (std::size_t p = 0; p < batch.indices.size(); ++p) {
        mesh.first[p] = static_cast<GLsizei>(indices.size());
        mesh.count[p] = static_cast<GLsizei>(batch.indices[p].size());
        indices.insert(indices.end(), batch.indices[p].begin(), batch.indices[p].end());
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
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, position)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, normal)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, uv)));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, tangent)));
    for (GLuint a = 0; a < 4; ++a) {
        glEnableVertexAttribArray(a);
    }
    glBindVertexArray(0);
    return mesh;
}

} // namespace sanctum
