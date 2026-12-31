// Ultrawide: in a window wider than 16:9 the host shows the game's 16:9 frame stretched to it (gx2::PictureAspect). The
// world's camera sees that much more on the sides (the vertical field of view stays). The interface, sprites before a
// camera of their own, is squeezed by as much: it keeps its shape, centred, in coordinates that go on past its two sides.
// The game's own aspect ratio stays 16:9: with it the scripts turn a place in the world into the interface's coordinates.
// A sprite from one side of the screen to the other (a menu's sky, a bar, a dark veil) is stretched to the picture's sides;
// a film keeps its shape.
#include "macros.h"
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"
#include <cmath>

namespace
{
    constexpr uint32_t CameraFov = 0x30, CameraAspect = 0x34; // igRenderCamera: degrees, across the picture
    // tfbSprite::SpriteGeo: its matrix and its sprite; tfbSpriteInfo's name and what it shows.
    constexpr uint32_t Matrix = 0x30, Sprite = 0x98, Name = 8, Shown = 0xD8;
    constexpr double ScreenWidth = 1280, ScreenHeight = 720; // the interface's coordinates
    constexpr double Radians = 0.017453292519943295;

    thread_local bool g_worldCamera = false; // the projections computed now are the world's

    // How much wider than 16:9 the picture is shown: 1, or more.
    double Widening() { return wiiu::gx2::PictureAspect() * 9.0 / 16.0; }

    double Widened(double radians, double widening) { return 2 * std::atan(std::tan(radians / 2) * widening); }

    void StretchToSides(uint32_t geometry, double widening)
    {
        const auto at = [&](uint32_t row, uint32_t column) { return geometry + Matrix + 16 * row + 4 * column; };
        const auto size = [&](uint32_t row, uint32_t column) {
            return std::abs(double(g_memory.Read<float>(at(row, column))));
        };
        const uint32_t sprite = g_memory.Read<uint32_t>(geometry + Sprite);
        // The four shadows of the picture's corners, one picture turned four ways.
        const bool corner = alchemy::Text(g_memory.Read<uint32_t>(sprite + Name)).starts_with("GameplayOverlay_");
        // Half of the screen too: a background made of two pictures side by side.
        const bool background = size(0, 0) > ScreenWidth / 2 - 1 && size(2, 2) > ScreenHeight - 1;
        const bool turned = size(0, 2) > 1 || size(2, 0) > 1;
        const bool film = macros::NameOf(g_memory.Read<uint32_t>(sprite + Shown)).starts_with("Movies/");
        if (!corner && (turned || film || !(background || size(0, 0) > ScreenWidth - 1)))
            return;
        const double x = g_memory.Read<float>(at(3, 0));
        g_memory.Write<float>(at(3, 0), float(ScreenWidth / 2 + (x - ScreenWidth / 2) * widening));
        if (!corner)
            g_memory.Write<float>(at(0, 0), float(g_memory.Read<float>(at(0, 0)) * widening));
    }
}

// (camera): the world's camera, once a frame.
WIIU_ORIGINAL(update__Q2_9tfbRender21tfbScriptDrivenCameraFv);
WIIU_HOOK(update__Q2_9tfbRender21tfbScriptDrivenCameraFv)
{
    const uint32_t camera = ctx.r3.u32;
    const double widening = Widening();
    g_worldCamera = widening > 1.001;
    WIIU_CALL_ORIGINAL(update__Q2_9tfbRender21tfbScriptDrivenCameraFv);
    if (!g_worldCamera)
        return;
    g_worldCamera = false;
    const double fov = g_memory.Read<float>(camera + CameraFov) * Radians;
    g_memory.Write<float>(camera + CameraFov, float(Widened(fov, widening) / Radians));
    g_memory.Write<float>(camera + CameraAspect, float(g_memory.Read<float>(camera + CameraAspect) * widening));
}

// (matrix, horizontal field of view, vertical one or below 0, aspect, near, far)
WIIU_ORIGINAL(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41);
WIIU_HOOK(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41)
{
    if (g_worldCamera)
    {
        const double widening = Widening();
        ctx.f1.f64 = float(Widened(ctx.f1.f64, widening));
        ctx.f3.f64 = float(ctx.f3.f64 * widening);
    }
    WIIU_CALL_ORIGINAL(makePerspectiveProjectionRadians__Q2_4Math11igMatrix44fFfN41);
}

// (matrix, clip space, horizontal field of view, vertical one or below 0, aspect, ...): the interface's only.
WIIU_ORIGINAL(makePerspectiveProjection__9tfbRenderFRQ2_4Math11igMatrix44ffN82b);
WIIU_HOOK(makePerspectiveProjection__9tfbRenderFRQ2_4Math11igMatrix44ffN82b)
{
    if (const double widening = Widening(); widening > 1.001)
    {
        ctx.f1.f64 = float(Widened(ctx.f1.f64, widening));
        ctx.f3.f64 = float(ctx.f3.f64 * widening);
    }
    WIIU_CALL_ORIGINAL(makePerspectiveProjection__9tfbRenderFRQ2_4Math11igMatrix44ffN82b);
}

// (sprite's geometry, scale, seconds): its size and place, whenever one of them changes.
WIIU_ORIGINAL(resolveAppearance__Q2_9tfbSprite9SpriteGeoFRQ2_4Math7igVec3ff);
WIIU_HOOK(resolveAppearance__Q2_9tfbSprite9SpriteGeoFRQ2_4Math7igVec3ff)
{
    const uint32_t geometry = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(resolveAppearance__Q2_9tfbSprite9SpriteGeoFRQ2_4Math7igVec3ff);
    if (const double widening = Widening(); widening > 1.001)
        StretchToSides(geometry, widening);
}
