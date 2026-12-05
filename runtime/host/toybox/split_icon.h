#pragma once

// A swapper of two elements has one corner icon cut from its top right corner to its bottom left one: the top's element
// above the cut, the bottom's below. Plain C++, so a test can drive it (ArkeyanToyboxSplitIconTest).

namespace toybox::spliticon
{
    // Whether the point (`dx`, `dy`) from the centre of a `width` x `height` icon lies above the cut.
    inline bool Upper(float dx, float dy, float width, float height) { return dx * height + dy * width < 0; }
}
