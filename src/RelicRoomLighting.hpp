#pragma once

// Every light value of the Relic Room in one place, like LibraryLighting.hpp (same units,
// same conventions: colours are display sRGB 0..1 converted with displayToLinear(), intensities
// and ambient are linear, attenuation = 1 / (constant + linear * d + quadratic * d^2)). The demo
// keeps one mutable instance (gRelicRoomLighting in NavigationDemoGL.cpp) and evaluates it each
// frame, so horror mode can dim, recolour or strobe anything here at run time.
//
// Mood: as dark as the Library. Near-black ambient and fog that swallows the far walls; pale
// moonlight in strips through the east clerestory windows; four short-range flickering candles,
// each lighting one feature; a narrow spotlight that makes the central altar the brightest
// spot in the room; a faint warm uplight from the altar so the carved ceiling is just readable;
// the four location pictures glow faintly, like windows to other places.

#include "LibraryLighting.hpp"

#include <glm/glm.hpp>

#include <array>

namespace sanctum {

// Moonlight through the clerestory windows of the east wall (x = +12, outer face at +12.6,
// openings 1.4 m wide and 2.4 m tall with the sill at 5.8 m, centred at z = -10.5, -3.5, 3.5,
// 10.5). A directional light masked to those openings: a point is lit when, followed back
// towards the moon, it passes through one of them. It lands as strips on the floor and on the
// sides of the window openings, nowhere else.
struct RelicMoonLight {
    glm::vec3 color{0.45F, 0.55F, 0.9F};
    float intensity{0.25F};
    glm::vec3 towardsLight{0.65F, 1.0F, 0.12F}; // normalised when used: steep (56 degrees up), from the east
    float windowPlaneX{12.6F};                  // outer face of the east wall
    std::array<float, 4> windowCentersZ{-10.5F, -3.5F, 3.5F, 10.5F};
    float windowCenterY{7.0F};
    glm::vec2 windowHalfSize{0.7F, 1.2F};        // half width (z), half height (y)
    float edgeSoftness{0.08F};
    bool enabled{false}; // solid cave walls replace the windowed stone shell
};

// A steady point light (no flicker).
struct LampLight {
    glm::vec3 position{};
    glm::vec3 color{1.0F, 0.7F, 0.42F};
    float intensity{0.2F};
    LightAttenuation attenuation{1.0F, 0.0F, 0.012F};
    bool enabled{true};
};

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
inline RelicRoomLighting makeRelicRoomLighting() {
    namespace p = relic_props;
    RelicRoomLighting l;

    // Flames sit 0.05 m above each candle; the light is 0.1 m above the flame.
    const glm::vec3 flame{0.0F, p::candleHeight + 0.15F, 0.0F};
    const glm::vec3 onStand{0.0F, p::standHeight, 0.0F};
    l.candles[0].position = p::nicheCandleBase() + onStand + flame;
    l.candles[0].intensity = 2.2F;
    l.candles[0].seed = 0.0F;
    l.candles[1].position = p::altarStandBase() + onStand + flame;
    l.candles[1].intensity = 2.6F;
    l.candles[1].seed = 1.7F;
    l.candles[2].position = p::pictureStandBase() + onStand + flame;
    l.candles[2].intensity = 2.6F;
    l.candles[2].seed = 3.9F;
    l.candles[3].position = p::spellbookStandBase() + onStand + flame;
    l.candles[3].intensity = 2.6F;
    l.candles[3].seed = 5.3F;
    l.candles[4].position = p::altarStandNW() + onStand + flame;
    l.candles[4].intensity = 2.2F;
    l.candles[4].seed = 0.8F;
    l.candles[5].position = p::altarStandNE() + onStand + flame;
    l.candles[5].intensity = 2.2F;
    l.candles[5].seed = 2.7F;
    l.candles[6].position = p::altarStandSW() + onStand + flame;
    l.candles[6].intensity = 2.2F;
    l.candles[6].seed = 4.5F;
    for (CandleLight& c : l.candles) {
        c.color = {1.0F, 0.55F, 0.2F};
        c.attenuation = {1.0F, 0.7F, 1.8F};
    }

    // Narrow spotlight from high above (just under the carved ceiling), straight down onto
    // the altar.
    l.spot.target = p::altarTop();
    l.spot.position = p::altarTop() + glm::vec3(0.0F, 7.0F, 0.0F);
    l.spot.color = {1.0F, 0.92F, 0.8F};
    l.spot.intensity = 3.0F;
    l.spot.innerDegrees = 12.0F;
    l.spot.outerDegrees = 18.0F;
    l.spot.attenuation = {1.0F, 0.0F, 0.02F};

    l.uplight.position = p::altarTop() + glm::vec3(0.0F, 0.25F, 0.0F);
    return l;
}

} // namespace sanctum
