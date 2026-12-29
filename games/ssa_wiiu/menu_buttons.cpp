// The scripts ask for "accept" and "cancel" apart from the four actions. The console accepts with A, the right button, and
// goes back with B, the bottom one, against every pad of a PC: the two change places here. The actions keep theirs, which
// are the Xbox 360 edition's, where the bottom button is both the first attack and "accept".
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t Accept = 16, Cancel = 17; // ScriptController's buttons
}

// (data out, controller, button)
WIIU_ORIGINAL(pressureData__Q2_9tfbScript18buttonPressureDataFPCQ2_9tfbScript16ScriptControlleri);
WIIU_HOOK(pressureData__Q2_9tfbScript18buttonPressureDataFPCQ2_9tfbScript16ScriptControlleri)
{
    if (const uint32_t button = ctx.r5.u32; button == Accept || button == Cancel)
        ctx.r5.u64 = Accept + Cancel - button;
    WIIU_CALL_ORIGINAL(pressureData__Q2_9tfbScript18buttonPressureDataFPCQ2_9tfbScript16ScriptControlleri);
}
