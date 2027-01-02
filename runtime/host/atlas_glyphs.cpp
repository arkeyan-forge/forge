#include "atlas_glyphs.h"
#include "host/glyph_draw.h"
#include <SDL3/SDL.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace wii::glyphs
{
    namespace
    {
        using ::glyphs::Style;

        std::span<const Atlas> g_atlases;
        std::atomic<Style> g_style{ Style::Keyboard };
        std::atomic<bool> g_drawn{ true };
        std::atomic<uint32_t> g_generation{ 1 };
        bool g_auto = true;
        bool g_used = false; // a device was used: opening a pad no longer switches
        std::mutex g_drawMutex;

        const char* StyleName(Style style)
        {
            static const char* const Names[] = { "xbox360", "xboxone", "playstation", "nintendo", "keyboard",
                "playstation3" };
            return Names[size_t(style)];
        }

        void Select(Style style, bool drawn)
        {
            // The Xbox 360 pad gets the Xbox buttons the style draws (the game's own pictures are the Wii's).
            if (style == Style::Xbox360)
                style = Style::XboxOne;
            const bool changed = g_style.exchange(style) != style;
            const bool shown = g_drawn.exchange(drawn) != drawn;
            if (changed || shown)
            {
                g_generation.fetch_add(1);
                fprintf(stderr, "[glyphs] %s\n", drawn ? StyleName(style) : "the game's own");
            }
        }

        Style PadStyle(SDL_Gamepad* gamepad)
        {
            switch (gamepad != nullptr ? SDL_GetGamepadType(gamepad) : SDL_GAMEPAD_TYPE_UNKNOWN)
            {
            case SDL_GAMEPAD_TYPE_PS3: return Style::PlayStation3;
            case SDL_GAMEPAD_TYPE_PS4:
            case SDL_GAMEPAD_TYPE_PS5: return Style::PlayStation;
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Style::Nintendo;
            default: return Style::XboxOne;
            }
        }

        // The keys that press the Classic's buttons (video.cpp, HostKeyboard), in the keycaps' order: A, B, X, Y (the
        // pad's west and north buttons: the Classic's y and x), Start, Back, LB, RB, LT, RT, the left stick. They are
        // read by position, so each keycap names its key on the player's layout (AZERTY: Q is A).
        void SetKeys()
        {
            static constexpr SDL_Scancode Keys[] = { SDL_SCANCODE_RETURN, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_Y,
                SDL_SCANCODE_X, SDL_SCANCODE_EQUALS, SDL_SCANCODE_MINUS, SDL_SCANCODE_Z, SDL_SCANCODE_C, SDL_SCANCODE_Q,
                SDL_SCANCODE_E, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT };
            for (size_t i = 0; i < std::size(Keys); i++)
                ::glyphs::draw::SetKey(
                    i, ::glyphs::KeycapLabel(SDL_GetKeyName(SDL_GetKeyFromScancode(Keys[i], SDL_KMOD_NONE, false)),
                           SDL_GetKeyName(SDL_GetKeyFromScancode(Keys[i], SDL_KMOD_SHIFT, false)),
                           SDL_GetScancodeName(Keys[i])));
        }

        const Atlas* Find(uint64_t hash, uint32_t width, uint32_t height, const uint8_t* rgba)
        {
            for (const Atlas& atlas : g_atlases)
                if (atlas.hash == hash && atlas.width == width && atlas.height == height)
                    return &atlas;
            for (const Atlas& atlas : g_atlases)
                if (atlas.rows != 0 && atlas.width == width && atlas.height == height &&
                    atlas.rows == RowsHash(atlas.cells, width, height, rgba))
                    return &atlas;
            return nullptr;
        }
    }

    void Register(std::span<const Atlas> atlases) { g_atlases = atlases; }

    void Configure(std::string_view setting)
    {
        if (!::glyphs::draw::FontLoaded() && !::glyphs::draw::LoadFont())
            fprintf(stderr, "[glyphs] the embedded font does not load: the game's own pictures stay\n");
        SetKeys();
        g_auto = setting.empty() || setting == "auto";
        if (setting == "wii")
        {
            Select(Style::XboxOne, false);
            return;
        }
        Style style = Style::Keyboard; // auto: until a pad is opened or used
        for (Style named : { Style::Xbox360, Style::XboxOne, Style::PlayStation, Style::Nintendo, Style::Keyboard,
                 Style::PlayStation3 })
            if (setting == StyleName(named))
                style = named;
        if (setting == "xbox")
            style = Style::XboxOne;
        Select(style, true);
    }

    void SetKeycaps(std::span<const std::string> labels)
    {
        std::lock_guard lock(g_drawMutex);
        for (size_t i = 0; i < labels.size(); i++)
            ::glyphs::draw::SetKey(i, labels[i]);
        g_generation.fetch_add(1);
    }

    void OnEvent(const SDL_Event& event, SDL_Gamepad* gamepad)
    {
        if (!g_auto)
            return;
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
            g_used = true;
            Select(Style::Keyboard, true);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            g_used = true;
            Select(PadStyle(gamepad), true);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event.gaxis.value > 16000 || event.gaxis.value < -16000)
            {
                g_used = true;
                Select(PadStyle(gamepad), true);
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!g_used)
                Select(PadStyle(gamepad), true);
            break;
        default: break;
        }
    }

    ::glyphs::Style Current() { return g_style.load(std::memory_order_relaxed); }
    bool Drawn() { return g_drawn.load(std::memory_order_relaxed); }
    uint32_t Generation() { return g_generation.load(std::memory_order_relaxed); }

    bool Candidate(uint32_t width, uint32_t height)
    {
        for (const Atlas& atlas : g_atlases)
            if (atlas.width == width && atlas.height == height)
                return true;
        return false;
    }

    uint64_t Hash(const uint8_t* encoded, size_t size) { return XXH3_64bits(encoded, size); }

    uint64_t RowsHash(std::span<const ::glyphs::Cell> cells, uint32_t width, uint32_t height, const uint8_t* rgba)
    {
        uint32_t top = height, bottom = 0;
        for (const ::glyphs::Cell& cell : cells)
            top = std::min<uint32_t>(top, cell.y0), bottom = std::max<uint32_t>(bottom, cell.y1 + 1u);
        bottom = std::min(bottom, height);
        return top < bottom ? XXH3_64bits(rgba + size_t(top) * width * 4, size_t(bottom - top) * width * 4) : 0;
    }

    namespace
    {
        std::vector<uint32_t> DrawCells(const Atlas& atlas, std::span<const ::glyphs::Cell> cells,
            const std::vector<uint32_t>& base, uint32_t width, uint32_t height)
        {
            const ::glyphs::Texture texture{ .hash = atlas.hash,
                .name = "atlas",
                .glyph = ::glyphs::Glyph::A,
                .cells = cells,
                .flipped = atlas.flipped,
                .over = atlas.over };
            std::lock_guard lock(g_drawMutex); // the font's scratch state is shared by the renderers' threads
            auto levels = ::glyphs::draw::DrawAtlas(texture, Current(), base, width, height, 1);
            // Its intensity is the drawn alpha, in the channels that hold it, in the cells and the pixel cleared around
            // them. The rest stays the game's.
            if (atlas.coverage)
                for (const ::glyphs::Cell& cell : cells)
                    for (uint32_t y = cell.y0 - std::min<uint32_t>(cell.y0, 1); y < std::min(cell.y1 + 2u, height); y++)
                        for (uint32_t x = cell.x0 - std::min<uint32_t>(cell.x0, 1); x < std::min(cell.x1 + 2u, width);
                            x++)
                        {
                            const size_t at = size_t(y) * width + x;
                            const uint32_t intensity = (levels[0][at] >> 24) * 0x01010101u;
                            levels[0][at] = (intensity & atlas.channels) | (base[at] & ~atlas.channels);
                        }
            return std::move(levels[0]);
        }

        // `from` as a bilinear sampler shows it, `Larger` times as wide and high.
        std::vector<uint32_t> Enlarge(std::span<const uint32_t> from, uint32_t width, uint32_t height)
        {
            std::vector<uint32_t> to(from.size() * Larger * Larger);
            const auto place = [](uint32_t at, uint32_t size) {
                const float position = std::clamp((float(at) + 0.5f) / Larger - 0.5f, 0.0f, float(size - 1));
                const uint32_t low = uint32_t(position);
                return std::tuple(low, std::min(low + 1, size - 1), position - float(low));
            };
            for (uint32_t y = 0; y < height * Larger; y++)
            {
                const auto [top, bottom, down] = place(y, height);
                for (uint32_t x = 0; x < width * Larger; x++)
                {
                    const auto [left, right, across] = place(x, width);
                    uint32_t texel = 0;
                    for (uint32_t shift = 0; shift < 32; shift += 8)
                    {
                        const auto channel = [&](uint32_t u, uint32_t v) {
                            return float(from[size_t(v) * width + u] >> shift & 0xFF);
                        };
                        const float above = std::lerp(channel(left, top), channel(right, top), across);
                        const float below = std::lerp(channel(left, bottom), channel(right, bottom), across);
                        texel |= uint32_t(std::lround(std::lerp(above, below, down))) << shift;
                    }
                    to[size_t(y) * width * Larger + x] = texel;
                }
            }
            return to;
        }
    }

    bool Redraw(uint64_t hash, uint32_t width, uint32_t height, uint8_t* rgba)
    {
        if (!Drawn() || !::glyphs::draw::FontLoaded())
            return false;
        const Atlas* atlas = Find(hash, width, height, rgba);
        if (atlas == nullptr)
            return false;
        std::vector<uint32_t> base(size_t(width) * height);
        std::memcpy(base.data(), rgba, base.size() * 4);
        const auto mirror = [&](std::vector<uint32_t>& texels) {
            for (auto row = texels.begin(); row != texels.end(); row += width)
                std::reverse(row, row + width);
        };
        if (atlas->card)
        {
            mirror(base);
            for (const ::glyphs::Cell& cell : atlas->cells)
                for (uint32_t y = cell.y0; y <= cell.y1; y++)
                    std::fill_n(&base[size_t(y) * width + cell.x0], cell.x1 + 1u - cell.x0, 0xFFFFFFFF);
        }
        std::vector<uint32_t> drawn = DrawCells(*atlas, atlas->cells, base, width, height);
        if (atlas->card)
            mirror(drawn);
        std::memcpy(rgba, drawn.data(), drawn.size() * 4);
        return true;
    }

    std::vector<uint32_t> RedrawLarger(uint64_t hash, uint32_t width, uint32_t height, std::span<const uint32_t> rgba)
    {
        if (!Drawn() || !::glyphs::draw::FontLoaded())
            return {};
        const Atlas* atlas = Find(hash, width, height, reinterpret_cast<const uint8_t*>(rgba.data()));
        if (atlas == nullptr)
            return {};
        std::vector<::glyphs::Cell> cells(atlas->cells.begin(), atlas->cells.end());
        std::vector<uint32_t> base(rgba.begin(), rgba.end());
        for (::glyphs::Cell& cell : cells)
        {
            // The soft edge of the game's picture goes too: a pixel around the cell, before it spreads over `Larger`.
            if (!atlas->over)
                for (uint32_t y = std::max(cell.y0, uint16_t(1)) - 1u; y <= std::min(cell.y1 + 1u, height - 1); y++)
                    for (uint32_t x = std::max(cell.x0, uint16_t(1)) - 1u; x <= std::min(cell.x1 + 1u, width - 1); x++)
                        base[size_t(y) * width + x] = 0;
            cell.x0 = uint16_t(cell.x0 * Larger);
            cell.y0 = uint16_t(cell.y0 * Larger);
            cell.x1 = uint16_t((cell.x1 + 1) * Larger - 1);
            cell.y1 = uint16_t((cell.y1 + 1) * Larger - 1);
        }
        return DrawCells(*atlas, cells, Enlarge(base, width, height), width * Larger, height * Larger);
    }
}
