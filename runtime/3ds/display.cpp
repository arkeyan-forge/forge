#include "display.h"
#include "gpu/draw.h"
#include "gpu/frame_stats.h"
#include "gpu/gpu.h"
#include "host/console_input.h"
#include "host/display.h"
#include "host/input.h"
#include "host/pause.h"
#include "host/second_screen.h"
#include "kernel.h"
#include "platform/platform.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace ctr
{
    namespace
    {
        pica::Memory GuestMemory(uint8_t* base)
        {
            return [base](uint32_t physical, size_t size) -> uint8_t* {
                const uint32_t address = VirtualOf(physical);
                if (address == 0 || size == 0 || VirtualOf(uint32_t(physical + size - 1)) != address + size - 1)
                    return nullptr;
                return base + address;
            };
        }
    }

    PicaEngines::PicaEngines(uint8_t* base) : renderer(GuestMemory(base)), gpu(GuestMemory(base), &renderer) {}
    void PicaEngines::RunCommandList(uint32_t address, uint32_t size, const uint8_t* data)
    {
        gpu.RunCommandList(address, size, data);
    }
    void PicaEngines::MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control)
    {
        gpu.MemoryFill(start, end, value, control);
    }
    void PicaEngines::DisplayTransfer(
        uint32_t input, uint32_t output, uint32_t inputSize, uint32_t outputSize, uint32_t flags)
    {
        gpu.DisplayTransfer(input, output, inputSize, outputSize, flags);
    }
    void PicaEngines::TextureCopy(
        uint32_t input, uint32_t output, uint32_t size, uint32_t inputLine, uint32_t outputLine, uint32_t flags)
    {
        gpu.TextureCopy(input, output, size, inputLine, outputLine, flags);
    }
    void PicaEngines::MemoryWritten(uint32_t start, uint32_t end) { renderer.Written(start, end); }

    namespace display
    {
        namespace
        {
            using Clock = std::chrono::steady_clock;
            constexpr std::chrono::microseconds Blank(16715);    // the LCDs' 59.83 Hz
            constexpr std::chrono::microseconds InputsLead(3000); // the inputs are read that long before the blank

            Host* g_host;
            PicaEngines* g_engines;
            SDL_Window* g_window;
            Options g_options;
            std::atomic<uint64_t> g_swaps;

            std::mutex g_inputsMutex;
            std::condition_variable g_inputsTurn;
            bool g_inputsDue = false;

            std::mutex g_cursorMutex; // what follows
            screens::Cursor g_cursor;
            bool g_finger = false;
            float g_fingerX = 0, g_fingerY = 0;

            // A display close to 60 Hz gives the pace, or one of its frames would show twice every few seconds.
            std::chrono::nanoseconds Period()
            {
                const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
                if (!gpu::g_settings.vsync || mode == nullptr || std::abs(mode->refresh_rate - 60) > 1)
                    return Blank;
                return std::chrono::nanoseconds(int64_t(1e9 / double(mode->refresh_rate)));
            }

            using secondscreen::Rect;
            plume::RenderRect Area(const Rect& rect)
            {
                return { rect.x, rect.y, rect.x + int32_t(rect.width), rect.y + int32_t(rect.height) };
            }

            // The size held for a moment: a drag sends many, and each remakes the pictures.
            struct WindowShape
            {
                int width = 0, height = 0;
                float widen = 1;
                int seenWidth = 0, seenHeight = 0;
                Clock::time_point since{};

                void Update()
                {
                    int w = 0, h = 0;
                    if (!SDL_GetWindowSizeInPixels(g_window, &w, &h) || w <= 0 || h <= 0 ||
                        (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED) != 0)
                        return;
                    const auto now = Clock::now();
                    if (w != seenWidth || h != seenHeight)
                    {
                        since = seenWidth == 0 ? Clock::time_point{} : now;
                        seenWidth = w;
                        seenHeight = h;
                    }
                    width = w;
                    height = h;
                    if (now - since >= std::chrono::milliseconds(300))
                        widen = screens::Widen(uint32_t(w), uint32_t(h), g_options.wide);
                }
            };

            class Presenter
            {
            public:
                void Show()
                {
                    m_shape.Update();
                    if (m_shape.width == 0)
                        return;
                    g_engines->renderer.Configure(std::max(gpu::g_settings.resolutionScale, 1u) * 3, m_shape.widen);
                    if (m_image == nullptr || m_width != m_shape.width || m_height != m_shape.height)
                    {
                        gpu::DestroyTexture(m_image);
                        m_width = m_shape.width;
                        m_height = m_shape.height;
                        m_image = gpu::CreateTexture({ .width = uint32_t(m_width),
                            .height = uint32_t(m_height),
                            .format = gpu::Format::R8G8B8A8_UNORM,
                            .usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
                    }
                    Screen top, bottom;
                    {
                        std::lock_guard lock(g_host->screensLock);
                        top = g_host->top;
                        bottom = g_host->bottom;
                    }
                    const secondscreen::Options options = secondscreen::Current();
                    const secondscreen::Placement at =
                        screens::Place(uint32_t(m_width), uint32_t(m_height), m_shape.widen, options);
                    static constexpr float Black[4] = { 0, 0, 0, 1 };
                    gpu::ClearColor(m_image, Black);
                    const bool swapped = options.view == secondscreen::View::Swapped;
                    if (swapped)
                        Draw(m_image, bottom, pica::BottomLength, at.second);
                    Draw(m_image, top, pica::TopLength, at.first);
                    if (!swapped)
                        Draw(m_image, bottom, pica::BottomLength, at.second);
                    DrawCursor(m_image, at.second);
                    consoleinput::SetTouchRect(
                        float(at.second.x), float(at.second.y), float(at.second.width), float(at.second.height));
                    if (gpu::Texture* picture = secondscreen::Picture())
                    {
                        const Rect whole{ 0, 0, gpu::Desc(picture).width, gpu::Desc(picture).height };
                        gpu::ClearColor(picture, Black);
                        Draw(picture, bottom, pica::BottomLength, whole);
                        DrawCursor(picture, whole);
                        secondscreen::Drawn();
                    }
                    SetGameRendering(true); // PresentDisplayFrame leaves the window to this thread
                    gpu::Present(m_image);
                    SnapshotPresentedFrame();
                }

            private:
                WindowShape m_shape;
                gpu::Texture* m_image = nullptr;
                gpu::Texture* m_memory[2] = {}; // the screens the program draws in memory itself
                gpu::Texture* m_ring = nullptr;
                std::vector<uint32_t> m_pixels;
                int m_width = 0, m_height = 0;

                void Draw(gpu::Texture* target, const Screen& screen, unsigned length, const Rect& rect)
                {
                    const uint32_t physical = PhysicalOf(screen.address);
                    if (physical == 0 || rect.width == 0)
                        return;
                    if (g_engines->renderer.Show(physical, length, target, Area(rect)))
                        return;
                    m_pixels.resize(size_t(length) * pica::ScreenWidth);
                    if (!g_engines->gpu.DecodeScreen(physical, screen.format, screen.stride, int(length),
                            int(pica::ScreenWidth), m_pixels.data()))
                        return;
                    gpu::Texture*& texture = m_memory[length == pica::TopLength ? 0 : 1];
                    if (texture == nullptr)
                        texture = gpu::CreateTexture(
                            { .width = length, .height = pica::ScreenWidth, .format = gpu::Format::R8G8B8A8_UNORM });
                    gpu::UploadTexture(texture, m_pixels.data(), length * 4);
                    gpu::PicaCopy({ .source = texture, .target = target, .area = Area(rect), .opaque = true });
                }

                void DrawCursor(gpu::Texture* target, const Rect& rect)
                {
                    screens::Cursor cursor;
                    {
                        std::lock_guard lock(g_cursorMutex);
                        cursor = g_cursor;
                    }
                    if (cursor.shown <= 0 || rect.width == 0)
                        return;
                    if (m_ring == nullptr)
                        m_ring = MakeRing();
                    const float scale = float(rect.width) / 320;
                    const int32_t half = std::max(int32_t(std::lround((cursor.down ? 7.0f : 9.0f) * scale)), 6),
                                  x = rect.x + int32_t(std::lround(cursor.x * scale)),
                                  y = rect.y + int32_t(std::lround(cursor.y * scale));
                    gpu::PicaCopy({ .source = m_ring,
                        .target = target,
                        .area = plume::RenderRect(x - half, y - half, x + half, y + half),
                        .blend = true });
                }

                // A white ring with a dark edge and a dot in its middle, seen on any picture.
                static gpu::Texture* MakeRing()
                {
                    constexpr int Size = 64;
                    std::vector<uint32_t> pixels(size_t(Size) * Size);
                    for (int y = 0; y < Size; y++)
                        for (int x = 0; x < Size; x++)
                        {
                            const float r = std::hypot(float(x) - 31.5f, float(y) - 31.5f);
                            const auto band = [r](float from, float to) {
                                return std::clamp(std::min(r - from, to - r) + 0.5f, 0.0f, 1.0f);
                            };
                            const float white = std::max(band(19, 26), band(-9, 6)),
                                        dark = std::max(band(16, 29), band(-9, 9));
                            const uint32_t level = uint32_t(std::lround(white * 255));
                            pixels[size_t(y) * Size + size_t(x)] =
                                level | level << 8 | level << 16 | uint32_t(std::lround(dark * 230)) << 24;
                        }
                    gpu::Texture* ring =
                        gpu::CreateTexture({ .width = Size, .height = Size, .format = gpu::Format::R8G8B8A8_UNORM });
                    gpu::UploadTexture(ring, pixels.data(), Size * 4);
                    return ring;
                }
            };

            void Run()
            {
                PlatformSetThreadName("3DS screens");
                PlatformSetThreadTimingCritical(uint32_t(Blank.count()));
                Presenter presenter;
                auto next = Clock::now();
                uint32_t shown = 0;
                for (;;)
                {
                    // Late (a long present, the computer's sleep): the blanks missed are gone, as frames are.
                    next = std::max(next + Period(), Clock::now());
                    std::this_thread::sleep_until(next - InputsLead);
                    {
                        std::lock_guard lock(g_inputsMutex);
                        g_inputsDue = true;
                    }
                    g_inputsTurn.notify_one();
                    std::this_thread::sleep_until(next);
                    if (!hostpause::Paused()) // the program waits for its blanks: without them it stands still
                        g_host->VBlank();
                    {
                        std::lock_guard lock(g_host->screensLock);
                        if (std::exchange(shown, g_host->top.address) != g_host->top.address)
                        {
                            g_swaps++;
                            gpu::framestats::GuestFrame(g_engines->renderer.TakeDraws(), 0);
                        }
                    }
                    presenter.Show();
                }
            }
        }

        void Start(Host& host, PicaEngines& engines, SDL_Window* window, const Options& options)
        {
            g_host = &host;
            g_engines = &engines;
            g_window = window;
            g_options = options;
            std::thread(Run).detach(); // for good: the program ends without joining the game's threads
        }

        void WaitForInputs()
        {
            std::unique_lock lock(g_inputsMutex);
            g_inputsTurn.wait_for(lock, std::chrono::milliseconds(50), [] { return g_inputsDue; });
            g_inputsDue = false;
        }

        void UpdateInputs()
        {
            static uint64_t last = SDL_GetTicksNS();
            static bool viewKey = false;
            const uint64_t now = SDL_GetTicksNS();
            const float seconds = std::min(float(now - std::exchange(last, now)) / 1e9f, 0.1f);
            uint32_t packet = 0;
            const GamepadState pad = GetGamepad(packet, 0);
            if (std::exchange(viewKey, pad.leftTrigger > 100) == false && viewKey)
                secondscreen::Change();
            g_host->buttons = screens::Buttons(pad);
            g_host->circleX = screens::Circle(pad.thumbLX);
            g_host->circleY = screens::Circle(pad.thumbLY);
            std::lock_guard lock(g_cursorMutex);
            g_cursor.Update(pad, seconds);
            float x = g_fingerX, y = g_fingerY;
            const bool finger = ScriptedTouch(x, y) || g_finger;
            g_host->touchX = uint32_t(finger ? x * 319 : g_cursor.x);
            g_host->touchY = uint32_t(finger ? y * 239 : g_cursor.y);
            g_host->touching = finger || g_cursor.down;
        }

        void Touch(bool down, float x, float y)
        {
            std::lock_guard lock(g_cursorMutex);
            g_finger = down;
            if (down)
            {
                g_fingerX = x;
                g_fingerY = y;
                g_cursor.shown = 0; // the finger takes over from the stick
            }
        }

        uint64_t FramesSwapped() { return g_swaps; }
    }
}
