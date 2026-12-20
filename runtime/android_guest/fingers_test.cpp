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
    Expect(!fingers.Down(7, 10, 10, false), "a finger on the black bars does not start");
    Expect(!fingers.Move(7, 1, 1) && !fingers.Up(7, 1, 1), "nor moves nor lifts");

    const auto first = fingers.Down(7, 10, 20, true);
    Expect(first && first->action == 0 && first->pointerCount == 1, "the first finger is DOWN");
    Expect(first && first->pointers[0].id == 0 && first->pointers[0].x == 10, "with id 0 at its place");
    Expect(!fingers.Down(7, 10, 20, true), "the same finger again is nothing");

    const auto second = fingers.Down(9, 30, 40, true);
    Expect(second && second->action == (5 | 1 << 8) && second->pointerCount == 2, "the second is POINTER_DOWN 1");
    Expect(second && second->pointers[1].id == 1, "with id 1");

    const auto moved = fingers.Move(7, 12, 22);
    Expect(moved && moved->action == 2 && moved->pointerCount == 2 && moved->pointers[0].x == 12, "MOVE has both");

    const auto lifted = fingers.Up(7, 12, 22);
    Expect(lifted && lifted->action == (6 | 0 << 8) && lifted->pointerCount == 2, "the first up is POINTER_UP 0");
    const auto third = fingers.Down(3, 50, 50, true);
    Expect(third && third->pointers[1].id == 0, "a new finger takes the free id 0");
    Expect(third && third->action == (5 | 1 << 8), "at index 1");

    fingers.Up(9, 30, 40);
    const auto last = fingers.Up(3, 50, 50);
    Expect(last && last->action == 1 && last->pointerCount == 1, "the last up is UP");
    Expect(!fingers.Any(), "none left");

    for (uint64_t i = 0; i < 12; i++)
        fingers.Down(100 + i, 1, 1, true);
    Expect(!fingers.Down(200, 1, 1, true), "no more than the game's pointers");

    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
