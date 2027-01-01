#pragma once

// "Set up the portal" on the F3 menu's Portal page (docs/runtime/host/gamemenu.md, "Portal"): an Xbox 360 portal on
// Windows needs the WinUSB driver, set once as administrator. The launcher does it (`ArkeyanLauncher --portal-driver`,
// behind Windows' prompt); the game only starts it and reads its answer. Nothing here on the other systems.
#include <cstdint>

namespace portalsetup
{
    enum class State
    {
        Idle,
        Running,
        Done,
        Replug,   // the driver is set, but the portal has not started on it yet
        Gone,     // no portal to set up is plugged in
        NoDriver, // this Windows does not have the driver
        Refused,
        Declined, // the player said no to Windows' prompt
        Late,     // no answer in time
    };

    // Whether the launcher that started the game can be asked (ARKEYAN_LAUNCHER_EXE).
    bool Available();
    void Start();
    State Now();
    // The launcher's exit codes are 0x20000001 (Done) and up, in State's order; any other is Refused.
    State FromExitCode(uint32_t code);
}
