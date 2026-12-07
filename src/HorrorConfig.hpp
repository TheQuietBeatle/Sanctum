#pragma once

namespace sanctum {

struct HorrorConfig {
    float ambientScale{0.56F};
    float fogDensityScale{1.2F};
    float candleIntensityScale{0.72F};
    float flickerAmount{0.22F};
    float flickerHz{2.8F};
    float cameraShakeMeters{0.025F};
    float cameraRollRadians{0.004F};
    float cameraShakeHz{7.0F};
    float objectDriftMeters{0.045F};
    float objectTiltDegrees{2.5F};
    float doomStaySeconds{16.0F};
    float stormMinSeconds{2.5F};
    float stormMaxSeconds{5.0F};
};

} // namespace sanctum
