// Skylanders Lost Islands at 60 frames a second ([lostislands.video] fps_limit=60). Its main loop sleeps until a 30th of
// a second has passed, a little too long each time (about 27 frames a second), and nearly all of the game is given the
// time since the last frame. The few things that count in frames instead are adjusted here. At 30 only the wait is.
#include "frame_rate.h"
#include "guest.h"
#include "ndk.h"
#include "window.h"
#include <SDL3/SDL.h>

namespace
{
    using namespace lostislands;

    bool At60() { return android::FrameRate() == 60; }

    // Both functions run in the game's main thread only.
    ListPace g_lists;
    bool ListsMove()
    {
        static uint64_t frame = 0;
        static bool move = true;
        if (const uint64_t current = android::FrameCount(); current != frame)
        {
            frame = current;
            move = g_lists.Step(SDL_GetTicksNS());
        }
        return move;
    }
}

// Core::igThread::sleep(float seconds)
ARM_FUNC(__imp__sub_10982948);
ARM_FUNC(sub_10982948)
{
    constexpr uint32_t MainLoop = 0x106A5D68; // where igMain's call returns
    if (ctx.r[14] != MainLoop)
        return __imp__sub_10982948(ctx, base);
    static FramePace pace(android::FrameRate());
    SDL_DelayPrecise(pace.Wait(SDL_GetTicksNS()));
}

// JuiceInstance::getInstance(), which holds the interface's time for this frame
ARM_FUNC(sub_106CE590);
static void MoveList(ArmContext& ctx, uint8_t* base, ArmFunc* function)
{
    if (!At60())
        return function(ctx, base);
    if (!ListsMove())
        return;
    constexpr uint32_t FrameTime = 0x68;
    const uint32_t list = ctx.r[0], back = ctx.r[14];
    sub_106CE590(ctx, base);
    const uint32_t time = ctx.r[0] + FrameTime;
    const float frame = arm::Load<float>(base, time);
    arm::Store<float>(base, time, g_lists.seconds);
    ctx.r[0] = list;
    ctx.r[14] = back;
    function(ctx, base);
    arm::Store<float>(base, time, frame);
}
// JuiceScriptedList::processInputDragging() and processPerPixelMotion()
ARM_FUNC(__imp__sub_10BE34F4);
ARM_FUNC(sub_10BE34F4) { MoveList(ctx, base, __imp__sub_10BE34F4); }
ARM_FUNC(__imp__sub_10BE65BC);
ARM_FUNC(sub_10BE65BC) { MoveList(ctx, base, __imp__sub_10BE65BC); }

// DotNet::DotNetMethodCall::DotNetMethodCall(DotNetMethodDefinition*, ...): before each run of a script's method. The
// numbers of those that count in frames are changed the first time: a second replacement finds nothing left.
ARM_FUNC(__imp__sub_109C0564);
ARM_FUNC(sub_109C0564)
{
    if (At60())
    {
        constexpr uint32_t Type = 0x24, CodeSize = 0x2C, Code = 0x34, Name = 0x44, TypeName = 8;
        const uint32_t method = ctx.r[1];
        auto text = [&](uint32_t pointer) {
            const uint32_t at = arm::Load<uint32_t>(base, pointer);
            return at != 0 ? reinterpret_cast<const char*>(base + at) : "";
        };
        auto is = [&](const char* type, const char* name) {
            return strcmp(text(method + Name), name) == 0 &&
                   strcmp(text(arm::Load<uint32_t>(base, method + Type) + TypeName), type) == 0;
        };
        const std::span<uint8_t> code(
            base + arm::Load<uint32_t>(base, method + Code), arm::Load<uint32_t>(base, method + CodeSize));
        // The camera goes 15% of the way to what it shows; twice 7.8% is as far.
        if (is("Scripts.CameraControlComponent", "updateMotion"))
            ReplaceFloat(code, 0.15f, 0.07805f);
        // A character appears and vanishes by 2% a frame.
        else if (is("Scripts.TraversalComponent", ".ctor"))
            ReplaceFloat(code, 2.0f, 1.0f);
        // The counters at the top reach a new amount in 15 steps, each a fifth of what is left.
        else if (is("Scripts.HUDCounters", "onUpdate"))
        {
            ReplaceInteger(code, 15, 30);
            ReplaceDivisor(code, 5, 8);
        }
    }
    __imp__sub_109C0564(ctx, base);
}
