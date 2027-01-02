#pragma once

#include "wiiu/input/samples.h"

namespace wiiu::input
{
    // The touch the GamePad reads from now on. Any thread.
    void SetTouch(const Touch& touch);
}
