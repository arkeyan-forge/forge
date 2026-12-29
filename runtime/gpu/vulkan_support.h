#pragma once

// What the translated shaders need from a Vulkan device, against what it enabled, and the driver's own messages when a
// pipeline fails. A driver that refuses the shaders' SPIR-V fails every pipeline with VK_ERROR_UNKNOWN and writes its
// reason only to the system's log (logcat on Android): these lines bring both into the game log. The checks are plain
// code, tested on every system (vulkan_support_test.cpp); the values come from gpu.cpp and draw.cpp.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <cstdio>
#include <unistd.h>
#endif

namespace vulkansupport
{
    // The device as the runtime got it: features enabled, update-after-bind limits (the heaps are update-after-bind).
    struct Device
    {
        uint32_t apiVersion = 0; // VkPhysicalDeviceProperties::apiVersion
        bool shaderInt64 = false;
        bool bufferDeviceAddress = false;
        bool descriptorIndexing = false;
        bool scalarBlockLayout = false;
        bool blockTextures = false; // BC1 to BC5 can be sampled; else they are decoded (block_textures.h)
        uint32_t maxStageSampledImages = 0; // maxPerStageDescriptorUpdateAfterBindSampledImages
        uint32_t maxSetSampledImages = 0;   // maxDescriptorSetUpdateAfterBindSampledImages
        uint32_t maxStageSamplers = 0;      // maxPerStageDescriptorUpdateAfterBindSamplers
        uint32_t maxSetSamplers = 0;        // maxDescriptorSetUpdateAfterBindSamplers
        uint32_t maxStageResources = 0;     // maxPerStageUpdateAfterBindResources
        uint32_t maxBoundSets = 0;
        uint32_t maxPushConstants = 0; // bytes
    };

    // The draw layout (gpu/draw.cpp): texture heaps, one sampler heap, push constants of device addresses.
    struct Needs
    {
        uint32_t textureSets = 0;
        uint32_t texturesPerSet = 0;
        uint32_t samplers = 0;
        uint32_t sets = 0;
        uint32_t pushConstants = 0; // bytes
    };

    inline const char* YesNo(bool value) { return value ? "yes" : "no"; }

    // "Vulkan 1.3.128: shaderInt64 yes, ...; per stage 49152 of N textures, ...; 4 of N sets, 24 of N push constant
    // bytes"
    inline std::string Line(const Device& d, const Needs& n)
    {
        const uint32_t textures = n.textureSets * n.texturesPerSet;
        return "Vulkan " + std::to_string(d.apiVersion >> 22) + "." + std::to_string((d.apiVersion >> 12) & 0x3FF) +
               "." + std::to_string(d.apiVersion & 0xFFF) + ": shaderInt64 " + YesNo(d.shaderInt64) +
               ", buffer device address " + YesNo(d.bufferDeviceAddress) + ", descriptor indexing " +
               YesNo(d.descriptorIndexing) + ", scalar block layout " + YesNo(d.scalarBlockLayout) + ", BC textures " +
               YesNo(d.blockTextures) + "; per stage " + std::to_string(textures) + " of " +
               std::to_string(d.maxStageSampledImages) + " textures, " + std::to_string(n.samplers) + " of " +
               std::to_string(d.maxStageSamplers) + " samplers, " + std::to_string(textures) + " of " +
               std::to_string(d.maxStageResources) + " resources; " + std::to_string(n.sets) + " of " +
               std::to_string(d.maxBoundSets) + " sets, " + std::to_string(n.pushConstants) + " of " +
               std::to_string(d.maxPushConstants) + " push constant bytes";
    }

    // What the shaders use and the device lacks: descriptor indexing and the heaps' sizes. They read their constants at
    // 32-bit offsets (gpu/constant_offsets.h), so shaderInt64 and buffer device addresses are only reported (Adreno has
    // no shaderInt64). Empty when nothing is missing.
    inline std::vector<std::string> Missing(const Device& d, const Needs& n)
    {
        std::vector<std::string> missing;
        auto limit = [&](uint32_t need, uint32_t has, const char* what) {
            if (need > has)
                missing.push_back(
                    std::to_string(need) + " " + what + " (the device allows " + std::to_string(has) + ")");
        };
        if (!d.descriptorIndexing)
            missing.emplace_back("descriptor indexing");
        const uint32_t textures = n.textureSets * n.texturesPerSet;
        limit(textures, d.maxStageSampledImages, "textures per stage");
        limit(n.texturesPerSet, d.maxSetSampledImages, "textures per set");
        limit(n.samplers, d.maxStageSamplers, "samplers per stage");
        limit(n.samplers, d.maxSetSamplers, "samplers per set");
        limit(textures, d.maxStageResources, "resources per stage");
        limit(n.sets, d.maxBoundSets, "descriptor sets");
        limit(n.pushConstants, d.maxPushConstants, "push constant bytes");
        return missing;
    }

    // The last `count` lines of logcat's output, without its "--------- beginning of" buffer headers.
    inline std::vector<std::string> Tail(const std::string& text, size_t count)
    {
        std::vector<std::string> lines;
        size_t begin = 0;
        while (begin < text.size())
        {
            size_t end = text.find('\n', begin);
            if (end == std::string::npos)
                end = text.size();
            std::string line = text.substr(begin, end - begin);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            if (!line.empty() && line.rfind("---------", 0) != 0)
                lines.push_back(std::move(line));
            begin = end + 1;
        }
        if (lines.size() > count)
            lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(count));
        return lines;
    }

#ifdef __ANDROID__
    // This process's warnings and errors in logcat (an app reads its own without a permission), where the Vulkan
    // driver explains a refused shader. Blocks for logcat's run: call once, off the render thread.
    inline std::vector<std::string> DriverMessages(size_t count)
    {
        const std::string command = "logcat -d -v brief --pid=" + std::to_string(getpid()) + " '*:W' 2>/dev/null";
        FILE* pipe = popen(command.c_str(), "r");
        if (pipe == nullptr)
            return {};
        std::string text;
        char buffer[4096];
        size_t read = 0;
        while ((read = fread(buffer, 1, sizeof(buffer), pipe)) > 0)
            text.append(buffer, read);
        pclose(pipe);
        return Tail(text, count);
    }
#endif
}
