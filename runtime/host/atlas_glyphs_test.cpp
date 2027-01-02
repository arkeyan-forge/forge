// The Wii host's button glyphs (wii/glyphs.h) on a synthetic atlas: only listed textures and only their cells change,
// a coverage page gets the pictures' alpha as its intensity, the game's own pictures stay untouched, the generation
// follows the style, the keycaps name the keys on the player's layout.
#include "atlas_glyphs.h"
#include "host/glyph_draw.h"
#include <algorithm>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// SDL's own keymap (static SDL, src/events/SDL_keymap_c.h): stands in for a layout the platform would report.
struct SDL_Keymap;
extern "C" SDL_Keymap* SDL_CreateKeymap(bool autoRelease);
extern "C" void SDL_SetKeymapEntry(SDL_Keymap* keymap, SDL_Scancode scancode, SDL_Keymod modstate, SDL_Keycode keycode);
extern "C" void SDL_SetKeymap(SDL_Keymap* keymap, bool sendEvent);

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
    constexpr glyphs::Cell Upright[] = { { glyphs::Glyph::LeftTrigger, 4, 4, 43, 27 } };
    constexpr glyphs::Cell Turned[] = { { glyphs::Glyph::LeftTrigger, 4, 4, 27, 43, true } };
    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x4444, Size, Size, Upright, false },
        { 0x5555, Size, Size, Turned, false },
        { 0x6666, Size, Size, Upright, false, true },
        { 0x1111, Size, Size, Cells, false },
        { 0x2222, Size, Size, Cells, true },
        { 0x7777, Size, Size, Cells, false, false, true },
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

    const std::vector<uint32_t> flat(Size * Size, 0x40404040);
    const std::vector<uint32_t> larger = wii::glyphs::RedrawLarger(0x1111, Size, Size, flat);
    constexpr uint32_t Wide = Size * wii::glyphs::Larger;
    Check(larger.size() == size_t(Wide) * Wide, "a page is redrawn larger");
    bool changed = false, kept = true;
    for (uint32_t y = 0; y < Wide; y++)
        for (uint32_t x = 0; x < Wide; x++)
        {
            const uint32_t u = x / wii::glyphs::Larger, v = y / wii::glyphs::Larger;
            const bool same = larger[size_t(y) * Wide + x] == 0x40404040;
            if (u >= 6 && u <= 33 && v >= 6 && v <= 33) // the cell, the pixel cleared around it, half of the next
                changed |= !same;
            else
                kept &= same;
        }
    Check(changed && kept, "only its enlarged cell changes");
    Check(wii::glyphs::RedrawLarger(0x3333, Size, Size, flat).empty(), "an unlisted texture is not enlarged");

    std::vector<uint8_t> coverage = Page(0x40);
    Check(wii::glyphs::Redraw(0x2222, Size, Size, coverage.data()), "a listed coverage page is redrawn");
    bool grey = true;
    for (size_t i = 0; i < coverage.size(); i += 4)
        grey =
            grey && coverage[i] == coverage[i + 1] && coverage[i] == coverage[i + 2] && coverage[i] == coverage[i + 3];
    Check(grey, "a coverage page keeps one intensity in every channel");
    Check(InsideChanged(coverage, 0x40) && OutsideUnchanged(coverage, 0x40), "only its cell changes");

    // A page of three coverages, one a channel: the letters' outline and shadow, and its alpha, stay the game's.
    wii::glyphs::Atlas oneChannel = Atlases[4];
    oneChannel.hash = 0x9999;
    oneChannel.channels = 0x000000FF;
    wii::glyphs::Register({ &oneChannel, 1 });
    std::vector<uint8_t> three = Page(0x40);
    for (size_t i = 3; i < three.size(); i += 4)
        three[i] = 0xFF;
    const std::vector<uint8_t> original = three;
    Check(wii::glyphs::Redraw(0x9999, Size, Size, three.data()), "a page with its coverage in one channel is redrawn");
    bool red = false, others = true;
    for (size_t i = 0; i < three.size(); i++)
        (i % 4 == 0 ? red : others) = i % 4 == 0 ? red || three[i] != original[i] : others && three[i] == original[i];
    Check(red && others, "only that channel of its cell changes");
    wii::glyphs::Register(Atlases);

    // A card, stored mirrored: the cell's place is the one seen, and the game's letters in it are blanked.
    const glyphs::Cell seen[] = { { glyphs::Glyph::RightTrigger, 40, 8, 63, 31 } };
    const wii::glyphs::Atlas card{
        .hash = 0xAAAA, .width = Size, .height = Size, .cells = seen, .over = true, .card = true
    };
    wii::glyphs::Register({ &card, 1 });
    std::vector<uint8_t> carded = Page(0x40);
    Check(wii::glyphs::Redraw(0xAAAA, Size, Size, carded.data()), "a card is redrawn");
    bool blank = true, outside = true;
    for (uint32_t y = 0; y < Size; y++)
        for (uint32_t x = 0; x < Size; x++)
        {
            const uint8_t* texel = &carded[(size_t(y) * Size + x) * 4];
            if (x <= Size - 1 - 40 && y >= 8 && y <= 31)
                blank &= texel[3] == 0xFF;
            else
                outside &= texel[0] == 0x40;
        }
    Check(blank && outside, "in the mirrored place, opaque, and nowhere else");
    wii::glyphs::Register(Atlases);

    // Another page around the same cells: known by their rows, once the atlas says what they hold.
    std::vector<uint8_t> letters = Page(0x40);
    std::fill(letters.end() - ptrdiff_t(Size) * 4, letters.end(), uint8_t(0x99));
    std::vector<uint8_t> strange = letters;
    Check(
        !wii::glyphs::Redraw(0x8888, Size, Size, letters.data()), "without the rows' hash another page is left alone");
    wii::glyphs::Atlas byRows = Atlases[0];
    byRows.rows = wii::glyphs::RowsHash(byRows.cells, Size, Size, Page(0x40).data());
    wii::glyphs::Register({ &byRows, 1 });
    Check(wii::glyphs::Redraw(0x8888, Size, Size, letters.data()) && InsideChanged(letters, 0x40) &&
              letters.back() == 0x99,
        "a page with the same rows of cells is redrawn");
    strange[size_t(byRows.cells[0].y0) * Size * 4] ^= 1;
    Check(!wii::glyphs::Redraw(0x8888, Size, Size, strange.data()), "one whose rows differ is not");
    wii::glyphs::Register(Atlases);

    std::vector<uint8_t> model = Page(0xFF);
    Check(wii::glyphs::Redraw(0x7777, Size, Size, model.data()) && InsideChanged(model, 0xFF),
        "a model's texture is drawn over");
    bool opaque = true;
    for (size_t i = 3; i < model.size(); i += 4)
        opaque = opaque && model[i] == 0xFF;
    Check(opaque && model[(8 * Size + 8) * 4] == 0xFF, "the game's pixels stay around the picture");

    std::vector<uint8_t> other = Page(0x40);
    Check(!wii::glyphs::Redraw(0x3333, Size, Size, other.data()), "an unlisted texture is left alone");
    Check(!wii::glyphs::Redraw(0x1111, 32, 32, other.data()), "a listed hash at another size is left alone");
    Check(!InsideChanged(other, 0x40), "its pixels are untouched");

    wii::glyphs::Configure("keyboard");
    Check(wii::glyphs::Generation() != first, "a change of style bumps the generation");
    std::vector<uint8_t> keys = Page(0x40);
    Check(wii::glyphs::Redraw(0x1111, Size, Size, keys.data()) && keys != colour, "the keyboard draws its own picture");

    // A cell the game stores on its side gets the same picture, turned clockwise.
    std::vector<uint8_t> upright = Page(0x40), turned = Page(0x40);
    wii::glyphs::Redraw(0x4444, Size, Size, upright.data());
    wii::glyphs::Redraw(0x5555, Size, Size, turned.data());
    bool same = true;
    for (uint32_t y = 0; y < 24; y++)
        for (uint32_t x = 0; x < 40; x++)
            same = same && std::memcmp(&upright[((4 + y) * Size + 4 + x) * 4],
                               &turned[((4 + x) * Size + 4 + 23 - y) * 4], 4) == 0;
    Check(same && upright != turned, "a turned cell holds the picture turned clockwise");

    std::vector<uint8_t> flipped = Page(0x40);
    wii::glyphs::Redraw(0x6666, Size, Size, flipped.data());
    same = true;
    for (uint32_t y = 0; y < 24; y++)
        same =
            same && std::memcmp(&upright[((4 + y) * Size + 4) * 4], &flipped[((27 - y) * Size + 4) * 4], 40 * 4) == 0;
    Check(same && upright != flipped, "a picture stored upside down is redrawn upside down");

    const uint32_t beforeGame = wii::glyphs::Generation();
    wii::glyphs::Configure("wii");
    Check(
        !wii::glyphs::Drawn() && wii::glyphs::Generation() != beforeGame, "the game's own pictures, a new generation");
    std::vector<uint8_t> game = Page(0x40);
    Check(!wii::glyphs::Redraw(0x1111, Size, Size, game.data()) && !InsideChanged(game, 0x40),
        "with the game's own pictures nothing is redrawn");

    // AZERTY: the keys are read by position, so the L trigger's key (Q's place) is labelled A, ZL's (Z) W, minus's ')'.
    SDL_Keymap* azerty = SDL_CreateKeymap(true);
    struct Moved
    {
        SDL_Scancode scancode;
        SDL_Keycode plain, shifted; // SDL names a letter key by its shifted, capital keycode
    };
    const Moved Keys[] = { { SDL_SCANCODE_Q, SDLK_A, 'A' }, { SDL_SCANCODE_Z, SDLK_W, 'W' },
        { SDL_SCANCODE_MINUS, SDLK_RIGHTPAREN, 0xB0 } };
    for (const Moved& key : Keys)
    {
        SDL_SetKeymapEntry(azerty, key.scancode, SDL_KMOD_NONE, key.plain);
        SDL_SetKeymapEntry(azerty, key.scancode, SDL_KMOD_SHIFT, key.shifted);
    }
    SDL_SetKeymap(azerty, false);
    wii::glyphs::Configure("keyboard");
    namespace draw = glyphs::draw;
    Check(draw::Key(8) == "A" && draw::Key(6) == "W" && draw::Key(5) == ")", "the keycaps follow the layout");
    Check(draw::Key(2) == "Y" && draw::Key(3) == "X" && draw::Key(4) == "=" && draw::Key(7) == "C" &&
              draw::Key(9) == "E" && draw::Key(10) == "Up",
        "the other keys keep their names");
#ifdef __APPLE__
    Check(draw::Key(0) == "↩" && draw::Key(1) == "⌫", "a Mac's Return and Delete are symbols");
#else
    Check(draw::Key(0) == "Enter" && draw::Key(1) == "Bksp", "Enter and Backspace, shortened");
#endif
    SDL_SetKeymap(nullptr, false);
    const uint32_t before = wii::glyphs::Generation();
    const std::string rebound[] = { "K" };
    wii::glyphs::SetKeycaps(rebound);
    Check(draw::Key(0) == "K" && draw::Key(6) == "W" && wii::glyphs::Generation() != before,
        "a rebound key draws the atlases again");

    printf("wii glyphs test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
