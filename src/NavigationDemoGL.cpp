// OpenGL 3.3 demo for the Sanctum navigation module (GLFW window, glad loader, GLM math).
// The Library is an imported room model (a gothic hall) with a code-built reading desk; the
// Relic Room shell is built in code (RoomBuilder) with tiling stone textures. Both rooms use
// imported models (Assimp).

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "sanctum/NavigationController.hpp"
#include "sanctum/Portal.hpp"
#include "sanctum/PortalScene.hpp"
#include "sanctum/ViewOverlay.hpp"
#include "Animator.hpp"
#include "LibraryLighting.hpp"
#include "Model.hpp"
#include "RoomBuilder.hpp"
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
float gTime = 0.0F;        // animation clock, advanced by deltaTime each frame
float gAspect = 16.0F / 9.0F; // last scene viewport aspect ratio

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

// Lighting shared by the scene, floor and model fragment shaders: ambient + one directional
// "moonlight" (optionally masked to a single window beam) + up to eight point lights with
// their own attenuation + one optional spotlight, Blinn-Phong with roughness-controlled
// highlights, exponential distance fog and an exposure control. The defaults (no mask, no
// spot, no fog, exposure 1) give the original look, which the Relic Room still uses.
constexpr const char* lightingGlsl = R"(
uniform vec3 uCamPos;
uniform vec3 uSunDir;        // direction pointing towards the light
uniform vec3 uSunColor;
uniform vec3 uAmbient;
// Moon beam mask: a point is lit by the sun only if, followed towards the light up to the
// plane y = uSunWindowY, it lands inside the rectangle (centre xz, half size xz).
uniform bool uSunMasked;
uniform float uSunWindowY;
uniform vec4 uSunWindow;     // xy = centre (x, z), zw = half size
uniform float uSunWindowSoft;

const int MAX_LIGHTS = 8;
uniform int uLightCount;
uniform vec3 uLightPos[MAX_LIGHTS];
uniform vec3 uLightColor[MAX_LIGHTS];
uniform vec3 uLightAtten[MAX_LIGHTS]; // constant, linear, quadratic

uniform bool uSpotOn;
uniform vec3 uSpotPos;
uniform vec3 uSpotDir;       // direction the cone points (normalised)
uniform vec3 uSpotColor;
uniform vec2 uSpotCos;       // cos(inner), cos(outer)
uniform vec3 uSpotAtten;

uniform vec3 uFogColor;
uniform float uFogDensity;   // 0 = no fog
uniform float uExposure;     // 1 = default

vec3 shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float rough) {
    float diffuse = max(dot(N, L), 0.0);
    if (diffuse <= 0.0) return vec3(0.0);
    vec3 H = normalize(L + V);
    float shininess = mix(96.0, 4.0, rough);
    float specular = pow(max(dot(N, H), 0.0), shininess) * (1.0 - rough) * 0.6;
    return radiance * (albedo * diffuse + vec3(specular));
}

float attenuate(vec3 k, float d) { return 1.0 / (k.x + k.y * d + k.z * d * d); }

float sunMask(vec3 P) {
    if (!uSunMasked) return 1.0;
    vec3 L = normalize(uSunDir);
    vec2 q = P.xz + L.xz * ((uSunWindowY - P.y) / max(L.y, 0.05));
    vec2 outside = abs(q - uSunWindow.xy) - uSunWindow.zw;
    return 1.0 - smoothstep(-uSunWindowSoft, uSunWindowSoft, max(outside.x, outside.y));
}

vec3 lightSurface(vec3 N, vec3 P, vec3 albedo, float rough) {
    vec3 V = normalize(uCamPos - P);
    vec3 color = uAmbient * albedo;
    color += shade(N, V, normalize(uSunDir), uSunColor * sunMask(P), albedo, rough);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 toLight = uLightPos[i] - P;
        float d = max(length(toLight), 0.0001);
        color += shade(N, V, toLight / d, uLightColor[i] * attenuate(uLightAtten[i], d), albedo, rough);
    }
    if (uSpotOn) {
        vec3 toLight = uSpotPos - P;
        float d = max(length(toLight), 0.0001);
        vec3 L = toLight / d;
        float cone = smoothstep(uSpotCos.y, uSpotCos.x, dot(-L, uSpotDir));
        if (cone > 0.0) color += shade(N, V, L, uSpotColor * cone * attenuate(uSpotAtten, d), albedo, rough);
    }
    return color;
}

// Lit colour fades to the fog colour with distance from the camera. Emissive parts are added
// after this, so glows stay visible through the fog.
vec3 applyFog(vec3 color, vec3 P) {
    if (uFogDensity <= 0.0) return color;
    return mix(uFogColor, color, exp(-uFogDensity * length(P - uCamPos)));
}

vec4 toDisplay(vec3 color) {
    color = vec3(1.0) - exp(-color * 1.4 * uExposure); // exposure tone mapping
    return vec4(pow(color, vec3(1.0 / 2.2)), 1.0);     // linear -> sRGB (gamma 2.2)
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
    vec3 color = applyFog(lightSurface(normalize(vNormal), vWorldPos, uTint, uRoughness), vWorldPos);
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
    fragColor = toDisplay(applyFog(lightSurface(N, vPos, albedo, rough), vPos));
}
)";

// glTF models (assets/models): base colour, normal and metallic-roughness maps.
constexpr const char* modelVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent; // xyz = tangent, w = bitangent sign; zero if absent
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMatrix;
out vec3 vPos;
out vec3 vNormal;
out vec2 vUV;
out vec4 vTangent;
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vPos = world.xyz;
    vNormal = uNormalMatrix * aNormal;
    vUV = aUV;
    vTangent = vec4(mat3(uModel) * aTangent.xyz, aTangent.w);
    gl_Position = uProj * uView * world;
}
)";

// Same as modelVertexShader, with GPU skinning: each vertex is moved by up to four bones
// (uBones = node global * inverse bind, model space) before uModel places the model.
constexpr const char* skinnedModelVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent;
layout(location = 4) in ivec4 aBoneIds;
layout(location = 5) in vec4 aBoneWeights;
uniform mat4 uBones[200];
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMatrix;
out vec3 vPos;
out vec3 vNormal;
out vec2 vUV;
out vec4 vTangent;
void main() {
    mat4 skin = aBoneWeights.x * uBones[aBoneIds.x] + aBoneWeights.y * uBones[aBoneIds.y] +
                aBoneWeights.z * uBones[aBoneIds.z] + aBoneWeights.w * uBones[aBoneIds.w];
    vec4 world = uModel * (skin * vec4(aPos, 1.0));
    vPos = world.xyz;
    // Bones are rotations with uniform scale, so mat3(skin) keeps normals perpendicular.
    vNormal = uNormalMatrix * (mat3(skin) * aNormal);
    vUV = aUV;
    vTangent = vec4(mat3(uModel) * (mat3(skin) * aTangent.xyz), aTangent.w);
    gl_Position = uProj * uView * world;
}
)";

constexpr const char* modelFragmentMain = R"(
in vec3 vPos;
in vec3 vNormal;
in vec2 vUV;
in vec4 vTangent;
out vec4 fragColor;
uniform sampler2D uBaseColorMap;    // sRGB
uniform sampler2D uNormalMap;
uniform sampler2D uMetalRoughMap;   // roughness in G
uniform bool uHasBaseColorMap;
uniform bool uHasNormalMap;
uniform bool uHasMetalRoughMap;
uniform vec4 uBaseColorFactor;
uniform float uRoughnessFactor;
uniform vec3 uTint;                 // per-placement colour multiplier
uniform float uEmissive;            // per-placement glow
uniform int uAlphaMode;             // 0 opaque, 1 mask, 2 blend
uniform float uAlphaCutoff;
uniform vec4 uClipPlane;            // discards where dot(xyz, world pos) > w (room cutaways)
void main() {
    if (dot(uClipPlane.xyz, vPos) > uClipPlane.w) discard;
    vec4 base = uBaseColorFactor;
    if (uHasBaseColorMap) base *= texture(uBaseColorMap, vUV);
    base.rgb *= uTint;
    if (uAlphaMode == 1 && base.a < uAlphaCutoff) discard;
    if (uAlphaMode == 2 && base.a < 0.01) discard;

    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N; // double-sided materials light their back faces too
    if (uHasNormalMap && dot(vTangent.xyz, vTangent.xyz) > 1e-6) {
        vec3 T = normalize(vTangent.xyz - N * dot(N, vTangent.xyz));
        vec3 B = cross(N, T) * (vTangent.w < 0.0 ? -1.0 : 1.0);
        vec3 t = texture(uNormalMap, vUV).xyz * 2.0 - 1.0;
        N = normalize(T * t.x + B * t.y + N * t.z);
    }
    float rough = uRoughnessFactor;
    if (uHasMetalRoughMap) rough *= texture(uMetalRoughMap, vUV).g;
    rough = clamp(rough, 0.05, 1.0);

    vec3 color = applyFog(lightSurface(N, vPos, base.rgb, rough), vPos) + base.rgb * uEmissive;
    fragColor = vec4(toDisplay(color).rgb, uAlphaMode == 2 ? base.a : 1.0);
}
)";

// Fragment shaders are "#version" + shared lighting + their own main().
std::string withLighting(const char* fragmentMain) {
    return std::string("#version 330 core\n") + lightingGlsl + fragmentMain;
}

// Portal surface: a flat quad whose UVs swirl over time (twisted more towards the centre),
// faded out radially and drawn with additive blending.
constexpr const char* portalVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;   // unit quad in XY, -0.5..0.5
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vUV;
void main() {
    vUV = aPos.xy + 0.5;
    gl_Position = uProj * uView * uModel * vec4(aPos, 1.0);
}
)";

constexpr const char* portalFragmentShader = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform vec3 uColor;
uniform float uTime;       // seconds, advanced by deltaTime
uniform float uIntensity;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x),
               mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}
void main() {
    vec2 p = vUV * 2.0 - 1.0;                 // -1..1 across the opening
    float r = length(p);
    float angle = atan(p.y, p.x);
    float twist = angle + (1.0 - r) * 4.0 - uTime * 1.6;   // time-based UV distortion
    vec2 q = vec2(cos(twist), sin(twist)) * r;
    float n = noise(q * 3.0 + uTime * 0.4) * 0.6 + noise(q * 7.0 - uTime * 0.7) * 0.4;
    float bands = 0.5 + 0.5 * sin(twist * 3.0 + n * 6.0);
    float falloff = smoothstep(1.0, 0.55, r);                // radial fade to the edge
    float rim = smoothstep(0.72, 0.92, r) * smoothstep(1.0, 0.92, r);
    float glow = (bands * 0.7 + n * 0.6 + (1.0 - r) * 0.4) * falloff + rim * 1.4;
    fragColor = vec4(uColor * glow * uIntensity, 1.0);
}
)";

// Night sky behind the clerestory windows: emissive (unlit, so lighting never touches it),
// a dark blue gradient with twinkling stars.
constexpr const char* skyVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUV;    // world metres / 2
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vUV;
out float vHeight;
void main() {
    vUV = aUV;
    vHeight = aPos.y;
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
)";

constexpr const char* skyFragmentShader = R"(#version 330 core
in vec2 vUV;
in float vHeight;
out vec4 fragColor;
uniform float uTime;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
    vec3 sky = mix(vec3(0.012, 0.016, 0.045), vec3(0.035, 0.055, 0.13),
                   clamp((vHeight - 5.0) / 4.0, 0.0, 1.0));
    vec2 g = vUV * 24.0;
    vec2 cell = floor(g);
    vec2 offset = vec2(hash(cell + 3.1), hash(cell + 7.7)) - 0.5;
    float d = length(fract(g) - 0.5 - offset * 0.6);
    float h = hash(cell);
    float twinkle = 0.65 + 0.35 * sin(uTime * 2.0 + h * 40.0);
    float star = step(0.82, h) * smoothstep(0.09, 0.0, d) * twinkle;
    fragColor = vec4(pow(sky + vec3(0.9, 0.93, 1.0) * star, vec3(1.0 / 2.2)), 1.0);
}
)";

// Green floor mist inside the Library entrance: a flat quad (unit square in XZ) drawn with
// additive blending, scrolling value noise, faded towards its edges and towards the room
// (UV x = 0 at the door, 1 at the room side).
constexpr const char* mistVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;   // unit quad in XY, -0.5..0.5
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vUV;
void main() {
    vUV = aPos.xy + 0.5;
    gl_Position = uProj * uView * uModel * vec4(aPos, 1.0);
}
)";

constexpr const char* mistFragmentShader = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform vec3 uColor;
uniform float uAlpha;
uniform float uTime;
uniform float uExposure;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x),
               mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}
void main() {
    vec2 p = vUV * vec2(3.0, 4.0);
    float n = noise(p + vec2(uTime * 0.25, uTime * 0.07)) * 0.6
            + noise(p * 2.3 - vec2(uTime * 0.18, -uTime * 0.11)) * 0.4;
    float edge = smoothstep(0.0, 0.25, vUV.y) * smoothstep(1.0, 0.75, vUV.y);
    float towardsRoom = smoothstep(1.0, 0.15, vUV.x);
    float a = uAlpha * n * edge * towardsRoom;
    vec3 c = vec3(1.0) - exp(-uColor * 1.4 * uExposure);
    fragColor = vec4(pow(c, vec3(1.0 / 2.2)) * a, 1.0);
}
)";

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
    glm::vec3 attenuation{1.0F, 0.09F, 0.032F}; // constant, linear, quadratic
};

struct FrameUniforms {
    GLint uView{-1};
    GLint uProj{-1};
    GLint uCamPos{-1};
    GLint uSunDir{-1};
    GLint uSunColor{-1};
    GLint uAmbient{-1};
    GLint uSunMasked{-1}, uSunWindowY{-1}, uSunWindow{-1}, uSunWindowSoft{-1};
    GLint uLightCount{-1};
    GLint uLightPos{-1};
    GLint uLightColor{-1};
    GLint uLightAtten{-1};
    GLint uSpotOn{-1}, uSpotPos{-1}, uSpotDir{-1}, uSpotColor{-1}, uSpotCos{-1}, uSpotAtten{-1};
    GLint uFogColor{-1}, uFogDensity{-1}, uExposure{-1};

    void cache(GLuint program) {
        auto loc = [program](const char* name) { return glGetUniformLocation(program, name); };
        uView = loc("uView");
        uProj = loc("uProj");
        uCamPos = loc("uCamPos");
        uSunDir = loc("uSunDir");
        uSunColor = loc("uSunColor");
        uAmbient = loc("uAmbient");
        uSunMasked = loc("uSunMasked");
        uSunWindowY = loc("uSunWindowY");
        uSunWindow = loc("uSunWindow");
        uSunWindowSoft = loc("uSunWindowSoft");
        uLightCount = loc("uLightCount");
        uLightPos = loc("uLightPos[0]");
        uLightColor = loc("uLightColor[0]");
        uLightAtten = loc("uLightAtten[0]");
        uSpotOn = loc("uSpotOn");
        uSpotPos = loc("uSpotPos");
        uSpotDir = loc("uSpotDir");
        uSpotColor = loc("uSpotColor");
        uSpotCos = loc("uSpotCos");
        uSpotAtten = loc("uSpotAtten");
        uFogColor = loc("uFogColor");
        uFogDensity = loc("uFogDensity");
        uExposure = loc("uExposure");
    }
};

// Exposure for every lit shader; [ and ] change it while testing.
float gExposure = 1.0F;

// Everything both shaders need once per frame: camera matrices and the room's lights.
struct FrameData {
    glm::vec3 sunDir{glm::normalize(glm::vec3(0.35F, 1.0F, 0.55F))}; // towards the light
    glm::mat4 view{1.0F};
    glm::mat4 proj{1.0F};
    glm::vec3 camPos{};
    const PointLight* lights{};
    std::size_t lightCount{};
    glm::vec3 sunColor{};
    glm::vec3 ambient{};
    // Optional: moon beam mask, spotlight, fog (all off by default).
    bool sunMasked{false};
    float sunWindowY{0.0F};
    glm::vec4 sunWindow{0.0F};
    float sunWindowSoft{0.25F};
    bool spotOn{false};
    glm::vec3 spotPos{};
    glm::vec3 spotDir{0.0F, -1.0F, 0.0F};
    glm::vec3 spotColor{};
    glm::vec2 spotCos{1.0F, 1.0F};
    glm::vec3 spotAtten{1.0F, 0.0F, 0.0F};
    glm::vec3 fogColor{};
    float fogDensity{0.0F};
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

    glUniform3fv(uniforms.uSunDir, 1, glm::value_ptr(frame.sunDir));
    glUniform3fv(uniforms.uSunColor, 1, glm::value_ptr(frame.sunColor));
    glUniform3fv(uniforms.uAmbient, 1, glm::value_ptr(frame.ambient));

    constexpr int maxLights = 8; // MAX_LIGHTS in lightingGlsl
    const int count = static_cast<int>(std::min<std::size_t>(frame.lightCount, maxLights));
    std::array<glm::vec3, maxLights> positions{};
    std::array<glm::vec3, maxLights> colors{};
    std::array<glm::vec3, maxLights> attenuations{};
    attenuations.fill(glm::vec3(1.0F, 0.0F, 0.0F));
    for (int i = 0; i < count; ++i) {
        positions[static_cast<std::size_t>(i)] = frame.lights[i].position;
        colors[static_cast<std::size_t>(i)] = frame.lights[i].color;
        attenuations[static_cast<std::size_t>(i)] = frame.lights[i].attenuation;
    }
    glUniform1i(uniforms.uLightCount, count);
    glUniform3fv(uniforms.uLightPos, maxLights, glm::value_ptr(positions[0]));
    glUniform3fv(uniforms.uLightColor, maxLights, glm::value_ptr(colors[0]));
    glUniform3fv(uniforms.uLightAtten, maxLights, glm::value_ptr(attenuations[0]));

    glUniform1i(uniforms.uSunMasked, frame.sunMasked ? 1 : 0);
    glUniform1f(uniforms.uSunWindowY, frame.sunWindowY);
    glUniform4fv(uniforms.uSunWindow, 1, glm::value_ptr(frame.sunWindow));
    glUniform1f(uniforms.uSunWindowSoft, frame.sunWindowSoft);
    glUniform1i(uniforms.uSpotOn, frame.spotOn ? 1 : 0);
    glUniform3fv(uniforms.uSpotPos, 1, glm::value_ptr(frame.spotPos));
    glUniform3fv(uniforms.uSpotDir, 1, glm::value_ptr(frame.spotDir));
    glUniform3fv(uniforms.uSpotColor, 1, glm::value_ptr(frame.spotColor));
    glUniform2fv(uniforms.uSpotCos, 1, glm::value_ptr(frame.spotCos));
    glUniform3fv(uniforms.uSpotAtten, 1, glm::value_ptr(frame.spotAtten));
    glUniform3fv(uniforms.uFogColor, 1, glm::value_ptr(frame.fogColor));
    glUniform1f(uniforms.uFogDensity, frame.fogDensity);
    glUniform1f(uniforms.uExposure, gExposure);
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
    std::vector<GLuint> floorVAO; // 0 = Library (unused: the hall model has a floor), 1 = Relic Room, 2.. = portal worlds

    void init(const std::vector<sanctum::PortalWorld>& worlds) {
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

        floorVAO.push_back(createFloorQuad(NavigationController::layoutFor(SceneId::Library)));
        floorVAO.push_back(createFloorQuad(NavigationController::layoutFor(SceneId::RelicRoom)));
        for (const sanctum::PortalWorld& world : worlds) {
            floorVAO.push_back(createFloorQuad(world.layout));
        }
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

    void draw(std::size_t floorIndex, const FrameData& frame) {
        applyFrame(floorShader, frameUniforms, frame); // glUseProgram + cached per-frame uniforms
        const glm::mat4 model(1.0F);    // the quad is already built in world space
        glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));

        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, floorDiff);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, floorNorm);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, floorRough);
        glUniform1i(uDiffuse, 0);
        glUniform1i(uNormal, 1);
        glUniform1i(uRough, 2);

        glBindVertexArray(floorVAO[floorIndex]);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        glActiveTexture(GL_TEXTURE0);
    }
};

FloorRenderer floorRenderer;

// ---------------------------------------------------------------------------
// Models from assets/models (loaded with Assimp) and the code-built room shell
// ---------------------------------------------------------------------------

enum class ModelPass { Opaque, Blend }; // blended parts are drawn after everything opaque

struct ModelStyle {
    glm::vec3 tint{1.0F};
    float emissive{0.0F};
    bool additive{false}; // glow effects add light instead of covering what is behind
    glm::vec4 clip{0.0F, 0.0F, 0.0F, 1.0F}; // see uClipPlane; the default never clips
};

// One model shader program (static or skinned vertex shader, same fragment shader).
struct ModelProgram {
    GLuint program{};
    FrameUniforms frameUniforms;
    GLint uModel{-1}, uNormalMatrix{-1}, uBaseColorFactor{-1}, uRoughnessFactor{-1};
    GLint uTint{-1}, uEmissive{-1}, uAlphaMode{-1}, uAlphaCutoff{-1};
    GLint uHasBaseColorMap{-1}, uHasNormalMap{-1}, uHasMetalRoughMap{-1}, uClipPlane{-1};
    GLint uBones{-1};

    void init(const char* vertexShader) {
        program = linkProgram(vertexShader, withLighting(modelFragmentMain).c_str());
        frameUniforms.cache(program);
        auto loc = [this](const char* name) { return glGetUniformLocation(program, name); };
        uModel = loc("uModel");
        uNormalMatrix = loc("uNormalMatrix");
        uBaseColorFactor = loc("uBaseColorFactor");
        uRoughnessFactor = loc("uRoughnessFactor");
        uTint = loc("uTint");
        uEmissive = loc("uEmissive");
        uAlphaMode = loc("uAlphaMode");
        uAlphaCutoff = loc("uAlphaCutoff");
        uHasBaseColorMap = loc("uHasBaseColorMap");
        uHasNormalMap = loc("uHasNormalMap");
        uHasMetalRoughMap = loc("uHasMetalRoughMap");
        uClipPlane = loc("uClipPlane");
        uBones = loc("uBones[0]");
        glUseProgram(program);
        glUniform1i(loc("uBaseColorMap"), 0);
        glUniform1i(loc("uNormalMap"), 1);
        glUniform1i(loc("uMetalRoughMap"), 2);
    }
};

struct ModelRenderer {
    ModelProgram staticProgram;
    ModelProgram skinnedProgram;
    const ModelProgram* active = &staticProgram; // set by begin() / beginSkinned()

    std::vector<sanctum::Model> libraryModels; // one per libraryModels() entry (placed ones only)
    std::vector<sanctum::Model> relicModels;   // one per relicRoomModels() entry (unloaded = MISSING)
    sanctum::ModelMaterial stone;            // tiling wall texture for the code-built shell
    sanctum::Model player;                   // the player character (not a scene model)

    void init() {
        staticProgram.init(modelVertexShader);
        skinnedProgram.init(skinnedModelVertexShader);

        // Loaded once at startup; 4K textures are shrunk to 2048 px.
        // Reserved (unplaced) Library entries are not loaded.
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            libraryModels.push_back(slot.placed && !slot.path.empty() ? sanctum::loadModel(assetPath(slot.path))
                                                                      : sanctum::Model{});
        }
        for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
            relicModels.push_back(slot.path.empty() ? sanctum::Model{} : sanctum::loadModel(assetPath(slot.path)));
        }

        // The player character, shared by every scene.
        // Skinned on the GPU (bone data kept); other skinned models keep the CPU rest pose.
        player = sanctum::loadModel(assetPath(sanctum::playerModelPath), 2048, true);

        // Stone for walls, niches, arches, window frames and portal frames.
        stone.baseColorMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_diff_2k.jpg").c_str(), true);
        stone.normalMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_nor_gl_2k.jpg").c_str(), false);
        // Greyscale roughness map: the shader reads roughness from the green channel.
        stone.metallicRoughnessMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_rough_2k.jpg").c_str(), false);
        if (stone.baseColorMap == 0) stone.baseColorMap = solidTexture(96, 88, 104, true);
    }

    // Draws a RoomBuilder mesh with the stone material, skipping parts the cutaway hides.
    void drawRoomMesh(const sanctum::RoomMesh& mesh, const sanctum::RoomCutaway& cut) {
        const glm::mat4 identity(1.0F);
        const glm::mat3 identity3(1.0F);
        const glm::vec3 white(1.0F);
        glUniformMatrix4fv(active->uModel, 1, GL_FALSE, glm::value_ptr(identity));
        glUniformMatrix3fv(active->uNormalMatrix, 1, GL_FALSE, glm::value_ptr(identity3));
        glUniform3fv(active->uTint, 1, glm::value_ptr(white));
        glUniform1f(active->uEmissive, 0.0F);
        glUniform4f(active->uClipPlane, 0.0F, 0.0F, 0.0F, 1.0F);
        glUniform4fv(active->uBaseColorFactor, 1, glm::value_ptr(stone.baseColorFactor));
        glUniform1f(active->uRoughnessFactor, stone.roughnessFactor);
        glUniform1i(active->uAlphaMode, 0);
        glUniform1f(active->uAlphaCutoff, 0.5F);
        glUniform1i(active->uHasBaseColorMap, stone.baseColorMap != 0);
        glUniform1i(active->uHasNormalMap, stone.normalMap != 0);
        glUniform1i(active->uHasMetalRoughMap, stone.metallicRoughnessMap != 0);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, stone.baseColorMap);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, stone.normalMap);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, stone.metallicRoughnessMap);
        drawParts(mesh, cut);
        glActiveTexture(GL_TEXTURE0);
    }

    static void drawParts(const sanctum::RoomMesh& mesh, const sanctum::RoomCutaway& cut) {
        if (mesh.vao == 0) {
            return;
        }
        glBindVertexArray(mesh.vao);
        for (std::size_t p = 0; p < mesh.count.size(); ++p) {
            const auto part = static_cast<sanctum::ShellPart>(p);
            const bool hidden = (part == sanctum::ShellPart::Ceiling && cut.hideCeiling) ||
                                (part == sanctum::ShellPart::FrontWall && cut.hideFrontWall) ||
                                (part == sanctum::ShellPart::RightWall && cut.hideRightWall);
            if (hidden || mesh.count[p] == 0) {
                continue;
            }
            glDrawElements(GL_TRIANGLES, mesh.count[p], GL_UNSIGNED_INT,
                           reinterpret_cast<void*>(static_cast<std::size_t>(mesh.first[p]) * sizeof(unsigned)));
        }
    }

    void begin(const FrameData& frame) {
        active = &staticProgram;
        applyFrame(active->program, active->frameUniforms, frame);
    }

    // For a GPU-skinned model: the skinned program and this frame's bone matrices.
    void beginSkinned(const FrameData& frame, const glm::mat4* bones, int boneCount) {
        active = &skinnedProgram;
        applyFrame(active->program, active->frameUniforms, frame);
        glUniformMatrix4fv(active->uBones, std::min(boneCount, sanctum::maxSkinBones), GL_FALSE,
                           glm::value_ptr(bones[0]));
    }

    // Back to the static program (its frame uniforms are still set from begin()).
    void endSkinned() {
        active = &staticProgram;
        glUseProgram(staticProgram.program);
    }

    void draw(const sanctum::Model& model, const glm::mat4& placement, ModelPass pass,
              const ModelStyle& style = {}) {
        if (!model.loaded) {
            return;
        }
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(placement)));
        glUniformMatrix4fv(active->uModel, 1, GL_FALSE, glm::value_ptr(placement));
        glUniformMatrix3fv(active->uNormalMatrix, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform3fv(active->uTint, 1, glm::value_ptr(style.tint));
        glUniform1f(active->uEmissive, style.emissive);
        glUniform4fv(active->uClipPlane, 1, glm::value_ptr(style.clip));
        if (pass == ModelPass::Blend) {
            glBlendFunc(GL_SRC_ALPHA, style.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        }

        static const sanctum::ModelMaterial defaultMaterial;
        for (const sanctum::ModelPrimitive& prim : model.primitives) {
            const sanctum::ModelMaterial& m =
                prim.material >= 0 ? model.materials[static_cast<std::size_t>(prim.material)]
                                   : defaultMaterial;
            const bool blended = m.alphaMode == sanctum::AlphaMode::Blend;
            if (blended != (pass == ModelPass::Blend)) {
                continue;
            }
            glUniform4fv(active->uBaseColorFactor, 1, glm::value_ptr(m.baseColorFactor));
            glUniform1f(active->uRoughnessFactor, m.roughnessFactor);
            glUniform1i(active->uAlphaMode, static_cast<int>(m.alphaMode));
            glUniform1f(active->uAlphaCutoff, m.alphaCutoff);
            glUniform1i(active->uHasBaseColorMap, m.baseColorMap != 0);
            glUniform1i(active->uHasNormalMap, m.normalMap != 0);
            glUniform1i(active->uHasMetalRoughMap, m.metallicRoughnessMap != 0);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, m.baseColorMap);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, m.normalMap);
            glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, m.metallicRoughnessMap);

            if (m.doubleSided) {
                glDisable(GL_CULL_FACE);
            }
            glBindVertexArray(prim.vao);
            glDrawElements(GL_TRIANGLES, prim.indexCount, GL_UNSIGNED_INT, nullptr);
            if (m.doubleSided) {
                glEnable(GL_CULL_FACE);
            }
        }
        glActiveTexture(GL_TEXTURE0);
    }
};

ModelRenderer models;

// The models come in their own units and origins (the pillar is in centimetres, the window
// sits far from its origin), so placement uses each model's measured bounding box.

// Uniformly scales the model to `height` and stands its base centred on `floorPoint`.
// `stretchZ` scales the model's Z further (a longer room) after the uniform scale.
glm::mat4 standModel(const sanctum::Model& m, glm::vec3 floorPoint, float height, float yaw = 0.0F,
                     float stretchZ = 1.0F) {
    const float s = height / std::max(m.size().y, 0.0001F);
    const glm::vec3 baseCenter{(m.boundsMin.x + m.boundsMax.x) * 0.5F, m.boundsMin.y,
                               (m.boundsMin.z + m.boundsMax.z) * 0.5F};
    glm::mat4 t = glm::translate(glm::mat4(1.0F), floorPoint);
    t = glm::rotate(t, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    t = glm::scale(t, glm::vec3(s, s, s * stretchZ));
    return glm::translate(t, -baseCenter);
}

// Uniformly scales the model so its widest horizontal side is `width`, centred on `center`.
glm::mat4 centerModel(const sanctum::Model& m, glm::vec3 center, float width, float yaw = 0.0F) {
    const glm::vec3 size = m.size();
    const float s = width / std::max(std::max(size.x, size.z), 0.0001F);
    glm::mat4 t = glm::translate(glm::mat4(1.0F), center);
    t = glm::rotate(t, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    t = glm::scale(t, glm::vec3(s));
    return glm::translate(t, -(m.boundsMin + m.boundsMax) * 0.5F);
}

// Box walls and ceiling for the portal worlds (`tint` colours them).
void drawRoomShell(const sanctum::SceneLayout& layout, const sanctum::RoomCutaway& cut,
                   glm::vec3 tint = glm::vec3(1.0F)) {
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
    const Material wall{srgb(88, 72, 104) * tint, 0.9F};
    const Material sideWall{srgb(74, 62, 92) * tint, 0.9F};
    const Material ceiling{srgb(60, 50, 76) * tint, 0.95F};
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


// All Library light values (see LibraryLighting.hpp). Mutable on purpose: horror mode can
// dim, recolour, flare or strobe any of them at run time; everything below reads it each frame.
sanctum::LibraryLighting gLibraryLighting = sanctum::makeLibraryLighting();

// Point lights in the Library: the four candles, then the green entrance light. 5 of the
// shader's 8 slots; the spotlight and the moon have their own uniforms.
constexpr std::size_t libraryPointLightCount = std::tuple_size_v<decltype(gLibraryLighting.candles)> + 1;
static_assert(libraryPointLightCount <= 8, "the lighting shader holds at most MAX_LIGHTS = 8 point lights");

// Candle flame brightness this frame (0 when the candle is off), shared by light and flame.
float candleFlicker(const sanctum::CandleLight& c) { return c.enabled ? c.flicker(gTime) : 0.0F; }
float entrancePulse() {
    const sanctum::EntranceLight& e = gLibraryLighting.entranceLight;
    return e.enabled ? e.pulse(gTime) : 0.0F;
}

// Evaluated every frame (flicker and pulse use the elapsed time gTime).
const std::array<PointLight, libraryPointLightCount>& libraryLights() {
    static std::array<PointLight, libraryPointLightCount> lights{};
    const sanctum::LibraryLighting& l = gLibraryLighting;
    for (std::size_t i = 0; i < l.candles.size(); ++i) {
        const sanctum::CandleLight& c = l.candles[i];
        lights[i] = {c.position, sanctum::displayToLinear(c.color) * c.intensity * candleFlicker(c), c.attenuation.asVec3()};
    }
    const sanctum::EntranceLight& e = l.entranceLight;
    lights[l.candles.size()] = {e.position, sanctum::displayToLinear(e.color) * e.intensity * entrancePulse(),
                                 e.attenuation.asVec3()};
    return lights;
}

// Moon beam, spotlight and fog for the Library frame.
void applyLibraryLighting(FrameData& frame, bool orthographic) {
    const sanctum::LibraryLighting& l = gLibraryLighting;
    frame.ambient = l.ambient;
    frame.sunDir = glm::normalize(l.moon.towardsLight);
    frame.sunColor = l.moon.enabled ? sanctum::displayToLinear(l.moon.color) * l.moon.intensity : glm::vec3(0.0F);
    frame.sunMasked = true;
    frame.sunWindowY = l.moon.windowHeight;
    frame.sunWindow = {l.moon.windowCenter, l.moon.windowHalfSize};
    frame.sunWindowSoft = l.moon.edgeSoftness;
    frame.spotOn = l.spot.enabled;
    frame.spotPos = l.spot.position;
    frame.spotDir = glm::normalize(l.spot.target - l.spot.position);
    frame.spotColor = sanctum::displayToLinear(l.spot.color) * l.spot.intensity;
    frame.spotCos = {std::cos(glm::radians(l.spot.innerDegrees)), std::cos(glm::radians(l.spot.outerDegrees))};
    frame.spotAtten = l.spot.attenuation.asVec3();
    frame.fogColor = sanctum::displayToLinear(l.fogColor);
    // The fixed views look from far outside the hall (an orthographic camera tens of metres
    // away), where distance fog would hide the whole room: fog is for the perspective views.
    frame.fogDensity = orthographic ? 0.0F : l.fogDensity;
}

// One candle: wax stick and a flame that glows with the candle's flicker.
void drawCandle(glm::vec3 base, float height, const sanctum::CandleLight& light) {
    renderer.box(base + glm::vec3(0.0F, height * 0.5F, 0.0F), {0.035F, height * 0.5F, 0.035F},
                 {srgb(225, 214, 190), 0.5F});
    renderer.ball(base + glm::vec3(0.0F, height + 0.05F, 0.0F), 0.035F,
                  {srgb(255, 170, 70), 0.5F, 3.0F * candleFlicker(light)});
}

void drawLibrary(const sanctum::RoomCutaway& cut) {
    namespace props = sanctum::library_props;
    const sanctum::LibraryLighting& l = gLibraryLighting;

    // The reading table and the book set are models (libraryModels()); the candle stands on
    // the tabletop beside the books (flame about 0.3 m up, its light 0.35 m up).
    drawCandle(props::tableCandleBase(), 0.25F, l.candles[0]);

    // Iron candelabra (three candles) beside the west apse column.
    const Material iron{srgb(40, 36, 34), 0.35F};
    const glm::vec3 cb = props::candelabraBase();
    const float h = props::candelabraHeight;
    renderer.box(cb + glm::vec3(0.0F, 0.03F, 0.0F), {0.2F, 0.03F, 0.2F}, iron);
    renderer.box(cb + glm::vec3(0.0F, h * 0.5F, 0.0F), {0.025F, h * 0.5F, 0.025F}, iron);
    renderer.box(cb + glm::vec3(0.0F, h - 0.02F, 0.0F), {0.24F, 0.02F, 0.025F}, iron);
    for (float dx : {-0.22F, 0.0F, 0.22F}) {
        drawCandle(cb + glm::vec3(dx, h, 0.0F), dx == 0.0F ? 0.16F : 0.12F, l.candles[1]);
    }

    // Wall sconces on two piers: a bracket and a candle.
    auto sconce = [&](glm::vec3 mount, float outward, const sanctum::CandleLight& light) {
        renderer.box(mount + glm::vec3(-outward * 0.06F, 0.0F, 0.0F), {0.06F, 0.02F, 0.05F}, iron); // arm to the pier
        renderer.box(mount + glm::vec3(0.0F, -0.08F, 0.0F), {0.015F, 0.08F, 0.015F}, iron);        // drip pin
        drawCandle(mount, 0.14F, light);
    };
    sconce(props::entranceSconce(), -1.0F, l.candles[2]); // on the pier's west face
    sconce(props::westSconce(), 1.0F, l.candles[3]);      // on the pier's east face

    // Green rim around the east (entrance) door: thin emissive strips, unlit and unfogged.
    // The Side view cuts the +X wall away and the Top view everything above the aisle ceiling.
    const sanctum::EntranceLight& e = l.entranceLight;
    if (e.enabled && !cut.hideRightWall) {
        const Material rim{sanctum::displayToLinear(e.color), 0.5F, e.rimEmissive * (0.6F + 0.4F * entrancePulse())};
        const float x = props::doorX() - e.rimThickness;
        const float z0 = props::doorCenterZ();
        const float halfW = props::doorHalfWidth();
        const float bottom = props::doorBottom();
        const float top = props::doorTop();
        const float t = e.rimThickness;
        for (float side : {-1.0F, 1.0F}) {
            renderer.box({x, (bottom + top) * 0.5F, z0 + side * halfW}, {t, (top - bottom) * 0.5F, t}, rim);
        }
        if (!cut.hideCeiling) {
            renderer.box({x, top, z0}, {t, t, halfW + t}, rim);
        }
        renderer.box({x, bottom + 0.01F, z0}, {t, 0.01F, halfW}, rim); // threshold glow
    }
}

// ---------------------------------------------------------------------------
// Relic Room: code-built shell, model table, portals
// ---------------------------------------------------------------------------

const glm::vec3 centralRelicColor = srgb(101, 193, 231);
const glm::vec3 missingTint = srgb(255, 0, 255); // bright magenta marks a MISSING model

glm::vec3 toGlm(const std::array<float, 3>& c) { return {c[0], c[1], c[2]}; }

struct RelicRoomShell {
    sanctum::RoomMesh stone; // walls, niches, window frames, mullions, arches, pedestal, block
    sanctum::RoomMesh sky;   // night-sky quads behind the windows

    // Built once at startup from the room layout.
    void build() {
        using sanctum::Opening;
        using sanctum::ShellPart;
        using sanctum::WallSpec;
        const sanctum::SceneLayout& room = NavigationController::layoutFor(SceneId::RelicRoom);
        const float H = room.height;
        constexpr float T = 0.6F; // wall thickness, outside the room extents
        sanctum::RoomBuilder b;

        // Long walls (x = +-12) run past the corners. Openings are positioned along z.
        const float longStart = room.minZ - T;
        std::vector<Opening> longOpenings;
        for (float z : {-13.0F, 0.0F, 13.0F}) { // burial niches: 1.6 x 2.2 x 0.45, sill 0.6
            longOpenings.push_back({z - longStart, 1.6F, 0.6F, 2.2F, 0.45F, false});
        }
        for (float z : {-10.5F, -3.5F, 3.5F, 10.5F}) { // clerestory windows: 1.4 x 2.4, sill 5.8
            longOpenings.push_back({z - longStart, 1.4F, 5.8F, 2.4F, T, true});
        }
        const WallSpec west{{room.minX, 0.0F, longStart}, {0, 0, 1}, {1, 0, 0}, room.maxZ - room.minZ + 2 * T, H, T};
        const WallSpec east{{room.maxX, 0.0F, longStart}, {0, 0, 1}, {-1, 0, 0}, room.maxZ - room.minZ + 2 * T, H, T};
        b.addWallWithNiches(west, longOpenings);
        for (const Opening& o : longOpenings) {
            if (o.through) b.addWindow(west, o);
        }
        b.setPart(ShellPart::RightWall);
        b.addWallWithNiches(east, longOpenings);
        for (const Opening& o : longOpenings) {
            if (o.through) b.addWindow(east, o);
        }

        // North wall: plain stone behind the sling-ring portal.
        b.setPart(ShellPart::Always);
        b.addWallWithNiches({{room.minX, 0.0F, room.minZ}, {1, 0, 0}, {0, 0, 1}, room.maxX - room.minX, H, T}, {});

        // South wall with the entrance recess (2.4 m wide, 3.6 m tall, 1.2 m deep) behind spawn.
        b.setPart(ShellPart::FrontWall);
        b.addWallWithNiches({{room.minX, 0.0F, room.maxZ}, {1, 0, 0}, {0, 0, -1}, room.maxX - room.minX, H, T},
                            {{-room.minX, 2.4F, 0.0F, 3.6F, 1.2F, false}});

        // Closed ceiling.
        b.setPart(ShellPart::Ceiling);
        b.addBox({0.0F, H + 0.15F, 0.0F}, {room.maxX + T, 0.15F, room.maxZ + T});

        b.setPart(ShellPart::Always);
        // Central pedestal (radius-1.0 blocked circle) and the spellbook's lectern-height block.
        b.addBox({0.0F, 0.5F, 0.0F}, {0.72F, 0.5F, 0.72F});
        b.addBox({0.0F, 1.03F, 0.0F}, {0.78F, 0.04F, 0.78F});
        b.addBox({-6.0F, 0.525F, 9.0F}, {0.35F, 0.525F, 0.3F}, glm::radians(-33.7F));
        // Portals 2-4 are framed by stone arches (portal 1 uses the downloaded pillar model).
        for (const sanctum::Portal& portal : sanctum::relicRoomPortals()) {
            if (!portal.frameModel.empty()) continue;
            const sanctum::PortalSurface& s = portal.surface;
            b.addArch({s.center.x, 0.0F, s.center.z}, toGlm(s.normal), s.width + 0.1F,
                      s.center.y + s.height * 0.5F + 0.05F, 0.45F, 0.7F);
        }

        stone = b.upload(sanctum::RoomMaterial::Stone);
        sky = b.upload(sanctum::RoomMaterial::Sky);
        std::printf("Relic Room shell: %zu stone triangles, %zu sky triangles\n",
                    b.triangleCount(sanctum::RoomMaterial::Stone), b.triangleCount(sanctum::RoomMaterial::Sky));
    }
};

RelicRoomShell relicShell;

// Pulsing point lights (the pulse advances with gTime, i.e. by deltaTime). Updated in place
// every frame; FrameData keeps a pointer to this array.
const std::array<PointLight, 8>& relicRoomLights() {
    static std::array<PointLight, 8> lights{};
    lights[0] = {{0.0F, 2.0F, 0.0F}, centralRelicColor * 4.5F};          // relic glow
    lights[1] = {{0.0F, 0.6F, 0.0F}, srgb(90, 255, 120) * 1.6F};         // spell circle
    const auto& portalList = sanctum::relicRoomPortals();
    for (std::size_t i = 0; i < portalList.size() && i < 4; ++i) {
        const sanctum::PortalSurface& s = portalList[i].surface;
        const float pulse = 2.0F + 0.9F * std::sin(gTime * 2.2F + static_cast<float>(i) * 1.3F);
        lights[2 + i] = {toGlm(s.center) + toGlm(s.normal) * 0.8F, toGlm(portalList[i].color) * pulse};
    }
    lights[6] = {{0.0F, 2.4F, -14.0F}, glm::vec3(1.0F, 0.45F, 0.1F) * 2.2F}; // sling-ring portal
    lights[7] = {{-6.0F, 1.8F, 9.0F}, glm::vec3(1.0F, 0.8F, 0.5F) * 1.2F};   // spellbook
    return lights;
}

// Model matrix for a table entry (spinning entries turn with gTime).
glm::mat4 placeSlot(const sanctum::Model& m, const sanctum::ModelSlot& slot) {
    const float yaw = glm::radians(slot.yawDegrees + slot.spinDegreesPerSecond * gTime);
    const glm::vec3 position = toGlm(slot.position);
    return slot.mode == sanctum::SizeMode::Height ? standModel(m, position, slot.size, yaw, slot.stretchZ)
                                                  : centerModel(m, position, slot.size, yaw);
}

// World-space bounding box of a placed model (its local box's 8 corners, transformed).
void placedBounds(const sanctum::Model& m, const glm::mat4& placement, glm::vec3& lo, glm::vec3& hi) {
    lo = glm::vec3(1e30F);
    hi = glm::vec3(-1e30F);
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner{(i & 1) ? m.boundsMax.x : m.boundsMin.x, (i & 2) ? m.boundsMax.y : m.boundsMin.y,
                               (i & 4) ? m.boundsMax.z : m.boundsMin.z};
        const glm::vec3 w = glm::vec3(placement * glm::vec4(corner, 1.0F));
        lo = glm::min(lo, w);
        hi = glm::max(hi, w);
    }
}

// Startup check that the book set rests on the reading table: its lowest point must be the
// tabletop (the table's highest point) within 1 mm. Yaw does not change heights, so the
// transformed boxes give exact y values.
void checkLibraryTablePlacement() {
    const auto& slots = sanctum::libraryModels();
    int table = -1;
    int books = -1;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].path == "models/wooden_table/scene.gltf") table = static_cast<int>(i);
        if (slots[i].path == "models/magic_book_set/scene.gltf") books = static_cast<int>(i);
    }
    if (table < 0 || books < 0 || !models.libraryModels[static_cast<std::size_t>(table)].loaded ||
        !models.libraryModels[static_cast<std::size_t>(books)].loaded) {
        std::printf("Library table check: table or book set not loaded\n");
        return;
    }
    const auto t = static_cast<std::size_t>(table);
    const auto b = static_cast<std::size_t>(books);
    glm::vec3 tLo, tHi, bLo, bHi;
    placedBounds(models.libraryModels[t], placeSlot(models.libraryModels[t], slots[t]), tLo, tHi);
    placedBounds(models.libraryModels[b], placeSlot(models.libraryModels[b], slots[b]), bLo, bHi);
    const float gapMm = (bLo.y - tHi.y) * 1000.0F;
    std::printf("Library table: x [%.3f, %.3f] y [%.3f, %.3f] z [%.3f, %.3f] m\n", tLo.x, tHi.x, tLo.y, tHi.y, tLo.z, tHi.z);
    std::printf("Book set: min y %.4f m, table top %.4f m, gap %.2f mm (%s)\n", bLo.y, tHi.y, gapMm,
                std::fabs(gapMm) <= 1.0F ? "OK, resting on the table" : "WRONG: floating or sinking");
}

// Magenta stand-ins for MISSING models (empty path or failed load), drawn by the box renderer.
void drawRelicRoomStandIns() {
    const auto& slots = sanctum::relicRoomModels();
    const Material missing{missingTint, 0.5F, 0.8F};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const sanctum::ModelSlot& slot = slots[i];
        if (!slot.placed || models.relicModels[i].loaded) continue;
        const glm::vec3 size = toGlm(slot.standInSize);
        glm::vec3 center = toGlm(slot.position);
        if (slot.mode == sanctum::SizeMode::Height) center.y += size.y * 0.5F;
        renderer.box(center, size * 0.5F, missing, glm::radians(slot.yawDegrees));
    }
}

// A room model cannot drop single walls like the code-built shells, so the fixed views cut it
// with a plane instead (a section view): Top removes everything above the aisle ceiling,
// Front the +Z wall and apse, Side the +X wall and its bookcases. Planes sit just inside the
// walk limits so the player and everything walkable stay visible.
glm::vec4 roomCutPlane(const sanctum::SceneLayout& layout, const sanctum::RoomCutaway& cut) {
    if (cut.hideCeiling) return {0.0F, 1.0F, 0.0F, 0.74F * sanctum::libraryHallScale}; // under the aisle ceiling
    if (cut.hideFrontWall) return {0.0F, 0.0F, 1.0F, layout.walkMaxZ + 0.5F};
    if (cut.hideRightWall) return {1.0F, 0.0F, 0.0F, layout.walkMaxX + 0.5F};
    return {0.0F, 0.0F, 0.0F, 1.0F};
}

// Draws the imported models of the active room. Called twice per frame: once for opaque
// parts, then (with blending on and depth writes off) for transparent parts.
void drawRoomModels(bool library, const sanctum::SceneLayout& layout, const sanctum::RoomCutaway& cut,
                    ModelPass pass) {
    if (library) {
        const auto& slots = sanctum::libraryModels();
        for (std::size_t i = 0; i < slots.size(); ++i) {
            const sanctum::Model& model = models.libraryModels[i];
            if (!slots[i].placed || !model.loaded) continue;
            ModelStyle style;
            if (slots[i].roomShell) style.clip = roomCutPlane(layout, cut);
            models.draw(model, placeSlot(model, slots[i]), pass, style);
        }
        return;
    }
    const auto& slots = sanctum::relicRoomModels();
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const sanctum::Model& model = models.relicModels[i];
        if (!slots[i].placed || !model.loaded) continue;
        ModelStyle style;
        if (slots[i].glow > 0.0F) {
            style = {glm::vec3(1.0F), slots[i].glow, true};
        }
        models.draw(model, placeSlot(model, slots[i]), pass, style);
    }
}

// Portal swirls, the window sky and the Library entrance mist.
struct EffectsRenderer {
    GLuint portalProgram{};
    GLuint skyProgram{};
    GLuint mistProgram{};
    Mesh quad; // unit quad in XY, facing +Z
    GLint pModel{-1}, pView{-1}, pProj{-1}, pColor{-1}, pTime{-1}, pIntensity{-1};
    GLint sView{-1}, sProj{-1}, sTime{-1};
    GLint mModel{-1}, mView{-1}, mProj{-1}, mColor{-1}, mAlpha{-1}, mTime{-1}, mExposure{-1};

    void init() {
        mistProgram = linkProgram(mistVertexShader, mistFragmentShader);
        mModel = glGetUniformLocation(mistProgram, "uModel");
        mView = glGetUniformLocation(mistProgram, "uView");
        mProj = glGetUniformLocation(mistProgram, "uProj");
        mColor = glGetUniformLocation(mistProgram, "uColor");
        mAlpha = glGetUniformLocation(mistProgram, "uAlpha");
        mTime = glGetUniformLocation(mistProgram, "uTime");
        mExposure = glGetUniformLocation(mistProgram, "uExposure");
        portalProgram = linkProgram(portalVertexShader, portalFragmentShader);
        pModel = glGetUniformLocation(portalProgram, "uModel");
        pView = glGetUniformLocation(portalProgram, "uView");
        pProj = glGetUniformLocation(portalProgram, "uProj");
        pColor = glGetUniformLocation(portalProgram, "uColor");
        pTime = glGetUniformLocation(portalProgram, "uTime");
        pIntensity = glGetUniformLocation(portalProgram, "uIntensity");
        skyProgram = linkProgram(skyVertexShader, skyFragmentShader);
        sView = glGetUniformLocation(skyProgram, "uView");
        sProj = glGetUniformLocation(skyProgram, "uProj");
        sTime = glGetUniformLocation(skyProgram, "uTime");
        quad = createMesh({-0.5F, -0.5F, 0.0F, 0, 0, 1, 0.5F, -0.5F, 0.0F, 0, 0, 1,
                           0.5F, 0.5F, 0.0F, 0, 0, 1, -0.5F, 0.5F, 0.0F, 0, 0, 1},
                          {0, 1, 2, 0, 2, 3});
    }

    // Opaque, unlit sky quads behind the windows (drawn with the opaque geometry).
    void drawSky(const sanctum::RoomMesh& mesh, const FrameData& frame, const sanctum::RoomCutaway& cut) {
        glUseProgram(skyProgram);
        glUniformMatrix4fv(sView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(sProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform1f(sTime, gTime);
        ModelRenderer::drawParts(mesh, cut);
    }

    // Additive pass: no depth writes, no culling. endPortals() restores the state.
    void beginPortals(const FrameData& frame) {
        glUseProgram(portalProgram);
        glUniformMatrix4fv(pView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(pProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform1f(pTime, gTime);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glBindVertexArray(quad.vao);
    }

    void portal(const sanctum::Portal& p, float phase) {
        const sanctum::PortalSurface& s = p.surface;
        const glm::vec3 n = glm::normalize(toGlm(s.normal));
        const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0.0F, 1.0F, 0.0F), n));
        const glm::mat4 model(glm::vec4(right * s.width, 0.0F), glm::vec4(0.0F, s.height, 0.0F, 0.0F),
                              glm::vec4(n, 0.0F), glm::vec4(toGlm(s.center), 1.0F));
        glUniformMatrix4fv(pModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(pColor, 1, p.color.data());
        glUniform1f(pIntensity, 0.85F + 0.15F * std::sin(gTime * 2.2F + phase));
        glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
    }

    static void endPortals() {
        glDepthMask(GL_TRUE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
    }

    // Additive green mist on the floor of the entrance bay, from the door into the room.
    void entranceMist(const FrameData& frame) {
        namespace props = sanctum::library_props;
        const sanctum::EntranceLight& e = gLibraryLighting.entranceLight;
        if (!e.enabled || e.mistAlpha <= 0.0F) return;
        const float x0 = props::doorX();           // UV x = 0 at the door
        const float x1 = props::eastWallX() - 3.5F; // UV x = 1 well into the hall, so it reads from afar
        const float halfW = props::doorHalfWidth() + 0.6F;
        // Unit quad (XY) -> floor: local X along -X (door to room), local Y along Z.
        const glm::mat4 model(glm::vec4(x1 - x0, 0.0F, 0.0F, 0.0F), glm::vec4(0.0F, 0.0F, 2.0F * halfW, 0.0F),
                              glm::vec4(0.0F, 1.0F, 0.0F, 0.0F),
                              glm::vec4((x0 + x1) * 0.5F, props::bayFloor() + 0.04F, props::doorCenterZ(), 1.0F));
        glUseProgram(mistProgram);
        glUniformMatrix4fv(mModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix4fv(mView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(mProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform3fv(mColor, 1, glm::value_ptr(sanctum::displayToLinear(e.color) * (0.6F + 0.4F * entrancePulse())));
        glUniform1f(mAlpha, e.mistAlpha);
        glUniform1f(mTime, gTime);
        glUniform1f(mExposure, gExposure);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glBindVertexArray(quad.vao);
        glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        endPortals();
    }
};

EffectsRenderer effects;

// ---------------------------------------------------------------------------
// Portals, portal worlds and E interaction
// ---------------------------------------------------------------------------

struct PortalRuntime {
    std::vector<sanctum::PortalWorld> worlds;               // same order as relicRoomPortals()
    sanctum::InteractableRegistry relicTargets;             // four portals + the spellbook
    sanctum::InteractableRegistry libraryTargets;           // the magic book set on the reading table
    std::vector<sanctum::InteractableRegistry> worldTargets; // each world's return portal
    sanctum::PortalTransition transition;
    int activeWorld{-1};  // world the player is in, or -1
    int pendingWorld{-1}; // world being entered when the transition finishes
    bool pendingReturn{};
    int usedPortal{-1};   // relic portal the player came through

    void init();
    void begin(const sanctum::PortalSurface& surface);
    void update(float deltaSeconds);
    [[nodiscard]] const sanctum::InteractableRegistry* targets() const {
        if (activeWorld >= 0) return &worldTargets[static_cast<std::size_t>(activeWorld)];
        return navigation.scene() == SceneId::RelicRoom ? &relicTargets : &libraryTargets;
    }
};

PortalRuntime portals;

void PortalRuntime::init() {
    const auto& relicPortals = sanctum::relicRoomPortals();
    const sanctum::DestinationRegistry destinations = sanctum::defaultDestinations();
    for (std::size_t i = 0; i < relicPortals.size(); ++i) {
        const sanctum::SceneFactory* factory = destinations.find(relicPortals[i].name);
        worlds.push_back(factory ? (*factory)() : sanctum::PortalWorld{});
        if (!factory) {
            std::printf("No destination registered for %s\n", relicPortals[i].name.c_str());
            continue;
        }
        relicTargets.add(sanctum::makeInteractable(relicPortals[i], [this, i] {
            pendingWorld = static_cast<int>(i);
            pendingReturn = false;
            begin(sanctum::relicRoomPortals()[i].surface);
        }));
    }
    libraryTargets.add(sanctum::makeMagicBookSetInteractable([] {
        // Placeholder: the book animation is owned by another teammate.
        std::printf("[Interact] magic_book_set\n");
        std::fflush(stdout);
    }));
    relicTargets.add(sanctum::makeSpellbookInteractable([] {
        // Placeholder: the page-turn animation is owned by another teammate.
        std::printf("[Interact] Spellbook: onInteract\n");
        std::fflush(stdout);
    }));
    for (const sanctum::PortalWorld& world : worlds) {
        sanctum::InteractableRegistry registry;
        registry.add(sanctum::makeInteractable(world.returnPortal, [this, &world] {
            pendingReturn = true;
            begin(world.returnPortal.surface);
        }));
        worldTargets.push_back(std::move(registry));
    }
}

// Starts the 0.8 s camera move from the current view to the portal surface.
void PortalRuntime::begin(const sanctum::PortalSurface& surface) {
    CameraFrame from = navigation.camera(gAspect);
    if (from.orthographic) {
        // Fixed views fly in from the player's eyes instead of from the far-away ortho camera.
        const Vec3 p = navigation.playerPosition();
        from.eye = {p.x, p.y + 1.65F, p.z};
        from.target = surface.center;
        from.orthographic = false;
        from.verticalFieldOfViewDegrees = 60.0F;
    }
    transition.start(from, surface, 0.8F);
    navigation.setCameraOverride(transition.frame());
}

void PortalRuntime::update(float deltaSeconds) {
    if (!transition.active()) return;
    if (!transition.update(deltaSeconds)) {
        navigation.setCameraOverride(transition.frame());
        return;
    }
    if (pendingReturn && usedPortal >= 0) {
        // Back to the Relic Room, in front of the portal the player used, facing the room.
        const sanctum::Portal& used = sanctum::relicRoomPortals()[static_cast<std::size_t>(usedPortal)];
        navigation.leavePortalWorld(sanctum::returnPosition(used), sanctum::yawFacing(used.surface.normal));
        activeWorld = -1;
    } else if (!pendingReturn && pendingWorld >= 0) {
        navigation.enterPortalWorld(worlds[static_cast<std::size_t>(pendingWorld)].layout);
        activeWorld = pendingWorld;
        usedPortal = pendingWorld;
    }
    pendingWorld = -1;
    pendingReturn = false;
}

void onInteractKey() {
    if (portals.transition.active() || navigation.hasCameraOverride()) return;
    if (const sanctum::InteractableRegistry* targets = portals.targets()) {
        targets->interact(navigation.playerPosition(), navigation.playerYawRadians());
    }
}

// Placeholder world: tinted box room, a simple stone frame around the return portal.
void drawPortalWorld(const sanctum::PortalWorld& world, const sanctum::RoomCutaway& cut) {
    const glm::vec3 tint = toGlm(world.tint);
    drawRoomShell(world.layout, cut, glm::mix(glm::vec3(1.0F), tint, 0.6F));
    const sanctum::PortalSurface& s = world.returnPortal.surface;
    const Material frame{srgb(120, 112, 128), 0.85F};
    const float halfW = s.width * 0.5F + 0.2F;
    const float top = s.center.y + s.height * 0.5F;
    for (float side : {-1.0F, 1.0F}) {
        renderer.box({s.center.x + side * halfW, top * 0.5F, s.center.z}, {0.2F, top * 0.5F, 0.25F}, frame);
    }
    renderer.box({s.center.x, top + 0.2F, s.center.z}, {halfW + 0.2F, 0.2F, 0.25F}, frame);
}

// The player's walk/idle drive, updated once per frame from the player's actual movement.
struct PlayerMotion {
    glm::vec3 lastPosition{};
    bool hasLast{false};
    float walk{0.0F};  // 0 standing .. 1 full walking speed (3 m/s), eased
    float phase{0.0F}; // walk cycle angle, radians

    void update(float deltaSeconds) {
        const glm::vec3 p = toGlm(navigation.playerPosition());
        float speed = 0.0F;
        if (hasLast && deltaSeconds > 0.0F) {
            speed = glm::length(glm::vec2(p.x - lastPosition.x, p.z - lastPosition.z)) / deltaSeconds;
            // Scene switches and portal trips teleport the player: not walking.
            if (speed > 20.0F) speed = 0.0F;
        }
        lastPosition = p;
        hasLast = true;
        const float target = std::min(speed / sanctum::NavigationConfig{}.moveSpeed, 1.0F);
        walk += (target - walk) * (1.0F - std::exp(-8.0F * deltaSeconds));
        // About 1.6 steps per second at full speed.
        phase = std::fmod(phase + deltaSeconds * glm::two_pi<float>() * 1.6F * walk, glm::two_pi<float>());
    }
};

PlayerMotion playerMotion;
sanctum::PlayerRig playerRig;

void drawPlayer(const FrameData& frame) {
    const Vec3 p = navigation.playerPosition();
    const float yaw = navigation.playerYawRadians();
    const sanctum::Model& character = models.player;
    if (character.loaded) {
        // Doctor Strange, 1.85 m tall, feet on the floor, turned to face the player's forward.
        // The walk, its bounce and the idle breathing are in the skeleton (playerRig).
        const glm::mat4 placement =
            standModel(character, toGlm(p), sanctum::playerModelHeight,
                       yaw + glm::radians(sanctum::playerModelYawOffsetDegrees));
        if (character.skinned) {
            const sanctum::Animator& rig = playerRig.animator();
            models.beginSkinned(frame, rig.boneMatrices(), rig.boneCount());
            models.draw(character, placement, ModelPass::Opaque);
            models.endSkinned();
        } else {
            models.begin(frame);
            models.draw(character, placement, ModelPass::Opaque);
        }
        return;
    }

    // Fallback if the model is missing: the old box figure (needs renderer.begin()).
    const glm::mat4 base = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0F), toGlm(p)),
                                                  yaw, glm::vec3(0.0F, 1.0F, 0.0F)),
                                      glm::vec3(0.8F));
    auto part = [&](const Mesh& mesh, glm::vec3 offset, glm::vec3 size, const Material& m) {
        renderer.draw(mesh, glm::scale(glm::translate(base, offset), size), m);
    };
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
        const bool selected = navigation.scene() == button.scene && !navigation.inPortalWorld();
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

    const char* sceneText =
        portals.activeWorld >= 0 ? portals.worlds[static_cast<std::size_t>(portals.activeWorld)].label.c_str()
        : navigation.scene() == SceneId::Library
            ? "LIBRARY  |  gothic hall, galleries, bookcases, reading table, magic books"
            : "RELIC ROOM  |  gothic rotunda, four portals, clerestory windows, spellbook";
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

    // Interaction prompt for the closest valid target (portal or object).
    if (const sanctum::InteractableRegistry* targets = portals.targets();
        targets && !portals.transition.active()) {
        const int target = targets->findTarget(navigation.playerPosition(), navigation.playerYawRadians());
        if (target >= 0) {
            char prompt[96]{};
            std::snprintf(prompt, sizeof(prompt), "[E]  %s",
                          targets->items()[static_cast<std::size_t>(target)].name.c_str());
            const float promptX = frame.x + (frame.width - HudRenderer::textWidth(prompt, 2.4F)) * 0.5F;
            hud.text(prompt, promptX, frame.y + frame.height - 48.0F, hudColor(255, 236, 170), 2.4F);
        }
    }

    // Status lines.
    std::string mode = std::string("CAMERA: ") + viewName(navigation.view());
    if (navigation.view() == ViewMode::Perspective) {
        mode += navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson
                    ? "  /  FIRST PERSON" : "  /  THIRD PERSON";
    }
    char exposure[48]{};
    std::snprintf(exposure, sizeof(exposure), "      EXPOSURE %.2f  ( [ / ] )", gExposure);
    mode += exposure;
    const float h = static_cast<float>(height);
    hud.text(mode, 46.0F, h - 96.0F, hudColor(221, 193, 255), 2.0F);

    const Vec3 player = navigation.playerPosition();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    char position[160]{};
    std::snprintf(position, sizeof(position),
                  "PLAYER X: %5.1f    Z: %5.1f    WALK BOUNDS: X [%.1f, %.1f]  Z [%.1f, %.1f]",
                  player.x, player.z, layout.walkMinX, layout.walkMaxX, layout.walkMinZ, layout.walkMaxZ);
    hud.text(position, 46.0F, h - 70.0F, hudColor(174, 160, 191), 1.5F);
    hud.text("WASD move   |   Arrows or Right-drag look   |   Scroll zoom   |   1-4 / F1-F4 views   |   Tab rooms   |   E interact   |   N reset   |   Esc quit",
             46.0F, h - 48.0F, hudColor(174, 160, 191), 1.5F);
    hud.text("Click the view or room buttons. OpenGL 3.3 renderer with Assimp models (assets/models) and textured stone.",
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
    gAspect = aspect;
    const CameraFrame camera = navigation.camera(aspect);
    const sanctum::RoomCutaway cut = navigation.cutaway();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    const bool inWorld = portals.activeWorld >= 0;
    const bool library = !inWorld && navigation.scene() == SceneId::Library;
    const bool showPlayer = !(navigation.view() == ViewMode::Perspective &&
                              navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson);

    if (inWorld) {
        // Placeholder portal world: floor, tinted walls, one light, the return portal.
        const sanctum::PortalWorld& world = portals.worlds[static_cast<std::size_t>(portals.activeWorld)];
        static std::array<PointLight, 2> worldLights{};
        worldLights[0] = {toGlm(world.lightPosition), toGlm(world.lightColor)};
        const sanctum::PortalSurface& s = world.returnPortal.surface;
        worldLights[1] = {toGlm(s.center) + toGlm(s.normal) * 0.8F,
                          toGlm(world.returnPortal.color) * (2.0F + 0.9F * std::sin(gTime * 2.2F))};
        const FrameData frame = makeFrame(camera, aspect, worldLights, toGlm(world.tint) * 0.15F,
                                          glm::vec3(0.07F, 0.06F, 0.09F));
        floorRenderer.draw(2 + static_cast<std::size_t>(portals.activeWorld), frame);
        renderer.begin(frame);
        drawPortalWorld(world, cut);
        if (showPlayer) drawPlayer(frame);
        effects.beginPortals(frame);
        effects.portal(world.returnPortal, 0.0F);
        EffectsRenderer::endPortals();
    } else if (library) {
        // Horror lighting (LibraryLighting.hpp): near-black ambient and fog, four flickering
        // candles, one moon beam, a spotlight on the reading desk, the green entrance light.
        FrameData frame = makeFrame(camera, aspect, libraryLights(), glm::vec3(0.0F), glm::vec3(0.0F));
        applyLibraryLighting(frame, camera.orthographic);
        // The hall model brings its own floor, walls and vaults: no code-built shell here.
        renderer.begin(frame);
        drawLibrary(cut);
        if (showPlayer) drawPlayer(frame);

        // Models: opaque parts first, then see-through parts (window glass) blended on top
        // without writing depth, so they never hide each other.
        models.begin(frame);
        drawRoomModels(true, layout, cut, ModelPass::Opaque);
        glEnable(GL_BLEND);
        glDepthMask(GL_FALSE);
        drawRoomModels(true, layout, cut, ModelPass::Blend);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        // The mist lies in the door bay, which the Side view cuts away.
        if (!cut.hideRightWall) effects.entranceMist(frame);
    } else {
        // Relic Room: moonlight falls in through the clerestory windows, direction (0.35, -1, -0.15).
        FrameData frame = makeFrame(camera, aspect, relicRoomLights(),
                                    glm::vec3(0.20F, 0.22F, 0.36F), glm::vec3(0.07F, 0.065F, 0.095F));
        frame.sunDir = glm::normalize(-glm::vec3(0.35F, -1.0F, -0.15F));
        floorRenderer.draw(1, frame);

        renderer.begin(frame);
        // Floor slab under the textured floor, for thickness in the edge-on views.
        renderer.box({0.0F, -0.06F, 0.0F}, {layout.maxX, 0.05F, layout.maxZ}, {srgb(53, 43, 61), 0.9F});
        drawRelicRoomStandIns();
        if (showPlayer) drawPlayer(frame);

        models.begin(frame);
        models.drawRoomMesh(relicShell.stone, cut);
        drawRoomModels(false, layout, cut, ModelPass::Opaque);
        effects.drawSky(relicShell.sky, frame, cut);

        glEnable(GL_BLEND);
        glDepthMask(GL_FALSE);
        models.begin(frame);
        drawRoomModels(false, layout, cut, ModelPass::Blend);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);

        effects.beginPortals(frame);
        const auto& relicPortals = sanctum::relicRoomPortals();
        for (std::size_t i = 0; i < relicPortals.size(); ++i) {
            effects.portal(relicPortals[i], static_cast<float>(i) * 1.3F);
        }
        EffectsRenderer::endPortals();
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
    case GLFW_KEY_E: onInteractKey(); break;
    case GLFW_KEY_LEFT_BRACKET:
    case GLFW_KEY_RIGHT_BRACKET:
        gExposure = std::clamp(gExposure * (key == GLFW_KEY_RIGHT_BRACKET ? 1.15F : 1.0F / 1.15F), 0.1F, 10.0F);
        std::printf("Exposure %.2f\n", gExposure);
        std::fflush(stdout);
        break;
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
    portals.init();                     // portal worlds + interactables (no GL)
    renderer.init();
    floorRenderer.init(portals.worlds); // loads the floor textures once, builds one quad per room
    models.init();                      // loads the models in assets/models with Assimp
    playerRig.bind(models.player);      // procedural walk/idle on the player's Bip001 skeleton
    checkLibraryTablePlacement();       // the book set must rest on the reading table
    relicShell.build();                 // Relic Room walls, niches, windows, arches
    effects.init();                     // portal swirl and night-sky shaders
    hud.init();
    std::fflush(stdout);
    gRendererReady = true;

    double previous = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double now = glfwGetTime();
        const auto deltaSeconds = static_cast<float>(now - previous);
        previous = now;
        // Movement, camera smoothing, portal moves and animation all use elapsed time.
        navigation.update(deltaSeconds);
        portals.update(std::min(deltaSeconds, 0.1F));
        gTime += std::min(deltaSeconds, 0.1F);
        playerMotion.update(std::min(deltaSeconds, 0.1F));
        playerRig.pose(playerMotion.walk, playerMotion.phase, gTime);
        renderFrame(window);
        glfwSwapBuffers(window);
    }

    glfwTerminate();
    return 0;
}
