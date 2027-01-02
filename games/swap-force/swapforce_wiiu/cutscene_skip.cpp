// A cutscene seen for the first time skips as a seen one does, as in the Xbox 360 edition (engines/alchemy/cutscene_skip.cpp).
#include "wiiu/guest.h"

// The game's answer: whether the save has seen the cutscene or gone past its zone.
WIIU_HOOK(isSkipAllowed__16CCutsceneManagerCFPCQ2_4Core8igObject) { ctx.r3.u64 = 1; }
