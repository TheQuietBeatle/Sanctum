#pragma once

// Every light value of the Relic Room in one place, like LibraryLighting.hpp (same units,
// same conventions: colours are display sRGB 0..1 converted with displayToLinear(), intensities
// and ambient are linear, attenuation = 1 / (constant + linear * d + quadratic * d^2)). The demo
// keeps one mutable instance (gRelicRoomLighting in NavigationDemoGL.cpp) and evaluates it each
// frame, so horror mode can dim, recolour or strobe anything here at run time.
//
// Mood: as dark as the Library. Near-black ambient and fog that swallows the far walls; pale
// moonlight in strips through the east clerestory windows; seven short-range flickering candles,
// each lighting one feature; a narrow spotlight that makes the central altar the brightest
// spot in the room; a faint warm uplight from the altar so the carved ceiling is just readable;
// the four location pictures glow faintly, like windows to other places.

// How it connects: the demo's lighting shader receives these values as uniforms every frame
// while the Relic Room is shown. Horror mode dims and flickers them; the altar and frame E
// interactions animate the spotlight and the picture glow.
// Spec, Lighting: directional = the moon, point = the candles (and the uplight), spot = the narrow
// altar spotlight; all three types in this scene too.
// NOTE: the "Mood" text above speaks of moonlight through the east clerestory windows, while
// RelicMoonLight below describes an overhead opening in the cave ceiling; one of the two
// descriptions is out of date.
#include "LibraryLighting.hpp"

#include <glm/glm.hpp>

#include <array>

namespace sanctum {

// Moonlight through an overhead cave ceiling opening (y = 8.2 m, centred near the altar/rotunda),
// casting a soft pale-blue patch across the textured floor, altar, and columns.
struct RelicMoonLight {
    glm::vec3 color{0.45F, 0.55F, 0.9F};
    float intensity{0.42F};
    glm::vec3 towardsLight{0.22F, 1.0F, 0.14F};
    // (Named "X" like the Library's MoonLight field, but here it holds a height on the y axis.)
    float windowPlaneX{8.2F};                   // ceiling plane height (y = 8.2 m)
    std::array<float, 4> windowCentersZ{-10.5F, -3.5F, 3.5F, 10.5F};
    float windowCenterY{7.0F};
    glm::vec2 windowHalfSize{2.4F, 2.4F};       // skylight opening half-size (x, z)
    float edgeSoftness{0.40F};
    bool enabled{true};
};

// A steady point light (no flicker).
struct LampLight {
    glm::vec3 position{};
    glm::vec3 color{1.0F, 0.7F, 0.42F};
    float intensity{0.2F};
    LightAttenuation attenuation{1.0F, 0.0F, 0.012F};
    bool enabled{true};
};

// All of the Relic Room's lights together.
struct RelicRoomLighting {
    glm::vec3 ambient{0.008F, 0.008F, 0.008F};
    glm::vec3 fogColor{0.012F, 0.012F, 0.014F};
    float fogDensity{0.07F}; // exponential: visibility = exp(-density * distance)
    RelicMoonLight moon;
    // Candles: [0] west wall stand, [1] altar SE, [2] Location 4 stand, [3] spellbook stand,
    // [4] altar NW, [5] altar NE, [6] altar SW. 7 candles + 1 uplight = 8 (MAX_LIGHTS).
    std::array<CandleLight, 7> candles{};
    SpotLight spot;
    // Faint warm light just above the altar, reaching the carved ceiling 7 m up (about 1/40
    // of the spotlight's strength on the altar; the carving is only just readable).
    LampLight uplight;
    float pictureEmissive{0.6F};   // the location pictures' own glow, like lit windows (still fogged)
    float pictureShimmer{0.002F};  // UV offset amplitude: offset = pictureShimmer * sin(t)
    float modelGlow{0.6F};         // emissive strength of glowing models (the spell circle)
};

// Positions of the props the lights belong to (shared with the demo's drawing code).
namespace relic_props {
// Candle stand beside the west cave wall at z = 0, just inside the rock face.
inline glm::vec3 nicheCandleBase() { return {-10.6F, 0.0F, 0.0F}; }
// Iron candle stands around the altar (outside its 1.0 m blocked circle).
inline glm::vec3 altarStandBase() { return {1.05F, 0.0F, 0.85F}; }
inline glm::vec3 altarStandNW() { return {-1.05F, 0.0F, -0.85F}; }
inline glm::vec3 altarStandNE() { return {0.95F, 0.0F, -0.95F}; }
inline glm::vec3 altarStandSW() { return {-0.95F, 0.0F, 0.95F}; }
// Candle stand just in front of the Location 4 arch (x = 10.8, z = 5, opening 1.8 m), by its
// south pier, outside the walkable area (x > 9).
inline glm::vec3 pictureStandBase() { return {10.0F, 0.0F, 6.5F}; }
// Candle stand beside the spellbook's stone block (-6, 9).
inline glm::vec3 spellbookStandBase() { return {-6.9F, 0.0F, 8.1F}; }
constexpr float standHeight = 1.25F;  // iron stand; the candle on top adds 0.2 m
constexpr float candleHeight = 0.2F;
// Top of the altar (the cut-down stone column's capital) at the room centre.
inline glm::vec3 altarTop() { return {0.0F, relicAltarHeight, 0.0F}; }
} // namespace relic_props

// The default (dark, horror-like) Relic Room lighting.
// Called once to initialise gRelicRoomLighting (and the saved copy horror mode restores from).
inline RelicRoomLighting makeRelicRoomLighting() {
    namespace props = relic_props;
    RelicRoomLighting lighting;

    // Flames sit 0.05 m above each candle; the light is 0.1 m above the flame.
    const glm::vec3 flame{0.0F, props::candleHeight + 0.15F, 0.0F};
    const glm::vec3 onStand{0.0F, props::standHeight, 0.0F};
    lighting.candles[0].position = props::nicheCandleBase() + onStand + flame;
    lighting.candles[0].intensity = 2.2F;
    lighting.candles[0].seed = 0.0F;
    lighting.candles[1].position = props::altarStandBase() + onStand + flame;
    lighting.candles[1].intensity = 2.6F;
    lighting.candles[1].seed = 1.7F;
    lighting.candles[2].position = props::pictureStandBase() + onStand + flame;
    lighting.candles[2].intensity = 2.6F;
    lighting.candles[2].seed = 3.9F;
    lighting.candles[3].position = props::spellbookStandBase() + onStand + flame;
    lighting.candles[3].intensity = 2.6F;
    lighting.candles[3].seed = 5.3F;
    lighting.candles[4].position = props::altarStandNW() + onStand + flame;
    lighting.candles[4].intensity = 2.2F;
    lighting.candles[4].seed = 0.8F;
    lighting.candles[5].position = props::altarStandNE() + onStand + flame;
    lighting.candles[5].intensity = 2.2F;
    lighting.candles[5].seed = 2.7F;
    lighting.candles[6].position = props::altarStandSW() + onStand + flame;
    lighting.candles[6].intensity = 2.2F;
    lighting.candles[6].seed = 4.5F;
    for (CandleLight& candle : lighting.candles) {
        candle.color = {1.0F, 0.55F, 0.2F};
        candle.attenuation = {1.0F, 0.7F, 1.8F};
    }

    // Narrow spotlight from high above (just under the carved ceiling), straight down onto
    // the altar.
    lighting.spot.target = props::altarTop();
    lighting.spot.position = props::altarTop() + glm::vec3(0.0F, 7.0F, 0.0F);
    lighting.spot.color = {1.0F, 0.92F, 0.8F};
    lighting.spot.intensity = 3.0F;
    // NOTE: the demo's per-frame lighting update overwrites innerDegrees / outerDegrees every frame
    // (10 +- 1.5 and 16 +- 1.8 degrees, a slow pulse), so these two values only matter during the
    // altar interaction, which blends the cone from them (updateRoomEffects in the demo).
    lighting.spot.innerDegrees = 12.0F;
    lighting.spot.outerDegrees = 18.0F;
    lighting.spot.attenuation = {1.0F, 0.0F, 0.02F};

    lighting.uplight.position = props::altarTop() + glm::vec3(0.0F, 0.25F, 0.0F);
    return lighting;
}

} // namespace sanctum
