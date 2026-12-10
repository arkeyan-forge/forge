// On-screen touch buttons (host/touch.h): the controls a game's actions give, fingers to the pad state, the floating stick,
// hiding when a real pad is used. No SDL, no game data: ./ArkeyanTouchTest
#include "host/touch.h"
#include "host/pad_map.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace touch;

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

    // A game with two buttons on one action (rb and lb repeat b and y, rt repeats lt).
    constexpr commands::Row Shoulders[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "a", "Jump", "Sauter", "a" },
        { "x", "Attack 1", "Attaque 1", "x" },
        { "b", "Attack 2", "Attaque 2", "b" },
        { "y", "Attack 3", "Attaque 3", "y" },
        { "rb", "Attack 2", "Attaque 2", "rb" },
        { "lb", "Attack 3", "Attaque 3", "lb" },
        { "lt", "Interact", "Interagir", "lt" },
        { "rt", "Interact", "Interagir", "rt" },
        { "back", "Stats", "Stats", "back" },
        { "start", "Pause", "Pause", "start" },
    };
    // A game with actions on the right stick.
    constexpr commands::Row RightStick[] = {
        { "a", "Accept", "Accepter", "a" },
        { "right_up", "Swing", "Balancer", nullptr },
    };

    std::string Labels(const std::vector<Control>& controls)
    {
        std::string out;
        for (const Control& control : controls)
        {
            out += control.kind == Kind::Button       ? Label(control)
                   : control.kind == Kind::LeftStick  ? "L"
                   : control.kind == Kind::RightStick ? "R"
                                                      : "T";
            out += ' ';
        }
        return out;
    }

    const Control* Find(const Pad& pad, const char* label)
    {
        for (const Control& control : pad.Controls())
            if (control.kind == Kind::Button && std::strcmp(Label(control), label) == 0)
                return &control;
        return nullptr;
    }

    Pad Make(std::span<const commands::Row> rows, bool fixedStick = false)
    {
        Pad pad;
        Settings settings;
        settings.enabled = true;
        settings.fixedStick = fixedStick;
        pad.Configure(settings, rows, 720);
        return pad;
    }

    void TestLayout()
    {
        EXPECT(Labels(Layout(Shoulders, 720, 100)) == "L A X B Y LT BACK START T ");
        EXPECT(Labels(Layout(RightStick, 720, 100)) == "L R A T ");
        // No control overlaps another, at the largest size on the shortest canvas.
        for (auto rows : { std::span<const commands::Row>(Shoulders), std::span<const commands::Row>(RightStick) })
        {
            const std::vector<Control> controls = Layout(rows, 720, 150);
            for (size_t i = 0; i < controls.size(); i++)
            {
                EXPECT(controls[i].x - controls[i].radius >= 0 && controls[i].x + controls[i].radius <= 1280);
                EXPECT(controls[i].y - controls[i].radius >= 0 && controls[i].y + controls[i].radius <= 720);
                for (size_t j = i + 1; j < controls.size(); j++)
                    EXPECT(std::hypot(controls[i].x - controls[j].x, controls[i].y - controls[j].y) >=
                           controls[i].radius + controls[j].radius);
            }
        }
    }

    void TestButtons()
    {
        Pad pad = Make(Shoulders);
        const Control* a = Find(pad, "A");
        const Control* lt = Find(pad, "LT");
        EXPECT(a != nullptr && lt != nullptr);
        if (a == nullptr || lt == nullptr)
            return;
        EXPECT(pad.Down(1, a->x, a->y));
        EXPECT(pad.State().buttons == Button::A);
        EXPECT(pad.Down(2, lt->x, lt->y)); // a second finger: both held
        EXPECT(pad.State().buttons == Button::A && pad.State().leftTrigger == 255);
        pad.Move(1, a->x + 500, a->y); // sliding off keeps it
        EXPECT(pad.State().buttons == Button::A);
        pad.Up(1);
        EXPECT(pad.State().buttons == 0 && pad.State().leftTrigger == 255);
        pad.Up(2);
        EXPECT(pad.State().leftTrigger == 0);
        EXPECT(pad.TakeChanged() && !pad.TakeChanged());
    }

    void TestFloatingStick()
    {
        Pad pad = Make(Shoulders);
        size_t stick = 0;
        EXPECT(pad.Controls()[stick].kind == Kind::LeftStick);
        const float radius = pad.Controls()[stick].radius;
        // Anywhere on the left half, away from the buttons: the stick's centre is where the thumb lands.
        EXPECT(pad.Down(7, 400, 300));
        EXPECT(pad.State().thumbLX == 0 && pad.State().thumbLY == 0);
        pad.Move(7, 400 + radius / 2, 300);
        EXPECT(std::abs(pad.State().thumbLX - 16383) < 200 && pad.State().thumbLY == 0);
        pad.Move(7, 400, 300 - radius * 3); // up, past the edge: all the way
        EXPECT(pad.State().thumbLX == 0 && pad.State().thumbLY == 32767);
        float x = 0, y = 0, dx = 0, dy = 0;
        pad.Stick(stick, x, y, dx, dy);
        EXPECT(x == 400 && y == 300 && dx == 0 && std::abs(dy + radius) < 0.01f);
        pad.Up(7);
        EXPECT(pad.State().thumbLY == 0);
        // The right half never takes a touch off the buttons: it points.
        EXPECT(pad.Takes(400, 300) && !pad.Takes(900, 300));
    }

    void TestFixedStick()
    {
        Pad pad = Make(Shoulders, true);
        const Control& stick = pad.Controls()[0];
        EXPECT(!pad.Takes(stick.x + stick.radius * 2, stick.y - stick.radius * 2));
        EXPECT(pad.Down(3, stick.x + stick.radius / 2, stick.y));
        EXPECT(std::abs(pad.State().thumbLX - 16383) < 200);
        // Left stick down on the screen is down for the game (Y up).
        pad.Move(3, stick.x, stick.y + stick.radius);
        EXPECT(pad.State().thumbLY == -32767 && pad.State().thumbLX == 0);
    }

    void TestToyboxAndHide()
    {
        Pad pad = Make(RightStick);
        const Control& toybox = pad.Controls().back();
        EXPECT(toybox.kind == Kind::Toybox);
        EXPECT(pad.Down(4, toybox.x, toybox.y) && pad.State().buttons == 0);
        EXPECT(pad.TakeToybox() && !pad.TakeToybox());
        pad.Up(4);
        const Control* a = Find(pad, "A");
        EXPECT(a != nullptr && pad.Down(5, a->x, a->y));
        EXPECT(pad.Shown());
        pad.Hide(); // a real pad: the controls go and let go
        EXPECT(!pad.Shown() && pad.State().buttons == 0);
        EXPECT(pad.Down(6, 1000, 100) || pad.Shown()); // any touch brings them back
        EXPECT(pad.Shown());
        Pad off;
        EXPECT(!off.Shown() && !off.Down(1, 400, 300));
    }
}

int main()
{
    TestLayout();
    TestButtons();
    TestFloatingStick();
    TestFixedStick();
    TestToyboxAndHide();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
