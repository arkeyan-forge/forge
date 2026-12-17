// Spyro's Adventure: Players 3 and 4's Skylander screen (extra_players.h).
#include "extra_players.h"
#include <cstring>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)

using namespace ssaextra;

// The menus keep their player at +8800 (+8872 for the Skylander screen) of the game object, and read its figure and
// nickname from the figure table and its model from the figure models' slot, which have room for Players 1 and 2
// only. While a menu function runs for Player 3 or 4, the player is slot 0 or 1 with the player's character, figure
// and nickname standing in for the slot's.
PPC_EXTERN_FUNC(GAME_FUNC_Game_Get);
PPC_EXTERN_FUNC(GAME_FUNC_FigureModels_Get);
namespace
{
    // The slot whose model list holds the character's model: the menu cannot load one while the game is paused.
    // Players 3 and 4 join through Player 2's slot, so slot 1 when neither does.
    uint32_t ModelSlot(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        const uint32_t models = GuestCall(ctx, base, GAME_FUNC_FigureModels_Get, 0, 0);
        const uint32_t key = g_memory.Read<uint32_t>(character + 348);
        for (uint32_t s = 0; s < 2; s++)
        {
            const uint32_t end = models + 17120 + 32 * s;
            uint32_t node = g_memory.Read<uint32_t>(end + 4);
            for (int n = 0; node != end && node != 0 && n < 256; n++, node = g_memory.Read<uint32_t>(node + 4))
                if (g_memory.Read<uint32_t>(node + 12) == key)
                    return s;
        }
        return 1;
    }

    template <void (*F)(PPCContext&, uint8_t*)>
    void ForExtraPlayer(PPCContext& ctx, uint8_t* base)
    {
        if (!ExtrasIn() || g_redirectSlot >= 0)
        {
            F(ctx, base);
            return;
        }
        const uint32_t game = GuestCall(ctx, base, GAME_FUNC_Game_Get, 0, 0);
        const uint32_t player = g_memory.Read<uint32_t>(game + 8800), stats = g_memory.Read<uint32_t>(game + 8872);
        const uint32_t p = player == 2 || player == 3 ? player : stats == 2 || stats == 3 ? stats : 0;
        Extra* extra = p != 0 ? &g_extra[p - 2] : nullptr;
        if (extra == nullptr || extra->figure == 0 || extra->character == 0)
        {
            F(ctx, base);
            return;
        }
        const uint32_t s = ModelSlot(ctx, base, extra->character);
        const uint32_t figureWord = game::FigureTable + 4 * s, nameBlock = game::FigureTable + 157 + 32 * s;
        const uint32_t keptFigure = g_memory.Read<uint32_t>(figureWord);
        uint8_t keptName[32];
        std::memcpy(keptName, g_memory.Translate(nameBlock), 32);
        g_memory.Write<uint32_t>(figureWord, extra->figure);
        std::memcpy(g_memory.Translate(nameBlock), extra->name, 32);
        if (player == p)
            g_memory.Write<uint32_t>(game + 8800, s);
        if (stats == p)
            g_memory.Write<uint32_t>(game + 8872, s);
        g_redirectSlot = int(s);
        g_redirectPlayer = int(p);
        F(ctx, base);
        g_redirectSlot = g_redirectPlayer = -1;
        if (player == p && g_memory.Read<uint32_t>(game + 8800) == s)
            g_memory.Write<uint32_t>(game + 8800, p);
        if (stats == p && g_memory.Read<uint32_t>(game + 8872) == s)
            g_memory.Write<uint32_t>(game + 8872, p);
        std::memcpy(extra->name, g_memory.Translate(nameBlock), 32); // a rename on the Manage page
        std::memcpy(g_memory.Translate(nameBlock), keptName, 32);
        g_memory.Write<uint32_t>(figureWord, keptFigure);
    }
}

#define SSA_MENU_FUNC(name)                                                                                            \
    PPC_FUNC_IMPL(__imp__##name);                                                                                      \
    PPC_FUNC(name) { ForExtraPlayer<__imp__##name>(ctx, base); }

// The functions that read +8800 or +8872 (the in-play input, sub_826D8448, sets them).
SSA_MENU_FUNC(sub_826963E8)
SSA_MENU_FUNC(sub_826978A0)
SSA_MENU_FUNC(sub_82697AE0)
SSA_MENU_FUNC(sub_826986A8)
SSA_MENU_FUNC(sub_8269D8F0)
SSA_MENU_FUNC(sub_8269F768)
SSA_MENU_FUNC(sub_8269F938)
SSA_MENU_FUNC(sub_8269FE78)
SSA_MENU_FUNC(sub_826A1B00)
SSA_MENU_FUNC(sub_826A7640)
SSA_MENU_FUNC(sub_826B9B50)
SSA_MENU_FUNC(sub_826CCE58)
SSA_MENU_FUNC(sub_826CED18)
SSA_MENU_FUNC(sub_826D0120)
SSA_MENU_FUNC(sub_826D0340)
SSA_MENU_FUNC(sub_826D32B0)
SSA_MENU_FUNC(sub_826D36E8)
SSA_MENU_FUNC(sub_826D3880)
SSA_MENU_FUNC(sub_826D59B8)
SSA_MENU_FUNC(sub_826D5D38)
SSA_MENU_FUNC(sub_826D64D0)
SSA_MENU_FUNC(sub_826DA320)

#endif
