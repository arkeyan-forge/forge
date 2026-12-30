// The language screen a European console shows at every start: skipped, the launcher's setting chooses.
#include "wiiu/guest.h"

namespace
{
    thread_local bool t_screen = false; // the screen's own thread
}

WIIU_ORIGINAL(languageScreen__7CClientFPv);
WIIU_HOOK(languageScreen__7CClientFPv)
{
    t_screen = true;
    WIIU_CALL_ORIGINAL(languageScreen__7CClientFPv);
    t_screen = false;
}

// (client) -> whether the console is outside Europe. The list of languages asks too, so only the screen gets another answer.
WIIU_ORIGINAL(isOutsideEurope__7CClientCFv);
WIIU_HOOK(isOutsideEurope__7CClientCFv)
{
    WIIU_CALL_ORIGINAL(isOutsideEurope__7CClientCFv);
    if (t_screen)
        wiiu::Return(ctx, 1);
}
