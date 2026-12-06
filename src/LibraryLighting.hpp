#pragma once

// Every light value of the Library in one place, so horror mode (or anything else) can
// animate them at run time: dim the room, change colours, strobe the entrance, etc. The demo
// keeps one mutable instance (gLibraryLighting in NavigationDemoGL.cpp) and evaluates it each
// frame with the elapsed time; nothing here is cached anywhere else.
//
// Units: world metres (the hall is scaled by libraryHallScale / libraryHallScaleZ),
// attenuation = 1 / (constant + linear * d + quadratic * d^2). Colours are written as they
// should look on screen (sRGB, 0..1, like the 0-255 srgb() colours in the demo) and converted
// to linear with displayToLinear() before lighting; intensities and ambient are linear.

#include "sanctum/NavigationController.hpp"
#include "sanctum/SceneModels.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cmath>

namespace sanctum {

// sRGB display colour -> linear (gamma 2.2, matching the demo's srgb() helper and output).
inline glm::vec3 displayToLinear(glm::vec3 c) { return glm::pow(glm::max(c, glm::vec3(0.0F)), glm::vec3(2.2F)); }

struct LightAttenuation {
    float constant{1.0F};
    float linear{0.09F};
    float quadratic{0.032F};
    [[nodiscard]] glm::vec3 asVec3() const { return {constant, linear, quadratic}; }
};

// A flickering candle flame. Light = color * intensity * flicker(t), where
// flicker(t) = 1 + flickerSlow * sin(13 t + seed) + flickerFast * sin(29 t + 2 seed).
struct CandleLight {
    glm::vec3 position{};
    glm::vec3 color{1.0F, 0.55F, 0.2F};
    float intensity{1.0F};
    LightAttenuation attenuation{1.0F, 0.7F, 1.8F}; // fades out by about 2.5 m
    float seed{0.0F};
    float flickerSlow{0.15F};
    float flickerFast{0.1F};
    bool enabled{true};

    [[nodiscard]] float flicker(float t) const {
        return 1.0F + flickerSlow * std::sin(13.0F * t + seed) + flickerFast * std::sin(29.0F * t + 2.0F * seed);
    }
};

// Moonlight: a directional light masked to one beam, as if it came through a single high
// window. A point is lit when, followed back towards the moon, it passes through the window
// rectangle (centre x/z and half sizes on the horizontal plane y = windowHeight).
struct MoonLight {
    glm::vec3 color{0.45F, 0.55F, 0.9F};
    float intensity{0.25F};
    glm::vec3 towardsLight{0.45F, 1.0F, 0.12F}; // normalised when used; steep, from high in the east
    float windowHeight{14.0F};
    glm::vec2 windowCenter{0.0F, 0.0F};        // set by makeLibraryLighting() from beamFloorCenter
    glm::vec2 windowHalfSize{5.0F, 0.75F};
    float edgeSoftness{0.25F};                 // metres of soft edge around the beam
    bool enabled{true};
};

// One cone light (inner/outer half angles in degrees, smooth falloff between them).
struct SpotLight {
    glm::vec3 position{};
    glm::vec3 target{};
    glm::vec3 color{1.0F, 0.9F, 0.75F};
    float intensity{0.6F};
    float innerDegrees{12.0F};
    float outerDegrees{18.0F};
    LightAttenuation attenuation{1.0F, 0.0F, 0.02F};
    bool enabled{true};
};

// The green light at the entrance. Light = color * intensity * (pulseBase + pulseAmount *
// sin(pulseSpeed * t)): a slow, ominous pulse instead of a flicker.
struct EntranceLight {
    glm::vec3 position{};
    glm::vec3 color{0.15F, 1.0F, 0.3F};
    float intensity{1.4F};
    LightAttenuation attenuation{1.0F, 0.35F, 0.45F}; // reaches about 4 m
    float pulseBase{0.75F};
    float pulseAmount{0.25F};
    float pulseSpeed{1.6F};
    // The emissive rim around the doorframe (not lit, not fogged) and the floor mist.
    float rimEmissive{1.5F};
    float rimThickness{0.04F}; // half thickness of the strips, metres
    float mistAlpha{0.15F};
    bool enabled{true};

    [[nodiscard]] float pulse(float t) const { return pulseBase + pulseAmount * std::sin(pulseSpeed * t); }
};

struct LibraryLighting {
    glm::vec3 ambient{0.008F, 0.008F, 0.008F};
    glm::vec3 fogColor{0.01F, 0.01F, 0.015F};
    float fogDensity{0.09F}; // exponential: visibility = exp(-density * distance)
    MoonLight moon;
    std::array<CandleLight, 4> candles{};
    SpotLight spot;
    EntranceLight entranceLight;
};

// Positions of the props the lights belong to (shared with the demo's drawing code).
namespace library_props {
constexpr float s = libraryHallScale;
constexpr float sz = libraryHallScaleZ;
// Candle on the reading table, at its +X end beside the book set: the candle stands on the
// tabletop and its light sits 0.35 m above the top (just above the flame).
inline glm::vec3 tableCandleBase() { return {0.62F, libraryTableHeight, libraryDeskZ() + 0.18F}; }
inline glm::vec3 deskCandle() { return tableCandleBase() + glm::vec3(0.0F, 0.35F, 0.0F); }
// Middle of the book set on the table (spotlight target).
inline glm::vec3 bookSetCenter() {
    const Vec3 c = libraryBookSetCenter();
    return {c.x, c.y + 0.1F, c.z};
}
// Floor candelabra beside the west apse column (inside the column's blocked clearance).
inline glm::vec3 candelabraBase() { return {-1.072F * s + 0.15F, 0.0F, 1.033F * sz - 0.62F}; }
constexpr float candelabraHeight = 1.75F;
// Wall sconce on the north-east pier (west face, near the entrance). The west middle pier
// holds the wall torch model instead (libraryTorchBase() / libraryTorchFlame()).
inline glm::vec3 entranceSconce() { return {1.262F * s - 0.085F * s - 0.12F, 2.05F, -1.721F * sz}; }
inline glm::vec3 torchFlame() {
    const Vec3 f = libraryTorchFlame();
    return {f.x, f.y, f.z};
}
// East door: the door leaves sit at model x = 2.19..2.22, z = -1.704..-1.222, up to y = 0.785
// (model units over the bounding-box floor; the model stands 0.0075 units low).
inline float doorX() { return 2.19F * s; }
inline float doorCenterZ() { return -1.463F * sz; }
inline float doorHalfWidth() { return 0.241F * sz; }
inline float doorTop() { return (0.785F - 0.0075F) * s; }
inline float doorBottom() { return (0.043F - 0.0075F) * s; }
inline float bayFloor() { return (0.036F - 0.0075F) * s; }
// Inner wall face (bookcase fronts) on the east side, where the door bay opens into the hall.
inline float eastWallX() { return 1.710F * s; }
} // namespace library_props

// The default (very dark, horror-like) Library lighting.
inline LibraryLighting makeLibraryLighting() {
    namespace p = library_props;
    LibraryLighting l;

    // Moon beam: lands on the floor as a strip across the nave south of the desk.
    const glm::vec3 beamFloorCenter{-2.0F, 0.0F, 4.0F};
    const glm::vec3 L = glm::normalize(l.moon.towardsLight);
    const float t = l.moon.windowHeight / L.y;
    l.moon.windowCenter = {beamFloorCenter.x + L.x * t, beamFloorCenter.z + L.z * t};

    // Candles: reading table (y = table top + 0.35), candelabra, entrance sconce, wall torch.
    l.candles[0].position = p::deskCandle();
    l.candles[0].intensity = 2.6F;
    l.candles[0].seed = 0.0F;
    l.candles[1].position = p::candelabraBase() + glm::vec3(0.0F, p::candelabraHeight + 0.12F, 0.0F);
    l.candles[1].intensity = 3.4F; // three flames
    l.candles[1].seed = 2.1F;
    l.candles[2].position = p::entranceSconce() + glm::vec3(-0.12F, 0.2F, 0.0F);
    l.candles[2].intensity = 2.6F;
    l.candles[2].seed = 4.3F;
    l.candles[3].position = p::torchFlame();
    l.candles[3].intensity = 2.6F;
    l.candles[3].seed = 5.7F;

    // Spotlight hung just under the canopy (underside 3.2 m), down onto the magic book set.
    l.spot.target = p::bookSetCenter();
    l.spot.position = {l.spot.target.x + 0.2F, libraryCanopyUnderside - 0.1F, l.spot.target.z + 0.4F};

    // Green light just inside the entrance, at head height, slightly into the room.
    l.entranceLight.position = {p::eastWallX() - 0.4F, 2.2F, p::doorCenterZ()};
    return l;
}

} // namespace sanctum
