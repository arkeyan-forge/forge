// The game can be played on the GamePad alone. The television then stays on and is painted black, so the window has to be
// told to show the GamePad's picture.
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"

namespace
{
    constexpr uint32_t GamePadAlone = 2; // tfbApplication's drcState, set by the scripts
}

// (render system, time): once a frame.
WIIU_ORIGINAL(updateEarly__Q2_9tfbRender22tfbRenderContextSystemFPCQ2_5Utils11igFrameTime);
WIIU_HOOK(updateEarly__Q2_9tfbRender22tfbRenderContextSystemFPCQ2_5Utils11igFrameTime)
{
    static const uint32_t instance =
        wiiu::SymbolAddress("_instance__S__Q2_4Core48igTSingleton__tm__28_Q2_7tfbCore14tfbApplication");
    static const uint32_t state = alchemy::FieldOffset("k_drcState__Q3_7tfbCore14tfbApplication10MetaFields");
    WIIU_CALL_ORIGINAL(updateEarly__Q2_9tfbRender22tfbRenderContextSystemFPCQ2_5Utils11igFrameTime);
    const uint32_t application = g_memory.Read<uint32_t>(instance);
    wiiu::gx2::PlayOnGamePad(
        application != 0 && state != 0 && g_memory.Read<uint32_t>(application + state) == GamePadAlone);
}
