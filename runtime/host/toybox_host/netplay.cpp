// The Toy Box's default host (host/toybox_host.h): no online session.
#include "netplay/session_runtime.h"

namespace netplay
{
    OnlineStatus SessionStatus() { return {}; }
    EndReason SessionEndReason() { return EndReason::None; }
    const char* SessionEndMessage() { return ""; }
    void LeaveSession() {}
    void SetMenuOpen(bool) {}
    void ContinueAlone() {}
    void KeepWaiting() {}
    void PlayTogetherAgain() {}
    std::string OtherPlayerName() { return {}; }
}
