// A flying Skylander's pull to its hover height at a frame rate above 30 (#868) [TrapTeam].
//
// The script 'Movement - Flight - Update Minion' runs once a frame: it works out a push ('force to apply') and has
// 'Movement - Displace Velocity' add it to the speed, with no frame time. At 60 FPS the pull was twice as hard. The push
// is cut to the frame's share just before that call. The macro's other push, a start when the stick is first held, stops
// at a speed and is not a step: left alone. At a limit of 30 nothing changes.
#include "flight.h"
#include "addresses.h"
#include "kernel/video.h"
#include "memory.h"
#include "script_objects.h"
#include <cstdio>
#include <mutex>

namespace
{
    using namespace trapteam::script;

    constexpr uint32_t ScriptPc = 0x8284E2F4, CurrentScript = 0x8284DFF8;
    constexpr uint32_t ParameterVtable = 0x8210B0E0, VariableName = 0x1C, VariableSlot = 0x28;
    constexpr uint32_t ParameterValue = 0x30, ExpressionFirst = 8, StackItems = 0x28;
    constexpr uint32_t NumberType = 0x1C, FloatType = 0x8284E1F8; // a number's type, and where the float's is kept

    // The number behind the 'velocity length' of this 'use macro' if it is the flight's pull, else 0.
    uint32_t FlightPull(uint32_t op)
    {
        const uint32_t macro = W(W(W(op + 0x1C) + ListItems));
        if (W(macro) != MacroVtable || NameOf(macro) != "Movement - Displace Velocity")
            return 0;
        // The op is followed by the macro's interface, then its parameters: the mover, the length.
        const uint32_t ops = W(W(W(CurrentScript) + 0x14) + ListItems), next = W(ScriptPc);
        const uint32_t length = W(ops + 4 * (next + 2));
        if (next == 0 || W(ops + 4 * (next - 1)) != op || W(length) != ParameterVtable ||
            NameAt(length, VariableName) != "velocity length")
            return 0;
        const uint32_t variable = W(W(W(length + ParameterValue) + ExpressionFirst) + StackItems);
        if (NameAt(variable, VariableName) != "force to apply")
            return 0;
        const int32_t slot = int32_t(W(variable + VariableSlot));
        const uint32_t values = W(W(game::ScriptContext) + ListItems);
        const uint32_t number = values != 0 && slot >= 0 ? W(values + 4 * uint32_t(slot)) : 0;
        return W(number) == NumberVtable ? number : 0;
    }
}

void trapteam::ScaleFlightPull(uint32_t op)
{
    if (FrameScale() >= 1.0f)
        return;
    const uint32_t number = FlightPull(op);
    if (number == 0)
        return;
    static std::once_flag logged;
    std::call_once(logged, [] { fprintf(stderr, "[flight] the pull to the hover height follows the frame time\n"); });
    // The cap the script sets (10 or -10) is an integer, the push under it a float.
    const uint32_t at = number + NumberValue;
    const float push = W(number + NumberType) == W(FloatType) ? g_memory.Read<float>(at) : float(int32_t(W(at)));
    g_memory.Write<uint32_t>(number + NumberType, W(FloatType));
    g_memory.Write<float>(at, push * FlightPullShare(g_memory.Read<float>(game::ScriptStep)));
}
