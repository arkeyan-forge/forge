// The Toy Box's default host (host/toybox_host.h): the first pad counts as there, as on the Xbox host; the button
// pictures in the default style.
#include "host/glyphs.h"
#include "host/input.h"

bool GamepadConnected(int user) { return user == 0; }

namespace glyphs
{
    Style MenuStyle() { return Style::Xbox360; }
}
