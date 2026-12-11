#pragma once

// A figure card's name line: the element icon left of the name, the type icon right of it when there is one, the group
// centred on the card. Plain C++, so a test can drive it (ArkeyanToyboxNameRowTest).

namespace toybox::name_row
{
    struct Row
    {
        float element = 0, name = 0, type = 0; // left edges
    };

    // What is left for the name of `width` once the icons and their gaps are taken.
    inline float Room(float width, float icon, float gap, bool typeIcon)
    {
        return width - (typeIcon ? 2 : 1) * (icon + gap);
    }

    // `nameWidth` is the name as drawn, already cut to Room().
    inline Row Place(float cx, float nameWidth, float icon, float gap, bool typeIcon)
    {
        Row row;
        row.element = cx - (nameWidth + (typeIcon ? 2 : 1) * (icon + gap)) / 2;
        row.name = row.element + icon + gap;
        row.type = row.name + nameWidth + gap;
        return row;
    }
}
