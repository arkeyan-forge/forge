#include "host/glyphs.h"
#include "host/active_device.h"
#include "host/glyph_draw.h"
#include "game.h"
#include "d3d/xenos.h"
#include "gpu/gpu.h"
#include "host/embedded_fonts.h"
#include "host/input.h"
#include "host/settings.h"
#include "memory.h"
#include "netplay/clock.h"
#include "vfs.h"
#include "host/art/alchemy_archive.h"
#include <SDL3/SDL.h>
#include <stb_truetype.h>
#include <stb_image_write.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "host/env.h"

namespace glyphs
{
    namespace
    {
        // The game's glyph textures (games/*/<id>/adapter.cpp).
        const Texture* Find(uint64_t hash)
        {
            for (const Texture& known : game::Current().glyphTextures)
                if (known.hash == hash)
                    return &known;
            return nullptr;
        }

        // What the renderer stores as the content hash of a replacement: the guest hash salted by the style.
        uint64_t Salted(uint64_t hash, Style style) { return hash ^ (0x9E3779B97F4A7C15ull * (uint64_t(style) + 1)); }

        const char* StyleName(Style style)
        {
            static const char* const Names[] = { "xbox360", "xboxone", "playstation", "nintendo", "keyboard",
                "playstation3" };
            return Names[size_t(style)];
        }

        // The styles we may draw (the Xbox 360's in the Bold look only).
        constexpr Style DrawnStyles[] = { Style::Xbox360, Style::XboxOne, Style::PlayStation, Style::PlayStation3,
            Style::Nintendo, Style::Keyboard };

        std::atomic<Style> g_style{ Style::Xbox360 };
        bool g_auto = true;
        std::atomic<int> g_menuStyle{ -1 }; // SetMenuPad's style, -1: Current()
        bool g_xboxOnly = false; // glyphs=xbox: auto among the two Xbox styles
        bool g_keyboard = true, g_gamepad = true; // the devices the game reads (--input)
        bool g_used = false;                      // a device was used: opening a gamepad no longer switches
        const activedevice::Arbiter* g_arbiter = nullptr; // FollowDevices

        bool MayTake(activedevice::Device device)
        {
            return g_arbiter == nullptr || g_arbiter->MayTake(device, SDL_GetTicks());
        }

        std::vector<Prompt> g_prompts;

        void LoadPrompts()
        {
            const auto sources = game::Current().glyphPrompts;
            g_prompts.assign(sources.begin(), sources.end());
            std::string_view archiveName;
            std::optional<art::alchemy::IgaArchive> archive;
            for (Prompt& prompt : g_prompts)
            {
                if (prompt.archive == nullptr || prompt.asset == nullptr)
                    continue;
                if (archiveName != prompt.archive)
                {
                    archiveName = prompt.archive;
                    archive.reset();
                    if (const auto* entry = g_disc.Find(prompt.archive); entry != nullptr && !entry->directory)
                        archive = art::alchemy::IgaArchive::Open(
                            [entry](uint64_t offset, size_t size, uint8_t* out) {
                                return offset <= entry->size && size <= entry->size - offset &&
                                       g_disc.Read(*entry, offset, out, uint32_t(size)) == size;
                            },
                            entry->size);
                }
                bool resolved = false;
                if (archive)
                    for (size_t i = 0; i < archive->Count(); i++)
                    {
                        if (!PromptAssetMatches(archive->Name(i), prompt.asset))
                            continue;
                        const auto model = art::alchemy::IgzFile::Parse(archive->Read(i));
                        resolved = model && ResolvePrompt(prompt, *model);
                        break;
                    }
                fprintf(stderr, "[glyphs] %s: %s\n", prompt.asset,
                    resolved ? "world prompt meshes registered" : "meshes not resolved; original prompt retained");
            }
        }

        // What a keycap shows for a bound key: its name on the current keyboard layout, shortened (KeycapLabel); empty
        // for an action with no key.
        std::string KeyLabel(const std::string& settingName)
        {
            SDL_Scancode scancode = SDL_GetScancodeFromName(settingName.c_str());
            if (scancode == SDL_SCANCODE_UNKNOWN)
                return {};
            return KeycapLabel(SDL_GetKeyName(SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false)),
                SDL_GetKeyName(SDL_GetKeyFromScancode(scancode, SDL_KMOD_SHIFT, false)), settingName);
        }

        void Select(Style style)
        {
            if (g_style.exchange(style) != style)
                fprintf(stderr, "[glyphs] %s\n", StyleName(style));
        }

        Style GamepadStyle(SDL_Gamepad* gamepad)
        {
            SDL_GamepadType type = SDL_GetGamepadType(gamepad);
            if (type == SDL_GAMEPAD_TYPE_XBOXONE)
                return Style::XboxOne;
            if (g_xboxOnly)
                return Style::Xbox360;
            switch (type)
            {
            case SDL_GAMEPAD_TYPE_PS3: return Style::PlayStation3;
            case SDL_GAMEPAD_TYPE_PS4:
            case SDL_GAMEPAD_TYPE_PS5: return Style::PlayStation;
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Style::Nintendo;
            default: // the Xbox 360 pad and anything else: the game's own glyphs
                return Style::Xbox360;
            }
        }

        // --- Pictures the game copies on the CPU (MemoryImage): found in guest memory, redrawn in place. -------------------

        constexpr uint32_t PrefixBytes = 4096;

        // 32-bit tiled ARGB (big-endian bytes A, R, G, B) <-> RGBA8 with R in the low byte.
        std::vector<uint32_t> Untile32(const uint8_t* source, uint32_t width, uint32_t height)
        {
            std::vector<uint32_t> rgba(size_t(width) * height);
            uint32_t pitch = (width + 31) & ~31u;
            for (uint32_t y = 0; y < height; y++)
                for (uint32_t x = 0; x < width; x++)
                {
                    const uint8_t* p = source + d3d::xenos::Tiled2D(x, y, pitch, 2);
                    rgba[size_t(y) * width + x] = p[1] | p[2] << 8 | p[3] << 16 | uint32_t(p[0]) << 24;
                }
            return rgba;
        }

        void Tile32(uint8_t* destination, uint32_t width, uint32_t x, uint32_t y, uint32_t rgba)
        {
            uint8_t* p = destination + d3d::xenos::Tiled2D(x, y, (width + 31) & ~31u, 2);
            p[0] = uint8_t(rgba >> 24), p[1] = uint8_t(rgba), p[2] = uint8_t(rgba >> 8), p[3] = uint8_t(rgba >> 16);
        }

        struct Placed
        {
            const MemoryImage* image = nullptr;
            uint32_t address = 0;
            std::vector<uint8_t> original; // the game's bytes
            std::vector<uint32_t> originalRgba;
            uint64_t seen = 0; // the prefix hash of what is in memory (ours or the game's)
            std::optional<Style> applied = Style::Xbox360; // none: drawn for no style yet
            std::vector<Cell> added; // cells we add where the game's image is empty (drawn in every style)
        };

        uint32_t FindImage(const MemoryImage& image)
        {
            uint32_t found = 0;
            for (GuestHeap* heap : { &g_virtualHeap4K, &g_virtualHeap64K, &g_physicalHeap })
                heap->ForEachAllocation([&](uint32_t address, uint32_t size) {
                    uint32_t base =
                        heap == &g_physicalHeap ? PhysicalToGuest(address) : address; // physical: through its window
                    for (uint32_t offset = 0; found == 0 && base != 0 && offset + image.bytes <= size; offset += 0x1000)
                        if (XXH3_64bits(g_memory.Translate(base + offset), PrefixBytes) == image.prefixHash)
                            found = base + offset;
                });
            return found;
        }

        void ApplyImage(Placed& placed, Style style)
        {
            const MemoryImage& image = *placed.image;
            auto* memory = static_cast<uint8_t*>(g_memory.Translate(placed.address));
            memcpy(memory, placed.original.data(), image.bytes);
            // The Xbox 360 style keeps the game's bytes but for the cells we add (their 360 look is ours too).
            std::span<const Cell> cells = style == Style::Xbox360 ? std::span<const Cell>(placed.added) : image.cells;
            if (draw::FontLoaded() && !cells.empty())
            {
                Texture atlas = { 0, image.name, Glyph::A, cells };
                std::vector<uint32_t> drawn =
                    draw::DrawAtlas(atlas, style, placed.originalRgba, image.width, image.height, 1)[0];
                for (const Cell& cell : cells)
                    for (uint32_t y = cell.y0 > 0 ? cell.y0 - 1u : 0u;
                        y <= std::min<uint32_t>(cell.y1 + 1u, image.height - 1u); y++)
                        for (uint32_t x = cell.x0 > 0 ? cell.x0 - 1u : 0u;
                            x <= std::min<uint32_t>(cell.x1 + 1u, image.width - 1u); x++)
                            Tile32(memory, image.width, x, y, drawn[size_t(y) * image.width + x]);
            }
            placed.seen = XXH3_64bits(memory, PrefixBytes);
            placed.applied = style;
            fprintf(stderr, "[glyphs] %s (guest memory) drawn as %s\n", image.name, StyleName(style));
        }

        // Until every image is found (the font loads at the game's start-up, or with the language), then on each style change.
        void WatchImages()
        {
            std::vector<Placed> placed;
            for (const MemoryImage& image : game::Current().glyphImages)
                placed.emplace_back().image = &image;
            for (;;)
            {
                bool missing = false;
                for (Placed& one : placed)
                {
                    const MemoryImage& image = *one.image;
                    if (one.address != 0 && XXH3_64bits(g_memory.Translate(one.address), PrefixBytes) != one.seen)
                    {
                        fprintf(stderr, "[glyphs] %s: its memory changed, looking for it again\n", image.name);
                        one.address = 0;
                    }
                    if (one.address == 0)
                    {
                        one.address = FindImage(image);
                        if (one.address == 0)
                        {
                            missing = true;
                            continue;
                        }
                        auto* memory = static_cast<const uint8_t*>(g_memory.Translate(one.address));
                        one.original.assign(memory, memory + image.bytes);
                        one.originalRgba = Untile32(memory, image.width, image.height);
                        one.added.clear();
                        for (const Cell& cell : image.cells)
                        {
                            bool empty = true;
                            for (uint32_t y = cell.y0; y <= cell.y1 && empty; y++)
                                for (uint32_t x = cell.x0; x <= cell.x1 && empty; x++)
                                    empty = (one.originalRgba[size_t(y) * image.width + x] >> 24) == 0;
                            if (empty)
                                one.added.push_back(cell);
                        }
                        one.seen = XXH3_64bits(memory, PrefixBytes);
                        one.applied = one.added.empty() ? std::optional<Style>(Style::Xbox360) : std::nullopt;
                        fprintf(stderr, "[glyphs] %s found in guest memory at %08X\n", image.name, one.address);
                    }
                    if (one.applied != Current())
                        ApplyImage(one, Current());
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(missing ? 2000 : 250));
            }
        }
    }

    namespace
    {
        // Test aid (ARKEYAN_GLYPHS_SHEET=<file.png>): every glyph in every style in the game's look, one row per style
        // (Xbox 360 in the Classic look: only the added Start and Back), 96x96 cells, written once at start-up with the key bindings in use.
        void WriteSheet(const char* path)
        {
            constexpr uint32_t Cell = 96;
            constexpr Glyph Glyphs[] = { Glyph::A, Glyph::B, Glyph::X, Glyph::Y, Glyph::Start, Glyph::Back,
                Glyph::LeftBumper, Glyph::RightBumper, Glyph::LeftTrigger, Glyph::RightTrigger, Glyph::LeftStickIcon,
                Glyph::RightStickIcon, Glyph::RightStick, Glyph::ArrowsLeftRight, Glyph::ArrowsUpDown,
                Glyph::Controller };
            constexpr Style Rows[] = { Style::Xbox360, Style::XboxOne, Style::PlayStation, Style::PlayStation3,
                Style::Nintendo, Style::Keyboard };
            uint32_t width = Cell * uint32_t(std::size(Glyphs)), height = Cell * uint32_t(std::size(Rows));
            std::vector<uint32_t> sheet(size_t(width) * height, 0xFF303030);
            for (size_t row = 0; row < std::size(Rows); row++)
                for (size_t column = 0; column < std::size(Glyphs); column++)
                {
                    Glyph glyph = Glyphs[column];
                    Style style = Rows[row];
                    if (!draw::Drawn(glyph, style) &&
                        !(style == Style::Xbox360 && (glyph == Glyph::Start || glyph == Glyph::Back)))
                        continue;
                    bool cell = glyph == Glyph::Start || glyph == Glyph::Back; // the square cell of a font image
                    uint32_t h = glyph == Glyph::ArrowsLeftRight ? Cell / 2 : Cell;
                    std::vector<uint32_t> rgba = draw::Picture(glyph, style, Cell, h, cell);
                    for (uint32_t y = 0; y < h; y++)
                        for (uint32_t x = 0; x < Cell; x++)
                        {
                            uint32_t c = rgba[size_t(y) * Cell + x], a = c >> 24;
                            uint32_t& d = sheet[(row * Cell + y) * width + column * Cell + x];
                            uint32_t out = 0xFF000000;
                            for (int k = 0; k < 3; k++)
                                out |= (((c >> (k * 8)) & 0xFF) * a + ((d >> (k * 8)) & 0xFF) * (255 - a)) / 255
                                       << (k * 8);
                            d = out;
                        }
                }
            if (stbi_write_png(path, int(width), int(height), 4, sheet.data(), int(width * 4)))
                fprintf(stderr, "[glyphs] sheet written: %s\n", path);
        }
    }

    void Init(const RuntimeSettings& settings)
    {
        LoadPrompts();
        draw::SetLook(game::Current().glyphLook);
        if (!draw::LoadFont())
            fprintf(stderr, "[glyphs] the embedded Bungee font does not load: the Xbox 360 glyphs stay\n");
        for (size_t i = 0; i < std::size(g_keyActions); i++)
            draw::SetKey(i, KeyLabel(settings.keys[i]));
        fprintf(stderr, "[glyphs] keycaps: a=%s b=%s x=%s y=%s start=%s back=%s\n", draw::Key(0).c_str(),
            draw::Key(1).c_str(), draw::Key(2).c_str(), draw::Key(3).c_str(), draw::Key(4).c_str(),
            draw::Key(5).c_str());
        g_keyboard = settings.inputDevice != "gamepad";
        g_gamepad = settings.inputDevice != "keyboard";
        g_xboxOnly = settings.glyphs == "xbox";
        g_auto = settings.glyphs == "auto" || g_xboxOnly;
        // auto: until a gamepad is opened or used
        Style style = g_keyboard && !g_xboxOnly ? Style::Keyboard : Style::Xbox360;
        for (Style named : { Style::Xbox360, Style::XboxOne, Style::PlayStation, Style::Nintendo, Style::Keyboard,
                 Style::PlayStation3 })
            if (settings.glyphs == StyleName(named))
                style = named;
        Select(style);
        if (const char* sheet = arkeyanenv::Get("ARKEYAN_GLYPHS_SHEET"))
            WriteSheet(sheet);
        // The game copies these pictures into its strings, so in a session they are the game's state: a host thread
        // redrawing them on its own clock, for each player's pad, would put the two games apart.
        if (!game::Current().glyphImages.empty() && netplay::Enabled())
            fprintf(stderr, "[glyphs] online: the game's own button pictures, in guest memory\n");
        else if (!game::Current().glyphImages.empty())
            std::thread(WatchImages).detach();
    }

    void OnEvent(const SDL_Event& event, SDL_Gamepad* gamepad)
    {
        if (!g_auto)
            return;
        bool ours = gamepad != nullptr && g_gamepad;
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
            if (!g_keyboard || g_xboxOnly || event.key.repeat)
                break;
            if (!activedevice::KeyboardKey(event.key.scancode))
                fprintf(stderr, "[glyphs] key %d (%s, keyboard %u) ignored: not a keyboard's key\n",
                    int(event.key.scancode), SDL_GetScancodeName(event.key.scancode), unsigned(event.key.which));
            else if (MayTake(activedevice::Device::Keyboard))
            {
                if (g_style.load() != Style::Keyboard)
                    fprintf(stderr, "[glyphs] key %s (keyboard %u)\n", SDL_GetScancodeName(event.key.scancode),
                        unsigned(event.key.which));
                g_used = true;
                Select(Style::Keyboard);
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (ours && !g_used && SDL_GetGamepadID(gamepad) == event.gdevice.which)
                Select(GamepadStyle(gamepad));
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (ours && SDL_GetGamepadID(gamepad) == event.gbutton.which && MayTake(activedevice::Device::Gamepad))
            {
                g_used = true;
                Select(GamepadStyle(gamepad));
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (ours && SDL_GetGamepadID(gamepad) == event.gaxis.which && std::abs(int(event.gaxis.value)) > 16000 &&
                MayTake(activedevice::Device::Gamepad))
            {
                g_used = true;
                Select(GamepadStyle(gamepad));
            }
            break;
        default: break;
        }
    }

    void FollowDevices(const activedevice::Arbiter* arbiter) { g_arbiter = arbiter; }

    void UseDevice(SDL_Gamepad* gamepad)
    {
        if (!g_auto || (gamepad == nullptr && g_xboxOnly))
            return;
        g_used = true;
        Select(gamepad != nullptr ? GamepadStyle(gamepad) : Style::Keyboard);
    }

    void RunTestScript()
    {
        struct Step
        {
            double at;
            std::string action;
        };
        static std::vector<Step> steps;
        static size_t next = 0;
        static SDL_JoystickID virtualId = 0;
        static SDL_Joystick* virtualPad = nullptr;
        static double pressAt = -1, releaseAt = -1;
        static bool loaded = false;
        if (!loaded)
        {
            loaded = true;
            if (const char* script = arkeyanenv::Get("ARKEYAN_GLYPHS_SCRIPT"))
                for (std::string text = script; !text.empty();)
                {
                    size_t comma = std::min(text.find(','), text.size());
                    std::string item = text.substr(0, comma);
                    size_t colon = item.rfind(':');
                    if (colon != std::string::npos)
                        steps.push_back({ atof(item.c_str() + colon + 1), item.substr(0, colon) });
                    text.erase(0, std::min(comma + 1, text.size()));
                }
        }
        if (steps.empty())
            return;
        double now = SDL_GetTicksNS() / 1e9;
        if (virtualPad != nullptr && pressAt >= 0 && now >= pressAt)
        {
            SDL_SetJoystickVirtualButton(virtualPad, SDL_GAMEPAD_BUTTON_GUIDE, true);
            pressAt = -1;
            releaseAt = now + 0.15;
        }
        if (virtualPad != nullptr && releaseAt >= 0 && now >= releaseAt)
        {
            SDL_SetJoystickVirtualButton(virtualPad, SDL_GAMEPAD_BUTTON_GUIDE, false);
            releaseAt = -1;
        }
        while (next < steps.size() && steps[next].at <= now)
        {
            const std::string& action = steps[next++].action;
            fprintf(stderr, "[glyphs] script: %s\n", action.c_str());
            // btn:<name> / btnup:<name>: hold / release a button of the virtual pad (a b x y lb rb lt rt start back ls rs dpad_* home),
            // for the pad remapping test (docs/runtime/xbox360/input.md). vibrate / vibrate0: the title asks Player 1's pad to rumble.
            if (action == "vibrate" || action == "vibrate0")
            {
                SetHostVibration(0, action == "vibrate" ? 40000 : 0, action == "vibrate" ? 20000 : 0);
                continue;
            }
            if (action.starts_with("btn:") || action.starts_with("btnup:"))
            {
                const bool down = action.starts_with("btn:");
                const std::string name = action.substr(action.find(':') + 1);
                static const std::pair<const char*, SDL_GamepadButton> Buttons[] = {
                    { "a", SDL_GAMEPAD_BUTTON_SOUTH },
                    { "b", SDL_GAMEPAD_BUTTON_EAST },
                    { "x", SDL_GAMEPAD_BUTTON_WEST },
                    { "y", SDL_GAMEPAD_BUTTON_NORTH },
                    { "lb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER },
                    { "rb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER },
                    { "start", SDL_GAMEPAD_BUTTON_START },
                    { "back", SDL_GAMEPAD_BUTTON_BACK },
                    { "ls", SDL_GAMEPAD_BUTTON_LEFT_STICK },
                    { "rs", SDL_GAMEPAD_BUTTON_RIGHT_STICK },
                    { "dpad_up", SDL_GAMEPAD_BUTTON_DPAD_UP },
                    { "dpad_down", SDL_GAMEPAD_BUTTON_DPAD_DOWN },
                    { "dpad_left", SDL_GAMEPAD_BUTTON_DPAD_LEFT },
                    { "dpad_right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT },
                    { "home", SDL_GAMEPAD_BUTTON_GUIDE },
                };
                if (virtualPad != nullptr)
                {
                    if (name == "lt" || name == "rt")
                        SDL_SetJoystickVirtualAxis(virtualPad,
                            name == "lt" ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                            down ? 32767 : -32768); // the triggers' rest is the axis minimum
                    for (const auto& [text, button] : Buttons)
                        if (name == text)
                            SDL_SetJoystickVirtualButton(virtualPad, button, down);
                }
                continue;
            }
            if (action == "key")
            {
                for (bool down : { true, false })
                {
                    SDL_Event event{};
                    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                    event.key.key = SDLK_F12;
                    event.key.scancode = SDL_SCANCODE_F12;
                    event.key.down = down;
                    SDL_PushEvent(&event);
                }
                continue;
            }
            static const struct
            {
                const char* name;
                uint16_t vendor, product;
            } Pads[] = {
                { "ps5", 0x054C, 0x0CE6 },
                { "ps4", 0x054C, 0x09CC },
                { "ps3", 0x054C, 0x0268 },
                { "switch", 0x057E, 0x2009 },
                { "xboxone", 0x045E, 0x0B12 },
                { "xbox360", 0x045E, 0x028E },
            };
            for (const auto& pad : Pads)
            {
                if (action != pad.name)
                    continue;
                if (virtualPad != nullptr)
                {
                    SDL_CloseJoystick(virtualPad);
                    SDL_DetachVirtualJoystick(virtualId);
                    virtualPad = nullptr;
                }
                SDL_VirtualJoystickDesc desc;
                SDL_INIT_INTERFACE(&desc);
                desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
                desc.vendor_id = pad.vendor;
                desc.product_id = pad.product;
                desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
                desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
                desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
                desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
                desc.name = pad.name;
                desc.Rumble = [](void*, Uint16 low, Uint16 high) -> bool {
                    fprintf(stderr, "[input] virtual pad rumbles: %u/%u\n", unsigned(low), unsigned(high));
                    return true;
                };
                virtualId = SDL_AttachVirtualJoystick(&desc);
                virtualPad = virtualId != 0 ? SDL_OpenJoystick(virtualId) : nullptr;
                if (virtualPad == nullptr)
                    fprintf(stderr, "[glyphs] script: no virtual gamepad (%s)\n", SDL_GetError());
                pressAt = now + 0.5;
            }
        }
    }

    Style Current() { return g_style.load(std::memory_order_relaxed); }

    void SetMenuPad(SDL_Gamepad* gamepad)
    {
        g_menuStyle.store(g_auto && gamepad != nullptr ? int(GamepadStyle(gamepad)) : -1, std::memory_order_relaxed);
    }

    Style MenuStyle()
    {
        const int style = g_menuStyle.load(std::memory_order_relaxed);
        return style >= 0 ? Style(style) : Current();
    }

    bool Replace(uint64_t guestHash, uint32_t width, uint32_t height, uint32_t levels,
        const std::function<std::vector<uint32_t>()>& guestBase, gpu::Texture*& texture, uint64_t& hostHash)
    {
        const Texture* known = Find(guestHash);
        Style style = Current();
        bool draw = known != nullptr && draw::Drawn(known->glyph, style) && draw::FontLoaded();
        uint64_t wanted = draw ? Salted(guestHash, style) : guestHash;
        if (texture != nullptr && hostHash == wanted)
            return draw;

        // Our RGBA8 texture is not the guest's format: drop it before anything else is uploaded in its place.
        if (texture != nullptr)
            for (Style other : DrawnStyles)
                if (Find(Salted(hostHash, other)) != nullptr)
                {
                    gpu::DestroyTexture(texture);
                    texture = nullptr;
                    hostHash = 0;
                    break;
                }
        if (!draw)
            return false;

        std::vector<std::vector<uint32_t>> image;
        if (known->cells.empty())
        {
            // The Bold look draws a button where the game's was: the same size on screen as the game's own picture,
            // whatever share of its texture that is (SSA's marks, START pill and BACK pill differ).
            std::optional<draw::Box> inside;
            // The pad, the stick and the keyboard's arrows keep the whole texture, as in the Classic look.
            if (draw::CurrentLook() == Look::Bold && !known->plate && guestBase && known->glyph != Glyph::Controller &&
                known->glyph != Glyph::RightStick && known->glyph != Glyph::ArrowsLeftRight &&
                known->glyph != Glyph::ArrowsUpDown)
                inside = draw::Ink(guestBase(), width, height);
            image = draw::Draw(known->glyph, style, width, height, levels, known->flipped, known->plate, inside);
        }
        else
        {
            std::vector<uint32_t> base = guestBase();
            if (base.size() != size_t(width) * height)
            {
                static std::atomic<bool> warned;
                if (!warned.exchange(true))
                    fprintf(
                        stderr, "[glyphs] %s: its format cannot be read here: the game's glyphs stay\n", known->name);
                return false;
            }
            image = draw::DrawAtlas(*known, style, base, width, height, levels);
        }
        static std::atomic<uint32_t> logged;
        if (logged.fetch_add(1) < 64)
            fprintf(stderr, "[glyphs] %s drawn as %s\n", known->name, StyleName(style));
        if (texture != nullptr)
            gpu::DestroyTexture(texture);
        texture = gpu::CreateTexture(
            { .width = width, .height = height, .mipLevels = levels, .format = gpu::Format::R8G8B8A8_UNORM });
        for (uint32_t level = 0; level < levels; level++)
            gpu::UploadTexture(texture, image[level].data(), std::max(width >> level, 1u) * 4, level);
        hostHash = wanted;
        return true;
    }

    bool HidesDraw(uint32_t count, const void* indices)
    {
        return draw::FontLoaded() && HidesDraw(game::Current().glyphTextures, Current(), count, indices);
    }

    PromptPart PromptPartOf(uint32_t count, const void* indices, uint64_t& hash)
    {
        return draw::FontLoaded() ? PromptPartOf(g_prompts, Current(), count, indices, hash) : PromptPart::None;
    }

    const Prompt* PromptOf(uint32_t faceCount, uint64_t faceHash, uint32_t lettersCount, uint64_t lettersHash)
    {
        return Current() == Style::Xbox360 ? nullptr
                                           : PromptOf(g_prompts, faceCount, faceHash, lettersCount, lettersHash);
    }

    int UvMatrix(uint64_t vertexShader, std::span<const uint64_t> glyphHashes)
    {
        return UvMatrix(game::Current().glyphTextures, vertexShader, glyphHashes);
    }
}
