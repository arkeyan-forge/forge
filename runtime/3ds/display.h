#pragma once

// The two screens in the window, 60 times a second: the console's vertical blank, then the pictures its framebuffers
// hold, with the finger the right stick moves (docs/runtime/3ds/screens.md).
#include "host.h"
#include "pica/gpu.h"
#include "pica/host_renderer.h"
#include "screens.h"

struct SDL_Window;

namespace ctr
{
    // The GPU's engines, on the host's GPU. One thread at a time: the GPU service's.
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
        void MemoryWritten(uint32_t start, uint32_t end) override;

        pica::HostRenderer renderer;
        pica::Gpu gpu;
    };

    namespace display
    {
        struct Options
        {
            screens::Options screens;
            uint32_t scale = 1; // [video] resolution_scale: 720 lines at 1
            bool wide = true;   // [video] aspect: the top screen's view as wide as the window
        };
        // Starts the thread that blanks and presents. Main thread, once the window and its GPU output are made.
        void Start(Host& host, PicaEngines& engines, SDL_Window* window, const Options& options);
        // The main thread's place in the frame: returns shortly before the next vertical blank, which reads the inputs.
        void WaitForInputs();
        // The pad and its scripts (host/input.h) as the console's inputs. Main thread, right before the blank.
        void UpdateInputs();
        // A finger or the mouse on the bottom screen, 0 to 1.
        void Touch(bool down, float x, float y);
        screens::View CurrentView();
        uint64_t FramesSwapped(); // the pictures the game gave the top screen
    }
}
