#pragma once

// What the 3DS host's services share with its window: the game's file, its save data, the screens the GPU service
// shows, the inputs the window reads, and the 60 Hz tick (docs/runtime/3ds/services.md).
#include "save_data.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

class PortalBackend;

namespace disc
{
    class CtrTitle;
}

namespace ctr
{
    struct Screen
    {
        uint32_t address = 0; // the framebuffer's virtual address
        uint32_t format = 0;  // the LCD's pixel format (0 RGBA8, 1 RGB8, 2 RGB565, 3 RGB5A1, 4 RGBA4)
        uint32_t stride = 0;  // bytes between two of its 240-pixel columns
    };

    // The pad's buttons, as the input service gives them.
    enum : uint32_t
    {
        ButtonA = 1u << 0,
        ButtonB = 1u << 1,
        ButtonSelect = 1u << 2,
        ButtonStart = 1u << 3,
        ButtonRight = 1u << 4,
        ButtonLeft = 1u << 5,
        ButtonUp = 1u << 6,
        ButtonDown = 1u << 7,
        ButtonR = 1u << 8,
        ButtonL = 1u << 9,
        ButtonX = 1u << 10,
        ButtonY = 1u << 11,
    };

    // The GPU's engines as the GPU service drives them (3ds/pica), physical addresses throughout.
    class GpuEngines
    {
    public:
        virtual ~GpuEngines() = default;
        // data: the list as the program queued it, or nullptr to read it at address.
        virtual void RunCommandList(uint32_t address, uint32_t size, const uint8_t* data) = 0;
        virtual void MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control) = 0;
        virtual void DisplayTransfer(
            uint32_t input, uint32_t output, uint32_t inputSize, uint32_t outputSize, uint32_t flags) = 0;
        virtual void TextureCopy(uint32_t input, uint32_t output, uint32_t size, uint32_t inputLine,
            uint32_t outputLine, uint32_t flags) = 0;
        // Something else wrote there: the program's own DMA.
        virtual void MemoryWritten(uint32_t start, uint32_t end) = 0;
    };

    class Host
    {
    public:
        GpuEngines* gpu = nullptr; // nullptr: nothing is drawn
        const disc::CtrTitle* title = nullptr;
        SaveData save;
        std::atomic<int> writingSaves{ 0 }; // threads that commit it now: the process must not end
        uint32_t language = 1;  // the console's: Japanese, English, French, German, Italian, Spanish...
        std::atomic<PortalBackend*> portal{ nullptr }; // the portal the IR link reaches; nullptr: none
        std::atomic<bool> portalAsked{ false }; // the program talks to the portal and no figure stands on it

        std::mutex screensLock;
        Screen top, bottom;

        std::atomic<uint32_t> buttons{ 0 };
        std::atomic<int32_t> circleX{ 0 }, circleY{ 0 }; // -156 to 156
        std::atomic<bool> touching{ false };
        std::atomic<uint32_t> touchX{ 0 }, touchY{ 0 }; // on the bottom screen, 320 x 240

        // What runs at each vertical blank, 60 times a second, on the host's own thread.
        void OnVBlank(std::function<void()> work)
        {
            std::lock_guard lock(m_vblankLock);
            m_vblank.push_back(std::move(work));
        }
        void VBlank()
        {
            std::lock_guard lock(m_vblankLock);
            for (const auto& work : m_vblank)
                work();
        }

    private:
        std::mutex m_vblankLock;
        std::vector<std::function<void()>> m_vblank;
    };
}
