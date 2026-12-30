#include "gpu/metal_shaders.h"

#if defined(ARKEYAN_METAL) && defined(ARKEYAN_SHADER_CACHE)
#include "gpu/shader_cache.h"
#include "gpu/shader_group.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <zstd.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function" // two helpers of plume's header
#include <plume_metal.h>
#pragma clang diagnostic pop

namespace plume
{
    extern std::unique_ptr<RenderInterface> CreateMetalInterface();
}

namespace
{
    constexpr size_t GroupSize = 40;

    // Never freed: a compile may still run while the program exits.
    struct Shaders
    {
        MTL::Device* device = nullptr;
        std::string text;                     // shader_cache.h; released once everything is compiled
        std::vector<MTL::Library*> libraries; // by entry; null: Metal refuses the shader
        std::vector<std::once_flag> groups;
        std::atomic<size_t> done = 0;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    };
    std::atomic<Shaders*> g_shaders = nullptr;

    Shaders& Open(plume::RenderDevice& device)
    {
        static Shaders* const shaders = [&] {
            auto* opened = new Shaders;
            opened->device = static_cast<plume::MetalDevice&>(device).mtl->retain();
            opened->text.resize(g_mslCacheDecompressedSize);
            if (ZSTD_isError(ZSTD_decompress(
                    opened->text.data(), opened->text.size(), g_compressedMslCache, g_mslCacheCompressedSize)))
            {
                fprintf(stderr, "[gpu] the shader cache does not decompress\n");
                opened->text.assign(g_mslCacheDecompressedSize, ' ');
            }
            opened->libraries.resize(g_shaderCacheEntryCount);
            opened->groups = std::vector<std::once_flag>((g_shaderCacheEntryCount + GroupSize - 1) / GroupSize);
            g_shaders = opened;
            return opened;
        }();
        return *shaders;
    }

    // One library for these entries. A shader Metal refuses fails its whole group: halved until it is alone.
    void Compile(Shaders& shaders, size_t first, size_t count)
    {
        NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
        const std::string_view text = shaders.text;
        std::vector<gpu::shadergroup::Shader> group;
        for (size_t i = first; i < first + count; i++)
        {
            const ShaderCacheEntry& entry = g_shaderCacheEntries[i];
            group.push_back({ entry.hash, text.substr(entry.mslOffset, entry.mslSize) });
        }
        const std::string source = gpu::shadergroup::Join(text.substr(0, g_shaderCacheEntries[0].mslOffset), group);
        MTL::CompileOptions* options = MTL::CompileOptions::alloc()->init();
        options->setMathMode(MTL::MathModeRelaxed);
        options->setPreserveInvariance(true);
        NS::Error* error = nullptr;
        MTL::Library* library =
            shaders.device->newLibrary(NS::String::string(source.c_str(), NS::UTF8StringEncoding), options, &error);
        options->release();
        if (library == nullptr && count == 1)
        {
            const std::string reason =
                error != nullptr ? error->localizedDescription()->utf8String() : "no reason given";
            fprintf(stderr, "[gpu] shader %016llX (%s) refused by Metal: %s\n",
                static_cast<unsigned long long>(g_shaderCacheEntries[first].hash), g_shaderCacheEntries[first].filename,
                reason.c_str());
        }
        pool->release();
        if (library != nullptr)
            std::fill_n(shaders.libraries.begin() + std::ptrdiff_t(first), count, library);
        else if (count > 1)
        {
            Compile(shaders, first, count / 2);
            Compile(shaders, first + count / 2, count - count / 2);
        }
    }

    void Prepare(Shaders& shaders, size_t group)
    {
        std::call_once(shaders.groups[group], [&] {
            const size_t first = group * GroupSize;
            Compile(shaders, first, std::min(GroupSize, shaders.libraries.size() - first));
            const size_t total = shaders.groups.size();
            if (++shaders.done != total)
                return;
            shaders.text = std::string();
            const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - shaders.start;
            fprintf(stderr, "[gpu] shaders: %zu ready in %zu libraries after %.0f ms\n", shaders.libraries.size(),
                total, time.count());
        });
    }
}

void gpu::metalshaders::Start(plume::RenderDevice& device)
{
    static std::once_flag once;
    std::call_once(once, [&] {
        Shaders& shaders = Open(device);
        static std::atomic<size_t> next = 0;
        const size_t threads =
            std::min<size_t>(std::max(std::thread::hardware_concurrency(), 1u), shaders.groups.size());
        for (size_t i = 0; i < threads; i++)
            std::thread([&shaders] {
                for (size_t group; (group = next++) < shaders.groups.size();)
                    Prepare(shaders, group);
            }).detach();
    });
}

std::unique_ptr<plume::RenderShader> gpu::metalshaders::Create(plume::RenderDevice& device, size_t index)
{
    Shaders& shaders = Open(device);
    Prepare(shaders, index / GroupSize);
    MTL::Library* const library = shaders.libraries[index];
    if (library == nullptr)
        return nullptr;
    const std::string name = shadergroup::Namespace(g_shaderCacheEntries[index].hash) + "::shaderMain";
    return std::make_unique<plume::MetalShader>(library, name.c_str());
}

gpu::ShaderProgress gpu::ShadersReady()
{
    const Shaders* const shaders = g_shaders;
    return shaders == nullptr ? ShaderProgress{} : ShaderProgress{ shaders->done, shaders->groups.size() };
}

int gpu::PrepareShaders()
{
    const std::unique_ptr<plume::RenderInterface> interface = plume::CreateMetalInterface();
    const std::unique_ptr<plume::RenderDevice> device = interface != nullptr ? interface->createDevice() : nullptr;
    if (device == nullptr)
    {
        fprintf(stderr, "[gpu] no Metal device\n");
        return 1;
    }
    metalshaders::Start(*device);
    for (size_t shown = SIZE_MAX;;)
    {
        const ShaderProgress progress = ShadersReady();
        if (progress.done != shown)
        {
            shown = progress.done;
            printf("Progress %zu %zu\n", progress.done, progress.total);
            fflush(stdout);
        }
        if (progress.Ready())
            return 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
#else
gpu::ShaderProgress gpu::ShadersReady() { return {}; }

int gpu::PrepareShaders() { return 0; }
#endif
