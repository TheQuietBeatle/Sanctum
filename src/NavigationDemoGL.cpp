// OpenGL 3.3 demo for the Sanctum navigation module (GLFW window, glad loader, GLM math).
// The room geometry is still placeholder boxes and spheres; the floor uses real PBR
// texture maps from assets/textures so the texture pipeline can be checked end to end.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "sanctum/NavigationController.hpp"
#include "sanctum/ViewOverlay.hpp"
#include "Texture.hpp"

#include "stb_easy_font.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace {

using sanctum::CameraFrame;
using sanctum::Color;
using sanctum::NavigationController;
using sanctum::OverlayCanvas;
using sanctum::Rect;
using sanctum::SceneId;
using sanctum::Vec3;
using sanctum::ViewMode;
using sanctum::ViewOverlay;

constexpr float pi = 3.14159265358979323846F;

// ---------------------------------------------------------------------------
// Shared state
// ---------------------------------------------------------------------------

NavigationController navigation;
ViewOverlay viewOverlay;
std::array<bool, 4> movementKeys{}; // W, A, S, D states, in that order.
// Physical framebuffer size in pixels (updated by glfwSetFramebufferSizeCallback).
int gFramebufferWidth = 0;
int gFramebufferHeight = 0;
bool gRendererReady = false;
bool gRightMouseHeld = false;
bool gHasLastCursor = false;
double gLastCursorX = 0.0;
double gLastCursorY = 0.0;
std::filesystem::path gExeDir;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string assetPath(std::string_view relativePath) {
    const std::filesystem::path base = gExeDir.empty() ? std::filesystem::path("assets")
                                                       : gExeDir / "assets";
    return (base / std::filesystem::path(relativePath)).string();
}

glm::vec3 toGlm(Vec3 v) { return {v.x, v.y, v.z}; }

// Colours below are written as familiar 0-255 sRGB values; lighting happens in linear space.
glm::vec3 srgb(int r, int g, int b) {
    auto convert = [](int c) { return std::pow(static_cast<float>(c) / 255.0F, 2.2F); };
    return {convert(r), convert(g), convert(b)};
}

Color hudColor(int r, int g, int b, float a = 1.0F) {
    return {static_cast<float>(r) / 255.0F, static_cast<float>(g) / 255.0F,
            static_cast<float>(b) / 255.0F, a};
}

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------

// Lighting shared by the scene and floor fragment shaders: ambient + one directional
// "moonlight" + up to four point lights, Blinn-Phong with roughness-controlled highlights.
constexpr const char* lightingGlsl = R"(
uniform vec3 uCamPos;
uniform vec3 uSunDir;        // direction pointing towards the light
uniform vec3 uSunColor;
uniform vec3 uAmbient;

const int MAX_LIGHTS = 4;
uniform int uLightCount;
uniform vec3 uLightPos[MAX_LIGHTS];
uniform vec3 uLightColor[MAX_LIGHTS];

vec3 shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float rough) {
    float diffuse = max(dot(N, L), 0.0);
    if (diffuse <= 0.0) return vec3(0.0);
    vec3 H = normalize(L + V);
    float shininess = mix(96.0, 4.0, rough);
    float specular = pow(max(dot(N, H), 0.0), shininess) * (1.0 - rough) * 0.6;
    return radiance * (albedo * diffuse + vec3(specular));
}

vec3 lightSurface(vec3 N, vec3 P, vec3 albedo, float rough) {
    vec3 V = normalize(uCamPos - P);
    vec3 color = uAmbient * albedo;
    color += shade(N, V, normalize(uSunDir), uSunColor, albedo, rough);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 toLight = uLightPos[i] - P;
        float d = max(length(toLight), 0.0001);
        float attenuation = 1.0 / (1.0 + 0.09 * d + 0.032 * d * d);
        color += shade(N, V, toLight / d, uLightColor[i] * attenuation, albedo, rough);
    }
    return color;
}

vec4 toDisplay(vec3 color) {
    color = vec3(1.0) - exp(-color * 1.4);            // simple exposure tone mapping
    return vec4(pow(color, vec3(1.0 / 2.2)), 1.0);    // linear -> sRGB
}
)";

// Untextured, lit objects: walls, furniture, relics, the player.
constexpr const char* sceneVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMatrix;
out vec3 vWorldPos;
out vec3 vNormal;
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vWorldPos = world.xyz;
    vNormal = normalize(uNormalMatrix * aNormal);
    gl_Position = uProj * uView * world;
}
)";

constexpr const char* sceneFragmentMain = R"(
in vec3 vWorldPos;
in vec3 vNormal;
out vec4 fragColor;
uniform vec3 uTint;       // linear colour
uniform float uRoughness;
uniform float uEmissive;  // self-illumination for relics, candle flames, runes
void main() {
    vec3 color = lightSurface(normalize(vNormal), vWorldPos, uTint, uRoughness);
    fragColor = toDisplay(color + uTint * uEmissive);
}
)";

// Textured floor quad: position + UV, diffuse / normal / roughness maps.
constexpr const char* floorVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec3 vPos;  // world position, for lighting
out vec2 vUV;   // repeats every `tile` metres
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vPos = world.xyz;
    vUV = aUV;
    gl_Position = uProj * uView * world;
}
)";

constexpr const char* floorFragmentMain = R"(
in vec3 vPos;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uDiffuse;  // sRGB texture, so samples come back linear
uniform sampler2D uNormal;   // OpenGL-convention (+Y green) tangent-space normal map
uniform sampler2D uRough;
void main() {
    vec3 albedo = texture(uDiffuse, vUV).rgb;

    // The floor is flat and its UVs run +U along +X and +V along -Z,
    // so the tangent frame is constant: T = +X, B = -Z, N = +Y.
    const vec3 T = vec3(1.0, 0.0, 0.0);
    const vec3 B = vec3(0.0, 0.0, -1.0);
    const vec3 N0 = vec3(0.0, 1.0, 0.0);
    vec3 t = texture(uNormal, vUV).xyz * 2.0 - 1.0;
    vec3 N = normalize(T * t.x + B * t.y + N0 * t.z);

    float rough = texture(uRough, vUV).r;
    fragColor = toDisplay(lightSurface(N, vPos, albedo, rough));
}
)";

// Fragment shaders are "#version" + shared lighting + their own main().
std::string withLighting(const char* fragmentMain) {
    return std::string("#version 330 core\n") + lightingGlsl + fragmentMain;
}

constexpr const char* hudVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;
uniform vec2 uScreen; // window size in logical pixels, origin top-left
out vec4 vColor;
void main() {
    gl_Position = vec4(aPos.x / uScreen.x * 2.0 - 1.0, 1.0 - aPos.y / uScreen.y * 2.0, 0.0, 1.0);
    vColor = aColor;
}
)";

constexpr const char* hudFragmentShader = R"(#version 330 core
in vec4 vColor;
out vec4 fragColor;
void main() { fragColor = vColor; }
)";

GLuint compileShader(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader compile error:\n%s\n", log);
    }
    return shader;
}

GLuint linkProgram(const char* vertexSource, const char* fragmentSource) {
    const GLuint vs = compileShader(GL_VERTEX_SHADER, vertexSource);
    const GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]{};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader link error:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}

// ---------------------------------------------------------------------------
// Meshes (position + normal, indexed)
// ---------------------------------------------------------------------------

struct Mesh {
    GLuint vao{};
    GLuint vbo{};
    GLuint ebo{};
    GLsizei indexCount{};
};

Mesh createMesh(const std::vector<float>& vertices, const std::vector<unsigned>& indices) {
    Mesh mesh;
    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vbo);
    glGenBuffers(1, &mesh.ebo);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
                 vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned)),
                 indices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    mesh.indexCount = static_cast<GLsizei>(indices.size());
    return mesh;
}

Mesh createCube() {
    // Unit cube centred on the origin; each face has its own four vertices and normal.
    std::vector<float> vertices;
    std::vector<unsigned> indices;
    const std::array<std::array<glm::vec3, 3>, 6> faces{{
        {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}},
        {{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}},
        {{{0, 1, 0}, {1, 0, 0}, {0, 0, -1}}},
        {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}},
        {{{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}},
        {{{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}},
    }};
    for (const auto& face : faces) {
        const glm::vec3 n = face[0];
        const glm::vec3 u = face[1];
        const glm::vec3 v = face[2];
        const auto base = static_cast<unsigned>(vertices.size() / 6);
        for (const glm::vec2 corner : {glm::vec2{-1, -1}, glm::vec2{1, -1},
                                       glm::vec2{1, 1}, glm::vec2{-1, 1}}) {
            const glm::vec3 p = 0.5F * (n + corner.x * u + corner.y * v);
            vertices.insert(vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z});
        }
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    return createMesh(vertices, indices);
}

Mesh createSphere(int slices = 32, int stacks = 18) {
    // Unit-radius UV sphere.
    std::vector<float> vertices;
    std::vector<unsigned> indices;
    for (int i = 0; i <= stacks; ++i) {
        const float phi = pi * static_cast<float>(i) / static_cast<float>(stacks);
        for (int j = 0; j <= slices; ++j) {
            const float theta = 2.0F * pi * static_cast<float>(j) / static_cast<float>(slices);
            const glm::vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi),
                              std::sin(phi) * std::sin(theta)};
            vertices.insert(vertices.end(), {n.x, n.y, n.z, n.x, n.y, n.z});
        }
    }
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const auto a = static_cast<unsigned>(i * (slices + 1) + j);
            const auto b = a + static_cast<unsigned>(slices + 1);
            // Counter-clockwise winding when viewed from outside the sphere.
            indices.insert(indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    return createMesh(vertices, indices);
}

// ---------------------------------------------------------------------------
// Scene renderer
// ---------------------------------------------------------------------------

struct Material {
    glm::vec3 tint{1.0F};
    float roughness{0.75F};
    float emissive{0.0F};
};

struct PointLight {
    glm::vec3 position;
    glm::vec3 color;
};

struct FrameUniforms {
    GLint uView{-1};
    GLint uProj{-1};
    GLint uCamPos{-1};
    GLint uSunDir{-1};
    GLint uSunColor{-1};
    GLint uAmbient{-1};
    GLint uLightCount{-1};
    GLint uLightPos{-1};
    GLint uLightColor{-1};

    void cache(GLuint program) {
        uView = glGetUniformLocation(program, "uView");
        uProj = glGetUniformLocation(program, "uProj");
        uCamPos = glGetUniformLocation(program, "uCamPos");
        uSunDir = glGetUniformLocation(program, "uSunDir");
        uSunColor = glGetUniformLocation(program, "uSunColor");
        uAmbient = glGetUniformLocation(program, "uAmbient");
        uLightCount = glGetUniformLocation(program, "uLightCount");
        uLightPos = glGetUniformLocation(program, "uLightPos[0]");
        uLightColor = glGetUniformLocation(program, "uLightColor[0]");
    }
};

// Everything both shaders need once per frame: camera matrices and the room's lights.
struct FrameData {
    glm::mat4 view{1.0F};
    glm::mat4 proj{1.0F};
    glm::vec3 camPos{};
    const PointLight* lights{};
    std::size_t lightCount{};
    glm::vec3 sunColor{};
    glm::vec3 ambient{};
};

template <std::size_t N>
FrameData makeFrame(const CameraFrame& camera, float aspect, const std::array<PointLight, N>& lights,
                    glm::vec3 sunColor, glm::vec3 ambient) {
    FrameData frame;
    frame.view = glm::lookAt(toGlm(camera.eye), toGlm(camera.target), toGlm(camera.up));
    if (camera.orthographic) {
        frame.proj = glm::ortho(-camera.orthographicHalfWidth, camera.orthographicHalfWidth,
                                -camera.orthographicHalfHeight, camera.orthographicHalfHeight,
                                0.1F, 200.0F);
    } else {
        frame.proj = glm::perspective(glm::radians(camera.verticalFieldOfViewDegrees),
                                      aspect, 0.05F, 200.0F);
    }
    frame.camPos = toGlm(camera.eye);
    frame.lights = lights.data();
    frame.lightCount = N;
    frame.sunColor = sunColor;
    frame.ambient = ambient;
    return frame;
}

// Binds `program` and uploads the per-frame uniforms using cached locations.
void applyFrame(GLuint program, const FrameUniforms& uniforms, const FrameData& frame) {
    glUseProgram(program);
    glUniformMatrix4fv(uniforms.uView, 1, GL_FALSE, glm::value_ptr(frame.view));
    glUniformMatrix4fv(uniforms.uProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
    glUniform3fv(uniforms.uCamPos, 1, glm::value_ptr(frame.camPos));

    const glm::vec3 sunDir = glm::normalize(glm::vec3(0.35F, 1.0F, 0.55F));
    glUniform3fv(uniforms.uSunDir, 1, glm::value_ptr(sunDir));
    glUniform3fv(uniforms.uSunColor, 1, glm::value_ptr(frame.sunColor));
    glUniform3fv(uniforms.uAmbient, 1, glm::value_ptr(frame.ambient));

    const int count = static_cast<int>(std::min<std::size_t>(frame.lightCount, 4));
    std::array<glm::vec3, 4> positions{};
    std::array<glm::vec3, 4> colors{};
    for (int i = 0; i < count; ++i) {
        positions[static_cast<std::size_t>(i)] = frame.lights[i].position;
        colors[static_cast<std::size_t>(i)] = frame.lights[i].color;
    }
    glUniform1i(uniforms.uLightCount, count);
    glUniform3fv(uniforms.uLightPos, 4, glm::value_ptr(positions[0]));
    glUniform3fv(uniforms.uLightColor, 4, glm::value_ptr(colors[0]));
}

struct SceneRenderer {
    GLuint program{};
    Mesh cube;
    Mesh sphere;
    FrameUniforms frameUniforms;
    GLint uModel{}, uNormalMatrix{}, uTint{}, uEmissive{}, uRoughness{};

    void init() {
        program = linkProgram(sceneVertexShader, withLighting(sceneFragmentMain).c_str());
        cube = createCube();
        sphere = createSphere();
        frameUniforms.cache(program);
        uModel = glGetUniformLocation(program, "uModel");
        uNormalMatrix = glGetUniformLocation(program, "uNormalMatrix");
        uTint = glGetUniformLocation(program, "uTint");
        uEmissive = glGetUniformLocation(program, "uEmissive");
        uRoughness = glGetUniformLocation(program, "uRoughness");
    }

    void begin(const FrameData& frame) { applyFrame(program, frameUniforms, frame); }

    void draw(const Mesh& mesh, const glm::mat4& model, const Material& material) {
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(model)));
        glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix3fv(uNormalMatrix, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform3fv(uTint, 1, glm::value_ptr(material.tint));
        glUniform1f(uEmissive, material.emissive);
        glUniform1f(uRoughness, material.roughness);
        glBindVertexArray(mesh.vao);
        glDrawElements(GL_TRIANGLES, mesh.indexCount, GL_UNSIGNED_INT, nullptr);
    }

    // Axis-aligned box given by its centre and half extents, optionally turned about Y.
    void box(glm::vec3 center, glm::vec3 halfSize, const Material& material, float yaw = 0.0F) {
        glm::mat4 model = glm::translate(glm::mat4(1.0F), center);
        model = glm::rotate(model, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
        model = glm::scale(model, halfSize * 2.0F);
        draw(cube, model, material);
    }

    void ball(glm::vec3 center, float radius, const Material& material) {
        glm::mat4 model = glm::translate(glm::mat4(1.0F), center);
        model = glm::scale(model, glm::vec3(radius));
        draw(sphere, model, material);
    }
};

SceneRenderer renderer;

// 1x1 texture used in place of a map that failed to load, so the floor still draws.
GLuint solidTexture(unsigned char r, unsigned char g, unsigned char b, bool srgbFormat) {
    const unsigned char pixel[3] = {r, g, b};
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, srgbFormat ? GL_SRGB8 : GL_RGB8, 1, 1, 0, GL_RGB,
                 GL_UNSIGNED_BYTE, pixel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return id;
}

// The textured floor: one quad per room whose UVs repeat every `tile` metres.
struct FloorRenderer {
    static constexpr float tile = 2.0F; // one copy of the texture covers 2 m x 2 m

    GLuint floorShader{};
    GLuint floorDiff{};
    GLuint floorNorm{};
    GLuint floorRough{};
    FrameUniforms frameUniforms;
    GLint uModel{-1}, uDiffuse{-1}, uNormal{-1}, uRough{-1};
    std::array<GLuint, 2> floorVAO{}; // index 0 = Library, 1 = Relic Room

    void init() {
        floorShader = linkProgram(floorVertexShader, withLighting(floorFragmentMain).c_str());
        frameUniforms.cache(floorShader);
        uModel = glGetUniformLocation(floorShader, "uModel");
        uDiffuse = glGetUniformLocation(floorShader, "uDiffuse");
        uNormal = glGetUniformLocation(floorShader, "uNormal");
        uRough = glGetUniformLocation(floorShader, "uRough");

        // Load floor textures via assetPath() (copied to <exe_dir>/assets by CMake).
        floorDiff = sanctum::loadTexture(assetPath("textures/floor/medieval_blocks_03_diff_2k.jpg").c_str(), true);
        floorNorm = sanctum::loadTexture(assetPath("textures/floor/medieval_blocks_03_nor_gl_2k.jpg").c_str(), false);
        floorRough = sanctum::loadTexture(assetPath("textures/floor/medieval_blocks_03_rough_2k.jpg").c_str(), false);
        if (floorDiff == 0) floorDiff = solidTexture(53, 43, 61, true);    // plain purple-grey
        if (floorNorm == 0) floorNorm = solidTexture(128, 128, 255, false); // flat normal
        if (floorRough == 0) floorRough = solidTexture(204, 204, 204, false);

        floorVAO[0] = createFloorQuad(NavigationController::layoutFor(SceneId::Library));
        floorVAO[1] = createFloorQuad(NavigationController::layoutFor(SceneId::RelicRoom));
    }

    // Builds the quad from the room's bounds: W x D metres, UVs 0..W/tile and 0..D/tile.
    static GLuint createFloorQuad(const sanctum::SceneLayout& room) {
        const float W = room.maxX - room.minX;
        const float D = room.maxZ - room.minZ;
        const float cx = (room.minX + room.maxX) * 0.5F;
        const float cz = (room.minZ + room.maxZ) * 0.5F;
        const float u = W / tile;
        const float v = D / tile;
        const float floorVerts[] = {
            //  x              y     z              u     v
            cx - W / 2,  0.0F, cz - D / 2,   0.0F, v,
            cx + W / 2,  0.0F, cz - D / 2,   u,    v,
            cx + W / 2,  0.0F, cz + D / 2,   u,    0.0F,
            cx - W / 2,  0.0F, cz + D / 2,   0.0F, 0.0F,
        };
        const unsigned int floorIdx[] = {0, 2, 1, 0, 3, 2}; // counter-clockwise seen from above

        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glGenBuffers(1, &ebo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(floorVerts), floorVerts, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(floorIdx), floorIdx, GL_STATIC_DRAW);
        // attrib 0 = vec3 position, attrib 1 = vec2 uv, stride 5 floats
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float),
                              reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(1);
        glBindVertexArray(0);
        return vao;
    }

    void draw(SceneId scene, const FrameData& frame) {
        applyFrame(floorShader, frameUniforms, frame); // glUseProgram + cached per-frame uniforms
        const glm::mat4 model(1.0F);    // the quad is already built in world space
        glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));

        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, floorDiff);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, floorNorm);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, floorRough);
        glUniform1i(uDiffuse, 0);
        glUniform1i(uNormal, 1);
        glUniform1i(uRough, 2);

        glBindVertexArray(floorVAO[scene == SceneId::Library ? 0 : 1]);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        glActiveTexture(GL_TEXTURE0);
    }
};

FloorRenderer floorRenderer;

// Cheap deterministic "random" numbers so book sizes stay the same every frame.
float hash01(int a, int b) {
    unsigned h = static_cast<unsigned>(a) * 73856093U ^ static_cast<unsigned>(b) * 19349663U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return static_cast<float>(h & 0xFFFFU) / 65535.0F;
}

void drawRoomShell(const sanctum::SceneLayout& layout, const sanctum::RoomCutaway& cut) {
    const float x0 = layout.minX;
    const float x1 = layout.maxX;
    const float z0 = layout.minZ;
    const float z1 = layout.maxZ;
    const float h = layout.height;
    const float cx = (x0 + x1) * 0.5F;
    const float cz = (z0 + z1) * 0.5F;
    const float halfW = (x1 - x0) * 0.5F;
    const float halfD = (z1 - z0) * 0.5F;

    // The textured floor quad (FloorRenderer) sits at y = 0. This thin slab just below it
    // gives the floor visible thickness in the edge-on Front and Side views.
    renderer.box({cx, -0.06F, cz}, {halfW, 0.05F, halfD}, {srgb(53, 43, 61), 0.9F});

    // Closed room: all 4 walls + ceiling, skipping whichever face blocks a fixed view.
    const Material wall{srgb(88, 72, 104), 0.9F};
    const Material sideWall{srgb(74, 62, 92), 0.9F};
    const Material ceiling{srgb(60, 50, 76), 0.95F};
    renderer.box({cx, h * 0.5F, z0 - 0.1F}, {halfW + 0.2F, h * 0.5F, 0.1F}, wall);       // -Z wall
    renderer.box({x0 - 0.1F, h * 0.5F, cz}, {0.1F, h * 0.5F, halfD}, sideWall);           // -X wall
    if (!cut.hideFrontWall) {
        renderer.box({cx, h * 0.5F, z1 + 0.1F}, {halfW + 0.2F, h * 0.5F, 0.1F}, wall);   // +Z wall
    }
    if (!cut.hideRightWall) {
        renderer.box({x1 + 0.1F, h * 0.5F, cz}, {0.1F, h * 0.5F, halfD}, sideWall);       // +X wall
    }
    if (!cut.hideCeiling) {
        renderer.box({cx, h + 0.1F, cz}, {halfW + 0.2F, 0.1F, halfD + 0.2F}, ceiling);    // ceiling
    }
}

void drawBookcase(float z) {
    const Material wood{srgb(105, 61, 43), 0.7F};
    const Material shelfWood{srgb(138, 82, 54), 0.65F};
    const std::array<glm::vec3, 6> bookColors{{
        srgb(122, 36, 42), srgb(40, 72, 120), srgb(48, 98, 62),
        srgb(185, 143, 69), srgb(93, 73, 125), srgb(150, 90, 50)
    }};

    // Back panel and two sides against the left (-X) wall, open towards +X.
    renderer.box({-8.85F, 2.0F, z}, {0.05F, 2.0F, 1.5F}, wood);
    renderer.box({-8.45F, 2.0F, z - 1.45F}, {0.45F, 2.0F, 0.05F}, wood);
    renderer.box({-8.45F, 2.0F, z + 1.45F}, {0.45F, 2.0F, 0.05F}, wood);
    for (int level = 0; level < 5; ++level) {
        const float shelfY = 0.05F + static_cast<float>(level) * 0.97F;
        renderer.box({-8.45F, shelfY, z}, {0.45F, 0.05F, 1.4F}, shelfWood);
        if (level == 4) {
            break; // the top board carries no books
        }
        // Fill the shelf with books of varied width/height.
        float cursor = z - 1.35F;
        int index = 0;
        while (true) {
            const float width = 0.07F + 0.07F * hash01(static_cast<int>(z * 10.0F) + level, index);
            if (cursor + width > z + 1.35F) {
                break;
            }
            const float height = 0.5F + 0.3F * hash01(index, level + 17);
            const Material book{bookColors[static_cast<std::size_t>(index * 7 + level) % bookColors.size()], 0.6F};
            renderer.box({-8.5F, shelfY + 0.05F + height * 0.5F, cursor + width * 0.5F},
                         {0.3F, height * 0.5F, width * 0.5F - 0.004F}, book);
            cursor += width;
            ++index;
        }
    }
}

// The reading desk stands ahead of the spawn point (the player faces -Z at start).
constexpr float deskZ = -4.0F;

void drawLibrary() {
    for (float z : {-7.5F, -2.5F, 2.5F, 7.5F}) {
        drawBookcase(z);
    }

    // Reading desk with four legs, two spellbooks and a candle.
    const Material deskWood{srgb(122, 70, 48), 0.55F};
    renderer.box({0.0F, 0.95F, deskZ}, {2.1F, 0.08F, 1.15F}, deskWood);
    for (float sx : {-1.0F, 1.0F}) {
        for (float sz : {-1.0F, 1.0F}) {
            renderer.box({sx * 1.9F, 0.45F, deskZ + sz * 0.95F}, {0.08F, 0.45F, 0.08F}, deskWood);
        }
    }
    renderer.box({-0.8F, 1.15F, deskZ - 0.2F}, {0.35F, 0.12F, 0.28F}, {srgb(93, 73, 125), 0.6F}, 0.2F);
    renderer.box({0.55F, 1.13F, deskZ + 0.1F}, {0.26F, 0.1F, 0.22F}, {srgb(185, 143, 69), 0.6F}, -0.3F);
    renderer.box({1.4F, 1.2F, deskZ - 0.4F}, {0.05F, 0.17F, 0.05F}, {srgb(235, 225, 200), 0.5F});
    renderer.ball({1.4F, 1.43F, deskZ - 0.4F}, 0.05F, {srgb(255, 190, 90), 0.5F, 4.0F});
}

const std::array<PointLight, 2>& libraryLights() {
    static const std::array<PointLight, 2> lights{{
        {{1.4F, 1.6F, deskZ - 0.4F}, glm::vec3(2.4F, 1.6F, 0.8F)},   // candle on the desk
        {{0.0F, 5.2F, -6.0F}, glm::vec3(1.3F, 1.0F, 0.75F)}, // dim lamp, back of the room
    }};
    return lights;
}

// Central relic pedestal position and glow colour, shared by geometry and lighting.
constexpr glm::vec3 centralPedestal{0.0F, 0.5F, 0.0F};
const glm::vec3 centralRelicColor = srgb(101, 193, 231);

const std::array<PointLight, 1>& relicRoomLights() {
    static const std::array<PointLight, 1> lights{{
        {{centralPedestal.x, 2.45F, centralPedestal.z}, centralRelicColor * 4.5F},
    }};
    return lights;
}

void drawRelicRoom() {
    const Material stone{srgb(96, 86, 120), 0.85F};
    renderer.box(centralPedestal, {0.72F, 0.5F, 0.72F}, stone);
    renderer.box(centralPedestal + glm::vec3(0.0F, 0.53F, 0.0F), {0.78F, 0.04F, 0.78F}, stone);
    renderer.ball({centralPedestal.x, 1.55F, centralPedestal.z}, 0.48F, {centralRelicColor, 0.3F, 1.6F});

    // Glowing rune circle and cross inlaid in the floor.
    const Material rune{srgb(150, 100, 210), 0.4F, 1.2F};
    for (float radius : {2.4F, 3.3F}) {
        constexpr int segments = 36;
        const float segmentLength = 2.0F * pi * radius / static_cast<float>(segments);
        for (int i = 0; i < segments; ++i) {
            const float angle = 2.0F * pi * static_cast<float>(i) / static_cast<float>(segments);
            renderer.box({radius * std::cos(angle), 0.01F, radius * std::sin(angle)},
                         {0.05F, 0.015F, segmentLength * 0.55F}, rune, -angle);
        }
    }
    renderer.box({0.0F, 0.01F, 0.0F}, {3.3F, 0.015F, 0.05F}, rune);
    renderer.box({0.0F, 0.01F, 0.0F}, {0.05F, 0.015F, 3.3F}, rune);
}

void drawPlayer() {
    const Vec3 p = navigation.playerPosition();
    const float yaw = navigation.playerYawRadians();
    const glm::mat4 base = glm::rotate(glm::translate(glm::mat4(1.0F), toGlm(p)),
                                       yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    auto part = [&](const Mesh& mesh, glm::vec3 offset, glm::vec3 size, const Material& m) {
        renderer.draw(mesh, glm::scale(glm::translate(base, offset), size), m);
    };
    // Body, head and a red cape on the back (forward is -Z, so the back is +Z).
    part(renderer.cube, {0.0F, 0.95F, 0.0F}, {0.72F, 1.44F, 0.6F}, {srgb(108, 70, 157), 0.6F});
    part(renderer.sphere, {0.0F, 1.83F, 0.0F}, glm::vec3(0.28F), {srgb(220, 184, 158), 0.5F});
    part(renderer.cube, {0.0F, 1.0F, 0.33F}, {0.84F, 1.3F, 0.06F}, {srgb(151, 54, 69), 0.7F});
}

// ---------------------------------------------------------------------------
// HUD: 2D coloured triangles in logical window pixels, text via stb_easy_font
// ---------------------------------------------------------------------------

struct HudVertex {
    float x, y;
    float r, g, b, a;
};

struct HudRenderer {
    GLuint program{};
    GLuint vao{};
    GLuint vbo{};
    GLint uScreen{};
    std::vector<HudVertex> vertices;

    void init() {
        program = linkProgram(hudVertexShader, hudFragmentShader);
        uScreen = glGetUniformLocation(program, "uScreen");
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(HudVertex), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(HudVertex),
                              reinterpret_cast<void*>(2 * sizeof(float)));
        glEnableVertexAttribArray(1);
        glBindVertexArray(0);
    }

    void quad(float x0, float y0, float x1, float y1, Color c) {
        const HudVertex a{x0, y0, c.red, c.green, c.blue, c.alpha};
        const HudVertex b{x1, y0, c.red, c.green, c.blue, c.alpha};
        const HudVertex d{x1, y1, c.red, c.green, c.blue, c.alpha};
        const HudVertex e{x0, y1, c.red, c.green, c.blue, c.alpha};
        vertices.insert(vertices.end(), {a, b, d, a, d, e});
    }

    void outline(Rect r, Color c, float t = 1.0F) {
        quad(r.x, r.y, r.x + r.width, r.y + t, c);
        quad(r.x, r.y + r.height - t, r.x + r.width, r.y + r.height, c);
        quad(r.x, r.y, r.x + t, r.y + r.height, c);
        quad(r.x + r.width - t, r.y, r.x + r.width, r.y + r.height, c);
    }

    static float textWidth(std::string_view text, float scale) {
        std::string copy(text);
        return static_cast<float>(stb_easy_font_width(copy.data())) * scale;
    }

    void text(std::string_view text, float x, float y, Color c, float scale) {
        static char buffer[64 * 1024];
        std::string copy(text);
        const int quads = stb_easy_font_print(0.0F, 0.0F, copy.data(), nullptr,
                                              buffer, sizeof(buffer));
        // Each vertex is 16 bytes: float x, y, z and 4 colour bytes.
        for (int q = 0; q < quads; ++q) {
            const auto* v = reinterpret_cast<const float*>(buffer + q * 64);
            const float qx0 = x + v[0] * scale;
            const float qy0 = y + v[1] * scale;
            const float qx1 = x + v[8] * scale;
            const float qy1 = y + v[9] * scale;
            quad(qx0, qy0, qx1, qy1, c);
        }
    }

    void flush(int windowWidth, int windowHeight) {
        if (vertices.empty()) {
            return;
        }
        glUseProgram(program);
        glUniform2f(uScreen, static_cast<float>(windowWidth), static_cast<float>(windowHeight));
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(HudVertex)),
                     vertices.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
        vertices.clear();
    }
};

HudRenderer hud;

// Adapts the navigation module's renderer-independent overlay to the HUD batch.
class GlCanvas final : public OverlayCanvas {
public:
    static constexpr float textScale = 1.6F; // fits "Perspective" inside its 112 px button

    void fillRect(Rect bounds, Color color) override {
        hud.quad(bounds.x, bounds.y, bounds.x + bounds.width, bounds.y + bounds.height, color);
        hud.outline(bounds, hudColor(118, 86, 153));
    }

    void drawText(std::string_view text, float x, float y, Color color) override {
        hud.text(text, x, y, color, textScale);
    }

    [[nodiscard]] float measureText(std::string_view text) const override {
        return HudRenderer::textWidth(text, textScale);
    }
};

struct SceneViewport {
    int left;
    int top;
    int width;
    int height;
};

SceneViewport sceneViewport(int windowWidth, int windowHeight) {
    // Reserve room above and below for controls/status; the world goes in the middle.
    return {44, 112, std::max(100, windowWidth - 88), std::max(100, windowHeight - 220)};
}

struct SceneButton {
    Rect bounds;
    std::string label;
    SceneId scene;
};

std::array<SceneButton, 2> sceneButtons(int windowWidth) {
    constexpr float buttonWidth = 144.0F;
    constexpr float buttonHeight = 34.0F;
    constexpr float gap = 10.0F;
    const float startX = std::max(16.0F, static_cast<float>(windowWidth) - (buttonWidth * 2.0F + gap + 24.0F));
    return {{
        {{startX, 62.0F, buttonWidth, buttonHeight}, "LIBRARY", SceneId::Library},
        {{startX + buttonWidth + gap, 62.0F, buttonWidth, buttonHeight}, "RELIC ROOM", SceneId::RelicRoom},
    }};
}

const char* viewName(ViewMode view) {
    switch (view) {
    case ViewMode::Top: return "Top";
    case ViewMode::Front: return "Front";
    case ViewMode::Side: return "Side";
    case ViewMode::Perspective: return "Perspective";
    }
    return "Perspective";
}

void buildHud(int width, int height) {
    const SceneViewport vp = sceneViewport(width, height);
    const float right = static_cast<float>(width) - 24.0F;

    // Title block, right-aligned so it does not collide with the view buttons on the left.
    const char* title = "DOCTOR STRANGE'S SANCTUM";
    hud.text(title, right - HudRenderer::textWidth(title, 3.0F), 14.0F, hudColor(236, 218, 255), 3.0F);
    const char* subtitle = "PERSON 1  /  VIEW + SCENE NAVIGATION DEMO";
    hud.text(subtitle, right - HudRenderer::textWidth(subtitle, 1.5F), 44.0F, hudColor(164, 143, 190), 1.5F);

    // Room buttons.
    for (const SceneButton& button : sceneButtons(width)) {
        const bool selected = navigation.scene() == button.scene;
        hud.quad(button.bounds.x, button.bounds.y, button.bounds.x + button.bounds.width,
                 button.bounds.y + button.bounds.height,
                 selected ? hudColor(85, 49, 126) : hudColor(34, 28, 47));
        hud.outline(button.bounds, selected ? hudColor(177, 130, 225) : hudColor(83, 69, 103));
        hud.text(button.label, button.bounds.x + 12.0F, button.bounds.y + 12.0F,
                 hudColor(243, 232, 255), 1.6F);
    }

    // View buttons come from the shared ViewOverlay layout.
    GlCanvas canvas;
    viewOverlay.draw(canvas, static_cast<float>(width), navigation.view());

    const char* sceneText = navigation.scene() == SceneId::Library
                                ? "LIBRARY  |  shelves, reading desk, spellbooks"
                                : "RELIC ROOM  |  central relic pedestal and a rune floor";
    hud.text(sceneText, 46.0F, 88.0F, hudColor(218, 203, 236), 2.0F);

    // Viewport frame and, in first person, a centre crosshair.
    const Rect frame{static_cast<float>(vp.left), static_cast<float>(vp.top),
                     static_cast<float>(vp.width), static_cast<float>(vp.height)};
    hud.outline(frame, hudColor(99, 76, 128));
    if (navigation.view() == ViewMode::Perspective &&
        navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson) {
        const float cx = frame.x + frame.width * 0.5F;
        const float cy = frame.y + frame.height * 0.5F;
        const Color cross = hudColor(239, 222, 255, 0.9F);
        hud.quad(cx - 9.0F, cy - 1.0F, cx + 9.0F, cy + 1.0F, cross);
        hud.quad(cx - 1.0F, cy - 9.0F, cx + 1.0F, cy + 9.0F, cross);
    }

    // Status lines.
    std::string mode = std::string("CAMERA: ") + viewName(navigation.view());
    if (navigation.view() == ViewMode::Perspective) {
        mode += navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson
                    ? "  /  FIRST PERSON" : "  /  THIRD PERSON";
    }
    const float h = static_cast<float>(height);
    hud.text(mode, 46.0F, h - 96.0F, hudColor(221, 193, 255), 2.0F);

    const Vec3 player = navigation.playerPosition();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    char position[160]{};
    std::snprintf(position, sizeof(position),
                  "PLAYER X: %5.1f    Z: %5.1f    WALK BOUNDS: X [%g, %g]  Z [%g, %g]",
                  player.x, player.z, layout.walkMinX, layout.walkMaxX, layout.walkMinZ, layout.walkMaxZ);
    hud.text(position, 46.0F, h - 70.0F, hudColor(174, 160, 191), 1.5F);
    hud.text("WASD move   |   Arrows or Right-drag look   |   Scroll zoom   |   1-4 / F1-F4 views   |   Tab rooms   |   N reset   |   Esc quit",
             46.0F, h - 48.0F, hudColor(174, 160, 191), 1.5F);
    hud.text("Click the view or room buttons. OpenGL 3.3 renderer with placeholder geometry and textured floor.",
             46.0F, h - 26.0F, hudColor(126, 112, 144), 1.5F);
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void renderFrame(GLFWwindow* window) {
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (gFramebufferWidth <= 0 || gFramebufferHeight <= 0 || width <= 0 || height <= 0) {
        return; // minimised
    }
    // On HiDPI/Retina or Windows-scaled displays, GLFW reports window size (and mouse
    // cursor coordinates) in logical screen units while OpenGL glViewport/glScissor operate
    // in physical framebuffer pixels, so we track framebuffer size separately and scale UI
    // viewport coordinates by sx/sy while keeping HUD layout and hit-testing in window units.
    const float sx = static_cast<float>(gFramebufferWidth) / static_cast<float>(width);
    const float sy = static_cast<float>(gFramebufferHeight) / static_cast<float>(height);

    // Explicit initial state so clearing and 3D drawing never depend on prior pass state.
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    glViewport(0, 0, gFramebufferWidth, gFramebufferHeight);
    glClearColor(13.0F / 255.0F, 11.0F / 255.0F, 22.0F / 255.0F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 3D scene into the central viewport.
    const SceneViewport vp = sceneViewport(width, height);
    const auto px = static_cast<GLint>(static_cast<float>(vp.left) * sx);
    const auto py = static_cast<GLint>(static_cast<float>(height - vp.top - vp.height) * sy);
    const auto pw = static_cast<GLsizei>(static_cast<float>(vp.width) * sx);
    const auto ph = static_cast<GLsizei>(static_cast<float>(vp.height) * sy);
    glViewport(px, py, pw, ph);
    glScissor(px, py, pw, ph);
    glEnable(GL_SCISSOR_TEST);
    glClearColor(22.0F / 255.0F, 18.0F / 255.0F, 33.0F / 255.0F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(vp.width) / static_cast<float>(vp.height);
    const CameraFrame camera = navigation.camera(aspect);
    const bool library = navigation.scene() == SceneId::Library;

    const FrameData frame = library
        ? makeFrame(camera, aspect, libraryLights(),
                    glm::vec3(0.30F, 0.30F, 0.42F), glm::vec3(0.06F, 0.05F, 0.08F))
        : makeFrame(camera, aspect, relicRoomLights(),
                    glm::vec3(0.22F, 0.20F, 0.34F), glm::vec3(0.06F, 0.05F, 0.08F));

    floorRenderer.draw(navigation.scene(), frame);

    renderer.begin(frame);
    drawRoomShell(navigation.sceneLayout(), navigation.cutaway());
    if (library) {
        drawLibrary();
    } else {
        drawRelicRoom();
    }
    // The avatar is hidden only in first person, where the camera sits inside its head.
    if (!(navigation.view() == ViewMode::Perspective &&
          navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson)) {
        drawPlayer();
    }

    // 2D HUD over the whole window.
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, gFramebufferWidth, gFramebufferHeight);
    buildHud(width, height);
    hud.flush(width, height);

    // Restore GL state expected by the 3D pass so nothing leaks across passes or frames.
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void updateMovementKeys() {
    // Forward all four held states together so pressing a second movement key
    // does not accidentally release the first one.
    navigation.onKey(sanctum::Key::W, movementKeys[0]);
    navigation.onKey(sanctum::Key::A, movementKeys[1]);
    navigation.onKey(sanctum::Key::S, movementKeys[2]);
    navigation.onKey(sanctum::Key::D, movementKeys[3]);
}

void tap(sanctum::Key key) {
    // Scene/view shortcuts are one-shot commands: press and release immediately.
    navigation.onKey(key, true);
    navigation.onKey(key, false);
}

void onKey(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    if (action == GLFW_REPEAT) {
        return; // held keys are tracked by press/release, not by OS auto-repeat
    }
    const bool pressed = action == GLFW_PRESS;
    switch (key) {
    case GLFW_KEY_W: movementKeys[0] = pressed; updateMovementKeys(); return;
    case GLFW_KEY_A: movementKeys[1] = pressed; updateMovementKeys(); return;
    case GLFW_KEY_S: movementKeys[2] = pressed; updateMovementKeys(); return;
    case GLFW_KEY_D: movementKeys[3] = pressed; updateMovementKeys(); return;
    case GLFW_KEY_LEFT: navigation.onKey(sanctum::Key::ArrowLeft, pressed); return;
    case GLFW_KEY_RIGHT: navigation.onKey(sanctum::Key::ArrowRight, pressed); return;
    case GLFW_KEY_UP: navigation.onKey(sanctum::Key::ArrowUp, pressed); return;
    case GLFW_KEY_DOWN: navigation.onKey(sanctum::Key::ArrowDown, pressed); return;
    default: break;
    }
    if (!pressed) {
        return;
    }
    switch (key) {
    case GLFW_KEY_1:
    case GLFW_KEY_F1: tap(sanctum::Key::Top); break;
    case GLFW_KEY_2:
    case GLFW_KEY_F2: tap(sanctum::Key::Front); break;
    case GLFW_KEY_3:
    case GLFW_KEY_F3: tap(sanctum::Key::Side); break;
    case GLFW_KEY_4:
    case GLFW_KEY_F4: tap(sanctum::Key::Perspective); break;
    case GLFW_KEY_TAB: tap(sanctum::Key::ToggleScene); break;
    case GLFW_KEY_N: tap(sanctum::Key::ReturnToNavigation); break;
    case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(window, GLFW_TRUE); break;
    default: break;
    }
}

void setMouseCapture(GLFWwindow* window, bool active) {
    gRightMouseHeld = active;
    gHasLastCursor = false;
    navigation.onMouseLook(active);
    if (active) {
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        if (glfwRawMouseMotionSupported()) {
            glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
        }
        glfwGetCursorPos(window, &gLastCursorX, &gLastCursorY);
        gHasLastCursor = true;
    } else {
        if (glfwRawMouseMotionSupported()) {
            glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
        }
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
}

void onFocus(GLFWwindow* window, int focused) {
    if (focused) {
        gHasLastCursor = false;
        return;
    }
    if (gRightMouseHeld) {
        setMouseCapture(window, false);
    }
    // Prevent a stuck movement/look key if the user switches to another application.
    movementKeys.fill(false);
    updateMovementKeys();
    for (sanctum::Key key : {sanctum::Key::ArrowLeft, sanctum::Key::ArrowRight,
                             sanctum::Key::ArrowUp, sanctum::Key::ArrowDown}) {
        navigation.onKey(key, false);
    }
}

void onMouseButton(GLFWwindow* window, int button, int action, int /*mods*/) {
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        if (action == GLFW_PRESS && !navigation.hasCameraOverride()) {
            setMouseCapture(window, true);
        } else if (action == GLFW_RELEASE) {
            setMouseCapture(window, false);
        }
        return;
    }
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS ||
        gRightMouseHeld || navigation.hasCameraOverride()) {
        return;
    }

    // Hit-test in logical window coordinates (matching glfwGetCursorPos and ViewOverlay),
    // which remain independent of HiDPI framebuffer pixel scaling.
    double cx = 0.0;
    double cy = 0.0;
    glfwGetCursorPos(window, &cx, &cy);
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    const auto x = static_cast<float>(cx);
    const auto y = static_cast<float>(cy);
    if (viewOverlay.handleClick(navigation, x, y, static_cast<float>(width))) {
        return;
    }
    for (const SceneButton& b : sceneButtons(width)) {
        if (x >= b.bounds.x && x <= b.bounds.x + b.bounds.width &&
            y >= b.bounds.y && y <= b.bounds.y + b.bounds.height) {
            navigation.selectScene(b.scene);
            return;
        }
    }
}

void onCursorPos(GLFWwindow* /*window*/, double xpos, double ypos) {
    if (!gRightMouseHeld) {
        gHasLastCursor = false;
        return;
    }
    if (!gHasLastCursor) {
        gLastCursorX = xpos;
        gLastCursorY = ypos;
        gHasLastCursor = true;
        return;
    }
    const float dx = static_cast<float>(xpos - gLastCursorX);
    const float dy = static_cast<float>(ypos - gLastCursorY);
    gLastCursorX = xpos;
    gLastCursorY = ypos;
    navigation.onMouseMove(dx, dy);
}

void onScroll(GLFWwindow* /*window*/, double /*xoffset*/, double yoffset) {
    navigation.onScroll(static_cast<float>(yoffset));
}

void onFramebufferSize(GLFWwindow* window, int fbWidth, int fbHeight) {
    gFramebufferWidth = fbWidth;
    gFramebufferHeight = fbHeight;
    if (fbWidth > 0 && fbHeight > 0) {
        glViewport(0, 0, fbWidth, fbHeight);
        if (gRendererReady) {
            renderFrame(window);
            glfwSwapBuffers(window);
        }
    }
}

void onWindowRefresh(GLFWwindow* window) {
    if (gRendererReady) {
        renderFrame(window);
        glfwSwapBuffers(window);
    }
}

void onGlfwError(int code, const char* description) {
    std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

} // namespace

int main(int argc, char* argv[]) {
    gExeDir = argc > 0 && argv && argv[0] ? std::filesystem::path(argv[0]).parent_path()
                                          : std::filesystem::path{};
    glfwSetErrorCallback(onGlfwError);
    if (!glfwInit()) {
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* window = glfwCreateWindow(1200, 800, "Doctor Strange's Sanctum - Navigation Demo",
                                          nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "Could not create an OpenGL 3.3 window.\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    if (!gladLoadGL(glfwGetProcAddress)) {
        std::fprintf(stderr, "Could not load OpenGL functions.\n");
        glfwTerminate();
        return 1;
    }
    glfwSwapInterval(1);
    std::printf("OpenGL %s on %s\n", reinterpret_cast<const char*>(glGetString(GL_VERSION)),
                reinterpret_cast<const char*>(glGetString(GL_RENDERER)));

    glfwGetFramebufferSize(window, &gFramebufferWidth, &gFramebufferHeight);
    glfwSetKeyCallback(window, onKey);
    glfwSetWindowFocusCallback(window, onFocus);
    glfwSetMouseButtonCallback(window, onMouseButton);
    glfwSetCursorPosCallback(window, onCursorPos);
    glfwSetScrollCallback(window, onScroll);
    glfwSetFramebufferSizeCallback(window, onFramebufferSize);
    glfwSetWindowRefreshCallback(window, onWindowRefresh);

    glEnable(GL_MULTISAMPLE);
    renderer.init();
    floorRenderer.init(); // loads the floor textures once, builds one quad per room
    hud.init();
    std::fflush(stdout);
    gRendererReady = true;

    double previous = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double now = glfwGetTime();
        // Movement and camera smoothing use real elapsed time (clamped inside NavigationController::update).
        navigation.update(static_cast<float>(now - previous));
        previous = now;
        renderFrame(window);
        glfwSwapBuffers(window);
    }

    glfwTerminate();
    return 0;
}
