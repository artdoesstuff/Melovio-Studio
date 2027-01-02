#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "masl_gl.hpp"
#include "../../compiler/pack.hpp"
#include "../../sim/scene.hpp"
#include <filesystem>
#include <system_error>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__)
  #define GL_SILENCE_DEPRECATION
  #include <OpenGL/gl3.h>
#elif defined(__linux__)
  #include <GL/gl.h>
  #include <GL/glext.h>
  #include <dlfcn.h>
  #include <cstddef>

  #define MASL_LINUX_GL_FUNCS(X) \
    X(void, glGenVertexArrays, (GLsizei n, GLuint* arrays)) \
    X(void, glDeleteVertexArrays, (GLsizei n, const GLuint* arrays)) \
    X(void, glBindVertexArray, (GLuint array)) \
    X(void, glGenBuffers, (GLsizei n, GLuint* buffers)) \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint* buffers)) \
    X(void, glBindBuffer, (GLenum target, GLuint buffer)) \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
    X(void, glTexBuffer, (GLenum target, GLenum internalformat, GLuint buffer)) \
    X(GLuint, glCreateShader, (GLenum type)) \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar* const* str, const GLint* len)) \
    X(void, glCompileShader, (GLuint shader)) \
    X(void, glGetShaderiv, (GLuint shader, GLenum pname, GLint* params)) \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glDeleteShader, (GLuint shader)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint program, GLuint shader)) \
    X(void, glLinkProgram, (GLuint program)) \
    X(void, glGetProgramiv, (GLuint program, GLenum pname, GLint* params)) \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glUseProgram, (GLuint program)) \
    X(void, glDeleteProgram, (GLuint program)) \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar* name)) \
    X(void, glUniform1i, (GLint loc, GLint v0)) \
    X(void, glUniform1f, (GLint loc, GLfloat v0)) \
    X(void, glUniform2f, (GLint loc, GLfloat v0, GLfloat v1)) \
    X(void, glUniform4f, (GLint loc, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)) \
    X(void, glUniform4fv, (GLint loc, GLsizei count, const GLfloat* value)) \
    X(void, glGenFramebuffers, (GLsizei n, GLuint* framebuffers)) \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint* framebuffers)) \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer)) \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum att, GLenum textarget, GLuint tex, GLint level)) \
    X(void, glBlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
    X(void, glActiveTexture, (GLenum texture)) \
    X(void, glBindBufferBase, (GLenum target, GLuint index, GLuint buffer)) \
    X(GLuint, glGetUniformBlockIndex, (GLuint program, const GLchar* name)) \
    X(void, glUniformBlockBinding, (GLuint program, GLuint block, GLuint binding)) \
    X(void, glDrawBuffers, (GLsizei n, const GLenum* bufs)) \
    X(void, glBlendFuncSeparate, (GLenum sRGB, GLenum dRGB, GLenum sA, GLenum dA)) \
    X(void, glDrawArraysInstanced, (GLenum mode, GLint first, GLsizei count, GLsizei instancecount)) \
    X(void, glGenerateMipmap, (GLenum target)) \
    X(void*, glMapBuffer, (GLenum target, GLenum access)) \
    X(GLboolean, glUnmapBuffer, (GLenum target))

  namespace masl_gl_loader {
    #define DECL_LGL(ret, name, args) typedef ret (*PFN_##name) args; static PFN_##name p_##name = nullptr;
    MASL_LINUX_GL_FUNCS(DECL_LGL)
    #undef DECL_LGL

    static void* get_proc(const char* name) {
        using PfnGetProcGlx = void* (*)(const unsigned char*);
        using PfnGetProcEgl = void* (*)(const char*);
        static PfnGetProcGlx p_glx = nullptr;
        static PfnGetProcEgl p_egl = nullptr;
        static bool probed = false;
        if (!probed) {
            probed = true;
            void* lib_gl = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
            if (!lib_gl) lib_gl = dlopen("libGL.so", RTLD_LAZY | RTLD_LOCAL);
            if (lib_gl) {
                p_glx = reinterpret_cast<PfnGetProcGlx>(dlsym(lib_gl, "glXGetProcAddressARB"));
                if (!p_glx) p_glx = reinterpret_cast<PfnGetProcGlx>(dlsym(lib_gl, "glXGetProcAddress"));
            }
            void* lib_egl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
            if (!lib_egl) lib_egl = dlopen("libEGL.so", RTLD_LAZY | RTLD_LOCAL);
            if (lib_egl) {
                p_egl = reinterpret_cast<PfnGetProcEgl>(dlsym(lib_egl, "eglGetProcAddress"));
            }
        }
        void* fn = nullptr;
        if (p_glx) fn = p_glx(reinterpret_cast<const unsigned char*>(name));
        if (!fn && p_egl) fn = p_egl(name);
        if (!fn) fn = dlsym(RTLD_DEFAULT, name);
        return fn;
    }

    static void load() {
        if (p_glCreateProgram) return;
        #define LOAD_LGL(ret, name, args) p_##name = reinterpret_cast<PFN_##name>(get_proc(#name));
        MASL_LINUX_GL_FUNCS(LOAD_LGL)
        #undef LOAD_LGL
    }
  } // namespace masl_gl_loader

  #define glGenVertexArrays     masl_gl_loader::p_glGenVertexArrays
  #define glDeleteVertexArrays  masl_gl_loader::p_glDeleteVertexArrays
  #define glBindVertexArray     masl_gl_loader::p_glBindVertexArray
  #define glGenBuffers          masl_gl_loader::p_glGenBuffers
  #define glDeleteBuffers       masl_gl_loader::p_glDeleteBuffers
  #define glBindBuffer          masl_gl_loader::p_glBindBuffer
  #define glBufferData          masl_gl_loader::p_glBufferData
  #define glTexBuffer           masl_gl_loader::p_glTexBuffer
  #define glCreateShader        masl_gl_loader::p_glCreateShader
  #define glShaderSource        masl_gl_loader::p_glShaderSource
  #define glCompileShader       masl_gl_loader::p_glCompileShader
  #define glGetShaderiv         masl_gl_loader::p_glGetShaderiv
  #define glGetShaderInfoLog    masl_gl_loader::p_glGetShaderInfoLog
  #define glDeleteShader        masl_gl_loader::p_glDeleteShader
  #define glCreateProgram       masl_gl_loader::p_glCreateProgram
  #define glAttachShader        masl_gl_loader::p_glAttachShader
  #define glLinkProgram         masl_gl_loader::p_glLinkProgram
  #define glGetProgramiv        masl_gl_loader::p_glGetProgramiv
  #define glGetProgramInfoLog   masl_gl_loader::p_glGetProgramInfoLog
  #define glUseProgram          masl_gl_loader::p_glUseProgram
  #define glDeleteProgram       masl_gl_loader::p_glDeleteProgram
  #define glGetUniformLocation  masl_gl_loader::p_glGetUniformLocation
  #define glUniform1i           masl_gl_loader::p_glUniform1i
  #define glUniform1f           masl_gl_loader::p_glUniform1f
  #define glUniform2f           masl_gl_loader::p_glUniform2f
  #define glUniform4f           masl_gl_loader::p_glUniform4f
  #define glUniform4fv          masl_gl_loader::p_glUniform4fv
  #define glGenFramebuffers     masl_gl_loader::p_glGenFramebuffers
  #define glDeleteFramebuffers  masl_gl_loader::p_glDeleteFramebuffers
  #define glBindFramebuffer     masl_gl_loader::p_glBindFramebuffer
  #define glFramebufferTexture2D masl_gl_loader::p_glFramebufferTexture2D
  #define glBlitFramebuffer     masl_gl_loader::p_glBlitFramebuffer
  #define glActiveTexture       masl_gl_loader::p_glActiveTexture
  #define glBindBufferBase      masl_gl_loader::p_glBindBufferBase
  #define glGetUniformBlockIndex masl_gl_loader::p_glGetUniformBlockIndex
  #define glUniformBlockBinding masl_gl_loader::p_glUniformBlockBinding
  #define glDrawBuffers         masl_gl_loader::p_glDrawBuffers
  #define glBlendFuncSeparate   masl_gl_loader::p_glBlendFuncSeparate
  #define glDrawArraysInstanced masl_gl_loader::p_glDrawArraysInstanced
  #define glGenerateMipmap      masl_gl_loader::p_glGenerateMipmap
  #define glMapBuffer           masl_gl_loader::p_glMapBuffer
  #define glUnmapBuffer         masl_gl_loader::p_glUnmapBuffer
#elif defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <GL/gl.h>
  #include <cstddef>

  typedef char GLchar;
  typedef ptrdiff_t GLsizeiptr;

  #define GL_ARRAY_BUFFER 0x8892
  #define GL_TEXTURE_BUFFER 0x8C2A
  #define GL_STREAM_DRAW 0x88E0
  #define GL_STREAM_READ 0x88E1
  #define GL_PIXEL_PACK_BUFFER 0x88EB
  #define GL_READ_ONLY 0x88B8
  #define GL_RGBA32F 0x8814
  #define GL_RGBA16F 0x881A
  #define GL_HALF_FLOAT 0x140B
  #define GL_R8 0x8229
  #define GL_RED 0x1903
  #define GL_FRAGMENT_SHADER 0x8B30
  #define GL_VERTEX_SHADER 0x8B31
  #define GL_COMPILE_STATUS 0x8B81
  #define GL_LINK_STATUS 0x8B82
  #define GL_FRAMEBUFFER 0x8D40
  #define GL_READ_FRAMEBUFFER 0x8CA8
  #define GL_DRAW_FRAMEBUFFER 0x8CA9
  #define GL_COLOR_ATTACHMENT0 0x8CE0
  #define GL_COLOR_ATTACHMENT1 0x8CE1
  #define GL_UNIFORM_BUFFER 0x8A11
  #define GL_INVALID_INDEX 0xFFFFFFFFu
  #define GL_CLAMP_TO_EDGE 0x812F
  #define GL_LINEAR_MIPMAP_LINEAR 0x2703
  #define GL_TEXTURE0 0x84C0
  #define GL_TEXTURE1 0x84C1
  #define GL_TEXTURE2 0x84C2
  #define GL_TEXTURE3 0x84C3
  #define GL_TEXTURE4 0x84C4
  #define GL_TEXTURE5 0x84C5

  #define MASL_GL_FUNCS(X) \
    X(void, glGenVertexArrays, (GLsizei n, GLuint* arrays)) \
    X(void, glDeleteVertexArrays, (GLsizei n, const GLuint* arrays)) \
    X(void, glBindVertexArray, (GLuint array)) \
    X(void, glGenBuffers, (GLsizei n, GLuint* buffers)) \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint* buffers)) \
    X(void, glBindBuffer, (GLenum target, GLuint buffer)) \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
    X(void, glTexBuffer, (GLenum target, GLenum internalformat, GLuint buffer)) \
    X(GLuint, glCreateShader, (GLenum type)) \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar* const* str, const GLint* len)) \
    X(void, glCompileShader, (GLuint shader)) \
    X(void, glGetShaderiv, (GLuint shader, GLenum pname, GLint* params)) \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glDeleteShader, (GLuint shader)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint program, GLuint shader)) \
    X(void, glLinkProgram, (GLuint program)) \
    X(void, glGetProgramiv, (GLuint program, GLenum pname, GLint* params)) \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glUseProgram, (GLuint program)) \
    X(void, glDeleteProgram, (GLuint program)) \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar* name)) \
    X(void, glUniform1i, (GLint loc, GLint v0)) \
    X(void, glUniform1f, (GLint loc, GLfloat v0)) \
    X(void, glUniform2f, (GLint loc, GLfloat v0, GLfloat v1)) \
    X(void, glUniform4f, (GLint loc, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)) \
    X(void, glUniform4fv, (GLint loc, GLsizei count, const GLfloat* value)) \
    X(void, glGenFramebuffers, (GLsizei n, GLuint* framebuffers)) \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint* framebuffers)) \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer)) \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum att, GLenum textarget, GLuint tex, GLint level)) \
    X(void, glBlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
    X(void, glActiveTexture, (GLenum texture)) \
    X(void, glBindBufferBase, (GLenum target, GLuint index, GLuint buffer)) \
    X(GLuint, glGetUniformBlockIndex, (GLuint program, const GLchar* name)) \
    X(void, glUniformBlockBinding, (GLuint program, GLuint block, GLuint binding)) \
    X(void, glDrawBuffers, (GLsizei n, const GLenum* bufs)) \
    X(void, glBlendFuncSeparate, (GLenum sRGB, GLenum dRGB, GLenum sA, GLenum dA)) \
    X(void, glDrawArraysInstanced, (GLenum mode, GLint first, GLsizei count, GLsizei instancecount)) \
    X(void, glGenerateMipmap, (GLenum target)) \
    X(void*, glMapBuffer, (GLenum target, GLenum access)) \
    X(GLboolean, glUnmapBuffer, (GLenum target))

  #define DECL_GL(ret, name, args) typedef ret (APIENTRY *PFN_##name) args; static PFN_##name name = nullptr;
  MASL_GL_FUNCS(DECL_GL)
  #undef DECL_GL

  static void masl_load_win32_gl() {
      if (glCreateProgram) return;
      #define LOAD_GL(ret, name, args) name = reinterpret_cast<PFN_##name>(wglGetProcAddress(#name));
      MASL_GL_FUNCS(LOAD_GL)
      #undef LOAD_GL
  }
#endif

namespace masl {

namespace {

constexpr uint8_t kFallbackFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00},
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, {0x6C,0xFE,0x6C,0x6C,0xFE,0x6C,0x00,0x00},
    {0x18,0x7E,0xC0,0x7C,0x06,0xFC,0x18,0x00}, {0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00,0x00},
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, {0x06,0x0C,0x18,0x30,0x60,0xC0,0x00,0x00},
    {0x7C,0xC6,0xCE,0xD6,0xE6,0xC6,0x7C,0x00}, {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    {0x7C,0xC6,0x06,0x1C,0x70,0xC6,0xFE,0x00}, {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00},
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00},
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00},
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00},
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30},
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00},
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, {0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0x00},
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00},
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00},
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00},
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00},
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00},
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06},
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, {0x7C,0xC6,0xE0,0x78,0x0E,0xC6,0x7C,0x00},
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00},
    {0xC6,0x6C,0x38,0x38,0x38,0x6C,0xC6,0x00}, {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00},
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00},
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x00,0x00}, {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00},
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF},
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00},
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00},
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00},
    {0x38,0x6C,0x60,0xF0,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0xF8},
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00},
    {0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C}, {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00},
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, {0x00,0x00,0xEC,0xFE,0xD6,0xC6,0xC6,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E},
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x7C,0xC0,0x7C,0x06,0xFC,0x00},
    {0x30,0x30,0x7C,0x30,0x30,0x34,0x18,0x00}, {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00},
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, {0x00,0x00,0xC6,0xC6,0xD6,0xFE,0x6C,0x00},
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0xFC},
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00},
    {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00},
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}
};

const char* kFullScreenVS = R"GLSL(
#version 330 core
out vec2 vUV;
void main() {
    vec2 pos = vec2((gl_VertexID & 1) * 2.0 - 1.0,
                    (gl_VertexID & 2)       - 1.0);
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

const char* kShaderRectVS = R"GLSL(
#version 330 core
uniform vec4 uMaslXform0;
uniform vec4 uMaslXform1;
uniform vec4 uMaslCam0;
uniform vec4 uMaslCam1;
uniform vec4 uMaslRect;
uniform vec2 uMaslTarget;
out vec2 vUV;  // (0, 0) = top-left of the rect
out vec2 vPos; // Position in script units
void main() {
    vUV  = vec2(float(gl_VertexID & 1), float((gl_VertexID & 2) >> 1));
    vPos = uMaslRect.xy + vUV * uMaslRect.zw;
    vec3 world  = vec3(dot(uMaslXform0.xyz, vec3(vPos, 1.0)), dot(uMaslXform1.xyz, vec3(vPos, 1.0)), 1.0);
    vec2 screen = vec2(dot(uMaslCam0.xyz, world), dot(uMaslCam1.xyz, world));
    gl_Position = vec4(screen.x / uMaslTarget.x * 2.0 - 1.0, 1.0 - screen.y / uMaslTarget.y * 2.0, 0.0, 1.0);
}
)GLSL";

const char* kSdfPrimVS = R"GLSL(
#version 330 core
uniform samplerBuffer uCommands;
uniform samplerBuffer uAuxBuf;
uniform int           uBaseInstance;
uniform vec2          uResolution;
uniform vec4          uCamRow0;
uniform vec4          uCamRow1;

flat out uint  vType;
flat out uint  vFlags;
flat out uint  vAssetId;
flat out vec4  vFillCol;
flat out vec4  vStrokeCol;
flat out vec4  vGeom;
flat out vec4  vParams;
out vec2       vLocalPos;
out vec2       vUV;
out float      vPixelScale;
flat out float vFeather;

vec4 unpack_rgba8(uint c) {
    return vec4(float((c >>  0u) & 255u),
                float((c >>  8u) & 255u),
                float((c >> 16u) & 255u),
                float((c >> 24u) & 255u)) / 255.0;
}

vec2 apply_affine(vec4 r0, vec4 r1, vec2 p) {
    return vec2(r0.x * p.x + r0.y * p.y + r0.z,
                r1.x * p.x + r1.y * p.y + r1.z);
}

void main() {
    int base = (gl_InstanceID + uBaseInstance) * 5;
    vec4 t0 = texelFetch(uCommands, base + 0);
    vec4 t1 = texelFetch(uCommands, base + 1);
    vec4 t2 = texelFetch(uCommands, base + 2);
    vec4 t3 = texelFetch(uCommands, base + 3);
    vec4 t4 = texelFetch(uCommands, base + 4);

    vType      = floatBitsToUint(t0.x);
    vFlags     = floatBitsToUint(t0.y);
    vFillCol   = unpack_rgba8(floatBitsToUint(t0.z));
    vStrokeCol = unpack_rgba8(floatBitsToUint(t0.w));
    vAssetId   = floatBitsToUint(t2.z);
    vGeom      = t3;
    vParams    = t4;
    vFeather   = max(t2.w, 0.0);

    float fpad = (vFeather > 1.05) ? (vFeather * 0.55) : 1.0;
    float pad  = t4.y * 0.5 + fpad + 3.0;
    uint  shIdx = (vFlags >> 16u) & 0xFFFFu;
    vec2  shMinExtra = vec2(0.0);
    vec2  shMaxExtra = vec2(0.0);
    if (shIdx > 0u) {
        vec4 sh = texelFetch(uAuxBuf, int(shIdx - 1u));
        float sPad = max(sh.z, 0.0) * 1.5 + 4.0;
        shMinExtra = min(vec2(0.0), sh.xy) - vec2(sPad);
        shMaxExtra = max(vec2(0.0), sh.xy) + vec2(sPad);
    }
    vec2 bmin, bmax;
    if (vType == 1u || vType == 2u) {
        bmin = t3.xy - vec2(pad);
        bmax = t3.xy + t3.zw + vec2(pad);
    } else if (vType == 3u) {
        bmin = t3.xy - vec2(t3.z + pad);
        bmax = t3.xy + vec2(t3.z + pad);
    } else if (vType == 5u || vType == 6u || vType == 8u || vType == 12u) {
        bmin = t3.xy;
        bmax = t3.xy + t3.zw;
    } else if (vType == 7u) {
        bmin = t3.xy - vec2(pad);
        bmax = t3.zw + vec2(pad);
    } else {
        bmin = min(t3.xy, t3.zw) - vec2(pad);
        bmax = max(t3.xy, t3.zw) + vec2(pad);
    }

    bmin += shMinExtra;
    bmax += shMaxExtra;
    vec2 corner = vec2((gl_VertexID & 1) != 0 ? bmax.x : bmin.x,
                       (gl_VertexID & 2) != 0 ? bmax.y : bmin.y);
    vLocalPos = corner;
    vUV = vec2((gl_VertexID & 1) != 0 ? t4.z : t4.x,
               (gl_VertexID & 2) != 0 ? t4.w : t4.y);

    vec4 rigR0 = vec4(t1.x, t1.z, t2.x, 0.0);
    vec4 rigR1 = vec4(t1.y, t1.w, t2.y, 0.0);
    vec2 world = apply_affine(rigR0, rigR1, corner);
    vec2 screen = ((vFlags & 4u) != 0u) ? world : apply_affine(uCamRow0, uCamRow1, world);

    float camScale = ((vFlags & 4u) != 0u) ? 1.0 : length(vec2(uCamRow0.x, uCamRow1.x));
    float sx = length(vec2(rigR0.x, rigR1.x)) * camScale;
    vPixelScale = max(sx, 0.001);

    vec2 ndc = vec2((screen.x / uResolution.x) * 2.0 - 1.0,
                    1.0 - (screen.y / uResolution.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

const char* kSdfPrimFS = R"GLSL(
#version 330 core
uniform sampler2D     uFontAtlas;
uniform int           uFontIsSdf;
uniform sampler2D     uBlitTex;
uniform samplerBuffer uPathSegs;
uniform samplerBuffer uAuxBuf;
uniform sampler2D     uClipTex;
uniform int           uHasClip;
uniform int           uIsClipPass;
uniform vec2          uResolution;

flat in uint  vType;
flat in uint  vFlags;
flat in uint  vAssetId;
flat in vec4  vFillCol;
flat in vec4  vStrokeCol;
flat in vec4  vGeom;
flat in vec4  vParams;
in vec2       vLocalPos;
in vec2       vUV;
in float      vPixelScale;
flat in float vFeather;

out vec4 oColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float vnoise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm2d(vec2 p) {
    float v = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += amp * vnoise2(p);
        p = p * 2.03 + vec2(17.1, 31.7);
        amp *= 0.5;
    }
    return v;
}

float ign_dither(vec2 fc) {
    return fract(52.9829189 * fract(dot(fc, vec2(0.06711056, 0.00583715))));
}

float sd_rounded_box(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

vec4 unpack_rgba8_fs(uint c) {
    return vec4(float((c >>  0u) & 255u),
                float((c >>  8u) & 255u),
                float((c >> 16u) & 255u),
                float((c >> 24u) & 255u)) / 255.0;
}

vec4 eval_multi_grad(float gt, uint packedDesc) {
    int start = int(packedDesc & 0xFFFFu);
    int cnt   = int((packedDesc >> 16u) & 0xFFFFu);
    vec4 s0 = texelFetch(uAuxBuf, start);
    vec4 c0 = unpack_rgba8_fs(floatBitsToUint(s0.y));
    if (gt <= s0.x || cnt <= 1) return c0;
    for (int i = 1; i < cnt; ++i) {
        vec4 s1 = texelFetch(uAuxBuf, start + i);
        vec4 c1 = unpack_rgba8_fs(floatBitsToUint(s1.y));
        if (gt <= s1.x || i + 1 == cnt) {
            float u = clamp((gt - s0.x) / max(s1.x - s0.x, 1e-5), 0.0, 1.0);
            vec4 p0 = vec4(c0.rgb * c0.a, c0.a);
            vec4 p1 = vec4(c1.rgb * c1.a, c1.a);
            vec4 pm = mix(p0, p1, u);
            return (pm.a > 1e-5) ? vec4(pm.rgb / pm.a, pm.a) : vec4(0.0);
        }
        s0 = s1; c0 = c1;
    }
    return c0;
}

float sd_segment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

float sd_capped_segment(vec2 p, vec2 a, vec2 b, float halfW, uint flags) {
    if ((flags & (4096u | 8192u)) == 0u) {
        return sd_segment(p, a, b) - halfW;
    }
    vec2 ba = b - a;
    float L = length(ba);
    if (L < 1e-5) return length(p - a) - halfW;
    vec2 dir = ba / L;
    vec2 rel = p - 0.5 * (a + b);
    float ext = ((flags & 8192u) != 0u) ? halfW : 0.0;
    vec2 d2 = vec2(abs(dot(rel, dir)) - (L * 0.5 + ext),
                   abs(dot(rel, vec2(-dir.y, dir.x))) - halfW);
    return length(max(d2, 0.0)) + min(max(d2.x, d2.y), 0.0);
}

float sd_bezier(vec2 pos, vec2 A, vec2 B, vec2 C) {
    vec2 a = B - A;
    vec2 b = A - 2.0 * B + C;
    vec2 c = a * 2.0;
    vec2 d = A - pos;
    float bb = dot(b, b);
    if (bb < 1e-6) {
        return sd_segment(pos, A, C);
    }
    float kk = 1.0 / bb;
    float kx = kk * dot(a, b);
    float ky = kk * (2.0 * dot(a, a) + dot(d, b)) / 3.0;
    float kz = kk * dot(d, a);
    float res = 0.0;
    float p = ky - kx * kx;
    float p3 = p * p * p;
    float q = kx * (2.0 * kx * kx - 3.0 * ky) + kz;
    float h = q * q + 4.0 * p3;
    if (h >= 0.0) {
        h = sqrt(h);
        vec2 x = (vec2(h, -h) - q) / 2.0;
        vec2 uv = sign(x) * pow(abs(x), vec2(1.0 / 3.0));
        float t = clamp(uv.x + uv.y - kx, 0.0, 1.0);
        vec2 qv = d + (c + b * t) * t;
        res = dot(qv, qv);
    } else {
        float z = sqrt(-p);
        float v = acos(clamp(q / (p * z * 2.0), -1.0, 1.0)) / 3.0;
        float m = cos(v);
        float n = sin(v) * 1.732050808;
        vec3 t = clamp(vec3(m + m, -n - m, n - m) * z - kx, 0.0, 1.0);
        vec2 qx = d + (c + b * t.x) * t.x;
        vec2 qy = d + (c + b * t.y) * t.y;
        res = min(dot(qx, qx), dot(qy, qy));
    }
    return sqrt(res);
}

int wind_line(vec2 a, vec2 b, vec2 p) {
    if (a.y <= p.y) {
        if (b.y > p.y && ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) > 0.0) return 1;
    } else {
        if (b.y <= p.y && ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) < 0.0) return -1;
    }
    return 0;
}

vec2 unpack_trim(uint packedVal) {
    return vec2(float(packedVal & 0xFFFFu) / 65535.0,
                float((packedVal >> 16u) & 0xFFFFu) / 65535.0);
}

float eval_dash(float sAlong, float dashPackedF, float dStroke) {
    uint dp = floatBitsToUint(dashPackedF);
    float dashLen = float(dp & 0x7FFu) * 0.25;
    float gapLen  = float((dp >> 11u) & 0x7FFu) * 0.25;
    float phase   = float((dp >> 22u) & 0x3FFu) / 1023.0;
    float period  = dashLen + gapLen;
    if (dashLen <= 0.0 || period <= 0.0) return dStroke;
    float u = mod(sAlong + phase * period, period);
    if (u < 0.0) u += period;
    float dArc = (u <= dashLen) ? -min(u, dashLen - u) : min(u - dashLen, period - u);
    return max(dStroke, dArc);
}

float quad_closest_t(vec2 pos, vec2 p0, vec2 p1, vec2 p2) {
    float bestT = 0.0;
    float bestD = 1e20;
    for (int k = 0; k <= 8; ++k) {
        float t = float(k) * 0.125;
        float mt = 1.0 - t;
        vec2 pt = mt * mt * p0 + 2.0 * mt * t * p1 + t * t * p2;
        vec2 dv = pos - pt;
        float dd = dot(dv, dv);
        if (dd < bestD) { bestD = dd; bestT = t; }
    }
    return bestT;
}

vec4 eval_prim() {
    if (vType == 8u) {
        float ty  = clamp((vLocalPos.y - vGeom.y) / max(vGeom.w, 1e-4), 0.0, 1.0);
        float wgt = mix(vParams.z, vParams.w, ty);
        vec2  np  = vec2(vLocalPos.x + vParams.y, vLocalPos.y) / max(vParams.x, 1.0);
        float n   = smoothstep(0.15, 0.85, fbm2d(np));
        return vec4(vFillCol.rgb, vFillCol.a * n * wgt);
    }

    if (vType == 12u) {
        vec2 lp = vLocalPos;
        vec2 center = vGeom.xy + vGeom.zw * 0.5;
        float aaP = 1.0 / max(vPixelScale, 0.001);
        if (vAssetId == 0u) {
            // Sunburst: params = (cx, cy, rays, rot_rad), feather = soft
            vec2 d = lp - vParams.xy;
            float ang = atan(d.y, d.x) - vParams.w;
            float rays = max(2.0, vParams.z);
            float sector = fract(ang * rays / 6.28318530718);
            float soft = max(0.015, vFeather);
            float m = smoothstep(0.5 - soft, 0.5 + soft, sector) * (1.0 - smoothstep(1.0 - soft, 1.0, sector));
            return mix(vFillCol, vStrokeCol, m);
        } else if (vAssetId == 1u) {
            // Stripes: params = (period, angle_rad, duty, phase)
            float per = max(2.0, vParams.x);
            vec2 dir = vec2(cos(vParams.y), sin(vParams.y));
            float u = fract((dot(lp - center, dir) / per) + vParams.w);
            float duty = clamp(vParams.z, 0.05, 0.95);
            float e = max(aaP / per, 0.002);
            float m = smoothstep(duty - e, duty + e, u);
            return mix(vFillCol, vStrokeCol, m);
        } else if (vAssetId == 2u) {
            // Halftone: params = (cell, radius_ratio, angle_rad, unused)
            float cell = max(4.0, vParams.x);
            float ca = cos(vParams.z), sa = sin(vParams.z);
            vec2 rp = mat2(ca, -sa, sa, ca) * (lp - center);
            vec2 gv = fract(rp / cell) - 0.5;
            float dist = length(gv) * cell;
            float rad = clamp(vParams.y, 0.02, 0.65) * cell;
            float dotA = 1.0 - smoothstep(rad - aaP, rad + aaP, dist);
            return mix(vStrokeCol, vFillCol, dotA);
        } else if (vAssetId == 3u) {
            // Grid: params = (cell, line_w, major_every, unused)
            float cell = max(4.0, vParams.x);
            float lw = max(0.5, vParams.y) * 0.5;
            vec2 p = lp - vGeom.xy;
            vec2 gp = abs(mod(p + cell * 0.5, cell) - cell * 0.5);
            float dMin = min(gp.x, gp.y);
            float minorA = 1.0 - smoothstep(lw - aaP * 0.5, lw + aaP * 0.5, dMin);
            vec4 outC = vec4(vFillCol.rgb, vFillCol.a * minorA);
            float majN = vParams.z;
            if (majN >= 2.0) {
                float mcell = cell * majN;
                vec2 mp = abs(mod(p + mcell * 0.5, mcell) - mcell * 0.5);
                float dMaj = min(mp.x, mp.y);
                float majA = (1.0 - smoothstep(lw * 1.4 - aaP * 0.5, lw * 1.4 + aaP * 0.5, dMaj)) * vStrokeCol.a;
                float a = majA + outC.a * (1.0 - majA);
                outC = (a > 1e-5) ? vec4((vStrokeCol.rgb * majA + outC.rgb * outC.a * (1.0 - majA)) / a, a) : vec4(0.0);
            }
            return outC;
        } else if (vAssetId == 4u) {
            // Scanlines: params = (spacing, thickness, phase, unused)
            float sp = max(2.0, vParams.x);
            float th = clamp(vParams.y, 0.5, sp);
            float yv = mod(lp.y + vParams.z, sp);
            float m = 1.0 - smoothstep(th - aaP, th + aaP, yv);
            return vec4(vFillCol.rgb, vFillCol.a * m);
        } else {
            // Rings: params = (cx, cy, spacing, line_w), feather = phase
            float sp = max(4.0, vParams.z);
            float lw = max(0.5, vParams.w) * 0.5;
            float dist = length(lp - vParams.xy);
            float rv = abs(mod(dist - vFeather + sp * 0.5, sp) - sp * 0.5);
            float m = 1.0 - smoothstep(lw - aaP * 0.5, lw + aaP * 0.5, rv);
            return vec4(vFillCol.rgb, vFillCol.a * m);
        }
    }

    if (vType == 5u) {
        float sampleVal = texture(uFontAtlas, vUV).r;
        float alpha = sampleVal;
        vec4 fillCol = vFillCol;
        if ((vFlags & 8u) != 0u && vAssetId > 0u) {
            vec4 botCol = texelFetch(uAuxBuf, int(vAssetId - 1u));
            float gy = clamp((vLocalPos.y - vGeom.y) / max(vGeom.w, 1.0), 0.0, 1.0);
            fillCol = mix(vFillCol, botCol, gy);
        }
        if (uFontIsSdf != 0) {
            const float edge = 128.0 / 255.0;
            float w = clamp(fwidth(sampleVal) * 0.50, 0.001, 0.25);
            alpha = smoothstep(edge - w, edge + w, sampleVal);
            if ((vFlags & 2u) != 0u && vFeather > 0.001) {
                float sw = clamp(vFeather * 4.2, 0.01, 0.44);
                float strokeA = smoothstep(0.5 - sw - w, 0.5 - sw + w, sampleVal) * vStrokeCol.a;
                float fillA   = alpha * fillCol.a;
                float outA    = fillA + strokeA * (1.0 - fillA);
                vec3  outRgb  = (outA > 1e-5)
                    ? (fillCol.rgb * fillA + vStrokeCol.rgb * strokeA * (1.0 - fillA)) / outA
                    : vec3(0.0);
                return vec4(outRgb, outA);
            }
        }
        return vec4(fillCol.rgb, fillCol.a * alpha);
    }

    if (vType == 6u) {
        vec4 texCol = texture(uBlitTex, vUV) * vFillCol;
        if (vFeather > 0.01) {
            float aaBlit = 1.0 / vPixelScale;
            vec2 hs = vGeom.zw * 0.5;
            float rB = min(vFeather, min(hs.x, hs.y));
            float dB = sd_rounded_box(vLocalPos - (vGeom.xy + hs), hs, rB);
            texCol.a *= (1.0 - smoothstep(-aaBlit * 0.5, aaBlit * 0.5, dB));
        }
        return texCol;
    }

    float aa = (vFeather > 1.05) ? vFeather : (1.0 / vPixelScale);

    if ((vFlags & 16u) != 0u && vType == 3u) {
        float dist = length(vLocalPos - vGeom.xy);
        float tFade = clamp((dist - vGeom.z * 0.45) / max(vGeom.z * 0.55, 1e-4), 0.0, 1.0);
        float edgeFade = 1.0 - tFade * tFade * (3.0 - 2.0 * tFade);
        edgeFade *= edgeFade;
        float intensity = exp(-dist / max(vParams.z, 1e-4)) * edgeFade;
        return vec4(vFillCol.rgb, vFillCol.a * intensity);
    }

    if ((vFlags & 32u) != 0u && vType == 3u) {
        float dist = length(vLocalPos - vGeom.xy);
        float disc = 1.0 - smoothstep(-0.5 / vPixelScale, 0.5 / vPixelScale, dist - vGeom.z);
        float rn   = clamp(dist / max(vGeom.z, 1e-4), 0.0, 1.0);
        float texN = (vParams.w > 0.0) ? (fbm2d(vLocalPos / vParams.w) * 2.0 - 1.0) : 0.0;
        float surf = clamp(1.04 - vParams.z * rn * rn + 0.025 * texN, 0.0, 1.0);
        return vec4(vFillCol.rgb * surf, vFillCol.a * disc);
    }

    float d = 1e5;
    if (vType == 1u || vType == 2u) {
        vec2 halfSize = vGeom.zw * 0.5;
        vec2 center   = vGeom.xy + halfSize;
        float r = (vType == 2u) ? min(vParams.w > 0.0 ? vParams.w : vParams.x, min(halfSize.x, halfSize.y)) : 0.0;
        d = sd_rounded_box(vLocalPos - center, halfSize, r);

        if ((vFlags & 8u) != 0u) {
            vec2 dir = vec2(cos(vParams.z), sin(vParams.z));
            float span = abs(dir.x) * halfSize.x + abs(dir.y) * halfSize.y;
            float gt = clamp((dot(vLocalPos - center, dir) + span) / max(2.0 * span, 1e-4), 0.0, 1.0);
            gt = pow(gt, max(vParams.x, 0.01));
            vec4 gCol;
            if ((vFlags & 512u) != 0u) {
                gCol = eval_multi_grad(gt, vAssetId);
            } else {
                vec4 p0 = vec4(vFillCol.rgb * vFillCol.a, vFillCol.a);
                vec4 p1 = vec4(vStrokeCol.rgb * vStrokeCol.a, vStrokeCol.a);
                vec4 pm = mix(p0, p1, gt);
                gCol = (pm.a > 1e-5) ? vec4(pm.rgb / pm.a, pm.a) : vec4(0.0);
            }
            float fillAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
            return vec4(gCol.rgb, gCol.a * fillAlpha);
        }
    } else if (vType == 3u) {
        d = length(vLocalPos - vGeom.xy) - vGeom.z;
        if ((vFlags & 128u) != 0u) {
            float dist = length(vLocalPos - vGeom.xy);
            float gt = pow(clamp(dist / max(vGeom.z, 1e-4), 0.0, 1.0), max(vParams.z, 0.01));
            vec4 gCol;
            if ((vFlags & 512u) != 0u) {
                gCol = eval_multi_grad(gt, vAssetId);
            } else {
                vec4 p0 = vec4(vFillCol.rgb * vFillCol.a, vFillCol.a);
                vec4 p1 = vec4(vStrokeCol.rgb * vStrokeCol.a, vStrokeCol.a);
                vec4 pm = mix(p0, p1, gt);
                gCol = (pm.a > 1e-5) ? vec4(pm.rgb / pm.a, pm.a) : vec4(0.0);
            }
            float fillAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
            return vec4(gCol.rgb, gCol.a * fillAlpha);
        }
    } else if (vType == 4u) {
        vec2 a = vGeom.xy, b = vGeom.zw;
        vec2 ta = a, tb = b;
        if ((vFlags & 64u) != 0u) {
            vec2 tr = unpack_trim(vAssetId);
            if (tr.y <= tr.x) return vec4(0.0);
            ta = mix(a, b, tr.x);
            tb = mix(a, b, tr.y);
        }
        d = sd_capped_segment(vLocalPos, ta, tb, vParams.y * 0.5, vFlags);
        if ((vFlags & 256u) != 0u) {
            vec2 ba = b - a;
            float len = length(ba);
            float tProj = clamp(dot(vLocalPos - a, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
            d = eval_dash(tProj * len, vParams.w, d);
        }
    } else if (vType == 7u) {
        int segStart = int(vParams.x + 0.5);
        int segCount = int(vParams.z + 0.5);
        int wn = 0;
        for (int i = 0; i < segCount; ++i) {
            int idx = (segStart + i) * 2;
            vec4 s0 = texelFetch(uPathSegs, idx + 0);
            vec4 s1 = texelFetch(uPathSegs, idx + 1);
            vec2 p0 = s0.xy, p1 = s0.zw, p2 = s1.xy;
            if (s1.z > 0.5) {
                d = min(d, sd_bezier(vLocalPos, p0, p1, p2));
                if ((vFlags & 1u) != 0u) {
                    vec2 prev = p0;
                    for (int k = 1; k <= 8; ++k) {
                        float t = float(k) * 0.125;
                        float mt = 1.0 - t;
                        vec2 curr = mt * mt * p0 + 2.0 * mt * t * p1 + t * t * p2;
                        wn += wind_line(prev, curr, vLocalPos);
                        prev = curr;
                    }
                }
            } else {
                d = min(d, sd_segment(vLocalPos, p0, p2));
                if ((vFlags & 1u) != 0u) {
                    wn += wind_line(p0, p2, vLocalPos);
                }
            }
        }
        if ((vFlags & 1u) != 0u) {
            bool isIn = ((vFlags & 2048u) != 0u) ? ((wn & 1) != 0) : (wn != 0);
            if (isIn) d = -d;
        }
    }

    vec4 col = vec4(0.0);

    if ((vFlags & 1u) != 0u) {
        float fillAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
        col = vec4(vFillCol.rgb, vFillCol.a * fillAlpha);
    }

    if ((vFlags & 2u) != 0u) {
        float halfW = (vType == 4u) ? 0.0 : (vParams.y * 0.5);
        float sdStroke = (vType == 4u) ? d : (abs(d) - halfW);

        if (vType == 3u && (((vFlags & 64u) != 0u) || ((vFlags & 256u) != 0u))) {
            vec2 rel = vLocalPos - vGeom.xy;
            float ang = atan(rel.x, -rel.y);
            if (ang < 0.0) ang += 6.283185307;
            if ((vFlags & 64u) != 0u) {
                vec2 tr = unpack_trim(vAssetId);
                float a0 = tr.x * 6.283185307;
                float a1 = tr.y * 6.283185307;
                if (a1 <= a0) {
                    sdStroke = 1e5;
                } else if (a1 - a0 < 6.282) {
                    if (ang < a0 || ang > a1) {
                        vec2 pA = vGeom.xy + vGeom.z * vec2(sin(a0), -cos(a0));
                        vec2 pB = vGeom.xy + vGeom.z * vec2(sin(a1), -cos(a1));
                        sdStroke = min(length(vLocalPos - pA), length(vLocalPos - pB)) - halfW;
                    }
                }
            }
            if ((vFlags & 256u) != 0u) {
                float circ = 6.283185307 * vGeom.z;
                sdStroke = eval_dash((ang / 6.283185307) * circ, vParams.w, sdStroke);
            }
        } else if (vType == 7u && (((vFlags & 64u) != 0u) || ((vFlags & 256u) != 0u))) {
            int segStart = int(vParams.x + 0.5);
            int segCount = int(vParams.z + 0.5);
            float totalLen = texelFetch(uPathSegs, (segStart + segCount - 1) * 2 + 1).w;
            vec2 tr = ((vFlags & 64u) != 0u) ? unpack_trim(vAssetId) : vec2(0.0, 1.0);
            float trimA = tr.x * totalLen;
            float trimB = tr.y * totalLen;
            sdStroke = 1e5;
            if (trimB > trimA && totalLen > 1e-5) {
                float prevS1 = 0.0;
                for (int i = 0; i < segCount; ++i) {
                    int idx = (segStart + i) * 2;
                    vec4 s0v = texelFetch(uPathSegs, idx + 0);
                    vec4 s1v = texelFetch(uPathSegs, idx + 1);
                    float s0 = prevS1;
                    float s1 = s1v.w;
                    prevS1 = s1;
                    if (s1 <= trimA || s0 >= trimB) continue;
                    float span = max(s1 - s0, 1e-5);
                    float u0 = clamp((trimA - s0) / span, 0.0, 1.0);
                    float u1 = clamp((trimB - s0) / span, 0.0, 1.0);
                    vec2 p0 = s0v.xy, p1 = s0v.zw, p2 = s1v.xy;
                    if (s1v.z > 0.5) {
                        vec2 b0 = p0, b1 = p1, b2 = p2;
                        if (u0 > 0.0001) {
                            vec2 q1 = mix(b0, b1, u0);
                            vec2 q2 = mix(b1, b2, u0);
                            b0 = mix(q1, q2, u0);
                            b1 = q2;
                        }
                        float uRel = (u0 < 0.9999) ? clamp((u1 - u0) / (1.0 - u0), 0.0, 1.0) : 0.0;
                        if (uRel < 0.9999) {
                            vec2 q1 = mix(b0, b1, uRel);
                            vec2 q2 = mix(b1, b2, uRel);
                            b2 = mix(q1, q2, uRel);
                            b1 = q1;
                        }
                        float ds = sd_bezier(vLocalPos, b0, b1, b2) - halfW;
                        if ((vFlags & 256u) != 0u) {
                            float tSub = quad_closest_t(vLocalPos, b0, b1, b2);
                            float sAlong = mix(s0, s1, mix(u0, u1, tSub));
                            ds = eval_dash(sAlong, vParams.w, ds);
                        }
                        sdStroke = min(sdStroke, ds);
                    } else {
                        vec2 pA = mix(p0, p2, u0);
                        vec2 pB = mix(p0, p2, u1);
                        float ds = sd_capped_segment(vLocalPos, pA, pB, halfW, vFlags);
                        if ((vFlags & 256u) != 0u) {
                            vec2 ba = p2 - p0;
                            float tSeg = clamp(dot(vLocalPos - p0, ba) / max(dot(ba, ba), 1e-6), u0, u1);
                            ds = eval_dash(mix(s0, s1, tSeg), vParams.w, ds);
                        }
                        sdStroke = min(sdStroke, ds);
                    }
                }
            }
        }

        float strokeAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, sdStroke);
        vec4 sCol = vec4(vStrokeCol.rgb, vStrokeCol.a * strokeAlpha);
        float outA = sCol.a + col.a * (1.0 - sCol.a);
        col.rgb = (outA > 1e-5)
            ? (sCol.rgb * sCol.a + col.rgb * col.a * (1.0 - sCol.a)) / outA
            : vec3(0.0);
        col.a = outA;
    }

    return col;
}

float eval_shadow_sdf(vec2 sp) {
    if (vType == 1u || vType == 2u || vType == 6u) {
        vec2 hs = vGeom.zw * 0.5;
        float r = (vType == 2u) ? min(vParams.w > 0.0 ? vParams.w : vParams.x, min(hs.x, hs.y))
                : ((vType == 6u) ? min(vFeather, min(hs.x, hs.y)) : 0.0);
        return sd_rounded_box(sp - (vGeom.xy + hs), hs, r);
    } else if (vType == 3u) {
        return length(sp - vGeom.xy) - vGeom.z;
    } else if (vType == 4u) {
        return sd_capped_segment(sp, vGeom.xy, vGeom.zw, vParams.y * 0.5, vFlags);
    } else if (vType == 7u) {
        int segStart = int(vParams.x + 0.5);
        int segCount = int(vParams.z + 0.5);
        float d = 1e5;
        int wn = 0;
        for (int i = 0; i < segCount; ++i) {
            int idx = (segStart + i) * 2;
            vec4 s0 = texelFetch(uPathSegs, idx + 0);
            vec4 s1 = texelFetch(uPathSegs, idx + 1);
            vec2 p0 = s0.xy, p1 = s0.zw, p2 = s1.xy;
            if (s1.z > 0.5) {
                d = min(d, sd_bezier(sp, p0, p1, p2));
                if ((vFlags & 1u) != 0u) {
                    vec2 prev = p0;
                    for (int k = 1; k <= 8; ++k) {
                        float t = float(k) * 0.125; float mt = 1.0 - t;
                        vec2 curr = mt * mt * p0 + 2.0 * mt * t * p1 + t * t * p2;
                        wn += wind_line(prev, curr, sp); prev = curr;
                    }
                }
            } else {
                d = min(d, sd_segment(sp, p0, p2));
                if ((vFlags & 1u) != 0u) wn += wind_line(p0, p2, sp);
            }
        }
        if ((vFlags & 1u) != 0u) {
            bool isIn = ((vFlags & 2048u) != 0u) ? ((wn & 1) != 0) : (wn != 0);
            if (isIn) d = -d;
        } else if ((vFlags & 2u) != 0u) {
            d = abs(d) - vParams.y * 0.5;
        }
        return d;
    }
    return 1e5;
}

void main() {
    vec4 col = eval_prim();
    uint shIdx = (vFlags >> 16u) & 0xFFFFu;
    if (shIdx > 0u && uIsClipPass == 0) {
        vec4 sh = texelFetch(uAuxBuf, int(shIdx - 1u));
        vec4 shCol = unpack_rgba8_fs(floatBitsToUint(sh.w));
        float aaS = 1.0 / vPixelScale;
        float dSh = eval_shadow_sdf(vLocalPos - sh.xy);
        float shSpan = max(sh.z, 0.5) + aaS;
        float shA = (1.0 - smoothstep(-shSpan * 0.5, shSpan * 0.5, dSh)) * shCol.a;
        float outA = col.a + shA * (1.0 - col.a);
        vec3 outRgb = (outA > 1e-5)
            ? (col.rgb * col.a + shCol.rgb * shA * (1.0 - col.a)) / outA
            : vec3(0.0);
        col = vec4(outRgb, outA);
    }
    if (uIsClipPass != 0) {
        if (col.a <= 0.001) discard;
        oColor = vec4(1.0, 1.0, 1.0, col.a);
        return;
    }
    if (uHasClip != 0) {
        float maskA = texture(uClipTex, gl_FragCoord.xy / max(uResolution, vec2(1.0))).r;
        col.a *= (uHasClip == 2) ? (1.0 - maskA) : maskA;
    }
    if (col.a <= 0.001) discard;
    oColor = col;
}
)GLSL";

const char* kBlurFS = R"GLSL(
#version 330 core
uniform sampler2D uTex;
uniform vec2      uDir;
uniform float     uSigma;
in vec2 vUV;
out vec4 oColor;

void main() {
    float sig = max(uSigma, 0.1);
    int rad = clamp(int(ceil(sig * 3.0)), 1, 20);
    vec4 sum = texture(uTex, vUV);
    float wsum = 1.0;
    for (int i = 1; i <= rad; i += 2) {
        float x0 = float(i);
        float w0 = exp(-0.5 * (x0 / sig) * (x0 / sig));
        if (i + 1 <= rad) {
            float x1 = float(i + 1);
            float w1 = exp(-0.5 * (x1 / sig) * (x1 / sig));
            float w  = w0 + w1;
            float off = (x0 * w0 + x1 * w1) / max(w, 1e-6);
            sum += texture(uTex, clamp(vUV + uDir * off, 0.0, 1.0)) * w;
            sum += texture(uTex, clamp(vUV - uDir * off, 0.0, 1.0)) * w;
            wsum += 2.0 * w;
        } else {
            sum += texture(uTex, clamp(vUV + uDir * x0, 0.0, 1.0)) * w0;
            sum += texture(uTex, clamp(vUV - uDir * x0, 0.0, 1.0)) * w0;
            wsum += 2.0 * w0;
        }
    }
    oColor = sum / max(wsum, 1e-5);
}
)GLSL";

const char* kShadeFS = R"GLSL(
#version 330 core
uniform sampler2D uTex;
uniform vec2      uResolution;
uniform int       uMode;
in vec2 vUV;
out vec4 oColor;

float hash21s(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float vnoise2s(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21s(i), hash21s(i + vec2(1.0, 0.0)), f.x),
               mix(hash21s(i + vec2(0.0, 1.0)), hash21s(i + vec2(1.0, 1.0)), f.x), f.y);
}

// Continuous sub-pixel distance to silhouette via 16-ray fine-to-coarse march + binary refinement
float eval_edge_dist(vec2 uv, vec2 px, float centerA, float baseScale,
                     float maxDist, bool clampHoriz) {
    float radii[8] = float[8](1.0, 2.2, 3.8, 6.0, 9.0, 13.0, 18.0, 25.0);
    float minDist = maxDist;
    for (int k = 0; k < 16; ++k) {
        float ang = float(k) * 0.392699082;
        vec2  dir = vec2(cos(ang), sin(ang));
        float prevRad = 0.0;
        float prevSa  = centerA;

        for (int r = 0; r < 8; ++r) {
            float rad = radii[r] * baseScale;
            if (prevRad >= minDist) break;

            vec2 testUV = uv + dir * rad * px;
            if (!clampHoriz && (testUV.x < 0.0 || testUV.x > 1.0)) {
                break;
            }
            float sa;
            if (clampHoriz) {
                sa = texture(uTex, clamp(testUV, 0.0, 1.0)).a;
            } else {
                sa = (testUV.y > 1.0) ? 0.0
                   : ((testUV.y < 0.0) ? 1.0 : texture(uTex, testUV).a);
            }

            if (sa < 0.5) {
                float lo = prevRad;
                float hi = rad;
                float saLo = prevSa;
                float saHi = sa;
                for (int b = 0; b < 4; ++b) {
                    float mid = 0.5 * (lo + hi);
                    vec2 mUV = uv + dir * mid * px;
                    float sm;
                    if (clampHoriz) {
                        sm = texture(uTex, clamp(mUV, 0.0, 1.0)).a;
                    } else {
                        sm = (mUV.y > 1.0) ? 0.0
                           : ((mUV.y < 0.0) ? 1.0 : texture(uTex, clamp(mUV, 0.0, 1.0)).a);
                    }
                    if (sm < 0.5) { hi = mid; saHi = sm; }
                    else          { lo = mid; saLo = sm; }
                }
                float frac = clamp((saLo - 0.5) / max(saLo - saHi, 1e-4), 0.0, 1.0);
                minDist = min(minDist, mix(lo, hi, frac));
                break;
            }
            prevRad = rad;
            prevSa  = sa;
        }
    }
    return minDist;
}

void main() {
    vec4 center = texture(uTex, vUV);
    if (center.a <= 0.002) {
        oColor = vec4(0.0);
        return;
    }

    float U = max(uResolution.y / 480.0, 0.5);
    vec2 px = 1.0 / uResolution;

    if (uMode == 1) {
        float minDist = eval_edge_dist(vUV, px, center.a, U, 25.0 * U, true);

        // 5x5 Gaussian-derivative kernel (sigma ~ 3.0*U), matching np.gradient(gf(tree, 3*U))
        float gx = 0.0;
        float gy = 0.0;
        float gw[5] = float[5](0.60653, 0.88250, 1.00000, 0.88250, 0.60653);
        float kStep = 1.5 * U;
        for (int iy = -2; iy <= 2; ++iy) {
            float wy = gw[iy + 2];
            for (int ix = -2; ix <= 2; ++ix) {
                float wx = gw[ix + 2];
                vec2 suv = clamp(vUV + vec2(float(ix), float(iy)) * kStep * px, 0.0, 1.0);
                float sa = texture(uTex, suv).a;
                gx += sa * (float(ix) * wx) * wy;
                gy += sa * (-float(iy) * wy) * wx;
            }
        }

        // Normalized to ~99th percentile so narrow branches stay mid-grey with soft rim light
        float lit = clamp(-(gx * 0.85 + gy * -0.55) / 10.5, 0.0, 1.0);
        float n1 = vnoise2s(vUV * uResolution / (1.8 * U));
        float n2 = vnoise2s(vUV * uResolution / (3.4 * U) + vec2(19.3, 7.1));
        float tex = ((n1 * 0.65 + n2 * 0.35) - 0.5) * 2.4;
        float shade = (0.42 + 0.28 * exp(-minDist / (7.0 * U)) +
                       0.58 * lit * exp(-minDist / (14.0 * U))) * (1.0 + 0.10 * tex);
        shade = clamp(shade, 0.0, 1.0);
        oColor = vec4(vec3(shade) * center.a, center.a);
    } else if (uMode == 2) {
        float minDist = eval_edge_dist(vUV, px, center.a, 2.56 * U, 64.0 * U, false);
        float shade = clamp(0.05 + 0.55 * exp(-minDist / (16.0 * U)) +
                            0.12 * exp(-minDist / (60.0 * U)), 0.0, 1.0);
        oColor = vec4(vec3(shade) * center.a, center.a);
    } else {
        oColor = center;
    }
}
)GLSL";

const char* kBlendFS = R"GLSL(
#version 330 core
uniform sampler2D uDst;
uniform sampler2D uSrc;
uniform int       uBlendMode;
uniform int       uShadeMode;
uniform float     uOpacity;
uniform float     uAlphaGain;
uniform float     uDissolve;
uniform float     uSwayPx;
uniform float     uFlutterTime;
uniform float     uOffsetX;
uniform vec2      uResolution;
uniform vec4      uPersp;
in vec2 vUV;
out vec4 oColor;

float hash21b(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float vnoise2b(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21b(i), hash21b(i + vec2(1.0, 0.0)), f.x),
               mix(hash21b(i + vec2(0.0, 1.0)), hash21b(i + vec2(1.0, 1.0)), f.x), f.y);
}

float find_hill_surface_y(float xCoord) {
    float lo = 0.0, hi = 1.0;
    for (int b = 0; b < 7; ++b) {
        float mid = 0.5 * (lo + hi);
        if (texture(uSrc, vec2(xCoord, mid)).a > 0.5) lo = mid;
        else hi = mid;
    }
    return 0.5 * (lo + hi);
}

void main() {
    vec4 dst = texture(uDst, vUV);

    float U = max(uResolution.y / 480.0, 0.5);
    vec2 srcUV = vUV;
    if (abs(uPersp.x) > 1e-4 || abs(uPersp.y) > 1e-4) {
        float fov = max(uPersp.z, 0.35);
        vec2 p = srcUV - vec2(0.5);
        float ax = uPersp.x * 0.01745329252;
        float ay = uPersp.y * 0.01745329252;
        vec3 n = vec3(sin(ay) * cos(ax), -sin(ax), cos(ax) * cos(ay));
        vec3 rd = vec3(p.x, p.y, fov);
        float denom = dot(rd, n);
        if (abs(denom) > 1e-4) {
            float tHit = (fov * n.z) / denom;
            if (tHit > 0.0) {
                vec3 hit = rd * tHit - vec3(0.0, 0.0, fov);
                vec3 uAxis = vec3(cos(ay), 0.0, -sin(ay));
                vec3 vAxis = cross(n, uAxis);
                srcUV = vec2(dot(hit, uAxis), dot(hit, vAxis)) + vec2(0.5);
            } else {
                srcUV = vec2(-2.0);
            }
        }
    }
    if (abs(uOffsetX) > 1e-4 || abs(uSwayPx) > 1e-4 || uFlutterTime > 1e-4) {
        float py_frac = 1.0 - vUV.y;
        float ys = py_frac * uResolution.y;
        float tf = pow(clamp(vUV.y, 0.0, 1.0), 1.6);
        if (py_frac > 0.88) tf *= 0.1;
        float flut = (uFlutterTime > 1e-4)
                         ? U * (2.18 * sin(ys * 0.09 / U + uFlutterTime * 4.2) +
                                0.80 * sin(ys * 0.23 / U - uFlutterTime * 6.1))
                         : 0.0;
        float dx = uOffsetX + (uSwayPx + flut) * tf;
        srcUV.x = vUV.x - dx / max(uResolution.x, 1.0);
    }

    vec4 src = vec4(0.0);
    if (uShadeMode == 2) {
        if (srcUV.x >= 0.0 && srcUV.x <= 1.0) {
            src = texture(uSrc, vec2(srcUV.x, clamp(srcUV.y, 0.0, 1.0)));
        } else {
            // Continue hill curve tangentially past the canvas border when parallax-shifted
            float edgeX  = (srcUV.x < 0.0) ? 0.0 : 1.0;
            float probeX = (srcUV.x < 0.0) ? 0.04 : 0.96;
            float yEdge  = find_hill_surface_y(edgeX);
            float yProbe = find_hill_surface_y(probeX);
            float slope  = (yProbe - yEdge) / (probeX - edgeX);
            float ySample = srcUV.y - slope * (srcUV.x - edgeX);
            if (ySample <= 0.0) {
                src = texture(uSrc, vec2(edgeX, 0.0));
            } else if (ySample < 1.0) {
                src = texture(uSrc, vec2(edgeX, ySample));
            }
        }
    } else if (srcUV.x >= 0.0 && srcUV.x <= 1.0 && srcUV.y >= 0.0 && srcUV.y <= 1.0) {
        src = texture(uSrc, srcUV);
    }

    if (uDissolve < 0.999) {
        vec2 p = vUV * uResolution / U;
        float n1 = vnoise2b(p / 16.0);
        float n2 = vnoise2b(p / 4.5 + vec2(37.2, 91.4));
        float r  = clamp((n1 * 0.74 + n2 * 0.26 - 0.15) / 0.70, 0.0, 1.0);
        if (r > uDissolve) src = vec4(0.0);
    }

    float a = clamp(src.a * max(uAlphaGain, 0.0), 0.0, 1.0) * uOpacity;
    vec3 straightSrc = (src.a > 1e-4) ? max(src.rgb / src.a, vec3(0.0)) : vec3(0.0);

    if (uBlendMode == 6) {
        oColor = vec4(dst.rgb + straightSrc * a, max(dst.a, a));
        return;
    }

    vec3 dst01 = clamp(dst.rgb, 0.0, 1.0);
    vec3 src01 = clamp(straightSrc, 0.0, 1.0);
    vec3 blended = straightSrc;
    if (uBlendMode == 1)      blended = dst01 * src01;
    else if (uBlendMode == 2) blended = 1.0 - (1.0 - dst01) * (1.0 - src01);
    else if (uBlendMode == 3) blended = mix(2.0 * dst01 * src01,
                                            1.0 - 2.0 * (1.0 - dst01) * (1.0 - src01),
                                            step(0.5, dst01));
    else if (uBlendMode == 4) { oColor = vec4(dst.rgb, dst.a * a); return; }
    else if (uBlendMode == 5) { oColor = vec4(dst.rgb, dst.a * (1.0 - a)); return; }

    vec3 outRgb = mix(dst.rgb, blended, a);
    float outA  = a + dst.a * (1.0 - a);
    oColor = vec4(outRgb, outA);
}
)GLSL";

const char* kPostFS = R"GLSL(
#version 330 core
uniform sampler2D uTex;
uniform sampler2D uBloomTex;
uniform vec2      uResolution;
uniform int       uOp;
uniform int       uFlipY;
uniform vec4      uColor;
uniform vec4      uParams;
uniform int       uLayerMode; // 1 = premultiplied, partly transparent layer instead of an opaque shot
in vec2 vUV;
out vec4 oColor;

float hash13(vec3 p3) {
    p3 = fract(p3 * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return fract((p3.x + p3.y) * p3.z);
}

void main() {
    vec2 uv = (uFlipY != 0) ? vec2(vUV.x, 1.0 - vUV.y) : vUV;
    vec4 col = texture(uTex, uv);
    // Colour ops work on straight colour; ops that resample stay premultiplied so edges do not bleed
    bool straight = uLayerMode != 0 && (uOp == 1 || uOp == 2 || uOp == 3 || uOp == 8 || uOp == 9 || uOp == 12 || uOp == 13);
    if (straight) col.rgb = (col.a > 1e-4) ? col.rgb / col.a : vec3(0.0);
    if (uOp == 0) {
        col.rgb = clamp(col.rgb, 0.0, 1.0);
        float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
        col.rgb = clamp(col.rgb + dither / 255.0, 0.0, 1.0);
    } else if (uOp == 1) {
        float U = max(uResolution.y / 480.0, 1.0);
        vec2 gp = gl_FragCoord.xy / U;
        vec2 gi = floor(gp);
        vec2 gf = fract(gp);
        float n00 = hash13(vec3(gi, uParams.y));
        float n10 = hash13(vec3(gi + vec2(1.0, 0.0), uParams.y));
        float n01 = hash13(vec3(gi + vec2(0.0, 1.0), uParams.y));
        float n11 = hash13(vec3(gi + vec2(1.0, 1.0), uParams.y));
        float n = mix(mix(n00, n10, gf.x), mix(n01, n11, gf.x), gf.y) - 0.5;
        col.rgb += n * uParams.x;
    } else if (uOp == 2) {
        float levels = max(2.0, uParams.x);
        col.rgb = floor(col.rgb * levels + 0.5) / levels;
    } else if (uOp == 3) {
        float luma = dot(col.rgb, vec3(0.299, 0.587, 0.114));
        float soft = max(0.001, uParams.y);
        col.rgb = vec3(smoothstep(uParams.x - soft, uParams.x + soft, luma));
    } else if (uOp == 4) {
        vec2 off = uParams.xy / uResolution;
        vec4 cr = texture(uTex, uv + off);
        vec4 cb = texture(uTex, uv - off);
        col = vec4(cr.r, col.g, cb.b, (uLayerMode != 0) ? max(col.a, max(cr.a, cb.a)) : col.a);
    } else if (uOp == 5) {
        vec2 texel = (uParams.x * 0.5) / uResolution;
        vec4 sum = vec4(0.0);
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                sum += texture(uTex, uv + vec2(x, y) * texel);
        col = sum / 9.0;
    } else if (uOp == 6) {
        float curAspect = uResolution.x / max(uResolution.y, 1.0);
        float targetAspect = max(uParams.x, 0.1);
        if (curAspect < targetAspect) {
            float bar = (1.0 - (curAspect / targetAspect)) * 0.5;
            if (uv.y < bar || uv.y > 1.0 - bar) col = uColor;
        } else if (curAspect > targetAspect) {
            float bar = (1.0 - (targetAspect / curAspect)) * 0.5;
            if (uv.x < bar || uv.x > 1.0 - bar) col = uColor;
        }
    } else if (uOp == 7) {
        if (uParams.z < 0.0) {
            float thresh = clamp(uParams.x > 0.0 ? uParams.x : 0.62, 0.05, 0.98);
            vec3 b = max(col.rgb - vec3(thresh), vec3(0.0)) / max(1.0 - thresh, 0.01);
            col = vec4(b, 1.0);
        } else {
            float inten = (uParams.y > 0.0) ? uParams.y : 1.0;
            vec3 b = texture(uBloomTex, uv).rgb;
            col.rgb += b * inten;
            if (uLayerMode != 0) col.a = clamp(max(col.a, max(b.r, max(b.g, b.b)) * inten), 0.0, 1.0);
        }
    } else if (uOp == 8) {
        float strength = (uParams.x > 0.0) ? uParams.x : 0.55;
        float exponent = (uParams.y > 0.0) ? uParams.y : 2.2;
        vec2 q = uv * 2.0 - 1.0;
        float rr = clamp(length(q) / 1.35, 0.0, 1.0);
        float v  = 1.0 - strength * pow(rr, exponent);
        float lum = dot(col.rgb, vec3(0.299, 0.587, 0.114));
        col.rgb = clamp(col.rgb, 0.0, 1.0) * (pow(max(v, 0.0), 0.8) + 0.25 * max(lum - 0.9, 0.0));
    } else if (uOp == 9) {
        float amt = clamp(uParams.x, 0.0, 1.0);
        vec3 c = clamp(col.rgb, 0.0, 1.0);
        vec3 s = c * c * (3.0 - 2.0 * c);
        col.rgb = mix(c, s, amt);
    } else if (uOp == 10) {
        // ZoomBlur: params = (strength, cx_norm, cy_norm, unused)
        float str = clamp(uParams.x, 0.0, 0.5);
        vec2 ctr = vec2(uParams.y > 0.0 ? uParams.y : 0.5, uParams.z > 0.0 ? uParams.z : 0.5);
        vec2 dir = (uv - ctr) * str;
        vec4 acc = vec4(0.0);
        for (int i = 0; i < 12; ++i) {
            float f = float(i) / 11.0;
            acc += texture(uTex, clamp(uv - dir * f, 0.0, 1.0));
        }
        col = acc / 12.0;
    } else if (uOp == 11) {
        // Glitch: params = (amount_px, seed, slices, unused)
        float amt = uParams.x;
        float slices = max(4.0, uParams.z > 0.0 ? uParams.z : 18.0);
        float band = floor(uv.y * slices);
        float h = hash13(vec3(band, uParams.y, 7.13));
        float shift = (h > 0.68) ? ((hash13(vec3(band, uParams.y, 19.7)) - 0.5) * 2.0 * amt / max(uResolution.x, 1.0)) : 0.0;
        float rgbSplit = abs(shift) * 0.65;
        vec4 gr = texture(uTex, vec2(clamp(uv.x + shift + rgbSplit, 0.0, 1.0), uv.y));
        vec4 gg = texture(uTex, vec2(clamp(uv.x + shift, 0.0, 1.0), uv.y));
        vec4 gb = texture(uTex, vec2(clamp(uv.x + shift - rgbSplit, 0.0, 1.0), uv.y));
        col = vec4(gr.r, gg.g, gb.b, (uLayerMode != 0) ? max(gr.a, max(gg.a, gb.a)) : col.a);
    } else if (uOp == 12) {
        // ColorGrade: params = (sat, hue_deg, contrast, lift)
        float sat = (uParams.x > 0.0) ? uParams.x : 1.0;
        float hue = uParams.y * 0.01745329252;
        float con = (uParams.z > 0.0) ? uParams.z : 1.0;
        float lift = uParams.w;
        vec3 c = col.rgb + vec3(lift);
        c = (c - 0.5) * con + 0.5;
        float luma = dot(c, vec3(0.299, 0.587, 0.114));
        c = mix(vec3(luma), c, sat);
        if (abs(hue) > 1e-4) {
            float ch = cos(hue), sh = sin(hue);
            vec3 k = vec3(0.57735);
            c = c * ch + cross(k, c) * sh + k * dot(k, c) * (1.0 - ch);
        }
        col.rgb = clamp(c, 0.0, 1.0);
    } else if (uOp == 13) {
        // HalftonePost: params = (cell_px, strength, unused, unused)
        float cell = max(3.0, uParams.x > 0.0 ? uParams.x : 8.0);
        float str = clamp(uParams.y > 0.0 ? uParams.y : 0.35, 0.0, 1.0);
        vec2 gv = fract(gl_FragCoord.xy / cell) - 0.5;
        float luma = dot(col.rgb, vec3(0.299, 0.587, 0.114));
        float r = sqrt(clamp(1.0 - luma, 0.0, 1.0)) * 0.48;
        float dotM = 1.0 - smoothstep(r - 0.06, r + 0.06, length(gv));
        col.rgb = mix(col.rgb, col.rgb * (1.0 - 0.55 * dotM), str);
    } else if (uOp == 14) {
        // Trail: uBloomTex holds previous frame trail buffer
        float decay = clamp(uParams.x > 0.0 ? uParams.x : 0.78, 0.0, 0.98);
        float zm    = (uParams.y > 0.05) ? uParams.y : 1.0;
        vec2 off    = vec2(uParams.z, uParams.w) / max(uResolution, vec2(1.0));
        vec2 puv    = (uv - vec2(0.5)) / zm + vec2(0.5) - off;
        vec3 prev   = (puv.x >= 0.0 && puv.x <= 1.0 && puv.y >= 0.0 && puv.y <= 1.0)
                        ? texture(uBloomTex, puv).rgb * decay : vec3(0.0);
        col.rgb = max(col.rgb, prev);
    } else if (uOp == 15) {
        // Refract: params = (strength_px, scale, seed, mode)
        // mode 0 = faceted glass fracture refraction, mode 1 = CRT barrel warp
        float str = uParams.x;
        if (uParams.w > 0.5) {
            vec2 q = uv * 2.0 - 1.0;
            float r2 = dot(q, q);
            vec2 duv = 0.5 + 0.5 * q * (1.0 + str * 0.01 * r2);
            col = (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) ? texture(uTex, duv) : vec4(0.0, 0.0, 0.0, (uLayerMode != 0) ? 0.0 : 1.0);
        } else {
            // Voronoi angular glass-shard refraction
            float sc = max(2.0, uParams.y > 0.0 ? uParams.y : 10.0);
            vec2 p = uv * vec2(sc * (uResolution.x / max(uResolution.y, 1.0)), sc);
            vec2 ip = floor(p);
            vec2 fp = fract(p);
            float d1 = 8.0, d2 = 8.0;
            vec2 bestCell = ip;
            for (int jy = -1; jy <= 1; ++jy) {
                for (int jx = -1; jx <= 1; ++jx) {
                    vec2 nb = vec2(float(jx), float(jy));
                    vec2 cid = ip + nb;
                    vec2 pt = vec2(hash13(vec3(cid, uParams.z + 1.3)), hash13(vec3(cid, uParams.z + 7.9)));
                    float dist = length(nb + pt - fp);
                    if (dist < d1) { d2 = d1; d1 = dist; bestCell = cid; }
                    else if (dist < d2) { d2 = dist; }
                }
            }
            float h1 = hash13(vec3(bestCell, uParams.z + 3.1)) - 0.5;
            float h2 = hash13(vec3(bestCell, uParams.z + 11.7)) - 0.5;
            vec2 off = vec2(h1, h2) * (str / max(uResolution, vec2(1.0)));
            vec4 rr = texture(uTex, clamp(uv + off * 1.15, 0.0, 1.0));
            vec4 rg = texture(uTex, clamp(uv + off,        0.0, 1.0));
            vec4 rb = texture(uTex, clamp(uv + off * 0.85, 0.0, 1.0));
            col = vec4(rr.r, rg.g, rb.b, (uLayerMode != 0) ? max(rr.a, max(rg.a, rb.a)) : col.a);
            float edge = 1.0 - smoothstep(0.0, 0.045, d2 - d1);
            col.rgb += vec3(edge * clamp(str / 40.0, 0.0, 0.35)) * ((uLayerMode != 0) ? col.a : 1.0);
        }
    }
    if (straight) col.rgb = max(col.rgb, vec3(0.0)) * col.a;
    oColor = col;
}
)GLSL";

// The effects that need to know how far away things are. uDepth: (distance, or 1000 for the sky; distance of what the camera looks at)
const char* kDepthFS = R"GLSL(
#version 330 core
uniform sampler2D uTex;
uniform sampler2D uDepth;
uniform vec2      uResolution;
uniform int       uOp;
uniform vec4      uColor;
uniform vec4      uParams;
in vec2 vUV;
out vec4 oColor;

float unsharp(float depth, float focus) {
    float fade = uParams.w > 0.0 ? uParams.w : max(focus * 0.6, 0.5);
    return smoothstep(0.0, 1.0, (abs(depth - focus) - uParams.y) / fade) * uParams.z;
}

void main() {
    vec4 col = texture(uTex, vUV);
    vec4 deep = texture(uDepth, vUV);
    if (uOp == 17) {
        float focus = uParams.x < 0.0 ? deep.y : uParams.x;
        float here = unsharp(deep.x, focus), most = max(uParams.z, 0.0);
        if (most < 0.5) { oColor = col; return; }
        vec3 sum = col.rgb;
        float n = 1.0;
        for (int i = 1; i <= 64; ++i) {
            float r = sqrt(float(i) / 64.0) * most, turn = float(i) * 2.39996323;
            vec2 at = vUV + vec2(cos(turn), sin(turn)) * r / uResolution;
            float d = texture(uDepth, at).x, blur = unsharp(d, focus);
            if (d > deep.x) blur = min(blur, here * 2.0);   // what lies behind does not run over what is sharp
            float w = smoothstep(r - 0.5, r + 0.5, blur);
            sum += mix(sum / n, texture(uTex, at).rgb, w);
            n += 1.0;
        }
        oColor = vec4(sum / n, col.a);
    } else {
        float w = deep.x > 500.0 ? 0.0 : smoothstep(min(uParams.y, uParams.z - 1e-3), uParams.z, deep.x);
        vec3 c = clamp(col.rgb, 0.0, 1.0);
        oColor = vec4(c * uColor.rgb * (w * max(c.r, max(c.g, c.b))), 1.0);
    }
}
)GLSL";

// A 3D scene with its effects, where the scene's own shader would have drawn.
const char* kScenePictureFS = R"GLSL(
#version 330 core
uniform sampler2D uTex;
uniform sampler2D uMaslClipTex;
uniform int       uMaslHasClip;
uniform vec2      uMaslTarget;
in vec2 vUV;
out vec4 oColor;
void main() {
    oColor = vec4(texture(uTex, vec2(vUV.x, 1.0 - vUV.y)).rgb, 1.0);
    if (uMaslHasClip != 0) {
        float m = texture(uMaslClipTex, gl_FragCoord.xy / max(uMaslTarget, vec2(1.0))).r;
        oColor.a = (uMaslHasClip == 2) ? (1.0 - m) : m;
    }
    if (oColor.a <= 0.001) discard;
}
)GLSL";

const char* kTransitionFS = R"GLSL(
#version 330 core
uniform sampler2D uShotA;
uniform sampler2D uShotB;
uniform int       uType;
uniform float     uProgress;
uniform float     uAngle;
uniform float     uFeather;
uniform vec4      uColor;
in vec2 vUV;
out vec4 oColor;

void main() {
    vec2 dir = vec2(cos(uAngle), sin(uAngle));

    if (uType == 1) {
        oColor = mix(texture(uShotA, vUV), texture(uShotB, vUV), uProgress);
    } else if (uType == 2) {
        if (uProgress < 0.5) {
            float k = uProgress * 2.0;
            oColor = mix(texture(uShotA, vUV), uColor, k);
        } else {
            float k = (uProgress - 0.5) * 2.0;
            oColor = mix(uColor, texture(uShotB, vUV), k);
        }
    } else if (uType == 3) {
        float proj = dot(vUV - vec2(0.5), dir) + 0.5;
        float edge = mix(-uFeather, 1.0 + uFeather, uProgress);
        float mask = 1.0 - smoothstep(edge - uFeather, edge + uFeather, proj);
        oColor = mix(texture(uShotA, vUV), texture(uShotB, vUV), mask);
    } else if (uType == 4) {
        vec2 uvA = vUV - dir * uProgress;
        vec2 uvB = vUV + dir * (1.0 - uProgress);
        bool inB = (uvB.x >= 0.0 && uvB.x <= 1.0 && uvB.y >= 0.0 && uvB.y <= 1.0);
        oColor = inB ? texture(uShotB, uvB) : texture(uShotA, clamp(uvA, 0.0, 1.0));
    } else {
        oColor = texture(uShotA, vUV);
    }
}
)GLSL";

uint32_t compile_program(const char* vs_src, const char* fs_src) {
    auto compile = [](GLenum type, const char* src) -> uint32_t {
        uint32_t s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048] = {};
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[MASL GL] %s shader compile error:\n%s\n",
                         type == GL_VERTEX_SHADER ? "Vertex" : "Fragment", log);
        }
        return s;
    };
    uint32_t vs = compile(GL_VERTEX_SHADER, vs_src);
    uint32_t fs = compile(GL_FRAGMENT_SHADER, fs_src);
    uint32_t p  = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048] = {};
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[MASL GL] Program link error:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

void make_fbo(uint32_t w, uint32_t h, uint32_t& fbo, uint32_t& tex,
              GLint internal_fmt = GL_RGBA16F, GLenum fmt = GL_RGBA, GLenum type = GL_HALF_FLOAT) {
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, w, h, 0, fmt, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
}

} // namespace

OpenGLRenderer::OpenGLRenderer(uint32_t width, uint32_t height)
    : width_(width), height_(height) {
#if defined(_WIN32)
    masl_load_win32_gl();
#elif defined(__linux__)
    masl_gl_loader::load();
#endif

    glGenVertexArrays(1, &empty_vao_);
    glGenBuffers(1, &cmd_tbo_buf_);
    glGenTextures(1, &cmd_tbo_tex_);
    glGenBuffers(1, &seg_tbo_buf_);
    glGenTextures(1, &seg_tbo_tex_);
    glGenBuffers(1, &aux_tbo_buf_);
    glGenTextures(1, &aux_tbo_tex_);
    glGenBuffers(2, pbo_);

    uint8_t white[4] = {255, 255, 255, 255};
    glGenTextures(1, &fallback_tex_);
    glBindTexture(GL_TEXTURE_2D, fallback_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    sdf_prog_   = compile_program(kSdfPrimVS, kSdfPrimFS);
    blend_prog_ = compile_program(kFullScreenVS, kBlendFS);
    post_prog_  = compile_program(kFullScreenVS, kPostFS);
    trans_prog_ = compile_program(kFullScreenVS, kTransitionFS);
    blur_prog_  = compile_program(kFullScreenVS, kBlurFS);
    shade_prog_ = compile_program(kFullScreenVS, kShadeFS);
    depth_prog_ = compile_program(kFullScreenVS, kDepthFS);
    picture_prog_ = compile_program(kShaderRectVS, kScenePictureFS);
    glGenBuffers(2, scene_ubo_);

    cache_uniform_locations();
    create_fallback_font_atlas();
    rebuild_targets();
}

OpenGLRenderer::~OpenGLRenderer() {
    destroy_cached_layers();
    destroy_targets();
    for (uint32_t tex : asset_textures_) {
        if (tex) glDeleteTextures(1, &tex);
    }
    glDeleteProgram(sdf_prog_);
    glDeleteProgram(blend_prog_);
    glDeleteProgram(post_prog_);
    glDeleteProgram(trans_prog_);
    glDeleteProgram(blur_prog_);
    for (auto& cs : custom_shaders_) { if (cs.prog) { glDeleteProgram(cs.prog); cs.prog = 0; } }
    glDeleteProgram(shade_prog_);
    glDeleteProgram(depth_prog_);
    glDeleteProgram(picture_prog_);
    glDeleteBuffers(2, scene_ubo_);
    glDeleteTextures(1, &fallback_tex_);
    glDeleteTextures(1, &font_tex_);
    glDeleteTextures(1, &aux_tbo_tex_);
    glDeleteBuffers(1, &aux_tbo_buf_);
    glDeleteTextures(1, &seg_tbo_tex_);
    glDeleteBuffers(1, &seg_tbo_buf_);
    glDeleteTextures(1, &cmd_tbo_tex_);
    if (pbo_[0] || pbo_[1]) glDeleteBuffers(2, pbo_);
    glDeleteBuffers(1, &cmd_tbo_buf_);
    glDeleteVertexArrays(1, &empty_vao_);
}

void OpenGLRenderer::cache_uniform_locations() {
    sdf_u_.uCommands     = glGetUniformLocation(sdf_prog_, "uCommands");
    sdf_u_.uFontAtlas    = glGetUniformLocation(sdf_prog_, "uFontAtlas");
    sdf_u_.uFontIsSdf    = glGetUniformLocation(sdf_prog_, "uFontIsSdf");
    sdf_u_.uPathSegs     = glGetUniformLocation(sdf_prog_, "uPathSegs");
    sdf_u_.uAuxBuf       = glGetUniformLocation(sdf_prog_, "uAuxBuf");
    sdf_u_.uBlitTex      = glGetUniformLocation(sdf_prog_, "uBlitTex");
    sdf_u_.uClipTex      = glGetUniformLocation(sdf_prog_, "uClipTex");
    sdf_u_.uHasClip      = glGetUniformLocation(sdf_prog_, "uHasClip");
    sdf_u_.uIsClipPass   = glGetUniformLocation(sdf_prog_, "uIsClipPass");
    sdf_u_.uResolution   = glGetUniformLocation(sdf_prog_, "uResolution");
    sdf_u_.uCamRow0      = glGetUniformLocation(sdf_prog_, "uCamRow0");
    sdf_u_.uCamRow1      = glGetUniformLocation(sdf_prog_, "uCamRow1");
    sdf_u_.uBaseInstance = glGetUniformLocation(sdf_prog_, "uBaseInstance");

    blend_u_.uDst         = glGetUniformLocation(blend_prog_, "uDst");
    blend_u_.uSrc         = glGetUniformLocation(blend_prog_, "uSrc");
    blend_u_.uBlendMode   = glGetUniformLocation(blend_prog_, "uBlendMode");
    blend_u_.uShadeMode   = glGetUniformLocation(blend_prog_, "uShadeMode");
    blend_u_.uOpacity     = glGetUniformLocation(blend_prog_, "uOpacity");
    blend_u_.uAlphaGain   = glGetUniformLocation(blend_prog_, "uAlphaGain");
    blend_u_.uDissolve    = glGetUniformLocation(blend_prog_, "uDissolve");
    blend_u_.uSwayPx      = glGetUniformLocation(blend_prog_, "uSwayPx");
    blend_u_.uFlutterTime = glGetUniformLocation(blend_prog_, "uFlutterTime");
    blend_u_.uOffsetX     = glGetUniformLocation(blend_prog_, "uOffsetX");
    blend_u_.uResolution  = glGetUniformLocation(blend_prog_, "uResolution");
    blend_u_.uPersp       = glGetUniformLocation(blend_prog_, "uPersp");

    post_u_.uTex        = glGetUniformLocation(post_prog_, "uTex");
    post_u_.uBloomTex   = glGetUniformLocation(post_prog_, "uBloomTex");
    post_u_.uResolution = glGetUniformLocation(post_prog_, "uResolution");
    post_u_.uOp         = glGetUniformLocation(post_prog_, "uOp");
    post_u_.uFlipY      = glGetUniformLocation(post_prog_, "uFlipY");
    post_u_.uColor      = glGetUniformLocation(post_prog_, "uColor");
    post_u_.uParams     = glGetUniformLocation(post_prog_, "uParams");
    post_u_.uLayerMode  = glGetUniformLocation(post_prog_, "uLayerMode");

    trans_u_.uShotA    = glGetUniformLocation(trans_prog_, "uShotA");
    trans_u_.uShotB    = glGetUniformLocation(trans_prog_, "uShotB");
    trans_u_.uType     = glGetUniformLocation(trans_prog_, "uType");
    trans_u_.uProgress = glGetUniformLocation(trans_prog_, "uProgress");
    trans_u_.uAngle    = glGetUniformLocation(trans_prog_, "uAngle");
    trans_u_.uFeather  = glGetUniformLocation(trans_prog_, "uFeather");
    trans_u_.uColor    = glGetUniformLocation(trans_prog_, "uColor");

    blur_u_.uTex   = glGetUniformLocation(blur_prog_, "uTex");
    blur_u_.uDir   = glGetUniformLocation(blur_prog_, "uDir");
    blur_u_.uSigma = glGetUniformLocation(blur_prog_, "uSigma");

    shade_u_.uTex        = glGetUniformLocation(shade_prog_, "uTex");
    shade_u_.uResolution = glGetUniformLocation(shade_prog_, "uResolution");
    shade_u_.uMode       = glGetUniformLocation(shade_prog_, "uMode");
}

bool OpenGLRenderer::upload_image_rgba(uint32_t asset_id, uint32_t width, uint32_t height, const uint8_t* rgba) {
    if (asset_id >= MAX_ASSETS || width == 0 || height == 0 || !rgba) return false;
    if (!asset_textures_[asset_id]) {
        glGenTextures(1, &asset_textures_[asset_id]);
    }
    picture_from_[asset_id] = {};
    glBindTexture(GL_TEXTURE_2D, asset_textures_[asset_id]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

bool OpenGLRenderer::load_image_file(uint32_t asset_id, const char* file_path) {
    if (!file_path || asset_id >= MAX_ASSETS) return false;
    int w = 0, h = 0, channels = 0;
    stbi_set_flip_vertically_on_load(0);
    const bool inside = is_picture_data(file_path);
    PictureFrom from;
    from.path = file_path;
    std::error_code no_time, no_size;
    if (!inside) {
        from.time = static_cast<int64_t>(std::filesystem::last_write_time(from.path, no_time).time_since_epoch().count());
        from.size = std::filesystem::file_size(from.path, no_size);
    }
    const bool known = !no_time && !no_size;
    if (const PictureFrom& last = picture_from_[asset_id]; known && !last.path.empty() && last.path == from.path && last.time == from.time && last.size == from.size) return last.ok;
    std::vector<uint8_t> bytes;
    uint8_t* pixels = !inside ? stbi_load(file_path, &w, &h, &channels, 4)
                    : picture_bytes(file_path, bytes) ? stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &channels, 4) : nullptr;
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        std::fprintf(stderr, "[MASL GL] Failed to load image '%s': %s\n",
                     inside ? "(in the script)" : file_path, stbi_failure_reason() ? stbi_failure_reason() : "unknown error");
        if (known) picture_from_[asset_id] = std::move(from);
        return false;
    }
    bool ok = upload_image_rgba(asset_id, static_cast<uint32_t>(w), static_cast<uint32_t>(h), pixels);
    stbi_image_free(pixels);
    from.ok = ok;
    if (ok && known) picture_from_[asset_id] = std::move(from);
    return ok;
}

void OpenGLRenderer::create_fallback_font_atlas() {
    constexpr uint32_t ATLAS_W = 128;
    constexpr uint32_t ATLAS_H = 48;
    uint8_t pixels[ATLAS_W * ATLAS_H] = {};
        for (uint32_t g = 0; g < 95; ++g) {
        uint32_t gx = (g % 16) * 8;
        uint32_t gy = (g / 16) * 8;
        for (uint32_t row = 0; row < 8; ++row) {
            uint8_t bits = kFallbackFont8x8[g][row];
            for (uint32_t col = 0; col < 8; ++col) {
                if (bits & (0x80u >> col)) {
                    pixels[(gy + row) * ATLAS_W + (gx + col)] = 255;
                }
            }
        }
    }

    glGenTextures(1, &font_tex_);
    glBindTexture(GL_TEXTURE_2D, font_tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS_W, ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    font_is_sdf_ = false;
    uploaded_font_version_ = 0;
}

void OpenGLRenderer::sync_font_atlas_if_needed(const FramePacket& pkt) {
    if (!pkt.font_atlas_pixels || pkt.font_atlas_w == 0 || pkt.font_atlas_h == 0) {
        return;
    }
    if (pkt.font_atlas_version == uploaded_font_version_) {
        return;
    }

    glBindTexture(GL_TEXTURE_2D, font_tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8,
                 static_cast<GLsizei>(pkt.font_atlas_w),
                 static_cast<GLsizei>(pkt.font_atlas_h),
                 0, GL_RED, GL_UNSIGNED_BYTE, pkt.font_atlas_pixels);
    const GLint filt = pkt.font_atlas_is_sdf ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    font_is_sdf_ = (pkt.font_atlas_is_sdf != 0);
    uploaded_font_version_ = pkt.font_atlas_version;
}

void OpenGLRenderer::destroy_cached_layers() {
    for (auto& slot : cached_layers_) {
        if (slot.fbo) glDeleteFramebuffers(1, &slot.fbo);
        if (slot.tex) glDeleteTextures(1, &slot.tex);
        slot = CachedLayerSlot{};
    }
}

uint32_t OpenGLRenderer::find_cached_layer_tex(uint64_t key) {
    if (key == 0) return 0;
    for (auto& slot : cached_layers_) {
        if (slot.key == key && slot.tex != 0) {
            slot.last_use = render_seq_;
            return slot.tex;
        }
    }
    return 0;
}

void OpenGLRenderer::store_cached_layer_tex(uint64_t key, uint32_t src_fbo, uint32_t src_tex) {
    if (key == 0 || src_fbo == 0 || src_tex == 0) return;
    CachedLayerSlot* target = nullptr;
    for (auto& slot : cached_layers_) {
        if (slot.key == key) { target = &slot; break; }
        if (slot.tex == 0 && !target) target = &slot;
    }
    if (!target) {
        target = &cached_layers_[0];
        for (auto& slot : cached_layers_) {
            if (slot.last_use < target->last_use) target = &slot;
        }
    }
    if (target->tex == 0) {
        make_fbo(width_, height_, target->fbo, target->tex);
    }
    target->key = key;
    target->last_use = render_seq_;

    glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target->fbo);
    glBlitFramebuffer(0, 0, int(width_), int(height_),
                      0, 0, int(width_), int(height_),
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void OpenGLRenderer::rebuild_targets() {
    destroy_targets();
    destroy_cached_layers();
    bloom_w_ = std::max(1u, width_ / 4u);
    bloom_h_ = std::max(1u, height_ / 4u);

    make_fbo(width_, height_, layer_fbo_,   layer_tex_);
    make_fbo(width_, height_, scene_fbo_,   scene_tex_);
    make_fbo(width_, height_, shot_b_fbo_,  shot_b_tex_);
    make_fbo(width_, height_, ping_fbo_,    ping_tex_);
    make_fbo(width_, height_, temp_fbo_,    temp_tex_);
    make_fbo(width_, height_, clip_fbo_,    clip_tex_, GL_R8, GL_RED, GL_UNSIGNED_BYTE);
    make_fbo(bloom_w_, bloom_h_, bloom_a_fbo_, bloom_a_tex_);
    make_fbo(bloom_w_, bloom_h_, bloom_b_fbo_, bloom_b_tex_);
    make_fbo(width_, height_, trail_fbo_, trail_tex_);
    glBindFramebuffer(GL_FRAMEBUFFER, trail_fbo_);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    const GLsizeiptr pbo_bytes = static_cast<GLsizeiptr>(width_) * static_cast<GLsizeiptr>(height_) * 4;
    for (int i = 0; i < 2; ++i) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, pbo_bytes, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    pbo_write_idx_ = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void OpenGLRenderer::destroy_targets() {
    if (layer_fbo_)   { glDeleteFramebuffers(1, &layer_fbo_);   glDeleteTextures(1, &layer_tex_);   }
    if (scene_fbo_)   { glDeleteFramebuffers(1, &scene_fbo_);   glDeleteTextures(1, &scene_tex_);   }
    if (shot_b_fbo_)  { glDeleteFramebuffers(1, &shot_b_fbo_);  glDeleteTextures(1, &shot_b_tex_);  }
    if (ping_fbo_)    { glDeleteFramebuffers(1, &ping_fbo_);    glDeleteTextures(1, &ping_tex_);    }
    if (temp_fbo_)    { glDeleteFramebuffers(1, &temp_fbo_);    glDeleteTextures(1, &temp_tex_);    }
    if (clip_fbo_)    { glDeleteFramebuffers(1, &clip_fbo_);    glDeleteTextures(1, &clip_tex_);    }
    if (bloom_a_fbo_) { glDeleteFramebuffers(1, &bloom_a_fbo_); glDeleteTextures(1, &bloom_a_tex_); }
    if (bloom_b_fbo_) { glDeleteFramebuffers(1, &bloom_b_fbo_); glDeleteTextures(1, &bloom_b_tex_); }
    if (trail_fbo_)   { glDeleteFramebuffers(1, &trail_fbo_);   glDeleteTextures(1, &trail_tex_); }
    if (space_fbo_)   { glDeleteFramebuffers(1, &space_fbo_);   glDeleteTextures(1, &space_tex_); glDeleteTextures(1, &space_depth_tex_); }
    if (space_out_fbo_) { glDeleteFramebuffers(1, &space_out_fbo_); glDeleteTextures(1, &space_out_tex_); }
    space_fbo_ = space_tex_ = space_depth_tex_ = space_out_fbo_ = space_out_tex_ = 0;
    layer_fbo_ = scene_fbo_ = shot_b_fbo_ = ping_fbo_ = temp_fbo_ = clip_fbo_ = bloom_a_fbo_ = bloom_b_fbo_ = trail_fbo_ = 0;
    layer_tex_ = scene_tex_ = shot_b_tex_ = ping_tex_ = temp_tex_ = clip_tex_ = bloom_a_tex_ = bloom_b_tex_ = trail_tex_ = 0;
}

void OpenGLRenderer::resize(uint32_t width, uint32_t height) {
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    rebuild_targets();
}

OpenGLRenderer::CustomShaderSlot* OpenGLRenderer::get_custom_shader(const FramePacket& pkt, uint32_t idx, bool is_draw) {
    if (!pkt.custom_shaders || idx >= pkt.custom_shader_count || !pkt.custom_shaders[idx]) return nullptr;
    if (idx >= custom_shaders_.size()) custom_shaders_.resize(idx + 1);
    CustomShaderSlot& slot = custom_shaders_[idx];
    if (!slot.built || slot.is_draw != is_draw || slot.src != pkt.custom_shaders[idx]) {
        if (slot.prog) glDeleteProgram(slot.prog);
        slot         = CustomShaderSlot{};
        slot.src     = pkt.custom_shaders[idx];
        slot.is_draw = is_draw;
        slot.built   = true;
        slot.prog    = compile_program(is_draw ? kShaderRectVS : kFullScreenVS, slot.src.c_str());
        GLint linked = 0;
        glGetProgramiv(slot.prog, GL_LINK_STATUS, &linked);
        if (!linked) {
            glDeleteProgram(slot.prog);
            slot.prog = 0;
        }
    }
    return slot.prog ? &slot : nullptr;
}

void OpenGLRenderer::draw_shader_rect(const FramePacket& pkt, const DrawCmd& cmd,
                                      const float cam[6], int has_clip, bool is_clip_pass, uint32_t target_fbo) {
    if (!pkt.aux_vec4 || cmd.stroke_color + 6u > pkt.aux_count) return;
    CustomShaderSlot* slot = get_custom_shader(pkt, cmd.asset_id, true);
    if (!slot) return;
    const uint32_t prog = slot->prog;
    auto loc = [prog](const char* name) { return glGetUniformLocation(prog, name); };

    const AuxVec4* aux = pkt.aux_vec4 + cmd.stroke_color;

    // What a 3D scene has beyond its parameters: effects, and where its bodies and particles are.
    std::vector<PostPass> effects;
    const AuxVec4* moving = nullptr;
    uint32_t       moving_count = 0;
    if (cmd.fill_color > 0u && cmd.stroke_color + 6u + cmd.fill_color <= pkt.aux_count) {
        const uint32_t effect_vecs = uint32_t(aux[6].x);
        moving_count = uint32_t(aux[6].y);
        if (effect_vecs + moving_count + 1u > cmd.fill_color) return;
        moving = aux + 7 + effect_vecs;
        const bool as_drawn = aux[2].y < 0.5f;      // the other shadings are for looking at shapes, without effects
        for (uint32_t i = 0; as_drawn && !is_clip_pass && i + 1u < effect_vecs; i += 2u) {
            const AuxVec4& head = aux[7 + i];
            const AuxVec4& with = aux[8 + i];
            PostPass P{};
            std::memcpy(&P.op, &head.x, sizeof(P.op));
            std::memcpy(&P.color, &head.y, sizeof(P.color));
            std::memcpy(P.params, &with, sizeof(P.params));
            effects.push_back(P);
        }
    }
    const bool apart = !effects.empty();
    static constexpr float kUnmoved[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    const float at_zero[6] = {1.0f, 0.0f, 0.0f, 1.0f, -cmd.geom[0], -cmd.geom[1]};
    const auto place = [&](const auto& loc, const float* xform, const float* camera, float target_w, float target_h) {
        glUniform4f(loc("uMaslXform0"), xform[0], xform[2], xform[4], 0.0f);
        glUniform4f(loc("uMaslXform1"), xform[1], xform[3], xform[5], 0.0f);
        glUniform4f(loc("uMaslCam0"), camera[0], camera[2], camera[4], 0.0f);
        glUniform4f(loc("uMaslCam1"), camera[1], camera[3], camera[5], 0.0f);
        glUniform4f(loc("uMaslRect"), cmd.geom[0], cmd.geom[1], cmd.geom[2], cmd.geom[3]);
        glUniform2f(loc("uMaslTarget"), target_w, target_h);
    };

    glUseProgram(prog);
    if (apart) {
        need_space_targets();
        glBindFramebuffer(GL_FRAMEBUFFER, space_fbo_);
        glDisable(GL_BLEND);
        place(loc, at_zero, kUnmoved, cmd.geom[2], cmd.geom[3]);
    } else {
        place(loc, cmd.xform, cam, float(width_), float(height_));
    }
    glUniform1i(loc("uMaslClipTex"), 4);
    glUniform1i(loc("uMaslHasClip"), apart ? 0 : has_clip);
    glUniform1i(loc("uMaslIsClipPass"), is_clip_pass ? 1 : 0);

    glUniform4f(loc("uRect"), cmd.geom[0], cmd.geom[1], cmd.geom[2], cmd.geom[3]);
    glUniform2f(loc("uResolution"), float(width_), float(height_));
    glUniform1f(loc("uTime"), pkt.time_sec);
    glUniform4f(loc("uAudio"), pkt.audio_level, pkt.audio_bass, pkt.audio_mid, pkt.audio_high);
    glUniform1f(loc("uBeat"), pkt.audio_beat);

    glUniform4fv(loc("uParams"), 4, &aux[0].x);
    uint32_t packed[8];
    std::memcpy(packed, aux + 4, sizeof(packed));
    float colors[32];
    for (int i = 0; i < 8; ++i) {
        for (int ch = 0; ch < 4; ++ch) {
            colors[i * 4 + ch] = float((packed[i] >> (8 * ch)) & 0xFFu) / 255.0f;
        }
    }
    glUniform4fv(loc("uColors"), 8, colors);

    static const char* kTexNames[4] = {"uTex0", "uTex1", "uTex2", "uTex3"};
    for (int i = 0; i < 4; ++i) {
        const float    slot_f = cmd.params[i];
        const uint32_t aid    = (slot_f > 0.0f && slot_f < float(MAX_ASSETS)) ? uint32_t(slot_f) : 0u;
        glActiveTexture(GL_TEXTURE0 + 6 + i);
        glBindTexture(GL_TEXTURE_2D, asset_textures_[aid] ? asset_textures_[aid] : fallback_tex_);
        glUniform1i(loc(kTexNames[i]), 6 + i);
    }

    const float* live       = pkt.shader_live && cmd.asset_id < pkt.custom_shader_count ? pkt.shader_live[cmd.asset_id] : nullptr;
    const auto   give_block = [&](const char* name, uint32_t at, const void* data, size_t bytes, size_t whole) {
        const GLuint block = glGetUniformBlockIndex(prog, name);
        if (block == GL_INVALID_INDEX) return;
        // The buffer has to be as large as the block, even where the shader does not look.
        std::vector<uint8_t> padded(std::max(whole, (bytes + 15u) / 16u * 16u), 0u);
        if (data) std::memcpy(padded.data(), data, bytes);
        glBindBuffer(GL_UNIFORM_BUFFER, scene_ubo_[at]);
        glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(padded.size()), padded.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        glBindBufferBase(GL_UNIFORM_BUFFER, at, scene_ubo_[at]);
        glUniformBlockBinding(prog, block, at);
    };
    give_block("MaslLive", 0u, live, live ? pkt.shader_live_count[cmd.asset_id] * sizeof(float) : 0u, 16u);
    give_block("MaslMoving", 1u, moving, std::min(moving_count, SceneExtras::kMaxMoving) * sizeof(AuxVec4), SceneExtras::kMaxMoving * sizeof(AuxVec4));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    if (apart) {
        // The distances must not be read while something is drawn where they are kept, so the picture goes elsewhere first.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, space_fbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, space_out_fbo_);
        glBlitFramebuffer(0, 0, GLint(width_), GLint(height_), 0, 0, GLint(width_), GLint(height_), GL_COLOR_BUFFER_BIT, GL_NEAREST);
        for (PostPass& P : effects) {
            // A scene looks the same in every size: its pixels are those of a picture that is 1080 high.
            const float px = float(height_) / 1080.0f;
            switch (P.op) {
                case PostOpType::ChromaticShift: P.params[1] *= px; [[fallthrough]];
                case PostOpType::BoxBlur: case PostOpType::Glitch: P.params[0] *= px; break;
                case PostOpType::HalftonePost: P.params[0] = (P.params[0] > 0.0f ? P.params[0] : 8.0f) * px; break;
                case PostOpType::Refract: if (P.params[3] <= 0.5f) P.params[0] *= px; break;
                case PostOpType::DepthOfField: P.params[2] *= px; break;
                default: break;
            }
            if (P.op == PostOpType::DepthOfField || P.op == PostOpType::DepthGlow) apply_depth_pass(P, space_out_fbo_, space_out_tex_);
            else apply_post_pass(pkt, P, space_out_fbo_, space_out_tex_);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glEnable(GL_BLEND);
        glUseProgram(picture_prog_);
        place([this](const char* name) { return glGetUniformLocation(picture_prog_, name); }, cmd.xform, cam, float(width_), float(height_));
        glUniform1i(glGetUniformLocation(picture_prog_, "uTex"), 6);
        glUniform1i(glGetUniformLocation(picture_prog_, "uMaslClipTex"), 4);
        glUniform1i(glGetUniformLocation(picture_prog_, "uMaslHasClip"), has_clip);
        glActiveTexture(GL_TEXTURE0 + 6);
        glBindTexture(GL_TEXTURE_2D, space_out_tex_);
        const bool smaller = cmd.geom[2] < float(width_) * 0.7f;
        if (smaller) {
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        }
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (smaller) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        // The passes used the first two.
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_BUFFER, cmd_tbo_tex_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, font_tex_);
    }
    glUseProgram(sdf_prog_);
}

void OpenGLRenderer::need_space_targets() {
    if (space_fbo_) return;
    make_fbo(width_, height_, space_out_fbo_, space_out_tex_);
    make_fbo(width_, height_, space_fbo_, space_tex_);
    glGenTextures(1, &space_depth_tex_);
    glBindTexture(GL_TEXTURE_2D, space_depth_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, GLsizei(width_), GLsizei(height_), 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, space_depth_tex_, 0);
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, both);
}

void OpenGLRenderer::apply_depth_pass(const PostPass& P, uint32_t& dst_fbo, uint32_t& dst_tex) {
    const auto loc = [this](const char* name) { return glGetUniformLocation(depth_prog_, name); };
    const bool glow = P.op == PostOpType::DepthGlow;
    const uint32_t w = glow ? bloom_w_ : width_, h = glow ? bloom_h_ : height_;
    glViewport(0, 0, GLsizei(w), GLsizei(h));
    glBindFramebuffer(GL_FRAMEBUFFER, glow ? bloom_a_fbo_ : ping_fbo_);
    glUseProgram(depth_prog_);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, space_depth_tex_);
    glUniform1i(loc("uTex"), 0);
    glUniform1i(loc("uDepth"), 1);
    glUniform2f(loc("uResolution"), float(w), float(h));
    glUniform1i(loc("uOp"), static_cast<int>(P.op));
    glUniform4f(loc("uColor"), float(P.color & 0xFFu) / 255.0f, float((P.color >> 8) & 0xFFu) / 255.0f, float((P.color >> 16) & 0xFFu) / 255.0f, 1.0f);
    glUniform4fv(loc("uParams"), 1, P.params);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (!glow) {
        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);
        return;
    }
    // Twice the same blur: wide, and still even.
    const float sigma = std::clamp(4.0f * float(height_) / 1080.0f * (P.params[3] > 0.0f ? P.params[3] : 1.0f), 0.8f, 8.0f);
    glUseProgram(blur_prog_);
    glUniform1i(blur_u_.uTex, 0);
    glUniform1f(blur_u_.uSigma, sigma);
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < 4; ++i) {
        const bool across = (i & 1) == 0;
        glBindFramebuffer(GL_FRAMEBUFFER, across ? bloom_b_fbo_ : bloom_a_fbo_);
        glBindTexture(GL_TEXTURE_2D, across ? bloom_a_tex_ : bloom_b_tex_);
        glUniform2f(blur_u_.uDir, across ? 1.0f / float(w) : 0.0f, across ? 0.0f : 1.0f / float(h));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glViewport(0, 0, GLsizei(width_), GLsizei(height_));
    glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
    glUseProgram(post_prog_);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloom_a_tex_);
    glUniform1i(post_u_.uTex, 0);
    glUniform1i(post_u_.uBloomTex, 1);
    glUniform2f(post_u_.uResolution, float(width_), float(height_));
    glUniform1i(post_u_.uOp, static_cast<int>(PostOpType::Bloom));
    glUniform1i(post_u_.uFlipY, 0);
    if (P.params[0] > 0.0f) {
        glUniform4f(post_u_.uParams, 0.0f, P.params[0] * 1.5f, 1.0f, 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);
    }
}

void OpenGLRenderer::draw_layer_cmds(const FramePacket& pkt,
                                     const LayerSlice& L,
                                     const float cam_xform[6],
                                     uint32_t target_fbo) {
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    if (L.has_clear) {
        float r = ((L.clear_color >>  0) & 0xFF) / 255.0f;
        float g = ((L.clear_color >>  8) & 0xFF) / 255.0f;
        float b = ((L.clear_color >> 16) & 0xFF) / 255.0f;
        float a = ((L.clear_color >> 24) & 0xFF) / 255.0f;
        glClearColor(r * a, g * a, b * a, a);
    } else {
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    }
    glClear(GL_COLOR_BUFFER_BIT);

    if (L.cmd_count == 0) return;

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_BUFFER, cmd_tbo_tex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, font_tex_);
    if (pkt.path_seg_count > 0) {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_BUFFER, seg_tbo_tex_);
    }
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, clip_tex_);
    if (pkt.aux_count > 0) {
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_BUFFER, aux_tbo_tex_);
    }

    glUseProgram(sdf_prog_);
    glUniform1i(sdf_u_.uCommands, 0);
    glUniform1i(sdf_u_.uFontAtlas, 1);
    glUniform1i(sdf_u_.uFontIsSdf, font_is_sdf_ ? 1 : 0);
    glUniform1i(sdf_u_.uPathSegs, 2);
    glUniform1i(sdf_u_.uBlitTex, 3);
    glUniform1i(sdf_u_.uClipTex, 4);
    glUniform1i(sdf_u_.uAuxBuf, 5);
    glUniform2f(sdf_u_.uResolution, float(width_), float(height_));
    glUniform4f(sdf_u_.uCamRow0, cam_xform[0], cam_xform[2], cam_xform[4], 0.0f);
    glUniform4f(sdf_u_.uCamRow1, cam_xform[1], cam_xform[3], cam_xform[5], 0.0f);

    glUniform1i(sdf_u_.uHasClip, 0);
    glUniform1i(sdf_u_.uIsClipPass, 0);

    int  has_clip     = 0;
    bool is_clip_pass = false;
    uint32_t cursor = L.cmd_offset;
    uint32_t end    = L.cmd_offset + L.cmd_count;
    while (cursor < end) {
        const DrawCmd& first = pkt.commands[cursor];
        if (first.type == static_cast<uint32_t>(PrimType::BeginClip)) {
            glBindFramebuffer(GL_FRAMEBUFFER, clip_fbo_);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glUniform1i(sdf_u_.uHasClip, 0);
            glUniform1i(sdf_u_.uIsClipPass, 1);
            has_clip     = 0;
            is_clip_pass = true;
            ++cursor;
            continue;
        }
        if (first.type == static_cast<uint32_t>(PrimType::EndClipShape)) {
            glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
            glUniform1i(sdf_u_.uIsClipPass, 0);
            has_clip     = (first.flags & 1u) ? 2 : 1;
            is_clip_pass = false;
            glUniform1i(sdf_u_.uHasClip, has_clip);
            ++cursor;
            continue;
        }
        if (first.type == static_cast<uint32_t>(PrimType::EndClip)) {
            glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
            glUniform1i(sdf_u_.uIsClipPass, 0);
            glUniform1i(sdf_u_.uHasClip, 0);
            has_clip     = 0;
            is_clip_pass = false;
            ++cursor;
            continue;
        }
        if (first.type == static_cast<uint32_t>(PrimType::ShaderRect)) {
            draw_shader_rect(pkt, first, cam_xform, has_clip, is_clip_pass, target_fbo);
            ++cursor;
            continue;
        }

        const bool is_blit = (first.type == static_cast<uint32_t>(PrimType::Blit));
        uint32_t run = 1;

        if (is_blit) {
            while (cursor + run < end &&
                   pkt.commands[cursor + run].type == static_cast<uint32_t>(PrimType::Blit) &&
                   pkt.commands[cursor + run].asset_id == first.asset_id) {
                ++run;
            }
            uint32_t aid = first.asset_id;
            uint32_t tex = (aid < MAX_ASSETS && asset_textures_[aid]) ? asset_textures_[aid] : fallback_tex_;
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, tex);
        } else {
            while (cursor + run < end) {
                uint32_t t = pkt.commands[cursor + run].type;
                if (t == static_cast<uint32_t>(PrimType::Blit) ||
                    t >= static_cast<uint32_t>(PrimType::BeginClip)) {
                    break;
                }
                ++run;
            }
        }

        glUniform1i(sdf_u_.uBaseInstance, static_cast<int>(cursor));
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, run);
        cursor += run;
    }

    glDisable(GL_BLEND);
}

void OpenGLRenderer::render_shot_to_target(const FramePacket& pkt,
                                           const ShotSlice& shot,
                                           uint32_t& dst_fbo,
                                           uint32_t& dst_tex) {
    glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    for (uint32_t i = 0; i < shot.layer_count; ++i) {
        const LayerSlice& L = pkt.layers[shot.layer_offset + i];
        uint32_t src_tex_for_blend = 0;

        if (L.cache_static) {
            src_tex_for_blend = find_cached_layer_tex(L.cache_key);
        }

        if (src_tex_for_blend == 0) {
            draw_layer_cmds(pkt, L, shot.camera.xform, layer_fbo_);

            if (L.blur_radius > 0.05f) {
                glBindFramebuffer(GL_FRAMEBUFFER, temp_fbo_);
                glUseProgram(blur_prog_);
                glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, layer_tex_);
                glUniform1i(blur_u_.uTex, 0);
                glUniform2f(blur_u_.uDir, 1.0f / float(width_), 0.0f);
                glUniform1f(blur_u_.uSigma, L.blur_radius);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

                glBindFramebuffer(GL_FRAMEBUFFER, layer_fbo_);
                glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, temp_tex_);
                glUniform2f(blur_u_.uDir, 0.0f, 1.0f / float(height_));
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }

            if (L.shade_mode != LayerShadeMode::None) {
                glBindFramebuffer(GL_FRAMEBUFFER, temp_fbo_);
                glUseProgram(shade_prog_);
                glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, layer_tex_);
                glUniform1i(shade_u_.uTex, 0);
                glUniform2f(shade_u_.uResolution, float(width_), float(height_));
                glUniform1i(shade_u_.uMode, static_cast<int>(L.shade_mode));
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                std::swap(layer_fbo_, temp_fbo_);
                std::swap(layer_tex_, temp_tex_);
            }

            apply_post_passes(pkt, shot, shot.layer_offset + i + 1, layer_fbo_, layer_tex_);

            if (L.cache_static) {
                store_cached_layer_tex(L.cache_key, layer_fbo_, layer_tex_);
            }
            src_tex_for_blend = layer_tex_;
        }

        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(blend_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, src_tex_for_blend);
        glUniform1i(blend_u_.uDst, 0);
        glUniform1i(blend_u_.uSrc, 1);
        glUniform1i(blend_u_.uBlendMode, static_cast<int>(L.blend));
        glUniform1i(blend_u_.uShadeMode, static_cast<int>(L.shade_mode));
        glUniform1f(blend_u_.uOpacity, L.opacity);
        glUniform1f(blend_u_.uAlphaGain, L.alpha_gain);
        glUniform1f(blend_u_.uDissolve, L.dissolve);
        glUniform1f(blend_u_.uSwayPx, L.sway_px);
        glUniform1f(blend_u_.uFlutterTime, L.flutter_time);
        glUniform1f(blend_u_.uOffsetX, L.offset_x);
        glUniform2f(blend_u_.uResolution, float(width_), float(height_));
        glUniform4f(blend_u_.uPersp, L.persp_x, L.persp_y, L.persp_fov, 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);
    }

    apply_post_passes(pkt, shot, 0, dst_fbo, dst_tex);
}

void OpenGLRenderer::apply_post_passes(const FramePacket& pkt, const ShotSlice& shot, uint32_t layer_tag,
                                       uint32_t& dst_fbo, uint32_t& dst_tex) {
    bool layer_mode_set = false;
    for (uint32_t i = 0; i < shot.post_count; ++i) {
        const PostPass& P = pkt.post_passes[shot.post_offset + i];
        if (P.layer_tag != layer_tag) continue;
        if (layer_tag != 0 && !layer_mode_set) {
            glUseProgram(post_prog_);
            glUniform1i(post_u_.uLayerMode, 1);
            layer_mode_set = true;
        }
        apply_post_pass(pkt, P, dst_fbo, dst_tex);
    }
    if (layer_mode_set) {
        glUseProgram(post_prog_);
        glUniform1i(post_u_.uLayerMode, 0);
    }
}

void OpenGLRenderer::apply_post_pass(const FramePacket& pkt, const PostPass& P,
                                     uint32_t& dst_fbo, uint32_t& dst_tex) {
    if (P.op == PostOpType::BoxBlur) {
        if (P.params[0] > 0.05f) {
            glUseProgram(blur_prog_);
            glBindFramebuffer(GL_FRAMEBUFFER, temp_fbo_);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
            glUniform1i(blur_u_.uTex, 0);
            glUniform2f(blur_u_.uDir, 1.0f / float(width_), 0.0f);
            glUniform1f(blur_u_.uSigma, P.params[0]);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

            glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, temp_tex_);
            glUniform2f(blur_u_.uDir, 0.0f, 1.0f / float(height_));
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

            std::swap(dst_fbo, ping_fbo_);
            std::swap(dst_tex, ping_tex_);
        }
        return;
    }

    if (P.op == PostOpType::CustomShader) {
        if (CustomShaderSlot* slot = get_custom_shader(pkt, P.shader_idx, false)) {
            glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
            glUseProgram(slot->prog);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
            glUniform1i(glGetUniformLocation(slot->prog, "uTex"), 0);
            glUniform2f(glGetUniformLocation(slot->prog, "uResolution"), float(width_), float(height_));
            glUniform1f(glGetUniformLocation(slot->prog, "uTime"), pkt.time_sec);
            glUniform4fv(glGetUniformLocation(slot->prog, "uParams"), 1, P.params);
            glUniform4f(glGetUniformLocation(slot->prog, "uAudio"),
                        pkt.audio_level, pkt.audio_bass, pkt.audio_mid, pkt.audio_high);
            glUniform1f(glGetUniformLocation(slot->prog, "uBeat"), pkt.audio_beat);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            std::swap(dst_fbo, ping_fbo_);
            std::swap(dst_tex, ping_tex_);
        }
        return;
    }

    if (P.op == PostOpType::Trail) {
        if (pkt.frame_index == 0) {
            glBindFramebuffer(GL_FRAMEBUFFER, trail_fbo_);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(post_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, trail_tex_);
        glUniform1i(post_u_.uTex, 0);
        glUniform1i(post_u_.uBloomTex, 1);
        glUniform2f(post_u_.uResolution, float(width_), float(height_));
        glUniform1i(post_u_.uOp, static_cast<int>(PostOpType::Trail));
        glUniform1i(post_u_.uFlipY, 0);
        glUniform4fv(post_u_.uParams, 1, P.params);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);
        // Copy updated dst_tex into trail_fbo_ for next frame
        glBindFramebuffer(GL_FRAMEBUFFER, trail_fbo_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glUniform1i(post_u_.uOp, 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        return;
    }

    if (P.op == PostOpType::Bloom) {
        const float U = std::max(float(height_) / 480.0f, 1.0f);
        const float rad_scale = (P.params[2] > 0.0f) ? P.params[2] : 1.0f;
        const float inten = (P.params[1] > 0.0f) ? P.params[1] : 1.0f;
        const float tight_sigma = std::clamp(1.25f * U * rad_scale, 0.8f, 8.0f);
        const float wide_sigma  = std::clamp(3.80f * U * rad_scale, 1.5f, 18.0f);

        // Bright-pass extract into quarter-res bloom_a
        glViewport(0, 0, bloom_w_, bloom_h_);
        glBindFramebuffer(GL_FRAMEBUFFER, bloom_a_fbo_);
        glUseProgram(post_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glUniform1i(post_u_.uTex, 0);
        glUniform2f(post_u_.uResolution, float(bloom_w_), float(bloom_h_));
        glUniform1i(post_u_.uOp, static_cast<int>(PostOpType::Bloom));
        glUniform1i(post_u_.uFlipY, 0);
        glUniform4f(post_u_.uParams, P.params[0], inten, -1.0f, 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        // Scale 1: tight 5*U-equivalent glow
        glUseProgram(blur_prog_);
        glBindFramebuffer(GL_FRAMEBUFFER, bloom_b_fbo_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bloom_a_tex_);
        glUniform1i(blur_u_.uTex, 0);
        glUniform2f(blur_u_.uDir, 1.0f / float(bloom_w_), 0.0f);
        glUniform1f(blur_u_.uSigma, tight_sigma);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glBindFramebuffer(GL_FRAMEBUFFER, bloom_a_fbo_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bloom_b_tex_);
        glUniform2f(blur_u_.uDir, 0.0f, 1.0f / float(bloom_h_));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glViewport(0, 0, width_, height_);
        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(post_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloom_a_tex_);
        glUniform1i(post_u_.uTex, 0);
        glUniform1i(post_u_.uBloomTex, 1);
        glUniform2f(post_u_.uResolution, float(width_), float(height_));
        glUniform1i(post_u_.uOp, static_cast<int>(PostOpType::Bloom));
        glUniform1i(post_u_.uFlipY, 0);
        glUniform4f(post_u_.uParams, P.params[0], inten * 0.55f, 1.0f, 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);

        // Scale 2: wide 16*U-equivalent glow
        glViewport(0, 0, bloom_w_, bloom_h_);
        glUseProgram(blur_prog_);
        glBindFramebuffer(GL_FRAMEBUFFER, bloom_b_fbo_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bloom_a_tex_);
        glUniform1i(blur_u_.uTex, 0);
        glUniform2f(blur_u_.uDir, 1.0f / float(bloom_w_), 0.0f);
        glUniform1f(blur_u_.uSigma, wide_sigma);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glBindFramebuffer(GL_FRAMEBUFFER, bloom_a_fbo_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bloom_b_tex_);
        glUniform2f(blur_u_.uDir, 0.0f, 1.0f / float(bloom_h_));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glViewport(0, 0, width_, height_);
        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(post_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloom_a_tex_);
        glUniform1i(post_u_.uTex, 0);
        glUniform1i(post_u_.uBloomTex, 1);
        glUniform2f(post_u_.uResolution, float(width_), float(height_));
        glUniform1i(post_u_.uOp, static_cast<int>(PostOpType::Bloom));
        glUniform1i(post_u_.uFlipY, 0);
        glUniform4f(post_u_.uParams, P.params[0], inten * 0.45f, 1.0f, 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        std::swap(dst_fbo, ping_fbo_);
        std::swap(dst_tex, ping_tex_);
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
    glUseProgram(post_prog_);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, dst_tex);
    glUniform1i(post_u_.uTex, 0);
    glUniform2f(post_u_.uResolution, float(width_), float(height_));
    glUniform1i(post_u_.uOp, static_cast<int>(P.op));
    glUniform1i(post_u_.uFlipY, 0);
    glUniform4f(post_u_.uColor,
                ((P.color >>  0) & 0xFF) / 255.0f,
                ((P.color >>  8) & 0xFF) / 255.0f,
                ((P.color >> 16) & 0xFF) / 255.0f,
                ((P.color >> 24) & 0xFF) / 255.0f);
    glUniform4fv(post_u_.uParams, 1, P.params);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    std::swap(dst_fbo, ping_fbo_);
    std::swap(dst_tex, ping_tex_);
}

void OpenGLRenderer::render(const FramePacket& pkt) {
    ++render_seq_;
    glViewport(0, 0, width_, height_);
    glBindVertexArray(empty_vao_);

    sync_font_atlas_if_needed(pkt);

    if (pkt.command_count > 0) {
        glBindBuffer(GL_TEXTURE_BUFFER, cmd_tbo_buf_);
        glBufferData(GL_TEXTURE_BUFFER,
                     pkt.command_count * sizeof(DrawCmd),
                     pkt.commands,
                     GL_STREAM_DRAW);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_BUFFER, cmd_tbo_tex_);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, cmd_tbo_buf_);
    }

    if (pkt.path_seg_count > 0) {
        glBindBuffer(GL_TEXTURE_BUFFER, seg_tbo_buf_);
        glBufferData(GL_TEXTURE_BUFFER,
                     pkt.path_seg_count * sizeof(PathSeg),
                     pkt.path_segments,
                     GL_STREAM_DRAW);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_BUFFER, seg_tbo_tex_);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, seg_tbo_buf_);
    }

    if (pkt.aux_count > 0 && pkt.aux_vec4) {
        glBindBuffer(GL_TEXTURE_BUFFER, aux_tbo_buf_);
        glBufferData(GL_TEXTURE_BUFFER,
                     pkt.aux_count * sizeof(AuxVec4),
                     pkt.aux_vec4,
                     GL_STREAM_DRAW);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_BUFFER, aux_tbo_tex_);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, aux_tbo_buf_);
    }

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, font_tex_);

    if (pkt.shot_count == 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    } else {
        render_shot_to_target(pkt, pkt.shots[0], scene_fbo_, scene_tex_);

        if (pkt.shot_count == 2 && pkt.transition.type != TransitionType::None) {
            render_shot_to_target(pkt, pkt.shots[1], shot_b_fbo_, shot_b_tex_);

            glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
            glUseProgram(trans_prog_);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, scene_tex_);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, shot_b_tex_);
            glUniform1i(trans_u_.uShotA, 0);
            glUniform1i(trans_u_.uShotB, 1);
            glUniform1i(trans_u_.uType, static_cast<int>(pkt.transition.type));
            glUniform1f(trans_u_.uProgress, pkt.transition.progress);
            glUniform1f(trans_u_.uAngle, pkt.transition.angle_rad);
            glUniform1f(trans_u_.uFeather, pkt.transition.feather);
            glUniform4f(trans_u_.uColor,
                        ((pkt.transition.color >>  0) & 0xFF) / 255.0f,
                        ((pkt.transition.color >>  8) & 0xFF) / 255.0f,
                        ((pkt.transition.color >> 16) & 0xFF) / 255.0f,
                        ((pkt.transition.color >> 24) & 0xFF) / 255.0f);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

            std::swap(scene_fbo_, ping_fbo_);
            std::swap(scene_tex_, ping_tex_);
        }

        if (pkt.has_caption_layer) {
            draw_layer_cmds(pkt, pkt.caption_layer, pkt.camera.xform, layer_fbo_);

            glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
            glUseProgram(blend_prog_);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, scene_tex_);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, layer_tex_);
            glUniform1i(blend_u_.uDst, 0);
            glUniform1i(blend_u_.uSrc, 1);
            glUniform1i(blend_u_.uBlendMode, static_cast<int>(pkt.caption_layer.blend));
            glUniform1i(blend_u_.uShadeMode, 0);
            glUniform1f(blend_u_.uOpacity, pkt.caption_layer.opacity);
            glUniform1f(blend_u_.uAlphaGain, 1.0f);
            glUniform1f(blend_u_.uDissolve, 1.0f);
            glUniform1f(blend_u_.uSwayPx, 0.0f);
            glUniform1f(blend_u_.uFlutterTime, 0.0f);
            glUniform1f(blend_u_.uOffsetX, 0.0f);
            glUniform2f(blend_u_.uResolution, float(width_), float(height_));
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

            std::swap(scene_fbo_, ping_fbo_);
            std::swap(scene_tex_, ping_tex_);
        }
    }

    if (pkt.has_hud_layer && pkt.hud_layer.cmd_count > 0) {
        draw_layer_cmds(pkt, pkt.hud_layer, pkt.camera.xform, layer_fbo_);

        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(blend_prog_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, scene_tex_);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, layer_tex_);
        glUniform1i(blend_u_.uDst, 0);
        glUniform1i(blend_u_.uSrc, 1);
        glUniform1i(blend_u_.uBlendMode, static_cast<int>(pkt.hud_layer.blend));
        glUniform1i(blend_u_.uShadeMode, 0);
        glUniform1f(blend_u_.uOpacity, pkt.hud_layer.opacity);
        glUniform1f(blend_u_.uAlphaGain, 1.0f);
        glUniform1f(blend_u_.uDissolve, 1.0f);
        glUniform1f(blend_u_.uSwayPx, 0.0f);
        glUniform1f(blend_u_.uFlutterTime, 0.0f);
        glUniform1f(blend_u_.uOffsetX, 0.0f);
        glUniform2f(blend_u_.uResolution, float(width_), float(height_));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        std::swap(scene_fbo_, ping_fbo_);
        std::swap(scene_tex_, ping_tex_);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool OpenGLRenderer::readback_rgba_pipelined(uint8_t* out_prev_top_down_rgba,
                                             bool start_current,
                                             bool read_previous) {
    if (width_ == 0 || height_ == 0) return false;
    const size_t bytes = static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4;
    const uint32_t cur_idx  = pbo_write_idx_ & 1u;
    const uint32_t prev_idx = cur_idx ^ 1u;

    if (start_current) {
        glViewport(0, 0, width_, height_);
        glBindVertexArray(empty_vao_);
        glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
        glUseProgram(post_prog_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, scene_tex_);
        glUniform1i(post_u_.uTex, 0);
        glUniform2f(post_u_.uResolution, float(width_), float(height_));
        glUniform1i(post_u_.uOp, 0);
        glUniform1i(post_u_.uFlipY, 1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[cur_idx]);
        glReadPixels(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_),
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }

    if (read_previous) {
        if (!out_prev_top_down_rgba) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[prev_idx]);
        const void* mapped = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
        if (mapped) {
            std::memcpy(out_prev_top_down_rgba, mapped, bytes);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        } else {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (start_current) {
        pbo_write_idx_ ^= 1u;
    }
    return true;
}

bool OpenGLRenderer::readback_rgba(uint8_t* out_top_down_rgba) {
    if (!out_top_down_rgba || width_ == 0 || height_ == 0) return false;
    glViewport(0, 0, width_, height_);
    glBindVertexArray(empty_vao_);
    glBindFramebuffer(GL_FRAMEBUFFER, ping_fbo_);
    glUseProgram(post_prog_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scene_tex_);
    glUniform1i(post_u_.uTex, 0);
    glUniform2f(post_u_.uResolution, float(width_), float(height_));
    glUniform1i(post_u_.uOp, 0);
    glUniform1i(post_u_.uFlipY, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_),
                 GL_RGBA, GL_UNSIGNED_BYTE, out_top_down_rgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void OpenGLRenderer::blit_to_screen(uint32_t window_w, uint32_t window_h) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, window_w, window_h);
    glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    float src_aspect = float(width_) / std::max(float(height_), 1.0f);
    float dst_aspect = float(window_w) / std::max(float(window_h), 1.0f);
    int vx = 0, vy = 0, vw = int(window_w), vh = int(window_h);
    if (dst_aspect > src_aspect) {
        vw = int(float(window_h) * src_aspect);
        vx = (int(window_w) - vw) / 2;
    } else {
        vh = int(float(window_w) / src_aspect);
        vy = (int(window_h) - vh) / 2;
    }
    glViewport(vx, vy, vw, vh);

    glBindVertexArray(empty_vao_);
    glUseProgram(post_prog_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scene_tex_);
    glUniform1i(post_u_.uTex, 0);
    glUniform2f(post_u_.uResolution, float(width_), float(height_));
    glUniform1i(post_u_.uOp, 0);
    glUniform1i(post_u_.uFlipY, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // namespace masl
