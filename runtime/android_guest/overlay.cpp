// The Toy Box over the game's picture. It draws on the CPU into one image and hands it to the Xbox host's renderer
// (gpu/gpu.h); these are the few of that renderer's functions it calls, over the window's OpenGL.
#include "gpu/gpu.h"
#include "guest.h"
#include "window.h"
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengles2.h>
#include <cstdio>
#include <cstring>
#include <mutex>

struct gpu::Texture
{
    int width, height;
    std::vector<uint8_t> pixels; // RGBA, straight alpha
};

namespace
{
    std::mutex g_mutex; // the image: made on the main thread, drawn on the game's
    const gpu::Texture* g_shown;
    uint64_t g_version; // of what g_shown holds

    // A context of its own on the same window: the game's keeps its state, which nobody then saves and restores.
    SDL_GLContext g_context;

    namespace gl
    {
        // clang-format off
#define OVERLAY_GL(X) \
    X(glAttachShader) X(glBindAttribLocation) X(glBindBuffer) X(glBindTexture) X(glBlendFunc) X(glBufferData) \
    X(glCompileShader) X(glCreateProgram) X(glCreateShader) X(glDisable) X(glDrawArrays) X(glEnable) X(glEnableVertexAttribArray) \
    X(glGenBuffers) X(glGenTextures) X(glGetProgramiv) X(glLinkProgram) X(glShaderSource) X(glTexImage2D) \
    X(glTexParameteri) X(glUseProgram) X(glVertexAttribPointer) X(glViewport)
        // clang-format on
#define OVERLAY_DECLARE(name) decltype(&::name) name;
        OVERLAY_GL(OVERLAY_DECLARE)
#undef OVERLAY_DECLARE
    }

    GLuint Shader(GLenum kind, const char* source)
    {
        const GLuint shader = gl::glCreateShader(kind);
        gl::glShaderSource(shader, 1, &source, nullptr);
        gl::glCompileShader(shader);
        return shader;
    }

    // With the context current, once: one rectangle, one texture, blended.
    bool Prepare(bool desktop)
    {
#define OVERLAY_LOAD(name)                                                                                             \
    gl::name = reinterpret_cast<decltype(&::name)>(SDL_GL_GetProcAddress(#name));                                      \
    if (gl::name == nullptr)                                                                                           \
        return false;
        OVERLAY_GL(OVERLAY_LOAD)
#undef OVERLAY_LOAD
        if (!desktop)
        {
            constexpr GLenum FramebufferSrgb = 0x8DB9; // as gles.cpp's LoadGl: some Windows drivers encode to sRGB
            gl::glDisable(FramebufferSrgb);
        }
        else
        {
            // A core context draws nothing without a vertex array; ES has one by default.
            using GenVertexArrays = void(GL_APIENTRY*)(GLsizei, GLuint*);
            using BindVertexArray = void(GL_APIENTRY*)(GLuint);
            GLuint name = 0;
            reinterpret_cast<GenVertexArrays>(SDL_GL_GetProcAddress("glGenVertexArrays"))(1, &name);
            reinterpret_cast<BindVertexArray>(SDL_GL_GetProcAddress("glBindVertexArray"))(name);
        }
        const GLuint program = gl::glCreateProgram();
        gl::glAttachShader(
            program, Shader(GL_VERTEX_SHADER,
                         "#version 100\nattribute vec2 at; varying vec2 uv;\n"
                         "void main() { uv = at; gl_Position = vec4(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0, 0.0, 1.0); }"));
        gl::glAttachShader(
            program, Shader(GL_FRAGMENT_SHADER,
                         "#version 100\nprecision mediump float; varying vec2 uv; uniform sampler2D image;\n"
                         "void main() { gl_FragColor = texture2D(image, uv); }"));
        gl::glBindAttribLocation(program, 0, "at");
        gl::glLinkProgram(program);
        GLint linked = 0;
        gl::glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked == 0)
            return false;
        gl::glUseProgram(program);
        GLuint name = 0;
        gl::glGenBuffers(1, &name);
        gl::glBindBuffer(GL_ARRAY_BUFFER, name);
        constexpr GLfloat Corners[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
        gl::glBufferData(GL_ARRAY_BUFFER, sizeof(Corners), Corners, GL_STATIC_DRAW);
        gl::glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        gl::glEnableVertexAttribArray(0);
        gl::glGenTextures(1, &name);
        gl::glBindTexture(GL_TEXTURE_2D, name);
        for (const GLenum filter : { GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER })
            gl::glTexParameteri(GL_TEXTURE_2D, filter, GL_LINEAR);
        for (const GLenum wrap : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T })
            gl::glTexParameteri(GL_TEXTURE_2D, wrap, GL_CLAMP_TO_EDGE);
        gl::glEnable(GL_BLEND);
        gl::glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        return true;
    }
}

namespace android
{
    void CreateOverlay(SDL_Window* window, SDL_GLContext game, bool desktop)
    {
        g_context = SDL_GL_CreateContext(window); // and makes it current
        if (g_context == nullptr || !Prepare(desktop))
        {
            Log("no Toy Box over the game: %s",
                g_context == nullptr ? SDL_GetError() : "the graphics driver refuses it");
            if (g_context != nullptr)
                SDL_GL_DestroyContext(g_context);
            g_context = nullptr;
        }
        SDL_GL_MakeCurrent(window, game);
    }

    void DrawOverlay(SDL_Window* window, SDL_GLContext game, int windowWidth, int windowHeight)
    {
        static uint64_t uploaded = 0;
        std::lock_guard lock(g_mutex);
        if (g_shown == nullptr || g_context == nullptr || !SDL_GL_MakeCurrent(window, g_context))
            return;
        if (uploaded != g_version)
        {
            gl::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g_shown->width, g_shown->height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                g_shown->pixels.data());
            uploaded = g_version;
        }
        const Area to = Fit(g_shown->width, g_shown->height, windowWidth, windowHeight);
        gl::glViewport(to.x, to.y, to.width, to.height);
        gl::glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        SDL_GL_MakeCurrent(window, game);
    }
}

gpu::Texture* gpu::CreateTexture(const TextureDesc& desc)
{
    return new Texture{ int(desc.width), int(desc.height), std::vector<uint8_t>(size_t(desc.width) * desc.height * 4) };
}
void gpu::DestroyTexture(Texture* texture)
{
    std::lock_guard lock(g_mutex);
    if (g_shown == texture)
        g_shown = nullptr;
    delete texture;
}
void gpu::UploadTexture(Texture* texture, const void* data, uint32_t rowPitch, uint32_t, uint32_t)
{
    std::lock_guard lock(g_mutex);
    const size_t row = size_t(texture->width) * 4;
    for (int y = 0; y < texture->height; y++)
        memcpy(&texture->pixels[y * row], static_cast<const uint8_t*>(data) + size_t(y) * rowPitch, row);
    g_version++;
}
void gpu::SetOverlay(const Texture* overlay)
{
    std::lock_guard lock(g_mutex);
    g_version += overlay != g_shown ? 1 : 0;
    g_shown = overlay;
}
void gpu::Present(const Texture*) {}
void gpu::RequestPicture(std::function<void(std::vector<uint32_t>, uint32_t, uint32_t)>) {} // the game draws itself
bool gpu::ReadbackOutput(std::vector<uint32_t>&, uint32_t&, uint32_t&) { return false; }
uint64_t gpu::FramesPresented() { return android::FrameCount(); }
const char* gpu::BackendName() { return "OpenGL"; }
