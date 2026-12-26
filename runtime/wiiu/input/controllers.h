#pragma once

#include "wiiu/input/samples.h"

namespace wiiu::input
{
    // The touch the GamePad reads from now on. Any thread.
    void SetTouch(const Touch& touch);
    // Main thread, each frame: ends the GamePad's rumble once its pattern is over.
    void UpdateRumble();
}
