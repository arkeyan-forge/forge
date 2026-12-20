#pragma once

// What a computer has in place of a touch screen's two fingers and its keyboard.
#include "ndk.h"
#include <string>
#include <string_view>
#include <vector>

namespace android
{
    // The wheel: two fingers around a point of a surface that size, apart for `clicks` > 0 and together for < 0. One
    // event for each frame; empty without a click.
    std::vector<InputEvent> Pinch(float x, float y, float clicks, int width, int height);

    // The keyboard the game opens over its own text field: the game reads the text and draws it. Safe on any thread.
    namespace keyboard
    {
        void Open(); // keeps the text
        void Close();
        bool IsOpen();
        void Clear();
        std::string Text(); // UTF-8
        void Type(std::string_view text); // nothing while closed
        void Erase(); // the last character
    }
}
