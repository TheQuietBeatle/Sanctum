#pragma once

// Every light value of the Relic Room in one place, like LibraryLighting.hpp (same units,
// same conventions: colours are display sRGB 0..1 converted with displayToLinear(), intensities
// and ambient are linear, attenuation = 1 / (constant + linear * d + quadratic * d^2)). The demo
// keeps one mutable instance (gRelicRoomLighting in NavigationDemoGL.cpp) and evaluates it each
// frame, so horror mode can dim, recolour or strobe anything here at run time.
//
// Mood: as dark as the Library. Near-black ambient and fog that swallows the far walls; pale
// moonlight in strips through the east clerestory windows; four short-range flickering candles,
// each lighting one feature; a narrow spotlight that makes the central pedestal the brightest
// spot in the room; the four location pictures glow faintly, like windows to other places.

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
    bool enabled{true};
};

struct RelicRoomLighting {
    glm::vec3 ambient{0.008F, 0.008F, 0.008F};
    glm::vec3 fogColor{0.01F, 0.01F, 0.015F};
    float fogDensity{0.07F}; // exponential: visibility = exp(-density * distance)
    RelicMoonLight moon;
    // Candles: [0] west niche, [1] beside the stone column, [2] beside the Location 4 frame,
    // [3] beside the spellbook. Warm, short range (1.0 / 0.7 / 1.8), flickering.
    std::array<CandleLight, 4> candles{};
    SpotLight spot;
    float pictureEmissive{0.35F};  // the location pictures' own glow (still fogged)
    float pictureShimmer{0.002F};  // UV offset amplitude: offset = pictureShimmer * sin(t)
    float modelGlow{0.6F};         // emissive strength of glowing models (the spell circle)
};

// Positions of the props the lights belong to (shared with the demo's drawing code).
namespace relic_props {
// West wall niche at z = 0: opening 1.6 m wide, sill 0.6 m, 0.45 m deep (back at x = -12.45).
// The candle stands on the sill, 0.2 m in from the room-side edge of the niche.
inline glm::vec3 nicheCandleBase() { return {-12.2F, 0.6F, 0.0F}; }
// The standalone stone column near the entrance (east side), and the iron candle stand
// beside it (inside the column's blocked circle, on the side facing the spawn).
inline glm::vec3 columnPosition() {
    const Vec3 c = relicColumnPosition();
    return {c.x, c.y, c.z};
}
// Beside the column's south-west corner (its base is 1.53 m square), inside its blocked circle.
inline glm::vec3 columnStandBase() { return columnPosition() + glm::vec3(-1.0F, 0.0F, 0.5F); }
// Candle stand just in front of the Location 4 arch (x = 10.8, z = 5, opening 1.8 m), by its
// south pier, outside the walkable area (x > 9).
inline glm::vec3 pictureStandBase() { return {10.0F, 0.0F, 6.5F}; }
// Candle stand beside the spellbook's stone block (-6, 9).
inline glm::vec3 spellbookStandBase() { return {-6.9F, 0.0F, 8.1F}; }
constexpr float standHeight = 1.25F;  // iron stand; the candle on top adds 0.2 m
constexpr float candleHeight = 0.2F;
// Top of the central pedestal (code-built: 1.0 m block and a 0.08 m slab).
inline glm::vec3 pedestalTop() { return {0.0F, 1.07F, 0.0F}; }
} // namespace relic_props

// The default (dark, horror-like) Relic Room lighting.
inline RelicRoomLighting makeRelicRoomLighting() {
    namespace p = relic_props;
    RelicRoomLighting l;

    // Flames sit 0.05 m above each candle; the light is 0.1 m above the flame.
    const glm::vec3 flame{0.0F, p::candleHeight + 0.15F, 0.0F};
    const glm::vec3 onStand{0.0F, p::standHeight, 0.0F};
    l.candles[0].position = p::nicheCandleBase() + flame + glm::vec3(0.15F, 0.0F, 0.0F); // just outside the niche
    l.candles[0].intensity = 2.2F;
    l.candles[0].seed = 0.0F;
    l.candles[1].position = p::columnStandBase() + onStand + flame;
    l.candles[1].intensity = 2.6F;
    l.candles[1].seed = 1.7F;
    l.candles[2].position = p::pictureStandBase() + onStand + flame;
    l.candles[2].intensity = 2.6F;
    l.candles[2].seed = 3.9F;
    l.candles[3].position = p::spellbookStandBase() + onStand + flame;
    l.candles[3].intensity = 2.6F;
    l.candles[3].seed = 5.3F;
    for (CandleLight& c : l.candles) {
        c.color = {1.0F, 0.55F, 0.2F};
        c.attenuation = {1.0F, 0.7F, 1.8F};
    }

    // Narrow spotlight from high above, straight down onto the pedestal.
    l.spot.target = p::pedestalTop();
    l.spot.position = p::pedestalTop() + glm::vec3(0.0F, 7.5F, 0.0F);
    l.spot.color = {1.0F, 0.92F, 0.8F};
    l.spot.intensity = 3.0F;
    l.spot.innerDegrees = 12.0F;
    l.spot.outerDegrees = 18.0F;
    l.spot.attenuation = {1.0F, 0.0F, 0.02F};
    return l;
}

} // namespace sanctum
