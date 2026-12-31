// Where a console's two screens go, and the second one's own window (host/screen_places.h).
#include "host/screen_places.h"
#include <cstdio>
#include <vector>

namespace
{
    int g_failures = 0;

#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            printf("FAIL line %d: %s\n", __LINE__, #condition);                                                        \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    using namespace secondscreen;
    constexpr float Wide = 16.0f / 9.0f, BottomScreen = 4.0f / 3.0f;

    // The settings' words.
    EXPECT(Named("window", View::Inset) == View::Window && Named("top", View::Inset) == View::Hidden);
    EXPECT(Named("", View::Hidden) == View::Hidden && Named("other", View::Inset) == View::Inset);
    // "Change screens" opens a window only for the player who had one.
    EXPECT(Next(View::Inset, View::Inset) == View::Swapped && Next(View::Swapped, View::Inset) == View::Hidden &&
           Next(View::Hidden, View::Inset) == View::Inset);
    EXPECT(Next(View::Window, View::Window) == View::Swapped && Next(View::Hidden, View::Window) == View::Window);

    // The GamePad beside the television, both 16:9.
    Options options;
    const Placement inset = Place(1920, 1080, Wide, Wide, options, false);
    EXPECT(inset.first.width == 1920 && inset.first.height == 1080);
    EXPECT(inset.second.width == 480 && inset.second.height == 270 && inset.second.x == 1920 - 480 - 27 &&
           inset.second.y == 1080 - 270 - 27);
    options.view = View::Swapped;
    const Placement swapped = Place(1920, 1080, Wide, Wide, options, false);
    EXPECT(swapped.second.width == 1920 && swapped.first.width == 480);
    for (const View alone : { View::Hidden, View::Window })
    {
        options.view = alone;
        EXPECT(Place(1920, 1080, Wide, Wide, options, false).second.width == 0);
    }
    // [video] aspect=fill: the television covers a taller window's height, the corner stays in it.
    options.view = View::Inset;
    const Placement filled = Place(1280, 800, Wide, Wide, options, true);
    EXPECT(filled.first.height == 800 && filled.first.x < 0 && filled.second.x > 0 &&
           filled.second.x + int32_t(filled.second.width) <= 1280);

    // The window's place, as it is written.
    const Frame place{ -1900, 40, 960, 720 };
    EXPECT(Format(place) == "-1900,40,960x720" && ParseFrame(Format(place)) == place);
    for (const char* bad :
        { "", "1,2", "1,2,3x4", "1,2,300x-400", "1,2,300x400 ", "a,2,300x400", "1,2,99999999x99999999" })
        EXPECT(ParseFrame(bad).width == 0);

    // The window opens where it was, while a display still shows that place.
    const Frame left{ -1920, 0, 1920, 1040 }, main{ 0, 0, 2560, 1400 };
    const std::vector<Frame> both{ main, left }, one{ main };
    EXPECT(ChooseFrame(place, both, 0, BottomScreen) == place);
    const Frame corner = ChooseFrame(place, one, 0, BottomScreen); // that monitor is gone
    EXPECT(corner.x > 1280 && corner.y > 700 && corner.x + corner.width <= 2560 && corner.y + corner.height <= 1400);
    EXPECT(ChooseFrame({ 100, 100, 3000, 2250 }, one, 0, BottomScreen) == corner); // larger than the display now
    // Never placed: a second display's middle.
    const Frame first = ChooseFrame({}, both, 0, BottomScreen);
    EXPECT(first.x > -1920 && first.x + first.width < 0 && first.height > 500 && first.width == first.height * 4 / 3);
    EXPECT(ChooseFrame({}, both, 1, BottomScreen).x > 0); // the game's window is on the left one
    // A display that gives no size, or an upright one.
    EXPECT(ChooseFrame({}, {}, 0, Wide).width > 0);
    const Frame upright = ChooseFrame({}, std::vector<Frame>{ main, { 2560, 0, 1080, 1920 } }, 0, Wide);
    EXPECT(upright.width <= 1080 && upright.x >= 2560);

    EXPECT(PictureDivisor(720) == 1 && PictureDivisor(1080) == 1 && PictureDivisor(1081) == 2 &&
           PictureDivisor(2160) == 2);

    printf(g_failures == 0 ? "second screen: ok\n" : "second screen: %d failures\n", g_failures);
    return g_failures != 0;
}
