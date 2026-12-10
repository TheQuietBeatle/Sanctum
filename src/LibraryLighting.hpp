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

// How it connects: the lighting shader in NavigationDemoGL.cpp receives these values as uniforms
// every frame (ambient, fog, the moon as the directional light, the candles and torch as point
// lights, the reading-table spotlight). Horror mode multiplies them down and makes them flicker;
// the E interactions with the torch and the table candle animate them.
// Spec, Lighting: at least three light sources of different types (directional = moon,
// point = candles / torch, spot = the reading-table spotlight), lit in the team's own shaders,
// with colour / intensity changing automatically (flicker, pulse) and by key (L: candle colour).
#include "sanctum/NavigationController.hpp"
#include "sanctum/SceneModels.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cmath>

namespace sanctum {

// sRGB display colour -> linear (gamma 2.2, matching the demo's srgb() helper and output).
inline glm::vec3 displayToLinear(glm::vec3 displayColor) { return glm::pow(glm::max(displayColor, glm::vec3(0.0F)), glm::vec3(2.2F)); }

// How a point or spot light fades with distance d (see the formula above).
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

    // Called every frame by the demo with the elapsed time; two sine waves of different speeds give an
    // irregular, natural-looking flicker. `seed` shifts each candle so they do not flicker in step.
    [[nodiscard]] float flicker(float timeSeconds) const {
        return 1.0F + flickerSlow * std::sin(13.0F * timeSeconds + seed) + flickerFast * std::sin(29.0F * timeSeconds + 2.0F * seed);
    }
};

// Moonlight: a directional light masked to one beam through the medieval window on the east
// wall (gallery level). A point is lit when, followed back towards the moon, it passes through
// the window's opening: a rectangle in the wall plane x = windowPlaneX (centre z/y, half sizes
// z/y). The moon is 45 degrees up in the east, so the beam clears the gallery's edge and lands
// as a slanted strip on the nave floor east of the reading table.
struct MoonLight {
    glm::vec3 color{0.45F, 0.55F, 0.9F};
    float intensity{0.25F};
    glm::vec3 towardsLight{0.9F, 0.9F, 0.12F}; // normalised when used; 45 degrees up, from the east
    float windowPlaneX{libraryWindowWallX};
    glm::vec2 windowCenter{libraryWindowZ, libraryWindowSill + 0.5F * libraryWindowHeight};
    glm::vec2 windowHalfSize{0.55F, 1.55F};
    float edgeSoftness{0.15F};                 // metres of soft edge around the beam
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

    [[nodiscard]] float pulse(float timeSeconds) const { return pulseBase + pulseAmount * std::sin(pulseSpeed * timeSeconds); }
};

// All of the Library's lights together.
struct LibraryLighting {
    glm::vec3 ambient{0.008F, 0.008F, 0.008F};
    glm::vec3 fogColor{0.012F, 0.012F, 0.014F};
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
inline glm::vec3 tableCandleBase() {
    const Vec3 base = libraryTableCandleBase();
    return {base.x, base.y, base.z};
}
inline glm::vec3 deskCandle() { return tableCandleBase() + glm::vec3(0.0F, 0.35F, 0.0F); }
// Middle of the book set on the table (spotlight target).
inline glm::vec3 bookSetCenter() {
    const Vec3 center = libraryBookSetCenter();
    return {center.x, center.y + 0.1F, center.z};
}
// Floor candelabra beside the west apse column (inside the column's blocked clearance).
inline glm::vec3 candelabraBase() { return {-1.072F * s + 0.15F, 0.0F, 1.033F * sz - 0.62F}; }
constexpr float candelabraHeight = 1.75F;
// Wall sconce on the north-east pier (west face, near the entrance). The west middle pier
// holds the wall torch model instead (libraryTorchBase() / libraryTorchFlame()).
inline glm::vec3 entranceSconce() { return {1.262F * s - 0.085F * s - 0.12F, 2.05F, -1.721F * sz}; }
inline glm::vec3 torchFlame() {
    const Vec3 flame = libraryTorchFlame();
    return {flame.x, flame.y, flame.z};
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
// Called once to initialise gLibraryLighting (and the saved copy horror mode restores from).
inline LibraryLighting makeLibraryLighting() {
    namespace props = library_props;
    LibraryLighting lighting;

    // Candles: reading table (y = table top + 0.35), candelabra, entrance sconce, wall torch.
    lighting.candles[0].position = props::deskCandle();
    lighting.candles[0].intensity = 2.6F;
    lighting.candles[0].seed = 0.0F;
    lighting.candles[1].position = props::candelabraBase() + glm::vec3(0.0F, props::candelabraHeight + 0.12F, 0.0F);
    lighting.candles[1].intensity = 3.4F; // three flames
    lighting.candles[1].seed = 2.1F;
    lighting.candles[2].position = props::entranceSconce() + glm::vec3(-0.12F, 0.2F, 0.0F);
    lighting.candles[2].intensity = 2.6F;
    lighting.candles[2].seed = 4.3F;
    lighting.candles[3].position = props::torchFlame();
    lighting.candles[3].intensity = 2.6F;
    lighting.candles[3].seed = 5.7F;

    // Spotlight from high above, down onto the magic book set on the reading table.
    lighting.spot.target = props::bookSetCenter();
    lighting.spot.position = lighting.spot.target + glm::vec3(0.4F, 4.6F, 0.9F);

    // Green light just inside the entrance, at head height, slightly into the room.
    lighting.entranceLight.position = {props::eastWallX() - 0.4F, 2.2F, props::doorCenterZ()};
    return lighting;
}

} // namespace sanctum
