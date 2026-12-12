// NavigationDemoGL.cpp - the program's entry point and the whole OpenGL 3.3 renderer.
//
// What this file does:
//  * Opens the GLFW window, loads OpenGL with glad, and runs the main loop (main() at the end).
//  * Holds every GLSL shader (as C++ string constants) and the C++ "renderer" structs that
//    upload uniforms and issue draw calls: rooms, floors, imported models, the player, Doctor
//    Doom, location pictures, the storm (sky, rain, lightning bolt), glows, vignette and HUD.
//  * Builds both scenes. The Library is an imported gothic-hall model plus imported props (the
//    reading desk is the wooden_table model). The Relic Room shell is built in code
//    (RoomBuilder) with tiling stone textures plus imported models (cave walls, carved
//    ceiling, altar column, chest...).
//  * Feeds keyboard and mouse input to sanctum::NavigationController (movement, collisions,
//    camera views) and draws the four view buttons with sanctum::ViewOverlay.
//  * Runs the per-frame game logic: object interactions (E key), horror mode (H key), the
//    Doom stalker (DoomStalker), the lightning storm (StormSystem) and sound (AudioSystem,
//    StormAudio).
//
// How it connects: the GL-free logic lives in include/sanctum + src (NavigationController,
// ViewOverlay, DoomStalker, StormSystem, Interactable, SceneModels, CaveCeiling) and is unit
// tested; this file is the only place that talks to OpenGL, GLFW and the window. Model.cpp
// loads .gltf/.fbx files with Assimp, Texture.cpp loads images with stb_image, Animator.cpp
// poses skinned skeletons, RoomBuilder.cpp makes the code-built room geometry.
//
// Spec, Technical: OpenGL 3.3 core profile with our own vertex and fragment shaders.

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

// Everything in this file is inside an unnamed namespace (internal linkage), so these
// globals and helpers are private to this .cpp file.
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

// The single navigation controller (player position, collisions, current scene and view)
// and the 2D overlay that lays out the four view buttons. Used by input callbacks and main().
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

// Builds the full path of a file under the assets/ folder. Assets are looked up next to the
// executable (gExeDir is set in main()); if that is unknown, relative to the working directory.
// Called by every loader in this file (models, textures, sounds, pictures).
std::string assetPath(std::string_view relativePath) {
    const std::filesystem::path base = gExeDir.empty() ? std::filesystem::path("assets")
                                                       : gExeDir / "assets";
    return (base / std::filesystem::path(relativePath)).string();
}

// Converts the navigation module's own Vec3 (which has no GLM dependency) into a glm::vec3.
glm::vec3 toGlm(Vec3 v) { return {v.x, v.y, v.z}; }

// Colours below are written as familiar 0-255 sRGB values; lighting happens in linear space.
glm::vec3 srgb(int r, int g, int b) {
    auto convert = [](int channelValue) { return std::pow(static_cast<float>(channelValue) / 255.0F, 2.2F); }; // sRGB -> linear: (value / 255) ^ 2.2 (approximate gamma curve)
    return {convert(r), convert(g), convert(b)};
}

// Converts 0-255 RGB plus alpha into the 0-1 Color used by the HUD / ViewOverlay (no gamma:
// the HUD is drawn straight to the screen).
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
// How the lighting maths works (Spec, Lighting: at least 3 light types computed in our shaders):
//  * shade(): Blinn-Phong. Diffuse = max(N.L, 0). Specular uses the half vector H = normalize(L+V)
//    and pow(N.H, shininess); rough surfaces get a low shininess and a weaker highlight.
//  * Directional light ("moon", uSunDir/uSunColor): same direction everywhere, no attenuation.
//    sunMask() optionally lets it in only through window rectangles: it follows the ray from
//    the surface point towards the moon to the window plane and tests if it hits a window.
//  * Point lights (candles, torch, chandeliers): up to 8, each attenuated by
//    1 / (constant + linear*d + quadratic*d^2).
//  * Spotlight (uSpot*): a point light restricted to a cone; smoothstep between cos(outer) and
//    cos(inner) gives a soft edge.
//  * Lightning flash: a second directional light masked by windows (flashMask()).
//  * applyFog(): exponential fog, mix(fogColor, colour, exp(-density * distance)).
//  * toDisplay(): exposure tone mapping 1 - exp(-colour * exposure), then gamma 2.2 to sRGB.
// This string is pasted in front of every lit fragment shader by withLighting().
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

// Compiles one GLSL shader stage (GL_VERTEX_SHADER or GL_FRAGMENT_SHADER) from source text and
// returns its GL id. On failure the compiler log is printed; the id is still returned.
// Called only by linkProgram().
GLuint compileShader(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr); // hand the source text to GL (1 string, null-terminated)
    glCompileShader(shader);
    GLint success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success); // did it compile?
    if (!success) {
        char log[2048]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader compile error:\n%s\n", log);
    }
    return shader;
}

// Compiles a vertex + fragment shader pair and links them into a shader program, returning the
// program id. The two shader objects are deleted after linking (the program keeps the code).
// Called once per renderer at start-up (each renderer's init()).
GLuint linkProgram(const char* vertexSource, const char* fragmentSource) {
    const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, vertexSource);
    const GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);
    GLint success = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[2048]{};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader link error:\n%s\n", log);
    }
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    return program;
}

// ---------------------------------------------------------------------------
// Meshes (position + normal, indexed)
// ---------------------------------------------------------------------------

// GPU handles for one indexed mesh: VAO (vertex layout), VBO (vertex data), EBO (indices) and
// how many indices to draw with glDrawElements.
struct Mesh {
    GLuint vao{};
    GLuint vbo{};
    GLuint ebo{};
    GLsizei indexCount{};
};

// Uploads an indexed mesh whose vertices are 6 floats: position (attribute 0) and normal
// (attribute 1). Returns the GPU handles. Used by renderers that need no texture coordinates.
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
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr); // attribute 0 = position: 3 floats at offset 0, stride 6 floats
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    mesh.indexCount = static_cast<GLsizei>(indices.size());
    return mesh;
}

// Same as createMesh, but each vertex is 8 floats: position (0), normal (1) and UV (2).
// Used by createCube, createSphere and the floor / picture quads.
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
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), // attribute 2 = UV: 2 floats starting after position + normal
                          reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    mesh.indexCount = static_cast<GLsizei>(indices.size());
    return mesh;
}

// Builds a 1x1x1 textured cube (24 vertices, 36 indices). SceneRenderer::box() scales it into
// the code-built boxes (iron stands, chain links, door rim, the rising book, the relic gem).
Mesh createCube() {
    // Unit cube centred on the origin; each face has its own four vertices, normal, and UVs.
    std::vector<float> vertices;
    std::vector<unsigned> indices;
    // Each row is one face: {outward normal, the face's U direction, the face's V direction}.
    const std::array<std::array<glm::vec3, 3>, 6> faces{{
        {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}},
        {{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}},
        {{{0, 1, 0}, {1, 0, 0}, {0, 0, -1}}},
        {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}},
        {{{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}},
        {{{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}},
    }};
    for (const auto& face : faces) {
        const glm::vec3 faceNormal = face[0];
        const glm::vec3 faceU = face[1];
        const glm::vec3 faceV = face[2];
        const auto base = static_cast<unsigned>(vertices.size() / 8);
        for (const glm::vec2 corner : {glm::vec2{-1, -1}, glm::vec2{1, -1},
                                       glm::vec2{1, 1}, glm::vec2{-1, 1}}) {
            const glm::vec3 cornerPosition = 0.5F * (faceNormal + corner.x * faceU + corner.y * faceV); // corner of the face: centre (normal / 2) plus +/- half of U and V
            const glm::vec2 uv = corner * 0.5F + 0.5F;
            vertices.insert(vertices.end(), {cornerPosition.x, cornerPosition.y, cornerPosition.z, faceNormal.x, faceNormal.y, faceNormal.z, uv.x, uv.y});
        }
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3}); // two triangles per face
    }
    return createTexturedMesh(vertices, indices);
}

// Builds a unit UV sphere: `stacks` rings from pole to pole, `slices` segments around. Used for
// the Relic Room candle flames and Doom's halo sphere. Returns the uploaded textured mesh.
Mesh createSphere(int slices = 32, int stacks = 18) {
    // Unit-radius UV sphere.
    std::vector<float> vertices;
    std::vector<unsigned> indices;
    for (int i = 0; i <= stacks; ++i) {
        const float phi = pi * static_cast<float>(i) / static_cast<float>(stacks); // polar angle, 0 (top) .. pi (bottom)
        for (int j = 0; j <= slices; ++j) {
            const float theta = 2.0F * pi * static_cast<float>(j) / static_cast<float>(slices); // angle around the vertical axis, 0 .. 2*pi
            const glm::vec3 normal{std::sin(phi) * std::cos(theta), std::cos(phi), // spherical -> Cartesian; on a unit sphere the position is also the normal
                              std::sin(phi) * std::sin(theta)};
            const float texU = static_cast<float>(j) / static_cast<float>(slices);
            const float texV = static_cast<float>(i) / static_cast<float>(stacks);
            vertices.insert(vertices.end(), {normal.x, normal.y, normal.z, normal.x, normal.y, normal.z, texU, texV});
        }
    }
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const auto rowStart = static_cast<unsigned>(i * (slices + 1) + j);
            const auto nextRowStart = rowStart + static_cast<unsigned>(slices + 1);
            // Counter-clockwise winding when viewed from outside the sphere.
            indices.insert(indices.end(), {rowStart, rowStart + 1, nextRowStart, rowStart + 1, nextRowStart + 1, nextRowStart});
        }
    }
    return createTexturedMesh(vertices, indices);
}

// ---------------------------------------------------------------------------
// Scene renderer
// ---------------------------------------------------------------------------

// Surface settings for code-built objects drawn with the scene shader: colour tint, roughness,
// self-glow (emissive) and an optional texture.
struct Material {
    glm::vec3 tint{1.0F};
    float roughness{0.75F};
    float emissive{0.0F};
    GLuint texture{0};
};

// One point light as uploaded to the shaders (uLightPos / uLightColor / uLightAtten).
struct PointLight {
    glm::vec3 position;
    glm::vec3 color;
    glm::vec3 attenuation{1.0F, 0.09F, 0.032F}; // constant, linear, quadratic
};

// Cached uniform locations for the per-frame lighting uniforms of one shader program. Looking
// locations up once at start-up (cache()) avoids glGetUniformLocation calls every frame.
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

    // Looks up and stores every per-frame uniform location for `program`. Called once per program
    // in the renderers' init(). Arrays are looked up by their first element ("name[0]").
    void cache(GLuint program) {
        auto locationOf = [program](const char* name) { return glGetUniformLocation(program, name); };
        uView = locationOf("uView");
        uProj = locationOf("uProj");
        uCamPos = locationOf("uCamPos");
        uSunDir = locationOf("uSunDir");
        uSunColor = locationOf("uSunColor");
        uAmbient = locationOf("uAmbient");
        uSunWindowCount = locationOf("uSunWindowCount");
        uSunWindowPlane = locationOf("uSunWindowPlane");
        uSunWindowU = locationOf("uSunWindowU");
        uSunWindowV = locationOf("uSunWindowV");
        uSunWindows = locationOf("uSunWindows[0]");
        uSunWindowSoft = locationOf("uSunWindowSoft");
        uLightCount = locationOf("uLightCount");
        uLightPos = locationOf("uLightPos[0]");
        uLightColor = locationOf("uLightColor[0]");
        uLightAtten = locationOf("uLightAtten[0]");
        uSpotOn = locationOf("uSpotOn");
        uSpotPos = locationOf("uSpotPos");
        uSpotDir = locationOf("uSpotDir");
        uSpotColor = locationOf("uSpotColor");
        uSpotCos = locationOf("uSpotCos");
        uSpotAtten = locationOf("uSpotAtten");
        uFogColor = locationOf("uFogColor");
        uFogDensity = locationOf("uFogDensity");
        uExposure = locationOf("uExposure");
        uFlashDir = locationOf("uFlashDir");
        uFlashColor = locationOf("uFlashColor");
        uFlashWindowCount = locationOf("uFlashWindowCount");
        uFlashPlane = locationOf("uFlashPlane");
        uFlashU = locationOf("uFlashU");
        uFlashWindows = locationOf("uFlashWindows[0]");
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

// Builds the camera part of FrameData from the navigation camera: the view matrix (lookAt) and
// an orthographic projection for the Top/Front/Side views or a perspective projection
// otherwise (Spec, View Buttons). Also points at the scene's light array. Returns the frame.
// Called each frame by the scene's lighting setup (applyLibraryLighting / applyRelicRoomLighting).
template <std::size_t N>
FrameData makeFrame(const CameraFrame& camera, float aspect, const std::array<PointLight, N>& lights,
                    glm::vec3 sunColor, glm::vec3 ambient) {
    FrameData frame;
    frame.view = glm::lookAt(toGlm(camera.eye), toGlm(camera.target), toGlm(camera.up)); // world -> camera space
    if (camera.orthographic) {
        frame.proj = glm::ortho(-camera.orthographicHalfWidth, camera.orthographicHalfWidth, // fixed views: parallel projection, near 0.1, far 200
                                -camera.orthographicHalfHeight, camera.orthographicHalfHeight,
                                0.1F, 200.0F);
    } else {
        frame.proj = glm::perspective(glm::radians(camera.verticalFieldOfViewDegrees), // first / third person: perspective projection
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
// Called by every lit renderer's begin()/draw() once per frame per program, before drawing.
void applyFrame(GLuint program, const FrameUniforms& uniforms, const FrameData& frame) {
    glUseProgram(program);
    glUniformMatrix4fv(uniforms.uView, 1, GL_FALSE, glm::value_ptr(frame.view));
    glUniformMatrix4fv(uniforms.uProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
    glUniform3fv(uniforms.uCamPos, 1, glm::value_ptr(frame.camPos));

    glUniform3fv(uniforms.uSunDir, 1, glm::value_ptr(frame.sunDir));
    glUniform3fv(uniforms.uSunColor, 1, glm::value_ptr(frame.sunColor));
    glUniform3fv(uniforms.uAmbient, 1, glm::value_ptr(frame.ambient));

    constexpr int maxLights = 8; // MAX_LIGHTS in lightingGlsl
    const int count = static_cast<int>(std::min<std::size_t>(frame.lightCount, maxLights)); // extra lights beyond 8 are ignored
    std::array<glm::vec3, maxLights> positions{};
    std::array<glm::vec3, maxLights> colors{};
    std::array<glm::vec3, maxLights> attenuations{};
    attenuations.fill(glm::vec3(1.0F, 0.0F, 0.0F)); // unused slots: constant attenuation 1 (they are skipped anyway via uLightCount)
    for (int i = 0; i < count; ++i) {
        positions[static_cast<std::size_t>(i)] = frame.lights[i].position;
        colors[static_cast<std::size_t>(i)] = frame.lights[i].color;
        attenuations[static_cast<std::size_t>(i)] = frame.lights[i].attenuation;
    }
    glUniform1i(uniforms.uLightCount, count);
    glUniform3fv(uniforms.uLightPos, maxLights, glm::value_ptr(positions[0])); // upload the whole array in one call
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

// Draws code-built objects (boxes and balls) with the scene shader: tinted, optionally textured,
// lit by the room's lights. Used for the Library's iron candle stands, the chandelier chain,
// the wall brackets, the green door rim and the rising book in the books interaction.
struct SceneRenderer {
    GLuint program{};
    Mesh cube;
    Mesh sphere;
    FrameUniforms frameUniforms;
    GLint uModel{}, uNormalMatrix{}, uTint{}, uEmissive{}, uRoughness{}, uTex{}, uHasTex{};
    GLuint ironTex{}, waxTex{}, leatherTex{}, parchmentTex{}, emeraldTex{}, doorRimTex{};

    // Compiles the scene program, builds the shared cube/sphere meshes, caches uniform
    // locations and loads the small prop textures. Called once from main() after GL starts.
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

    // Starts a pass with this frame's camera and lights.
    void begin(const FrameData& frame) { applyFrame(program, frameUniforms, frame); }

    // Draws one mesh with model matrix `model` and the given material.
    void draw(const Mesh& mesh, const glm::mat4& model, const Material& material) {
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(model))); // normals need the inverse-transpose so non-uniform scaling keeps them perpendicular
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
        model = glm::scale(model, halfSize * 2.0F); // the unit cube is 1 m wide, so scale by the full size
        draw(cube, model, material);
    }

    // Sphere of `radius` centred at `center`.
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
    GLuint textureId = 0;
    glGenTextures(1, &textureId);
    glBindTexture(GL_TEXTURE_2D, textureId);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, srgbFormat ? GL_SRGB8 : GL_RGB8, 1, 1, 0, GL_RGB, // upload a single pixel; sRGB format for colour maps, plain for data maps
                 GL_UNSIGNED_BYTE, pixel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return textureId;
}

// The textured floor: one quad per room whose UVs repeat every `tile` metres.
// Used for the Relic Room's floor (Spec, Scenes: a ground surface to walk on).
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
        // Called once from main(). Builds the program, loads the three floor maps (with 1-pixel
        // fallbacks) and one floor quad per scene.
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
        relicFloor.minX = -16.85F; // the Relic Room floor reaches past the walk limits, up to the walls
        relicFloor.maxX = 16.85F;
        relicFloor.minZ = -19.85F;
        relicFloor.maxZ = 19.85F;
        floorVAO.push_back(createFloorQuad(relicFloor));
    }

    // Builds the quad from the room's bounds: W x D metres, UVs 0..W/tile and 0..D/tile.
    static GLuint createFloorQuad(const sanctum::SceneLayout& room) {
        const float width = room.maxX - room.minX;
        const float depth = room.maxZ - room.minZ;
        const float centerX = (room.minX + room.maxX) * 0.5F;
        const float centerZ = (room.minZ + room.maxZ) * 0.5F;
        const float maxU = width / tile; // UVs larger than 1 make the texture repeat (GL_REPEAT wrapping)
        const float maxV = depth / tile;
        const float floorVerts[] = {
            //  x              y     z              u     v
            centerX - width / 2,  0.0F, centerZ - depth / 2,   0.0F, maxV,
            centerX + width / 2,  0.0F, centerZ - depth / 2,   maxU,    maxV,
            centerX + width / 2,  0.0F, centerZ + depth / 2,   maxU,    0.0F,
            centerX - width / 2,  0.0F, centerZ + depth / 2,   0.0F, 0.0F,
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

    // Draws floor `floorIndex` (1 = Relic Room) with the diffuse, normal and roughness maps bound
    // to texture units 0, 1, 2. Called from the Relic Room's draw each frame.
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

// Each model is drawn twice per frame: first the opaque materials, then (with blending on) the
// transparent ones, so glass and flames are blended over what is already drawn.
enum class ModelPass { Opaque, Blend }; // blended parts are drawn after everything opaque

// Per-draw options for an imported model: colour tint and glow (used by interactions, horror
// mode and the L key), additive blending, cutaway clip plane, window lightning settings, and an
// optional extra transform for one node's subtree (the chest lid hinge).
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

    // Links the program with the given vertex shader and the shared model fragment shader,
    // caches all uniform locations and binds the three texture samplers to units 0, 1, 2.
    // Called twice by ModelRenderer::init (static and skinned versions).
    void init(const char* vertexShader) {
        program = linkProgram(vertexShader, withLighting(modelFragmentMain).c_str());
        frameUniforms.cache(program);
        auto locationOf = [this](const char* name) { return glGetUniformLocation(program, name); };
        uModel = locationOf("uModel");
        uNormalMatrix = locationOf("uNormalMatrix");
        uBaseColorFactor = locationOf("uBaseColorFactor");
        uRoughnessFactor = locationOf("uRoughnessFactor");
        uTint = locationOf("uTint");
        uEmissive = locationOf("uEmissive");
        uAlphaMode = locationOf("uAlphaMode");
        uAlphaCutoff = locationOf("uAlphaCutoff");
        uHasBaseColorMap = locationOf("uHasBaseColorMap");
        uHasNormalMap = locationOf("uHasNormalMap");
        uHasMetalRoughMap = locationOf("uHasMetalRoughMap");
        uClipPlane = locationOf("uClipPlane");
        uBones = locationOf("uBones[0]");
        uWindowKind = locationOf("uWindowKind");
        uWindowRect = locationOf("uWindowRect");
        uWindowFlash = locationOf("uWindowFlash");
        uFlashAlpha = locationOf("uFlashAlpha");
        uFlashLevel = locationOf("uFlashLevel");
        uFramesOnly = locationOf("uFramesOnly");
        uKeepBox = locationOf("uKeepBox");
        glUseProgram(program);
        glUniform1i(locationOf("uBaseColorMap"), 0);
        glUniform1i(locationOf("uNormalMap"), 1);
        glUniform1i(locationOf("uMetalRoughMap"), 2);
    }
};

// Owns and draws every imported model (Spec, Scenes: the world is built from imported 3D
// models loaded from files, each placed by its own model matrix): the Library and Relic Room
// model lists from SceneModels, the player, Doom, the cave wall scan, plus the tiling stone and
// rock materials for the code-built room shell.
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

    // Prints a model's bounds, triangle count, textures (and optionally node names) to the
    // console. Debug output only; called from init() for the chandelier and chest.
    static void printModelDetails(const char* label, const sanctum::Model& model, bool printNodes) {
        if (!model.loaded) return;
        std::printf("%s: bounds [%.2f, %.2f, %.2f] .. [%.2f, %.2f, %.2f] (size %.2f x %.2f x %.2f), %zu triangles%s\n",
                    label, model.boundsMin.x, model.boundsMin.y, model.boundsMin.z,
                    model.boundsMax.x, model.boundsMax.y, model.boundsMax.z,
                    model.size().x, model.size().y, model.size().z, model.triangleCount,
                    model.triangleCount > 150000 ? " [WARNING: > 150k]" : " (<= 150k)");
        std::printf("  textures (%zu):", model.textures.size());
        for (std::size_t i = 0; i < model.textures.size(); ++i) {
            std::printf("%s %s", i == 0 ? "" : ",", model.textures[i].c_str());
        }
        std::printf("\n");
        if (printNodes) {
            std::printf("  nodes (%zu):", model.nodes.size());
            for (std::size_t i = 0; i < model.nodes.size(); ++i) {
                std::printf("%s %s", i == 0 ? "" : ",", model.nodes[i].name.c_str());
            }
            std::printf("\n");
        }
    }

    // Loads every model file at start-up (Assimp, via sanctum::loadModel) and the stone/rock
    // textures. Called once from main().
    void init() {
        staticProgram.init(modelVertexShader);
        skinnedProgram.init(skinnedModelVertexShader);

        // Loaded once at startup; 4K textures are shrunk to 2048 px.
        // Reserved (unplaced) Library entries are not loaded.
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            libraryModels.push_back(slot.placed && !slot.path.empty() ? sanctum::loadModel(assetPath(slot.path))
                                                                      : sanctum::Model{});
            if (slot.path == "models/antique_chandelier/scene.gltf" && libraryModels.back().loaded) {
                sanctum::Model& chandelier = libraryModels.back();
                printModelDetails("Antique chandelier", chandelier, false);
                // Normalize the blended flame material to white so L-key tint and emissive glow control its colour.
                for (sanctum::ModelMaterial& material : chandelier.materials) {
                    if (material.alphaMode == sanctum::AlphaMode::Blend) {
                        material.baseColorFactor = {1.0F, 1.0F, 1.0F, 0.75F};
                    }
                }
            }
        }
        for (const sanctum::ModelSlot& slot : sanctum::relicRoomModels()) {
            relicModels.push_back(slot.path.empty() ? sanctum::Model{} : sanctum::loadModel(assetPath(slot.path)));
            if (slot.path == "models/treasure_chest/scene.gltf" && relicModels.back().loaded) {
                const sanctum::Model& chest = relicModels.back();
                printModelDetails("Treasure chest", chest, true);
                chestLidNode = chest.findNode("Lid"); // the lid is its own node, so it can be rotated open (Spec, Object Interactions)
                if (chestLidNode >= 0) {
                    chestLidPivot = glm::vec3(chest.nodeWorldTransform(chestLidNode) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F)); // the node's origin in model space = the hinge point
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
                      const sanctum::ModelMaterial& material) {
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
        glUniform4fv(active->uBaseColorFactor, 1, glm::value_ptr(material.baseColorFactor));
        glUniform1f(active->uRoughnessFactor, material.roughnessFactor);
        glUniform1i(active->uAlphaMode, 0);
        glUniform1f(active->uAlphaCutoff, 0.5F);
        glUniform1i(active->uHasBaseColorMap, material.baseColorMap != 0);
        glUniform1i(active->uHasNormalMap, material.normalMap != 0);
        glUniform1i(active->uHasMetalRoughMap, material.metallicRoughnessMap != 0);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, material.baseColorMap);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, material.normalMap);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, material.metallicRoughnessMap);
        drawParts(mesh, cut);
        glActiveTexture(GL_TEXTURE0);
    }

    // Draws each part (floor, walls, ceiling...) of a RoomBuilder mesh as its own index range,
    // skipping the ceiling / front wall / right wall when the fixed views cut them away.
    static void drawParts(const sanctum::RoomMesh& mesh, const sanctum::RoomCutaway& cut) {
        if (mesh.vao == 0) {
            return;
        }
        glBindVertexArray(mesh.vao);
        for (std::size_t partIndex = 0; partIndex < mesh.count.size(); ++partIndex) {
            const auto part = static_cast<sanctum::ShellPart>(partIndex);
            const bool hidden = (part == sanctum::ShellPart::Ceiling && cut.hideCeiling) ||
                                (part == sanctum::ShellPart::FrontWall && cut.hideFrontWall) ||
                                (part == sanctum::ShellPart::RightWall && cut.hideRightWall);
            if (hidden || mesh.count[partIndex] == 0) {
                continue;
            }
            glDrawElements(GL_TRIANGLES, mesh.count[partIndex], GL_UNSIGNED_INT,
                           reinterpret_cast<void*>(static_cast<std::size_t>(mesh.first[partIndex]) * sizeof(unsigned))); // byte offset of this part's first index in the element buffer
        }
    }

    // Starts drawing static models for this frame (static program + frame uniforms).
    void begin(const FrameData& frame) {
        active = &staticProgram;
        applyFrame(active->program, active->frameUniforms, frame);
    }

    // For a GPU-skinned model: the skinned program and this frame's bone matrices.
    void beginSkinned(const FrameData& frame, const glm::mat4* bones, int boneCount) {
        active = &skinnedProgram;
        applyFrame(active->program, active->frameUniforms, frame);
        glUniformMatrix4fv(active->uBones, std::min(boneCount, sanctum::maxSkinBones), GL_FALSE, // upload the bone matrices for GPU skinning (at most 200, see uBones)
                           glm::value_ptr(bones[0]));
    }

    // Back to the static program (its frame uniforms are still set from begin()).
    void endSkinned() {
        active = &staticProgram;
        glUseProgram(staticProgram.program);
    }

    // Draws one imported model with model matrix `placement`. Only the primitives whose
    // material matches `pass` are drawn (opaque or blended). Called by every scene draw
    // function for each model, once per pass.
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
            glBlendFunc(GL_SRC_ALPHA, style.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA); // additive for glows, normal alpha blending otherwise
        }

        static const sanctum::ModelMaterial defaultMaterial;
        bool usingSubtreeMatrix = false;
        for (const sanctum::ModelPrimitive& primitive : model.primitives) {
            const sanctum::ModelMaterial& material =
                primitive.material >= 0 ? model.materials[static_cast<std::size_t>(primitive.material)]
                                   : defaultMaterial;
            const bool blended = material.alphaMode == sanctum::AlphaMode::Blend;
            if (blended != (pass == ModelPass::Blend)) {
                continue;
            }
            if (style.animatedNode >= 0) {
                const bool inSubtree = model.isNodeOrDescendant(primitive.node, style.animatedNode);
                if (inSubtree != usingSubtreeMatrix) {
                    const glm::mat4 subtreePlacement = inSubtree ? (placement * style.animatedNodeTransform) : placement; // e.g. the chest lid: rotate about its hinge in model space, then place the whole model
                    const glm::mat3 subtreeNormalMatrix = glm::transpose(glm::inverse(glm::mat3(subtreePlacement)));
                    glUniformMatrix4fv(active->uModel, 1, GL_FALSE, glm::value_ptr(subtreePlacement));
                    glUniformMatrix3fv(active->uNormalMatrix, 1, GL_FALSE, glm::value_ptr(subtreeNormalMatrix));
                    usingSubtreeMatrix = inSubtree;
                }
            }
            glUniform4fv(active->uBaseColorFactor, 1, glm::value_ptr(material.baseColorFactor));
            glUniform1f(active->uRoughnessFactor, material.roughnessFactor);
            glUniform1i(active->uAlphaMode, static_cast<int>(material.alphaMode));
            glUniform1f(active->uAlphaCutoff, material.alphaCutoff);
            glUniform1i(active->uHasBaseColorMap, material.baseColorMap != 0);
            glUniform1i(active->uHasNormalMap, material.normalMap != 0);
            glUniform1i(active->uHasMetalRoughMap, material.metallicRoughnessMap != 0);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, material.baseColorMap);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, material.normalMap);
            glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, material.metallicRoughnessMap);

            if (material.doubleSided) {
                glDisable(GL_CULL_FACE); // double-sided materials (leaves, cloth): draw back faces too
            }
            glBindVertexArray(primitive.vao);
            glDrawElements(GL_TRIANGLES, primitive.indexCount, GL_UNSIGNED_INT, nullptr);
            if (material.doubleSided) {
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
// Returns the model matrix. Matrices apply right to left: move the base centre to the origin,
// scale, turn by `yaw` about Y, then move to `floorPoint` (Spec, Scenes: each model has its own
// model matrix with translation, rotation and scale).
glm::mat4 standModel(const sanctum::Model& model, glm::vec3 floorPoint, float height, float yaw = 0.0F,
                     float stretchZ = 1.0F) {
    const float scaleFactor = height / std::max(model.size().y, 0.0001F);
    const glm::vec3 baseCenter{(model.boundsMin.x + model.boundsMax.x) * 0.5F, model.boundsMin.y,
                               (model.boundsMin.z + model.boundsMax.z) * 0.5F};
    glm::mat4 transform = glm::translate(glm::mat4(1.0F), floorPoint);
    transform = glm::rotate(transform, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    transform = glm::scale(transform, glm::vec3(scaleFactor, scaleFactor, scaleFactor * stretchZ));
    return glm::translate(transform, -baseCenter);
}

// Uniformly scales the model horizontally so its widest side is `width` (and optionally
// scales Y by `scaleY`), centred on `center`.
// Returns the model matrix (same order as standModel, but centred on the bounding-box middle).
glm::mat4 centerModel(const sanctum::Model& model, glm::vec3 center, float width, float yaw = 0.0F,
                      float scaleY = 1.0F) {
    const glm::vec3 size = model.size();
    const float scaleFactor = width / std::max(std::max(size.x, size.z), 0.0001F);
    glm::mat4 transform = glm::translate(glm::mat4(1.0F), center);
    transform = glm::rotate(transform, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
    transform = glm::scale(transform, glm::vec3(scaleFactor, scaleFactor * scaleY, scaleFactor));
    return glm::translate(transform, -(model.boundsMin + model.boundsMax) * 0.5F);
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
float candleFlicker(const sanctum::CandleLight& candle) { return candle.enabled ? candle.flicker(gTime) : 0.0F; } // Spec, Lighting: light intensity changes automatically (flicker)
// Brightness of the green entrance light this frame (a slow pulse, 0 when switched off).
float entrancePulse() {
    const sanctum::EntranceLight& entrance = gLibraryLighting.entranceLight;
    return entrance.enabled ? entrance.pulse(gTime) : 0.0F;
}

// Extra short-range flickering candle clusters along the Library shelves, east apse stand, and
// the chandelier above the reading table. Merged into clusters so MAX_LIGHTS = 8 is respected.
// Each row: position, colour, intensity, attenuation (constant, linear, quadratic), flicker phase.
std::array<sanctum::CandleLight, 5> gLibraryExtraCandles{{
    {{5.38F, 2.02F, 10.12F}, {1.0F, 0.55F, 0.2F}, 2.2F, {1.0F, 0.85F, 2.1F}, 1.3F},
    {{-3.0F, 2.15F, -20.2F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 2.8F},
    {{-7.45F, 2.15F, -3.8F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 4.1F},
    {{6.16F, 2.30F, -1.2F}, {1.0F, 0.55F, 0.2F}, 2.0F, {1.0F, 0.90F, 2.3F}, 5.9F},
    {toGlm(sanctum::libraryChandelierFlame()), {1.0F, 0.55F, 0.2F}, 3.2F, {1.0F, 0.35F, 0.55F}, 3.3F},
}};

// Where one extra copy of the candle_light model is drawn in the Library, which light it
// glows with, and whether it gets an iron wall bracket (facing along the wall normal).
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
    // NOTE: the same candle_light model file is drawn 12 times in the Library (the scene slot
    // plus these 11 instances). The spec says "No repeated models are allowed ... within the same
    // scene" (Spec, Object Interactions). Check with the team whether repeated copies count.
    // Wall/shelf brackets along the piers and bookcases (12 total candle_light models)
    {{-6.11F, 2.05F, -1.721F * sanctum::libraryHallScaleZ}, 0.28F, 90.0F, 5, 1.0F, 0.0F, true},
    {{0.0F, 1.85F, -22.48F}, 0.28F, 0.0F, 5, 0.0F, 1.0F, true},
    {{-6.20F, 2.05F, 0.428F * sanctum::libraryHallScaleZ}, 0.28F, 90.0F, 6, 1.0F, 0.0F, true},
    {{-8.75F, 1.85F, -12.0F}, 0.28F, 90.0F, 6, 1.0F, 0.0F, true},
    {{6.16F, 2.05F, -0.654F * sanctum::libraryHallScaleZ}, 0.28F, -90.0F, 7, -1.0F, 0.0F, true},
    {{6.16F, 2.05F, 0.428F * sanctum::libraryHallScaleZ}, 0.28F, -90.0F, 7, -1.0F, 0.0F, true},
}};

// Returns the light a candle instance glows with: index 0-3 = the four main Library candles,
// 4-8 = gLibraryExtraCandles. Used when drawing the candle_light copies.
const sanctum::CandleLight& libraryCandleLightFor(int index) {
    return index < 4 ? gLibraryLighting.candles[static_cast<std::size_t>(index)]
                     : gLibraryExtraCandles[static_cast<std::size_t>(index - 4)];
}

// Evaluated every frame (flicker and pulse use the elapsed time gTime). Zero allocations;
// caps active point lights at MAX_LIGHTS = 8, prioritizing Doom bursts when active and
// filling free slots with the nearest shelf candle clusters.
// Builds the Library's point-light array for this frame (Spec, Lighting: point lights such as
// lamps or fire). Order: 4 candles, the entrance light, then Doom's halo and teleport bursts
// when lit, then the extra candle clusters nearest to the player until all 8 slots are full.
// Returns a reference to a static array (no allocation). Called by the Library draw each frame.
const std::array<PointLight, libraryPointLightCount>& libraryLights() {
    static std::array<PointLight, libraryPointLightCount> lights{};
    const sanctum::LibraryLighting& lighting = gLibraryLighting;
    for (std::size_t i = 0; i < lighting.candles.size(); ++i) {
        const sanctum::CandleLight& candle = lighting.candles[i];
        lights[i] = {candle.position, sanctum::displayToLinear(candle.color) * candle.intensity * candleFlicker(candle), candle.attenuation.asVec3()}; // colour (to linear) x intensity x flicker
    }
    const sanctum::EntranceLight& entrance = lighting.entranceLight;
    lights[lighting.candles.size()] = {entrance.position, sanctum::displayToLinear(entrance.color) * entrance.intensity * entrancePulse(),
                                 entrance.attenuation.asVec3()};
    std::size_t slot = lighting.candles.size() + 1;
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
    while (slot < lights.size()) { // fill remaining slots with the closest unused candle cluster
        int bestIndex = -1;
        float bestDistanceSquared = 1e30F;
        for (std::size_t i = 0; i < gLibraryExtraCandles.size(); ++i) {
            if (used[i]) continue;
            const glm::vec3 offset = gLibraryExtraCandles[i].position - player;
            const float distanceSquared = glm::dot(offset, offset);
            if (distanceSquared < bestDistanceSquared) {
                bestDistanceSquared = distanceSquared;
                bestIndex = static_cast<int>(i);
            }
        }
        if (bestIndex < 0) break;
        used[static_cast<std::size_t>(bestIndex)] = true;
        const sanctum::CandleLight& candle = gLibraryExtraCandles[static_cast<std::size_t>(bestIndex)];
        lights[slot++] = {candle.position, sanctum::displayToLinear(candle.color) * candle.intensity * candleFlicker(candle),
                          candle.attenuation.asVec3()};
    }
    while (slot < lights.size()) {
        lights[slot++] = PointLight{};
    }
    return lights;
}

// Moon beam, spotlight and fog for the Library frame.
// Spec, Lighting: the directional light (moonlight through the medieval window) and the
// spotlight both come from gLibraryLighting, which horror mode and the L key change at run time.
// Called once per frame when the Library is drawn.
void applyLibraryLighting(FrameData& frame, bool orthographic) {
    const sanctum::LibraryLighting& lighting = gLibraryLighting;
    frame.ambient = lighting.ambient;
    frame.sunDir = glm::normalize(lighting.moon.towardsLight);
    frame.sunColor = lighting.moon.enabled ? sanctum::displayToLinear(lighting.moon.color) * lighting.moon.intensity : glm::vec3(0.0F); // directional light colour; black when switched off
    frame.sunWindowCount = 1; // the medieval window: the wall plane x = windowPlaneX, axes z and y
    frame.sunWindowPlane = {1.0F, 0.0F, 0.0F, lighting.moon.windowPlaneX};
    frame.sunWindowU = {0.0F, 0.0F, 1.0F};
    frame.sunWindowV = {0.0F, 1.0F, 0.0F};
    frame.sunWindows[0] = {lighting.moon.windowCenter, lighting.moon.windowHalfSize};
    frame.sunWindowSoft = lighting.moon.edgeSoftness;
    frame.spotOn = lighting.spot.enabled;
    frame.spotPos = lighting.spot.position;
    frame.spotDir = glm::normalize(lighting.spot.target - lighting.spot.position);
    frame.spotColor = sanctum::displayToLinear(lighting.spot.color) * lighting.spot.intensity;
    frame.spotCos = {std::cos(glm::radians(lighting.spot.innerDegrees)), std::cos(glm::radians(lighting.spot.outerDegrees))}; // the shader compares cosines, so pass cos(inner) and cos(outer)
    frame.spotAtten = lighting.spot.attenuation.asVec3();
    frame.fogColor = sanctum::displayToLinear(lighting.fogColor);
    // The fixed views look from far outside the hall (an orthographic camera tens of metres
    // away), where distance fog would hide the whole room: fog is for the perspective views.
    frame.fogDensity = orthographic ? 0.0F : lighting.fogDensity;
}

// The storm over the Library: all its values are in gStorm.config() (StormConfig).
// gStorm decides when lightning strikes and how bright the flash is (StormSystem.cpp);
// gStormAudio plays the rain loop and thunder (StormAudio.cpp).
sanctum::StormSystem gStorm;

sanctum::StormAudio gStormAudio;

// Thunder, called StormConfig::thunderMin..MaxSeconds after each flash. It plays at once;
// delaySeconds says how long that was: a longer wait is a farther, quieter strike.
void playThunder(float delaySeconds) {
    const sanctum::StormConfig& config = gStorm.config();
    const float span = std::max(config.thunderMaxSeconds - config.thunderMinSeconds, 1e-3F);
    const float distanceFraction = std::clamp((delaySeconds - config.thunderMinSeconds) / span, 0.0F, 1.0F); // 0 = near (short delay), 1 = far (long delay)
    gStormAudio.thunder(config.thunderNearVolume + (config.thunderFarVolume - config.thunderNearVolume) * distanceFraction); // linear blend between the near and far volumes
}

// StormConfig stores colours as plain float arrays; this turns one into a glm::vec3.
glm::vec3 stormColor(const std::array<float, 3>& rgb) { return {rgb[0], rgb[1], rgb[2]}; }

// The lightning light and the raised ambient, while a flash is lit. The light comes in through
// the openings of the wall the bolt is behind.
// Called each frame while drawing the Library, after applyLibraryLighting(). Fills the
// lightning uniforms of `frame` (flash direction, colour, window mask) and raises the ambient.
void applyStormLighting(FrameData& frame) {
    const float flash = gStorm.flash();
    if (flash <= 0.0F) return;
    const sanctum::StormConfig& config = gStorm.config();
    const auto& windows = sanctum::libraryStormWindows();
    const sanctum::StormWindow& struck = windows[static_cast<std::size_t>(gStorm.windowIndex())];
    const bool sideWall = struck.wall == sanctum::StormWall::East || struck.wall == sanctum::StormWall::West;
    // East and west: the plane x = wall, openings in (z, y). South and north: z, in (x, y).
    const glm::vec3 normal = sideWall ? glm::vec3(1.0F, 0.0F, 0.0F) : glm::vec3(0.0F, 0.0F, 1.0F);
    const glm::vec3 along = sideWall ? glm::vec3(0.0F, 0.0F, 1.0F) : glm::vec3(1.0F, 0.0F, 0.0F);
    const bool positive = struck.wall == sanctum::StormWall::East || struck.wall == sanctum::StormWall::South;
    const float outwardSign = positive ? 1.0F : -1.0F;
    float planeOffsetSum = 0.0F;
    int count = 0;
    for (const sanctum::StormWindow& window : windows) {
        if (window.wall != struck.wall || count >= static_cast<int>(frame.flashWindows.size())) continue;
        const glm::vec3 center = toGlm(window.center);
        frame.flashWindows[static_cast<std::size_t>(count)] = {glm::dot(center, along), center.y, window.halfWidth,
                                                               window.halfHeight};
        planeOffsetSum += glm::dot(center, normal);
        ++count;
    }
    frame.flashWindowCount = count;
    frame.flashPlane = glm::vec4(normal, planeOffsetSum / static_cast<float>(std::max(count, 1))); // average wall position of the struck windows = the mask plane
    frame.flashU = along;
    frame.flashDir = glm::normalize(normal * (outwardSign * config.lightOutward) + along * config.lightAlong + glm::vec3(0.0F, 1.0F, 0.0F));
    frame.flashColor = sanctum::displayToLinear(stormColor(config.lightColor)) * config.lightIntensity * flash;
    frame.ambient = glm::mix(frame.ambient, stormColor(config.ambient), flash); // blend ambient towards the storm ambient by flash strength
}

// Forward declarations: these are defined further down (interaction section) but used earlier.
float interactionEnvelope();
float interactionProgress();
glm::vec3 interactionPoint(sanctum::InteractionId id);
glm::vec3 interactionGreen();
glm::vec3 interactionGreenDisplay();

// Horror mode: the chandelier swings slowly on its own (Spec, Horror: objects animate on their
// own). Returns a rotation about the chandelier's hanging point, two sine waves of different
// speeds around X and Z. Returns the identity matrix when horror mode is off.
glm::mat4 libraryChandelierSway() {
    if (!gHorrorEnabled) return glm::mat4(1.0F);
    const glm::vec3 pivot{0.0F, sanctum::libraryChandelierVaultY, sanctum::libraryDeskZ()};
    const float swayX = glm::radians(gHorrorConfig.objectTiltDegrees) * std::sin(gHorrorTime * 0.65F);
    const float swayZ = glm::radians(gHorrorConfig.objectTiltDegrees * 0.7F) * std::cos(gHorrorTime * 0.48F);
    glm::mat4 transform = glm::translate(glm::mat4(1.0F), pivot);
    transform = glm::rotate(transform, swayX, glm::vec3(1.0F, 0.0F, 0.0F));
    transform = glm::rotate(transform, swayZ, glm::vec3(0.0F, 0.0F, 1.0F));
    return glm::translate(transform, -pivot); // move pivot to the origin, rotate, move back = rotate about the pivot
}

// Draws the Library's code-built extras with the scene shader: iron candle stands, the
// chandelier chain, wall brackets and the glowing green door rim. `cut` says which parts the
// current fixed view hides. Called each frame from the Library scene draw. (The hall and the
// props are imported models, drawn elsewhere.)
void drawLibrary(const sanctum::RoomCutaway& cut) {
    namespace props = sanctum::library_props;
    const sanctum::LibraryLighting& lighting = gLibraryLighting;

    // Iron floor candelabras beside the west and east apse columns (candle_light models sit on top).
    const Material iron{glm::vec3(1.0F), 0.35F, 0.0F, renderer.ironTex};
    const float standHeight = props::candelabraHeight;
    for (const glm::vec3 standBase : {props::candelabraBase(), glm::vec3(5.38F, 0.0F, 10.12F)}) {
        renderer.box(standBase + glm::vec3(0.0F, 0.03F, 0.0F), {0.2F, 0.03F, 0.2F}, iron);
        renderer.box(standBase + glm::vec3(0.0F, standHeight * 0.5F, 0.0F), {0.025F, standHeight * 0.5F, 0.025F}, iron);
        renderer.box(standBase + glm::vec3(0.0F, standHeight - 0.02F, 0.0F), {0.24F, 0.02F, 0.025F}, iron);
    }

    // Thin iron chain connecting the chandelier's rod up to the nave vault (hidden in Top view).
    if (!cut.hideCeiling) {
        const glm::mat4 sway = libraryChandelierSway(); // the chain sways with the chandelier in horror mode
        const float z = sanctum::libraryDeskZ();
        int linkIndex = 0;
        for (float y = 6.16F; y <= 10.02F; y += 0.11F, ++linkIndex) {
            const float yaw = (linkIndex % 2 == 0) ? 0.0F : glm::half_pi<float>(); // alternate links turn 90 degrees, like a real chain
            glm::mat4 linkTransform = sway * glm::translate(glm::mat4(1.0F), {0.0F, y, z});
            linkTransform = glm::rotate(linkTransform, yaw, glm::vec3(0.0F, 1.0F, 0.0F));
            linkTransform = glm::scale(linkTransform, glm::vec3(0.045F, 0.13F, 0.020F));
            renderer.draw(renderer.cube, linkTransform, iron);
        }
    }

    // Iron wall/shelf brackets holding each pier and bookcase candle_light model.
    for (const LibraryCandleInstance& candle : libraryExtraCandleInstances) {
        if (!candle.hasWallBracket) continue;
        const glm::vec3 wallNormal(candle.wallNormalX, 0.0F, candle.wallNormalZ);
        renderer.box(candle.base - wallNormal * 0.12F + glm::vec3(0.0F, -0.02F, 0.0F),
                     {std::fabs(wallNormal.x) > 0.5F ? 0.14F : 0.12F, 0.02F, std::fabs(wallNormal.z) > 0.5F ? 0.14F : 0.12F}, iron);
        renderer.box(candle.base + glm::vec3(0.0F, -0.09F, 0.0F), {0.02F, 0.08F, 0.02F}, iron);
    }

    // Green rim around the east (entrance) door: thin emissive strips, unlit and unfogged.
    // The Side view cuts the +X wall away and the Top view everything above the aisle ceiling.
    const sanctum::EntranceLight& entrance = lighting.entranceLight;
    if (entrance.enabled && !cut.hideRightWall) {
        const Material rim{sanctum::displayToLinear(entrance.color), 0.5F, entrance.rimEmissive * (0.6F + 0.4F * entrancePulse()),
                           renderer.doorRimTex};
        const float x = props::doorX() - entrance.rimThickness;
        const float centerZ = props::doorCenterZ();
        const float halfWidth = props::doorHalfWidth();
        const float bottom = props::doorBottom();
        const float top = props::doorTop();
        const float thickness = entrance.rimThickness;
        for (float side : {-1.0F, 1.0F}) {
            renderer.box({x, (bottom + top) * 0.5F, centerZ + side * halfWidth}, {thickness, (top - bottom) * 0.5F, thickness}, rim);
        }
        if (!cut.hideCeiling) {
            renderer.box({x, top, centerZ}, {thickness, thickness, halfWidth + thickness}, rim);
        }
        renderer.box({x, bottom + 0.01F, centerZ}, {thickness, 0.01F, halfWidth}, rim); // threshold glow
    }
}

// Library books interaction (Spec, Object Interactions): while it runs, a code-built book rises,
// grows, spins and opens its covers above the book set, then goes back. Uses the interaction's
// progress (0..1) and envelope (up then down). Does nothing when another interaction is active.
void drawRisingLibraryBook() {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::LibraryBooks)) return;
    const auto& bookSettings = gInteractionConfig.objects[static_cast<std::size_t>(sanctum::InteractionId::LibraryBooks)];
    const float progress = interactionProgress();
    const float pulse = interactionEnvelope();
    const float size = 1.0F + bookSettings.scaleAmount * pulse; // scale animation
    const float spin = glm::radians(bookSettings.rotationDegrees) * progress; // rotation animation
    const float open = glm::radians(gInteractionConfig.bookOpenDegrees) * pulse; // covers open by this angle
    const glm::vec3 center = toGlm(sanctum::libraryBookSetCenter()) + glm::vec3(0.0F, 0.22F + bookSettings.rise * pulse, 0.0F);
    const float halfWidth = gInteractionConfig.bookHalfWidth * size;
    const float halfDepth = gInteractionConfig.bookHalfDepth * size;
    const Material pages{glm::vec3(1.0F), 0.75F, bookSettings.emissiveAmount * pulse, renderer.parchmentTex};
    const Material cover{glm::vec3(1.0F), 0.55F, bookSettings.emissiveAmount * pulse, renderer.leatherTex};
    renderer.box(center, {halfWidth, 0.012F * size, halfDepth}, pages, spin);
    renderer.box(center + glm::vec3(-halfWidth * 0.55F, 0.015F * size, 0.0F),
                 {halfWidth * 0.48F, 0.008F * size, halfDepth * 1.04F}, cover, spin - open);
    renderer.box(center + glm::vec3(halfWidth * 0.55F, 0.015F * size, 0.0F),
                 {halfWidth * 0.48F, 0.008F * size, halfDepth * 1.04F}, cover, spin + open);
}

// ---------------------------------------------------------------------------
// Relic Room: code-built shell, model table, location pictures, lighting
// ---------------------------------------------------------------------------

// The code-built parts of the Relic Room, uploaded as three meshes by material: stone, night
// sky and cave rock. build() runs once from main(); the meshes are drawn every frame.
struct RelicRoomShell {
    sanctum::RoomMesh stone; // walls, niches, window frames, mullions, arches, spellbook block
    sanctum::RoomMesh sky;   // night-sky quads behind the windows
    sanctum::RoomMesh rock;  // the cave ceiling and its stalactites (rocktop material)

    // Built once at startup from the room layout (lectern block, picture arches, cave ceiling,
    // and solid rocktop backing quads 0.3 m behind the four cave wall scans).
    void build() {
        using sanctum::ShellPart;
        sanctum::RoomBuilder builder;

        // Solid rocktop backing behind the four cave wall scans (0.3 m behind the deepest recess)
        // so holes in the photogrammetry scan show dark rock instead of the clear colour.
        constexpr float backX = 16.85F;
        constexpr float backZ = 19.85F;
        constexpr float backHeight = 9.0F;
        constexpr float backThickness = 0.25F;
        // Each wall: {start corner, direction along the wall, inward direction, length, height,
        // thickness}, no niches. setPart() tags the following geometry so the fixed views can hide it.
        builder.setMaterial(sanctum::RoomMaterial::Rock);
        builder.setPart(ShellPart::Always);
        builder.addWallWithNiches({{-backX, 0.0F, -backZ}, {1, 0, 0}, {0, 0, 1}, 2.0F * backX, backHeight, backThickness}, {}); // North
        builder.addWallWithNiches({{-backX, 0.0F, -backZ}, {0, 0, 1}, {1, 0, 0}, 2.0F * backZ, backHeight, backThickness}, {}); // West
        builder.setPart(ShellPart::FrontWall); // hidden by the Front view
        builder.addWallWithNiches({{-backX, 0.0F, backZ}, {1, 0, 0}, {0, 0, -1}, 2.0F * backX, backHeight, backThickness}, {}); // South
        builder.setPart(ShellPart::RightWall); // hidden by the Side view
        builder.addWallWithNiches({{backX, 0.0F, -backZ}, {0, 0, 1}, {-1, 0, 0}, 2.0F * backZ, backHeight, backThickness}, {}); // East

        // Dark rock ceiling border bridging the cave ceiling (x +-12, z +-15) to the backing walls.
        const sanctum::SceneLayout& room = NavigationController::layoutFor(SceneId::RelicRoom);
        builder.setPart(ShellPart::Ceiling);
        constexpr float rimY = 8.4F;
        constexpr float rimThickness = 0.1F;
        builder.addBox({0.0F, rimY + rimThickness, (-backZ + room.minZ) * 0.5F}, {backX, rimThickness, (room.minZ - (-backZ)) * 0.5F});
        builder.addBox({0.0F, rimY + rimThickness, (room.maxZ + backZ) * 0.5F}, {backX, rimThickness, (backZ - room.maxZ) * 0.5F});
        builder.addBox({(-backX + room.minX) * 0.5F, rimY + rimThickness, 0.0F}, {(room.minX - (-backX)) * 0.5F, rimThickness, (room.maxZ - room.minZ) * 0.5F});
        builder.addBox({(room.maxX + backX) * 0.5F, rimY + rimThickness, 0.0F}, {(backX - room.maxX) * 0.5F, rimThickness, (room.maxZ - room.minZ) * 0.5F});
        builder.setMaterial(sanctum::RoomMaterial::Stone);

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
            for (const sanctum::CaveVertex& vertex : cave.vertices) {
                positions.push_back(toGlm(vertex.position));
                normals.push_back(toGlm(vertex.normal));
                uvs.emplace_back(vertex.u, vertex.v);
            }
            builder.setPart(ShellPart::Ceiling);
            builder.setMaterial(sanctum::RoomMaterial::Rock);
            builder.addMesh(positions, normals, uvs, cave.indices); // add the generated cave vault as one ceiling mesh
            builder.setMaterial(sanctum::RoomMaterial::Stone);
            std::printf("Relic Room cave ceiling: %zu vertices (%zu in the grid), %zu triangles, %zu stalactites; "
                        "rock down to %.2f m, lowest stalactite tip %.2f m\n",
                        cave.vertices.size(), cave.ceilingVertexCount, cave.indices.size() / 3,
                        sanctum::relicStalactites().size(), cave.lowestCeiling, cave.lowestTip);
        }

        builder.setPart(ShellPart::Always);
        // The spellbook's lectern-height block. (The central altar is the stone column model.)
        builder.addBox({-6.0F, 0.525F, 9.0F}, {0.35F, 0.525F, 0.3F}, glm::radians(-33.7F));
        // Pictures 2-4 are framed by stone arches around their openings (picture 1 by the
        // downloaded pillar model).
        for (const sanctum::LocationPicture& picture : sanctum::relicRoomPictures()) {
            if (!picture.frameModel.empty()) continue;
            builder.addArch({picture.center.x, 0.0F, picture.center.z}, toGlm(picture.normal), picture.width,
                      picture.center.y + picture.height * 0.5F, sanctum::pictureArchFrameWidth,
                      sanctum::pictureArchDepth);
        }

        stone = builder.upload(sanctum::RoomMaterial::Stone); // copy each material's triangles to the GPU (VAO/VBO/EBO)
        sky = builder.upload(sanctum::RoomMaterial::Sky);
        rock = builder.upload(sanctum::RoomMaterial::Rock);
        std::printf("Relic Room shell: %zu stone triangles, %zu sky triangles\n",
                    builder.triangleCount(sanctum::RoomMaterial::Stone), builder.triangleCount(sanctum::RoomMaterial::Sky));
    }
};

RelicRoomShell relicShell;

// All Relic Room light values (see RelicRoomLighting.hpp), mutable for horror mode like
// gLibraryLighting; read every frame.
sanctum::RelicRoomLighting gRelicRoomLighting = sanctum::makeRelicRoomLighting();

// The seven candles, then the altar's uplight.
constexpr std::size_t relicPointLightCount = std::tuple_size_v<decltype(gRelicRoomLighting.candles)> + 1;
static_assert(relicPointLightCount <= 8, "the lighting shader holds at most MAX_LIGHTS = 8 point lights");

// The seven candles and the uplight, evaluated every frame (flicker uses gTime).
// Spec, Lighting (point lights). Returns a static array, rebuilt each frame by the Relic Room
// draw. During the chest interaction slot 0 becomes a green-gold glow rising from the chest.
const std::array<PointLight, relicPointLightCount>& relicRoomLights() {
    static std::array<PointLight, relicPointLightCount> lights{};
    const sanctum::RelicRoomLighting& lighting = gRelicRoomLighting;
    for (std::size_t i = 0; i < lighting.candles.size(); ++i) {
        const sanctum::CandleLight& candle = lighting.candles[i];
        lights[i] = {candle.position, sanctum::displayToLinear(candle.color) * candle.intensity * candleFlicker(candle), candle.attenuation.asVec3()};
    }
    const sanctum::LampLight& uplight = lighting.uplight;
    lights[lighting.candles.size()] = {uplight.position, uplight.enabled ? sanctum::displayToLinear(uplight.color) * uplight.intensity : glm::vec3(0.0F),
                                uplight.attenuation.asVec3()};
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicChest)) {
        const float pulse = interactionEnvelope();
        if (pulse > 0.001F) {
            const auto& chestColor = gInteractionConfig.chestGoldGreen;
            const glm::vec3 displayColor = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{chestColor[0], chestColor[1], chestColor[2]};
            const sanctum::Vec3 chestPosition = sanctum::relicChestPosition();
            // Reuse slot 0 (distant west-niche candle) so MAX_LIGHTS = 8 stays intact.
            lights[0] = {{chestPosition.x - 0.10F, 0.55F + gInteractionConfig.chestGlowRise * pulse, chestPosition.z},
                         sanctum::displayToLinear(displayColor) * (gInteractionConfig.chestLightIntensity * pulse),
                         {1.0F, 0.6F, 1.4F}};
        }
    }
    return lights;
}

// Overhead cave-ceiling moonlight, the altar spotlight and the fog.
// Spec, Lighting: the directional moonlight (masked to a square opening in the ceiling plane)
// and the altar spotlight for the Relic Room. Called once per frame when the Relic Room is drawn.
void applyRelicRoomLighting(FrameData& frame, bool orthographic) {
    const sanctum::RelicRoomLighting& lighting = gRelicRoomLighting;
    const sanctum::RelicMoonLight& moon = lighting.moon;
    frame.ambient = lighting.ambient;
    frame.sunDir = glm::normalize(moon.towardsLight);
    frame.sunColor = moon.enabled ? sanctum::displayToLinear(moon.color) * moon.intensity : glm::vec3(0.0F);
    // Skylight opening in the ceiling plane y = windowPlaneX (axes X and Z).
    frame.sunWindowCount = 1;
    frame.sunWindowPlane = {0.0F, 1.0F, 0.0F, moon.windowPlaneX};
    frame.sunWindowU = {1.0F, 0.0F, 0.0F};
    frame.sunWindowV = {0.0F, 0.0F, 1.0F};
    frame.sunWindows[0] = {0.0F, 0.0F, moon.windowHalfSize};
    frame.sunWindowSoft = moon.edgeSoftness;
    frame.spotOn = lighting.spot.enabled;
    frame.spotPos = lighting.spot.position;
    frame.spotDir = glm::normalize(lighting.spot.target - lighting.spot.position);
    frame.spotColor = sanctum::displayToLinear(lighting.spot.color) * lighting.spot.intensity;
    frame.spotCos = {std::cos(glm::radians(lighting.spot.innerDegrees)), std::cos(glm::radians(lighting.spot.outerDegrees))};
    frame.spotAtten = lighting.spot.attenuation.asVec3();
    frame.fogColor = sanctum::displayToLinear(lighting.fogColor);
    // As in the Library, fog is for the perspective views: the fixed views look from far away.
    frame.fogDensity = orthographic ? 0.0F : lighting.fogDensity;
}

// Seven iron stands hold textured code-built candles (distinct from the Library's candle_light model).
// Draws the stands and candles with the scene shader; each flame ball glows with its candle's
// flicker. During the altar interaction it also draws the spinning, pulsing green relic gem
// above the altar (Spec, Object Interactions: rotation + scaling + colour change).
// Called each frame from the Relic Room draw.
void drawRelicRoomCandles() {
    namespace props = sanctum::relic_props;
    const sanctum::RelicRoomLighting& lighting = gRelicRoomLighting;
    const Material iron{glm::vec3(1.0F), 0.35F, 0.0F, renderer.ironTex};
    const Material wax{glm::vec3(1.0F), 0.55F, 0.0F, renderer.waxTex};
    const std::array<glm::vec3, 7> stands{
        props::nicheCandleBase(), props::altarStandBase(), props::pictureStandBase(), props::spellbookStandBase(),
        props::altarStandNW(),    props::altarStandNE(),   props::altarStandSW()};
    for (std::size_t i = 0; i < stands.size(); ++i) {
        const glm::vec3 base = stands[i];
        const float standHeight = props::standHeight;
        renderer.box(base + glm::vec3(0.0F, 0.03F, 0.0F), {0.15F, 0.03F, 0.15F}, iron);  // foot
        renderer.box(base + glm::vec3(0.0F, standHeight * 0.5F, 0.0F), {0.02F, standHeight * 0.5F, 0.02F}, iron); // shaft
        renderer.box(base + glm::vec3(0.0F, standHeight - 0.015F, 0.0F), {0.12F, 0.015F, 0.12F}, iron); // drip tray
        const glm::vec3 candleBase = base + glm::vec3(0.0F, standHeight, 0.0F);
        renderer.box(candleBase + glm::vec3(0.0F, props::candleHeight * 0.5F, 0.0F),
                     {0.035F, props::candleHeight * 0.5F, 0.035F}, wax);
        renderer.ball(candleBase + glm::vec3(0.0F, props::candleHeight + 0.045F, 0.0F), 0.032F,
                      {srgb(255, 170, 70), 0.5F, 3.0F * candleFlicker(lighting.candles[i]), renderer.waxTex});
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
    const glm::vec3 axisU = glm::normalize(glm::vec3(0.9914F, 0.0247F, 0.1282F));
    const glm::vec3 axisV = glm::normalize(glm::vec3(-0.0187F, 0.9987F, -0.0473F));
    const glm::vec3 axisN = glm::normalize(glm::cross(axisU, axisV));
    const glm::mat4 upright = glm::transpose(glm::mat4( // rows = the scan's measured axes, so this rotates the scan's axes onto X, Y, Z
        glm::vec4(axisU, 0.0F), glm::vec4(axisV, 0.0F), glm::vec4(axisN, 0.0F), glm::vec4(0.0F, 0.0F, 0.0F, 1.0F)));
    const float scaleFactor = height / 11.04F; // 11.04 = the scan's measured height in its own units
    glm::mat4 transform = glm::translate(glm::mat4(1.0F), wallFrontFloorPoint);
    transform = glm::rotate(transform, wallYawRadians, glm::vec3(0.0F, 1.0F, 0.0F));
    transform = glm::scale(transform, glm::vec3(scaleFactor));
    transform = glm::translate(transform, glm::vec3(-20.36F, 6.70F, 2.43F));
    return transform * upright; // first stand the scan upright, then centre, scale, turn and place it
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
    style.keepBox = {0.0F, 0.0F, 16.85F, 19.85F}; // discard scan pieces outside the rock backing box
    style.clip = {0.0F, 1.0F, 0.0F, 9.0F}; // and anything above 9 m
    for (const WallPlacement& wall : walls) {
        if (wall.hidden) continue;
        models.draw(models.caveWall, caveWallPlacement(wall.frontPos, 9.5F, wall.yawRadians), pass, style);
    }
}

// How a Library model's glass takes the lightning (the hall's windows and the medieval window).
// Called for every Library model draw: only the hall (room shell) and the medieval window are
// changed; other models return untouched.
void styleStormGlass(ModelStyle& style, const sanctum::ModelSlot& slot) {
    const sanctum::StormConfig& config = gStorm.config();
    if (slot.roomShell) {
        style.windowKind = 1;
    } else if (slot.path == "models/stylized_medieval_window/scene.gltf") {
        const sanctum::MoonLight& moon = gLibraryLighting.moon;
        style.windowKind = 2;
        style.windowRect = {moon.windowCenter, moon.windowHalfSize};
    } else {
        return;
    }
    style.flashLevel = gStorm.flash();
    style.windowFlash = sanctum::displayToLinear(stormColor(config.windowColor)) * config.windowEmissive * style.flashLevel;
    style.flashAlpha = config.windowAlpha;
}

// Interaction animation helpers. Each interaction first moves the camera (transitionSeconds),
// then animates for `duration` seconds.
// interactionEnvelope(): 0 -> 1 -> 0 over the animation (sin(pi * t)), so objects move out and
// come back to their starting state at the end (Spec, Object Interactions: the object returns
// to its initial position, colour and size). 0 when no interaction is running.
float interactionEnvelope() {
    if (gActiveInteraction < 0) return 0.0F;
    const float elapsed = gInteractionElapsed - gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)].camera.transitionSeconds;
    const auto& settings = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    const float progress = std::clamp(elapsed / std::max(settings.duration, 0.01F), 0.0F, 1.0F);
    return std::sin(glm::pi<float>() * progress);
}
// interactionProgress(): 0 -> 1 linearly over the animation (used for one-way spins).
float interactionProgress() {
    if (gActiveInteraction < 0) return 0.0F;
    const auto& settings = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    return std::clamp((gInteractionElapsed - settings.camera.transitionSeconds) / std::max(settings.duration, 0.01F), 0.0F, 1.0F);
}
// The magic green used by interactions: linear (for shaders) and display (0-1 sRGB) versions.
glm::vec3 interactionGreen() {
    return sanctum::displayToLinear(interactionGreenDisplay());
}
glm::vec3 interactionGreenDisplay() {
    const auto& rgb = gInteractionConfig.magicGreen;
    return {rgb[0], rgb[1], rgb[2]};
}
// Spellbook interaction: how far the flying book moves towards the player's chest height,
// limited to spellbookFlightLimit metres and scaled by the envelope (flies out and back).
glm::vec3 relicSpellbookFlightOffset() {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::RelicSpellbook)) return {};
    const auto& camera = gInteractionConfig.objects[static_cast<std::size_t>(sanctum::InteractionId::RelicSpellbook)].camera;
    glm::vec3 offset = gInteractionPlayerPosition + glm::vec3(0.0F, 1.25F, 0.0F) - interactionPoint(sanctum::InteractionId::RelicSpellbook);
    const float length = glm::length(offset);
    if (length > camera.spellbookFlightLimit && length > 0.0F) offset *= camera.spellbookFlightLimit / length;
    return offset * interactionEnvelope();
}
// Torch interaction: the torch's light factor. Goes 1 -> 0 over the first 55% (snuffed out),
// then relights with an overshoot (sin bump) back to 1. Returns 1 when the torch is not active.
float torchInteractionLight() {
    const float progress = interactionProgress();
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::LibraryTorch)) return 1.0F;
    if (progress <= 0.55F) return 1.0F - progress / 0.55F;
    const float relight = (progress - 0.55F) / 0.45F;
    return relight + 0.7F * std::sin(glm::pi<float>() * relight);
}

// Model matrix for a table entry (spinning entries turn with gTime), including the current
// interaction and the slow autonomous motion used by horror mode.
// Called for every model in drawRoomModels() and drawLibraryWindowFrames(), and by
// checkLibraryTablePlacement().
// Spec, Object Interactions: the active object rises / spins / scales / flies with the envelope.
// Spec, Horror: books drift and tilt, the table and pillar rock, the chandelier sways.
glm::mat4 placeSlot(const sanctum::Model& model, const sanctum::ModelSlot& slot) {
    const float yaw = glm::radians(slot.yawDegrees + slot.spinDegreesPerSecond * gTime);
    const glm::vec3 position = toGlm(slot.position);
    glm::mat4 result = slot.mode == sanctum::SizeMode::Height ? standModel(model, position, slot.size, yaw, slot.stretchZ)
                                                              : centerModel(model, position, slot.size, yaw, slot.scaleY);
    float rise = 0.0F;
    float spin = 0.0F;
    float scale = 0.0F;
    glm::vec3 offset{};
    float flip = 0.0F;
    const float pulse = interactionEnvelope();
    if (gActiveInteraction >= 0) {
        const auto id = static_cast<sanctum::InteractionId>(gActiveInteraction);
        const auto& settings = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
        const bool library = id <= sanctum::InteractionId::LibraryTable; // Library interactions come first in the enum
        if ((library && slot.path == "models/magic_book_set/scene.gltf" && id == sanctum::InteractionId::LibraryBooks) ||
            (library && slot.path == "models/torch/scene.gltf" && id == sanctum::InteractionId::LibraryTorch) ||
            (library && slot.path == "models/candle_light/scene.gltf" && id == sanctum::InteractionId::LibraryCandle) ||
            (library && slot.path == "models/wooden_table/scene.gltf" && id == sanctum::InteractionId::LibraryTable) ||
            (!library && slot.path == "models/stone_column/scene_altar.gltf" && id == sanctum::InteractionId::RelicAltar) ||
            (!library && slot.path == "models/magic_ring_-_green/scene.gltf" && id == sanctum::InteractionId::RelicCircle) ||
            (!library && slot.path == "models/flying_magic_book/scene.gltf" && id == sanctum::InteractionId::RelicSpellbook) ||
            (!library && slot.path == "models/medevial_pillar/scene.gltf" && id == sanctum::InteractionId::RelicFrame) ||
            (!library && slot.path == "models/treasure_chest/scene.gltf" && id == sanctum::InteractionId::RelicChest)) {
            rise = settings.rise * pulse;
            spin = glm::radians(settings.rotationDegrees) * pulse;
            scale = settings.scaleAmount * pulse;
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
                const float progress = interactionProgress();
                const float snuff = progress <= 0.55F ? (progress / 0.55F) : std::max(0.0F, 1.0F - (progress - 0.55F) / 0.45F); // 0 -> 1 -> 0: the torch shrinks while snuffed, then grows back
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
        result = glm::translate(glm::mat4(1.0F), offset + glm::vec3(0.0F, rise, 0.0F)) * // read right to left: to pivot space, scale, spin (Y), flip (X), back, then lift / fly
                 toPivot * glm::rotate(glm::mat4(1.0F), flip, glm::vec3(1.0F, 0.0F, 0.0F)) *
                 glm::rotate(glm::mat4(1.0F), spin, glm::vec3(0.0F, 1.0F, 0.0F)) *
                 glm::scale(glm::mat4(1.0F), glm::vec3(1.0F + scale)) * fromPivot * result;
    }
    return result;
}

// World-space bounding box of a placed model (its local box's 8 corners, transformed).
// Writes the result into minCorner / maxCorner. Used only by checkLibraryTablePlacement().
void placedBounds(const sanctum::Model& model, const glm::mat4& placement, glm::vec3& minCorner, glm::vec3& maxCorner) {
    minCorner = glm::vec3(1e30F);
    maxCorner = glm::vec3(-1e30F);
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner{(i & 1) ? model.boundsMax.x : model.boundsMin.x, (i & 2) ? model.boundsMax.y : model.boundsMin.y, // bits of i pick min or max on each axis -> the 8 box corners
                               (i & 4) ? model.boundsMax.z : model.boundsMin.z};
        const glm::vec3 worldCorner = glm::vec3(placement * glm::vec4(corner, 1.0F));
        minCorner = glm::min(minCorner, worldCorner);
        maxCorner = glm::max(maxCorner, worldCorner);
    }
}

// Startup check that the book set rests on the reading table: its lowest point must be the
// tabletop (the table's highest point) within 1 mm. Yaw does not change heights, so the
// transformed boxes give exact y values.
// Prints the result to the console only (debug check at start-up, called from main()).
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
    const auto tableIndex = static_cast<std::size_t>(table);
    const auto booksIndex = static_cast<std::size_t>(books);
    glm::vec3 tableMin, tableMax, booksMin, booksMax;
    placedBounds(models.libraryModels[tableIndex], placeSlot(models.libraryModels[tableIndex], slots[tableIndex]), tableMin, tableMax);
    placedBounds(models.libraryModels[booksIndex], placeSlot(models.libraryModels[booksIndex], slots[booksIndex]), booksMin, booksMax);
    const float gapMm = (booksMin.y - tableMax.y) * 1000.0F;
    std::printf("Library table: x [%.3f, %.3f] y [%.3f, %.3f] z [%.3f, %.3f] m\n", tableMin.x, tableMax.x, tableMin.y, tableMax.y, tableMin.z, tableMax.z);
    std::printf("Book set: min y %.4f m, table top %.4f m, gap %.2f mm (%s)\n", booksMin.y, tableMax.y, gapMm,
                std::fabs(gapMm) <= 1.0F ? "OK, resting on the table" : "WRONG: floating or sinking");
}

// A room model cannot drop single walls like the code-built shells, so the fixed views cut it
// with a plane instead (a section view): Top removes everything above the aisle ceiling,
// Front the +Z wall and apse, Side the +X wall and its bookcases. Planes sit just inside the
// walk limits so the player and everything walkable stay visible.
// Returns the plane as (normal xyz, offset w); the model shader discards fragments with
// dot(normal, position) > w. Spec, View Buttons: each fixed view frames the whole scene.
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
// Spec, Object Interactions: the active interactive object is tinted green / glows here
// (colour change), on top of the movement from placeSlot().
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
                    const sanctum::CandleLight& candle = gLibraryLighting.candles[0];
                    style.emissive = 4.0F * candleFlicker(candle);
                    style.additive = true;
                }
                if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryCandle)) {
                    const auto& glowColor = gInteractionConfig.candleGlow;
                    style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear({glowColor[0], glowColor[1], glowColor[2]}), interactionEnvelope());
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
                    const sanctum::CandleLight& chandelierLight = gLibraryExtraCandles[4];
                    const float horrorScale = chandelierLight.intensity / 3.2F; // 3.2 = normal intensity; horror mode changes it
                    style.tint = sanctum::displayToLinear(chandelierLight.color);
                    style.emissive = 2.2F * horrorScale * candleFlicker(chandelierLight);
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
            const sanctum::Vec3 ceilingCenter = sanctum::relicCeilingCenter();
            style.keepBox = {ceilingCenter.x, ceilingCenter.z, sanctum::relicCeilingHalfSize, sanctum::relicCeilingHalfSize};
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
            const auto& chestColor = gInteractionConfig.chestGoldGreen;
            const glm::vec3 glowDisplayColor = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{chestColor[0], chestColor[1], chestColor[2]};
            style.tint = glm::mix(glm::vec3(1.0F), sanctum::displayToLinear(glowDisplayColor), 0.65F * pulse);
            style.emissive = gInteractionConfig.objects[8].emissiveAmount * pulse;
            if (models.chestLidNode >= 0) {
                const float lidOpen =
                    glm::radians(gInteractionConfig.objects[8].rotationDegrees) * pulse;
                glm::mat4 lidTransform = glm::translate(glm::mat4(1.0F), models.chestLidPivot); // rotate the lid about its hinge (model space): to pivot, rotate around X, back
                lidTransform = glm::rotate(lidTransform, -lidOpen, glm::vec3(1.0F, 0.0F, 0.0F));
                lidTransform = glm::translate(lidTransform, -models.chestLidPivot);
                style.animatedNode = models.chestLidNode;
                style.animatedNodeTransform = lidTransform;
            }
        }
        models.draw(model, placeSlot(model, slots[i]), pass, style);
    }
}

// The window sky and the Library entrance mist.
// Two simple unlit effects with their own small shaders: the night sky seen through windows
// (Relic Room clerestory) and the green mist on the Library's entrance floor.
struct EffectsRenderer {
    GLuint skyProgram{};
    GLuint mistProgram{};
    Mesh quad; // unit quad in XY, facing +Z
    GLint sView{-1}, sProj{-1}, sTime{-1};
    GLint mModel{-1}, mView{-1}, mProj{-1}, mColor{-1}, mAlpha{-1}, mTime{-1}, mExposure{-1};

    void init() {
        // Called once from main(): builds both programs, caches their uniforms (s* = sky,
        // m* = mist) and makes a unit quad.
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
        glDepthMask(GL_TRUE); // re-enable depth writes
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
    }

    // Additive green mist on the floor of the entrance bay, from the door into the room.
    // Called each frame from the Library draw, after the opaque geometry.
    void entranceMist(const FrameData& frame) {
        namespace props = sanctum::library_props;
        const sanctum::EntranceLight& entrance = gLibraryLighting.entranceLight;
        if (!entrance.enabled || entrance.mistAlpha <= 0.0F) return;
        const float doorEdgeX = props::doorX();           // UV x = 0 at the door
        const float roomEdgeX = props::eastWallX() - 3.5F; // UV x = 1 well into the hall, so it reads from afar
        const float halfWidth = props::doorHalfWidth() + 0.6F;
        // Unit quad (XY) -> floor: local X along -X (door to room), local Y along Z.
        const glm::mat4 model(glm::vec4(roomEdgeX - doorEdgeX, 0.0F, 0.0F, 0.0F), glm::vec4(0.0F, 0.0F, 2.0F * halfWidth, 0.0F), // matrix built from columns: X axis, Y axis, Z axis, translation
                              glm::vec4(0.0F, 1.0F, 0.0F, 0.0F),
                              glm::vec4((doorEdgeX + roomEdgeX) * 0.5F, props::bayFloor() + 0.04F, props::doorCenterZ(), 1.0F));
        glUseProgram(mistProgram);
        glUniformMatrix4fv(mModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix4fv(mView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(mProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform3fv(mColor, 1, glm::value_ptr(sanctum::displayToLinear(entrance.color) * (0.6F + 0.4F * entrancePulse())));
        glUniform1f(mAlpha, entrance.mistAlpha);
        glUniform1f(mTime, gTime);
        glUniform1f(mExposure, gExposure);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE); // additive blending: the mist adds light, it never darkens
        glDepthMask(GL_FALSE); // transparent pass: test against depth but do not write it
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
    std::error_code error;
    if (std::filesystem::is_directory(source, error)) return source;
#endif
    return std::filesystem::u8path(assetPath(sanctum::portalPicturesFolder));
}

// Dark grey placeholder with "location N" written across it (stb_easy_font, rasterised into
// the pixels), at the opening's aspect ratio so it fills the whole panel.
// Returns the GL texture id and writes the texture size to width / height. Used by
// PictureRenderer::init when a frame has no photo in assets/portals.
GLuint locationPlaceholder(int number, float aspect, int& width, int& height) {
    width = 512;
    height = std::clamp(static_cast<int>(std::lround(512.0F / std::max(aspect, 0.05F))), 64, 2048);
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width * height * 3), 46);
    char text[32]{};
    std::snprintf(text, sizeof(text), "location %d", number);
    static char quads[16 * 1024];
    const int quadCount = stb_easy_font_print(0.0F, 0.0F, text, nullptr, quads, sizeof(quads)); // stb_easy_font turns the text into rectangles (quads) in font units
    const float textWidth = static_cast<float>(stb_easy_font_width(text));
    const float pixelsPerUnit = static_cast<float>(width) * 0.8F / std::max(textWidth, 1.0F); // pixels per font unit
    const float textLeft = static_cast<float>(width) * 0.1F;
    const float textTop = static_cast<float>(height) * 0.5F - 3.5F * pixelsPerUnit; // the font is about 7 units tall
    for (int quadIndex = 0; quadIndex < quadCount; ++quadIndex) {
        const auto* quadVertices = reinterpret_cast<const float*>(quads + quadIndex * 64); // 4 vertices of 16 bytes
        const int left = static_cast<int>(textLeft + quadVertices[0] * pixelsPerUnit); // first vertex = one corner of the rectangle (x at float 0, y at float 1)
        const int top = static_cast<int>(textTop + quadVertices[1] * pixelsPerUnit);
        const int right = static_cast<int>(textLeft + quadVertices[8] * pixelsPerUnit); // third vertex = the opposite corner (floats 8 and 9)
        const int bottom = static_cast<int>(textTop + quadVertices[9] * pixelsPerUnit);
        for (int y = std::max(top, 0); y < std::min(bottom, height); ++y) {
            for (int x = std::max(left, 0); x < std::min(right, width); ++x) {
                // Text rows run top-down; texture rows bottom-up.
                unsigned char* pixel = &pixels[static_cast<std::size_t>(((height - 1 - y) * width + x) * 3)];
                pixel[0] = pixel[1] = pixel[2] = 205;
            }
        }
    }
    GLuint textureId = 0;
    glGenTextures(1, &textureId);
    glBindTexture(GL_TEXTURE_2D, textureId);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D); // smaller copies for distant viewing (trilinear filtering)
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return textureId;
}

// Draws the photos inside the Relic Room's four portal frames (Spec, Scenes: textured models;
// the photos come from assets/portals). Each photo covers its opening without stretching
// (cropped like CSS "cover"), is lit like any surface, and zooms during the frame interaction.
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
        // init(): called once from main(). Builds the program, checks for anisotropic filtering,
        // loads one photo per frame (or a placeholder) and computes each photo's crop.
        program = linkProgram(pictureVertexShader, withLighting(pictureFragmentMain).c_str());
        frameUniforms.cache(program);
        auto locationOf = [this](const char* name) { return glGetUniformLocation(program, name); };
        uModel = locationOf("uModel");
        uImage = locationOf("uImage");
        uCrop = locationOf("uCrop");
        uPanelSize = locationOf("uPanelSize");
        uArch = locationOf("uArch");
        uNormal = locationOf("uNormal");
        uEmissive = locationOf("uEmissive");
        uShimmer = locationOf("uShimmer");
        uTime = locationOf("uTime");

        const auto& pictures = sanctum::relicRoomPictures();
        // Anisotropic filtering (GL 4.6 core, or the EXT/ARB extension): the largest level.
        GLint extensionCount = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
        for (GLint extensionIndex = 0; extensionIndex < extensionCount; ++extensionIndex) {
            const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(extensionIndex)));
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
        for (std::size_t imageIndex = 0; imageIndex < images.size(); ++imageIndex) {
            std::printf("  %zu. %s%s\n", imageIndex + 1, images[imageIndex].filename().string().c_str(),
                        imageIndex < pictures.size() ? "" : "  (not used: only the first 4 are)");
        }
        for (std::size_t i = 0; i < pictures.size(); ++i) {
            const sanctum::LocationPicture& picture = pictures[i];
            Panel panel;
            int imageWidth = 0;
            int imageHeight = 0;
            if (i < images.size()) {
                // Loaded at most 2048 px on its longest side (larger images are halved).
                panel.texture = sanctum::loadTexture(images[i].string().c_str(), true, true, 2048, &imageWidth, &imageHeight);
                if (panel.texture == 0) {
                    std::printf("%s: could not load %s\n", picture.name.c_str(), images[i].filename().string().c_str());
                }
            }
            if (panel.texture == 0) {
                std::printf("%s: no image in assets/%s, showing the \"location %zu\" placeholder\n",
                            picture.name.c_str(), sanctum::portalPicturesFolder, i + 1);
                panel.texture = locationPlaceholder(static_cast<int>(i + 1), picture.width / picture.height, imageWidth, imageHeight);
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
            panel.crop = sanctum::coverPicture(static_cast<float>(imageWidth), static_cast<float>(imageHeight), picture.width, picture.height); // which centred part of the image fills the opening without distortion
            std::printf("%s: image %dx%d covers its %.3f x %.3f m opening, showing %.0f%% x %.0f%% of the image\n",
                        picture.name.c_str(), imageWidth, imageHeight, picture.width, picture.height, panel.crop.width * 100.0F,
                        panel.crop.height * 100.0F);
            panels.push_back(panel);
        }
    }

    // Lit, fogged panels drawn with the opaque geometry (depth tested, front faces only).
    // Called each frame from the Relic Room draw. `quad` is the shared unit quad.
    void draw(const FrameData& frame, const Mesh& quad) {
        applyFrame(program, frameUniforms, frame);
        const sanctum::RelicRoomLighting& lighting = gRelicRoomLighting;
        glUniform1i(uImage, 0);
        const bool zoomPortal = gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicFrame);
        const float portalPulse = zoomPortal ? interactionEnvelope() : 0.0F;
        glUniform1f(uEmissive, lighting.pictureEmissive);
        glUniform1f(uShimmer, lighting.pictureShimmer);
        glUniform1f(uTime, gTime);
        glBindVertexArray(quad.vao);
        glActiveTexture(GL_TEXTURE0);
        const auto& pictures = sanctum::relicRoomPictures();
        for (std::size_t i = 0; i < pictures.size() && i < panels.size(); ++i) {
            const sanctum::LocationPicture& picture = pictures[i];
            const glm::vec3 normal = glm::normalize(toGlm(picture.normal));
            const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0.0F, 1.0F, 0.0F), normal)); // the viewer's right
            // The opening's box, grown by the overlap at the sides and top (its bottom stays on
            // the floor), in the photo's plane just behind the frame's front face.
            const float panelWidth = picture.width + 2.0F * overlap;
            const float panelHeight = picture.height + overlap;
            const glm::vec3 center = toGlm(picture.center) + normal * picture.frontOffset + glm::vec3(0.0F, 0.5F * overlap, 0.0F);
            const glm::mat4 model(glm::vec4(right * panelWidth, 0.0F), glm::vec4(0.0F, panelHeight, 0.0F, 0.0F), glm::vec4(normal, 0.0F), // columns: the quad's X -> right * width, Y -> up * height, Z -> normal, then position
                                  glm::vec4(center, 1.0F));
            glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));
            const float zoom = 1.0F + gInteractionConfig.portalZoomAmount * portalPulse; // frame interaction: show a smaller part of the image = zoom in (Spec, Object Interactions)
            glUniform2f(uCrop, panels[i].crop.width / zoom, panels[i].crop.height / zoom);
            glUniform2f(uPanelSize, panelWidth, panelHeight);
            const float archRadius = 0.5F * picture.width;
            glUniform3f(uArch, picture.height - archRadius, archRadius + overlap, picture.roundTop ? 1.0F : 0.0F); // arch: centre height of the half-disc, its radius, and whether the top is round
            glUniform3fv(uNormal, 1, glm::value_ptr(normal));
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
// Horror feature (Spec, Horror): Doctor Doom stalks the Library, teleporting between spawn
// points on each lightning strike. The decisions (where, when, facing) are in DoomStalker.cpp;
// this section draws him, his halo glow and the scare effects.
sanctum::DoomStalker gDoom;
// Seconds left of the green scare pulse on the screen vignette (Vignette::draw()).
float gDoomVignettePulse = 0.0F;

// Hook for the sound teammate: the scare sting when Doom lands in view.
// Declared here, defined further down (sound section).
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

    // Finds Doom's right-arm bones, raises the arm into the fixed pose (trying both rotation
    // signs and keeping the ones that move the hand forward and up) and stores the palm
    // position for the halo. Called once from initDoom() at start-up.
    void bind(const sanctum::Model& model, const sanctum::DoomStalkerConfig& config) {
        if (!model.loaded) return;
        if (!model.skinned) {
            std::printf("Doom: no GPU skin, drawn in the rest pose; halo at the hand's rest position\n");
            return;
        }
        animator.bind(model);
        // The bones are Mixamo ("mixamorig:RightHand_042_15"): matched by prefix.
        auto findNodeByPrefix = [&model](const char* prefix) {
            for (std::size_t i = 0; i < model.nodes.size(); ++i) {
                if (model.nodes[i].name.rfind(prefix, 0) == 0) return static_cast<int>(i);
            }
            return -1;
        };
        const int arm = findNodeByPrefix("mixamorig:RightArm_");
        const int forearm = findNodeByPrefix("mixamorig:RightForeArm_");
        const int hand = findNodeByPrefix("mixamorig:RightHand_");
        const int middle = findNodeByPrefix("mixamorig:RightHandMiddle1_");
        auto name = [&](int nodeIndex) { return nodeIndex >= 0 ? animator.nodeName(nodeIndex).c_str() : "(missing)"; };
        std::printf("Doom right arm: %s, %s, %s, %s\n", name(arm), name(forearm), name(hand), name(middle));
        if (arm < 0 || forearm < 0 || hand < 0) return;

        const glm::vec3 palmRest =
            middle >= 0 ? (animator.restPosition(hand) + animator.restPosition(middle)) * 0.5F : animator.restPosition(hand);
        // He faces +Z with Y up, so both bends turn about the model's X axis. The signs are
        // picked by trying them: the upper arm must move the hand forward, the forearm up.
        const glm::vec3 lateral(1.0F, 0.0F, 0.0F);
        auto pose = [&](float armSign, float forearmSign) {
            animator.resetPose();
            animator.rotate(arm, animator.rotationAbout(arm, lateral, armSign * config.upperArmRaiseDegrees));
            animator.rotate(forearm, animator.rotationAbout(forearm, lateral, forearmSign * config.forearmBendDegrees));
            animator.update(); // recompute every bone's global matrix after the rotations
            return animator.position(hand);
        };
        const float armSign = pose(1.0F, 0.0F).z >= pose(-1.0F, 0.0F).z ? 1.0F : -1.0F;
        const float forearmSign = pose(armSign, 1.0F).y >= pose(armSign, -1.0F).y ? 1.0F : -1.0F;
        pose(armSign, forearmSign);
        palm = animator.posedPoint(hand, palmRest); // where the rest-pose palm point ends up after the pose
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

// World position of each interactive object (what the camera looks at and where the E-key
// range is measured from). Spec, Object Interactions: each object has its own position.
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
        const Vec3 chestPosition = sanctum::relicChestPosition();
        return {chestPosition.x, chestPosition.y + 0.35F, chestPosition.z};
    }
    case sanctum::InteractionId::Count: break;
    }
    return {};
}

// Builds the object's predefined camera (Spec, Object Interactions: each interactive object has
// its own camera position and angle, and the object fills most of the view). The eye sits
// `distance` metres from the object along the configured direction; the distance depends on the
// aspect ratio so the object fits the screen. Called by startInteraction().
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
    camera.up = glm::length(glm::cross(direction, glm::vec3(0.0F, 1.0F, 0.0F))) < 0.05F // looking straight down: world up would be parallel to the view, so use -Z as up instead
                    ? Vec3{0.0F, 0.0F, -1.0F} : Vec3{0.0F, 1.0F, 0.0F};
    camera.orthographic = false;
    camera.verticalFieldOfViewDegrees = preset.verticalFovDegrees;
    return camera;
}

// Smoothly blends two cameras (eye, target, up, field of view). `amount` 0 = from, 1 = to.
// Used to fly the camera to the object and back (Spec, Object Interactions: the camera moves
// automatically to the preset and later returns to normal navigation).
CameraFrame blendCamera(const CameraFrame& from, const CameraFrame& to, float amount) {
    const float clampedAmount = std::clamp(amount, 0.0F, 1.0F);
    const float eased = clampedAmount * clampedAmount * (3.0F - 2.0F * clampedAmount); // smoothstep easing: starts and ends slowly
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

// Starts interaction `id`: remembers the current view and camera (to return to later), takes
// over the camera with an override and resets the interaction clock. Called by the E-key
// registry (Interactions) when the player is in range and facing the object.
void startInteraction(sanctum::InteractionId id) {
    const auto index = static_cast<int>(id);
    const glm::vec3 player = toGlm(navigation.playerPosition());
    navigation.setCameraShake({}, 0.0F);
    gInteractionSavedView = navigation.view();
    gInteractionSavedPerspective = navigation.perspectiveStyle();
    gInteractionStartCamera = navigation.camera(gAspect);
    gInteractionPresetCamera = interactionPresetCamera(id, gAspect);
    navigation.setCameraOverride(gInteractionStartCamera); // from now on the navigation camera is replaced by ours
    gActiveInteraction = index;
    gInteractionElapsed = 0.0F;
    gInteractionPlayerPosition = player;
}

// One registry per scene; the closest valid target in the active scene wins.
// Spec, Object Interactions: each interactive object has its own distance (range) and viewing
// angle; E only triggers an object when the player is inside both (checked by
// sanctum::InteractableRegistry in Interactable.cpp). Pressing E elsewhere does nothing.
struct Interactions {
    sanctum::InteractableRegistry relicTargets;
    sanctum::InteractableRegistry libraryTargets;

    // Makes one registry entry: name, position, range, angle (from InteractionConfig) and
    // the action to run (startInteraction).
    sanctum::Interactable target(sanctum::InteractionId id, const char* name) {
        const auto& settings = gInteractionConfig.objects[static_cast<std::size_t>(id)];
        const glm::vec3 point = interactionPoint(id);
        return {name, {point.x, point.y, point.z}, settings.range, settings.angleDegrees, [id] { startInteraction(id); }};
    }

    void init() {
        // Doom: moved and switched on and off by updateDoom(); E makes him teleport.
        // init(): called once from main(). Registers Doom (teleports on E) plus the four
        // Library objects, and the five Relic Room objects.
        const sanctum::DoomStalkerConfig& config = gDoom.config();
        gDoomTarget = libraryTargets.items().size();
        libraryTargets.add({"Victor von Doom", {}, config.interactDistance, config.interactAngleDegrees, [] {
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

    // The registry of the scene the player is in now (used when E is pressed).
    [[nodiscard]] const sanctum::InteractableRegistry& targets() const {
        return navigation.scene() == SceneId::RelicRoom ? relicTargets : libraryTargets;
    }
};

Interactions interactions;

// Stops any running interaction at once and gives the camera back to navigation, restoring the
// view that was active before. Called when the scene is switched (TAB or a room button).
void cancelInteraction() {
    if (gActiveInteraction < 0 && !navigation.hasCameraOverride()) return;
    navigation.setCameraOverride(std::nullopt);
    if (gInteractionSavedView != ViewMode::Perspective) navigation.selectView(gInteractionSavedView);
    else if (gInteractionSavedPerspective == sanctum::PerspectiveStyle::FirstPerson) navigation.activateView(ViewMode::Perspective);
    gActiveInteraction = -1;
    gInteractionElapsed = 0.0F;
}

// Advances the running interaction by deltaSeconds (called every frame from the main loop).
// Phases: camera flies to the preset (transitionSeconds) -> object animates (duration) ->
// camera flies back to the live navigation camera (returnSeconds) -> override removed.
void updateInteraction(float deltaSeconds) {
    if (gActiveInteraction < 0) return;
    gInteractionElapsed += deltaSeconds;
    const auto& settings = gInteractionConfig.objects[static_cast<std::size_t>(gActiveInteraction)];
    const float enter = settings.camera.transitionSeconds;
    const float animationEnd = enter + settings.duration;
    const float interactionEnd = animationEnd + settings.camera.returnSeconds;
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
        if (gInteractionElapsed - deltaSeconds < animationEnd) { // first frame of the return phase only
            // Read the live navigation camera for the player's current position and view.
            navigation.setCameraOverride(std::nullopt);
            gInteractionReturnCamera = navigation.camera(gAspect);
            navigation.setCameraOverride(preset);
        }
        navigation.setCameraOverride(blendCamera(preset, gInteractionReturnCamera,
            (gInteractionElapsed - animationEnd) / std::max(settings.camera.returnSeconds, 0.01F)));
    } else {
        navigation.setCameraOverride(std::nullopt);
        if (gInteractionSavedView != ViewMode::Perspective) navigation.selectView(gInteractionSavedView);
        else if (gInteractionSavedPerspective == sanctum::PerspectiveStyle::FirstPerson) navigation.activateView(ViewMode::Perspective);
        gActiveInteraction = -1;
        gInteractionElapsed = 0.0F;
    }
}

// Called every frame from the main loop, before drawing. Rebuilds this frame's lighting:
// 1) start from the saved original values, 2) apply the L-key candle colour,
// 3) automatic changes (Spec, Lighting: light colour/intensity changes automatically):
//    moon drift, Library spotlight sweep, Relic spotlight breathing,
// 4) interaction light effects, 5) horror mode (Spec, Horror): dimmer flickering lights,
//    thicker fog, faster storm, Doom stays shorter, and camera shake.
void updateRoomEffects(float deltaSeconds) {
    gHorrorTime += deltaSeconds;
    gLibraryLighting = gOriginalLibraryLighting; // reset to the original values every frame, so effects never pile up
    gRelicRoomLighting = gOriginalRelicRoomLighting;
    gDoom.config() = gOriginalDoomConfig;
    gStorm.config() = gOriginalStormConfig;

    const auto& warmValues = gInteractionConfig.candleWarm;
    const auto& blueValues = gInteractionConfig.candleMoonBlue;
    const glm::vec3 warm{warmValues[0], warmValues[1], warmValues[2]};
    const glm::vec3 paleBlue{blueValues[0], blueValues[1], blueValues[2]};
    const glm::vec3 selected = gLightPalette == 0 ? warm : paleBlue; // L key: warm candle light or pale moon blue (Spec, Lighting: colour changed by a key)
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
    gRelicRoomLighting.spot.innerDegrees = 10.0F + 1.5F * std::sin(gTime * 0.6F); // the spotlight cone slowly widens and narrows
    gRelicRoomLighting.spot.outerDegrees = 16.0F + 1.8F * std::sin(gTime * 0.6F);
    gRelicRoomLighting.spot.intensity *= 1.0F + 0.08F * std::sin(gTime * 0.5F);

    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTorch)) {
        gLibraryLighting.candles[3].intensity *= std::clamp(torchInteractionLight(), 0.0F, 1.5F);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryCandle)) {
        gLibraryLighting.candles[0].intensity *= 1.0F + gInteractionConfig.candleLightBoost * interactionEnvelope();
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::LibraryTable)) {
        const float pulse = interactionEnvelope();
        gLibraryLighting.spot.color = glm::mix(gOriginalLibraryLighting.spot.color,
                                               interactionGreenDisplay(), pulse);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicAltar)) {
        const float pulse = interactionEnvelope();
        gRelicRoomLighting.spot.innerDegrees = glm::mix(gOriginalRelicRoomLighting.spot.innerDegrees, gInteractionConfig.relicSpotInnerDegrees, pulse);
        gRelicRoomLighting.spot.outerDegrees = glm::mix(gOriginalRelicRoomLighting.spot.outerDegrees, gInteractionConfig.relicSpotOuterDegrees, pulse);
    }
    if (gActiveInteraction == static_cast<int>(sanctum::InteractionId::RelicFrame)) {
        gRelicRoomLighting.pictureEmissive = gOriginalRelicRoomLighting.pictureEmissive + gInteractionConfig.portalEmissiveBoost * interactionEnvelope();
        gRelicRoomLighting.pictureShimmer = gOriginalRelicRoomLighting.pictureShimmer + gInteractionConfig.portalUvTranslation * interactionEnvelope();
    }

    if (gHorrorEnabled) {
        const float flicker = 1.0F - gHorrorConfig.flickerAmount * // Spec, Horror: lights dim and flicker (a sine wave between 1 and 1 - flickerAmount)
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
            const float shakePhase = glm::two_pi<float>() * gHorrorConfig.cameraShakeHz * gHorrorTime;
            navigation.setCameraShake({gHorrorConfig.cameraShakeMeters * std::sin(shakePhase), // Spec, Horror: the camera shakes (offset from sines of different speeds) and rolls
                                       gHorrorConfig.cameraShakeMeters * 0.55F * std::sin(shakePhase * 1.37F),
                                       gHorrorConfig.cameraShakeMeters * std::cos(shakePhase * 0.83F)},
                                      gHorrorConfig.cameraRollRadians * std::sin(shakePhase * 0.7F));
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
        const CameraFrame camera = navigation.camera(gAspect);
        const glm::vec3 eye = toGlm(camera.eye);
        const glm::vec3 forward = glm::normalize(toGlm(camera.target) - eye);
        return {camera.eye, {forward.x, forward.y, forward.z}}; // eye position + unit forward direction
    }
    const Vec3 position = navigation.playerPosition();
    const float yaw = navigation.playerYawRadians();
    return {{position.x, position.y + 1.7F, position.z}, {-std::sin(yaw), 0.0F, -std::cos(yaw)}}; // eyes 1.7 m above the feet; yaw 0 faces -Z
}

// Prints every Doom spawn point to the console at start-up (debug aid for placing them).
void printDoomSpawns() {
    const sanctum::SceneLayout& library = NavigationController::layoutFor(SceneId::Library);
    std::printf("Doom spawn points (x, floor y, z; facing; distance from the Library spawn):\n");
    const auto& spawns = sanctum::libraryDoomSpawns();
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const sanctum::DoomSpawn& spawn = spawns[i];
        std::printf("  %zu %-30s (%6.2f, %.3f, %6.2f)  yaw %5.0f deg  %5.2f m\n", i, spawn.name, spawn.position.x,
                    spawn.position.y, spawn.position.z, glm::degrees(spawn.yawRadians),
                    sanctum::horizontalDistance(library.spawnPosition, spawn.position));
    }
}

// Doom's 3D voice lines, 2D ticking clock, and gameplay SFX (AudioSystem.hpp, miniaudio).
// Spec, Bonus: sound effects. gAudioSystem plays Doom's voice (3D positioned), the ticking
// clock, the scare sting and the gameplay sound effects.
sanctum::AudioSystem gAudioSystem;
sanctum::AudioSfxConfig gAudioSfxConfig;

// The scare sting, played when the player sees Doom (onSeen below).
void playSting() { gAudioSystem.playSting(gDoom.config().clockVolume); }

// Where Doom's voice comes from: his chest, so the 3D sound is placed at his body.
Vec3 doomVoicePosition() {
    const Vec3 doomPosition = gDoom.position();
    return {doomPosition.x, doomPosition.y + gDoom.config().chestHeight, doomPosition.z};
}

// The lightning strike that carries a teleport (or the F9 debug key).
void strikeNow() {
    const sanctum::DoomView view = doomView();
    gStorm.strike(view.eye, view.forward);
}

// Connects the Doom stalker, the storm and the audio together with callbacks (lambdas) and
// poses Doom's arm. Called once from main() after the models are loaded.
// Flow of a teleport: Doom wants to move -> onWantsTeleport stops his audio and triggers a
// lightning strike -> on the strike's first flash the storm calls onFirstFlash -> Doom
// commits the jump (DoomStalker picks the new point) -> onTeleport / onAppear run.
void initDoom() {
    gDoom.onWantsTeleport = [] {
        gAudioSystem.stopDoomAudio(gDoom.config().audioFadeSeconds);
        strikeNow();
    };
    gDoom.onTeleport = [](int from, int to) {
        const sanctum::DoomSpawn& spawn = sanctum::libraryDoomSpawns()[static_cast<std::size_t>(to)];
        std::printf("[Doom] teleports from point %d to point %d (%s), %.1f m away\n", from, to, spawn.name,
                    sanctum::horizontalDistance(navigation.playerPosition(), spawn.position));
        std::fflush(stdout);
        // The burst where he was: the halo as it was drawn last frame.
        gDoomFrame.leftHalo = gDoomFrame.halo;
        gDoomBurst = gDoom.config().burstSeconds;
    };
    gDoom.onAppear = [](int point) {
        const sanctum::DoomStalkerConfig& config = gDoom.config();
        const float quoteSeconds = gAudioSystem.startDoomAppearance(
            doomVoicePosition(), config.voiceVolume, config.clockVolume, config.voiceMinDistance, config.voiceMaxDistance);
        gDoom.extendStayForAudio(quoteSeconds); // stay at least until his voice line ends
        static bool firstAppearanceLogged = false;
        if (!firstAppearanceLogged) {
            firstAppearanceLogged = true;
            const sanctum::DoomSpawn& spawn = sanctum::libraryDoomSpawns()[static_cast<std::size_t>(point)];
            std::printf("[Doom] appeared at point %d (%s), %.1f m away\n", point, spawn.name,
                        sanctum::horizontalDistance(navigation.playerPosition(), spawn.position));
            std::fflush(stdout);
        }
    };
    gDoom.onSeen = [](int point) {
        std::printf("[Scare] Doom seen at point %d\n", point);
        std::fflush(stdout);
        gDoomVignettePulse = gDoom.config().vignetteSeconds; // green screen-edge scare pulse (drawn by Vignette)
        playSting();
    };
    // He moves while the first flash of a strike is lit (only if he asked to).
    gStorm.onFirstFlash = [] { gDoom.commitTeleport(navigation.playerPosition(), doomView()); };
    gStorm.onThunder = [](float delaySeconds) { playThunder(delaySeconds); };
    doomRig.bind(models.doom, gDoom.config());
    printDoomSpawns();
}

// Runs the storm and the stalker (Library only) and works out this frame's Doom drawing.
// Called every frame from the main loop. Also moves Doom's collision circle and E target with
// him, places his model, and sets his halo and teleport-burst point lights for this frame.
void updateDoom(float deltaSeconds) {
    static SceneId lastScene = SceneId::Library; // static: keeps its value between calls (detects scene changes)
    const bool inLibrary = navigation.scene() == SceneId::Library && !navigation.inPortalWorld();
    if (navigation.scene() != lastScene) {
        gStorm.stop(); // leaving or entering the Library: no half-finished strike or teleport
        gDoom.cancelTeleport();
        gDoomBurst = 0.0F;
        gAudioSystem.stopDoomAudio(0.0F);
        if (navigation.scene() == SceneId::Library && gDoom.enabled()) { // setEnabled(true) again clears his spawn point, so he reappears somewhere new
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
    const sanctum::DoomStalkerConfig& config = gDoom.config();
    const bool present = inLibrary && gDoom.present();
    gAudioSystem.update(deltaSeconds, view.eye, view.forward, doomVoicePosition(), present,
                        config.voiceVolume, config.clockVolume);
    const Vec3 doomPosition = gDoom.position();

    // Collision and E move with him.
    navigation.setMovingObstacle(present ? std::optional<sanctum::BlockedCircle>({doomPosition, config.blockRadius}) : std::nullopt, // the player cannot walk through him
                                 SceneId::Library);
    interactions.libraryTargets.place(gDoomTarget, doomPosition, present);

    // Placement (he faces +Z in the model: yaw + pi turns that into the stalker's facing),
    // then the halo above and in front of his palm.
    const float burst = (present && config.burstSeconds > 0.0F) ? gDoomBurst / config.burstSeconds : 0.0F; // 1 .. 0
    gDoomFrame.present = present;
    gDoomFrame.flare = present ? 1.0F + (config.burstFlare - 1.0F) * burst : 0.0F;
    gDoomFrame.leftFlare = config.burstFlare * burst;
    const float yaw = gDoom.yawRadians();
    gDoomFrame.placement = models.doom.loaded ? standModel(models.doom, toGlm(doomPosition), config.height, yaw + pi) : glm::mat4(1.0F);
    const glm::vec3 forward(-std::sin(yaw), 0.0F, -std::cos(yaw));
    gDoomFrame.halo = glm::vec3(gDoomFrame.placement * glm::vec4(doomRig.palm, 1.0F)) + // palm from model space to world space, then lift and push forward
                      glm::vec3(0.0F, config.haloAbovePalm, 0.0F) + forward * config.haloInFrontOfPalm;

    const float flicker = 1.0F + config.lightFlicker * (0.6F * std::sin(17.0F * gTime) + 0.4F * std::sin(31.0F * gTime + 1.1F)); // two fast sines = an uneven magical flicker
    const glm::vec3 color = sanctum::displayToLinear(glm::vec3(config.haloColor[0], config.haloColor[1], config.haloColor[2]));
    gDoomHaloLight.position = gDoomFrame.halo;
    gDoomHaloLight.color = present ? color * config.lightIntensity * flicker : glm::vec3(0.0F);
    gDoomHaloLight.attenuation = {config.lightAttenuation[0], config.lightAttenuation[1], config.lightAttenuation[2]};
    const std::array<glm::vec3, 2> burstAt{gDoomFrame.leftHalo, gDoomFrame.halo};
    for (std::size_t i = 0; i < gDoomBurstLights.size(); ++i) {
        gDoomBurstLights[i] = {burstAt[i], color * config.burstLightIntensity * burst,
                               {config.burstAttenuation[0], config.burstAttenuation[1], config.burstAttenuation[2]}};
    }
}

// Spec, Horror: one key (H) toggles horror mode at any time and in any scene. Turning it on
// starts Doom (and updateRoomEffects then dims the lights, shakes the camera, speeds up the
// storm). Turning it off stops Doom, the storm and his audio and restores every original light
// value, so the scene goes back to normal. Called from the key callback.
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
// Called each frame from the Library draw while he is present. Uses the skinned program when
// his arm pose is available, otherwise the static program.
void drawDoom(const FrameData& frame) {
    if (!gDoomFrame.present) return;
    const sanctum::DoomStalkerConfig& config = gDoom.config();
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
    const glm::vec3 halo(config.haloColor[0], config.haloColor[1], config.haloColor[2]);
    renderer.begin(frame);
    renderer.ball(gDoomFrame.halo, config.haloRadius,
                  {sanctum::displayToLinear(halo), 0.3F, config.haloEmissive * gDoomFrame.flare});
    models.begin(frame);
}

// The halo's additive glow quad, turned to face the camera, pulsing and slowly rotating.
// A "billboard": the quad is rebuilt from the camera's right and up vectors every frame, so it
// always faces the viewer. Also reused for the chest interaction's glow.
struct DoomGlow {
    GLuint program{};
    GLint uCenter{-1}, uRight{-1}, uUp{-1}, uView{-1}, uProj{-1}, uColor{-1}, uIntensity{-1}, uExposure{-1};

    void init() {
        program = linkProgram(glowVertexShader, glowFragmentShader);
        auto locationOf = [this](const char* name) { return glGetUniformLocation(program, name); };
        uCenter = locationOf("uCenter");
        uRight = locationOf("uRight");
        uUp = locationOf("uUp");
        uView = locationOf("uView");
        uProj = locationOf("uProj");
        uColor = locationOf("uColor");
        uIntensity = locationOf("uIntensity");
        uExposure = locationOf("uExposure");
    }

    // The glow in his hand and, during a teleport burst, the one dying where he was. Flaring
    // glows grow as well as brighten.
    void draw(const FrameData& frame, const Mesh& quad) const {
        drawAt(frame, quad, gDoomFrame.halo, gDoomFrame.flare);
        drawAt(frame, quad, gDoomFrame.leftHalo, gDoomFrame.leftFlare);
    }

    // Draws one additive glow quad at `center`, `size` metres, turned by `spin` radians in the
    // screen plane, with the given colour and intensity.
    void drawQuad(const FrameData& frame, const Mesh& quad, glm::vec3 center, glm::vec3 linearColor,
                  float size, float spin, float intensity) const {
        if (intensity <= 0.0F || size <= 0.0F) return;
        // Camera right and up are the first two rows of the view matrix.
        const glm::vec3 right(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
        const glm::vec3 up(frame.view[0][1], frame.view[1][1], frame.view[2][1]);
        const glm::vec3 quadRight = (std::cos(spin) * right + std::sin(spin) * up) * size; // rotate the camera's right/up by `spin` (2D rotation) and scale
        const glm::vec3 quadUp = (-std::sin(spin) * right + std::cos(spin) * up) * size;
        glUseProgram(program);
        glUniform3fv(uCenter, 1, glm::value_ptr(center));
        glUniform3fv(uRight, 1, glm::value_ptr(quadRight));
        glUniform3fv(uUp, 1, glm::value_ptr(quadUp));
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

    // One glow at `center`: size pulses with a sine; a flare above 1 makes it bigger and brighter.
    void drawAt(const FrameData& frame, const Mesh& quad, glm::vec3 center, float flare) const {
        if (flare <= 0.0F) return;
        const sanctum::DoomStalkerConfig& config = gDoom.config();
        const float spin = glm::radians(config.glowSpinDegreesPerSecond) * gTime;
        const float size = config.glowSize * (1.0F + config.pulseAmount * std::sin(glm::two_pi<float>() * config.pulseHz * gTime)) *
                           (flare <= 1.0F ? flare : 1.0F + 0.8F * (flare - 1.0F));
        const glm::vec3 linearColor = sanctum::displayToLinear(glm::vec3(config.haloColor[0], config.haloColor[1], config.haloColor[2]));
        drawQuad(frame, quad, center, linearColor, size, spin, config.glowIntensity * flare);
    }
};

DoomGlow doomGlow;

// Chest interaction: a gold-green glow (green in horror mode) rising out of the open chest,
// growing and fading with the interaction envelope. Called each frame from the Relic Room draw.
void drawRelicChestGlow(const FrameData& frame) {
    if (gActiveInteraction != static_cast<int>(sanctum::InteractionId::RelicChest)) return;
    const float pulse = interactionEnvelope();
    if (pulse <= 0.001F) return;
    const auto& chestColor = gInteractionConfig.chestGoldGreen;
    const glm::vec3 displayColor = gHorrorEnabled ? interactionGreenDisplay() : glm::vec3{chestColor[0], chestColor[1], chestColor[2]};
    const sanctum::Vec3 chestPosition = sanctum::relicChestPosition();
    const glm::vec3 center{chestPosition.x, 0.36F + gInteractionConfig.chestGlowRise * pulse, chestPosition.z};
    doomGlow.drawQuad(frame, effects.quad, center, sanctum::displayToLinear(displayColor),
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
        // init(): called once from main(). Builds the rain and bolt programs (r* = rain
        // uniforms, b* = bolt uniforms) and a dynamic vertex buffer for the bolt's quads.
        rainProgram = linkProgram(rainVertexShader, rainFragmentShader);
        auto rainUniform = [this](const char* name) { return glGetUniformLocation(rainProgram, name); };
        rModel = rainUniform("uModel");
        rView = rainUniform("uView");
        rProj = rainUniform("uProj");
        rSize = rainUniform("uSize");
        rColor = rainUniform("uColor");
        rAlpha = rainUniform("uAlpha");
        rSky = rainUniform("uSky");
        rFall = rainUniform("uFall");
        rExposure = rainUniform("uExposure");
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
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float))); // attribute 1 = (across, brightness)
        glEnableVertexAttribArray(1);
        glBindVertexArray(0);
        vertices.reserve(160 * 6 * 5);
    }

    // Called each frame from the Library draw (after the opaque geometry): rain quads behind
    // every storm window, then the lightning bolt while a flash is lit. Additive blending.
    void draw(const FrameData& frame, const Mesh& quad) {
        const sanctum::StormConfig& config = gStorm.config();
        const float flash = gStorm.flash();
        if (!config.enabled && flash <= 0.0F) return;
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);

        // One quad just behind each opening.
        glUseProgram(rainProgram);
        glUniformMatrix4fv(rView, 1, GL_FALSE, glm::value_ptr(frame.view));
        glUniformMatrix4fv(rProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
        glUniform3fv(rColor, 1, glm::value_ptr(stormColor(config.windowColor)));
        glUniform1f(rAlpha, glm::mix(config.rainAlpha, config.rainFlashAlpha, flash));
        glUniform1f(rSky, flash);
        glUniform1f(rFall, config.rainSpeed * gTime);
        glUniform1f(rExposure, gExposure);
        glBindVertexArray(quad.vao);
        for (const sanctum::StormWindow& window : sanctum::libraryStormWindows()) {
            const glm::vec3 outward = toGlm(window.outward);
            const glm::vec3 right = glm::cross(glm::vec3(0.0F, 1.0F, 0.0F), -outward);
            const glm::vec2 size(2.0F * window.halfWidth, 2.0F * window.halfHeight);
            const glm::mat4 model(glm::vec4(right * size.x, 0.0F), glm::vec4(0.0F, size.y, 0.0F, 0.0F),
                                  glm::vec4(-outward, 0.0F), glm::vec4(toGlm(window.center) + outward * 0.15F, 1.0F));
            glUniformMatrix4fv(rModel, 1, GL_FALSE, glm::value_ptr(model));
            glUniform2fv(rSize, 1, glm::value_ptr(size));
            glDrawElements(GL_TRIANGLES, quad.indexCount, GL_UNSIGNED_INT, nullptr);
        }

        // The bolt: one camera-facing quad per segment, only while the flash is lit.
        if (flash > 0.0F) {
            vertices.clear();
            for (const sanctum::BoltSegment& segment : gStorm.bolt()) {
                const glm::vec3 segmentStart = toGlm(segment.from);
                const glm::vec3 segmentEnd = toGlm(segment.to);
                glm::vec3 side = glm::cross(segmentEnd - segmentStart, frame.camPos - segmentStart); // perpendicular to both the segment and the view direction -> the quad faces the camera
                const float length = glm::length(side);
                if (length < 1e-5F) continue;
                side *= 0.5F * config.boltWidth * segment.width / length;
                auto push = [this, &segment](glm::vec3 point, float across) {
                    vertices.insert(vertices.end(), {point.x, point.y, point.z, across, segment.brightness});
                };
                push(segmentStart - side, -1.0F);
                push(segmentEnd - side, -1.0F);
                push(segmentEnd + side, 1.0F);
                push(segmentStart - side, -1.0F);
                push(segmentEnd + side, 1.0F);
                push(segmentStart + side, 1.0F);
            }
            glUseProgram(boltProgram);
            glUniformMatrix4fv(bView, 1, GL_FALSE, glm::value_ptr(frame.view));
            glUniformMatrix4fv(bProj, 1, GL_FALSE, glm::value_ptr(frame.proj));
            glUniform3fv(bColor, 1, glm::value_ptr(stormColor(config.boltColor)));
            glUniform3fv(bCore, 1, glm::value_ptr(stormColor(config.boltCoreColor)));
            glUniform1f(bFlash, flash);
            glBindVertexArray(boltVao);
            glBindBuffer(GL_ARRAY_BUFFER, boltVbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(), // re-upload the bolt every frame (its shape changes), hence GL_STREAM_DRAW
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

    // Draws the full-screen vignette over the 3D viewport. Called each frame from the main
    // loop after the scene. Spec, Horror: green scare pulse when Doom is seen.
    void draw(const Mesh& quad) const {
        const sanctum::DoomStalkerConfig& config = gDoom.config();
        // Pulse envelope: rises over the first third of vignetteSeconds, then fades out.
        float pulse = 0.0F;
        if (gDoomVignettePulse > 0.0F && config.vignetteSeconds > 0.0F) {
            const float elapsedFraction = 1.0F - gDoomVignettePulse / config.vignetteSeconds; // 0 .. 1
            pulse = elapsedFraction < 0.33F ? elapsedFraction / 0.33F : (1.0F - elapsedFraction) / 0.67F;
        }
        const sanctum::StormConfig& storm = gStorm.config();
        const float flash = navigation.scene() == SceneId::Library ? gStorm.flash() : 0.0F;
        if (config.vignetteStrength <= 0.0F && pulse <= 0.0F && flash <= 0.0F) return;
        const glm::vec3 green = glm::vec3(config.vignetteColor[0], config.vignetteColor[1], config.vignetteColor[2]) *
                                    (config.vignettePulseStrength * pulse) +
                                stormColor(storm.vignetteColor) * (storm.vignetteStrength * flash);
        glUseProgram(program);
        glUniform1f(uStrength, std::clamp(config.vignetteStrength, 0.0F, 1.0F));
        glUniform1f(uInner, config.vignetteInner);
        glUniform3fv(uPulseColor, 1, glm::value_ptr(green));
        glDisable(GL_DEPTH_TEST); // a 2D overlay: always on top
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


// E key (Spec, Keyboard navigation: E interacts with the nearest object). Asks the current
// scene's registry to trigger the closest object in range and angle; plays a sound if one
// started. Ignored while an interaction camera is running.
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

    // Measures how fast the player really moved this frame (so walking into a wall does not
    // animate) and updates walk and phase. Called once per frame from the main loop.
    void update(float deltaSeconds) {
        const glm::vec3 position = toGlm(navigation.playerPosition());
        float speed = 0.0F;
        if (hasLast && deltaSeconds > 0.0F) {
            speed = glm::length(glm::vec2(position.x - lastPosition.x, position.z - lastPosition.z)) / deltaSeconds;
            // Scene switches teleport the player: not walking.
            if (speed > 20.0F) speed = 0.0F;
        }
        lastPosition = position;
        hasLast = true;
        const float target = std::min(speed / sanctum::NavigationConfig{}.moveSpeed, 1.0F);
        walk += (target - walk) * (1.0F - std::exp(-8.0F * deltaSeconds)); // frame-rate independent easing towards the target
        // About 1.6 steps per second at full speed.
        phase = std::fmod(phase + deltaSeconds * glm::two_pi<float>() * 1.6F * walk, glm::two_pi<float>());
    }
};

PlayerMotion playerMotion;
sanctum::PlayerRig playerRig;

// Draws the player character (Spec, Object Interactions: a model for the player is required;
// Spec, Camera: it carries the camera). Called each frame for the active scene. In first person
// the camera is inside the head; in third person and the fixed views the body is visible.
void drawPlayer(const FrameData& frame) {
    const Vec3 position = navigation.playerPosition();
    const float yaw = navigation.playerYawRadians();
    const sanctum::Model& character = models.player;
    if (character.loaded) {
        // Doctor Strange, 1.85 m tall, feet on the floor, turned to face the player's forward.
        // The walk, its bounce and the idle breathing are in the skeleton (playerRig).
        const glm::mat4 placement =
            standModel(character, toGlm(position), sanctum::playerModelHeight,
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
    const glm::mat4 base = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0F), toGlm(position)), // translate, then rotate, then scale (applied to the vertices right to left)
                                                  yaw, glm::vec3(0.0F, 1.0F, 0.0F)),
                                      glm::vec3(0.8F));
    auto part = [&](const Mesh& mesh, glm::vec3 offset, glm::vec3 size, const Material& material) {
        renderer.draw(mesh, glm::scale(glm::translate(base, offset), size), material);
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

// Collects 2D coloured rectangles and text (as triangles in window pixels) during the frame and
// draws them all with one draw call in flush(). Used for the view buttons and HUD text.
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

    // Adds one filled rectangle from corner (x0, y0) to (x1, y1) as two triangles.
    void quad(float x0, float y0, float x1, float y1, Color color) {
        const HudVertex corner00{x0, y0, color.red, color.green, color.blue, color.alpha};
        const HudVertex corner10{x1, y0, color.red, color.green, color.blue, color.alpha};
        const HudVertex corner11{x1, y1, color.red, color.green, color.blue, color.alpha};
        const HudVertex corner01{x0, y1, color.red, color.green, color.blue, color.alpha};
        vertices.insert(vertices.end(), {corner00, corner10, corner11, corner00, corner11, corner01});
    }

    // Adds a rectangle border: four thin rectangles (top, bottom, left, right).
    void outline(Rect rect, Color color, float thickness = 1.0F) {
        quad(rect.x, rect.y, rect.x + rect.width, rect.y + thickness, color);
        quad(rect.x, rect.y + rect.height - thickness, rect.x + rect.width, rect.y + rect.height, color);
        quad(rect.x, rect.y, rect.x + thickness, rect.y + rect.height, color);
        quad(rect.x + rect.width - thickness, rect.y, rect.x + rect.width, rect.y + rect.height, color);
    }

    // Width in pixels of `text` drawn at `scale` (stb_easy_font measures it).
    static float textWidth(std::string_view text, float scale) {
        std::string copy(text);
        return static_cast<float>(stb_easy_font_width(copy.data())) * scale;
    }

    // Adds `text` at (x, y): stb_easy_font gives one rectangle per pixel-block of each letter.
    void text(std::string_view text, float x, float y, Color color, float scale) {
        static char buffer[64 * 1024];
        std::string copy(text);
        const int quadCount = stb_easy_font_print(0.0F, 0.0F, copy.data(), nullptr,
                                              buffer, sizeof(buffer));
        // Each vertex is 16 bytes: float x, y, z and 4 colour bytes.
        for (int quadIndex = 0; quadIndex < quadCount; ++quadIndex) {
            const auto* quadVertices = reinterpret_cast<const float*>(buffer + quadIndex * 64);
            const float quadX0 = x + quadVertices[0] * scale;
            const float quadY0 = y + quadVertices[1] * scale;
            const float quadX1 = x + quadVertices[8] * scale;
            const float quadY1 = y + quadVertices[9] * scale;
            quad(quadX0, quadY0, quadX1, quadY1, color);
        }
    }

    // Uploads all collected vertices and draws them; uScreen converts pixels to clip space.
    // Called once per frame at the end of the HUD pass.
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
// ViewOverlay (GL-free, unit tested) only knows the abstract OverlayCanvas interface; this class
// implements its three methods with the HUD renderer, so the view buttons appear on screen.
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

// The rectangle (in window units) where the 3D scene is drawn, leaving margins for the HUD.
// Used by renderFrame(), buildHud() and the mouse callbacks.
SceneViewport sceneViewport(int windowWidth, int windowHeight) {
    // Reserve room above and below for controls/status; the world goes in the middle.
    return {44, 112, std::max(100, windowWidth - 88), std::max(100, windowHeight - 220)};
}

struct SceneButton {
    Rect bounds;
    std::string label;
    SceneId scene;
};

// The two clickable room buttons (top right). Clicking one switches scenes (mouse callback);
// TAB does the same from the keyboard (Spec, Scenes: switch scenes with a keypress at any time).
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

// ---------------------------------------------------------------------------
// Volume controls: mute button + master-volume slider (bottom right of the window)
// ---------------------------------------------------------------------------
// The starting volumes live in AudioSfxConfig (AudioSystem.hpp: masterVolume, musicVolume).
// In the game: M = mute / unmute, - and = (or numpad - and +) = volume down / up, or click the
// MUTE button and click / drag the slider. applyAudioVolumes() pushes the result to the sound code.
bool gMuted = false;
bool gDraggingVolume = false; // the left mouse button is held on the slider

struct AudioControls {
    Rect muteButton;
    Rect slider;
};

// Where the mute button and slider sit for a window of this size (window units).
AudioControls audioControls(int windowWidth, int windowHeight) {
    constexpr float buttonWidth = 84.0F;
    constexpr float sliderWidth = 150.0F;
    constexpr float labelWidth = 96.0F; // room for "VOL 100%"
    constexpr float gap = 10.0F;
    constexpr float controlHeight = 28.0F;
    const float startX = std::max(16.0F, static_cast<float>(windowWidth) - 24.0F - (buttonWidth + gap + sliderWidth + gap + labelWidth));
    const float y = static_cast<float>(windowHeight) - 104.0F;
    return {{startX, y, buttonWidth, controlHeight},
            {startX + buttonWidth + gap, y, sliderWidth, controlHeight}};
}

bool insideRect(const Rect& rect, float x, float y) {
    return x >= rect.x && x <= rect.x + rect.width && y >= rect.y && y <= rect.y + rect.height;
}

// Sets the master volume from a mouse x position over the slider (left end = 0, right end = 1).
void setVolumeFromSlider(const Rect& slider, float mouseX) {
    gAudioSfxConfig.masterVolume = std::clamp((mouseX - slider.x) / slider.width, 0.0F, 1.0F);
    if (gAudioSfxConfig.masterVolume > 0.0F) gMuted = false; // moving the slider un-mutes
}

// Volume keys: changes the master volume by `delta` (e.g. +-0.1) and un-mutes.
void changeMasterVolume(float delta) {
    gAudioSfxConfig.masterVolume = std::clamp(gAudioSfxConfig.masterVolume + delta, 0.0F, 1.0F);
    if (delta > 0.0F) gMuted = false;
    std::printf("[Audio] master volume %.0f%%\n", gAudioSfxConfig.masterVolume * 100.0F);
    std::fflush(stdout);
}

// Applies mute / master volume / music volume to every sound. Called once per frame by main().
void applyAudioVolumes() {
    const float master = gMuted ? 0.0F : gAudioSfxConfig.masterVolume;
    gAudioSystem.setMasterVolume(master);
    gAudioSystem.setMusicVolume(gAudioSfxConfig.musicVolume);
    gStormAudio.setMasterVolume(master);
}

// Draws the mute button, the slider and the percentage. Called by buildHud().
void drawAudioControls(int width, int height) {
    const AudioControls controls = audioControls(width, height);
    const Color panel{0.06F, 0.06F, 0.07F, 0.94F};
    const Color border{0.24F, 0.24F, 0.26F, 1.0F};
    const Color gold{0.95F, 0.76F, 0.38F, 1.0F};
    const Color white{0.95F, 0.94F, 0.90F, 1.0F};

    const Rect& button = controls.muteButton;
    hud.quad(button.x, button.y, button.x + button.width, button.y + button.height,
             gMuted ? Color{0.62F, 0.18F, 0.16F, 0.98F} : panel);
    hud.outline(button, gMuted ? Color{0.95F, 0.42F, 0.38F, 1.0F} : border);
    const char* buttonLabel = gMuted ? "MUTED" : "MUTE";
    hud.text(buttonLabel, button.x + (button.width - HudRenderer::textWidth(buttonLabel, 1.6F)) * 0.5F, button.y + 8.0F, white, 1.6F);

    const Rect& slider = controls.slider;
    const float level = gMuted ? 0.0F : gAudioSfxConfig.masterVolume;
    const float trackY = slider.y + slider.height * 0.5F;
    hud.quad(slider.x, trackY - 3.0F, slider.x + slider.width, trackY + 3.0F, panel);
    hud.outline(Rect{slider.x, trackY - 3.0F, slider.width, 6.0F}, border);
    hud.quad(slider.x, trackY - 3.0F, slider.x + slider.width * level, trackY + 3.0F, gold);
    const float knobX = slider.x + slider.width * level;
    hud.quad(knobX - 4.0F, slider.y + 4.0F, knobX + 4.0F, slider.y + slider.height - 4.0F, white);

    char label[24]{};
    std::snprintf(label, sizeof(label), gMuted ? "VOL MUTED" : "VOL %.0f%%", gAudioSfxConfig.masterVolume * 100.0F);
    hud.text(label, slider.x + slider.width + 10.0F, slider.y + 8.0F, Color{0.88F, 0.87F, 0.84F, 1.0F}, 1.6F);
}

// Text name of a view, shown in the HUD status line.
const char* viewName(ViewMode view) {
    switch (view) {
    case ViewMode::Top: return "Top";
    case ViewMode::Front: return "Front";
    case ViewMode::Side: return "Side";
    case ViewMode::Perspective: return "Perspective";
    }
    return "Perspective";
}

// Fills the HUD batch for this frame (Spec, View Buttons: the four Top / Front / Side /
// Perspective buttons are always on screen, drawn by viewOverlay.draw): title, room buttons,
// view buttons, crosshair in first person, the [E] prompt for the closest object in range,
// and status / help lines. Called by renderFrame() each frame.
void buildHud(int width, int height) {
    const SceneViewport viewport = sceneViewport(width, height);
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
    const Rect frame{static_cast<float>(viewport.left), static_cast<float>(viewport.top),
                     static_cast<float>(viewport.width), static_cast<float>(viewport.height)};
    hud.outline(frame, Color{0.26F, 0.26F, 0.28F, 1.0F});
    if (navigation.view() == ViewMode::Perspective &&
        navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson) {
        const float centerX = frame.x + frame.width * 0.5F;
        const float centerY = frame.y + frame.height * 0.5F;
        const Color cross{0.95F, 0.94F, 0.90F, 0.9F};
        hud.quad(centerX - 9.0F, centerY - 1.0F, centerX + 9.0F, centerY + 1.0F, cross);
        hud.quad(centerX - 1.0F, centerY - 9.0F, centerX + 1.0F, centerY + 9.0F, cross);
    }

    // Interaction prompt for the closest valid target.
    if (!navigation.hasCameraOverride()) {
        const sanctum::InteractableRegistry& targets = interactions.targets();
        const int target = targets.findTarget(navigation.playerPosition(), navigation.playerYawRadians()); // index of the closest object in range and angle, or -1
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
    const float windowHeight = static_cast<float>(height);
    hud.text(mode, 46.0F, windowHeight - 96.0F, Color{0.90F, 0.88F, 0.82F, 1.0F}, 2.0F);

    const Vec3 player = navigation.playerPosition();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    char position[160]{};
    std::snprintf(position, sizeof(position),
                  "PLAYER X: %5.1f    Z: %5.1f    WALK BOUNDS: X [%.1f, %.1f]  Z [%.1f, %.1f]",
                  player.x, player.z, layout.walkMinX, layout.walkMaxX, layout.walkMinZ, layout.walkMaxZ);
    hud.text(position, 46.0F, windowHeight - 70.0F, Color{0.70F, 0.69F, 0.67F, 1.0F}, 1.5F);
    hud.text("WASD move   |   Arrows or Right-drag look   |   Scroll zoom   |   1-4 / F1-F4 views   |   Tab rooms   |   E interact   |   H horror   |   L lights   |   M mute   |   - / = volume   |   N reset   |   Esc quit",
             46.0F, windowHeight - 48.0F, Color{0.70F, 0.69F, 0.67F, 1.0F}, 1.5F);
    drawAudioControls(width, height);
    hud.text("Click the view or room buttons. OpenGL 3.3 renderer with Assimp models (assets/models) and textured stone.",
             46.0F, windowHeight - 26.0F, Color{0.52F, 0.51F, 0.50F, 1.0F}, 1.5F);
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

// Draws one complete frame: the active scene into the central viewport, then the vignette,
// then the 2D HUD over the whole window. Called once per main-loop iteration.
// Draw order matters: opaque geometry first (depth writes on), then transparent parts with
// blending on and depth writes off, then additive effects, then 2D on top.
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
    // viewport coordinates by scaleX/scaleY while keeping HUD layout and hit-testing in window units.
    const float scaleX = static_cast<float>(gFramebufferWidth) / static_cast<float>(width);
    const float scaleY = static_cast<float>(gFramebufferHeight) / static_cast<float>(height);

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
    const SceneViewport viewport = sceneViewport(width, height);
    const auto viewportX = static_cast<GLint>(static_cast<float>(viewport.left) * scaleX);
    const auto viewportY = static_cast<GLint>(static_cast<float>(height - viewport.top - viewport.height) * scaleY);
    const auto viewportWidth = static_cast<GLsizei>(static_cast<float>(viewport.width) * scaleX);
    const auto viewportHeight = static_cast<GLsizei>(static_cast<float>(viewport.height) * scaleY);
    glViewport(viewportX, viewportY, viewportWidth, viewportHeight);
    glScissor(viewportX, viewportY, viewportWidth, viewportHeight); // the scissor limits glClear to the scene viewport
    glEnable(GL_SCISSOR_TEST);
    glClearColor(0.02F, 0.02F, 0.025F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(viewport.width) / static_cast<float>(viewport.height);
    gAspect = aspect;
    const CameraFrame camera = navigation.camera(aspect);
    const sanctum::RoomCutaway cut = navigation.cutaway();
    const sanctum::SceneLayout& layout = navigation.sceneLayout();
    const bool library = navigation.scene() == SceneId::Library;
    const bool showPlayer = gActiveInteraction < 0 && !(navigation.view() == ViewMode::Perspective && // hidden in first person (the camera is inside the head) and during interactions
                              navigation.perspectiveStyle() == sanctum::PerspectiveStyle::FirstPerson);

    if (library) {
        // Horror lighting (LibraryLighting.hpp): near-black ambient and fog, four flickering
        // candles, one moon beam, a spotlight on the reading desk, the green entrance light.
        FrameData frame = makeFrame(camera, aspect, libraryLights(), glm::vec3(0.0F), glm::vec3(0.0F)); // sun colour / ambient are filled in by applyLibraryLighting next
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
        // strips through the east clerestory windows, seven flickering candles, a narrow
        // spotlight on the altar, a faint uplight on the carved ceiling; the location pictures
        // glow faintly.
        FrameData frame = makeFrame(camera, aspect, relicRoomLights(), glm::vec3(0.0F), glm::vec3(0.0F));
        applyRelicRoomLighting(frame, camera.orthographic);
        floorRenderer.draw(1, frame); // 1 = the Relic Room floor quad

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
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); // standard alpha blending for the HUD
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

// Sends the held state of W, A, S, D to the navigation controller (Spec, Keyboard navigation:
// move with the keyboard). Called by onKey() and onFocus().
void updateMovementKeys() {
    // Forward all four held states together so pressing a second movement key
    // does not accidentally release the first one.
    navigation.onKey(sanctum::Key::W, movementKeys[0]);
    navigation.onKey(sanctum::Key::A, movementKeys[1]);
    navigation.onKey(sanctum::Key::S, movementKeys[2]);
    navigation.onKey(sanctum::Key::D, movementKeys[3]);
}

// Sends a press followed by a release of `key` to the navigation controller.
void tap(sanctum::Key key) {
    // Scene/view shortcuts are one-shot commands: press and release immediately.
    navigation.onKey(key, true);
    navigation.onKey(key, false);
}

// GLFW keyboard callback (registered in main()). GLFW calls it on every key press/release.
// Key map: W/A/S/D move, arrows turn the view, 1-4 or F1-F4 = Top / Front / Side /
// Perspective views (Spec, View Buttons: buttons also work from the keyboard), TAB = switch
// scene (Spec, Scenes), N = back to normal navigation, E = interact, H = horror mode
// (Spec, Horror), L = candle colour (Spec, Lighting), [ / ] = exposure, F7/F8/F9 = Doom and
// storm debug keys, ESC = quit.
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
    case GLFW_KEY_LEFT: navigation.onKey(sanctum::Key::ArrowLeft, pressed); return; // arrow keys: held state, like WASD (Spec, Keyboard navigation: turn the view)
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
        cancelInteraction(); // switching scenes ends any running interaction first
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
        gLightPalette = 1 - gLightPalette; // toggles between 0 (warm) and 1 (pale blue); applied in updateRoomEffects()
        std::printf("[Lighting] candle colour: %s\n", gLightPalette == 0 ? "warm orange" : "pale blue");
        std::fflush(stdout);
        break;
    case GLFW_KEY_LEFT_BRACKET:
    case GLFW_KEY_RIGHT_BRACKET:
        gExposure = std::clamp(gExposure * (key == GLFW_KEY_RIGHT_BRACKET ? 1.15F : 1.0F / 1.15F), 0.1F, 10.0F);
        std::printf("Exposure %.2f\n", gExposure);
        std::fflush(stdout);
        break;
    case GLFW_KEY_M:
        gMuted = !gMuted;
        std::printf("[Audio] %s\n", gMuted ? "muted" : "unmuted");
        std::fflush(stdout);
        break;
    case GLFW_KEY_MINUS:
    case GLFW_KEY_KP_SUBTRACT: changeMasterVolume(-0.1F); break;
    case GLFW_KEY_EQUAL:
    case GLFW_KEY_KP_ADD: changeMasterVolume(0.1F); break;
    case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(window, GLFW_TRUE); break;
    default: break;
    }
}

// Starts or stops mouse look (while the right button is held): hides and locks the cursor and
// uses raw mouse motion when available. Called by onMouseButton() and onFocus().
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

// GLFW window-focus callback: when the window loses focus, release mouse look and all held
// keys so the player does not keep walking.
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

// GLFW mouse-button callback. Right button = hold for mouse look. Left click = press a view
// button (ViewOverlay::handleClick) or a room button.
void onMouseButton(GLFWwindow* window, int button, int action, int /*mods*/) {
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        if (action == GLFW_PRESS && !navigation.hasCameraOverride()) {
            setMouseCapture(window, true);
        } else if (action == GLFW_RELEASE) {
            setMouseCapture(window, false);
        }
        return;
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
        gDraggingVolume = false;
        return;
    }
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS || gRightMouseHeld) {
        return;
    }

    // Hit-test in logical window coordinates (matching glfwGetCursorPos and ViewOverlay),
    // which remain independent of HiDPI framebuffer pixel scaling.
    double cursorX = 0.0;
    double cursorY = 0.0;
    glfwGetCursorPos(window, &cursorX, &cursorY);
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    const auto x = static_cast<float>(cursorX);
    const auto y = static_cast<float>(cursorY);
    const AudioControls audio = audioControls(width, height);
    if (insideRect(audio.muteButton, x, y)) {
        gMuted = !gMuted;
        return;
    }
    if (insideRect(audio.slider, x, y)) {
        gDraggingVolume = true; // dragging continues in onCursorPos()
        setVolumeFromSlider(audio.slider, x);
        return;
    }
    if (!navigation.hasCameraOverride() && viewOverlay.handleClick(navigation, x, y, static_cast<float>(width))) {
        return;
    }
    for (const SceneButton& sceneButton : sceneButtons(width)) {
        if (x >= sceneButton.bounds.x && x <= sceneButton.bounds.x + sceneButton.bounds.width &&
            y >= sceneButton.bounds.y && y <= sceneButton.bounds.y + sceneButton.bounds.height) {
            if (sceneButton.scene != navigation.scene()) {
                cancelInteraction();
                navigation.selectScene(sceneButton.scene);
                if (navigation.scene() == sceneButton.scene) {
                    gAudioSystem.playSceneSwitch(gAudioSfxConfig.sceneSwitchVolume);
                }
            }
            return;
        }
    }
}

// GLFW cursor callback: while mouse look is on, sends how far the mouse moved since the last
// call to the navigation controller, which turns the camera.
void onCursorPos(GLFWwindow* window, double xpos, double ypos) {
    if (gDraggingVolume) { // left button held on the volume slider
        int width = 0;
        int height = 0;
        glfwGetWindowSize(window, &width, &height);
        setVolumeFromSlider(audioControls(width, height).slider, static_cast<float>(xpos));
        return;
    }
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
    const float deltaX = static_cast<float>(xpos - gLastCursorX);
    const float deltaY = static_cast<float>(ypos - gLastCursorY);
    gLastCursorX = xpos;
    gLastCursorY = ypos;
    navigation.onMouseMove(deltaX, deltaY);
}

// GLFW scroll callback: the wheel zooms the camera (NavigationController::onScroll).
void onScroll(GLFWwindow* /*window*/, double /*xoffset*/, double yoffset) {
    navigation.onScroll(static_cast<float>(yoffset));
}

// GLFW callback when the window is resized: stores the new framebuffer size in pixels and
// redraws at once so the window never shows stale content while resizing.
void onFramebufferSize(GLFWwindow* window, int framebufferWidth, int framebufferHeight) {
    gFramebufferWidth = framebufferWidth;
    gFramebufferHeight = framebufferHeight;
    if (framebufferWidth > 0 && framebufferHeight > 0) {
        glViewport(0, 0, framebufferWidth, framebufferHeight);
        if (gRendererReady) {
            renderFrame(window);
            glfwSwapBuffers(window);
        }
    }
}

// GLFW callback when the OS asks for the window to be redrawn (e.g. uncovered).
void onWindowRefresh(GLFWwindow* window) {
    if (gRendererReady) {
        renderFrame(window);
        glfwSwapBuffers(window);
    }
}

// Prints GLFW errors to stderr.
void onGlfwError(int code, const char* description) {
    std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

} // namespace

// Program entry point: creates the window and OpenGL 3.3 core context, registers the input
// callbacks, initialises every renderer, model, sound and game system, then runs the main
// loop until the window closes.
int main(int argc, char* argv[]) {
    gExeDir = argc > 0 && argv && argv[0] ? std::filesystem::path(argv[0]).parent_path()
                                          : std::filesystem::path{};
    glfwSetErrorCallback(onGlfwError);
    if (!glfwInit()) {
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE); // Spec, Technical: OpenGL 3.3 core profile
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SAMPLES, 4); // 4x multisampling (smoother edges)

    GLFWwindow* window = glfwCreateWindow(1200, 800, "Doctor Strange's Sanctum",
                                          nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "Could not create an OpenGL 3.3 window.\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    if (!gladLoadGL(glfwGetProcAddress)) { // glad loads the OpenGL function pointers for this context
        std::fprintf(stderr, "Could not load OpenGL functions.\n");
        glfwTerminate();
        return 1;
    }
    glfwSwapInterval(1); // vsync: wait for the screen refresh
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
    gOriginalLibraryLighting = gLibraryLighting; // save the original values: updateRoomEffects() restarts from these every frame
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
    gAudioSystem.initMusic(assetPath("audio/SpotiDownloader.com - Library Fight - Alan Silvestri.mp3"));
    gAudioSystem.initEffects(assetPath("audio/sfx/footsteps.mp3"), assetPath("audio/sfx/interact.mp3"),
                             assetPath("audio/sfx/scene_switch.mp3"), assetPath("audio/sfx/boundary_hit.mp3"));
    {
        std::string libraryNames;
        std::size_t libraryCount = 0;
        for (const sanctum::ModelSlot& slot : sanctum::libraryModels()) {
            if (!slot.placed) continue;
            if (!libraryNames.empty()) libraryNames += ", ";
            libraryNames += slot.name + " (" + slot.path + ")";
            ++libraryCount;
        }
        if (!libraryNames.empty()) libraryNames += ", ";
        libraryNames += "Victor von Doom (";
        libraryNames += sanctum::doomModelPath;
        libraryNames += ")";
        ++libraryCount;
        std::printf("Library: %zu unique imported models: %s\n", libraryCount, libraryNames.c_str());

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

    // Main loop: one iteration per frame. deltaSeconds = real time since the last frame, so
    // movement and animation run at the same speed at any frame rate (Spec, Keyboard
    // navigation: movement must be time-based). Most systems get it capped at 0.1 s so a
    // long pause (e.g. dragging the window) does not cause a huge jump.
    bool wasHittingBoundary = false;
    double previous = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents(); // runs the input callbacks above for any pending events
        const double now = glfwGetTime();
        const auto deltaSeconds = static_cast<float>(now - previous);
        previous = now;
        // Movement, camera smoothing and animation all use elapsed time.
        navigation.update(deltaSeconds);
        const bool wasdHeld = movementKeys[0] || movementKeys[1] || movementKeys[2] || movementKeys[3];
        const bool hittingBoundary = navigation.hitBoundaryThisFrame();
        if (hittingBoundary && !wasHittingBoundary) {
            gAudioSystem.playBoundaryHit(gAudioSfxConfig.boundaryHitVolume); // sound once when the player first walks into a boundary (Spec, Scenes: boundaries)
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
        applyAudioVolumes(); // mute + master + music volume
        renderFrame(window);
        glfwSwapBuffers(window); // show the finished frame (double buffering)
    }

    gAudioSystem.shutdown();
    gStormAudio.shutdown();
    glfwTerminate();
    return 0;
}
