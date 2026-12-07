#include "Texture.hpp"

#define STB_IMAGE_IMPLEMENTATION // only in ONE .cpp file
#include "stb_image.h"

#include <algorithm>
#include <cstdio>

namespace sanctum {

namespace {

// Halves an image in place with a 2x2 box filter (odd edges clamp to the last pixel).
void halveImage(unsigned char* data, int& w, int& h, int ch) {
    const int nw = w > 1 ? w / 2 : 1;
    const int nh = h > 1 ? h / 2 : 1;
    for (int y = 0; y < nh; ++y) {
        const int y0 = std::min(y * 2, h - 1);
        const int y1 = std::min(y * 2 + 1, h - 1);
        for (int x = 0; x < nw; ++x) {
            const int x0 = std::min(x * 2, w - 1);
            const int x1 = std::min(x * 2 + 1, w - 1);
            for (int c = 0; c < ch; ++c) {
                const int sum = data[(y0 * w + x0) * ch + c] + data[(y0 * w + x1) * ch + c] +
                                data[(y1 * w + x0) * ch + c] + data[(y1 * w + x1) * ch + c];
                // Writing to index (y*nw+x) never overtakes the source rows still to be read.
                data[(y * nw + x) * ch + c] = static_cast<unsigned char>((sum + 2) / 4);
            }
        }
    }
    w = nw;
    h = nh;
}

} // namespace

GLuint loadTexture(const char* path, bool srgb, bool flipVertically, int maxSize, int* outWidth,
                   int* outHeight) {
    stbi_set_flip_vertically_on_load(flipVertically ? 1 : 0);
    int w = 0;
    int h = 0;
    int ch = 0;
    unsigned char* data = stbi_load(path, &w, &h, &ch, 0);
    if (!data) {
        std::printf("Failed to load %s: %s\n", path, stbi_failure_reason());
        return 0;
    }
    const int originalW = w;
    const int originalH = h;
    if (outWidth) *outWidth = w;
    if (outHeight) *outHeight = h;
    while (maxSize > 0 && (w > maxSize || h > maxSize)) {
        halveImage(data, w, h, ch);
    }

    // Match the GPU storage format to the channel count so alpha is never dropped.
    GLenum fmt = GL_RGBA;
    GLenum internal = GL_RGBA8;
    switch (ch) {
    case 1: fmt = GL_RED; internal = GL_R8; break;
    case 2: fmt = GL_RG; internal = GL_RG8; break;
    case 3: fmt = GL_RGB; internal = srgb ? GL_SRGB8 : GL_RGB8; break;
    default: fmt = GL_RGBA; internal = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8; break;
    }

    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal), w, h, 0, fmt,
                 GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (ch == 1) {
        const GLint swizzle[4] = {GL_RED, GL_RED, GL_RED, GL_ONE};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    } else if (ch == 2) {
        const GLint swizzle[4] = {GL_RED, GL_RED, GL_RED, GL_GREEN};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    }

    stbi_image_free(data);
    if (w != originalW || h != originalH) {
        std::printf("Loaded %s (%dx%d -> %dx%d, %d channels)\n", path, originalW, originalH, w, h, ch);
    } else {
        std::printf("Loaded %s (%dx%d, %d channels)\n", path, w, h, ch);
    }
    return id;
}

} // namespace sanctum
