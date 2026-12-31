// The second screen's window: SDL's own surface, filled from a read-back of the picture two frames after it was drawn.
// Not a second swap chain: presenting to one can wait (vsync, a window behind others) and would hold the game's frames.
#include "host/second_screen.h"
#include "host/env.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace secondscreen
{
    namespace
    {
        // Set once by Start.
        SDL_Window* g_game = nullptr;
        Screen g_screen;
        bool g_started = false, g_offered = false;
        Options g_options;
        std::string g_section, g_title;

        std::atomic<View> g_view{ View::Inset }, g_beside{ View::Inset };
        std::atomic<uint64_t> g_wanted{ 0 }; // the picture's size, width << 32 | height; 0: nobody looks

        // The main thread's.
        SDL_Window* g_window = nullptr;
        View g_savedView = View::Inset; // the file's, as g_saved
        Frame g_saved, g_place; // g_place: the window's last one
        std::vector<uint32_t> g_pixels;
        SDL_Surface* g_picture = nullptr; // over g_pixels

        // The presenting thread's.
        gpu::Texture* g_texture = nullptr;
        uint64_t g_textureSize = 0;

        const char* Snapshots() { return arkeyanenv::Get("ARKEYAN_SECOND_SCREEN_SNAPSHOT"); }

        bool Possible()
        {
#if defined(__ANDROID__) || defined(PLUME_D3D12_COREWINDOW)
            return false;
#else
            const char* driver = SDL_GetCurrentVideoDriver();
            if (driver == nullptr)
                return false;
            const std::string_view name = driver;
            if (name == "offscreen" || name == "dummy")
                return Snapshots() != nullptr;
            // gamescope (the Steam Deck's Game Mode) shows one window at a time.
            const char* desktop = SDL_getenv("XDG_CURRENT_DESKTOP");
            return SDL_getenv("GAMESCOPE_WAYLAND_DISPLAY") == nullptr &&
                   (desktop == nullptr || std::string_view(desktop) != "gamescope");
#endif
        }

        void NotePlace()
        {
            Frame frame;
            if (g_window != nullptr &&
                (SDL_GetWindowFlags(g_window) &
                    (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN)) == 0 &&
                SDL_GetWindowPosition(g_window, &frame.x, &frame.y) &&
                SDL_GetWindowSize(g_window, &frame.width, &frame.height) && frame.width > 0)
                g_place = frame;
        }

        Frame Where()
        {
            std::vector<Frame> displays;
            size_t game = 0;
            int count = 0;
            SDL_DisplayID* ids = SDL_GetDisplays(&count);
            const SDL_DisplayID with = SDL_GetDisplayForWindow(g_game);
            for (int i = 0; ids != nullptr && i < count; i++)
            {
                SDL_Rect area{};
                if (!SDL_GetDisplayUsableBounds(ids[i], &area) || area.w <= 0 || area.h <= 0)
                    continue;
                if (ids[i] == with)
                    game = displays.size();
                displays.push_back({ area.x, area.y, area.w, area.h });
            }
            SDL_free(ids);
            return ChooseFrame(g_place, displays, game, g_screen.aspect);
        }

        void Open()
        {
            const Frame frame = Where();
            // A tool window that never takes the keyboard from the game.
            SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                    SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_UTILITY;
#if defined(__APPLE__) // a child window there moves with its parent
            flags |= SDL_WINDOW_ALWAYS_ON_TOP;
#endif
            g_window = SDL_CreateWindow(g_title.c_str(), frame.width, frame.height, flags);
            if (g_window == nullptr)
            {
                fprintf(stderr, "[display] no window for the second screen: %s\n", SDL_GetError());
                g_offered = false;
                return;
            }
            SDL_SetWindowPosition(g_window, frame.x, frame.y);
            SDL_SetWindowMinimumSize(
                g_window, int(std::lround(float(SmallestHeight) * g_screen.aspect)), SmallestHeight);
            SDL_SetWindowAspectRatio(g_window, g_screen.aspect, g_screen.aspect);
#if !defined(__APPLE__)
            SDL_SetWindowParent(g_window, g_game); // above the game, full screen too, and minimised with it
#endif
            SDL_ShowWindow(g_window);
            fprintf(stderr, "[display] second screen's window %s\n", Format(frame).c_str());
        }

        void Close()
        {
            g_wanted = 0;
            NotePlace();
            SDL_DestroyWindow(std::exchange(g_window, nullptr));
        }

        // What the player sees of the picture, in the window's pixels.
        Rect Area()
        {
            int width = 0, height = 0;
            if (g_window == nullptr || !SDL_GetWindowSizeInPixels(g_window, &width, &height) || width <= 0 ||
                height <= 0)
                return {};
            return Fit(uint32_t(width), uint32_t(height), g_screen.aspect);
        }

        void Snapshot(SDL_Surface* surface)
        {
            static const char* prefix = Snapshots();
            static int painted = 0;
            if (prefix == nullptr)
                return;
            painted++;
            if (painted % 300 != 1 || painted > 36000)
                return;
            SDL_SaveBMP(surface, (std::string(prefix) + "_" + std::to_string(painted / 300) + ".bmp").c_str());
        }

        void Paint(const Rect& area)
        {
            const size_t count = g_pixels.size();
            if (count < 3)
                return;
            const int width = int(g_pixels[count - 2]), height = int(g_pixels[count - 1]);
            if (size_t(width) * size_t(height) + 2 != count) // another's read-back, from before the window
                return;
            if (g_picture == nullptr || g_picture->w != width || g_picture->h != height)
            {
                SDL_DestroySurface(g_picture);
                g_picture = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, g_pixels.data(), width * 4);
                if (g_picture == nullptr)
                    return;
                SDL_SetSurfaceBlendMode(g_picture, SDL_BLENDMODE_NONE);
            }
            g_picture->pixels = g_pixels.data(); // the vectors take turns (gpu::CollectReadback)
            SDL_Surface* surface = SDL_GetWindowSurface(g_window);
            if (surface == nullptr)
                return;
            if (int(area.width) < surface->w || int(area.height) < surface->h)
                SDL_FillSurfaceRect(surface, nullptr, 0);
            const SDL_Rect to{ area.x, area.y, int(area.width), int(area.height) };
            SDL_BlitSurfaceScaled(g_picture, nullptr, surface, &to, SDL_SCALEMODE_NEAREST);
            SDL_UpdateWindowSurface(g_window);
            Snapshot(surface);
        }
    }

    void Start(SDL_Window* game, const Screen& screen, const LauncherConfig& config, const char* gameId, bool french)
    {
        g_game = game;
        g_screen = screen;
        g_section = std::string(gameId) + ".video";
        g_title = french ? screen.french : screen.title;
        const auto setting = [&](const char* key) {
            const auto section = config.find(g_section);
            if (section == config.end())
                return std::string();
            const auto found = section->second.find(key);
            return found != section->second.end() ? found->second : std::string();
        };
        SetCorner(g_options, setting("inset_corner"));
        if (const int size = atoi(setting("inset_size").c_str()); size > 0)
            g_options.size = uint32_t(size);
        g_saved = g_place = ParseFrame(setting("screens_window"));
        g_savedView = Named(setting("screens"), screen.usual);
        g_view = g_savedView;
        g_beside = g_savedView == View::Window ? View::Window : View::Inset;
        g_offered = Possible();
        g_started = true;
    }

    const Screen* Started() { return g_started ? &g_screen : nullptr; }
    bool WindowOffered() { return g_offered; }

    View Chosen() { return g_view; }

    Options Current()
    {
        Options options = g_options;
        options.view = g_view;
        if (options.view == View::Window && !g_offered)
            options.view = View::Inset;
        return options;
    }

    void Choose(View view)
    {
        if (view == View::Window || view == View::Inset)
            g_beside = view;
        g_view = view;
    }

    void Change() { Choose(Next(g_view, g_beside)); }

    void Update()
    {
        const bool shown = g_started && Current().view == View::Window;
        if (shown != (g_window != nullptr))
        {
            if (shown)
                Open();
            else
                Close();
        }
        if (g_window == nullptr)
            return;
        const Rect area = Area();
        if (area.width == 0 ||
            (SDL_GetWindowFlags(g_window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED)) != 0)
        {
            g_wanted = 0;
            return;
        }
        const uint32_t divisor = PictureDivisor(area.height);
        g_wanted = uint64_t(std::max(area.width / divisor, 1u)) << 32 | std::max(area.height / divisor, 1u);
        if (gpu::CollectReadback(g_pixels))
            Paint(area);
    }

    bool IsFor(const SDL_Event& event)
    {
        return g_window != nullptr && SDL_GetWindowFromEvent(&event) == g_window && event.type != SDL_EVENT_KEY_DOWN &&
               event.type != SDL_EVENT_KEY_UP;
    }

    void OnEvent(const SDL_Event& event)
    {
        if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && IsFor(event))
            Choose(View::Hidden);
        else if (event.type == SDL_EVENT_DISPLAY_REMOVED && g_window != nullptr)
        {
            // Its monitor may be the one that went: back where it can be seen.
            NotePlace();
            const Frame frame = Where();
            if (frame == g_place)
                return;
            SDL_SetWindowSize(g_window, frame.width, frame.height);
            SDL_SetWindowPosition(g_window, frame.x, frame.y);
        }
    }

    SDL_Window* Window() { return g_window; }

    SDL_FRect PictureArea()
    {
        const Rect area = Area();
        return { float(area.x), float(area.y), float(area.width), float(area.height) };
    }

    bool Save()
    {
        const View view = g_view;
        if (!g_started || (view == g_savedView && g_place == g_saved))
            return true;
        const std::string path = LauncherConfigPath();
        LauncherConfig config = LoadLauncherConfig(path);
        if (view != g_savedView)
            config[g_section]["screens"] = ViewNames[uint32_t(view)];
        if (g_place != g_saved)
            config[g_section]["screens_window"] = Format(g_place);
        g_savedView = view;
        g_saved = g_place;
        return SaveLauncherConfig(path, config);
    }

    void Stop()
    {
        NotePlace();
        Save();
    }

    gpu::Texture* Picture()
    {
        const uint64_t wanted = g_wanted;
        if (wanted == 0)
            return nullptr;
        if (std::exchange(g_textureSize, wanted) != wanted)
        {
            gpu::DestroyTexture(g_texture);
            g_texture = gpu::CreateTexture({ .width = uint32_t(wanted >> 32),
                .height = uint32_t(wanted),
                .format = gpu::Format::R8G8B8A8_UNORM,
                .usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
        }
        return g_texture;
    }

    void Drawn()
    {
        gpu::RequestReadback(
            g_texture, 1,
            [](const uint32_t* pixels, uint32_t width, uint32_t height, std::vector<uint32_t>& out) {
                out.assign(pixels, pixels + size_t(width) * height);
                out.push_back(width); // Paint's: the window may have another size by then
                out.push_back(height);
            },
            true);
    }
}
