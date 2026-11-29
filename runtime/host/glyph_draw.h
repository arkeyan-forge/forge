#pragma once

// Drawing the button glyphs (glyphs.h's styles and cells) with the embedded Bungee, tied to no host: the Xbox host's
// renderer (glyphs.cpp) and the Wii host's texture decoders share it.
#include "host/glyphs.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace glyphs::draw
{
    inline constexpr size_t KeyCount = 22; // the keycaps' labels, in g_keyActions' order (host/settings.h)

    bool LoadFont(); // false: the font does not load and nothing is drawn
    bool FontLoaded();
    void SetKey(size_t index, std::string label);
    const std::string& Key(size_t index);

    // RGBA8 levels of a whole-texture glyph; `plate`: centred, at 4/5 of the size, on an opaque dark plate.
    std::vector<std::vector<uint32_t>> Draw(
        Glyph glyph, Style style, uint32_t width, uint32_t height, uint32_t levels, bool flipped, bool plate = false);
    // One RGBA8 picture of `glyph` (`cell`: shaped for a font atlas's square cell).
    std::vector<uint32_t> Picture(Glyph glyph, Style style, uint32_t width, uint32_t height, bool cell);
    // RGBA8 levels of an atlas: `base` (the game's base level, R in the low byte) with its cells redrawn.
    std::vector<std::vector<uint32_t>> DrawAtlas(const Texture& atlas, Style style, const std::vector<uint32_t>& base,
        uint32_t width, uint32_t height, uint32_t levels);
}
