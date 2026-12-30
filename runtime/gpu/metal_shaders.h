#pragma once

// The game's shaders on macOS: the shader cache holds their Metal text, which the system compiles, so a player needs no
// Xcode. The system keeps what it compiled, per application (its bundle identifier and its path), until macOS changes or
// the app moves; then the whole set takes from ten seconds to a minute again (docs/runtime/gpu/shaders.md, "Metal").
#include <cstddef>
#include <memory>

namespace plume
{
    struct RenderDevice;
    struct RenderShader;
}

namespace gpu
{
    // The groups of shaders compiled so far. {0, 0} on another system, and for a game without a shader cache.
    struct ShaderProgress
    {
        size_t done = 0;
        size_t total = 0;
        bool Ready() const { return done == total; }
    };
    ShaderProgress ShadersReady();

    // The program's --prepare-shaders: compiles them all without a window, writes "Progress <done> <total>" lines, and
    // returns the exit code. The install ends with it, and Arkeyan Launcher runs it after a macOS update.
    int PrepareShaders();

    namespace metalshaders
    {
        // Starts compiling them all on threads of its own, once per run.
        void Start(plume::RenderDevice& device);
        // The shader of the cache's entry `index`, compiling its group first if it has to; null when Metal refuses it.
        std::unique_ptr<plume::RenderShader> Create(plume::RenderDevice& device, size_t index);
    }
}
