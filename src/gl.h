// OpenGL 4.1 core: libepoxy on Linux, the system framework on macOS, a small loader on Windows.
#pragma once
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
inline void loadGl() {}
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#define OSCI_GL(X) \
    X(ACTIVETEXTURE, ActiveTexture) X(ATTACHSHADER, AttachShader) X(BINDBUFFER, BindBuffer) \
    X(BINDFRAMEBUFFER, BindFramebuffer) X(BINDVERTEXARRAY, BindVertexArray) X(BLENDCOLOR, BlendColor) \
    X(BUFFERDATA, BufferData) X(BUFFERSUBDATA, BufferSubData) X(CLEARBUFFERFV, ClearBufferfv) X(COMPILESHADER, CompileShader) \
    X(CREATEPROGRAM, CreateProgram) X(CREATESHADER, CreateShader) X(DELETEBUFFERS, DeleteBuffers) \
    X(DELETEFRAMEBUFFERS, DeleteFramebuffers) X(DELETESHADER, DeleteShader) \
    X(DRAWARRAYSINSTANCED, DrawArraysInstanced) X(DRAWBUFFERS, DrawBuffers) \
    X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray) X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) \
    X(GENERATEMIPMAP, GenerateMipmap) X(GENBUFFERS, GenBuffers) X(GENFRAMEBUFFERS, GenFramebuffers) X(GENVERTEXARRAYS, GenVertexArrays) X(DELETEVERTEXARRAYS, DeleteVertexArrays) \
    X(GETPROGRAMINFOLOG, GetProgramInfoLog) X(GETPROGRAMIV, GetProgramiv) X(GETSHADERINFOLOG, GetShaderInfoLog) \
    X(GETSHADERIV, GetShaderiv) X(GETUNIFORMLOCATION, GetUniformLocation) X(LINKPROGRAM, LinkProgram) \
    X(MAPBUFFERRANGE, MapBufferRange) X(SHADERSOURCE, ShaderSource) X(UNIFORM1F, Uniform1f) \
    X(UNIFORM1I, Uniform1i) X(UNIFORM2F, Uniform2f) X(UNIFORM2I, Uniform2i) X(UNIFORM3F, Uniform3f) X(UNIFORM3FV, Uniform3fv) \
    X(UNIFORM4F, Uniform4f) X(UNIFORMMATRIX2FV, UniformMatrix2fv) X(UNMAPBUFFER, UnmapBuffer) \
    X(USEPROGRAM, UseProgram) X(VERTEXATTRIBDIVISOR, VertexAttribDivisor) X(VERTEXATTRIBPOINTER, VertexAttribPointer)
#define X(T, N) extern PFNGL##T##PROC gl##N;
OSCI_GL(X)
#undef X
void loadGl();  // needs a current context; throws if something is missing
#else
#include <epoxy/gl.h>
inline void loadGl() {}
#endif

// glTexStorage2D with one level, which 4.1 lacks.
inline void texStorage(GLenum format, int w, int h) {
    const bool one = format == GL_R32F;
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(format), w, h, 0, one ? GL_RED : GL_RGBA,
                 format == GL_RGBA8 ? GL_UNSIGNED_BYTE : GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
}
