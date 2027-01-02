// arkeyan-portal: the launcher's real portal while no game runs, with no game installed (the --portal-toys loop alone).
#include "host/portal.h"
#include "host/env.h"

bool PortalLogEnabled() { return arkeyanenv::Get("ARKEYAN_PORTAL_LOG") != nullptr; }

int main() { return PortalToysMain(); }
