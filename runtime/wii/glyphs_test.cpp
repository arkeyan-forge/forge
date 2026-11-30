// The Wii host's button glyphs (wii/glyphs.h) on a synthetic atlas: only listed textures and only their cells change,
// a coverage page gets the pictures' alpha as its intensity, the game's own pictures stay untouched, the generation
// follows the style.
#include "wii/glyphs.h"
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    int g_checks = 0, g_failures = 0;

    void Check(bool ok, const char* what)
    {
        g_checks++;
        if (!ok)
        {
            g_failures++;
            printf("FAIL %s\n", what);
        }
    }

    constexpr uint32_t Size = 64;
    constexpr glyphs::Cell Cells[] = { { glyphs::Glyph::A, 8, 8, 31, 31 } };
    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x1111, Size, Size, Cells, false },
        { 0x2222, Size, Size, Cells, true },
    };

    std::vector<uint8_t> Page(uint8_t value) { return std::vector<uint8_t>(Size * Size * 4, value); }

    bool Inside(uint32_t x, uint32_t y) { return x >= 7 && x <= 32 && y >= 7 && y <= 32; }

    bool OutsideUnchanged(const std::vector<uint8_t>& page, uint8_t value)
    {
        for (uint32_t y = 0; y < Size; y++)
            for (uint32_t x = 0; x < Size; x++)
                if (!Inside(x, y))
                    for (int c = 0; c < 4; c++)
                        if (page[(y * Size + x) * 4 + c] != value)
                            return false;
        return true;
    }

    bool InsideChanged(const std::vector<uint8_t>& page, uint8_t value)
    {
        for (uint32_t y = 8; y <= 31; y++)
            for (uint32_t x = 8; x <= 31; x++)
                for (int c = 0; c < 4; c++)
                    if (page[(y * Size + x) * 4 + c] != value)
                        return true;
        return false;
    }
}

int main()
{
    wii::glyphs::Register(Atlases);
    Check(wii::glyphs::Candidate(Size, Size), "a registered size is a candidate");
    Check(!wii::glyphs::Candidate(32, 32), "another size is not");
    const uint8_t bytes[4] = { 1, 2, 3, 4 };
    Check(wii::glyphs::Hash(bytes, 4) != wii::glyphs::Hash(bytes, 3), "the hash follows the bytes");

    wii::glyphs::Configure("playstation");
    Check(wii::glyphs::Current() == glyphs::Style::PlayStation && wii::glyphs::Drawn(), "the setting picks the style");
    const uint32_t first = wii::glyphs::Generation();

    std::vector<uint8_t> colour = Page(0x40);
    Check(wii::glyphs::Redraw(0x1111, Size, Size, colour.data()), "a listed colour page is redrawn");
    Check(InsideChanged(colour, 0x40), "its cell holds the picture");
    Check(OutsideUnchanged(colour, 0x40), "the rest stays the game's");

    std::vector<uint8_t> coverage = Page(0x40);
    Check(wii::glyphs::Redraw(0x2222, Size, Size, coverage.data()), "a listed coverage page is redrawn");
    bool grey = true;
    for (size_t i = 0; i < coverage.size(); i += 4)
        grey =
            grey && coverage[i] == coverage[i + 1] && coverage[i] == coverage[i + 2] && coverage[i] == coverage[i + 3];
    Check(grey, "a coverage page keeps one intensity in every channel");
    Check(InsideChanged(coverage, 0x40) && OutsideUnchanged(coverage, 0x40), "only its cell changes");

    std::vector<uint8_t> other = Page(0x40);
    Check(!wii::glyphs::Redraw(0x3333, Size, Size, other.data()), "an unlisted texture is left alone");
    Check(!wii::glyphs::Redraw(0x1111, 32, 32, other.data()), "a listed hash at another size is left alone");
    Check(!InsideChanged(other, 0x40), "its pixels are untouched");

    wii::glyphs::Configure("keyboard");
    Check(wii::glyphs::Generation() != first, "a change of style bumps the generation");
    std::vector<uint8_t> keys = Page(0x40);
    Check(wii::glyphs::Redraw(0x1111, Size, Size, keys.data()) && keys != colour, "the keyboard draws its own picture");

    const uint32_t beforeGame = wii::glyphs::Generation();
    wii::glyphs::Configure("wii");
    Check(
        !wii::glyphs::Drawn() && wii::glyphs::Generation() != beforeGame, "the game's own pictures, a new generation");
    std::vector<uint8_t> game = Page(0x40);
    Check(!wii::glyphs::Redraw(0x1111, Size, Size, game.data()) && !InsideChanged(game, 0x40),
        "with the game's own pictures nothing is redrawn");

    printf("wii glyphs test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
