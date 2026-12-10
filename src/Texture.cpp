// Texture.cpp
// Implements loadTexture() (see Texture.hpp): decode an image file with stb_image, optionally
// shrink it, and upload it to the GPU as a mipmapped OpenGL texture.
#include "Texture.hpp"

#define STB_IMAGE_IMPLEMENTATION // only in ONE .cpp file
#include "stb_image.h"

#include <algorithm>
#include <cstdio>

namespace sanctum {

namespace {

// Halves an image in place with a 2x2 box filter (odd edges clamp to the last pixel).
// data: the pixel bytes, row by row, `channels` bytes per pixel.
// width / height: updated to the new, halved size. Called by loadTexture() when maxSize is set.
void halveImage(unsigned char* data, int& width, int& height, int channels) {
    const int newWidth = width > 1 ? width / 2 : 1;
    const int newHeight = height > 1 ? height / 2 : 1;
    for (int y = 0; y < newHeight; ++y) {
        // y0 / y1: the two source rows that make up output row y.
        const int y0 = std::min(y * 2, height - 1);
        const int y1 = std::min(y * 2 + 1, height - 1);
        for (int x = 0; x < newWidth; ++x) {
            // x0 / x1: the two source columns that make up output column x.
            const int x0 = std::min(x * 2, width - 1);
            const int x1 = std::min(x * 2 + 1, width - 1);
            for (int c = 0; c < channels; ++c) {
                // Sum of the 2x2 block of source pixels for channel c.
                const int sum = data[(y0 * width + x0) * channels + c] + data[(y0 * width + x1) * channels + c] +
                                data[(y1 * width + x0) * channels + c] + data[(y1 * width + x1) * channels + c];
                // Writing to index (y*newWidth+x) never overtakes the source rows still to be read.
                // (sum + 2) / 4 is the average, rounded to the nearest integer.
                data[(y * newWidth + x) * channels + c] = static_cast<unsigned char>((sum + 2) / 4);
            }
        }
    }
    width = newWidth;
    height = newHeight;
}

} // namespace

// Called while scenes are built (models, room surfaces, props, portal photos).
// Returns the new OpenGL texture id, or 0 if the file could not be read.
GLuint loadTexture(const char* path, bool srgb, bool flipVertically, int maxSize, int* outWidth,
                   int* outHeight) {
    // stb_image reads images top row first; OpenGL expects the bottom row first, so flip
    // unless the model format (glTF) already expects top-first UVs.
    stbi_set_flip_vertically_on_load(flipVertically ? 1 : 0);
    int width = 0;
    int height = 0;
    int channels = 0;
    // Last argument 0 = keep the file's own channel count (1 grey, 2 grey+alpha, 3 RGB, 4 RGBA).
    unsigned char* data = stbi_load(path, &width, &height, &channels, 0);
    if (!data) {
        std::printf("Failed to load %s: %s\n", path, stbi_failure_reason());
        return 0;
    }
    const int originalW = width;
    const int originalH = height;
    if (outWidth) *outWidth = width;
    if (outHeight) *outHeight = height;
    while (maxSize > 0 && (width > maxSize || height > maxSize)) {
        halveImage(data, width, height, channels);
    }

    // Match the GPU storage format to the channel count so alpha is never dropped.
    // Colour maps use an sRGB internal format, so the GPU converts them to linear light
    // when the shader samples them (needed for correct lighting and gamma correction).
    GLenum pixelFormat = GL_RGBA;
    GLenum internalFormat = GL_RGBA8;
    switch (channels) {
    case 1: pixelFormat = GL_RED; internalFormat = GL_R8; break;
    case 2: pixelFormat = GL_RG; internalFormat = GL_RG8; break;
    case 3: pixelFormat = GL_RGB; internalFormat = srgb ? GL_SRGB8 : GL_RGB8; break;
    default: pixelFormat = GL_RGBA; internalFormat = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8; break;
    }

    GLuint textureId = 0;
    glGenTextures(1, &textureId);                // create a texture object
    glBindTexture(GL_TEXTURE_2D, textureId);     // make it the current 2D texture
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);       // rows are tightly packed (RGB rows are not 4-byte aligned)
    // Upload the pixels to the GPU (mip level 0).
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, pixelFormat,
                 GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);             // smaller copies for distant surfaces
    // Repeat the texture outside 0..1 UVs (lets floors and walls tile).
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    // Trilinear filtering when shrunk, bilinear when magnified.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // Swizzle: make 1- and 2-channel images read as grey (R,R,R) in the shader,
    // with alpha 1 (one channel) or alpha from the second channel (two channels).
    if (channels == 1) {
        const GLint swizzle[4] = {GL_RED, GL_RED, GL_RED, GL_ONE};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    } else if (channels == 2) {
        const GLint swizzle[4] = {GL_RED, GL_RED, GL_RED, GL_GREEN};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    }

    stbi_image_free(data); // the GPU has its own copy now
    if (width != originalW || height != originalH) {
        std::printf("Loaded %s (%dx%d -> %dx%d, %d channels)\n", path, originalW, originalH, width, height, channels);
    } else {
        std::printf("Loaded %s (%dx%d, %d channels)\n", path, width, height, channels);
    }
    return textureId;
}

} // namespace sanctum
