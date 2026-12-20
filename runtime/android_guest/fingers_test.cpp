// A touch screen's fingers as an Android game's motion events.
#include "fingers.h"
#include <cstdio>

using android::Fingers;
using android::InputEvent;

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
}

int main()
{
    Fingers fingers;
    Expect(!fingers.Down(7, 10, 10, false, 1000), "a finger on the black bars does not start");
    Expect(!fingers.Move(7, 1, 1) && !fingers.Up(7, 1, 1, 2000), "nor moves nor lifts");

    const auto first = fingers.Down(7, 10, 20, true, 1000);
    Expect(first && first->action == 0 && first->pointerCount == 1, "the first finger is DOWN");
    Expect(first && first->pointers[0].id == 0 && first->pointers[0].x == 10, "with id 0 at its place");
    Expect(!fingers.Down(7, 10, 20, true, 1000), "the same finger again is nothing");

    const auto second = fingers.Down(9, 30, 40, true, 1000);
    Expect(second && second->action == (5 | 1 << 8) && second->pointerCount == 2, "the second is POINTER_DOWN 1");
    Expect(second && second->pointers[1].id == 1, "with id 1");

    const auto moved = fingers.Move(7, 12, 22);
    Expect(moved && moved->action == 2 && moved->pointerCount == 2 && moved->pointers[0].x == 12, "MOVE has both");

    const auto lifted = fingers.Up(7, 12, 22, 2000);
    Expect(lifted && lifted->action == (6 | 0 << 8) && lifted->pointerCount == 2, "the first up is POINTER_UP 0");
    const auto third = fingers.Down(3, 50, 50, true, 1000);
    Expect(third && third->pointers[1].id == 0, "a new finger takes the free id 0");
    Expect(third && third->action == (5 | 1 << 8), "at index 1");

    fingers.Up(9, 30, 40, 2000);
    const auto last = fingers.Up(3, 50, 50, 2000);
    Expect(last && last->action == 1 && last->pointerCount == 1, "the last up is UP");
    Expect(!fingers.Any(), "none left");

    Fingers taps;
    taps.Down(5, 1, 1, true, 1000);
    Expect(!taps.Up(5, 2, 2, 1010) && taps.Any(), "a 10 ms tap is held down");
    Expect(!taps.Lifted(1059), "until ShortestTap");
    const auto held = taps.Lifted(1060);
    Expect(held && held->action == 1 && held->pointers[0].x == 2, "then UP where it lifted");
    Expect(!taps.Lifted(5000) && !taps.Any(), "once");
    taps.Down(5, 1, 1, true, 3000);
    Expect(taps.Move(5, 3, 3).has_value(), "a finger moves while down");
    taps.Up(5, 3, 3, 3001);
    Expect(!taps.Move(5, 4, 4), "but not once lifted");
    const auto again = taps.Down(5, 6, 6, true, 3002);
    Expect(again && again->action == (5 | 1 << 8), "the same system id again is a new finger beside the held one");

    for (uint64_t i = 0; i < 12; i++)
        fingers.Down(100 + i, 1, 1, true, 1000);
    Expect(!fingers.Down(200, 1, 1, true, 1000), "no more than the game's pointers");

    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
