// A thread that waits for its jobs to end helps the job queue meanwhile: it runs one queued job if there is one, then
// checks its jobs' count again, in a loop with no kernel call (games/*/<id>/addresses.h, JobQueue_Help; SuperChargers'
// MagicMoment loading thread, when the portal first asks for a figure). Online (docs/runtime/host/netplay.md, step 0c)
// one guest thread runs at a time and hands over only at such calls, so the waiting thread kept the baton while the
// workers that held its jobs never ran, and both games froze at the same frame. A help that found no job now yields, at
// the same point of the guest's run on both computers. Off line nothing changes [Alchemy].
#include "game_hooks.h"
#include "netplay/scheduler.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_JobQueue_Help
PPC_FUNC_IMPL(GAME_IMP(JobQueue_Help));
PPC_FUNC(GAME_HOOK(JobQueue_Help))
{
    GAME_IMP(JobQueue_Help)(ctx, base);
    if ((ctx.r3.u32 & 0xFF) == 0 && netplay::Cooperative())
        netplay::GuestScheduler().Yield();
}
#endif
