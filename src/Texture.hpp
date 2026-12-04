#pragma once

#include <glad/gl.h>

namespace sanctum {

// Loads an image file into a mipmapped, repeating 2D texture.
// Pass srgb = true for colour maps (albedo/diffuse) and false for data maps
// (normal, roughness, ...). Returns 0 and prints a message if loading fails.
GLuint loadTexture(const char* path, bool srgb);

} // namespace sanctum
