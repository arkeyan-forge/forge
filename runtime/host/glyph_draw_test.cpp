// The looks of our button pictures (host/glyph_draw.h): the Classic look leaves the Xbox 360 style to the game and
// draws the Controls page's pad for the keyboard only; the Bold look draws every picture in every style, each face
// button in its own colour, and the pad with the style's buttons where the 360's were. No SDL, no game data:
// ./ArkeyanGlyphDrawTest
#include "host/glyph_draw.h"
#include <cstdio>

using namespace glyphs;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    uint32_t Channel(uint32_t pixel, int index) { return (pixel >> (index * 8)) & 0xFF; }

    // The mean colour (0 R, 1 G, 2 B) of the opaque pixels.
    double Mean(const std::vector<uint32_t>& picture, int index)
    {
        double sum = 0;
        int count = 0;
        for (uint32_t pixel : picture)
            if (Channel(pixel, 3) == 255)
            {
                sum += Channel(pixel, index);
                count++;
            }
        return count > 0 ? sum / count : 0;
    }

    uint32_t At(const std::vector<uint32_t>& picture, uint32_t width, uint32_t x, uint32_t y)
    {
        return picture[size_t(y) * width + x];
    }
}

int main()
{
    EXPECT(draw::LoadFont());
    EXPECT(draw::CurrentLook() == Look::Classic); // every game but those that ask

    // Classic: the game's own Xbox 360 pictures, the pad for the keyboard only, the arrows for the keyboard only.
    EXPECT(!draw::Drawn(Glyph::A, Style::Xbox360));
    EXPECT(draw::Drawn(Glyph::A, Style::PlayStation));
    EXPECT(!draw::Drawn(Glyph::Controller, Style::PlayStation));
    EXPECT(draw::Drawn(Glyph::Controller, Style::Keyboard));
    EXPECT(!draw::Drawn(Glyph::ArrowsUpDown, Style::XboxOne));
    std::vector<uint32_t> classic = draw::Picture(Glyph::A, Style::XboxOne, 64, 64, false);

    draw::SetLook(Look::Bold);
    EXPECT(draw::Drawn(Glyph::A, Style::Xbox360));
    EXPECT(draw::Drawn(Glyph::Start, Style::Xbox360));
    EXPECT(draw::Drawn(Glyph::Controller, Style::Xbox360));
    EXPECT(draw::Drawn(Glyph::Controller, Style::Nintendo));
    EXPECT(!draw::Drawn(Glyph::ArrowsLeftRight, Style::PlayStation)); // the pads keep the game's blue arrows
    EXPECT(draw::Drawn(Glyph::ArrowsLeftRight, Style::Keyboard));

    std::vector<uint32_t> bold = draw::Picture(Glyph::A, Style::XboxOne, 64, 64, false);
    EXPECT(bold != classic);
    // Each face button in its colour: Xbox A green, B red, X blue; PlayStation's cross blue.
    std::vector<uint32_t> a = draw::Picture(Glyph::A, Style::Xbox360, 64, 64, false);
    std::vector<uint32_t> b = draw::Picture(Glyph::B, Style::Xbox360, 64, 64, false);
    std::vector<uint32_t> x = draw::Picture(Glyph::X, Style::Xbox360, 64, 64, false);
    std::vector<uint32_t> cross = draw::Picture(Glyph::A, Style::PlayStation, 64, 64, false);
    EXPECT(Mean(a, 1) > Mean(a, 0) && Mean(a, 1) > Mean(a, 2));
    EXPECT(Mean(b, 0) > Mean(b, 1) && Mean(b, 0) > Mean(b, 2));
    EXPECT(Mean(x, 2) > Mean(x, 0) && Mean(x, 2) > Mean(x, 1));
    EXPECT(Mean(cross, 2) > Mean(cross, 0));
    // A thick ink outline: dark at the rim, the corners left clear.
    uint32_t rim = At(a, 64, 32, 3);
    EXPECT(Channel(rim, 3) == 255 && Channel(rim, 0) < 60 && Channel(rim, 1) < 60);
    EXPECT(Channel(At(a, 64, 0, 0), 3) == 0);

    // The Controls page's pad for a pad style: the style's buttons where the 360's were (A at (192.5, 108.5) of 256),
    // not the keyboard's keycaps.
    std::vector<uint32_t> pad = draw::Picture(Glyph::Controller, Style::Xbox360, 256, 256, false);
    std::vector<uint32_t> keys = draw::Picture(Glyph::Controller, Style::Keyboard, 256, 256, false);
    uint32_t button = At(pad, 256, 192, 112);
    EXPECT(Channel(button, 1) > Channel(button, 0) && Channel(button, 1) > Channel(button, 2)); // A's green
    EXPECT(pad != keys);
    EXPECT(pad != draw::Picture(Glyph::Controller, Style::PlayStation, 256, 256, false));

    // Where the game's picture was: the box of its half-opaque pixels (a soft shadow left out), and ours drawn there only.
    std::vector<uint32_t> game(64 * 64, 0x20000000u); // a faint shadow everywhere
    for (uint32_t row = 20; row <= 43; row++)
        for (uint32_t column = 4; column <= 59; column++)
            game[size_t(row) * 64 + column] = 0xFFFFFFFFu; // a pill, as SSA's START (wider than tall)
    std::optional<draw::Box> box = draw::Ink(game, 64, 64);
    EXPECT(box && box->x0 == 4 && box->y0 == 20 && box->x1 == 59 && box->y1 == 43);
    EXPECT(!draw::Ink(std::vector<uint32_t>(64 * 64, 0x20000000u), 64, 64)); // nothing drawn: no box
    EXPECT(!draw::Ink({}, 64, 64));
    std::vector<uint32_t> start = draw::Draw(Glyph::Start, Style::Xbox360, 64, 64, 1, false, false, box)[0];
    EXPECT(Channel(At(start, 64, 32, 10), 3) == 0); // above the box: clear
    EXPECT(Channel(At(start, 64, 32, 31), 3) == 255); // inside it: ours
    EXPECT(Channel(At(start, 64, 6, 31), 3) > 0);     // to its edges
    // A texture stored upside down keeps its box in stored rows: the box (rows 2-13) is drawn there.
    box = draw::Box{ 8, 2, 55, 13 };
    std::vector<uint32_t> flipped = draw::Draw(Glyph::Start, Style::Xbox360, 64, 64, 1, true, false, box)[0];
    EXPECT(Channel(At(flipped, 64, 32, 8), 3) == 255);
    EXPECT(Channel(At(flipped, 64, 32, 55), 3) == 0);

    // The Mac's Return and Delete: symbols the font does not have, each its own drawing.
    draw::SetKey(0, "↩");
    std::vector<uint32_t> enter = draw::Picture(Glyph::A, Style::Keyboard, 59, 60, true);
    draw::SetKey(0, "⌫");
    EXPECT(enter != draw::Picture(Glyph::A, Style::Keyboard, 59, 60, true));

    // A dash keeps a letter's scale, not blown up to fill the keycap.
    auto inked = [](const char* key) {
        draw::SetKey(0, key);
        int count = 0;
        for (uint32_t pixel : draw::Picture(Glyph::A, Style::Keyboard, 59, 60, true))
            count += Channel(pixel, 3) == 255 && Channel(pixel, 0) < 60;
        return count;
    };
    EXPECT(inked("-") < inked("H"));

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
