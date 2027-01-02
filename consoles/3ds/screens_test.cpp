// The console's screens in the window and the pad as its inputs (3ds/screens.h).
#include "3ds/screens.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            printf("FAIL %s\n", what);
            g_failures++;
        }
    }

    bool Inside(const secondscreen::Rect& rect, uint32_t width, uint32_t height)
    {
        return rect.x >= 0 && rect.y >= 0 && uint32_t(rect.x) + rect.width <= width &&
               uint32_t(rect.y) + rect.height <= height;
    }
}

int main()
{
    using namespace ctr::screens;
    using namespace secondscreen;

    Expect(Widen(1920, 1080, true) > 1.066f && Widen(1920, 1080, true) < 1.067f, "16:9 widens the view a little");
    Expect(Widen(2560, 1080, true) > 1.42f && Widen(2560, 1080, true) < 1.43f, "21:9 widens it more");
    Expect(Widen(5120, 1440, true) == WidestAspect / TopAspect, "32:9 stops at the widest");
    Expect(Widen(1024, 768, true) == 1 && Widen(1920, 1080, false) == 1 && Widen(0, 0, true) == 1, "never narrower");

    Options options;
    for (const auto& [width, height] : { std::pair{ 1920u, 1080u }, { 1280u, 800u }, { 2560u, 1080u }, { 640u, 480u } })
        for (const char* corner : { "bottom_right", "bottom_left", "top_right", "top_left" })
        {
            SetCorner(options, corner);
            options.view = View::Inset;
            const Placement at = Place(width, height, Widen(width, height, true), options);
            Expect(Inside(at.first, width, height) && Inside(at.second, width, height), "both screens in the window");
            Expect(at.second.height == height / 4 && at.first.height > height / 2, "a small screen over a large one");
            Expect((uint32_t(at.second.x) < width / 2) == options.left &&
                       (uint32_t(at.second.y) < height / 2) == options.above,
                "the corner asked for");
        }
    const Placement full = Place(1920, 1080, Widen(1920, 1080, true), {});
    Expect(full.first.x == 0 && full.first.y == 0 && full.first.width == 1920 && full.first.height == 1080,
        "no bars at 16:9");
    options = {};
    options.view = View::Swapped;
    const Placement swapped = Place(1920, 1080, 1, options);
    Expect(swapped.second.height == 1080 && swapped.second.width == 1440 && swapped.first.height == 270, "swapped");
    options.view = View::Hidden;
    Expect(Place(1920, 1080, 1, options).second.width == 0, "the top screen alone");
    for (const View beside : { View::Inset, View::Window })
        Expect(Next(beside, beside) == View::Swapped && Next(View::Swapped, beside) == View::Hidden &&
                   Next(View::Hidden, beside) == beside,
            "the key goes round, by a window only for the player who chose one");
    options.view = View::Window;
    const Placement alone = Place(1920, 1080, 1, options);
    Expect(
        alone.second.width == 0 && alone.first.height == 1080, "the bottom screen's own window leaves the top alone");
    options.size = 1000;
    options.view = View::Inset;
    Expect(Place(1920, 1080, 1, options).second.height == 540, "half the window at most");

    GamepadState pad;
    pad.buttons = Button::A | Button::Y | Button::DpadLeft;
    Expect(Buttons(pad) == (ctr::ButtonB | ctr::ButtonX | ctr::ButtonLeft), "the buttons by their places");
    Expect(Circle(32767) == 156 && Circle(-32768) == -156 && Circle(0) == 0, "the circle pad's reach");

    Cursor cursor;
    pad = {};
    cursor.Update(pad, 1);
    Expect(cursor.shown == 0 && !cursor.down, "no cursor until it is used");
    pad.thumbRX = 32767;
    for (int i = 0; i < 200; i++)
        cursor.Update(pad, 1.0f / 60);
    Expect(cursor.x == 319 && cursor.y == 120 && cursor.shown > 0, "it stops at the screen's edge");
    pad.thumbRX = 0;
    pad.rightTrigger = 255;
    cursor.Update(pad, 1.0f / 60);
    Expect(cursor.down, "the right trigger touches");
    pad = {};
    for (int i = 0; i < 200; i++)
        cursor.Update(pad, 1.0f / 60);
    Expect(cursor.shown == 0 && !cursor.down && cursor.x == 319, "it goes, and stays where it was");

    printf(g_failures == 0 ? "screens: ok\n" : "screens: %d failures\n", g_failures);
    return g_failures != 0;
}
