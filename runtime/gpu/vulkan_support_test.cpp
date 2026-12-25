// ArkeyanVulkanSupportTest: the log's Vulkan support line, what a device lacks for the translated shaders, and the
// driver's messages kept from logcat.
#include "gpu/vulkan_support.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL %s\n", what);
            g_failures++;
        }
    }

    vulkansupport::Device Capable()
    {
        return { .apiVersion = (1u << 22) | (3u << 12) | 128u,
            .shaderInt64 = true,
            .bufferDeviceAddress = true,
            .descriptorIndexing = true,
            .scalarBlockLayout = true,
            .blockTextures = true,
            .maxStageSampledImages = 1048576,
            .maxSetSampledImages = 1048576,
            .maxStageSamplers = 1048576,
            .maxSetSamplers = 1048576,
            .maxStageResources = 1048576,
            .maxBoundSets = 32,
            .maxPushConstants = 256 };
    }

    const vulkansupport::Needs g_needs{
        .textureSets = 3, .texturesPerSet = 16384, .samplers = 1024, .sets = 4, .pushConstants = 24
    };
}

int main()
{
    using vulkansupport::Missing;

    vulkansupport::Device device = Capable();
    Expect(Missing(device, g_needs).empty(), "a capable device lacks nothing");
    Expect(vulkansupport::Line(device, g_needs) ==
               "Vulkan 1.3.128: shaderInt64 yes, buffer device address yes, descriptor indexing yes, scalar block "
               "layout yes, BC textures yes; per stage 49152 of 1048576 textures, 1024 of 1048576 samplers, 49152 of "
               "1048576 "
               "resources; 4 of 32 sets, 24 of 256 push constant bytes",
        "support line");

    device.shaderInt64 = false;
    device.bufferDeviceAddress = false;
    std::vector<std::string> missing = Missing(device, g_needs);
    Expect(missing.empty(), "no shaderInt64 and no device addresses: the shaders read constants at 32-bit offsets");

    device = Capable();
    device.scalarBlockLayout = false;
    Expect(Missing(device, g_needs).empty(), "scalar block layout is reported, not required");

    device = Capable();
    device.blockTextures = false;
    Expect(vulkansupport::Line(device, g_needs).find(", BC textures no;") != std::string::npos &&
               Missing(device, g_needs).empty(),
        "no BC textures: reported, not required (they are decoded)");

    device = Capable();
    device.maxStageSampledImages = 32768;
    device.maxSetSampledImages = 8192;
    device.maxStageResources = 32768;
    missing = Missing(device, g_needs);
    Expect(missing.size() == 3 && missing[0] == "49152 textures per stage (the device allows 32768)" &&
               missing[1] == "16384 textures per set (the device allows 8192)" &&
               missing[2] == "49152 resources per stage (the device allows 32768)",
        "texture heap limits");

    device = Capable();
    device.maxStageSamplers = 512;
    device.maxBoundSets = 4;
    device.maxPushConstants = 16;
    device.descriptorIndexing = false;
    missing = Missing(device, g_needs);
    Expect(missing.size() == 3 && missing[0] == "descriptor indexing" &&
               missing[1] == "1024 samplers per stage (the device allows 512)" &&
               missing[2] == "24 push constant bytes (the device allows 16)",
        "sampler heap, sets and push constants");

    using vulkansupport::Tail;
    Expect(Tail("", 5).empty(), "no logcat output");
    Expect(Tail("--------- beginning of main\r\nW/Adreno-GSL( 812): a\n\nE/AdrenoVK-0( 812): b\n", 5) ==
               std::vector<std::string>{ "W/Adreno-GSL( 812): a", "E/AdrenoVK-0( 812): b" },
        "logcat's buffer headers and empty lines dropped, carriage returns trimmed");
    Expect(Tail("1\n2\n3\n4", 2) == std::vector<std::string>{ "3", "4" }, "only the last lines");

    if (g_failures == 0)
        printf("ArkeyanVulkanSupportTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
