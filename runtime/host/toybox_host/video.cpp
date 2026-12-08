// The Toy Box's default host (host/toybox_host.h): no movie hooks and no upscaler.
#include "d3d/upscale.h"
#include "host/toybox_host.h"

bool ToyboxMoviePlaying() { return false; }

namespace upscale
{
    bool SwitchesLive() { return false; }
    bool Active() { return false; }
    Sizes PresetSizes(upscalemode::Quality) { return {}; }
}
