// Imaginators' own menus are Gui projects, as SuperChargers' (engines/alchemy/gui_menu.h): the reader starts with the
// game, since on the title level game::InMenu does not ask MenuOpen and the pointer is the menu's there too.
#include "gui_menu.h"

namespace
{
    const struct Start
    {
        Start() { guimenu::Start(); }
    } g_start;
}
