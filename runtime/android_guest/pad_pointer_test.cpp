// The pointer a controller moves over an Android game's picture.
#include "pad_pointer.h"
#include <cstdio>

using android::PadPointer;
using Touch = PadPointer::Touch;

namespace
{
    int g_failures = 0;
    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL %s\n", what);
        }
    }

    constexpr float Wide = 16.0f / 9, Tick = 0.005f;

    void Push(PadPointer& pointer, float stickX, float stickY, float seconds)
    {
        for (int i = 0; i < int(std::lround(seconds / Tick)); i++)
            pointer.Step(stickX, stickY, false, Tick, Wide);
    }
}

int main()
{
    PadPointer pointer;
    Expect(
        pointer.Step(0, 0, false, Tick, Wide) == Touch::None && !pointer.shown, "a controller at rest shows nothing");
    Push(pointer, 0.15f, -0.1f, 1);
    Expect(pointer.x == 0.5f && pointer.y == 0.5f && !pointer.shown, "a stick that does not come back to 0 is ignored");

    Push(pointer, 1, 0, 0.2f);
    const float right = pointer.x - 0.5f;
    Expect(pointer.shown && right > 0 && pointer.y == 0.5f, "right");
    Push(pointer, 0, 1, 0.2f);
    Expect(std::fabs((pointer.y - 0.5f) - right * Wide) < 1e-4f, "the same speed on the screen both ways");
    Push(pointer, -0.6f, 0, 0.2f);
    Expect(pointer.x > 0.5f && pointer.x < 0.5f + right, "a light push is slower");
    Push(pointer, -1, -1, 3);
    Expect(pointer.x == 0 && pointer.y == 0, "it stops at the corner");

    Expect(pointer.Step(0, 0, true, Tick, Wide) == Touch::Down, "the button puts the finger down");
    Expect(pointer.Step(0, 0, true, Tick, Wide) == Touch::None, "held still");
    Expect(pointer.Step(1, 0, true, Tick, Wide) == Touch::Move, "a slide");
    Expect(pointer.Step(-1, 0, true, 1, Wide) == Touch::Move && pointer.Step(-1, 0, true, 1, Wide) == Touch::None,
        "no move against the edge");
    pointer.MouseMoved(0.7f, 0.7f);
    Expect(!pointer.shown && pointer.x == 0, "the mouse does not take a finger already down elsewhere");
    Expect(pointer.Step(0, 0, false, Tick, Wide) == Touch::Up, "released, or the controller unplugged");

    pointer.MouseMoved(0.25f, 1.5f);
    Expect(!pointer.shown && pointer.x == 0.25f && pointer.y == 1, "the mouse hides it and it goes on from there");
    Expect(pointer.Step(0, 0, true, Tick, Wide) == Touch::Down && pointer.shown, "a press shows it again");

    if (g_failures == 0)
        puts("pad pointer: all good");
    return g_failures == 0 ? 0 : 1;
}
