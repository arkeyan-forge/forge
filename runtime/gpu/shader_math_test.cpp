// The arithmetic of the translated shaders on this PC's graphics card, Direct3D 12 and Vulkan: 0 times a clamped 1 / 0
// is 0 (shaders/shader_math_test.hlsl). Passes where a backend has no device.
// usage: ArkeyanShaderMathTest
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <plume_render_interface.h>

#include "shaders/shader_math_test_spirv.h"
#ifdef _WIN32
#include "shaders/shader_math_test_dxil.h"
#endif

using namespace plume;

namespace plume
{
#ifdef _WIN32
    std::unique_ptr<RenderInterface> CreateD3D12Interface();
#endif
    std::unique_ptr<RenderInterface> CreateVulkanInterface();
}

namespace
{
    // The zero vector, its scale and where it is moved to, 5 away.
    constexpr float Input[8] = { 0, 0, 0, 3, 0, 3, 4, 0 };

    int Failures(const char* name, std::unique_ptr<RenderInterface> backend, const void* code, size_t size,
        RenderShaderFormat format)
    {
        std::unique_ptr<RenderDevice> device = backend != nullptr ? backend->createDevice() : nullptr;
        if (device == nullptr)
        {
            printf("%s: no device, nothing to check\n", name);
            return 0;
        }
        const auto queue = device->createCommandQueue(RenderCommandListType::DIRECT);
        const auto list = queue->createCommandList();
        const auto fence = device->createCommandFence();
        const auto shader = device->createShader(code, size, "main", format);
        RenderDescriptorSetBuilder setBuilder;
        setBuilder.begin();
        setBuilder.addByteAddressBuffer(0);
        setBuilder.addReadWriteByteAddressBuffer(1);
        setBuilder.end();
        const auto set = setBuilder.create(device.get());
        RenderPipelineLayoutBuilder layoutBuilder;
        layoutBuilder.begin();
        layoutBuilder.addDescriptorSet(setBuilder);
        layoutBuilder.end();
        const auto layout = layoutBuilder.create(device.get());
        const auto pipeline =
            device->createComputePipeline(RenderComputePipelineDesc(layout.get(), shader.get(), 1, 1, 1));

        const auto input =
            device->createBuffer(RenderBufferDesc::UploadBuffer(sizeof(Input), RenderBufferFlag::STORAGE));
        memcpy(input->map(), Input, sizeof(Input));
        input->unmap();
        const auto output = device->createBuffer(RenderBufferDesc::DefaultBuffer(
            sizeof(Input), RenderBufferFlag::STORAGE | RenderBufferFlag::UNORDERED_ACCESS));
        const auto readback = device->createBuffer(RenderBufferDesc::ReadbackBuffer(sizeof(Input)));
        set->setBuffer(0, input.get(), sizeof(Input));
        set->setBuffer(1, output.get(), sizeof(Input));

        list->begin();
        list->barriers(RenderBarrierStage::COMPUTE, RenderBufferBarrier(output.get(), RenderBufferAccess::WRITE));
        list->setComputePipelineLayout(layout.get());
        list->setPipeline(pipeline.get());
        list->setComputeDescriptorSet(set.get(), 0);
        list->dispatch(1, 1, 1);
        list->barriers(RenderBarrierStage::COPY, RenderBufferBarrier(output.get(), RenderBufferAccess::READ));
        list->copyBufferRegion(readback->at(0), output->at(0), sizeof(Input));
        list->end();
        queue->executeCommandLists(list.get(), fence.get());
        queue->waitForCommandFence(fence.get());

        const float result = *static_cast<const float*>(readback->map());
        readback->unmap();
        const bool ok = std::fabs(result - 5) < 1e-4f;
        printf("%s %s on %s: %g\n", ok ? "ok" : "FAIL", name, device->getDescription().name.c_str(), result);
        return ok ? 0 : 1;
    }
}

int main()
{
    // On Linux plume asks SDL for Vulkan's extensions, and SDL crashes without a video driver.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        printf("FAIL SDL: %s\n", SDL_GetError());
        return 1;
    }
    int failures = Failures("Vulkan", CreateVulkanInterface(), g_shaderMathTestSpirv, sizeof(g_shaderMathTestSpirv),
        RenderShaderFormat::SPIRV);
#ifdef _WIN32
    failures += Failures("Direct3D 12", CreateD3D12Interface(), g_shaderMathTestDxil, sizeof(g_shaderMathTestDxil),
        RenderShaderFormat::DXIL);
#endif
    return failures == 0 ? 0 : 1;
}
