#pragma once

// Drawing the button glyphs (glyphs.h's styles and cells) with the embedded Bungee, tied to no host: the Xbox host's
// renderer (glyphs.cpp) and the Wii host's texture decoders share it.
#include "host/glyphs.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace glyphs::draw
{
    inline constexpr size_t KeyCount = 22; // the keycaps' labels, in g_keyActions' order (host/settings.h)

    bool LoadFont(); // false: the font does not load and nothing is drawn
    bool FontLoaded();
    void SetKey(size_t index, std::string label);
    const std::string& Key(size_t index);
    // The look every picture is drawn in (Classic until set): the game's, before anything is drawn.
    void SetLook(Look look);
    Look CurrentLook();
    // Whether `glyph` is ours for `style` in the look in use: the Classic look leaves the Xbox 360 style to the game and
    // draws the Controls page's pad for the keyboard only; the arrows are the keyboard's in every look.
    bool Drawn(Glyph glyph, Style style);

    // Pixels of a texture's base level, inclusive, in stored rows.
    struct Box
    {
        uint32_t x0, y0, x1, y1;
    };
    // The box of the game's own picture in its texture: the pixels at least half opaque of `base` (RGBA8, R low).
    std::optional<Box> Ink(const std::vector<uint32_t>& base, uint32_t width, uint32_t height);

    // RGBA8 levels of a whole-texture glyph; `plate`: centred, at 4/5 of the size, on an opaque dark plate; `inside`:
    // drawn in that box only (where the game's picture was), the rest left clear.
    std::vector<std::vector<uint32_t>> Draw(Glyph glyph, Style style, uint32_t width, uint32_t height, uint32_t levels,
        bool flipped, bool plate = false, const std::optional<Box>& inside = std::nullopt);
    // One RGBA8 picture of `glyph` (`cell`: shaped for a font atlas's square cell).
    std::vector<uint32_t> Picture(Glyph glyph, Style style, uint32_t width, uint32_t height, bool cell);
    // The coverage (0 to 1) of `text` in the font, row by row in a `width` x `height` picture: centred at (cx, cy), at
    // most `maxWidth` by `maxHeight` (no taller than a capital). All 0 when the font is not loaded.
    std::vector<float> TextCoverage(
        uint32_t width, uint32_t height, const std::string& text, float cx, float cy, float maxWidth, float maxHeight);
    // RGBA8 levels of an atlas: `base` (the game's base level, R in the low byte) with its cells redrawn.
    std::vector<std::vector<uint32_t>> DrawAtlas(const Texture& atlas, Style style, const std::vector<uint32_t>& base,
        uint32_t width, uint32_t height, uint32_t levels);
}
