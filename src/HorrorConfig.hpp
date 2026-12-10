// HorrorConfig.hpp
// Every tunable number of horror mode ("Doom stalker mode") in one place.
//
// NavigationDemoGL.cpp keeps one global copy (gHorrorConfig). While horror mode is on, its
// per-frame lighting update multiplies the Library and Relic Room light values by these
// factors, shakes the camera, and makes some objects drift and tilt on their own.
//
// Spec, Horror: one key toggles a horror effect in any scene, at any time, with camera movement
// (shake), light effects (dimming and flicker) and objects animating slowly on their own.
#pragma once

namespace sanctum {

struct HorrorConfig {
    float ambientScale{0.56F};          // Ambient light is multiplied by this (darker room).
    float fogDensityScale{1.2F};        // Fog density is multiplied by this (thicker fog).
    float candleIntensityScale{0.72F};  // Candle / torch point lights are dimmed by this factor.
    float flickerAmount{0.22F};         // Depth of the light flicker: lights dip by up to 22%.
    float flickerHz{2.8F};              // Flicker speed, cycles per second.
    float cameraShakeMeters{0.025F};    // Camera shake offset size, metres.
    float cameraRollRadians{0.004F};    // Camera roll (tilt around the view axis) size, radians.
    float cameraShakeHz{7.0F};          // Camera shake speed, cycles per second.
    float objectDriftMeters{0.045F};    // How far drifting objects bob up and down, metres.
    float objectTiltDegrees{2.5F};      // How far drifting objects tilt / sway, degrees.
    float doomStaySeconds{16.0F};       // Seconds Doom stays at one spawn point before teleporting.
    float stormMinSeconds{2.5F};        // Shortest gap between lightning strikes, seconds.
    float stormMaxSeconds{5.0F};        // Longest gap between lightning strikes, seconds.
};

} // namespace sanctum
