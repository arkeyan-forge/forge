// The Toy Box's default host (host/toybox_host.h): the launcher's profiles from the environment, as the Xbox host reads
// them.
#include "game.h"
#include "host/profiles.h"
#include <cstdlib>

const std::array<profiles::Profile, 2>& profiles::Current()
{
    // The variables are set before any thread starts (host/env.h).
    static const std::array<Profile, 2> current =
        Parse([](const char* variable) { return std::getenv(variable); }, // NOLINT(concurrency-mt-unsafe)
            game::Current().nameAccents);
    return current;
}
