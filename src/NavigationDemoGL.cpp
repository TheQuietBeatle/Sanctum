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
#include "sanctum/CaveCeiling.hpp"
#include "sanctum/DoomStalker.hpp"
#include "sanctum/Interactable.hpp"
#include "sanctum/SceneModels.hpp"
#include "sanctum/StormSystem.hpp"
#include "sanctum/ViewOverlay.hpp"
#include "AudioSystem.hpp"
#include "Animator.hpp"
#include "LibraryLighting.hpp"
#include "InteractionConfig.hpp"
#include "HorrorConfig.hpp"
#include "Model.hpp"
#include "RelicRoomLighting.hpp"
#include "RoomBuilder.hpp"
#include "StormAudio.hpp"
#include "Texture.hpp"

#include "stb_easy_font.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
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
sanctum::InteractionConfig gInteractionConfig;
sanctum::HorrorConfig gHorrorConfig;
bool gHorrorEnabled = false;
int gLightPalette = 0;
float gInteractionElapsed = 0.0F;
int gActiveInteraction = -1;
glm::vec3 gInteractionPlayerPosition{};
ViewMode gInteractionSavedView{ViewMode::Perspective};
sanctum::PerspectiveStyle gInteractionSavedPerspective{sanctum::PerspectiveStyle::ThirdPerson};
CameraFrame gInteractionStartCamera{};
CameraFrame gInteractionPresetCamera{};
CameraFrame gInteractionReturnCamera{};
float gHorrorTime = 0.0F;
sanctum::LibraryLighting gOriginalLibraryLighting;
sanctum::RelicRoomLighting gOriginalRelicRoomLighting;
sanctum::DoomStalkerConfig gOriginalDoomConfig;
sanctum::StormConfig gOriginalStormConfig;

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

// Lighting shared by the scene, floor, model and picture fragment shaders: ambient + one
// directional "moonlight" (optionally masked to window openings) + up to eight point lights
// with their own attenuation + one optional spotlight, Blinn-Phong with roughness-controlled
// highlights, exponential distance fog and an exposure control. The defaults (no mask, no
// spot, no fog, exposure 1) light everything evenly.
constexpr const char* lightingGlsl = R"(
uniform vec3 uCamPos;
uniform vec3 uSunDir;        // direction pointing towards the light
uniform vec3 uSunColor;
uniform vec3 uAmbient;
// Moonlight mask: a point is lit by the sun only if, followed towards the light up to the
// window plane, it passes through one of the window rectangles (given in the plane's u/v axes).
// uSunWindowCount 0 = not masked.
const int MAX_SUN_WINDOWS = 4;
uniform int uSunWindowCount;
uniform vec4 uSunWindowPlane;   // xyz = plane normal, w = offset (points p with dot(xyz, p) = w)
uniform vec3 uSunWindowU;
uniform vec3 uSunWindowV;
uniform vec4 uSunWindows[MAX_SUN_WINDOWS]; // xy = centre (u, v), zw = half size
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
    if (uSunWindowCount <= 0) return 1.0;
    vec3 L = normalize(uSunDir);
    float towardsPlane = dot(uSunWindowPlane.xyz, L);
    if (abs(towardsPlane) < 1e-4) return 0.0;
    float t = (uSunWindowPlane.w - dot(uSunWindowPlane.xyz, P)) / towardsPlane;
    if (t < 0.0) return 0.0; // the window plane is behind the point, seen from the moon
    vec3 Q = P + L * t;
    vec2 q = vec2(dot(Q, uSunWindowU), dot(Q, uSunWindowV));
    float lit = 0.0;
    for (int i = 0; i < MAX_SUN_WINDOWS; ++i) {
        if (i >= uSunWindowCount) break;
        vec2 outside = abs(q - uSunWindows[i].xy) - uSunWindows[i].zw;
        lit = max(lit, 1.0 - smoothstep(-uSunWindowSoft, uSunWindowSoft, max(outside.x, outside.y)));
    }
    return lit;
}

// Lightning: a second directional light, in through the glazed openings of one wall (the same
// kind of mask as the moon's). uFlashColor is black between strikes.
uniform vec3 uFlashDir;
uniform vec3 uFlashColor;
uniform int uFlashWindowCount;
uniform vec4 uFlashPlane;
uniform vec3 uFlashU;
uniform vec4 uFlashWindows[MAX_SUN_WINDOWS];

float flashMask(vec3 P) {
    vec3 L = normalize(uFlashDir);
    float towardsPlane = dot(uFlashPlane.xyz, L);
    if (abs(towardsPlane) < 1e-4) return 0.0;
    float t = (uFlashPlane.w - dot(uFlashPlane.xyz, P)) / towardsPlane;
    if (t < 0.0) return 0.0;
    vec3 Q = P + L * t;
    vec2 q = vec2(dot(Q, uFlashU), Q.y);
    float lit = 0.0;
    for (int i = 0; i < MAX_SUN_WINDOWS; ++i) {
        if (i >= uFlashWindowCount) break;
        vec2 outside = abs(q - uFlashWindows[i].xy) - uFlashWindows[i].zw;
        lit = max(lit, 1.0 - smoothstep(-0.25, 0.25, max(outside.x, outside.y)));
    }
    return lit;
}

vec3 lightSurface(vec3 N, vec3 P, vec3 albedo, float rough) {
    vec3 V = normalize(uCamPos - P);
    vec3 color = uAmbient * albedo;
    color += shade(N, V, normalize(uSunDir), uSunColor * sunMask(P), albedo, rough);
    if (dot(uFlashColor, uFlashColor) > 0.0) {
        color += shade(N, V, normalize(uFlashDir), uFlashColor * flashMask(P), albedo, rough);
    }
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

// Lit objects (code-built props: textured via uTex when uHasTex is true).
constexpr const char* sceneVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMatrix;
out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vWorldPos = world.xyz;
    vNormal = normalize(uNormalMatrix * aNormal);
    vUV = aUV;
    gl_Position = uProj * uView * world;
}
)";

constexpr const char* sceneFragmentMain = R"(
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
out vec4 fragColor;
uniform vec3 uTint;       // linear colour
uniform float uRoughness;
uniform float uEmissive;  // self-illumination for relics, candle flames, runes
uniform sampler2D uTex;
uniform bool uHasTex;
void main() {
    vec3 albedo = uTint;
    if (uHasTex) albedo *= texture(uTex, vUV).rgb;
    vec3 color = applyFog(lightSurface(normalize(vNormal), vWorldPos, albedo, uRoughness), vWorldPos);
    fragColor = toDisplay(color + albedo * uEmissive);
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
uniform int uWindowKind;            // 0 no glass, 1 the hall's outside windows, 2 the medieval window
uniform vec4 uWindowRect;           // kind 2: centre (z, y) and half size of its glazed opening
uniform vec3 uWindowFlash;          // lightning behind the glass (linear colour * strength)
uniform float uFlashAlpha;          // kind 1: see-through glass turns this opaque in a flash
uniform float uFlashLevel;          // 0 .. 1
uniform bool uFramesOnly;           // draw only the solid texels of a blended material
uniform vec4 uKeepBox;              // xy = centre (world x, z), zw = half size; z <= 0: keep all
void main() {
    if (dot(uClipPlane.xyz, vPos) > uClipPlane.w) discard;
    if (uKeepBox.z > 0.0 && any(greaterThan(abs(vPos.xz - uKeepBox.xy), uKeepBox.zw))) discard;
    vec4 base = uBaseColorFactor;
    if (uHasBaseColorMap) base *= texture(uBaseColorMap, vUV);
    base.rgb *= uTint;
    if (uAlphaMode == 1 && base.a < uAlphaCutoff) discard;
    if (uAlphaMode == 2 && base.a < 0.01) discard;
    if (uFramesOnly && base.a < 0.9) discard;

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
    float alpha = uAlphaMode == 2 ? base.a : 1.0;
    // The hall's one blended material also glazes bookcases: only the openings that look
    // outside flash (gallery windows, apse, north lunettes), and only their see-through texels.
    if (uWindowKind == 1 && base.a < 0.9 &&
        ((abs(vPos.x) > 9.1 && vPos.y > 4.5) || vPos.z > 21.0 || (vPos.z < -24.0 && vPos.y > 7.9))) {
        color += uWindowFlash;
        alpha = mix(alpha, max(alpha, uFlashAlpha), uFlashLevel);
    }
    // The medieval window is one opaque picture of a window: its glazed opening lights up,
    // keeping the leading readable.
    if (uWindowKind == 2) {
        vec2 outside = abs(vPos.zy - uWindowRect.xy) - uWindowRect.zw;
        float inside = 1.0 - smoothstep(-0.12, 0.02, max(outside.x, outside.y));
        color += uWindowFlash * inside * (0.35 + 6.0 * dot(base.rgb, vec3(0.333)));
    }
    fragColor = vec4(toDisplay(color).rgb, alpha);
}
)";

// Fragment shaders are "#version" + shared lighting + their own main().
std::string withLighting(const char* fragmentMain) {
    return std::string("#version 330 core\n") + lightingGlsl + fragmentMain;
}

// Location picture: a flat quad filling a frame's opening (unit quad in XY, -0.5..0.5).
constexpr const char* pictureVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec3 vPos;
out vec2 vUV;   // 0..1 across the opening, v = 0 at the bottom
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vPos = world.xyz;
    vUV = aPos.xy + 0.5;
    gl_Position = uProj * uView * world;
}
)";

// The photo covers the whole panel without stretching (uCrop = the centred part of the
// image shown; the overflow is cropped), shifted by a tiny slow shimmer, lit like any surface
// plus a glow of its own, and then fogged. Round-topped openings are cut to the arch: the
// panel is the opening's bounding box and fragments outside the half-disc are discarded.
constexpr const char* pictureFragmentMain = R"(
in vec3 vPos;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uImage;   // sRGB
uniform vec2 uCrop;
uniform vec2 uPanelSize;    // drawn panel width, height (m)
uniform vec3 uArch;         // x: spring height above the panel's bottom, y: radius, z: 1 = round top
uniform vec3 uNormal;
uniform float uEmissive;
uniform float uShimmer;     // UV offset = uShimmer * sin(uTime)
uniform float uTime;
void main() {
    if (uArch.z > 0.5) {
        vec2 p = vec2((vUV.x - 0.5) * uPanelSize.x, vUV.y * uPanelSize.y - uArch.x);
        if (p.y > 0.0 && dot(p, p) > uArch.y * uArch.y) discard;
    }
    vec2 uv = (vUV - 0.5) * uCrop + 0.5 + vec2(uShimmer * sin(uTime));
    vec3 albedo = texture(uImage, clamp(uv, 0.0, 1.0)).rgb;
    vec3 color = lightSurface(normalize(uNormal), vPos, albedo, 0.7) + albedo * uEmissive;
    fragColor = toDisplay(applyFog(color, vPos));
}
)";

// Doom's halo glow: a camera-facing quad (uRight / uUp span it, already scaled and turned)
// drawn additively, a soft radial falloff with six faint rays that turn with the quad.
constexpr const char* glowVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;   // unit quad in XY, -0.5..0.5
uniform vec3 uCenter;
uniform vec3 uRight;
uniform vec3 uUp;
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vUV;                        // -1..1
void main() {
    vUV = aPos.xy * 2.0;
    gl_Position = uProj * uView * vec4(uCenter + uRight * aPos.x + uUp * aPos.y, 1.0);
}
)";

constexpr const char* glowFragmentShader = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform vec3 uColor;     // linear
uniform float uIntensity;
uniform float uExposure;
void main() {
    float r = length(vUV);
    if (r >= 1.0) discard;
    float core = exp(-r * r * 9.0);
    float halo = pow(1.0 - r, 2.0) * (0.75 + 0.25 * cos(6.0 * atan(vUV.y, vUV.x)));
    vec3 c = uColor * uIntensity * (core * 1.6 + halo * 0.6);
    c = vec3(1.0) - exp(-c * 1.4 * uExposure);
    fragColor = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);
}
)";

// Screen vignette over the 3D viewport: a full-viewport quad, alpha-blended black towards the
// edges, plus (while a Doom scare pulse runs) green added at the edges.
constexpr const char* vignetteVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;   // unit quad in XY, -0.5..0.5
out vec2 vUV;
void main() {
    vUV = aPos.xy * 2.0;             // -1..1 across the viewport
    gl_Position = vec4(aPos.xy * 2.0, 0.0, 1.0);
}
)";

constexpr const char* vignetteFragmentShader = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform float uStrength;   // darkening at the corners (0..1)
uniform float uInner;      // radius where it starts (1 = corner)
uniform vec3 uPulseColor;  // display colour, already scaled by the pulse (0 = no pulse)
void main() {
    float r = length(vUV) / 1.41421356;
    float edge = smoothstep(uInner, 1.0, r);
    // Premultiplied: darken by edge * strength, then add the green pulse at the edges.
    fragColor = vec4(uPulseColor * edge, edge * uStrength);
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

// Rain behind a Library window: thin slanted streaks falling past, over the sky's own flash.
constexpr const char* rainVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;   // unit quad in XY, -0.5..0.5
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform vec2 uSize;                  // metres
out vec2 vPos;                       // metres across and up the opening
void main() {
    vPos = (aPos.xy + 0.5) * uSize;
    gl_Position = uProj * uView * uModel * vec4(aPos, 1.0);
}
)";

constexpr const char* rainFragmentShader = R"(#version 330 core
in vec2 vPos;
out vec4 fragColor;
uniform vec3 uColor;     // display
uniform float uAlpha;
uniform float uSky;      // lightning flash 0..1: the sky behind lights up
uniform float uFall;     // metres fallen
uniform float uExposure;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
    float x = (vPos.x + vPos.y * 0.12) / 0.07;          // 7 cm columns, slightly slanted
    float column = floor(x);
    float y = (vPos.y + uFall * (0.8 + 0.4 * hash(vec2(column, 1.0)))) / 0.9 + hash(vec2(column, 2.0)) * 7.0;
    float drop = step(0.55, hash(vec2(column, floor(y))));
    float tail = smoothstep(0.0, 0.2, fract(y)) * (1.0 - smoothstep(0.2, 0.65, fract(y)));
    float thin = 1.0 - smoothstep(0.05, 0.22, abs(fract(x) - 0.5));
    vec3 c = uColor * (drop * tail * thin * uAlpha + uSky * 0.14);
    fragColor = vec4(c * uExposure, 1.0);
}
)";

// The lightning bolt: a white core inside a soft green glow across each segment's quad.
constexpr const char* boltVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aData;  // across (-1..1), brightness
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vData;
void main() {
    vData = aData;
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
)";

constexpr const char* boltFragmentShader = R"(#version 330 core
in vec2 vData;
out vec4 fragColor;
uniform vec3 uColor;     // display
uniform vec3 uCore;
uniform float uFlash;
void main() {
    float r = abs(vData.x);
    float core = 1.0 - smoothstep(0.14, 0.3, r);
    float glow = pow(max(1.0 - r, 0.0), 2.0);
    fragColor = vec4((uColor * glow + uCore * core) * vData.y * uFlash, 1.0);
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

Mesh createTexturedMesh(const std::vector<float>& vertices, const std::vector<unsigned>& indices) {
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
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    mesh.indexCount = static_cast<GLsizei>(indices.size());
    return mesh;
}

Mesh createCube() {
    // Unit cube centred on the origin; each face has its own four vertices, normal, and UVs.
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
        const auto base = static_cast<unsigned>(vertices.size() / 8);
        for (const glm::vec2 corner : {glm::vec2{-1, -1}, glm::vec2{1, -1},
                                       glm::vec2{1, 1}, glm::vec2{-1, 1}}) {
            const glm::vec3 p = 0.5F * (n + corner.x * u + corner.y * v);
            const glm::vec2 uv = corner * 0.5F + 0.5F;
            vertices.insert(vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y});
        }
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    return createTexturedMesh(vertices, indices);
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
            const float u = static_cast<float>(j) / static_cast<float>(slices);
            const float v = static_cast<float>(i) / static_cast<float>(stacks);
            vertices.insert(vertices.end(), {n.x, n.y, n.z, n.x, n.y, n.z, u, v});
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
    return createTexturedMesh(vertices, indices);
}

// ---------------------------------------------------------------------------
// Scene renderer
// ---------------------------------------------------------------------------

struct Material {
    glm::vec3 tint{1.0F};
    float roughness{0.75F};
    float emissive{0.0F};
    GLuint texture{0};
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
    GLint uSunWindowCount{-1}, uSunWindowPlane{-1}, uSunWindowU{-1}, uSunWindowV{-1}, uSunWindows{-1},
        uSunWindowSoft{-1};
    GLint uLightCount{-1};
    GLint uLightPos{-1};
    GLint uLightColor{-1};
    GLint uLightAtten{-1};
    GLint uSpotOn{-1}, uSpotPos{-1}, uSpotDir{-1}, uSpotColor{-1}, uSpotCos{-1}, uSpotAtten{-1};
    GLint uFogColor{-1}, uFogDensity{-1}, uExposure{-1};
    GLint uFlashDir{-1}, uFlashColor{-1}, uFlashWindowCount{-1}, uFlashPlane{-1}, uFlashU{-1}, uFlashWindows{-1};

    void cache(GLuint program) {
        auto loc = [program](const char* name) { return glGetUniformLocation(program, name); };
        uView = loc("uView");
        uProj = loc("uProj");
        uCamPos = loc("uCamPos");
        uSunDir = loc("uSunDir");
        uSunColor = loc("uSunColor");
        uAmbient = loc("uAmbient");
        uSunWindowCount = loc("uSunWindowCount");
        uSunWindowPlane = loc("uSunWindowPlane");
        uSunWindowU = loc("uSunWindowU");
        uSunWindowV = loc("uSunWindowV");
        uSunWindows = loc("uSunWindows[0]");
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
        uFlashDir = loc("uFlashDir");
        uFlashColor = loc("uFlashColor");
        uFlashWindowCount = loc("uFlashWindowCount");
        uFlashPlane = loc("uFlashPlane");
        uFlashU = loc("uFlashU");
        uFlashWindows = loc("uFlashWindows[0]");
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
    // Optional: moonlight window mask, spotlight, fog (all off by default). The mask's windows
    // are rectangles (centre u/v, half size u/v) in the plane dot(n, p) = w, axes u and v.
    int sunWindowCount{0};
    glm::vec4 sunWindowPlane{0.0F, 1.0F, 0.0F, 0.0F};
    glm::vec3 sunWindowU{1.0F, 0.0F, 0.0F};
    glm::vec3 sunWindowV{0.0F, 0.0F, 1.0F};
    std::array<glm::vec4, 4> sunWindows{}; // MAX_SUN_WINDOWS in lightingGlsl
    float sunWindowSoft{0.25F};
    bool spotOn{false};
    glm::vec3 spotPos{};
    glm::vec3 spotDir{0.0F, -1.0F, 0.0F};
    glm::vec3 spotColor{};
    glm::vec2 spotCos{1.0F, 1.0F};
    glm::vec3 spotAtten{1.0F, 0.0F, 0.0F};
    glm::vec3 fogColor{};
    float fogDensity{0.0F};
    // Lightning (off by default): see uFlashDir and friends in lightingGlsl.
    glm::vec3 flashDir{0.0F, 1.0F, 0.0F};
    glm::vec3 flashColor{};
    int flashWindowCount{0};
    glm::vec4 flashPlane{1.0F, 0.0F, 0.0F, 0.0F};
    glm::vec3 flashU{0.0F, 0.0F, 1.0F};
    std::array<glm::vec4, 4> flashWindows{};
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

    glUniform1i(uniforms.uSunWindowCount, std::clamp(frame.sunWindowCount, 0, static_cast<int>(frame.sunWindows.size())));
    glUniform4fv(uniforms.uSunWindowPlane, 1, glm::value_ptr(frame.sunWindowPlane));
    glUniform3fv(uniforms.uSunWindowU, 1, glm::value_ptr(frame.sunWindowU));
    glUniform3fv(uniforms.uSunWindowV, 1, glm::value_ptr(frame.sunWindowV));
    glUniform4fv(uniforms.uSunWindows, static_cast<GLsizei>(frame.sunWindows.size()), glm::value_ptr(frame.sunWindows[0]));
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
    glUniform3fv(uniforms.uFlashDir, 1, glm::value_ptr(frame.flashDir));
    glUniform3fv(uniforms.uFlashColor, 1, glm::value_ptr(frame.flashColor));
    glUniform1i(uniforms.uFlashWindowCount, frame.flashWindowCount);
    glUniform4fv(uniforms.uFlashPlane, 1, glm::value_ptr(frame.flashPlane));
    glUniform3fv(uniforms.uFlashU, 1, glm::value_ptr(frame.flashU));
    glUniform4fv(uniforms.uFlashWindows, static_cast<GLsizei>(frame.flashWindows.size()),
                 glm::value_ptr(frame.flashWindows[0]));
}

struct SceneRenderer {
    GLuint program{};
    Mesh cube;
    Mesh sphere;
    FrameUniforms frameUniforms;
    GLint uModel{}, uNormalMatrix{}, uTint{}, uEmissive{}, uRoughness{}, uTex{}, uHasTex{};
    GLuint ironTex{}, waxTex{}, leatherTex{}, parchmentTex{}, emeraldTex{}, doorRimTex{};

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
        uTex = glGetUniformLocation(program, "uTex");
        uHasTex = glGetUniformLocation(program, "uHasTex");
        ironTex = sanctum::loadTexture(assetPath("textures/props/iron.jpg").c_str(), true);
        waxTex = sanctum::loadTexture(assetPath("textures/props/wax.jpg").c_str(), true);
        leatherTex = sanctum::loadTexture(assetPath("textures/props/leather.jpg").c_str(), true);
        parchmentTex = sanctum::loadTexture(assetPath("textures/props/parchment.jpg").c_str(), true);
        emeraldTex = sanctum::loadTexture(assetPath("textures/props/emerald.jpg").c_str(), true);
        doorRimTex = sanctum::loadTexture(assetPath("textures/props/door_rim.jpg").c_str(), true);
    }

    void begin(const FrameData& frame) { applyFrame(program, frameUniforms, frame); }

    void draw(const Mesh& mesh, const glm::mat4& model, const Material& material) {
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(model)));
        glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix3fv(uNormalMatrix, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform3fv(uTint, 1, glm::value_ptr(material.tint));
        glUniform1f(uEmissive, material.emissive);
        glUniform1f(uRoughness, material.roughness);
        glUniform1i(uTex, 0);
        glUniform1i(uHasTex, material.texture != 0 ? 1 : 0);
        if (material.texture != 0) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, material.texture);
        }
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
    std::vector<GLuint> floorVAO; // 0 = Library (unused: the hall model has a floor), 1 = Relic Room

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
        if (floorDiff == 0) floorDiff = solidTexture(5, 5, 6, true);       // neutral near-black
        if (floorNorm == 0) floorNorm = solidTexture(128, 128, 255, false); // flat normal
        if (floorRough == 0) floorRough = solidTexture(204, 204, 204, false);

        floorVAO.push_back(createFloorQuad(NavigationController::layoutFor(SceneId::Library)));
        sanctum::SceneLayout relicFloor = NavigationController::layoutFor(SceneId::RelicRoom);
        relicFloor.minX = -16.85F;
        relicFloor.maxX = 16.85F;
        relicFloor.minZ = -19.85F;
        relicFloor.maxZ = 19.85F;
        floorVAO.push_back(createFloorQuad(relicFloor));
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
    glm::vec4 keepBox{0.0F};                // see uKeepBox; the default keeps everything
    int windowKind{0};                      // see uWindowKind and the uniforms after it
    glm::vec4 windowRect{0.0F};
    glm::vec3 windowFlash{0.0F};
    float flashAlpha{0.0F};
    float flashLevel{0.0F};
    bool framesOnly{false};
    int animatedNode{-1};                  // >= 0: apply animatedNodeTransform to primitives under this node
    glm::mat4 animatedNodeTransform{1.0F}; // model-space transform applied before placement
};

// One model shader program (static or skinned vertex shader, same fragment shader).
struct ModelProgram {
    GLuint program{};
    FrameUniforms frameUniforms;
    GLint uModel{-1}, uNormalMatrix{-1}, uBaseColorFactor{-1}, uRoughnessFactor{-1};
    GLint uTint{-1}, uEmissive{-1}, uAlphaMode{-1}, uAlphaCutoff{-1};
    GLint uHasBaseColorMap{-1}, uHasNormalMap{-1}, uHasMetalRoughMap{-1}, uClipPlane{-1};
    GLint uBones{-1}, uKeepBox{-1}, uWindowKind{-1}, uWindowRect{-1}, uWindowFlash{-1}, uFlashAlpha{-1};
    GLint uFlashLevel{-1}, uFramesOnly{-1};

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
        uWindowKind = loc("uWindowKind");
        uWindowRect = loc("uWindowRect");
        uWindowFlash = loc("uWindowFlash");
        uFlashAlpha = loc("uFlashAlpha");
        uFlashLevel = loc("uFlashLevel");
        uFramesOnly = loc("uFramesOnly");
        uKeepBox = loc("uKeepBox");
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
    std::vector<sanctum::Model> relicModels;   // one per relicRoomModels() entry
    int chestLidNode{-1};                    // "Lid" node index inside treasure_chest
    glm::vec3 chestLidPivot{0.0F, 33.411F, 18.3488F}; // model-space hinge origin of the chest lid
    sanctum::ModelMaterial stone;            // tiling wall texture for the code-built shell
    sanctum::ModelMaterial rock;             // rocktop: the Relic Room's cave ceiling
    sanctum::Model player;                   // the player character (not a scene model)
    sanctum::Model doom;                     // Victor von Doom, the Library stalker (not in a table)
    sanctum::Model caveWall;                 // Relic Room cave rock wall scan (used on all 4 walls)

    static void printModelDetails(const char* label, const sanctum::Model& m, bool printNodes) {
        if (!m.loaded) return;
        std::printf("%s: bounds [%.2f, %.2f, %.2f] .. [%.2f, %.2f, %.2f] (size %.2f x %.2f x %.2f), %zu triangles%s\n",
                    label, m.boundsMin.x, m.boundsMin.y, m.boundsMin.z,
                    m.boundsMax.x, m.boundsMax.y, m.boundsMax.z,
                    m.size().x, m.size().y, m.size().z, m.triangleCount,
                    m.triangleCount > 150000 ? " [WARNING: > 150k]" : " (<= 150k)");
        std::printf("  textures (%zu):", m.textures.size());
        for (std::size_t i = 0; i < m.textures.size(); ++i) {
            std::printf("%s %s", i == 0 ? "" : ",", m.textures[i].c_str());
        }
        std::printf("\n");
        if (printNodes) {
            std::printf("  nodes (%zu):", m.nodes.size());
            for (std::size_t i = 0; i < m.nodes.size(); ++i) {
                std::printf("%s %s", i == 0 ? "" : ",", m.nodes[i].name.c_str());
            }
            std::printf("\n");
        }
    }

    void init() {
        staticProgram.init(modelVertexShader);
        skinnedProgram.init(skinnedModelVertexShader);

        // Loaded once at startup; 4K textures are shrunk to 2048 px.
        // Reserved (unplaced) Library entries are not loaded.
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            libraryModels.push_back(slot.placed && !slot.path.empty() ? sanctum::loadModel(assetPath(slot.path))
                                                                      : sanctum::Model{});
            if (slot.path == "models/antique_chandelier/scene.gltf" && libraryModels.back().loaded) {
                sanctum::Model& ch = libraryModels.back();
                printModelDetails("Antique chandelier", ch, false);
                // Normalize the blended flame material to white so L-key tint and emissive glow control its colour.
                for (sanctum::ModelMaterial& mat : ch.materials) {
                    if (mat.alphaMode == sanctum::AlphaMode::Blend) {
                        mat.baseColorFactor = {1.0F, 1.0F, 1.0F, 0.75F};
                    }
                }
            }
        }
        for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
            relicModels.push_back(slot.path.empty() ? sanctum::Model{} : sanctum::loadModel(assetPath(slot.path)));
            if (slot.path == "models/treasure_chest/scene.gltf" && relicModels.back().loaded) {
                const sanctum::Model& chest = relicModels.back();
                printModelDetails("Treasure chest", chest, true);
                chestLidNode = chest.findNode("Lid");
                if (chestLidNode >= 0) {
                    chestLidPivot = glm::vec3(chest.nodeWorldTransform(chestLidNode) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F));
                    std::printf("  lid is a separate node ('Lid', index %d) with child meshes, hinge pivot (%.2f, %.2f, %.2f)\n",
                                chestLidNode, chestLidPivot.x, chestLidPivot.y, chestLidPivot.z);
                } else {
                    std::printf("  lid is NOT a separate node (single mesh)\n");
                }
            }
        }

        // The player character, shared by every scene.
        // Skinned on the GPU (bone data kept); other skinned models keep the CPU rest pose.
        player = sanctum::loadModel(assetPath(sanctum::playerModelPath), 2048, true);
        // Doom is skinned on the GPU too, only so that his right arm can be raised (a fixed pose).
        doom = sanctum::loadModel(assetPath(sanctum::doomModelPath), 2048, true);
        // Cave rock wall scan used around all four sides of the Relic Room.
        caveWall = sanctum::loadModel(assetPath(sanctum::relicCaveWallModelPath));
        if (caveWall.loaded) {
            std::printf("Cave wall scan raw mesh bounds: [-4.03, -3.93, -44.41] .. [6.40, 9.17, 2.37] (10.43 x 13.10 x 46.78)\n");
            std::printf("Cave wall scan node-transformed bounds: [%.2f, %.2f, %.2f] .. [%.2f, %.2f, %.2f] (%.2f x %.2f x %.2f)\n",
                        caveWall.boundsMin.x, caveWall.boundsMin.y, caveWall.boundsMin.z,
                        caveWall.boundsMax.x, caveWall.boundsMax.y, caveWall.boundsMax.z,
                        caveWall.size().x, caveWall.size().y, caveWall.size().z);
        }

        // Stone for walls, niches, arches and window frames.
        stone.baseColorMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_diff_2k.jpg").c_str(), true);
        stone.normalMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_nor_gl_2k.jpg").c_str(), false);
        // Greyscale roughness map: the shader reads roughness from the green channel.
        stone.metallicRoughnessMap = sanctum::loadTexture(assetPath("textures/walls/rock_wall_05_rough_2k.jpg").c_str(), false);
        if (stone.baseColorMap == 0) stone.baseColorMap = solidTexture(64, 64, 68, true);

        // Rough rock for the Relic Room's cave ceiling (assets/textures/rocktop: diffuse, GL
        // normal and roughness maps; no height map, so the ceiling is displaced with noise).
        rock.baseColorMap = sanctum::loadTexture(assetPath("textures/rocktop/marble_rock_03_diff_2k.jpg").c_str(), true);
        rock.normalMap = sanctum::loadTexture(assetPath("textures/rocktop/marble_rock_03_nor_gl_2k.jpg").c_str(), false);
        rock.metallicRoughnessMap = sanctum::loadTexture(assetPath("textures/rocktop/marble_rock_03_rough_2k.jpg").c_str(), false);
        if (rock.baseColorMap == 0) rock.baseColorMap = solidTexture(70, 64, 60, true);
    }

    // Draws a RoomBuilder mesh with the stone material, skipping parts the cutaway hides.
    void drawRoomMesh(const sanctum::RoomMesh& mesh, const sanctum::RoomCutaway& cut) { drawRoomMesh(mesh, cut, stone); }

    // The same with another tiling material (the cave rock).
    void drawRoomMesh(const sanctum::RoomMesh& mesh, const sanctum::RoomCutaway& cut,
                      const sanctum::ModelMaterial& stone) {
        const glm::mat4 identity(1.0F);
        const glm::mat3 identity3(1.0F);
        const glm::vec3 white(1.0F);
        glUniformMatrix4fv(active->uModel, 1, GL_FALSE, glm::value_ptr(identity));
        glUniformMatrix3fv(active->uNormalMatrix, 1, GL_FALSE, glm::value_ptr(identity3));
        glUniform3fv(active->uTint, 1, glm::value_ptr(white));
        glUniform1f(active->uEmissive, 0.0F);
        glUniform4f(active->uClipPlane, 0.0F, 0.0F, 0.0F, 1.0F);
        glUniform4f(active->uKeepBox, 0.0F, 0.0F, 0.0F, 0.0F);
        glUniform1i(active->uWindowKind, 0);
        glUniform1i(active->uFramesOnly, 0);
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
        glUniform4fv(active->uKeepBox, 1, glm::value_ptr(style.keepBox));
        glUniform1i(active->uWindowKind, style.windowKind);
        glUniform4fv(active->uWindowRect, 1, glm::value_ptr(style.windowRect));
        glUniform3fv(active->uWindowFlash, 1, glm::value_ptr(style.windowFlash));
        glUniform1f(active->uFlashAlpha, style.flashAlpha);
        glUniform1f(active->uFlashLevel, style.flashLevel);
        glUniform1i(active->uFramesOnly, style.framesOnly ? 1 : 0);
        if (pass == ModelPass::Blend) {
            glBlendFunc(GL_SRC_ALPHA, style.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        }

        static const sanctum::ModelMaterial defaultMaterial;
        bool usingSubtreeMatrix = false;
        for (const sanctum::ModelPrimitive& prim : model.primitives) {
            const sanctum::ModelMaterial& m =
                prim.material >= 0 ? model.materials[static_cast<std::size_t>(prim.material)]
                                   : defaultMaterial;
            const bool blended = m.alphaMode == sanctum::AlphaMode::Blend;
            if (blended != (pass == ModelPass::Blend)) {
                continue;
            }
            if (style.animatedNode >= 0) {
                const bool inSubtree = model.isNodeOrDescendant(prim.node, style.animatedNode);
                if (inSubtree != usingSubtreeMatrix) {
                    const glm::mat4 mPlacement = inSubtree ? (placement * style.animatedNodeTransform) : placement;
                    const glm::mat3 mNormal = glm::transpose(glm::inverse(glm::mat3(mPlacement)));
                    glUniformMatrix4fv(active->uModel, 1, GL_FALSE, glm::value_ptr(mPlacement));
                    glUniformMatrix3fv(active->uNormalMatrix, 1, GL_FALSE, glm::value_ptr(mNormal));
                    usingSubtreeMatrix = inSubtree;
                }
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

// Uniformly scales the model horizontally so its widest side is `width` (and optionally
// scales Y by `scaleY`), centred on `center`.
glm::mat4 centerModel(const sanctum::Model& m, glm::vec3 center, float width, float yaw = 0.0F,
                      float scaleY = 1.0F) {
    const glm::vec3 size = m.size();
    const float s = width / std::max(std::max(size.x, size.z), 0.0001F);
    glm::mat4 t = glm::translate(glm::mat4(1.0F), center);
    t = glm::rotate(t, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    t = glm::scale(t, glm::vec3(s, s * scaleY, s));
    return glm::translate(t, -(m.boundsMin + m.boundsMax) * 0.5F);
}

// All Library light values (see LibraryLighting.hpp). Mutable on purpose: horror mode can
// dim, recolour, flare or strobe any of them at run time; everything below reads it each frame.
sanctum::LibraryLighting gLibraryLighting = sanctum::makeLibraryLighting();

// Point lights in the Library: the four candles, the green entrance light, the green halo in
// Doom's hand (black while he is off), then the two bursts of his teleport (where he left and
// where he landed). All 8 of the shader's slots; the spotlight, the moon and the lightning have
// their own uniforms.
constexpr std::size_t libraryPointLightCount = std::tuple_size_v<decltype(gLibraryLighting.candles)> + 4;
// Doom's halo light this frame, set by updateDoom() (see the Doom stalker section).
PointLight gDoomHaloLight{glm::vec3(0.0F), glm::vec3(0.0F), glm::vec3(1.0F, 0.35F, 0.9F)};
std::array<PointLight, 2> gDoomBurstLights{PointLight{glm::vec3(0.0F), glm::vec3(0.0F)},
                                           PointLight{glm::vec3(0.0F), glm::vec3(0.0F)}};
static_assert(libraryPointLightCount <= 8, "the lighting shader holds at most MAX_LIGHTS = 8 point lights");

// Candle flame brightness this frame (0 when the candle is off), shared by light and flame.
float candleFlicker(const sanctum::CandleLight& c) { return c.enabled ? c.flicker(gTime) : 0.0F; }
float entrancePulse() {
    const sanctum::EntranceLight& e = gLibraryLighting.entranceLight;
    return e.enabled ? e.pulse(gTime) : 0.0F;
}

// Extra short-range flickering candle clusters along the Library shelves, east apse stand, and
// the chandelier above the reading table. Merged into clusters so MAX_LIGHTS = 8 is respected.
std::array<sanctum::CandleLight, 5> gLibraryExtraCandles{{
    {{5.38F, 2.02F, 10.12F}, {1.0F, 0.55F, 0.2F}, 2.2F, {1.0F, 0.85F, 2.1F}, 1.3F},
    {{-3.0F, 2.15F, -20.2F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 2.8F},
    {{-7.45F, 2.15F, -3.8F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 4.1F},
    {{6.16F, 2.30F, -1.2F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 5.9F},
    {toGlm(sanctum::libraryChandelierFlame()), {1.0F, 0.55F, 0.2F}, 3.2F, {1.0F, 0.35F, 0.55F}, 3.3F},
}};

struct LibraryCandleInstance {
    glm::vec3 base;
    float height;
    float yawDegrees;
    int lightIndex; // 0..3 -> gLibraryLighting.candles, 4..7 -> gLibraryExtraCandles
    float wallNormalX;
    float wallNormalZ;
    bool hasWallBracket;
};

constexpr std::array<LibraryCandleInstance, 11> libraryExtraCandleInstances{{
    // Reading table (west & north-east ends)
    {{-0.70F, sanctum::libraryTableHeight, sanctum::libraryDeskZ() + 0.20F}, 0.26F, 35.0F, 0, 0.0F, 0.0F, false},
    {{0.65F, sanctum::libraryTableHeight, sanctum::libraryDeskZ() - 0.22F}, 0.25F, -50.0F, 0, 0.0F, 0.0F, false},
    // West & east apse floor candelabras
    {{-1.072F * sanctum::libraryHallScale + 0.15F, 1.75F, 1.033F * sanctum::libraryHallScaleZ - 0.62F}, 0.30F, 15.0F, 1, 0.0F, 0.0F, false},
    {{5.38F, 1.75F, 10.12F}, 0.30F, -20.0F, 4, 0.0F, 0.0F, false},
    // North-east pier entrance sconce (east side of nave)
    {{1.262F * sanctum::libraryHallScale - 0.085F * sanctum::libraryHallScale - 0.12F, 2.05F, -1.721F * sanctum::libraryHallScaleZ}, 0.28F, -90.0F, 2, -1.0F, 0.0F, true},
    // Wall/shelf brackets along the piers and bookcases (12 total candle_light models)
    {{-6.11F, 2.05F, -1.721F * sanctum::libraryHallScaleZ}, 0.28F, 90.0F, 5, 1.0F, 0.0F, true},
    {{0.0F, 1.85F, -22.48F}, 0.28F, 0.0F, 5, 0.0F, 1.0F, true},
    {{-6.20F, 2.05F, 0.428F * sanctum::libraryHallScaleZ}, 0.28F, 90.0F, 6, 1.0F, 0.0F, true},
    {{-8.75F, 1.85F, -12.0F}, 0.28F, 90.0F, 6, 1.0F, 0.0F, true},
    {{6.16F, 2.05F, -0.654F * sanctum::libraryHallScaleZ}, 0.28F, -90.0F, 7, -1.0F, 0.0F, true},
    {{6.16F, 2.05F, 0.428F * sanctum::libraryHallScaleZ}, 0.28F, -90.0F, 7, -1.0F, 0.0F, true},
}};

const sanctum::CandleLight& libraryCandleLightFor(int index) {
    return index < 4 ? gLibraryLighting.candles[static_cast<std::size_t>(index)]
                     : gLibraryExtraCandles[static_cast<std::size_t>(index - 4)];
}

// Evaluated every frame (flicker and pulse use the elapsed time gTime). Zero allocations;
// caps active point lights at MAX_LIGHTS = 8, prioritizing Doom bursts when active and
// filling free slots with the nearest shelf candle clusters.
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
    std::size_t slot = l.candles.size() + 1;
    if (glm::dot(gDoomHaloLight.color, gDoomHaloLight.color) > 1e-6F && slot < lights.size()) {
        lights[slot++] = gDoomHaloLight;
    }
    for (const PointLight& burst : gDoomBurstLights) {
        if (glm::dot(burst.color, burst.color) > 1e-6F && slot < lights.size()) {
            lights[slot++] = burst;
        }
    }
    const glm::vec3 player = toGlm(navigation.playerPosition());
    std::array<bool, gLibraryExtraCandles.size()> used{};
    while (slot < lights.size()) {
        int best = -1;
        float bestDistSq = 1e30F;
        for (std::size_t i = 0; i < gLibraryExtraCandles.size(); ++i) {
            if (used[i]) continue;
            const glm::vec3 d = gLibraryExtraCandles[i].position - player;
            const float dSq = glm::dot(d, d);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                best = static_cast<int>(i);
            }
        }
        if (best < 0) break;
        used[static_cast<std::size_t>(best)] = true;
        const sanctum::CandleLight& c = gLibraryExtraCandles[static_cast<std::size_t>(best)];
        lights[slot++] = {c.position, sanctum::displayToLinear(c.color) * c.intensity * candleFlicker(c),
                          c.attenuation.asVec3()};
    }
    while (slot < lights.size()) {
        lights[slot++] = PointLight{};
    }
    return lights;
}

// Moon beam, spotlight and fog for the Library frame.
void applyLibraryLighting(FrameData& frame, bool orthographic) {
    const sanctum::LibraryLighting& l = gLibraryLighting;
    frame.ambient = l.ambient;
    frame.sunDir = glm::normalize(l.moon.towardsLight);
    frame.sunColor = l.moon.enabled ? sanctum::displayToLinear(l.moon.color) * l.moon.intensity : glm::vec3(0.0F);
    frame.sunWindowCount = 1; // the medieval window: the wall plane x = windowPlaneX, axes z and y
    frame.sunWindowPlane = {1.0F, 0.0F, 0.0F, l.moon.windowPlaneX};
    frame.sunWindowU = {0.0F, 0.0F, 1.0F};
    frame.sunWindowV = {0.0F, 1.0F, 0.0F};
    frame.sunWindows[0] = {l.moon.windowCenter, l.moon.windowHalfSize};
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

// The storm over the Library: all its values are in gStorm.config() (StormConfig).
sanctum::StormSystem gStorm;

sanctum::StormAudio gStormAudio;

// Thunder, called StormConfig::thunderMin..MaxSeconds after each flash. It plays at once;
// delaySeconds says how long that was: a longer wait is a farther, quieter strike.
void playThunder(float delaySeconds) {
    const sanctum::StormConfig& c = gStorm.config();
    const float span = std::max(c.thunderMaxSeconds - c.thunderMinSeconds, 1e-3F);
    const float far = std::clamp((delaySeconds - c.thunderMinSeconds) / span, 0.0F, 1.0F);
    gStormAudio.thunder(c.thunderNearVolume + (c.thunderFarVolume - c.thunderNearVolume) * far);
}

glm::vec3 stormColor(const std::array<float, 3>& c) { return {c[0], c[1], c[2]}; }

// The lightning light and the raised ambient, while a flash is lit. The light comes in through
// the openings of the wall the bolt is behind.
void applyStormLighting(FrameData& frame) {
    const float flash = gStorm.flash();
    if (flash <= 0.0F) return;
    const sanctum::StormConfig& c = gStorm.config();
    const auto& windows = sanctum::libraryStormWindows();
    const sanctum::StormWindow& struck = windows[static_cast<std::size_t>(gStorm.windowIndex())];
    const bool sideWall = struck.wall == sanctum::StormWall::East || struck.wall == sanctum::StormWall::West;
    // East and west: the plane x = wall, openings in (z, y). South and north: z, in (x, y).
    const glm::vec3 normal = sideWall ? glm::vec3(1.0F, 0.0F, 0.0F) : glm::vec3(0.0F, 0.0F, 1.0F);
    const glm::vec3 along = sideWall ? glm::vec3(0.0F, 0.0F, 1.0F) : glm::vec3(1.0F, 0.0F, 0.0F);
    const bool positive = struck.wall == sanctum::StormWall::East || struck.wall == sanctum::StormWall::South;
    const float out = positive ? 1.0F : -1.0F;
    float plane = 0.0F;
    int count = 0;
    for (const sanctum::StormWindow& w : windows) {
        if (w.wall != struck.wall || count >= static_cast<int>(frame.flashWindows.size())) continue;
        const glm::vec3 center = toGlm(w.center);
        frame.flashWindows[static_cast<std::size_t>(count)] = {glm::dot(center, along), center.y, w.halfWidth,
                                                               w.halfHeight};
        plane += glm::dot(center, normal);
        ++count;
    }
    frame.flashWindowCount = count;
    frame.flashPlane = glm::vec4(normal, plane / static_cast<float>(std::max(count, 1)));
    frame.flashU = along;
    frame.flashDir = glm::normalize(normal * (out * c.lightOutward) + along * c.lightAlong + glm::vec3(0.0F, 1.0F, 0.0F));
    frame.flashColor = sanctum::displayToLinear(stormColor(c.lightColor)) * c.lightIntensity * flash;
    frame.ambient = glm::mix(frame.ambient, stormColor(c.ambient), flash);
}

float interactionEnvelope();
float interactionProgress();
glm::vec3 interactionPoint(sanctum::InteractionId id);
glm::vec3 interactionGreen();
glm::vec3 interactionGreenDisplay();

glm::mat4 libraryChandelierSway() {
    if (!gHorrorEnabled) return glm::mat4(1.0F);
    const glm::vec3 pivot{0.0F, sanctum::libraryChandelierVaultY, sanctum::libraryDeskZ()};
    const float swayX = glm::radians(gHorrorConfig.objectTiltDegrees) * std::sin(gHorrorTime * 0.65F);
    const float swayZ = glm::radians(gHorrorConfig.objectTiltDegrees * 0.7F) * std::cos(gHorrorTime * 0.48F);
    glm::mat4 m = glm::translate(glm::mat4(1.0F), pivot);
    m = glm::rotate(m, swayX, glm::vec3(1.0F, 0.0F, 0.0F));
    m = glm::rotate(m, swayZ, glm::vec3(0.0F, 0.0F, 1.0F));
    return glm::translate(m, -pivot);
}

void drawLibrary(const sanctum::RoomCutaway& cut) {
    namespace props = sanctum::library_props;
    const sanctum::LibraryLighting& l = gLibraryLighting;

    // Iron floor candelabras beside the west and east apse columns (candle_light models sit on top).
    const Material iron{glm::vec3(1.0F), 0.35F, 0.0F, renderer.ironTex};
    const float h = props::candelabraHeight;
    for (const glm::vec3 cb : {props::candelabraBase(), glm::vec3(5.38F, 0.0F, 10.12F)}) {
        renderer.box(cb + glm::vec3(0.0F, 0.03F, 0.0F), {0.2F, 0.03F, 0.2F}, iron);
        renderer.box(cb + glm::vec3(0.0F, h * 0.5F, 0.0F), {0.025F, h * 0.5F, 0.025F}, iron);
        renderer.box(cb + glm::vec3(0.0F, h - 0.02F, 0.0F), {0.24F, 0.02F, 0.025F}, iron);
    }

    // Thin iron chain connecting the chandelier's rod up to the nave vault (hidden in Top view).
    if (!cut.hideCeiling) {
        const glm::mat4 sway = libraryChandelierSway();
        const float z = sanctum::libraryDeskZ();
        int linkIndex = 0;
        for (float y = 6.16F; y <= 10.02F; y += 0.11F, ++linkIndex) {
            const float yaw = (linkIndex % 2 == 0) ? 0.0F : glm::half_pi<float>();
            glm::mat4 m = sway * glm::translate(glm::mat4(1.0F), {0.0F, y, z});
            m = glm::rotate(m, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
            m = glm::scale(m, glm::vec3(0.045F, 0.13F, 0.020F));
            renderer.draw(renderer.cube, m, iron);
        }
    }

    // Iron wall/shelf brackets holding each pier and bookcase candle_light model.
    for (const LibraryCandleInstance& c : libraryExtraCandleInstances) {
        if (!c.hasWallBracket) continue;
        const glm::vec3 n(c.wallNormalX, 0.0F, c.wallNormalZ);
        renderer.box(c.base - n * 0.12F + glm::vec3(0.0F, -0.02F, 0.0F),
                     {std::fabs(n.x) > 0.5F ? 0.14F : 0.12F, 0.02F, std::fabs(n.z) > 0.5F ? 0.14F : 0.12F}, iron);
        renderer.box(c.base + glm::vec3(0.0F, -0.09F, 0.0F), {0.02F, 0.08F, 0.02F}, iron);
    }

    // Green rim around the east (entrance) door: thin emissive strips, unlit and unfogged.
    // The Side view cuts the +X wall away and the Top view everything above the aisle ceiling.
    const sanctum::EntranceLight& e = l.entranceLight;
    if (e.enabled && !cut.hideRightWall) {
        const Material rim{sanctum::displayToLinear(e.color), 0.5F, e.rimEmissive * (0.6F + 0.4F * entrancePulse()),
                           renderer.doorRimTex};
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

void drawRisingLibraryBook() {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::LibraryBooks)) return;
    const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(sanctum::InteractionId::LibraryBooks)];
    const float u = interactionProgress();
    const float pulse = interactionEnvelope();
    const float size = 1.0F + cfg.scaleAmount * pulse;
    const float spin = glm::radians(cfg.rotationDegrees) * u;
    const float open = glm::radians(gInteractionConfig.bookOpenDegrees) * pulse;
    const glm::vec3 center = toGlm(sanctum::libraryBookSetCenter()) + glm::vec3(0.0F, 0.22F + cfg.rise * pulse, 0.0F);
    const float halfW = gInteractionConfig.bookHalfWidth * size;
    const float halfD = gInteractionConfig.bookHalfDepth * size;
    const Material pages{glm::vec3(1.0F), 0.75F, cfg.emissiveAmount * pulse, renderer.parchmentTex};
    const Material cover{glm::vec3(1.0F), 0.55F, cfg.emissiveAmount * pulse, renderer.leatherTex};
    renderer.box(center, {halfW, 0.012F * size, halfD}, pages, spin);
    renderer.box(center + glm::vec3(-halfW * 0.55F, 0.015F * size, 0.0F),
                 {halfW * 0.48F, 0.008F * size, halfD * 1.04F}, cover, spin - open);
    renderer.box(center + glm::vec3(halfW * 0.55F, 0.015F * size, 0.0F),
                 {halfW * 0.48F, 0.008F * size, halfD * 1.04F}, cover, spin + open);
}

// ---------------------------------------------------------------------------
// Relic Room: code-built shell, model table, location pictures, lighting
// ---------------------------------------------------------------------------

struct RelicRoomShell {
    sanctum::RoomMesh stone; // walls, niches, window frames, mullions, arches, spellbook block
    sanctum::RoomMesh sky;   // night-sky quads behind the windows
    sanctum::RoomMesh rock;  // the cave ceiling and its stalactites (rocktop material)

    // Built once at startup from the room layout (lectern block, picture arches, cave ceiling,
    // and solid rocktop backing quads 0.3 m behind the four cave wall scans).
    void build() {
        using sanctum::ShellPart;
        sanctum::RoomBuilder b;

        // Solid rocktop backing behind the four cave wall scans (0.3 m behind the deepest recess)
        // so holes in the photogrammetry scan show dark rock instead of the clear colour.
        constexpr float backX = 16.85F;
        constexpr float backZ = 19.85F;
        constexpr float backH = 9.0F;
        constexpr float backT = 0.25F;
        b.setMaterial(sanctum::RoomMaterial::Rock);
        b.setPart(ShellPart::Always);
        b.addWallWithNiches({{-backX, 0.0F, -backZ}, {1, 0, 0}, {0, 0, 1}, 2.0F * backX, backH, backT}, {}); // North
        b.addWallWithNiches({{-backX, 0.0F, -backZ}, {0, 0, 1}, {1, 0, 0}, 2.0F * backZ, backH, backT}, {}); // West
        b.setPart(ShellPart::FrontWall);
        b.addWallWithNiches({{-backX, 0.0F, backZ}, {1, 0, 0}, {0, 0, -1}, 2.0F * backX, backH, backT}, {}); // South
        b.setPart(ShellPart::RightWall);
        b.addWallWithNiches({{backX, 0.0F, -backZ}, {0, 0, 1}, {-1, 0, 0}, 2.0F * backZ, backH, backT}, {}); // East

        // Dark rock ceiling border bridging the cave ceiling (x +-12, z +-15) to the backing walls.
        const sanctum::SceneLayout& room = NavigationController::layoutFor(SceneId::RelicRoom);
        b.setPart(ShellPart::Ceiling);
        constexpr float rimY = 8.4F;
        constexpr float rimT = 0.1F;
        b.addBox({0.0F, rimY + rimT, (-backZ + room.minZ) * 0.5F}, {backX, rimT, (room.minZ - (-backZ)) * 0.5F});
        b.addBox({0.0F, rimY + rimT, (room.maxZ + backZ) * 0.5F}, {backX, rimT, (backZ - room.maxZ) * 0.5F});
        b.addBox({(-backX + room.minX) * 0.5F, rimY + rimT, 0.0F}, {(room.minX - (-backX)) * 0.5F, rimT, (room.maxZ - room.minZ) * 0.5F});
        b.addBox({(room.maxX + backX) * 0.5F, rimY + rimT, 0.0F}, {(backX - room.maxX) * 0.5F, rimT, (room.maxZ - room.minZ) * 0.5F});
        b.setMaterial(sanctum::RoomMaterial::Stone);

        // Cave ceiling (CaveCeiling.hpp): a rough rock vault over the whole room, meeting the
        // walls at 8.4 m (above the clerestory windows' tops at 8.2 m), coming down around the
        // carved wooden panel to overlap its cut edge, with a few stalactites along the walls.
        // A ceiling part: the Top view hides it.
        {
            const sanctum::CaveMesh cave = sanctum::buildCaveCeiling(sanctum::relicCaveCeiling(), sanctum::relicStalactites());
            std::vector<glm::vec3> positions;
            std::vector<glm::vec3> normals;
            std::vector<glm::vec2> uvs;
            positions.reserve(cave.vertices.size());
            normals.reserve(cave.vertices.size());
            uvs.reserve(cave.vertices.size());
            for (const sanctum::CaveVertex& v : cave.vertices) {
                positions.push_back(toGlm(v.position));
                normals.push_back(toGlm(v.normal));
                uvs.emplace_back(v.u, v.v);
            }
            b.setPart(ShellPart::Ceiling);
            b.setMaterial(sanctum::RoomMaterial::Rock);
            b.addMesh(positions, normals, uvs, cave.indices);
            b.setMaterial(sanctum::RoomMaterial::Stone);
            std::printf("Relic Room cave ceiling: %zu vertices (%zu in the grid), %zu triangles, %zu stalactites; "
                        "rock down to %.2f m, lowest stalactite tip %.2f m\n",
                        cave.vertices.size(), cave.ceilingVertexCount, cave.indices.size() / 3,
                        sanctum::relicStalactites().size(), cave.lowestCeiling, cave.lowestTip);
        }

        b.setPart(ShellPart::Always);
        // The spellbook's lectern-height block. (The central altar is the stone column model.)
        b.addBox({-6.0F, 0.525F, 9.0F}, {0.35F, 0.525F, 0.3F}, glm::radians(-33.7F));
        // Pictures 2-4 are framed by stone arches around their openings (picture 1 by the
        // downloaded pillar model).
        for (const sanctum::LocationPicture& picture : sanctum::relicRoomPictures()) {
            if (!picture.frameModel.empty()) continue;
            b.addArch({picture.center.x, 0.0F, picture.center.z}, toGlm(picture.normal), picture.width,
                      picture.center.y + picture.height * 0.5F, sanctum::pictureArchFrameWidth,
                      sanctum::pictureArchDepth);
        }

        stone = b.upload(sanctum::RoomMaterial::Stone);
        sky = b.upload(sanctum::RoomMaterial::Sky);
        rock = b.upload(sanctum::RoomMaterial::Rock);
        std::printf("Relic Room shell: %zu stone triangles, %zu sky triangles\n",
                    b.triangleCount(sanctum::RoomMaterial::Stone), b.triangleCount(sanctum::RoomMaterial::Sky));
    }
};

RelicRoomShell relicShell;

// All Relic Room light values (see RelicRoomLighting.hpp), mutable for horror mode like
// gLibraryLighting; read every frame.
sanctum::RelicRoomLighting gRelicRoomLighting = sanctum::makeRelicRoomLighting();

// The four candles, then the altar's uplight.
constexpr std::size_t relicPointLightCount = std::tuple_size_v<decltype(gRelicRoomLighting.candles)> + 1;
static_assert(relicPointLightCount <= 8, "the lighting shader holds at most MAX_LIGHTS = 8 point lights");

// The four candles and the uplight, evaluated every frame (flicker uses gTime).
const std::array<PointLight, relicPointLightCount>& relicRoomLights() {
    static std::array<PointLight, relicPointLightCount> lights{};
    const sanctum::RelicRoomLighting& l = gRelicRoomLighting;
    for (std::size_t i = 0; i < l.candles.size(); ++i) {
        const sanctum::CandleLight& c = l.candles[i];
        lights[i] = {c.position, sanctum::displayToLinear(c.color) * c.intensity * candleFlicker(c), c.attenuation.asVec3()};
    }
    const sanctum::LampLight& u = l.uplight;
    lights[l.candles.size()] = {u.position, u.enabled ? sanctum::displayToLinear(u.color) * u.intensity : glm::vec3(0.0F),
                                u.attenuation.asVec3()};
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicChest)) {
        const float pulse = interactionEnvelope();
        if (pulse > 0.001F) {
            const auto& cg = gInteractionConfig.chestGoldGreen;
            const glm::vec3 disp = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{cg[0], cg[1], cg[2]};
            const sanctum::Vec3 p = sanctum::relicChestPosition();
            // Reuse slot 0 (distant west-niche candle) so MAX_LIGHTS = 8 stays intact.
            lights[0] = {{p.x - 0.10F, 0.55F + gInteractionConfig.chestGlowRise * pulse, p.z},
                         sanctum::displayToLinear(disp) * (gInteractionConfig.chestLightIntensity * pulse),
                         {1.0F, 0.6F, 1.4F}};
        }
    }
    return lights;
}

// Overhead cave-ceiling moonlight, the altar spotlight and the fog.
void applyRelicRoomLighting(FrameData& frame, bool orthographic) {
    const sanctum::RelicRoomLighting& l = gRelicRoomLighting;
    const sanctum::RelicMoonLight& m = l.moon;
    frame.ambient = l.ambient;
    frame.sunDir = glm::normalize(m.towardsLight);
    frame.sunColor = m.enabled ? sanctum::displayToLinear(m.color) * m.intensity : glm::vec3(0.0F);
    // Skylight opening in the ceiling plane y = windowPlaneX (axes X and Z).
    frame.sunWindowCount = 1;
    frame.sunWindowPlane = {0.0F, 1.0F, 0.0F, m.windowPlaneX};
    frame.sunWindowU = {1.0F, 0.0F, 0.0F};
    frame.sunWindowV = {0.0F, 0.0F, 1.0F};
    frame.sunWindows[0] = {0.0F, 0.0F, m.windowHalfSize};
    frame.sunWindowSoft = m.edgeSoftness;
    frame.spotOn = l.spot.enabled;
    frame.spotPos = l.spot.position;
    frame.spotDir = glm::normalize(l.spot.target - l.spot.position);
    frame.spotColor = sanctum::displayToLinear(l.spot.color) * l.spot.intensity;
    frame.spotCos = {std::cos(glm::radians(l.spot.innerDegrees)), std::cos(glm::radians(l.spot.outerDegrees))};
    frame.spotAtten = l.spot.attenuation.asVec3();
    frame.fogColor = sanctum::displayToLinear(l.fogColor);
    // As in the Library, fog is for the perspective views: the fixed views look from far away.
    frame.fogDensity = orthographic ? 0.0F : l.fogDensity;
}

// Seven iron stands hold textured code-built candles (distinct from the Library's candle_light model).
void drawRelicRoomCandles() {
    namespace props = sanctum::relic_props;
    const sanctum::RelicRoomLighting& l = gRelicRoomLighting;
    const Material iron{glm::vec3(1.0F), 0.35F, 0.0F, renderer.ironTex};
    const Material wax{glm::vec3(1.0F), 0.55F, 0.0F, renderer.waxTex};
    const std::array<glm::vec3, 7> stands{
        props::nicheCandleBase(), props::altarStandBase(), props::pictureStandBase(), props::spellbookStandBase(),
        props::altarStandNW(),    props::altarStandNE(),   props::altarStandSW()};
    for (std::size_t i = 0; i < stands.size(); ++i) {
        const glm::vec3 base = stands[i];
        const float h = props::standHeight;
        renderer.box(base + glm::vec3(0.0F, 0.03F, 0.0F), {0.15F, 0.03F, 0.15F}, iron);  // foot
        renderer.box(base + glm::vec3(0.0F, h * 0.5F, 0.0F), {0.02F, h * 0.5F, 0.02F}, iron); // shaft
        renderer.box(base + glm::vec3(0.0F, h - 0.015F, 0.0F), {0.12F, 0.015F, 0.12F}, iron); // drip tray
        const glm::vec3 cBase = base + glm::vec3(0.0F, h, 0.0F);
        renderer.box(cBase + glm::vec3(0.0F, props::candleHeight * 0.5F, 0.0F),
                     {0.035F, props::candleHeight * 0.5F, 0.035F}, wax);
        renderer.ball(cBase + glm::vec3(0.0F, props::candleHeight + 0.045F, 0.0F), 0.032F,
                      {srgb(255, 170, 70), 0.5F, 3.0F * candleFlicker(l.candles[i]), renderer.waxTex});
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicAltar)) {
        const float pulse = interactionEnvelope();
        const float size = gInteractionConfig.relicGemSize * (1.0F + gInteractionConfig.relicGemPulseScale * pulse);
        const float spin = glm::radians(gInteractionConfig.relicGemSpinDegreesPerSecond) * gInteractionElapsed;
        const Material relic{interactionGreen(), 0.18F, gInteractionConfig.relicGemEmissive * pulse, renderer.emeraldTex};
        renderer.box({0.0F, sanctum::relicAltarHeight + 0.15F + gInteractionConfig.relicGemRise * pulse, 0.0F},
                     {size, size * 1.55F, size}, relic, spin);
    }
}

// Fixed upright transform for cave_entrance_wall_scan: aligns its long axis (+U) along X,
// upright (+V) along Y with base on the floor, and front rock face normal (+N) pointing +Z
// into the room, scaled uniformly to `height`.
glm::mat4 caveWallPlacement(glm::vec3 wallFrontFloorPoint, float height, float wallYawRadians) {
    const glm::vec3 u = glm::normalize(glm::vec3(0.9914F, 0.0247F, 0.1282F));
    const glm::vec3 v = glm::normalize(glm::vec3(-0.0187F, 0.9987F, -0.0473F));
    const glm::vec3 n = glm::normalize(glm::cross(u, v));
    const glm::mat4 upright = glm::transpose(glm::mat4(
        glm::vec4(u, 0.0F), glm::vec4(v, 0.0F), glm::vec4(n, 0.0F), glm::vec4(0.0F, 0.0F, 0.0F, 1.0F)));
    const float s = height / 11.04F;
    glm::mat4 t = glm::translate(glm::mat4(1.0F), wallFrontFloorPoint);
    t = glm::rotate(t, wallYawRadians, glm::vec3(0.0F, 1.0F, 0.0F));
    t = glm::scale(t, glm::vec3(s));
    t = glm::translate(t, glm::vec3(-20.36F, 6.70F, 2.43F));
    return t * upright;
}

// Draws the cave_entrance_wall_scan model around all four sides of the Relic Room,
// trimming only ends/peaks that poke outside the solid rock backing box or ceiling height.
void drawRelicCaveWalls(const sanctum::RoomCutaway& cut, ModelPass pass) {
    if (!models.caveWall.loaded) return;
    struct WallPlacement {
        glm::vec3 frontPos;
        float yawRadians;
        bool hidden;
    };
    const std::array<WallPlacement, 4> walls{{
        {{0.0F, 0.0F, -14.2F}, 0.0F, false},
        {{0.0F, 0.0F, 14.2F}, pi, cut.hideFrontWall},
        {{-11.2F, 0.0F, 0.0F}, pi * 0.5F, false},
        {{11.2F, 0.0F, 0.0F}, -pi * 0.5F, cut.hideRightWall},
    }};
    ModelStyle style;
    style.keepBox = {0.0F, 0.0F, 16.85F, 19.85F};
    style.clip = {0.0F, 1.0F, 0.0F, 9.0F};
    for (const WallPlacement& w : walls) {
        if (w.hidden) continue;
        models.draw(models.caveWall, caveWallPlacement(w.frontPos, 9.5F, w.yawRadians), pass, style);
    }
}

// How a Library model's glass takes the lightning (the hall's windows and the medieval window).
void styleStormGlass(ModelStyle& style, const sanctum::ModelSlot& slot) {
    const sanctum::StormConfig& c = gStorm.config();
    if (slot.roomShell) {
        style.windowKind = 1;
    } else if (slot.path == "models/stylized_medieval_window/scene.gltf") {
        const sanctum::MoonLight& m = gLibraryLighting.moon;
        style.windowKind = 2;
        style.windowRect = {m.windowCenter, m.windowHalfSize};
    } else {
        return;
    }
    style.flashLevel = gStorm.flash();
    style.windowFlash = sanctum::displayToLinear(stormColor(c.windowColor)) * c.windowEmissive * style.flashLevel;
    style.flashAlpha = c.windowAlpha;
}

float interactionEnvelope() {
    if (gActiveInteraction < 0) return 0.0F;
    const float elapsed = gInteractionElapsed - gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)].camera.transitionSeconds;
    const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    const float u = std::clamp(elapsed / std::max(cfg.duration, 0.01F), 0.0F, 1.0F);
    return std::sin(glm::pi<float>() * u);
}
float interactionProgress() {
    if (gActiveInteraction < 0) return 0.0F;
    const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    return std::clamp((gInteractionElapsed - cfg.camera.transitionSeconds) / std::max(cfg.duration, 0.01F), 0.0F, 1.0F);
}
glm::vec3 interactionGreen() {
    return sanctum::displayToLinear(interactionGreenDisplay());
}
glm::vec3 interactionGreenDisplay() {
    const auto& c = gInteractionConfig.magicGreen;
    return {c[0], c[1], c[2]};
}
glm::vec3 relicSpellbookFlightOffset() {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::RelicSpellbook)) return {};
    const auto& camera = gInteractionConfig.objects[static_cast<std::size_t>(sanctum::InteractionId::RelicSpellbook)].camera;
    glm::vec3 offset = gInteractionPlayerPosition + glm::vec3(0.0F, 1.25F, 0.0F) - interactionPoint(sanctum::InteractionId::RelicSpellbook);
    const float length = glm::length(offset);
    if (length > camera.spellbookFlightLimit && length > 0.0F) offset *= camera.spellbookFlightLimit / length;
    return offset * interactionEnvelope();
}
float torchInteractionLight() {
    const float u = interactionProgress();
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::LibraryTorch)) return 1.0F;
    if (u <= 0.55F) return 1.0F - u / 0.55F;
    const float relight = (u - 0.55F) / 0.45F;
    return relight + 0.7F * std::sin(glm::pi<float>() * relight);
}

// Model matrix for a table entry (spinning entries turn with gTime), including the current
// interaction and the slow autonomous motion used by horror mode.
glm::mat4 placeSlot(const sanctum::Model& m, const sanctum::ModelSlot& slot) {
    const float yaw = glm::radians(slot.yawDegrees + slot.spinDegreesPerSecond * gTime);
    const glm::vec3 position = toGlm(slot.position);
    glm::mat4 result = slot.mode == sanctum::SizeMode::Height ? standModel(m, position, slot.size, yaw, slot.stretchZ)
                                                              : centerModel(m, position, slot.size, yaw, slot.scaleY);
    float rise = 0.0F;
    float spin = 0.0F;
    float scale = 0.0F;
    glm::vec3 offset{};
    float flip = 0.0F;
    const float pulse = interactionEnvelope();
    if (gActiveInteraction >= 0) {
        const auto id = static_cast<sanctum::InteractionId>(gActiveInteraction);
        const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
        const bool library = id <= sanctum::InteractionId::LibraryTable;
        if ((library && slot.path == "models/magic_book_set/scene.gltf" && id == sanctum::InteractionId::LibraryBooks) ||
            (library && slot.path == "models/torch/scene.gltf" && id == sanctum::InteractionId::LibraryTorch) ||
            (library && slot.path == "models/candle_light/scene.gltf" && id == sanctum::InteractionId::LibraryCandle) ||
            (library && slot.path == "models/wooden_table/scene.gltf" && id == sanctum::InteractionId::LibraryTable) ||
            (!library && slot.path == "models/stone_column/scene_altar.gltf" && id == sanctum::InteractionId::RelicAltar) ||
            (!library && slot.path == "models/magic_ring_-_green/scene.gltf" && id == sanctum::InteractionId::RelicCircle) ||
            (!library && slot.path == "models/flying_magic_book/scene.gltf" && id == sanctum::InteractionId::RelicSpellbook) ||
            (!library && slot.path == "models/medevial_pillar/scene.gltf" && id == sanctum::InteractionId::RelicFrame) ||
            (!library && slot.path == "models/treasure_chest/scene.gltf" && id == sanctum::InteractionId::RelicChest)) {
            rise = cfg.rise * pulse;
            spin = glm::radians(cfg.rotationDegrees) * pulse;
            scale = cfg.scaleAmount * pulse;
            if (id == sanctum::InteractionId::RelicChest) {
                // Lid rotation is applied to the "Lid" subtree; keep the chest body facing into the room.
                spin = 0.0F;
            }
            if (id == sanctum::InteractionId::RelicAltar) {
                // Keep the stone altar planted; the relic on its capital is animated separately.
                rise = 0.0F;
                spin = 0.0F;
                scale = 0.0F;
            }
            if (id == sanctum::InteractionId::LibraryBooks) {
                // The selected single book is rendered separately; keep the tabletop set in place.
                rise = 0.0F;
                spin = 0.0F;
                scale = 0.025F * pulse;
            }
            if (id == sanctum::InteractionId::LibraryTorch) {
                const float u = interactionProgress();
                const float snuff = u <= 0.55F ? (u / 0.55F) : std::max(0.0F, 1.0F - (u - 0.55F) / 0.45F);
                scale = -gInteractionConfig.torchScaleReduction * snuff;
            }
            if (id == sanctum::InteractionId::RelicSpellbook) {
                offset = relicSpellbookFlightOffset();
                flip = glm::radians(80.0F) * pulse;
            }
        }
    }
    if (gHorrorEnabled) {
        if (slot.path == "models/antique_chandelier/scene.gltf") {
            return libraryChandelierSway() * result;
        }
        if (slot.path == "models/magic_book_set/scene.gltf" || slot.path == "models/flying_magic_book/scene.gltf") {
            rise += gHorrorConfig.objectDriftMeters * std::sin(gHorrorTime * 1.7F + position.z);
            spin += glm::radians(gHorrorConfig.objectTiltDegrees) * std::sin(gHorrorTime * 0.7F + position.x);
        } else if (slot.path == "models/wooden_table/scene.gltf" || slot.path == "models/medevial_pillar/scene.gltf") {
            spin += glm::radians(gHorrorConfig.objectTiltDegrees) * std::sin(gHorrorTime * 0.55F + position.z);
        }
    }
    if (rise != 0.0F || spin != 0.0F || scale != 0.0F || flip != 0.0F || glm::dot(offset, offset) > 0.0F) {
        glm::vec3 pivot = position;
        if (slot.mode == sanctum::SizeMode::Height && slot.path != "models/treasure_chest/scene.gltf") {
            pivot.y += 0.5F * slot.size;
        }
        const glm::mat4 toPivot = glm::translate(glm::mat4(1.0F), pivot);
        const glm::mat4 fromPivot = glm::translate(glm::mat4(1.0F), -pivot);
        result = glm::translate(glm::mat4(1.0F), offset + glm::vec3(0.0F, rise, 0.0F)) *
                 toPivot * glm::rotate(glm::mat4(1.0F), flip, glm::vec3(1.0F, 0.0F, 0.0F)) *
                 glm::rotate(glm::mat4(1.0F), spin, glm::vec3(0.0F, 1.0F, 0.0F)) *
                 glm::scale(glm::mat4(1.0F), glm::vec3(1.0F + scale)) * fromPivot * result;
    }
    return result;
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

// The solid texels (frames, mullions) of the Library's blended window materials, drawn like
// opaque geometry so that they stand in front of the rain and the bolt outside.
void drawLibraryWindowFrames(const sanctum::SceneLayout& layout, const sanctum::RoomCutaway& cut) {
    const auto& slots = sanctum::libraryModels();
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const sanctum::Model& model = models.libraryModels[i];
        if (!slots[i].placed || !model.loaded) continue;
        ModelStyle style;
        if (slots[i].roomShell) style.clip = roomCutPlane(layout, cut);
        styleStormGlass(style, slots[i]);
        if (style.windowKind == 0) continue;
        style.framesOnly = true;
        models.draw(model, placeSlot(model, slots[i]), ModelPass::Blend, style);
    }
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
            if (slots[i].ceilingFeature && cut.hideCeiling) continue;
            ModelStyle style;
            if (slots[i].roomShell) style.clip = roomCutPlane(layout, cut);
            styleStormGlass(style, slots[i]);
            const glm::mat4 placement = placeSlot(model, slots[i]);
            if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryBooks) &&
                slots[i].path == "models/magic_book_set/scene.gltf") {
                style.tint = glm::mix(glm::vec3(1.0F), interactionGreen(), interactionEnvelope());
                style.emissive = gInteractionConfig.objects[0].emissiveAmount * interactionEnvelope();
            } else if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTorch) &&
                       slots[i].path == "models/torch/scene.gltf") {
                const float flame = std::clamp(torchInteractionLight(), 0.0F, 1.5F);
                style.tint = glm::vec3(flame);
                style.emissive = gInteractionConfig.objects[1].emissiveAmount * flame;
            } else if (slots[i].path == "models/candle_light/scene.gltf") {
                if (pass == ModelPass::Blend) {
                    const sanctum::CandleLight& c = gLibraryLighting.candles[0];
                    style.emissive = 4.0F * candleFlicker(c);
                    style.additive = true;
                }
                if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryCandle)) {
                    const auto& cg = gInteractionConfig.candleGlow;
                    style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear({cg[0], cg[1], cg[2]}), interactionEnvelope());
                    style.emissive += gInteractionConfig.objects[2].emissiveAmount * interactionEnvelope();
                }
                // Draw the remaining 11 candle_light instances from the same loaded model.
                for (const LibraryCandleInstance& extra : libraryExtraCandleInstances) {
                    ModelStyle extraStyle;
                    if (pass == ModelPass::Blend) {
                        extraStyle.emissive = 4.0F * candleFlicker(libraryCandleLightFor(extra.lightIndex));
                        extraStyle.additive = true;
                    }
                    models.draw(model, standModel(model, extra.base, extra.height, glm::radians(extra.yawDegrees)),
                                pass, extraStyle);
                }
            } else if (slots[i].path == "models/antique_chandelier/scene.gltf") {
                if (pass == ModelPass::Blend) {
                    const sanctum::CandleLight& ch = gLibraryExtraCandles[4];
                    const float horrorScale = ch.intensity / 3.2F;
                    style.tint = sanctum::displayToLinear(ch.color);
                    style.emissive = 2.2F * horrorScale * candleFlicker(ch);
                    style.additive = true;
                }
            } else if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTable) &&
                       slots[i].path == "models/wooden_table/scene.gltf") {
                style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear({0.35F, 0.9F, 0.5F}), interactionEnvelope());
            }
            models.draw(model, placement, pass, style);
        }
        return;
    }
    const auto& slots = sanctum::relicRoomModels();
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const sanctum::Model& model = models.relicModels[i];
        if (!slots[i].placed || !model.loaded) continue;
        // The carved ceiling would cover the room in the Top view, which cuts the ceiling away.
        if (slots[i].ceilingFeature && cut.hideCeiling) continue;
        ModelStyle style;
        if (slots[i].ceilingFeature) {
            // Only its clean carved square: the scan's ragged edges are discarded (the cave
            // rock comes down over the cut, CaveCeiling.hpp).
            const sanctum::Vec3 c = sanctum::relicCeilingCenter();
            style.keepBox = {c.x, c.z, sanctum::relicCeilingHalfSize, sanctum::relicCeilingHalfSize};
        }
        if (slots[i].glow > 0.0F) {
            style = {glm::vec3(1.0F), slots[i].glow * gRelicRoomLighting.modelGlow, true};
        }
        const int active = gActiveInteraction;
        const auto id = static_cast<sanctum::InteractionId>(active);
        if (active >= 0 && id == sanctum::InteractionId::RelicAltar &&
            slots[i].path == "models/stone_column/scene_altar.gltf") {
            style.tint = glm::mix(glm::vec3(1.0F), interactionGreen(), interactionEnvelope());
            style.emissive = gInteractionConfig.objects[4].emissiveAmount * interactionEnvelope();
        } else if (active >= 0 && id == sanctum::InteractionId::RelicCircle &&
                   slots[i].path == "models/magic_ring_-_green/scene.gltf") {
            style.tint = glm::mix(glm::vec3(1.0F), interactionGreen(), interactionEnvelope());
            style.emissive = slots[i].glow * gRelicRoomLighting.modelGlow +
                             gInteractionConfig.objects[5].emissiveAmount * interactionEnvelope();
        } else if (active >= 0 && id == sanctum::InteractionId::RelicSpellbook &&
                   slots[i].path == "models/flying_magic_book/scene.gltf") {
            style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear({0.3F, 1.0F, 0.45F}), interactionEnvelope());
            style.emissive = gInteractionConfig.objects[6].emissiveAmount * interactionEnvelope();
        } else if (active >= 0 && id == sanctum::InteractionId::RelicFrame &&
                   slots[i].path == "models/medevial_pillar/scene.gltf") {
            style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear({0.6F, 1.0F, 0.72F}), interactionEnvelope());
            style.emissive = gInteractionConfig.objects[7].emissiveAmount * interactionEnvelope();
        } else if (active >= 0 && id == sanctum::InteractionId::RelicChest &&
                   slots[i].path == "models/treasure_chest/scene.gltf") {
            const float pulse = interactionEnvelope();
            const auto& cg = gInteractionConfig.chestGoldGreen;
            const glm::vec3 glowDisp = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{cg[0], cg[1], cg[2]};
            style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear(glowDisp), 0.65F * pulse);
            style.emissive = gInteractionConfig.objects[8].emissiveAmount * pulse;
            if (models.chestLidNode >= 0) {
                const float lidOpen =
                    glm::radians(gInteractionConfig.objects[8].rotationDegrees) * pulse;
                glm::mat4 lidM = glm::translate(glm::mat4(1.0F), models.chestLidPivot);
                lidM = glm::rotate(lidM, -lidOpen, glm::vec3(1.0F, 0.0F, 0.0F));
                lidM = glm::translate(lidM, -models.chestLidPivot);
                style.animatedNode = models.chestLidNode;
                style.animatedNodeTransform = lidM;
            }
        }
        models.draw(model, placeSlot(model, slots[i]), pass, style);
    }
}

// The window sky and the Library entrance mist.
struct EffectsRenderer {
    GLuint skyProgram{};
    GLuint mistProgram{};
    Mesh quad; // unit quad in XY, facing +Z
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

    // Ends an additive pass (no depth writes, no culling) and restores the default state.
    static void endAdditive() {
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
        endAdditive();
    }
};

EffectsRenderer effects;

// ---------------------------------------------------------------------------
// Location pictures in the Relic Room's four frames
// ---------------------------------------------------------------------------

// The folder the frames' pictures come from: assets/portals in the source tree when the
// build knows it (so dropping or renaming images there shows on the next run, without a
// rebuild), otherwise the copy next to the executable. Only one folder is used, never both.
std::filesystem::path portalPicturesFolder() {
#ifdef SANCTUM_SOURCE_ASSETS_DIR
    const std::filesystem::path source =
        std::filesystem::u8path(SANCTUM_SOURCE_ASSETS_DIR) / sanctum::portalPicturesFolder;
    std::error_code ec;
    if (std::filesystem::is_directory(source, ec)) return source;
#endif
    return std::filesystem::u8path(assetPath(sanctum::portalPicturesFolder));
}

// Dark grey placeholder with "location N" written across it (stb_easy_font, rasterised into
// the pixels), at the opening's aspect ratio so it fills the whole panel.
GLuint locationPlaceholder(int number, float aspect, int& width, int& height) {
    width = 512;
    height = std::clamp(static_cast<int>(std::lround(512.0F / std::max(aspect, 0.05F))), 64, 2048);
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width * height * 3), 46);
    char text[32]{};
    std::snprintf(text, sizeof(text), "location %d", number);
    static char quads[16 * 1024];
    const int quadCount = stb_easy_font_print(0.0F, 0.0F, text, nullptr, quads, sizeof(quads));
    const float textWidth = static_cast<float>(stb_easy_font_width(text));
    const float k = static_cast<float>(width) * 0.8F / std::max(textWidth, 1.0F); // pixels per font unit
    const float x0 = static_cast<float>(width) * 0.1F;
    const float y0 = static_cast<float>(height) * 0.5F - 3.5F * k; // the font is about 7 units tall
    for (int q = 0; q < quadCount; ++q) {
        const auto* v = reinterpret_cast<const float*>(quads + q * 64); // 4 vertices of 16 bytes
        const int ax = static_cast<int>(x0 + v[0] * k);
        const int ay = static_cast<int>(y0 + v[1] * k);
        const int bx = static_cast<int>(x0 + v[8] * k);
        const int by = static_cast<int>(y0 + v[9] * k);
        for (int y = std::max(ay, 0); y < std::min(by, height); ++y) {
            for (int x = std::max(ax, 0); x < std::min(bx, width); ++x) {
                // Text rows run top-down; texture rows bottom-up.
                unsigned char* px = &pixels[static_cast<std::size_t>(((height - 1 - y) * width + x) * 3)];
                px[0] = px[1] = px[2] = 205;
            }
        }
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}

struct PictureRenderer {
    struct Panel {
        GLuint texture{};
        sanctum::PictureCrop crop;
    };

    GLuint program{};
    FrameUniforms frameUniforms;
    GLint uModel{-1}, uImage{-1}, uCrop{-1}, uPanelSize{-1}, uArch{-1}, uNormal{-1};
    GLint uEmissive{-1}, uShimmer{-1}, uTime{-1};
    std::vector<Panel> panels; // one per relicRoomPictures() entry
    float anisotropy{1.0F};    // max anisotropic filtering level (1 = not available)
    // Values of GL_TEXTURE_MAX_ANISOTROPY / GL_MAX_TEXTURE_MAX_ANISOTROPY (same as _EXT).
    static constexpr GLenum kTextureMaxAnisotropy = 0x84FE;
    static constexpr GLenum kMaxTextureMaxAnisotropy = 0x84FF;
    // Panels overlap the frame by this much (sides and top) so no gap shows at the edges;
    // the overlap is hidden behind the frame, which stands in front of the photo.
    static constexpr float overlap = 0.01F;

    void init() {
        program = linkProgram(pictureVertexShader, withLighting(pictureFragmentMain).c_str());
        frameUniforms.cache(program);
        auto loc = [this](const char* name) { return glGetUniformLocation(program, name); };
        uModel = loc("uModel");
        uImage = loc("uImage");
        uCrop = loc("uCrop");
        uPanelSize = loc("uPanelSize");
        uArch = loc("uArch");
        uNormal = loc("uNormal");
        uEmissive = loc("uEmissive");
        uShimmer = loc("uShimmer");
        uTime = loc("uTime");

        const auto& pictures = sanctum::relicRoomPictures();
        // Anisotropic filtering (GL 4.6 core, or the EXT/ARB extension): the largest level.
        GLint extensionCount = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
        for (GLint e = 0; e < extensionCount; ++e) {
            const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(e)));
            if (name && (std::strcmp(name, "GL_EXT_texture_filter_anisotropic") == 0 ||
                         std::strcmp(name, "GL_ARB_texture_filter_anisotropic") == 0)) {
                glGetFloatv(kMaxTextureMaxAnisotropy, &anisotropy);
                anisotropy = std::min(anisotropy, 16.0F);
                break;
            }
        }
        std::printf("Picture textures: trilinear mipmaps, anisotropic filtering %s (x%.0f)\n",
                    anisotropy > 1.0F ? "on" : "not available", std::max(anisotropy, 1.0F));
        const std::filesystem::path folder = portalPicturesFolder();
        const std::vector<std::filesystem::path> images = sanctum::listPortalImages(folder);
        std::printf("Portal pictures: %zu image(s) in %s\n", images.size(), folder.string().c_str());
        for (std::size_t k = 0; k < images.size(); ++k) {
            std::printf("  %zu. %s%s\n", k + 1, images[k].filename().string().c_str(),
                        k < pictures.size() ? "" : "  (not used: only the first 4 are)");
        }
        for (std::size_t i = 0; i < pictures.size(); ++i) {
            const sanctum::LocationPicture& picture = pictures[i];
            Panel panel;
            int w = 0;
            int h = 0;
            if (i < images.size()) {
                // Loaded at most 2048 px on its longest side (larger images are halved).
                panel.texture = sanctum::loadTexture(images[i].string().c_str(), true, true, 2048, &w, &h);
                if (panel.texture == 0) {
                    std::printf("%s: could not load %s\n", picture.name.c_str(), images[i].filename().string().c_str());
                }
            }
            if (panel.texture == 0) {
                std::printf("%s: no image in assets/%s, showing the \"location %zu\" placeholder\n",
                            picture.name.c_str(), sanctum::portalPicturesFolder, i + 1);
                panel.texture = locationPlaceholder(static_cast<int>(i + 1), picture.width / picture.height, w, h);
            }
            // Clamp to the edge (no seams from wrapping to the far side), trilinear mipmaps
            // (loadTexture builds them) and anisotropic filtering where the driver has it, so
            // the photos stay sharp when seen at an angle.
            glBindTexture(GL_TEXTURE_2D, panel.texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            if (anisotropy > 1.0F) glTexParameterf(GL_TEXTURE_2D, kTextureMaxAnisotropy, anisotropy);
            panel.crop = sanctum::coverPicture(static_cast<float>(w), static_cast<float>(h), picture.width, picture.height);
            std::printf("%s: image %dx%d covers its %.3f x %.3f m opening, showing %.0f%% x %.0f%% of the image\n",
                        picture.name.c_str(), w, h, picture.width, picture.height, panel.crop.width * 100.0F,
                        panel.crop.height * 100.0F);
            panels.push_back(panel);
        }
    }

    // Lit, fogged panels drawn with the opaque geometry (depth tested, front faces only).
    void draw(const FrameData& frame, const Mesh& quad) {
        applyFrame(program, frameUniforms, frame);
        const sanctum::RelicRoomLighting& l = gRelicRoomLighting;
        glUniform1i(uImage, 0);
        const bool zoomPortal = gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicFrame);
        const float portalPulse = zoomPortal ? interactionEnvelope() : 0.0F;
        glUniform1f(uEmissive, l.pictureEmissive);
        glUniform1f(uShimmer, l.pictureShimmer);
        glUniform1f(uTime, gTime);
        glBindVertexArray(quad.vao);
        glActiveTexture(GL_TEXTURE0);
        const auto& pictures = sanctum::relicRoomPictures();
        for (std::size_t i = 0; i < pictures.size() && i < panels.size(); ++i) {
            const sanctum::LocationPicture& p = pictures[i];
            const glm::vec3 n = glm::normalize(toGlm(p.normal));
            const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0.0F, 1.0F, 0.0F), n)); // the viewer's right
            // The opening's box, grown by the overlap at the sides and top (its bottom stays on
            // the floor), in the photo's plane just behind the frame's front face.
            const float w = p.width + 2.0F * overlap;
            const float h = p.height + overlap;
            const glm::vec3 center = toGlm(p.center) + n * p.frontOffset + glm::vec3(0.0F, 0.5F * overlap, 0.0F);
            const glm::mat4 model(glm::vec4(right * w, 0.0F), glm::vec4(0.0F, h, 0.0F, 0.0F), glm::vec4(n, 0.0F),
                                  glm::vec4(center, 1.0F));
            glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));
            const float zoom = 1.0F + gInteractionConfig.portalZoomAmount * portalPulse;
            glUniform2f(uCrop, panels[i].crop.width / zoom, panels[i].crop.height / zoom);
            glUniform2f(uPanelSize, w, h);
            const float r = 0.5F * p.width;
            glUniform3f(uArch, p.height - r, r + overlap, p.roundTop ? 1.0F : 0.0F);
            glUniform3fv(uNormal, 1, glm::value_ptr(n));
            glBindTexture(GL_TEXTURE_2D, panels[i].texture);
            glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        }
    }
};

PictureRenderer pictures;

// ---------------------------------------------------------------------------
// Victor von Doom: the Library stalker (logic in DoomStalker.hpp, drawing here)
// ---------------------------------------------------------------------------

// All timings, distances and colours are in gDoom.config() (DoomStalkerConfig).
sanctum::DoomStalker gDoom;
// Seconds left of the green scare pulse on the screen vignette (Vignette::draw()).
float gDoomVignettePulse = 0.0F;

// Hook for the sound teammate: the scare sting when Doom lands in view.
void playSting();

// His fixed pose: the right arm raised (upper arm swung forward, forearm bent up) so the halo
// is held up in front of him, and the palm point the halo hangs off. GPU skinning is used only
// for this pose; it is computed once.
struct DoomRig {
    sanctum::Animator animator;
    bool posed{false};
    // Palm (between the wrist and the middle finger's base) in model space, after the pose.
    // Fallback if the bones are missing: the right hand's measured rest position.
    glm::vec3 palm{-1.08F, 2.63F, -0.04F};

    void bind(const sanctum::Model& model, const sanctum::DoomStalkerConfig& c) {
        if (!model.loaded) return;
        if (!model.skinned) {
            std::printf("Doom: no GPU skin, drawn in the rest pose; halo at the hand's rest position\n");
            return;
        }
        animator.bind(model);
        // The bones are Mixamo ("mixamorig:RightHand_042_15"): matched by prefix.
        auto find = [&model](const char* prefix) {
            for (std::size_t i = 0; i < model.nodes.size(); ++i) {
                if (model.nodes[i].name.rfind(prefix, 0) == 0) return static_cast<int>(i);
            }
            return -1;
        };
        const int arm = find("mixamorig:RightArm_");
        const int forearm = find("mixamorig:RightForeArm_");
        const int hand = find("mixamorig:RightHand_");
        const int middle = find("mixamorig:RightHandMiddle1_");
        auto name = [&](int n) { return n >= 0 ? animator.nodeName(n).c_str() : "(missing)"; };
        std::printf("Doom right arm: %s, %s, %s, %s\n", name(arm), name(forearm), name(hand), name(middle));
        if (arm < 0 || forearm < 0 || hand < 0) return;

        const glm::vec3 palmRest =
            middle >= 0 ? (animator.restPosition(hand) + animator.restPosition(middle)) * 0.5F : animator.restPosition(hand);
        // He faces +Z with Y up, so both bends turn about the model's X axis. The signs are
        // picked by trying them: the upper arm must move the hand forward, the forearm up.
        const glm::vec3 lateral(1.0F, 0.0F, 0.0F);
        auto pose = [&](float armSign, float forearmSign) {
            animator.resetPose();
            animator.rotate(arm, animator.rotationAbout(arm, lateral, armSign * c.upperArmRaiseDegrees));
            animator.rotate(forearm, animator.rotationAbout(forearm, lateral, forearmSign * c.forearmBendDegrees));
            animator.update();
            return animator.position(hand);
        };
        const float armSign = pose(1.0F, 0.0F).z >= pose(-1.0F, 0.0F).z ? 1.0F : -1.0F;
        const float forearmSign = pose(armSign, 1.0F).y >= pose(armSign, -1.0F).y ? 1.0F : -1.0F;
        pose(armSign, forearmSign);
        palm = animator.posedPoint(hand, palmRest);
        posed = true;
        const glm::vec3 restHand = animator.restPosition(hand);
        const glm::vec3 handNow = animator.position(hand);
        std::printf("Doom right hand (model units): rest (%.2f, %.2f, %.2f) hanging down, raised to (%.2f, %.2f, %.2f); "
                    "palm (%.2f, %.2f, %.2f)\n",
                    restHand.x, restHand.y, restHand.z, handNow.x, handNow.y, handNow.z, palm.x, palm.y, palm.z);
    }
};

DoomRig doomRig;

// Where he is drawn and where his halo is this frame (set by updateDoom()).
struct DoomFrame {
    glm::mat4 placement{1.0F};
    glm::vec3 halo{};
    float flare{0.0F};     // halo brightness (0 off, 1 normal, more during a teleport burst)
    bool present{false};
    glm::vec3 leftHalo{};  // where the halo was before the last teleport,
    float leftFlare{0.0F}; // flaring and dying out there
};
DoomFrame gDoomFrame;
float gDoomBurst = 0.0F; // seconds left of the teleport burst
std::size_t gDoomTarget = 0; // his entry in the Library's E registry

glm::vec3 interactionPoint(sanctum::InteractionId id) {
    switch (id) {
    case sanctum::InteractionId::LibraryBooks: return toGlm(sanctum::libraryBookSetCenter()) + glm::vec3(0.0F, 0.12F, 0.0F);
    case sanctum::InteractionId::LibraryTorch: return toGlm(sanctum::libraryTorchFlame());
    case sanctum::InteractionId::LibraryCandle: return toGlm(sanctum::libraryTableCandleBase()) + glm::vec3(0.0F, 0.14F, 0.0F);
    case sanctum::InteractionId::LibraryTable: return {0.0F, sanctum::libraryTableHeight * 0.5F, sanctum::libraryDeskZ()};
    case sanctum::InteractionId::RelicAltar: return {0.0F, 0.90F, 0.0F};
    case sanctum::InteractionId::RelicCircle: return {0.0F, 0.05F, 0.0F};
    case sanctum::InteractionId::RelicSpellbook: return {-6.0F, 1.3F, 9.0F};
    case sanctum::InteractionId::RelicFrame: return {-10.226F, 2.0F, -7.0275F};
    case sanctum::InteractionId::RelicChest: {
        const Vec3 p = sanctum::relicChestPosition();
        return {p.x, p.y + 0.35F, p.z};
    }
    case sanctum::InteractionId::Count: break;
    }
    return {};
}

CameraFrame interactionPresetCamera(sanctum::InteractionId id, float aspect) {
    const auto& preset = gInteractionConfig.objects[static_cast<std::size_t>(id)].camera;
    const glm::vec3 target = interactionPoint(id) + glm::vec3(preset.lookAtOffset[0], preset.lookAtOffset[1], preset.lookAtOffset[2]);
    glm::vec3 direction(preset.eyeDirection[0], preset.eyeDirection[1], preset.eyeDirection[2]);
    direction = glm::normalize(direction);
    CameraFrame camera;
    const float distance = preset.distance(aspect);
    camera.eye = {target.x + direction.x * distance,
                  target.y + direction.y * distance,
                  target.z + direction.z * distance};
    camera.target = {target.x, target.y, target.z};
    camera.up = glm::length(glm::cross(direction, glm::vec3(0.0F, 1.0F, 0.0F))) < 0.05F
                    ? Vec3{0.0F, 0.0F, -1.0F} : Vec3{0.0F, 1.0F, 0.0F};
    camera.orthographic = false;
    camera.verticalFieldOfViewDegrees = preset.verticalFovDegrees;
    return camera;
}

CameraFrame blendCamera(const CameraFrame& from, const CameraFrame& to, float amount) {
    const float u = std::clamp(amount, 0.0F, 1.0F);
    const float eased = u * u * (3.0F - 2.0F * u);
    CameraFrame result = to;
    const glm::vec3 eye = toGlm(from.eye) + (toGlm(to.eye) - toGlm(from.eye)) * eased;
    const glm::vec3 target = toGlm(from.target) + (toGlm(to.target) - toGlm(from.target)) * eased;
    const glm::vec3 up = glm::normalize(toGlm(from.up) + (toGlm(to.up) - toGlm(from.up)) * eased);
    result.eye = {eye.x, eye.y, eye.z};
    result.target = {target.x, target.y, target.z};
    result.up = {up.x, up.y, up.z};
    result.verticalFieldOfViewDegrees = from.verticalFieldOfViewDegrees +
                                        (to.verticalFieldOfViewDegrees - from.verticalFieldOfViewDegrees) * eased;
    return result;
}

void startInteraction(sanctum::InteractionId id) {
    const auto n = static_cast<int>(id);
    const glm::vec3 player = toGlm(navigation.playerPosition());
    navigation.setCameraShake({}, 0.0F);
    gInteractionSavedView = navigation.view();
    gInteractionSavedPerspective = navigation.perspectiveStyle();
    gInteractionStartCamera = navigation.camera(gAspect);
    gInteractionPresetCamera = interactionPresetCamera(id, gAspect);
    navigation.setCameraOverride(gInteractionStartCamera);
    gActiveInteraction = n;
    gInteractionElapsed = 0.0F;
    gInteractionPlayerPosition = player;
}

// One registry per scene; the closest valid target in the active scene wins.
struct Interactions {
    sanctum::InteractableRegistry relicTargets;
    sanctum::InteractableRegistry libraryTargets;

    sanctum::Interactable target(sanctum::InteractionId id, const char* name) {
        const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(id)];
        const glm::vec3 p = interactionPoint(id);
        return {name, {p.x, p.y, p.z}, cfg.range, cfg.angleDegrees, [id] { startInteraction(id); }};
    }

    void init() {
        // Doom: moved and switched on and off by updateDoom(); E makes him teleport.
        const sanctum::DoomStalkerConfig& c = gDoom.config();
        gDoomTarget = libraryTargets.items().size();
        libraryTargets.add({"Victor von Doom", {}, c.interactDistance, c.interactAngleDegrees, [] {
                                std::printf("[Interact] Victor von Doom\n");
                                std::fflush(stdout);
                                gDoom.requestTeleport();
                            },
                            false});
        libraryTargets.add(target(sanctum::InteractionId::LibraryBooks, "Magic book set"));
        libraryTargets.add(target(sanctum::InteractionId::LibraryTorch, "Wall torch"));
        libraryTargets.add(target(sanctum::InteractionId::LibraryCandle, "Table candle"));
        libraryTargets.add(target(sanctum::InteractionId::LibraryTable, "Wooden reading table"));
        relicTargets.add(target(sanctum::InteractionId::RelicAltar, "Stone column altar and relic"));
        relicTargets.add(target(sanctum::InteractionId::RelicCircle, "Spell circle"));
        relicTargets.add(target(sanctum::InteractionId::RelicSpellbook, "Flying spellbook"));
        relicTargets.add(target(sanctum::InteractionId::RelicFrame, "Pillar portal frame"));
        relicTargets.add(target(sanctum::InteractionId::RelicChest, "Treasure chest"));
    }

    [[nodiscard]] const sanctum::InteractableRegistry& targets() const {
        return navigation.scene() == SceneId::RelicRoom ? relicTargets : libraryTargets;
    }
};

Interactions interactions;

void cancelInteraction() {
    if (gActiveInteraction < 0 && !navigation.hasCameraOverride()) return;
    navigation.setCameraOverride(std::nullopt);
    if (gInteractionSavedView != ViewMode::Perspective) navigation.selectView(gInteractionSavedView);
    else if (gInteractionSavedPerspective == sanctum::PerspectiveStyle::FirstPerson) navigation.activateView(ViewMode::Perspective);
    gActiveInteraction = -1;
    gInteractionElapsed = 0.0F;
}

void updateInteraction(float deltaSeconds) {
    if (gActiveInteraction < 0) return;
    gInteractionElapsed += deltaSeconds;
    const auto& cfg = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    const float enter = cfg.camera.transitionSeconds;
    const float animationEnd = enter + cfg.duration;
    const float interactionEnd = animationEnd + cfg.camera.returnSeconds;
    CameraFrame preset = gInteractionPresetCamera;
    const glm::vec3 bookOffset = relicSpellbookFlightOffset();
    const glm::vec3 presetEye = toGlm(preset.eye) + bookOffset;
    const glm::vec3 presetTarget = toGlm(preset.target) + bookOffset;
    preset.eye = {presetEye.x, presetEye.y, presetEye.z};
    preset.target = {presetTarget.x, presetTarget.y, presetTarget.z};
    if (gInteractionElapsed < enter) {
        navigation.setCameraOverride(blendCamera(gInteractionStartCamera, preset, gInteractionElapsed / std::max(enter, 0.01F)));
    } else if (gInteractionElapsed < animationEnd) {
        navigation.setCameraOverride(preset);
    } else if (gInteractionElapsed < interactionEnd) {
        if (gInteractionElapsed - deltaSeconds < animationEnd) {
            // Read the live navigation camera for the player's current position and view.
            navigation.setCameraOverride(std::nullopt);
            gInteractionReturnCamera = navigation.camera(gAspect);
            navigation.setCameraOverride(preset);
        }
        navigation.setCameraOverride(blendCamera(preset, gInteractionReturnCamera,
            (gInteractionElapsed - animationEnd) / std::max(cfg.camera.returnSeconds, 0.01F)));
    } else {
        navigation.setCameraOverride(std::nullopt);
        if (gInteractionSavedView != ViewMode::Perspective) navigation.selectView(gInteractionSavedView);
        else if (gInteractionSavedPerspective == sanctum::PerspectiveStyle::FirstPerson) navigation.activateView(ViewMode::Perspective);
        gActiveInteraction = -1;
        gInteractionElapsed = 0.0F;
    }
}

void updateRoomEffects(float deltaSeconds) {
    gHorrorTime += deltaSeconds;
    gLibraryLighting = gOriginalLibraryLighting;
    gRelicRoomLighting = gOriginalRelicRoomLighting;
    gDoom.config() = gOriginalDoomConfig;
    gStorm.config() = gOriginalStormConfig;

    const auto& warmValues = gInteractionConfig.candleWarm;
    const auto& blueValues = gInteractionConfig.candleMoonBlue;
    const glm::vec3 warm{warmValues[0], warmValues[1], warmValues[2]};
    const glm::vec3 paleBlue{blueValues[0], blueValues[1], blueValues[2]};
    const glm::vec3 selected = gLightPalette == 0 ? warm : paleBlue;
    for (auto& candle : gLibraryLighting.candles) candle.color = selected;
    for (auto& candle : gLibraryExtraCandles) {
        candle.color = selected;
        candle.intensity = 2.0F;
    }
    gLibraryExtraCandles[0].intensity = 2.2F;
    gLibraryExtraCandles[4].intensity = 3.2F;
    for (auto& candle : gRelicRoomLighting.candles) candle.color = selected;

    const float drift = 0.12F * std::sin(gTime * 0.35F);
    gLibraryLighting.moon.intensity *= 1.0F + drift;
    gRelicRoomLighting.moon.intensity *= 1.0F + drift;
    const float sweep = std::sin(gTime * 0.22F);
    gLibraryLighting.spot.target.x += 0.16F * sweep;
    gLibraryLighting.spot.position.x += 0.16F * sweep;
    gLibraryLighting.spot.intensity *= 1.0F + 0.10F * std::sin(gTime * 0.65F);
    gRelicRoomLighting.spot.innerDegrees = 10.0F + 1.5F * std::sin(gTime * 0.6F);
    gRelicRoomLighting.spot.outerDegrees = 16.0F + 1.8F * std::sin(gTime * 0.6F);
    gRelicRoomLighting.spot.intensity *= 1.0F + 0.08F * std::sin(gTime * 0.5F);

    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTorch)) {
        gLibraryLighting.candles[3].intensity *= std::clamp(torchInteractionLight(), 0.0F, 1.5F);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryCandle)) {
        gLibraryLighting.candles[0].intensity *= 1.0F + gInteractionConfig.candleLightBoost * interactionEnvelope();
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTable)) {
        const float p = interactionEnvelope();
        gLibraryLighting.spot.color = glm::mix(gOriginalLibraryLighting.spot.color,
                                               interactionGreenDisplay(), p);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicAltar)) {
        const float p = interactionEnvelope();
        gRelicRoomLighting.spot.innerDegrees = glm::mix(gOriginalRelicRoomLighting.spot.innerDegrees, gInteractionConfig.relicSpotInnerDegrees, p);
        gRelicRoomLighting.spot.outerDegrees = glm::mix(gOriginalRelicRoomLighting.spot.outerDegrees, gInteractionConfig.relicSpotOuterDegrees, p);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicFrame)) {
        gRelicRoomLighting.pictureEmissive = gOriginalRelicRoomLighting.pictureEmissive + gInteractionConfig.portalEmissiveBoost * interactionEnvelope();
        gRelicRoomLighting.pictureShimmer = gOriginalRelicRoomLighting.pictureShimmer + gInteractionConfig.portalUvTranslation * interactionEnvelope();
    }

    if (gHorrorEnabled) {
        const float flicker = 1.0F - gHorrorConfig.flickerAmount *
            (0.5F + 0.5F * std::sin(glm::two_pi<float>() * gHorrorConfig.flickerHz * gHorrorTime));
        gLibraryLighting.ambient *= gHorrorConfig.ambientScale * flicker;
        gRelicRoomLighting.ambient *= gHorrorConfig.ambientScale * flicker;
        gLibraryLighting.fogDensity *= gHorrorConfig.fogDensityScale;
        gRelicRoomLighting.fogDensity *= gHorrorConfig.fogDensityScale;
        for (auto& candle : gLibraryLighting.candles) candle.intensity *= gHorrorConfig.candleIntensityScale * flicker;
        for (auto& candle : gLibraryExtraCandles) candle.intensity *= gHorrorConfig.candleIntensityScale * flicker;
        for (auto& candle : gRelicRoomLighting.candles) candle.intensity *= gHorrorConfig.candleIntensityScale * flicker;
        gLibraryLighting.moon.intensity *= flicker;
        gRelicRoomLighting.moon.intensity *= flicker;
        gLibraryLighting.spot.intensity *= flicker;
        gRelicRoomLighting.spot.intensity *= flicker;
        gRelicRoomLighting.pictureEmissive *= flicker;
        gDoom.config().stayDuration = gHorrorConfig.doomStaySeconds;
        gStorm.config().enabled = true;
        gStorm.config().strikeMinSeconds = gHorrorConfig.stormMinSeconds;
        gStorm.config().strikeMaxSeconds = gHorrorConfig.stormMaxSeconds;
        if (gActiveInteraction < 0 && !navigation.hasCameraOverride()) {
            const float t = glm::two_pi<float>() * gHorrorConfig.cameraShakeHz * gHorrorTime;
            navigation.setCameraShake({gHorrorConfig.cameraShakeMeters * std::sin(t),
                                       gHorrorConfig.cameraShakeMeters * 0.55F * std::sin(t * 1.37F),
                                       gHorrorConfig.cameraShakeMeters * std::cos(t * 0.83F)},
                                      gHorrorConfig.cameraRollRadians * std::sin(t * 0.7F));
        } else {
            navigation.setCameraShake({}, 0.0F);
        }
    } else {
        navigation.setCameraShake({}, 0.0F);
    }
}

// The player's view for the stalker: the camera in the perspective views; in the fixed views
// (Top / Front / Side look from far outside) the player's own eyes and facing.
sanctum::DoomView doomView() {
    if (navigation.view() == ViewMode::Perspective) {
        const CameraFrame cam = navigation.camera(gAspect);
        const glm::vec3 eye = toGlm(cam.eye);
        const glm::vec3 forward = glm::normalize(toGlm(cam.target) - eye);
        return {cam.eye, {forward.x, forward.y, forward.z}};
    }
    const Vec3 p = navigation.playerPosition();
    const float yaw = navigation.playerYawRadians();
    return {{p.x, p.y + 1.7F, p.z}, {-std::sin(yaw), 0.0F, -std::cos(yaw)}};
}

void printDoomSpawns() {
    const sanctum::SceneLayout& library = NavigationController::layoutFor(SceneId::Library);
    std::printf("Doom spawn points (x, floor y, z; facing; distance from the Library spawn):\n");
    const auto& spawns = sanctum::libraryDoomSpawns();
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const sanctum::DoomSpawn& d = spawns[i];
        std::printf("  %zu %-30s (%6.2f, %.3f, %6.2f)  yaw %5.0f deg  %5.2f m\n", i, d.name, d.position.x,
                    d.position.y, d.position.z, glm::degrees(d.yawRadians),
                    sanctum::horizontalDistance(library.spawnPosition, d.position));
    }
}

// Doom's 3D voice lines, 2D ticking clock, and gameplay SFX (AudioSystem.hpp, miniaudio).
sanctum::AudioSystem gAudioSystem;
sanctum::AudioSfxConfig gAudioSfxConfig;

void playSting() { gAudioSystem.playSting(gDoom.config().clockVolume); }

Vec3 doomVoicePosition() {
    const Vec3 at = gDoom.position();
    return {at.x, at.y + gDoom.config().chestHeight, at.z};
}

// The lightning strike that carries a teleport (or the F9 debug key).
void strikeNow() {
    const sanctum::DoomView view = doomView();
    gStorm.strike(view.eye, view.forward);
}

void initDoom() {
    gDoom.onWantsTeleport = [] {
        gAudioSystem.stopDoomAudio(gDoom.config().audioFadeSeconds);
        strikeNow();
    };
    gDoom.onTeleport = [](int from, int to) {
        const sanctum::DoomSpawn& d = sanctum::libraryDoomSpawns()[static_cast<std::size_t>(to)];
        std::printf("[Doom] teleports from point %d to point %d (%s), %.1f m away\n", from, to, d.name,
                    sanctum::horizontalDistance(navigation.playerPosition(), d.position));
        std::fflush(stdout);
        // The burst where he was: the halo as it was drawn last frame.
        gDoomFrame.leftHalo = gDoomFrame.halo;
        gDoomBurst = gDoom.config().burstSeconds;
    };
    gDoom.onAppear = [](int point) {
        const sanctum::DoomStalkerConfig& c = gDoom.config();
        const float quoteSeconds = gAudioSystem.startDoomAppearance(
            doomVoicePosition(), c.voiceVolume, c.clockVolume, c.voiceMinDistance, c.voiceMaxDistance);
        gDoom.extendStayForAudio(quoteSeconds);
        static bool firstAppearanceLogged = false;
        if (!firstAppearanceLogged) {
            firstAppearanceLogged = true;
            const sanctum::DoomSpawn& d = sanctum::libraryDoomSpawns()[static_cast<std::size_t>(point)];
            std::printf("[Doom] appeared at point %d (%s), %.1f m away\n", point, d.name,
                        sanctum::horizontalDistance(navigation.playerPosition(), d.position));
            std::fflush(stdout);
        }
    };
    gDoom.onSeen = [](int point) {
        std::printf("[Scare] Doom seen at point %d\n", point);
        std::fflush(stdout);
        gDoomVignettePulse = gDoom.config().vignetteSeconds;
        playSting();
    };
    // He moves while the first flash of a strike is lit (only if he asked to).
    gStorm.onFirstFlash = [] { gDoom.commitTeleport(navigation.playerPosition(), doomView()); };
    gStorm.onThunder = [](float delaySeconds) { playThunder(delaySeconds); };
    doomRig.bind(models.doom, gDoom.config());
    printDoomSpawns();
}

// Runs the storm and the stalker (Library only) and works out this frame's Doom drawing.
void updateDoom(float deltaSeconds) {
    static SceneId lastScene = SceneId::Library;
    const bool inLibrary = navigation.scene() == SceneId::Library && !navigation.inPortalWorld();
    if (navigation.scene() != lastScene) {
        gStorm.stop(); // leaving or entering the Library: no half-finished strike or teleport
        gDoom.cancelTeleport();
        gDoomBurst = 0.0F;
        gAudioSystem.stopDoomAudio(0.0F);
        if (navigation.scene() == SceneId::Library && gDoom.enabled()) {
            gDoom.setEnabled(true);
        }
        lastScene = navigation.scene();
    }
    gDoomVignettePulse = std::max(gDoomVignettePulse - deltaSeconds, 0.0F);
    gDoomBurst = std::max(gDoomBurst - deltaSeconds, 0.0F);
    const sanctum::DoomView view = doomView();
    if (inLibrary) {
        gStorm.setViewer(view.eye, view.forward);
        gStorm.update(deltaSeconds);
        gDoom.update(deltaSeconds, navigation.playerPosition(), view);
    }
    gStormAudio.update(gStorm.config().enabled ? gStorm.config().rainVolume : 0.0F, inLibrary);
    const sanctum::DoomStalkerConfig& c = gDoom.config();
    const bool present = inLibrary && gDoom.present();
    gAudioSystem.update(deltaSeconds, view.eye, view.forward, doomVoicePosition(), present,
                        c.voiceVolume, c.clockVolume);
    const Vec3 at = gDoom.position();

    // Collision and E move with him.
    navigation.setMovingObstacle(present ? std::optional<sanctum::BlockedCircle>({at, c.blockRadius}) : std::nullopt,
                                 SceneId::Library);
    interactions.libraryTargets.place(gDoomTarget, at, present);

    // Placement (he faces +Z in the model: yaw + pi turns that into the stalker's facing),
    // then the halo above and in front of his palm.
    const float burst = (present && c.burstSeconds > 0.0F) ? gDoomBurst / c.burstSeconds : 0.0F; // 1 .. 0
    gDoomFrame.present = present;
    gDoomFrame.flare = present ? 1.0F + (c.burstFlare - 1.0F) * burst : 0.0F;
    gDoomFrame.leftFlare = c.burstFlare * burst;
    const float yaw = gDoom.yawRadians();
    gDoomFrame.placement = models.doom.loaded ? standModel(models.doom, toGlm(at), c.height, yaw + pi) : glm::mat4(1.0F);
    const glm::vec3 forward(-std::sin(yaw), 0.0F, -std::cos(yaw));
    gDoomFrame.halo = glm::vec3(gDoomFrame.placement * glm::vec4(doomRig.palm, 1.0F)) +
                      glm::vec3(0.0F, c.haloAbovePalm, 0.0F) + forward * c.haloInFrontOfPalm;

    const float flicker = 1.0F + c.lightFlicker * (0.6F * std::sin(17.0F * gTime) + 0.4F * std::sin(31.0F * gTime + 1.1F));
    const glm::vec3 color = sanctum::displayToLinear(glm::vec3(c.haloColor[0], c.haloColor[1], c.haloColor[2]));
    gDoomHaloLight.position = gDoomFrame.halo;
    gDoomHaloLight.color = present ? color * c.lightIntensity * flicker : glm::vec3(0.0F);
    gDoomHaloLight.attenuation = {c.lightAttenuation[0], c.lightAttenuation[1], c.lightAttenuation[2]};
    const std::array<glm::vec3, 2> burstAt{gDoomFrame.leftHalo, gDoomFrame.halo};
    for (std::size_t i = 0; i < gDoomBurstLights.size(); ++i) {
        gDoomBurstLights[i] = {burstAt[i], color * c.burstLightIntensity * burst,
                               {c.burstAttenuation[0], c.burstAttenuation[1], c.burstAttenuation[2]}};
    }
}

void setHorrorEnabled(bool enabled) {
    if (gHorrorEnabled == enabled) return;
    if (enabled) {
        gHorrorTime = 0.0F;
        if (!gDoom.enabled()) gDoom.setEnabled(true);
    }
    gHorrorEnabled = enabled;
    if (!enabled) {
        gDoom.setEnabled(false);
        gAudioSystem.stopDoomAudio(0.0F);
        gDoomBurst = 0.0F;
        gDoomVignettePulse = 0.0F;
        gStorm.stop();
        gLibraryLighting = gOriginalLibraryLighting;
        gRelicRoomLighting = gOriginalRelicRoomLighting;
        gDoom.config() = gOriginalDoomConfig;
        gStorm.config() = gOriginalStormConfig;
        navigation.setCameraShake({}, 0.0F);
        gHorrorTime = 0.0F;
        std::printf("[Horror] off; Doom, storm and lighting restored\n");
    } else {
        std::printf("[Horror] on (Doom stalker mode)\n");
    }
    std::fflush(stdout);
}

// Doom and the solid halo sphere in his hand. Leaves the static model program bound.
void drawDoom(const FrameData& frame) {
    if (!gDoomFrame.present) return;
    const sanctum::DoomStalkerConfig& c = gDoom.config();
    if (models.doom.loaded) {
        if (doomRig.posed) {
            models.beginSkinned(frame, doomRig.animator.boneMatrices(), doomRig.animator.boneCount());
            models.draw(models.doom, gDoomFrame.placement, ModelPass::Opaque);
            models.endSkinned();
        } else {
            models.begin(frame);
            models.draw(models.doom, gDoomFrame.placement, ModelPass::Opaque);
        }
    }
    const glm::vec3 halo(c.haloColor[0], c.haloColor[1], c.haloColor[2]);
    renderer.begin(frame);
    renderer.ball(gDoomFrame.halo, c.haloRadius,
                  {sanctum::displayToLinear(halo), 0.3F, c.haloEmissive * gDoomFrame.flare});
    models.begin(frame);
}

// The halo's additive glow quad, turned to face the camera, pulsing and slowly rotating.
struct DoomGlow {
    GLuint program{};
    GLint uCenter{-1}, uRight{-1}, uUp{-1}, uView{-1}, uProj{-1}, uColor{-1}, uIntensity{-1}, uExposure{-1};

    void init() {
        program = linkProgram(glowVertexShader, glowFragmentShader);
        auto loc = [this](const char* name) { return glGetUniformLocation(program, name); };
        uCenter = loc("uCenter");
        uRight = loc("uRight");
        uUp = loc("uUp");
        uView = loc("uView");
        uProj = loc("uProj");
        uColor = loc("uColor");
        uIntensity = loc("uIntensity");
        uExposure = loc("uExposure");
    }

    // The glow in his hand and, during a teleport burst, the one dying where he was. Flaring
    // glows grow as well as brighten.
    void draw(const FrameData& frame, const Mesh& quad) const {
        drawAt(frame, quad, gDoomFrame.halo, gDoomFrame.flare);
        drawAt(frame, quad, gDoomFrame.leftHalo, gDoomFrame.leftFlare);
    }

    void drawQuad(const FrameData& frame, const Mesh& quad, glm::vec3 center, glm::vec3 linearColor,
                  float size, float spin, float intensity) const {
        if (intensity <= 0.0F || size <= 0.0F) return;
        // Camera right and up are the first two rows of the view matrix.
        const glm::vec3 right(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
        const glm::vec3 up(frame.view[0][1], frame.view[1][1], frame.view[2][1]);
        const glm::vec3 r = (std::cos(spin) * right + std::sin(spin) * up) * size;
        const glm::vec3 u = (-std::sin(spin) * right + std::cos(spin) * up) * size;
        glUseProgram(program);
        glUniform3fv(uCenter, 1, glm::value_ptr(center));
        glUniform3fv(uRight, 1, glm::value_ptr(r));
        glUniform3fv(uUp, 1, glm::value_ptr(u));
        glUniformMatrix4fv(uView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(uProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform3fv(uColor, 1, glm::value_ptr(linearColor));
        glUniform1f(uIntensity, intensity);
        glUniform1f(uExposure, gExposure);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glBindVertexArray(quad.vao);
        glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        EffectsRenderer::endAdditive();
    }

    void drawAt(const FrameData& frame, const Mesh& quad, glm::vec3 center, float flare) const {
        if (flare <= 0.0F) return;
        const sanctum::DoomStalkerConfig& c = gDoom.config();
        const float spin = glm::radians(c.glowSpinDegreesPerSecond) * gTime;
        const float size = c.glowSize * (1.0F + c.pulseAmount * std::sin(glm::two_pi<float>() * c.pulseHz * gTime)) *
                           (flare <= 1.0F ? flare : 1.0F + 0.8F * (flare - 1.0F));
        const glm::vec3 linearColor = sanctum::displayToLinear(glm::vec3(c.haloColor[0], c.haloColor[1], c.haloColor[2]));
        drawQuad(frame, quad, center, linearColor, size, spin, c.glowIntensity * flare);
    }
};

DoomGlow doomGlow;

void drawRelicChestGlow(const FrameData& frame) {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::RelicChest)) return;
    const float pulse = interactionEnvelope();
    if (pulse <= 0.001F) return;
    const auto& cg = gInteractionConfig.chestGoldGreen;
    const glm::vec3 disp = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{cg[0], cg[1], cg[2]};
    const sanctum::Vec3 p = sanctum::relicChestPosition();
    const glm::vec3 center{p.x, 0.36F + gInteractionConfig.chestGlowRise * pulse, p.z};
    doomGlow.drawQuad(frame, effects.quad, center, sanctum::displayToLinear(disp),
                      0.55F * (0.4F + 0.6F * pulse), 0.6F * gTime, 1.35F * pulse);
}

// What is outside the Library windows: faint rain behind every opening and, during a flash,
// the sky lighting up and a jagged bolt (StormSystem builds its shape). Additive, depth tested.
struct StormRenderer {
    GLuint rainProgram{};
    GLuint boltProgram{};
    GLuint boltVao{};
    GLuint boltVbo{};
    GLint rModel{-1}, rView{-1}, rProj{-1}, rSize{-1}, rColor{-1}, rAlpha{-1}, rSky{-1}, rFall{-1}, rExposure{-1};
    GLint bView{-1}, bProj{-1}, bColor{-1}, bCore{-1}, bFlash{-1};
    std::vector<float> vertices; // x, y, z, across (-1..1), brightness

    void init() {
        rainProgram = linkProgram(rainVertexShader, rainFragmentShader);
        auto rain = [this](const char* name) { return glGetUniformLocation(rainProgram, name); };
        rModel = rain("uModel");
        rView = rain("uView");
        rProj = rain("uProj");
        rSize = rain("uSize");
        rColor = rain("uColor");
        rAlpha = rain("uAlpha");
        rSky = rain("uSky");
        rFall = rain("uFall");
        rExposure = rain("uExposure");
        boltProgram = linkProgram(boltVertexShader, boltFragmentShader);
        bView = glGetUniformLocation(boltProgram, "uView");
        bProj = glGetUniformLocation(boltProgram, "uProj");
        bColor = glGetUniformLocation(boltProgram, "uColor");
        bCore = glGetUniformLocation(boltProgram, "uCore");
        bFlash = glGetUniformLocation(boltProgram, "uFlash");
        glGenVertexArrays(1, &boltVao);
        glGenBuffers(1, &boltVbo);
        glBindVertexArray(boltVao);
        glBindBuffer(GL_ARRAY_BUFFER, boltVbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(1);
        glBindVertexArray(0);
        vertices.reserve(160 * 6 * 5);
    }

    void draw(const FrameData& frame, const Mesh& quad) {
        const sanctum::StormConfig& c = gStorm.config();
        const float flash = gStorm.flash();
        if (!c.enabled && flash <= 0.0F) return;
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);

        // One quad just behind each opening.
        glUseProgram(rainProgram);
        glUniformMatrix4fv(rView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(rProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform3fv(rColor, 1, glm::value_ptr(stormColor(c.windowColor)));
        glUniform1f(rAlpha, glm::mix(c.rainAlpha, c.rainFlashAlpha, flash));
        glUniform1f(rSky, flash);
        glUniform1f(rFall, c.rainSpeed * gTime);
        glUniform1f(rExposure, gExposure);
        glBindVertexArray(quad.vao);
        for (const sanctum::StormWindow& w : sanctum::libraryStormWindows()) {
            const glm::vec3 out = toGlm(w.outward);
            const glm::vec3 right = glm::cross(glm::vec3(0.0F, 1.0F, 0.0F), -out);
            const glm::vec2 size(2.0F * w.halfWidth, 2.0F * w.halfHeight);
            const glm::mat4 model(glm::vec4(right * size.x, 0.0F), glm::vec4(0.0F, size.y, 0.0F, 0.0F),
                                  glm::vec4(-out, 0.0F), glm::vec4(toGlm(w.center) + out * 0.15F, 1.0F));
            glUniformMatrix4fv(rModel, 1, GL_FALSE, glm::value_ptr(model));
            glUniform2fv(rSize, 1, glm::value_ptr(size));
            glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        }

        // The bolt: one camera-facing quad per segment, only while the flash is lit.
        if (flash > 0.0F) {
            vertices.clear();
            for (const sanctum::BoltSegment& s : gStorm.bolt()) {
                const glm::vec3 a = toGlm(s.from);
                const glm::vec3 b = toGlm(s.to);
                glm::vec3 side = glm::cross(b - a, frame.camPos - a);
                const float length = glm::length(side);
                if (length < 1e-5F) continue;
                side *= 0.5F * c.boltWidth * s.width / length;
                auto push = [this, &s](glm::vec3 p, float across) {
                    vertices.insert(vertices.end(), {p.x, p.y, p.z, across, s.brightness});
                };
                push(a - side, -1.0F);
                push(b - side, -1.0F);
                push(b + side, 1.0F);
                push(a - side, -1.0F);
                push(b + side, 1.0F);
                push(a + side, 1.0F);
            }
            glUseProgram(boltProgram);
            glUniformMatrix4fv(bView, 1, GL_FALSE, glm::value_ptr(frame.view));
            glUniformMatrix4fv(bProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
            glUniform3fv(bColor, 1, glm::value_ptr(stormColor(c.boltColor)));
            glUniform3fv(bCore, 1, glm::value_ptr(stormColor(c.boltCoreColor)));
            glUniform1f(bFlash, flash);
            glBindVertexArray(boltVao);
            glBindBuffer(GL_ARRAY_BUFFER, boltVbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(),
                         GL_STREAM_DRAW);
            // Overlapping segment ends take the brighter value instead of adding up into beads.
            glBlendEquation(GL_MAX);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size() / 5));
            glBlendEquation(GL_FUNC_ADD);
        }
        EffectsRenderer::endAdditive();
    }
};

StormRenderer storm;

// The screen vignette (DoomStalkerConfig::vignetteStrength, always on), the green scare pulse
// and the fainter green flash of a lightning strike (StormConfig::vignetteStrength).
struct Vignette {
    GLuint program{};
    GLint uStrength{-1}, uInner{-1}, uPulseColor{-1};

    void init() {
        program = linkProgram(vignetteVertexShader, vignetteFragmentShader);
        uStrength = glGetUniformLocation(program, "uStrength");
        uInner = glGetUniformLocation(program, "uInner");
        uPulseColor = glGetUniformLocation(program, "uPulseColor");
    }

    void draw(const Mesh& quad) const {
        const sanctum::DoomStalkerConfig& c = gDoom.config();
        // Pulse envelope: rises over the first third of vignetteSeconds, then fades out.
        float pulse = 0.0F;
        if (gDoomVignettePulse > 0.0F && c.vignetteSeconds > 0.0F) {
            const float t = 1.0F - gDoomVignettePulse / c.vignetteSeconds; // 0 .. 1
            pulse = t < 0.33F ? t / 0.33F : (1.0F - t) / 0.67F;
        }
        const sanctum::StormConfig& storm = gStorm.config();
        const float flash = navigation.scene() == SceneId::Library ? gStorm.flash() : 0.0F;
        if (c.vignetteStrength <= 0.0F && pulse <= 0.0F && flash <= 0.0F) return;
        const glm::vec3 green = glm::vec3(c.vignetteColor[0], c.vignetteColor[1], c.vignetteColor[2]) *
                                    (c.vignettePulseStrength * pulse) +
                                stormColor(storm.vignetteColor) * (storm.vignetteStrength * flash);
        glUseProgram(program);
        glUniform1f(uStrength, std::clamp(c.vignetteStrength, 0.0F, 1.0F));
        glUniform1f(uInner, c.vignetteInner);
        glUniform3fv(uPulseColor, 1, glm::value_ptr(green));
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // premultiplied: dst * (1 - a) + green
        glDisable(GL_CULL_FACE);
        glBindVertexArray(quad.vao);
        glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
    }
};

Vignette vignette;

// ---------------------------------------------------------------------------
// E interaction
// ---------------------------------------------------------------------------


void onInteractKey() {
    if (navigation.hasCameraOverride()) return;
    if (interactions.targets().interact(navigation.playerPosition(), navigation.playerYawRadians())) {
        gAudioSystem.playInteract(gAudioSfxConfig.interactVolume);
    }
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
            // Scene switches teleport the player: not walking.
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
        hud.outline(bounds, Color{0.24F, 0.24F, 0.26F, 1.0F});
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
    hud.text(title, right - HudRenderer::textWidth(title, 3.0F), 14.0F, Color{0.95F, 0.94F, 0.90F, 1.0F}, 3.0F);
    const char* subtitle = "DMET 502 - Project 2";
    hud.text(subtitle, right - HudRenderer::textWidth(subtitle, 1.5F), 44.0F, Color{0.66F, 0.65F, 0.63F, 1.0F}, 1.5F);

    // Room buttons.
    for (const SceneButton& button : sceneButtons(width)) {
        const bool selected = navigation.scene() == button.scene;
        hud.quad(button.bounds.x, button.bounds.y, button.bounds.x + button.bounds.width,
                 button.bounds.y + button.bounds.height,
                 selected ? Color{0.85F, 0.62F, 0.25F, 0.98F} : Color{0.06F, 0.06F, 0.07F, 0.94F});
        hud.outline(button.bounds, selected ? Color{0.95F, 0.76F, 0.38F, 1.0F} : Color{0.24F, 0.24F, 0.26F, 1.0F});
        hud.text(button.label, button.bounds.x + 12.0F, button.bounds.y + 12.0F,
                 Color{0.95F, 0.94F, 0.90F, 1.0F}, 1.6F);
    }

    // View buttons come from the shared ViewOverlay layout.
    GlCanvas canvas;
    viewOverlay.draw(canvas, static_cast<float>(width), navigation.view());

    const char* sceneText =
        navigation.scene() == SceneId::Library
            ? "LIBRARY  |  gothic hall, galleries, bookcases, reading table, magic books"
            : "RELIC ROOM  |  gothic rotunda, four location pictures, cave rock walls, spellbook";
    hud.text(sceneText, 46.0F, 88.0F, Color{0.88F, 0.87F, 0.84F, 1.0F}, 2.0F);

    // Viewport frame and, in first person, a centre crosshair.
    const Rect frame{static_cast<float>(vp.left), static_cast<float>(vp.top),
                     static_cast<float>(vp.width), static_cast<float>(vp.height)};
    hud.outline(frame, Color{0.26F, 0.26F, 0.28F, 1.0F});
    if (navigation.view() == ViewMode::Perspective &&
        navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson) {
        const float cx = frame.x + frame.width * 0.5F;
        const float cy = frame.y + frame.height * 0.5F;
        const Color cross{0.95F, 0.94F, 0.90F, 0.9F};
        hud.quad(cx - 9.0F, cy - 1.0F, cx + 9.0F, cy + 1.0F, cross);
        hud.quad(cx - 1.0F, cy - 9.0F, cx + 1.0F, cy + 9.0F, cross);
    }

    // Interaction prompt for the closest valid target.
    if (!navigation.hasCameraOverride()) {
        const sanctum::InteractableRegistry& targets = interactions.targets();
        const int target = targets.findTarget(navigation.playerPosition(), navigation.playerYawRadians());
        if (target >= 0) {
            char prompt[96]{};
            std::snprintf(prompt, sizeof(prompt), "[E]  %s",
                          targets.items()[static_cast<std::size_t>(target)].name.c_str());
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
    hud.text(mode, 46.0F, h - 96.0F, Color{0.90F, 0.88F, 0.82F, 1.0F}, 2.0F);

    const Vec3 player = navigation.playerPosition();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    char position[160]{};
    std::snprintf(position, sizeof(position),
                  "PLAYER X: %5.1f    Z: %5.1f    WALK BOUNDS: X [%.1f, %.1f]  Z [%.1f, %.1f]",
                  player.x, player.z, layout.walkMinX, layout.walkMaxX, layout.walkMinZ, layout.walkMaxZ);
    hud.text(position, 46.0F, h - 70.0F, Color{0.70F, 0.69F, 0.67F, 1.0F}, 1.5F);
    hud.text("WASD move   |   Arrows or Right-drag look   |   Scroll zoom   |   1-4 / F1-F4 views   |   Tab rooms   |   E interact   |   H horror   |   L lights   |   N reset   |   Esc quit",
             46.0F, h - 48.0F, Color{0.70F, 0.69F, 0.67F, 1.0F}, 1.5F);
    hud.text("Click the view or room buttons. OpenGL 3.3 renderer with Assimp models (assets/models) and textured stone.",
             46.0F, h - 26.0F, Color{0.52F, 0.51F, 0.50F, 1.0F}, 1.5F);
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
    glClearColor(0.02F, 0.02F, 0.025F, 1.0F);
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
    glClearColor(0.02F, 0.02F, 0.025F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(vp.width) / static_cast<float>(vp.height);
    gAspect = aspect;
    const CameraFrame camera = navigation.camera(aspect);
    const sanctum::RoomCutaway cut = navigation.cutaway();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    const bool library = navigation.scene() == SceneId::Library;
    const bool showPlayer = gActiveInteraction < 0 && !(navigation.view() == ViewMode::Perspective &&
                              navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson);

    if (library) {
        // Horror lighting (LibraryLighting.hpp): near-black ambient and fog, four flickering
        // candles, one moon beam, a spotlight on the reading desk, the green entrance light.
        FrameData frame = makeFrame(camera, aspect, libraryLights(), glm::vec3(0.0F), glm::vec3(0.0F));
        applyLibraryLighting(frame, camera.orthographic);
        applyStormLighting(frame);
        // The hall model brings its own floor, walls and vaults: no code-built shell here.
        renderer.begin(frame);
        drawLibrary(cut);
        drawRisingLibraryBook();
        if (showPlayer) drawPlayer(frame);

        // Models: opaque parts first, then see-through parts (window glass) blended on top
        // without writing depth, so they never hide each other.
        models.begin(frame);
        drawRoomModels(true, layout, cut, ModelPass::Opaque);
        drawDoom(frame);
        drawLibraryWindowFrames(layout, cut);
        glEnable(GL_BLEND);
        glDepthMask(GL_FALSE);
        models.begin(frame);
        drawRoomModels(true, layout, cut, ModelPass::Blend);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        // Outside the glass, so after it: only the walls and window frames hide these. The
        // fixed views look at the hall from outside, where there is no window to look through.
        if (!camera.orthographic) storm.draw(frame, effects.quad);
        // The mist lies in the door bay, which the Side view cuts away.
        if (!cut.hideRightWall) effects.entranceMist(frame);
        doomGlow.draw(frame, effects.quad);
    } else {
        // Horror lighting (RelicRoomLighting.hpp): near-black ambient and fog, moonlight in
        // strips through the east clerestory windows, four flickering candles, a narrow
        // spotlight on the altar, a faint uplight on the carved ceiling; the location pictures
        // glow faintly.
        FrameData frame = makeFrame(camera, aspect, relicRoomLights(), glm::vec3(0.0F), glm::vec3(0.0F));
        applyRelicRoomLighting(frame, camera.orthographic);
        floorRenderer.draw(1, frame);

        renderer.begin(frame);
        // Floor slab under the textured floor, for thickness in the edge-on views.
        renderer.box({0.0F, -0.06F, 0.0F}, {16.85F, 0.05F, 19.85F},
                     {glm::vec3(0.45F), 0.9F, 0.0F, floorRenderer.floorDiff});
        drawRelicRoomCandles();
        if (showPlayer) drawPlayer(frame);

        models.begin(frame);
        models.drawRoomMesh(relicShell.stone, cut);
        models.drawRoomMesh(relicShell.rock, cut, models.rock);
        drawRelicCaveWalls(cut, ModelPass::Opaque);
        drawRoomModels(false, layout, cut, ModelPass::Opaque);
        if (relicShell.sky.vao != 0) effects.drawSky(relicShell.sky, frame, cut);
        pictures.draw(frame, effects.quad);

        glEnable(GL_BLEND);
        glDepthMask(GL_FALSE);
        models.begin(frame);
        drawRelicCaveWalls(cut, ModelPass::Blend);
        drawRoomModels(false, layout, cut, ModelPass::Blend);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        drawRelicChestGlow(frame);
    }

    // Vignette over the 3D viewport (still the active viewport), under the HUD.
    vignette.draw(effects.quad);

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
    case GLFW_KEY_TAB: {
        const sanctum::SceneId before = navigation.scene();
        cancelInteraction();
        tap(sanctum::Key::ToggleScene);
        if (navigation.scene() != before) {
            gAudioSystem.playSceneSwitch(gAudioSfxConfig.sceneSwitchVolume);
        }
        break;
    }
    case GLFW_KEY_N: tap(sanctum::Key::ReturnToNavigation); break;
    case GLFW_KEY_E: onInteractKey(); break;
    case GLFW_KEY_F7: // debug: Doom teleports now
        if (navigation.scene() != SceneId::Library || navigation.inPortalWorld()) {
            std::printf("[Doom] F7: he only haunts the Library\n");
        } else if (!gDoom.enabled()) {
            std::printf("[Doom] F7: the stalker is off (F8)\n");
        } else {
            gDoom.requestTeleport();
        }
        std::fflush(stdout);
        break;
    case GLFW_KEY_F8: // debug: stalker on / off
        gDoom.setEnabled(!gDoom.enabled());
        if (!gDoom.enabled()) gAudioSystem.stopDoomAudio(0.0F);
        std::printf("[Doom] stalker %s\n", gDoom.enabled() ? "on" : "off");
        std::fflush(stdout);
        break;
    case GLFW_KEY_F9: // debug: lightning strikes now
        if (navigation.scene() != SceneId::Library || navigation.inPortalWorld()) {
            std::printf("[Storm] F9: the storm is over the Library\n");
        } else {
            strikeNow();
            std::printf("[Storm] F9: strike\n");
        }
        std::fflush(stdout);
        break;
    case GLFW_KEY_H:
        setHorrorEnabled(!gHorrorEnabled);
        break;
    case GLFW_KEY_L:
        gLightPalette = 1 - gLightPalette;
        std::printf("[Lighting] candle colour: %s\n", gLightPalette == 0 ? "warm orange" : "pale blue");
        std::fflush(stdout);
        break;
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
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS || gRightMouseHeld) {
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
    if (!navigation.hasCameraOverride() && viewOverlay.handleClick(navigation, x, y, static_cast<float>(width))) {
        return;
    }
    for (const SceneButton& b : sceneButtons(width)) {
        if (x >= b.bounds.x && x <= b.bounds.x + b.bounds.width &&
            y >= b.bounds.y && y <= b.bounds.y + b.bounds.height) {
            if (b.scene != navigation.scene()) {
                cancelInteraction();
                navigation.selectScene(b.scene);
                if (navigation.scene() == b.scene) {
                    gAudioSystem.playSceneSwitch(gAudioSfxConfig.sceneSwitchVolume);
                }
            }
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

    GLFWwindow* window = glfwCreateWindow(1200, 800, "Doctor Strange's Sanctum",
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
    if (gFramebufferHeight > 0) gAspect = static_cast<float>(gFramebufferWidth) / static_cast<float>(gFramebufferHeight);
    glfwSetKeyCallback(window, onKey);
    glfwSetWindowFocusCallback(window, onFocus);
    glfwSetMouseButtonCallback(window, onMouseButton);
    glfwSetCursorPosCallback(window, onCursorPos);
    glfwSetScrollCallback(window, onScroll);
    glfwSetFramebufferSizeCallback(window, onFramebufferSize);
    glfwSetWindowRefreshCallback(window, onWindowRefresh);

    glEnable(GL_MULTISAMPLE);
    gDoom.setEnabled(false);
    gStorm.config().enabled = false;
    gOriginalLibraryLighting = gLibraryLighting;
    gOriginalRelicRoomLighting = gRelicRoomLighting;
    gOriginalDoomConfig = gDoom.config();
    gOriginalStormConfig = gStorm.config();
    interactions.init();                // E targets of both rooms (no GL)
    renderer.init();
    floorRenderer.init();               // loads the floor textures once, builds one quad per room
    models.init();                      // loads the models in assets/models with Assimp
    playerRig.bind(models.player);      // procedural walk/idle on the player's Bip001 skeleton
    checkLibraryTablePlacement();       // the book set must rest on the reading table
    relicShell.build();                 // Relic Room walls, niches, windows, arches
    effects.init();                     // night-sky and entrance-mist shaders
    doomGlow.init();                    // Doom's halo glow shader
    storm.init();                       // rain and lightning bolt outside the Library windows
    vignette.init();                    // screen vignette (and Doom's green scare pulse)
    initDoom();                         // Doom's raised-arm pose, events, spawn list
    pictures.init();                    // location pictures (or "location N" placeholders)
    hud.init();
    gStormAudio.init(assetPath("audio/jci-21-rain-and-thunder-sfx-12820.mp3"));
    gAudioSystem.init(assetPath("audio/doomsquotes"), assetPath("audio/ticking clock.mp3"));
    gAudioSystem.initEffects(assetPath("audio/sfx/footsteps.mp3"), assetPath("audio/sfx/interact.mp3"),
                             assetPath("audio/sfx/scene_switch.mp3"), assetPath("audio/sfx/boundary_hit.mp3"));
    {
        std::string libNames;
        std::size_t libCount = 0;
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            if (!slot.placed) continue;
            if (!libNames.empty()) libNames += ", ";
            libNames += slot.name + " (" + slot.path + ")";
            ++libCount;
        }
        if (!libNames.empty()) libNames += ", ";
        libNames += "Victor von Doom (";
        libNames += sanctum::doomModelPath;
        libNames += ")";
        ++libCount;
        std::printf("Library: %zu unique imported models: %s\n", libCount, libNames.c_str());

        std::string relicNames;
        std::size_t relicCount = 0;
        for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
            if (!slot.placed) continue;
            if (!relicNames.empty()) relicNames += ", ";
            relicNames += slot.name + " (" + slot.path + ")";
            ++relicCount;
        }
        if (!relicNames.empty()) relicNames += ", ";
        relicNames += "Cave wall scan (";
        relicNames += sanctum::relicCaveWallModelPath;
        relicNames += ")";
        ++relicCount;
        std::printf("Relic Room: %zu unique imported models: %s\n", relicCount, relicNames.c_str());
    }
    std::fflush(stdout);
    gRendererReady = true;

    bool wasHittingBoundary = false;
    double previous = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double now = glfwGetTime();
        const auto deltaSeconds = static_cast<float>(now - previous);
        previous = now;
        // Movement, camera smoothing and animation all use elapsed time.
        navigation.update(deltaSeconds);
        const bool wasdHeld = movementKeys[0] || movementKeys[1] || movementKeys[2] || movementKeys[3];
        const bool hittingBoundary = navigation.hitBoundaryThisFrame();
        if (hittingBoundary && !wasHittingBoundary) {
            gAudioSystem.playBoundaryHit(gAudioSfxConfig.boundaryHitVolume);
        }
        wasHittingBoundary = hittingBoundary;
        gTime += std::min(deltaSeconds, 0.1F);
        updateInteraction(std::min(deltaSeconds, 0.1F));
        updateRoomEffects(std::min(deltaSeconds, 0.1F));
        playerMotion.update(std::min(deltaSeconds, 0.1F));
        gAudioSystem.setWalking(wasdHeld && playerMotion.walk > 0.10F && !navigation.hasCameraOverride(),
                                gAudioSfxConfig.footstepsVolume);
        playerRig.pose(playerMotion.walk, playerMotion.phase, gTime);
        updateDoom(std::min(deltaSeconds, 0.1F));
        renderFrame(window);
        glfwSwapBuffers(window);
    }

    gAudioSystem.shutdown();
    gStormAudio.shutdown();
    glfwTerminate();
    return 0;
}
