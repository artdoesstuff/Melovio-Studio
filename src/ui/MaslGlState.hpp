#pragma once

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

namespace melovio::ui {

/// MASL leaves its own program and textures bound; ImGui's renderer expects none.
inline void restoreGlStateAfterMasl() noexcept {
    using ActiveTexture = void (APIENTRY*)(GLenum);
    using BindOne = void (APIENTRY*)(GLuint);
    static const auto active_texture = reinterpret_cast<ActiveTexture>(SDL_GL_GetProcAddress("glActiveTexture"));
    static const auto bind_vertex_array = reinterpret_cast<BindOne>(SDL_GL_GetProcAddress("glBindVertexArray"));
    static const auto use_program = reinterpret_cast<BindOne>(SDL_GL_GetProcAddress("glUseProgram"));
    if (active_texture) active_texture(0x84C0u /* GL_TEXTURE0 */);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (bind_vertex_array) bind_vertex_array(0);
    if (use_program) use_program(0);
}

} // namespace melovio::ui
