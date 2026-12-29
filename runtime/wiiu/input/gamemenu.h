#pragma once

struct RuntimeSettings;
struct SDL_Window;

namespace wiiu::input
{
    // The F3 menu's values (host/gamemenu.h) as the game starts with them.
    void StartGameMenu(const RuntimeSettings& settings, SDL_Window* window);
}
