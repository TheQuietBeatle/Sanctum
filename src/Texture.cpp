#include "Texture.hpp"

#define STB_IMAGE_IMPLEMENTATION // only in ONE .cpp file
#include "stb_image.h"

#include <cstdio>

namespace sanctum {

GLuint loadTexture(const char* path, bool srgb) {
    stbi_set_flip_vertically_on_load(true);
    int w = 0;
    int h = 0;
    int ch = 0;
    unsigned char* data = stbi_load(path, &w, &h, &ch, 0);
    if (!data) {
        std::printf("Failed to load %s: %s\n", path, stbi_failure_reason());
        return 0;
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

    stbi_image_free(data);
    std::printf("Loaded %s (%dx%d, %d channels)\n", path, w, h, ch);
    return id;
}

} // namespace sanctum
