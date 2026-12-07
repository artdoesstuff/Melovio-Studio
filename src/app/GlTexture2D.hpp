#pragma once

#include <cstdint>

namespace melovio::app {

/// Lightweight OpenGL 2D RGBA8 texture wrapper for GPU-accelerated spectrograms.
class GlTexture2D {
public:
    GlTexture2D() = default;
    ~GlTexture2D();

    GlTexture2D(const GlTexture2D&) = delete;
    GlTexture2D& operator=(const GlTexture2D&) = delete;

    void uploadRGBA(int width, int height, const std::uint8_t* rgba_pixels);
    void destroy();

    std::uint32_t id() const noexcept { return tex_id_; }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    bool valid() const noexcept { return tex_id_ != 0u && width_ > 0 && height_ > 0; }

private:
    std::uint32_t tex_id_ = 0u;
    int width_ = 0;
    int height_ = 0;
};

} // namespace melovio::app
