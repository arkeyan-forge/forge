// EGL and OpenGL ES 2 without a picture: every call is accepted, enough for the game to reach and pass its frames.
// shortcut: no drawing at all, the renderer replaces this file.
#include "gles.h"
#include "guest.h"
#include <atomic>
#include <cstdlib>

using namespace android;

namespace
{
    std::atomic<uint32_t> g_nextName{ 1 };
    std::atomic<uint64_t> g_draws, g_frames;

    void Generate(int32_t count, uint32_t* names)
    {
        for (int32_t i = 0; i < count; i++)
            names[i] = g_nextName++;
    }
}

namespace android
{
    uint64_t FrameCount() { return g_frames; }
}

// ---- EGL: one display, one configuration
ANDROID_IMPORT(eglGetDisplay, []() { return 1; })
ANDROID_IMPORT(eglInitialize, [](uint32_t, int32_t* major, int32_t* minor) {
    if (major != nullptr)
        *major = 1;
    if (minor != nullptr)
        *minor = 4;
    return 1;
})
ANDROID_IMPORT(eglChooseConfig, [](uint32_t, uint32_t, uint32_t* configurations, int32_t size, int32_t* count) {
    if (configurations != nullptr && size > 0)
        configurations[0] = 1;
    *count = 1;
    return 1;
})
ANDROID_IMPORT(eglGetConfigAttrib, [](uint32_t, uint32_t, uint32_t attribute, int32_t* value) {
    switch (attribute)
    {
    case 0x3020: *value = 32; break; // EGL_BUFFER_SIZE
    case 0x3021: // alpha, blue, green and red sizes
    case 0x3022:
    case 0x3023:
    case 0x3024: *value = 8; break;
    case 0x3025: *value = 24; break; // depth
    case 0x3026: *value = 8; break; // stencil
    case 0x302E: *value = 1; break; // EGL_NATIVE_VISUAL_ID: RGBA_8888
    default: *value = 0; break;
    }
    return 1;
})
ANDROID_IMPORT(eglCreateContext, []() { return 1; })
ANDROID_IMPORT(eglCreateWindowSurface, []() { return 1; })
ANDROID_IMPORT(eglMakeCurrent, []() { return 1; })
ANDROID_IMPORT(eglDestroyContext, []() { return 1; })
ANDROID_IMPORT(eglDestroySurface, []() { return 1; })
ANDROID_IMPORT(eglTerminate, []() { return 1; })
ANDROID_IMPORT(eglQueryContext, [](uint32_t, uint32_t, uint32_t attribute, int32_t* value) {
    *value = attribute == 0x3098 ? 2 : 0; // EGL_CONTEXT_CLIENT_VERSION
    return 1;
})
ANDROID_IMPORT(eglSwapBuffers, []() {
    const uint64_t frame = ++g_frames;
    if (frame <= 3 || frame % 600 == 0)
        Log("eglSwapBuffers: frame %llu, %llu draws", static_cast<unsigned long long>(frame),
            static_cast<unsigned long long>(g_draws.exchange(0)));
    return 1;
})

// ---- The calls that answer something
ANDROID_IMPORT(glGetString, [](uint32_t name) {
    static const uint32_t vendor = CopyString("Arkeyan"), version = CopyString("OpenGL ES 2.0"),
                          language = CopyString("OpenGL ES GLSL ES 1.00"),
                          extensions = CopyString("GL_OES_compressed_ETC1_RGB8_texture GL_EXT_texture_compression_dxt1 "
                                                  "GL_OES_depth24 GL_OES_packed_depth_stencil GL_OES_rgb8_rgba8 "
                                                  "GL_OES_texture_npot GL_OES_element_index_uint ");
    return name == 0x1F02 ? version : name == 0x8B8C ? language : name == 0x1F03 ? extensions : vendor;
})
ANDROID_IMPORT(glGetIntegerv, [](uint32_t name, int32_t* to) {
    switch (name)
    {
    case 0x0D33: // GL_MAX_TEXTURE_SIZE, the cube map's and the renderbuffer's
    case 0x851C:
    case 0x84E8: *to = 4096; break;
    case 0x8869: *to = 16; break; // GL_MAX_VERTEX_ATTRIBS
    case 0x8872: // the texture units: fragment, combined
    case 0x8B4D: *to = 8; break;
    case 0x8DFB: *to = 256; break; // GL_MAX_VERTEX_UNIFORM_VECTORS
    case 0x8DFD: *to = 224; break; // GL_MAX_FRAGMENT_UNIFORM_VECTORS
    case 0x8DFC: *to = 8; break; // GL_MAX_VARYING_VECTORS
    case 0x0D3A: to[0] = to[1] = 4096; break; // GL_MAX_VIEWPORT_DIMS
    default: *to = 0; break;
    }
})
ANDROID_IMPORT(glGetError, []() { return 0; })
ANDROID_IMPORT(glCheckFramebufferStatus, []() { return 0x8CD5; }) // complete
ANDROID_IMPORT(glCreateShader, []() { return g_nextName++; })
ANDROID_IMPORT(glCreateProgram, []() { return g_nextName++; })
ANDROID_IMPORT(glGetShaderiv, [](uint32_t, uint32_t name, int32_t* to) { *to = name == 0x8B81 ? 1 : 0; }) // compiled
ANDROID_IMPORT(glGetProgramiv,
    [](uint32_t, uint32_t name, int32_t* to) { *to = name == 0x8B82 || name == 0x8B83 ? 1 : 0; }) // linked, valid
ANDROID_IMPORT(glGenTextures, [](int32_t count, uint32_t* names) { Generate(count, names); })
ANDROID_IMPORT(glGenBuffers, [](int32_t count, uint32_t* names) { Generate(count, names); })
ANDROID_IMPORT(glGenFramebuffers, [](int32_t count, uint32_t* names) { Generate(count, names); })
ANDROID_IMPORT(glGenRenderbuffers, [](int32_t count, uint32_t* names) { Generate(count, names); })
ANDROID_IMPORT(glDrawArrays, []() { ++g_draws; })
ANDROID_IMPORT(glDrawElements, []() { ++g_draws; })
