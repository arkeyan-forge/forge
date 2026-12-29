// Ultrawide: in a window wider than 16:9 the host shows the game's 16:9 frame stretched to it (gx2::PictureAspect). The
// world's camera sees that much more on the sides (the vertical field of view stays). The interface, sprites before a
// camera of their own, is squeezed by as much: it keeps its shape, centred, in coordinates that go on past its two sides.
// The game's own aspect ratio stays 16:9: with it the scripts turn a place in the world into the interface's coordinates.
// A sprite from one side of the screen to the other (a menu's sky, a bar, a dark veil) is stretched to the picture's sides;
// a film keeps its shape.
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"
#include <cmath>

namespace
{
    constexpr uint32_t Fov = 0x48, Aspect = 0x4C; // tfbViewport::traversalContext: degrees, across the picture
    constexpr double Radians = 0.017453292519943295;
    // tfbSprite::SpriteGeo: its matrices (one a scene state) and its sprite; tfbSpriteInfo's name and texture,
    // whose movie is open, or named.
    constexpr uint32_t Name = 8, Matrices = 0x28, Sprite = 0x50, SpriteTexture = 0xD0, MovieOpen = 0x18,
                       MovieNamed = 0x1C;
    constexpr double ScreenWidth = 1280, ScreenHeight = 720; // the interface's coordinates

    // How much wider than 16:9 the picture is shown: 1, or more.
    double Widening() { return wiiu::gx2::PictureAspect() * 9.0 / 16.0; }

    double Widened(double radians, double widening) { return 2 * std::atan(std::tan(radians / 2) * widening); }

    void StretchToSides(uint32_t geometry, double widening)
    {
        const uint32_t matrix =
            g_memory.Read<uint32_t>(geometry + Matrices) + 64 * alchemy::Global("_logicIndex__Q2_7tfbCore10sceneState");
        const auto at = [&](uint32_t row, uint32_t column) { return matrix + 16 * row + 4 * column; };
        const auto size = [&](uint32_t row, uint32_t column) {
            return std::abs(double(g_memory.Read<float>(at(row, column))));
        };
        const uint32_t sprite = g_memory.Read<uint32_t>(geometry + Sprite);
        const uint32_t texture = g_memory.Read<uint32_t>(sprite + SpriteTexture);
        // The four shadows of the picture's corners, one picture turned four ways.
        const bool corner = alchemy::Text(g_memory.Read<uint32_t>(sprite + Name)).starts_with("GameplayOverlay_");
        // Half of the screen too: a background made of two pictures side by side.
        const bool background = size(0, 0) > ScreenWidth / 2 - 1 && size(2, 2) > ScreenHeight - 1;
        const bool turned = size(0, 2) > 1 || size(2, 0) > 1;
        const bool film = texture != 0 && (g_memory.Read<uint32_t>(texture + MovieOpen) |
                                              g_memory.Read<uint32_t>(texture + MovieNamed)) != 0;
        if (!corner && (turned || film || !(background || size(0, 0) > ScreenWidth - 1)))
            return;
        const double x = g_memory.Read<float>(at(3, 0));
        g_memory.Write<float>(at(3, 0), float(ScreenWidth / 2 + (x - ScreenWidth / 2) * widening));
        if (!corner)
            g_memory.Write<float>(at(0, 0), float(g_memory.Read<float>(at(0, 0)) * widening));
    }
}

// (context): a view's camera, before its matrices and what they leave out.
WIIU_ORIGINAL(compute__Q2_11tfbViewport16traversalContextFv);
WIIU_HOOK(compute__Q2_11tfbViewport16traversalContextFv)
{
    const uint32_t context = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(compute__Q2_11tfbViewport16traversalContextFv);
    const double widening = Widening();
    if (widening <= 1.001)
        return;
    const double fov = g_memory.Read<float>(context + Fov) * Radians;
    g_memory.Write<float>(context + Fov, float(Widened(fov, widening) / Radians));
    g_memory.Write<float>(context + Aspect, float(g_memory.Read<float>(context + Aspect) * widening));
}

// (matrix, clip space, horizontal field of view, vertical one or below 0, aspect, ...): the interface's only.
WIIU_ORIGINAL(makePerspectiveProjection__11tfbViewportFRQ2_4Math11igMatrix44ffN82b);
WIIU_HOOK(makePerspectiveProjection__11tfbViewportFRQ2_4Math11igMatrix44ffN82b)
{
    if (const double widening = Widening(); widening > 1.001)
    {
        ctx.f1.f64 = float(Widened(ctx.f1.f64, widening));
        ctx.f3.f64 = float(ctx.f3.f64 * widening);
    }
    WIIU_CALL_ORIGINAL(makePerspectiveProjection__11tfbViewportFRQ2_4Math11igMatrix44ffN82b);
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
