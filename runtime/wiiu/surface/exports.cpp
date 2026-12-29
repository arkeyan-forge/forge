// The GX2 calls that only compute sizes. The ones a display list may hold are in gx2/.
#include "wiiu/guest.h"
#include "wiiu/surface/surface.h"
#include <algorithm>
#include <cstdio>
#include <iterator>

using namespace wiiu;

namespace
{
    // GX2CalcTVSize and GX2CalcDRCSize: every buffer of the screen's, one after the other.
    void ScreenSize(const PPCContext& ctx, uint8_t* base, uint32_t width, uint32_t height)
    {
        const uint32_t buffers = std::clamp(Arg(ctx, base, 2), 1u, 4u);
        surface::Surface screen{};
        screen.dim = surface::Dim2D;
        screen.width = width;
        screen.height = height;
        screen.depth = screen.mipLevels = 1;
        screen.format = Arg(ctx, base, 1);
        screen.use = surface::UseColorBuffer | surface::UseScanBuffer;
        surface::Calculate(screen);
        const uint32_t image = (screen.imageSize + screen.alignment - 1) / screen.alignment * screen.alignment;
        if (const uint32_t size = Arg(ctx, base, 3); size != 0)
            g_memory.Write<uint32_t>(size, image * buffers);
        if (const uint32_t scale = Arg(ctx, base, 4); scale != 0)
            g_memory.Write<uint32_t>(scale, 0);
    }
}

WIIU_EXPORT(GX2CalcSurfaceSizeAndAlignment)
{
    const uint32_t guest = Arg(ctx, base, 0);
    surface::Surface surface = surface::Read(guest);
    if (surface::ElementBytes(surface.format) == 0)
        fprintf(
            stderr, "[wiiu] surface: no size for format %03X (%ux%u)\n", surface.format, surface.width, surface.height);
    surface::Calculate(surface);
    surface::Write(guest, surface);
}

WIIU_EXPORT(GX2GetSurfaceMipSliceSize)
{
    Return(ctx, surface::MipSliceBytes(surface::Read(Arg(ctx, base, 0)), Arg(ctx, base, 1)));
}

WIIU_EXPORT(GX2GetSurfaceSwizzle) { Return(ctx, surface::Read(Arg(ctx, base, 0)).swizzle >> 8 & 0xFF); }

WIIU_EXPORT(GX2CalcDepthBufferHiZInfo)
{
    const uint32_t depthBuffer = Arg(ctx, base, 0), size = Arg(ctx, base, 1), align = Arg(ctx, base, 2);
    uint32_t bytes, alignment;
    surface::HiZInfo(surface::Read(depthBuffer), bytes, alignment);
    g_memory.Write<uint32_t>(depthBuffer + 0x84, bytes);
    if (size != 0)
        g_memory.Write<uint32_t>(size, bytes);
    if (align != 0)
        g_memory.Write<uint32_t>(align, alignment);
}

// (colour buffer, size*, alignment*): what a multisampled target keeps beside its texels. The host has nothing to put there,
// but the game allocates it.
WIIU_EXPORT(GX2CalcColorBufferAuxInfo)
{
    const uint32_t size = Arg(ctx, base, 1), align = Arg(ctx, base, 2);
    if (size != 0)
        g_memory.Write<uint32_t>(size, 0x800);
    if (align != 0)
        g_memory.Write<uint32_t>(align, 0x800);
}

WIIU_EXPORT(GX2GetSurfaceFormatBits)
{
    const uint32_t format = Arg(ctx, base, 0), side = surface::ElementSide(format);
    Return(ctx, surface::ElementBytes(format) * 8 / (side * side));
}

WIIU_EXPORT(GX2CalcTVSize)
{
    // GX2TVRenderMode: 480 narrow, 480 wide, 720, (720 stereo), 1080.
    constexpr uint32_t Sizes[][2] = { { 1280, 720 }, { 640, 480 }, { 854, 480 }, { 1280, 720 }, { 1280, 720 },
        { 1920, 1080 } };
    const uint32_t* size = Sizes[std::min<uint32_t>(Arg(ctx, base, 0), std::size(Sizes) - 1)];
    ScreenSize(ctx, base, size[0], size[1]);
}

WIIU_EXPORT(GX2CalcDRCSize) { ScreenSize(ctx, base, 854, 480); }
