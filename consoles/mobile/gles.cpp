// OpenGL ES 2: the game's calls go to the machine's driver. What needs care is what holds guest addresses, and what a
// desktop driver does not know.
#include "host/art/etc1.h"
#include "guest.h"
#include "host/log_problem.h"
#include "window.h"
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengles2.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace android;

// clang-format off
// Called with the guest's own arguments.
#define GL_FORWARDED(X) \
    X(glActiveTexture) X(glAttachShader) X(glBindAttribLocation) X(glBindRenderbuffer) \
    X(glBindTexture) X(glBlendEquation) X(glBlendEquationSeparate) X(glBlendFunc) X(glBlendFuncSeparate) X(glCheckFramebufferStatus) X(glClear) X(glClearColor) \
    X(glClearDepthf) X(glClearStencil) X(glColorMask) X(glCompileShader) X(glCopyTexSubImage2D) X(glCreateProgram) \
    X(glCreateShader) X(glCullFace) X(glDeleteBuffers) X(glDeleteProgram) \
    X(glDeleteRenderbuffers) X(glDeleteShader) X(glDeleteTextures) X(glDepthFunc) X(glDepthMask) X(glDepthRangef) \
    X(glDisable) X(glDisableVertexAttribArray) X(glDrawArrays) X(glEnable) X(glEnableVertexAttribArray) X(glFinish) \
    X(glFramebufferRenderbuffer) X(glFramebufferTexture2D) X(glFrontFace) X(glGenBuffers) X(glGenFramebuffers) \
    X(glGenRenderbuffers) X(glGenTextures) X(glGetActiveAttrib) X(glGetActiveUniform) X(glGetAttribLocation) \
    X(glGetError) X(glGetIntegerv) X(glGetProgramInfoLog) X(glGetProgramiv) X(glGetShaderInfoLog) X(glGetShaderiv) \
    X(glGetUniformLocation) X(glLinkProgram) X(glPixelStorei) X(glPolygonOffset) X(glReadPixels) \
    X(glRenderbufferStorage) X(glScissor) X(glStencilFunc) X(glStencilFuncSeparate) X(glStencilMask) X(glStencilOp) X(glStencilOpSeparate) \
    X(glTexParameteri) X(glTexSubImage2D) X(glUniform1i) \
    X(glUniform1fv) X(glUniform1iv) X(glUniform2fv) X(glUniform2iv) X(glUniform3fv) X(glUniform3iv) X(glUniform4fv) \
    X(glUniform4iv) X(glUniformMatrix2fv) X(glUniformMatrix3fv) X(glUniformMatrix4fv) X(glUseProgram) X(glViewport)
// Called by the functions below.
#define GL_WRAPPED(X) \
    X(glBindBuffer) X(glBindFramebuffer) X(glBufferData) X(glBufferSubData) X(glDeleteFramebuffers) \
    X(glDrawElements) X(glGetString) X(glShaderSource) X(glTexImage2D) X(glVertexAttribPointer)
// Never called by the game.
#define GL_OWN(X) X(glGetBooleanv) X(glGetFloatv)
// clang-format on

namespace
{
    namespace driver
    {
#define GL_DECLARE(name) decltype(&::name) name;
        GL_FORWARDED(GL_DECLARE)
        GL_WRAPPED(GL_DECLARE)
        GL_OWN(GL_DECLARE)
#undef GL_DECLARE
    }
    // ES 3, which the ES 2 headers do not have.
    using BlitFramebuffer = void(GL_APIENTRY*)(
        GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    BlitFramebuffer g_blitFramebuffer;
    GLuint g_picture; // the framebuffer the game takes for the screen's
    int g_pictureWidth, g_pictureHeight;
    bool g_desktop; // an OpenGL 4.1 core context rather than an ES one
    // The buffers bound: their "pointers" are offsets. The game has one context, used by one thread at a time.
    uint32_t g_arrayBuffer, g_elementBuffer;

    const void* Pointer(uint32_t buffer, uint32_t value)
    {
        return buffer != 0 ? reinterpret_cast<const void*>(uintptr_t(value)) : Host<const void>(value);
    }
}

namespace android
{
    void LoadGl(bool desktop)
    {
        g_desktop = desktop;
        std::string missing;
#define GL_LOAD(name)                                                                                                  \
    driver::name = reinterpret_cast<decltype(&::name)>(SDL_GL_GetProcAddress(#name));                                  \
    if (driver::name == nullptr)                                                                                       \
        missing += " " #name;
        GL_FORWARDED(GL_LOAD)
        GL_WRAPPED(GL_LOAD)
        GL_OWN(GL_LOAD)
#undef GL_LOAD
        g_blitFramebuffer = reinterpret_cast<BlitFramebuffer>(SDL_GL_GetProcAddress("glBlitFramebuffer"));
        if (g_blitFramebuffer == nullptr)
            missing += " glBlitFramebuffer";
        if (!missing.empty())
        {
            fprintf(stderr, "the graphics driver has no%s\n", missing.c_str());
            LogExit(1);
        }
        Log("%s, %s", reinterpret_cast<const char*>(driver::glGetString(GL_RENDERER)),
            reinterpret_cast<const char*>(driver::glGetString(GL_VERSION)));
        if (!desktop)
        {
            // Some Windows drivers give a window that encodes to sRGB, and ES does so unasked: the colours were pale.
            constexpr GLenum FramebufferSrgb = 0x8DB9; // EXT_sRGB_write_control
            driver::glDisable(FramebufferSrgb);
            driver::glGetError(); // a driver without the extension has no such window
            return;
        }
        // A core context draws nothing without a vertex array; ES has one by default.
        using GenVertexArrays = void(GL_APIENTRY*)(GLsizei, GLuint*);
        using BindVertexArray = void(GL_APIENTRY*)(GLuint);
        GLuint name = 0;
        reinterpret_cast<GenVertexArrays>(SDL_GL_GetProcAddress("glGenVertexArrays"))(1, &name);
        reinterpret_cast<BindVertexArray>(SDL_GL_GetProcAddress("glBindVertexArray"))(name);
    }

    void CreatePicture(int width, int height)
    {
        g_pictureWidth = width;
        g_pictureHeight = height;
        GLuint buffers[2];
        driver::glGenRenderbuffers(2, buffers);
        driver::glBindRenderbuffer(GL_RENDERBUFFER, buffers[0]);
        driver::glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, width, height);
        driver::glBindRenderbuffer(GL_RENDERBUFFER, buffers[1]);
        driver::glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, width, height);
        driver::glBindRenderbuffer(GL_RENDERBUFFER, 0);
        driver::glGenFramebuffers(1, &g_picture);
        driver::glBindFramebuffer(GL_FRAMEBUFFER, g_picture); // and the game starts with it
        driver::glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffers[0]);
        driver::glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
        driver::glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
        if (driver::glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            fprintf(stderr, "the graphics driver refuses a picture of %dx%d\n", width, height);
            LogExit(1);
        }
        driver::glViewport(0, 0, width, height);
        driver::glScissor(0, 0, width, height);
    }

    // An arrow, white with a dark edge, from rows of cleared pixels: the game's own drawing state stays as it is.
    static void DrawPointer(const Area& picture, int windowHeight, const PointerPlace& pointer)
    {
        constexpr int Rows = 18;
        const int unit = std::max(1, picture.height / 300);
        const int left = picture.x + int(pointer.x * float(picture.width));
        const int top = picture.y + int(pointer.y * float(picture.height));
        driver::glEnable(GL_SCISSOR_TEST);
        for (const int edge : { 1, 0 })
        {
            const float shade = edge != 0 ? 0.05f : 1.0f;
            driver::glClearColor(shade, shade, shade, 1);
            for (int row = 0; row < Rows; row++)
            {
                const int wide = row < 13 ? row + 1 : Rows - row;
                driver::glScissor(left - edge * unit, windowHeight - top - (row + 1 + edge) * unit,
                    (wide + 2 * edge) * unit, (1 + 2 * edge) * unit);
                driver::glClear(GL_COLOR_BUFFER_BIT);
            }
        }
    }

    void ShowPicture(int windowWidth, int windowHeight, const PointerPlace& pointer)
    {
        constexpr GLenum ReadFramebuffer = 0x8CA8, DrawFramebuffer = 0x8CA9;
        GLint bound = 0, scissor = 0, box[4];
        GLfloat clear[4];
        GLboolean mask[4];
        driver::glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
        driver::glGetIntegerv(GL_SCISSOR_TEST, &scissor);
        driver::glGetIntegerv(GL_SCISSOR_BOX, box);
        driver::glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
        driver::glGetBooleanv(GL_COLOR_WRITEMASK, mask);

        driver::glBindFramebuffer(ReadFramebuffer, g_picture);
        driver::glBindFramebuffer(DrawFramebuffer, 0);
        driver::glDisable(GL_SCISSOR_TEST);
        driver::glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        driver::glClearColor(0, 0, 0, 1);
        driver::glClear(GL_COLOR_BUFFER_BIT);
        const Area to = Fit(g_pictureWidth, g_pictureHeight, windowWidth, windowHeight);
        g_blitFramebuffer(0, 0, g_pictureWidth, g_pictureHeight, to.x, to.y, to.x + to.width, to.y + to.height,
            GL_COLOR_BUFFER_BIT, GL_LINEAR);
        if (pointer.x >= 0)
            DrawPointer(to, windowHeight, pointer);

        driver::glBindFramebuffer(GL_FRAMEBUFFER, GLuint(bound));
        (scissor != 0 ? driver::glEnable : driver::glDisable)(GL_SCISSOR_TEST);
        driver::glScissor(box[0], box[1], box[2], box[3]);
        driver::glColorMask(mask[0], mask[1], mask[2], mask[3]);
        driver::glClearColor(clear[0], clear[1], clear[2], clear[3]);
    }
}

#define GL_FORWARD(name)                                                                                               \
    ARM_FUNC(imp_##name) { Bridge(ctx, driver::name); }
GL_FORWARDED(GL_FORWARD)

ANDROID_IMPORT(glGetString, [](uint32_t name) {
    // The same answers on every machine: the game picks its textures and its code paths from them.
    static const uint32_t vendor = CopyString("Arkeyan"), version = CopyString("OpenGL ES 2.0"),
                          language = CopyString("OpenGL ES GLSL ES 1.00"),
                          extensions = CopyString("GL_OES_compressed_ETC1_RGB8_texture GL_OES_depth24 "
                                                  "GL_OES_packed_depth_stencil GL_OES_rgb8_rgba8 GL_OES_texture_npot ");
    switch (name)
    {
    case GL_VERSION: return version;
    case GL_SHADING_LANGUAGE_VERSION: return language;
    case GL_EXTENSIONS: return extensions;
    default: return vendor;
    }
})
ANDROID_IMPORT(glBindBuffer, [](uint32_t target, uint32_t buffer) {
    (target == GL_ELEMENT_ARRAY_BUFFER ? g_elementBuffer : g_arrayBuffer) = buffer;
    driver::glBindBuffer(target, buffer);
})
ANDROID_IMPORT(glBindFramebuffer, [](uint32_t target, uint32_t framebuffer) {
    driver::glBindFramebuffer(target, framebuffer != 0 ? framebuffer : g_picture);
})
ANDROID_IMPORT(glDeleteFramebuffers, [](int32_t count, const uint32_t* framebuffers) {
    driver::glDeleteFramebuffers(count, framebuffers);
    GLint bound = 0;
    driver::glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    if (bound == 0) // deleting the bound one binds the driver's 0
        driver::glBindFramebuffer(GL_FRAMEBUFFER, g_picture);
})
ANDROID_IMPORT(glBufferData, [](uint32_t target, uint32_t size, const void* data, uint32_t usage) {
    driver::glBufferData(target, GLsizeiptr(size), data, usage);
})
ANDROID_IMPORT(glBufferSubData, [](uint32_t target, uint32_t offset, uint32_t size, const void* data) {
    driver::glBufferSubData(target, GLintptr(offset), GLsizeiptr(size), data);
})
ANDROID_IMPORT(glDrawElements, [](uint32_t mode, int32_t count, uint32_t type, uint32_t indices) {
    driver::glDrawElements(mode, count, type, Pointer(g_elementBuffer, indices));
})
ANDROID_IMPORT(glVertexAttribPointer, [](uint32_t index, int32_t size, uint32_t type, uint32_t normalized,
                                          int32_t stride, uint32_t pointer) {
    driver::glVertexAttribPointer(index, size, type, GLboolean(normalized), stride, Pointer(g_arrayBuffer, pointer));
})
ANDROID_IMPORT(glShaderSource, [](uint32_t shader, int32_t count, const uint32_t* strings, const int32_t* lengths) {
    std::string text;
    for (int32_t i = 0; i < count; i++)
    {
        const std::string_view whole =
            Host<const char>(strings[i]); // a length may count the final 0, refused by drivers
        text += lengths != nullptr && lengths[i] >= 0 ? whole.substr(0, size_t(lengths[i])) : whole;
    }
    if (text.find("#version") == std::string::npos)
        text.insert(0, "#version 100\n"); // ES's default, not a desktop driver's
    const char* source = text.c_str();
    driver::glShaderSource(shader, 1, &source, nullptr);
})
ANDROID_IMPORT(glTexImage2D, [](uint32_t target, int32_t level, int32_t internalFormat, int32_t width, int32_t height,
                                 int32_t border, uint32_t format, uint32_t type, const void* pixels) {
    // A core context dropped the luminance formats: red and green channels, read back as the same four.
    constexpr GLenum Red = 0x1903, Green = 0x1904, Rg = 0x8227, R8 = 0x8229, Rg8 = 0x822B, Swizzle = 0x8E42;
    if (g_desktop && (format == GL_LUMINANCE || format == GL_LUMINANCE_ALPHA || format == GL_ALPHA))
    {
        const bool two = format == GL_LUMINANCE_ALPHA;
        const GLenum colour = format == GL_ALPHA ? GLenum(GL_ZERO) : Red;
        const GLenum alpha = format == GL_ALPHA ? Red : two ? Green : GLenum(GL_ONE);
        const GLenum bound = target == GL_TEXTURE_2D ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
        for (GLenum channel = 0; channel < 4; channel++)
            driver::glTexParameteri(bound, Swizzle + channel, GLint(channel < 3 ? colour : alpha));
        internalFormat = GLint(two ? Rg8 : R8);
        format = two ? Rg : Red;
    }
    driver::glTexImage2D(target, level, internalFormat, width, height, border, format, type, pixels);
})
// shortcut: ETC1 is decoded at loading, at eight times the memory, so that every driver shows the same; give a driver
// that knows it the blocks (ETC2's RGB8 reads them) if memory runs short.
ANDROID_IMPORT(glCompressedTexImage2D, [](uint32_t target, int32_t level, uint32_t format, uint32_t width,
                                           uint32_t height, int32_t, uint32_t size, const uint8_t* data) {
    std::vector<uint8_t> pixels;
    if (format == GL_ETC1_RGB8_OES && data != nullptr)
        pixels = art::DecodeEtc1(data, size, width, height);
    if (pixels.empty())
    {
        Log("a compressed texture is not read: format %X, %ux%u, %u bytes", format, width, height, size);
        return;
    }
    driver::glTexImage2D(
        target, level, GL_RGBA, GLsizei(width), GLsizei(height), 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
})
