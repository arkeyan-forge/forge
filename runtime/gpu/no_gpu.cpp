#include "gpu/no_gpu.h"
#include <SDL3/SDL.h>
#include <cstdio>
#if defined(_WIN32)
#include <dxgi1_4.h>
#endif

namespace
{
#if defined(_WIN32)
    constexpr const char* Needs = "DirectX 12 or Vulkan";

    // Every DXGI adapter goes to the log; the names are the hardware's only.
    std::vector<std::string> GraphicsCards()
    {
        std::vector<std::string> names;
        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
        {
            fprintf(stderr, "[gpu] no list of graphics cards: DXGI did not start\n");
            return names;
        }
        IDXGIAdapter1* adapter = nullptr;
        for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, &adapter)); i++)
        {
            DXGI_ADAPTER_DESC1 desc = {};
            LARGE_INTEGER version = {};
            if (SUCCEEDED(adapter->GetDesc1(&desc)))
            {
                adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version);
                char name[4 * sizeof(desc.Description) / sizeof(WCHAR)] = {};
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
                const unsigned long long v = static_cast<unsigned long long>(version.QuadPart);
                // 1414:008C, Microsoft Basic Render Driver: Windows lists it without the flag too, for a display with no driver.
                const bool software = (desc.Flags & (DXGI_ADAPTER_FLAG_REMOTE | DXGI_ADAPTER_FLAG_SOFTWARE)) != 0 ||
                                      (desc.VendorId == 0x1414 && desc.DeviceId == 0x8C);
                fprintf(stderr, "[gpu] graphics card %s: vendor %04X, device %04X, driver %llu.%llu.%llu.%llu%s\n",
                    name, desc.VendorId, desc.DeviceId, v >> 48, v >> 32 & 0xFFFF, v >> 16 & 0xFFFF, v & 0xFFFF,
                    software ? " (software or remote)" : "");
                if (!software)
                    names.emplace_back(name);
            }
            adapter->Release();
        }
        factory->Release();
        return names;
    }
#else
#if defined(__APPLE__)
    constexpr const char* Needs = "Metal";
#else
    constexpr const char* Needs = "Vulkan";
#endif
    std::vector<std::string> GraphicsCards() { return {}; }
#endif
}

void nogpu::Report(const char* title, SDL_Window* window)
{
    const std::string message =
        Message(window != nullptr, Needs, window != nullptr ? GraphicsCards() : std::vector<std::string>());
    fprintf(stderr, "%s\n", message.c_str());
    if (window != nullptr)
        SDL_DestroyWindow(window); // a fullscreen one would hide the box
    if (ShowsBox(SDL_GetHint(SDL_HINT_VIDEO_DRIVER)))
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message.c_str(), nullptr);
}

void nogpu::ReportLost(const char* title, SDL_Window* window)
{
    fprintf(stderr, "%s\n", LostMessage);
    if (ShowsBox(SDL_GetHint(SDL_HINT_VIDEO_DRIVER)))
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, LostMessage, window);
}
