#pragma once

#include <glad/gl.h>

namespace sanctum {

// Loads an image file into a mipmapped, repeating 2D texture.
// Pass srgb = true for colour maps (albedo/diffuse) and false for data maps
// (normal, roughness, ...). Returns 0 and prints a message if loading fails.
// flipVertically matches OpenGL's bottom-left UV origin; pass false for glTF models,
// whose UVs already use a top-left origin.
// maxSize > 0 halves the image (2x2 box filter) until both sides are <= maxSize, which
// keeps large 4K model textures from using hundreds of MB of GPU memory.
// outWidth / outHeight, when given, receive the image's original size in pixels.
GLuint loadTexture(const char* path, bool srgb, bool flipVertically = true, int maxSize = 0,
                   int* outWidth = nullptr, int* outHeight = nullptr);

} // namespace sanctum
