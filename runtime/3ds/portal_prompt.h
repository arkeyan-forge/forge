#pragma once

#include "host/portal_prompt.h"

namespace ctr
{
    // Every game's request for a figure (game::Adapter::ReadPortalPrompt): it opens the portal's infrared link only
    // while it wants one, so a link in use over an empty portal is the request.
    portalprompt::Prompt ReadPortalPrompt();
}
