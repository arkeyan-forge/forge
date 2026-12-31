// ARKEYAN_WIIU_CAPTURE=<folder>: the commands of one frame (ARKEYAN_WIIU_CAPTURE_FRAME=<n>, default 600) in frame.txt,
// and each target's picture when the frame stops drawing in it; with ARKEYAN_WIIU_CAPTURE_DRAWS=1, after every draw.
#include "host/env.h"
#include "wiiu/gx2/gx2.h"
#include "wiiu/gx2/state.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace wiiu::gx2
{
    namespace
    {
        struct Capture
        {
            std::string folder;
            uint64_t frame = 600;
            bool everyDraw = false;
            FILE* text = nullptr;
            HostTarget* last = nullptr;
            uint32_t picture = 0;
        };
        Capture& TheCapture()
        {
            static Capture& capture = *[] {
                auto* c = new Capture;
                if (const char* folder = arkeyanenv::Get("ARKEYAN_WIIU_CAPTURE"))
                    c->folder = folder;
                if (const char* frame = arkeyanenv::Get("ARKEYAN_WIIU_CAPTURE_FRAME"))
                    c->frame = strtoull(frame, nullptr, 10);
                c->everyDraw = arkeyanenv::Get("ARKEYAN_WIIU_CAPTURE_DRAWS") != nullptr;
                return c;
            }();
            return capture;
        }

        constexpr const char* Names[] = { "nop", "call list", "context", "setup context", "default state",
            "vertex uniforms", "pixel uniforms", "vertex uniform block", "pixel uniform block", "attribute buffer",
            "fetch shader", "vertex shader", "pixel shader", "vertex texture", "pixel texture", "vertex sampler",
            "pixel sampler", "colour buffer", "depth buffer", "viewport", "depth range", "scissor", "clip control",
            "alpha test", "blend", "colour control", "channel masks", "depth stencil", "stencil mask", "polygon",
            "polygon offset", "draw", "draw indexed", "clear colour", "clear depth", "copy to scan", "depth to texture",
            "copy surface", "copy rectangles", "invalidate", "sample clock" };
        static_assert(std::size(Names) == size_t(Op::Count));

        void Picture(Capture& c, HostTarget& target, const char* why)
        {
            gpu::Texture* texture = target.depth ? SampledCopy(target) : target.texture;
            std::vector<uint32_t> pixels;
            uint32_t width = 0, height = 0;
            if (texture == nullptr || !gpu::ReadbackTexture(texture, pixels, width, height, target.depth))
                return;
            char name[128];
            snprintf(name, sizeof(name), "/%04u_%08X_%ux%u%s.ppm", c.picture++, target.image, target.width,
                target.height, target.depth ? "_depth" : "");
            CaptureText("    -> %s (%s)\n", name + 1, why);
            FILE* file = fopen((c.folder + name).c_str(), "wb");
            if (file == nullptr)
                return;
            fprintf(file, "P6\n%u %u\n255\n", width, height);
            std::vector<uint8_t> rgb(size_t(width) * height * 3);
            for (size_t i = 0; i < size_t(width) * height; i++)
            {
                uint32_t pixel = pixels[i];
                if (target.depth)
                    pixel = uint32_t(std::clamp(std::bit_cast<float>(pixel), 0.0f, 1.0f) * 255.0f) * 0x010101u;
                for (uint32_t channel = 0; channel < 3; channel++)
                    rgb[i * 3 + channel] = uint8_t(pixel >> (channel * 8));
            }
            fwrite(rgb.data(), 1, rgb.size(), file); // NOLINT(bugprone-unused-return-value)
            fclose(file);
        }
    }

    bool CaptureActive()
    {
        const Capture& c = TheCapture();
        return !c.folder.empty() && FramesSwapped() == c.frame;
    }

    void CaptureText(const char* format, ...)
    {
        Capture& c = TheCapture();
        if (c.text == nullptr)
            c.text = fopen((c.folder + "/frame.txt").c_str(), "w");
        if (c.text == nullptr)
            return;
        va_list arguments;
        va_start(arguments, format);
        vfprintf(c.text, format, arguments);
        va_end(arguments);
    }

    void CaptureCommand(uint32_t header, const uint32_t* words)
    {
        const uint32_t count = WordsOf(header);
        CaptureText("%s %u:", Names[size_t(OpOf(header))], ExtraOf(header));
        const bool uniforms = OpOf(header) == Op::VertexUniforms || OpOf(header) == Op::PixelUniforms;
        for (uint32_t i = 0; i < count && i < 80; i++)
        {
            const uint32_t word = uniforms && i != 0 ? __builtin_bswap32(words[i]) : words[i];
            const float value = std::bit_cast<float>(word);
            if (std::abs(value) > 1e-6f && std::abs(value) < 1e9f)
                CaptureText(" %g", value);
            else
                CaptureText(" %X", word);
        }
        CaptureText("\n");
    }

    void CaptureTarget(HostTarget* target, bool draw)
    {
        if (!CaptureActive() || target == nullptr)
            return;
        Capture& c = TheCapture();
        if (c.last != nullptr && c.last != target && !c.everyDraw)
            Picture(c, *c.last, "done");
        c.last = target;
        if (c.everyDraw && draw)
            Picture(c, *target, "draw");
    }

    void CaptureFrameDone(uint64_t frame)
    {
        Capture& c = TheCapture();
        if (c.folder.empty() || frame != c.frame || c.text == nullptr)
            return;
        if (c.last != nullptr)
            Picture(c, *c.last, "last");
        fclose(c.text);
        c.text = nullptr;
        fprintf(stderr, "[wiiu] gx2: frame %llu captured in %s\n", (unsigned long long)c.frame, c.folder.c_str());
    }
}
