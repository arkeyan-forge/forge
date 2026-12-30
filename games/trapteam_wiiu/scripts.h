#pragma once

#include "host/portal_prompt.h"

// What the game's scripts say is on screen: its menus and its portal screens are theirs, not the executable's.
namespace scripts
{
    portalprompt::Prompt PortalPrompt();
    bool MenuOpen();
    // A level replaces the one before, whose variables go without a last word.
    void LevelStarted();
    void SetNightmareFromStart(bool on);
}
