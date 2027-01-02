// A made creation's own picture, kept in the collection as on the Xbox 360 (games/imaginators/imaginators/portrait.cpp). This edition
// takes the HUD's portrait with its photo album: the photo the GUI manager waits for is the HUD's, the others are the
// player's selfies.
#include "../imaginators/creation_portrait.cpp" // NOLINT(bugprone-suspicious-include)
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"

namespace
{
    // The photo the HUD's portrait task waits for, 0 when there is none.
    uint32_t HudPhoto()
    {
        const uint32_t manager = alchemy::Global("_Instance__11CGuiManager");
        const uint32_t field = alchemy::FieldOffset("k_portraitTask__Q2_11CGuiManager10MetaFields");
        const uint32_t photo =
            alchemy::FieldOffset("k_loadingPortrait__Q3_11CGuiManager17CCYOSPortraitTask10MetaFields");
        const uint32_t task = manager != 0 && field != 0 ? g_memory.Read<uint32_t>(manager + field) : 0;
        return task != 0 && photo != 0 ? g_memory.Read<uint32_t>(task + photo) : 0;
    }
}

// (album, igImage2**, photo**, actor, name): the photo just taken, its pixels in memory.
WIIU_ORIGINAL(
    createPhotoInternal__11CPhotoAlbumF39igSmartPointer__tm__17_Q2_3Gfx8igImage239igSmartPointer__tm__17_14CPhotoInstanceP6CActorQ2_4Core11igStringRef);
WIIU_HOOK(
    createPhotoInternal__11CPhotoAlbumF39igSmartPointer__tm__17_Q2_3Gfx8igImage239igSmartPointer__tm__17_14CPhotoInstanceP6CActorQ2_4Core11igStringRef)
{
    static const uint32_t widthField = alchemy::FieldOffset("k_width__Q3_3Gfx8igImage210MetaFields"),
                          heightField = alchemy::FieldOffset("k_height__Q3_3Gfx8igImage210MetaFields"),
                          dataField = alchemy::FieldOffset("k_data__Q3_3Gfx8igImage210MetaFields");
    const uint32_t image = g_memory.Read<uint32_t>(ctx.r4.u32), photo = g_memory.Read<uint32_t>(ctx.r5.u32);
    if (image != 0 && photo != 0 && photo == HudPhoto() && dataField != 0)
    {
        const int width = g_memory.Read<uint16_t>(image + widthField),
                  height = g_memory.Read<uint16_t>(image + heightField);
        const uint32_t handle = g_memory.Read<uint32_t>(image + dataField);
        // An igMemory: its size in the low bits, then its address.
        const uint32_t pixels = handle != 0 ? g_memory.Read<uint32_t>(handle + 4) : 0;
        if (width > 0 && height > 0 && pixels != 0 &&
            (g_memory.Read<uint32_t>(handle) & 0x07FFFFFF) == uint32_t(width) * uint32_t(height) * 4)
            imaginators::SaveCreationPortrait(imaginators::PortraitImage(
                static_cast<const uint8_t*>(g_memory.Translate(pixels)), width, height, width * 4));
    }
    WIIU_CALL_ORIGINAL(
        createPhotoInternal__11CPhotoAlbumF39igSmartPointer__tm__17_Q2_3Gfx8igImage239igSmartPointer__tm__17_14CPhotoInstanceP6CActorQ2_4Core11igStringRef);
}
