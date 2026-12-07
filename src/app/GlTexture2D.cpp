#include "GlTexture2D.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

namespace melovio::app {

namespace {
void selectTextureUnit0() noexcept {
    using ActiveTexFn = void (APIENTRY*)(GLenum);
    static auto fn = reinterpret_cast<ActiveTexFn>(SDL_GL_GetProcAddress("glActiveTexture"));
    if (fn) fn(0x84C0u /* GL_TEXTURE0 */);
}
} // namespace

GlTexture2D::~GlTexture2D() {
    destroy();
}

void GlTexture2D::uploadRGBA(int width, int height, const std::uint8_t* rgba_pixels) {
    if (width <= 0 || height <= 0 || !rgba_pixels) return;

    selectTextureUnit0();

    if (tex_id_ == 0u) {
        GLuint id = 0;
        glGenTextures(1, &id);
        tex_id_ = static_cast<std::uint32_t>(id);
    }

    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex_id_));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    if (width != width_ || height != height_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, rgba_pixels);
        width_ = width;
        height_ = height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
                        GL_RGBA, GL_UNSIGNED_BYTE, rgba_pixels);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void GlTexture2D::destroy() {
    if (tex_id_ != 0u) {
        GLuint id = static_cast<GLuint>(tex_id_);
        glDeleteTextures(1, &id);
        tex_id_ = 0u;
    }
    width_ = 0;
    height_ = 0;
}

} // namespace melovio::app
