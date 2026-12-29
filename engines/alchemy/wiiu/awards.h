#pragma once

// The achievements. The console has none, but a game may keep awards of its own: completed, they are recorded as the
// other games' achievements (host/collection/progress.h), for the launcher and the F3 menu to show.
#include <cstdint>
#include <string>

namespace alchemy::awards
{
    // The Xbox 360 edition whose achievements have the same numbers: its points and pictures, when the player has it too.
    void PicturesOf(const char* game);
    // Records the award once and shows it. `name`: for want of the launcher's list.
    void Unlock(uint32_t id, std::string name);
}
