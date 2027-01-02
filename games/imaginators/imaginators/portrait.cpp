// Imaginators: a created character's HUD portrait is a crop of a resolved frame that the game copies on the CPU; resolves
// stay on the host GPU, so the copy read zeros and the portrait was black (#47). The copy's source is written back to
// guest memory first (d3d/resolve_writeback.h; games/imaginators/imaginators/docs/research.md, "The created character's portrait").
#include "creation_portrait.h"
#include "xbox360/d3d/resolve_writeback.h"
#include "game_hooks.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_Texture_CpuCopy
PPC_FUNC_IMPL(GAME_IMP(Texture_CpuCopy));

PPC_FUNC(GAME_HOOK(Texture_CpuCopy))
{
    if (ctx.r3.u32 != 0)
        d3d::WriteBackResolvedTexture(ctx.r3.u32 + 4); // the engine's texture object: its D3D texture at +4
    GAME_IMP(Texture_CpuCopy)(ctx, base);
}
#endif

#ifdef GAME_HOOK_Portrait_Shrink
PPC_FUNC_IMPL(GAME_IMP(Portrait_Shrink));

// A made creation's own picture: the HUD's 128x128 portrait once the game made it, saved for the Toy Box and the launcher
// (creation_portrait.h).
PPC_FUNC(GAME_HOOK(Portrait_Shrink))
{
    // Non-volatile registers are the caller's locals here: the call is told by its return address and arguments.
    const bool hudPortrait = uint32_t(ctx.lr) == GAME_PORTRAIT_SHRINK_RETURN && ctx.r5.u32 == 128 && ctx.r6.u32 == 128;
    const uint32_t image = ctx.r3.u32;
    GAME_IMP(Portrait_Shrink)(ctx, base);
    if (!hudPortrait || image == 0)
        return;
    const int width = PPC_LOAD_U16(image + 52), height = PPC_LOAD_U16(image + 54);
    const uint32_t format = PPC_LOAD_U32(image + 64), handle = PPC_LOAD_U32(image + 76);
    if (format == 0 || (PPC_LOAD_U8(format + 20) & ~7) != 32 || width <= 0 || height <= 0 || handle == 0 ||
        (PPC_LOAD_U32(handle) & 0x07FFFFFF) < uint32_t(width * height * 4))
        return;
    const uint32_t pixels = PPC_LOAD_U32(handle + 12) != 0 ? PPC_LOAD_U32(handle + 12) : PPC_LOAD_U32(handle + 4);
    if (pixels != 0)
        imaginators::SaveCreationPortrait(imaginators::PortraitImage(base + pixels + 1, width, height, width * 4));
}
#endif
