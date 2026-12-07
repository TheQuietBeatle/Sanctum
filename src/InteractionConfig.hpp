#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace sanctum {

enum class InteractionId : int {
    LibraryBooks,
    LibraryTorch,
    LibraryCandle,
    LibraryTable,
    RelicAltar,
    RelicCircle,
    RelicSpellbook,
    RelicFrame,
    RelicChest,
    Count
};

struct InteractionCameraPreset {
    // Direction from the object toward the camera. Position is derived from the framed bounds,
    // vertical FOV and viewport aspect ratio, so every preset has the same measured fill target.
    std::array<float, 3> eyeDirection{0.0F, 0.0F, 1.0F};
    std::array<float, 3> lookAtOffset{};
    float verticalFovDegrees{48.0F};
    float projectedBoundsWidth{1.0F};
    float projectedBoundsHeight{1.0F};
    float framingMargin{1.10F};
    float targetCoverage{0.72F};
    float transitionSeconds{0.42F};
    float returnSeconds{0.42F};
    float spellbookFlightLimit{0.55F};

    [[nodiscard]] float distance(float aspect) const {
        constexpr float pi = 3.14159265358979323846F;
        const float tangent = std::tan(verticalFovDegrees * pi / 360.0F);
        const float safeAspect = std::max(aspect, 0.1F);
        const float fill = std::clamp(targetCoverage, 0.1F, 0.95F);
        const float heightDistance = projectedBoundsHeight * framingMargin / (2.0F * tangent * fill);
        const float widthDistance = projectedBoundsWidth * framingMargin /
                                    (2.0F * safeAspect * tangent * fill);
        return std::max(heightDistance, widthDistance);
    }
};

struct InteractionObjectConfig {
    float range{};
    float angleDegrees{};
    float duration{3.2F};
    float rise{0.35F};
    float rotationDegrees{180.0F};
    float scaleAmount{0.18F};
    float emissiveAmount{0.85F};
    InteractionCameraPreset camera;
};

struct InteractionConfig {
    std::array<InteractionObjectConfig, static_cast<int>(InteractionId::Count)> objects{{
        // name/range/angle/duration/rise/rotation/scale/glow/camera(direction, aim, FOV, animated bounds)
        {2.0F, 30.0F, 3.4F, 0.45F, 430.0F, 0.22F, 0.9F,
         {{0.0F, 0.10F, 1.0F}, {0.0F, 0.20F, 0.0F}, 44.0F, 1.10F, 0.82F, 1.10F, 0.72F}},
        {3.0F, 45.0F, 3.2F, 0.0F, -12.0F, 0.95F, 0.8F,
         {{1.0F, 0.0F, 0.0F}, {0.0F, -0.20F, 0.0F}, 48.0F, 0.55F, 0.86F, 1.10F, 0.72F}},
        {2.0F, 30.0F, 3.2F, 0.22F, 360.0F, 0.20F, 1.2F,
         {{0.45F, 0.25F, 0.86F}, {0.0F, 0.14F, 0.0F}, 44.0F, 0.55F, 0.55F, 1.15F, 0.72F}},
        {3.5F, 45.0F, 3.6F, 0.38F, 20.0F, 0.0F, 0.6F,
         {{0.0F, 0.40F, 0.92F}, {0.0F, 0.18F, 0.0F}, 50.0F, 2.25F, 1.30F, 1.12F, 0.72F}},
        {2.0F, 30.0F, 3.5F, 0.0F, 0.0F, 0.0F, 0.9F,
         {{0.0F, 0.65F, 0.76F}, {0.0F, 0.0F, 0.0F}, 50.0F, 1.60F, 1.80F, 1.10F, 0.72F}},
        {3.5F, 45.0F, 3.3F, 0.0F, 540.0F, 0.12F, 0.8F,
         {{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F}, 78.0F, 6.90F, 6.90F, 1.05F, 0.78F}},
        {2.0F, 30.0F, 3.5F, 0.0F, 720.0F, 0.0F, 0.65F,
         {{0.45F, 0.20F, 0.87F}, {0.0F, 0.0F, 0.0F}, 44.0F, 0.98F, 0.98F, 1.15F, 0.72F, 0.42F, 0.42F, 0.55F}},
        {3.5F, 45.0F, 3.5F, 0.0F, 0.0F, 0.18F, 0.7F,
         {{1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 0.0F}, 70.0F, 2.20F, 6.20F, 1.10F, 0.72F}},
        {2.5F, 40.0F, 3.4F, 0.0F, 75.0F, 0.14F, 1.2F,
         {{-0.88F, 0.44F, 0.36F}, {0.0F, 0.08F, 0.0F}, 44.0F, 1.05F, 0.95F, 1.10F, 0.72F}}
    }};
    std::array<float, 3> magicGreen{0.2F, 1.0F, 0.35F};
    std::array<float, 3> chestGoldGreen{0.58F, 1.0F, 0.36F};
    std::array<float, 3> candleWarm{1.0F, 0.55F, 0.2F};
    std::array<float, 3> candleGlow{1.0F, 0.65F, 0.25F};
    std::array<float, 3> candleMoonBlue{0.45F, 0.55F, 0.9F};
    float candleLightBoost{2.0F};
    float portalZoomAmount{0.38F};
    float portalEmissiveBoost{1.5F};
    float portalUvTranslation{0.08F};
    float torchScaleReduction{0.94F};
    float windowShakeMeters{0.025F};
    float windowShakeRadiansPerSecond{55.0F};
    float relicSpotInnerDegrees{5.0F};
    float relicSpotOuterDegrees{8.0F};
    float relicGemRise{0.48F};
    float relicGemSpinDegreesPerSecond{380.0F};
    float relicGemSize{0.085F};
    float relicGemPulseScale{0.55F};
    float relicGemEmissive{2.3F};
    float bookHalfWidth{0.075F};
    float bookHalfDepth{0.10F};
    float bookOpenDegrees{76.0F};
    float chestGlowRise{0.36F};
    float chestLightIntensity{3.6F};
};

} // namespace sanctum
