// Windows (desktop): the Xbox One portal through Windows' own Xbox driver (host/portal_gip_win.cpp).
#pragma once
#include "host/portal_backend.h"
#include <memory>
#include <string>

// The backend. `plugged`: whether Windows has an Xbox One portal on its own driver (looked for while none is connected).
std::unique_ptr<PortalBackend> CreateGipPortal(bool (*plugged)());
// --portal-probe: waits for the portal, sends 'R' and waits for its answer; the status, and each step in `steps`.
std::string ProbeGipPortal(PortalProbe& probe, std::string& steps);
