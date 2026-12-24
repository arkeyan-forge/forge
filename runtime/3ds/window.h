#pragma once

// The window of the 3DS host: the top screen above the bottom one, the pad, the keyboard and the mouse as the touch
// screen, and the 60 Hz tick of the host's services (docs/runtime/3ds/services.md).
#include "host.h"
#include "pica/gpu.h"
#include <chrono>

namespace ctr
{
    // The GPU's engines run by the PICA renderer, on guest memory.
    class PicaEngines : public GpuEngines
    {
    public:
        explicit PicaEngines(uint8_t* base);
        void RunCommandList(uint32_t address, uint32_t size, const uint8_t* data) override;
        void MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control) override;
        void DisplayTransfer(
            uint32_t input, uint32_t output, uint32_t inputSize, uint32_t outputSize, uint32_t flags) override;
        void TextureCopy(uint32_t input, uint32_t output, uint32_t size, uint32_t inputLine, uint32_t outputLine,
            uint32_t flags) override;
        // The screen's picture, upright, width x height RGBA words; false when its framebuffer is not in memory.
        bool Picture(const Screen& screen, int width, int height, uint32_t* rgba);

    private:
        std::mutex m_lock;
        pica::Gpu m_gpu;
    };

    // Runs the window until `end`, ticking the host at each vertical blank; false when no window could be made.
    bool RunWindow(Host& host, PicaEngines& gpu, std::chrono::steady_clock::time_point end);
}
