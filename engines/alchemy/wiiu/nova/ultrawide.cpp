// Ultrawide: in a window wider than 16:9 the host shows the game's 16:9 frame stretched to it (gx2::PictureAspect). The
// world's camera sees that much more on the sides (the vertical field of view stays). The interface, drawn with an
// orthographic camera and one more for its effects, is squeezed by as much: it keeps its shape, centred, in coordinates
// that go on past its two sides.
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"
#include <cmath>

namespace
{
    // igRenderCamera
    constexpr uint32_t Fov = 0x30, Aspect = 0x34, Left = 0x38, Right = 0x3C, Projection = 0xB0;
    constexpr double Degrees = 57.29577951308232;
    constexpr double ScreenWidth = 1280; // the interface's coordinates

    // How much wider than 16:9 the picture is shown: 1, or more.
    double Widening() { return wiiu::gx2::PictureAspect() * 9.0 / 16.0; }

    thread_local uint32_t t_worldCamera = 0; // the camera updateCamera fills on this thread

    void SqueezeInterface()
    {
        static bool squeezed = false;
        const double widening = Widening();
        if (widening <= 1.001 && !squeezed)
            return;
        squeezed = true;
        const uint32_t manager = alchemy::Global("_Instance__11CGuiManager");
        static const uint32_t field = alchemy::FieldOffset("k_camera__Q2_11CGuiManager10MetaFields");
        const uint32_t camera = manager != 0 && field != 0 ? g_memory.Read<uint32_t>(manager + field) : 0;
        if (camera == 0)
            return;
        const float left = g_memory.Read<float>(camera + Left), right = g_memory.Read<float>(camera + Right);
        const float scale = float(1.0 / widening) / (right - left);
        g_memory.Write<float>(camera + Projection, 2 * scale);
        g_memory.Write<float>(camera + Projection + 0x30, -(right + left) * scale);
    }

    // A place across the screen (0 to 1280, the picture's sides) in the squeezed interface's coordinates.
    double Spread(double x) { return ScreenWidth / 2 + (x - ScreenWidth / 2) * Widening(); }
}

// (pass, camera): each player's view of the world, every frame.
WIIU_ORIGINAL(updateCamera__20CPreRenderUpdatePassFPQ2_6Render14igRenderCamera);
WIIU_HOOK(updateCamera__20CPreRenderUpdatePassFPQ2_6Render14igRenderCamera)
{
    t_worldCamera = ctx.r4.u32;
    WIIU_CALL_ORIGINAL(updateCamera__20CPreRenderUpdatePassFPQ2_6Render14igRenderCamera);
    t_worldCamera = 0;
    SqueezeInterface();
}

// The interface's effects (rings, sparks) are seen by a camera of their own, which this pass gives after the interface's.
namespace
{
    thread_local bool t_interfacePass = false;
}

WIIU_ORIGINAL(sortKeyCommandCallback__14CGuiRenderPassFRCQ2_8Graphics9igSortKeyPQ2_8Graphics22igCommandStreamEncoder);
WIIU_HOOK(sortKeyCommandCallback__14CGuiRenderPassFRCQ2_8Graphics9igSortKeyPQ2_8Graphics22igCommandStreamEncoder)
{
    t_interfacePass = true;
    WIIU_CALL_ORIGINAL(
        sortKeyCommandCallback__14CGuiRenderPassFRCQ2_8Graphics9igSortKeyPQ2_8Graphics22igCommandStreamEncoder);
    t_interfacePass = false;
}

// (command stream, view, projection, a matrix, 0 for the pass's camera or 1 for its effects'): it copies the matrices.
WIIU_ORIGINAL(
    setCameraMatrices__Q2_8Graphics16igGraphicsCommonSFPQ2_8Graphics15igCommandStreamRCQ2_4Math11igMatrix44fN22Uc);
WIIU_HOOK(setCameraMatrices__Q2_8Graphics16igGraphicsCommonSFPQ2_8Graphics15igCommandStreamRCQ2_4Math11igMatrix44fN22Uc)
{
    const double widening = Widening();
    const uint32_t projection = ctx.r5.u32;
    const bool effects = t_interfacePass && ctx.r7.u32 == 1 && widening > 1.001;
    float across[4]; // what makes the picture's x
    for (uint32_t i = 0; effects && i < 4; i++)
    {
        across[i] = g_memory.Read<float>(projection + 0x10 * i);
        g_memory.Write<float>(projection + 0x10 * i, float(across[i] / widening));
    }
    WIIU_CALL_ORIGINAL(
        setCameraMatrices__Q2_8Graphics16igGraphicsCommonSFPQ2_8Graphics15igCommandStreamRCQ2_4Math11igMatrix44fN22Uc);
    for (uint32_t i = 0; effects && i < 4; i++)
        g_memory.Write<float>(projection + 0x10 * i, across[i]);
}

// (matrix, horizontal field of view, vertical one or below 0, aspect, near, far)
WIIU_ORIGINAL(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41);
WIIU_HOOK(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41)
{
    if (const double widening = Widening();
        widening > 1.001 && t_worldCamera != 0 && ctx.r3.u32 == t_worldCamera + Projection && ctx.f1.f64 > 0)
    {
        ctx.f1.f64 = float(2 * std::atan(std::tan(ctx.f1.f64 / 2) * widening));
        ctx.f3.f64 = float(ctx.f3.f64 * widening);
        // The camera's own fields, already filled: the rest of the frame reads them.
        g_memory.Write<float>(t_worldCamera + Fov, float(ctx.f1.f64 * Degrees));
        g_memory.Write<float>(t_worldCamera + Aspect, float(ctx.f3.f64));
    }
    WIIU_CALL_ORIGINAL(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41);
}

// What places the interface over the world (reticles, markers) asks the screen's sides and turns the camera's picture
// (-1 to 1) into the interface's coordinates, or back.
WIIU_ORIGINAL(getScreenLeft__11CGuiManagerSFv);
WIIU_HOOK(getScreenLeft__11CGuiManagerSFv)
{
    WIIU_CALL_ORIGINAL(getScreenLeft__11CGuiManagerSFv);
    ctx.f1.f64 = float(Spread(ctx.f1.f64));
}

WIIU_ORIGINAL(getScreenRight__11CGuiManagerSFv);
WIIU_HOOK(getScreenRight__11CGuiManagerSFv)
{
    WIIU_CALL_ORIGINAL(getScreenRight__11CGuiManagerSFv);
    ctx.f1.f64 = float(Spread(ctx.f1.f64));
}

WIIU_ORIGINAL(getScreenWidth__11CGuiManagerSFv);
WIIU_HOOK(getScreenWidth__11CGuiManagerSFv)
{
    WIIU_CALL_ORIGINAL(getScreenWidth__11CGuiManagerSFv);
    ctx.f1.f64 = float(ctx.f1.f64 * Widening());
}

// (point out, point in) -> the point
WIIU_ORIGINAL(unnormalizeScreenCoordinates__11CGuiManagerSFRCQ2_4Math7igVec2f);
WIIU_HOOK(unnormalizeScreenCoordinates__11CGuiManagerSFRCQ2_4Math7igVec2f)
{
    WIIU_CALL_ORIGINAL(unnormalizeScreenCoordinates__11CGuiManagerSFRCQ2_4Math7igVec2f);
    if (const uint32_t point = ctx.r3.u32; point != 0)
        g_memory.Write<float>(point, float(Spread(g_memory.Read<float>(point))));
}

WIIU_ORIGINAL(normalizeScreenPosition__11CGuiManagerSFRCQ2_4Math7igVec2f);
WIIU_HOOK(normalizeScreenPosition__11CGuiManagerSFRCQ2_4Math7igVec2f)
{
    WIIU_CALL_ORIGINAL(normalizeScreenPosition__11CGuiManagerSFRCQ2_4Math7igVec2f);
    if (const uint32_t point = ctx.r3.u32; point != 0)
        g_memory.Write<float>(point, float(g_memory.Read<float>(point) / Widening()));
}

// Each frame the fade puts its sprites, the full-screen colours, back over the interface's 1280x720.
namespace
{
    void UpdateFade(PPCContext& ctx, uint8_t* base, PPCFunc* original)
    {
        // igSprite: the four corners (two floats each), then whether they changed.
        constexpr uint32_t Corners = 8, Changed = 0xA8;
        static const uint32_t field = alchemy::FieldOffset("k_spriteList__Q2_8CGuiFade10MetaFields");
        const uint32_t list = field != 0 ? g_memory.Read<uint32_t>(ctx.r3.u32 + field) : 0;
        original(ctx, base);
        const uint32_t count = list != 0 && Widening() > 1.001 ? g_memory.Read<uint32_t>(list + 8) : 0;
        for (uint32_t i = 0; i < count; i++)
        {
            const uint32_t sprite = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(list + 0x14) + 4 * i);
            for (uint32_t corner = 0; corner < 4; corner++)
                g_memory.Write<float>(sprite + Corners + 8 * corner, float(Spread(corner % 2 == 0 ? 0 : ScreenWidth)));
            g_memory.Write<uint8_t>(sprite + Changed, 1);
        }
    }
}

// (fade, seconds): SuperChargers'.
WIIU_ORIGINAL(update__8CGuiFadeFf);
WIIU_HOOK(update__8CGuiFadeFf) { UpdateFade(ctx, base, wiiu_original_update__8CGuiFadeFf); }

// (fade, seconds, ...): Imaginators'.
WIIU_ORIGINAL(update__8CGuiFadeFfb);
WIIU_HOOK(update__8CGuiFadeFfb) { UpdateFade(ctx, base, wiiu_original_update__8CGuiFadeFfb); }
