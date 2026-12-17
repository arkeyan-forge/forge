// Spyro's Adventure: Players 3 and 4 (#599, docs/engines/lux/players.md). The game has two players; Players 3 and 4
// are player indices 2 and 3, on pad records 2 and 3. A pad on record 2 or 3 pressing A once Players 1 and 2 have their
// figures joins through Player 2's slot, while the game waits for the portal: Player 2's figure word and per-player
// blocks are set aside, Player 2's controller reads the record the joining pad came from, and the joining pad takes
// Player 2's record. The game then asks "Player 2" for a figure, with Player 3's or 4's line (player_text.h), and
// backing out works as it does for Player 2. The next figure on the portal that no player holds is the joining
// player's: it is reported to the game as placed on Player 2's place, so the game loads it, spawns it as Player 2 and
// plays its arrival. Once it is in, the character is given the player's index, Player 2 gets everything back, and the
// figure is kept from the game from then on (no "too many figures"). The player's pad record is locked like Players 1
// and 2's (the pad poll clears the unlocked records). A figure taken off is reported the same way, so the game asks
// again and backing out drops the player; after a level change the figure comes in again. Off unless
// ARKEYAN_SSA_PLAYERS=4.
#include "game_hooks.h"
#include "host/env.h"
#include "host/settings.h"
#include "host/input.h"
#include "memory.h"
#include "player_text.h"
#include "player_ring.h"
#include "d3d/xenos.h"
#include "host/glyph_draw.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)
PPC_EXTERN_FUNC(GAME_FUNC_Pad_Swap);
PPC_EXTERN_FUNC(GAME_FUNC_Portal_FigurePlaced);
PPC_EXTERN_FUNC(GAME_FUNC_Portal_FigureRemoved);
PPC_EXTERN_FUNC(GAME_FUNC_Character_OfPlayer);
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Release);
// Players 3 and 4's HUD: the UI manager's scene loader, its listeners, the group tree's next, group lookup and show.
PPC_EXTERN_FUNC(GAME_HOOK(Ui_LoadScene));
PPC_EXTERN_FUNC(GAME_FUNC_Tree_Next);
PPC_EXTERN_FUNC(GAME_FUNC_Ui_FindGroup);
PPC_EXTERN_FUNC(GAME_FUNC_Ui_ShowGroup);
PPC_EXTERN_FUNC(GAME_FUNC_Ui_FindWidget);
PPC_EXTERN_FUNC(GAME_HOOK(Hud_PanelUpdate));
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Find);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Value);
PPC_EXTERN_FUNC(GAME_FUNC_Ui_FormatText);

namespace
{
    constexpr uint32_t HudMenu = 0x82C56AF8 + 3260; // UIHUDMenu
    constexpr uint32_t PadRecords = game::PadButtons - 148, PlayerBits = game::FigureTable + 8;
    constexpr uint32_t Player2Bit = 4, ButtonA = 0x1000, Frames30s = 900;

    // Player 2's data the join borrows: its address and size. Not the arrival effect's per-player record: it holds lists
    // the arrival links into, and the figure setter clears it for every new figure (sub_828F3FD0).
    struct Borrowed
    {
        uint32_t address, size;
    };
    constexpr Borrowed Player2Data[] = {
        { game::FigureTable + 4, 4 }, // the figure
        { game::FigureTable + 12 + 48, 48 }, // where Player 2 came in
        { game::FigureTable + 157 + 32, 32 }, // Player 2's block
        { game::PortalManager + 36, 4 }, // the figure's key
        { game::PortalManager + 188, 4 }, // the figure's id
    };
    constexpr uint32_t BorrowedBytes = 4 + 48 + 32 + 4 + 4;

    struct Extra
    {
        uint32_t figure = 0, character = 0;
        int slot = -1; // the portal object's slot the figure is in
        uint16_t toy = 0; // and its toy type there
        uint8_t name[32] = {}; // the figure table's 32-byte block for the player (its nickname)
    };
    Extra g_extra[2]; // player indices 2 and 3: Players 3 and 4

    // The player joining through Player 2's slot.
    struct Join
    {
        int index = 0; // 2 or 3 while one joins, else 0
        int record = 0; // the pad record the joining pad pressed A on, which Player 2's controller reads meanwhile
        uint32_t controller = 0; // Player 2's controller
        uint8_t saved[BorrowedBytes] = {};
        uint32_t figure = 0; // the joining player's figure, once placed
        int slot = -1; // its slot in the portal object, and its toy type there
        uint16_t toy = 0;
        uint32_t old = 0; // the controller of the character whose figure was taken off, when the player asks again
        bool queued = false;
        uint32_t frames = 0; // frames since the figure was queued
    };
    Join g_join;
    bool g_lastA[2] = {}; // A on pad records 2 and 3 last frame

    bool Enabled()
    {
        static const bool on = [] {
            const char* value = arkeyanenv::Get("ARKEYAN_SSA_PLAYERS");
            const bool four = value != nullptr && std::strcmp(value, "4") == 0;
            if (four)
                fprintf(stderr, "[players] Players 3 and 4 on\n");
            return four;
        }();
        return on;
    }

    void SwapRecords(PPCContext& ctx, uint8_t* base, int a, int b)
    {
        if (a == b)
            return;
        const PPCContext saved = ctx;
        ctx.r3.u64 = uint64_t(a);
        ctx.r4.u64 = uint64_t(b);
        ctx.r5.u64 = 1;
        GAME_FUNC_Pad_Swap(ctx, base);
        ctx = saved;
    }

    uint32_t PlayerCharacter(PPCContext& ctx, uint8_t* base, int index)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t out = ctx.r1.u32 + 80;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = uint64_t(index);
        GAME_FUNC_Character_OfPlayer(ctx, base);
        const uint32_t character = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return character;
    }

    uint32_t RecordUser(int record)
    {
        return g_memory.Read<uint32_t>(PadRecords + uint32_t(record) * game::PadStride + 4);
    }

    // The portal object's slot (0 to 3) Portal_ExtraFigure reports: the first with a figure that no place holds, -1 when
    // none.
    int ExtraSlot()
    {
        for (uint32_t i = 0; i < 4; i++)
        {
            const uint32_t slot = game::PortalObject + 4 + 88 * i, state = g_memory.Read<uint32_t>(slot);
            const uint32_t present = state != 0 ? g_memory.Read<uint32_t>(state) : 0;
            if ((present != 1 && present != 3) || g_memory.Read<uint32_t>(game::PortalObject + 5060 + 4 * i) != 32)
                continue;
            bool held = false;
            for (uint32_t place = 0; place < 3; place++)
                held = held || g_memory.Read<uint32_t>(game::PortalObject + 5032 + 4 * place) == slot;
            if (!held)
                return int(i);
        }
        return -1;
    }

    uint16_t SlotToy(int slot) { return g_memory.Read<uint16_t>(game::PortalObject + 372 + 32 * uint32_t(slot)); }

    // Whether the portal object's slot still holds the figure with that toy type.
    bool SlotHolds(int slot, uint16_t toy)
    {
        if (slot < 0)
            return false;
        const uint32_t state = g_memory.Read<uint32_t>(game::PortalObject + 4 + 88 * uint32_t(slot));
        const uint32_t present = state != 0 ? g_memory.Read<uint32_t>(state) : 0;
        return (present == 1 || present == 3) && SlotToy(slot) == toy;
    }

    bool Hidden(uint32_t figure)
    {
        return figure != 0 && (figure == g_extra[0].figure || figure == g_extra[1].figure || figure == g_join.figure);
    }

    // The portal manager's queue of figure reports (a list: head at +0, next at +4).
    int QueueLength()
    {
        int length = 0;
        for (uint32_t node = g_memory.Read<uint32_t>(game::PortalManager + 4);
            node != game::PortalManager && node != 0 && length < 64; node = g_memory.Read<uint32_t>(node + 4))
            length++;
        return length;
    }

    void CopyPlayer2Data(bool save)
    {
        uint32_t at = 0;
        for (const Borrowed& data : Player2Data)
        {
            uint8_t* guest = static_cast<uint8_t*>(g_memory.Translate(data.address));
            if (save)
                std::memcpy(g_join.saved + at, guest, data.size);
            else
                std::memcpy(guest, g_join.saved + at, data.size);
            at += data.size;
        }
    }

    // Player 2 gets its pad record, controller, figure and blocks back; the joining pad goes to its own record.
    void RestorePlayer2(PPCContext& ctx, uint8_t* base)
    {
        SwapRecords(ctx, base, 1, g_join.record);
        SwapRecords(ctx, base, g_join.record, g_join.index);
        if (g_join.controller != 0)
            g_memory.Write<uint32_t>(g_join.controller + 28, 1);
        CopyPlayer2Data(false);
        ssaplayers::SetPromptStandIn(0);
        // The HUD reads Player 2's gold once per character (UIHUDMenu +1067), and read the joining one's meanwhile.
        g_memory.Write<uint8_t>(HudMenu + 1067, 0);
    }

    void StartJoin(PPCContext& ctx, uint8_t* base, int record)
    {
        const int index = g_extra[0].figure == 0 ? 2 : 3;
        const uint32_t player2 = PlayerCharacter(ctx, base, 1);
        g_join = {};
        g_join.index = index;
        g_join.record = record;
        g_join.controller = player2 != 0 ? g_memory.Read<uint32_t>(player2 + 396) : 0;
        CopyPlayer2Data(true);
        ssaplayers::SetPromptStandIn(index + 1);
        SwapRecords(ctx, base, record, 1);
        if (g_join.controller != 0)
            g_memory.Write<uint32_t>(g_join.controller + 28, uint32_t(record));
        g_memory.Write<uint32_t>(game::FigureTable + 4, 0);
        fprintf(stderr,
            "[players] Player %d joins: pad record %d (user %u), through Player 2's slot (Player 2's controller %08X, "
            "portal queue %d)\n",
            index + 1, record, RecordUser(1), g_join.controller, QueueLength());
    }

    // Whether the game holds the players still (a cinematic, a dialog): the game master's +80 set or its +116 above 0,
    // what the players' controllers check before they read a stick.
    bool GameHoldsPlayers(PPCContext& ctx, uint8_t* base)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_LevelManager_Get(ctx, base);
        const uint32_t master = ctx.r3.u32;
        ctx = saved;
        return master != 0 &&
               (g_memory.Read<uint32_t>(master + 80) != 0 || int8_t(g_memory.Read<uint8_t>(master + 116)) > 0);
    }

    // A player whose character is gone with its level: their figure, still on the portal, is reported placed again
    // through Player 2's slot once the new level plays and the game lets the players move (not during the level's
    // opening cinematic, where Player 2's character is not where Player 2 starts).
    void StartRespawn(PPCContext& ctx, uint8_t* base, int index)
    {
        Extra& extra = g_extra[index - 2];
        const uint32_t player2 = PlayerCharacter(ctx, base, 1);
        g_join = {};
        g_join.index = index;
        g_join.record = index;
        g_join.controller = player2 != 0 ? g_memory.Read<uint32_t>(player2 + 396) : 0;
        CopyPlayer2Data(true);
        ssaplayers::SetPromptStandIn(index + 1);
        SwapRecords(ctx, base, index, 1);
        if (g_join.controller != 0)
            g_memory.Write<uint32_t>(g_join.controller + 28, uint32_t(index));
        g_memory.Write<uint32_t>(game::FigureTable + 4, 0);
        g_join.figure = extra.figure;
        g_join.slot = extra.slot;
        g_join.toy = extra.toy;
        extra = {};
        fprintf(stderr, "[players] Player %d's character is gone with the level: figure %08X comes in again\n",
            index + 1, g_join.figure);
    }

    // A player's figure taken off: as for Player 2, the game hides their character and asks them for a figure (in
    // Player 2's slot, the character there for the call), and backing out drops them.
    void StartRejoin(PPCContext& ctx, uint8_t* base, int index)
    {
        static const uint32_t key = g_memory.SystemAlloc(4);
        Extra& extra = g_extra[index - 2];
        const uint32_t player2 = PlayerCharacter(ctx, base, 1);
        g_join = {};
        g_join.index = index;
        g_join.record = index;
        g_join.old = g_memory.Read<uint32_t>(extra.character + 396);
        g_join.controller = player2 != 0 ? g_memory.Read<uint32_t>(player2 + 396) : 0;
        CopyPlayer2Data(true);
        ssaplayers::SetPromptStandIn(index + 1);
        SwapRecords(ctx, base, index, 1);
        if (g_join.controller != 0)
            g_memory.Write<uint32_t>(g_join.controller + 28, uint32_t(index));
        if (g_join.old != 0)
            g_memory.Write<uint32_t>(g_join.old + 28, 1);
        g_memory.Write<uint32_t>(game::FigureTable + 4, extra.figure);
        const uint32_t figure = extra.figure;
        extra = {};
        const PPCContext saved = ctx;
        ctx.r3.u64 = game::PortalManager;
        ctx.r4.u64 = 1;
        ctx.r5.u64 = figure;
        ctx.r6.u64 = key;
        GAME_FUNC_Portal_FigureRemoved(ctx, base);
        ctx = saved;
        fprintf(stderr, "[players] Player %d's figure %08X taken off: asked again (controller %08X, portal queue %d)\n",
            index + 1, figure, g_join.old, QueueLength());
    }

    void FinishJoin(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        const int index = g_join.index;
        const uint32_t controller = g_memory.Read<uint32_t>(character + 396);
        g_memory.Write<uint32_t>(controller + 28, uint32_t(index));
        Extra joined{ g_join.figure, character, g_join.slot, g_join.toy };
        std::memcpy(joined.name, g_memory.Translate(game::FigureTable + 157 + 32), 32);
        g_extra[index - 2] = joined;
        RestorePlayer2(ctx, base);
        fprintf(stderr,
            "[players] Player %d is in: figure %08X, character %08X, controller %08X, pad record %d (user %u), "
            "after %u frames, portal queue %d\n",
            index + 1, g_join.figure, character, controller, index, RecordUser(index), g_join.frames, QueueLength());
        g_join = {};
    }

    void StepJoin(PPCContext& ctx, uint8_t* base)
    {
        // The game drops "Player 2" when the joining pad backs out: Player 2 stays.
        if ((g_memory.Read<uint32_t>(PlayerBits) & Player2Bit) == 0)
        {
            g_memory.Write<uint32_t>(PlayerBits, g_memory.Read<uint32_t>(PlayerBits) | Player2Bit);
            // A player who backs out after their figure was taken off: their hidden character, if the game still has it
            // on Player 2's index, becomes no player's.
            if (const uint32_t character = g_join.old != 0 ? PlayerCharacter(ctx, base, 1) : 0;
                character != 0 && g_memory.Read<uint32_t>(character + 396) == g_join.old)
                g_memory.Write<uint32_t>(g_join.old + 28, 0xFFFFFFFF);
            RestorePlayer2(ctx, base);
            fprintf(stderr, "[players] Player %d backed out\n", g_join.index + 1);
            g_join = {};
            return;
        }
        if (g_join.figure == 0)
            return;
        if (!g_join.queued)
        {
            g_join.queued = true;
            const PPCContext saved = ctx;
            ctx.r3.u64 = game::PortalManager;
            ctx.r4.u64 = 1;
            ctx.r5.u64 = g_join.figure;
            GAME_FUNC_Portal_FigurePlaced(ctx, base);
            ctx = saved;
            fprintf(stderr, "[players] Player %d: figure %08X reported on Player 2's place, portal queue %d\n",
                g_join.index + 1, g_join.figure, QueueLength());
            return;
        }
        // In once the game is back in play with the figure as Player 2's and its character there.
        g_join.frames++;
        const bool idle = g_memory.Read<uint32_t>(game::PortalManager + 56) == 0 &&
                          g_memory.Read<uint32_t>(game::PortalManager + 52) == 0 &&
                          g_memory.Read<uint32_t>(game::PortalManager + 60) == 0;
        if (idle && g_memory.Read<uint32_t>(game::FigureTable + 4) == g_join.figure)
            if (const uint32_t character = PlayerCharacter(ctx, base, 1); character != 0)
            {
                FinishJoin(ctx, base, character);
                return;
            }
        if (g_join.frames == Frames30s)
            fprintf(stderr,
                "[players] Player %d: not in after 30 s (portal mode %u state %u step %u, Player 2's figure word "
                "%08X)\n",
                g_join.index + 1, g_memory.Read<uint32_t>(game::PortalManager + 56),
                g_memory.Read<uint32_t>(game::PortalManager + 52), g_memory.Read<uint32_t>(game::PortalManager + 60),
                g_memory.Read<uint32_t>(game::FigureTable + 4));
    }
}

// Players 3 and 4's panels: a second HUD scene built from scene 0's file node into slot 1.
namespace
{
    constexpr uint32_t UiManager = 0x82C590B0, PanelGroups[2] = { 0x7F5A7357, 0xE65322ED };
    uint32_t g_hudCopy = 0;

    uint32_t GuestCall(PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), uint32_t r3, uint32_t r4)
    {
        const PPCContext saved = ctx;
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
        f(ctx, base);
        const uint32_t result = ctx.r3.u32;
        ctx = saved;
        return result;
    }

    float F(uint32_t a)
    {
        const uint32_t w = g_memory.Read<uint32_t>(a);
        float v;
        std::memcpy(&v, &w, 4);
        return v;
    }

    // The copy's widgets for a panel slot, in the order the panel update takes them (r6-r10, then the stack words at
    // +84, +92, +100, +108, +116), from the real menu's: found by the real widget's key in scene 0's widget tree (+88).
    constexpr uint32_t PanelWidgets[2][10] = { { 96, 104, 80, 88, 256, 260, 112, 120, 272, 280 },
        { 100, 108, 84, 92, 264, 268, 116, 124, 276, 284 } };
    uint32_t g_copyWidgets[2][10] = {}, g_copyGroups[2] = {}, g_scratch[2] = {};
    uint32_t g_goldWidget[2] = {},
             g_gold[2] = { 0xFFFFFFFF, 0xFFFFFFFF }; // the spare's gold numbers, and what they show
    // The spare's "Press A to join" box (its frame and its text) per panel: the game's Player 2 box (shown in the empty
    // panel once Player 2's pad is used), and its mirror for Player 1's panel.
    uint32_t g_joinWidgets[2][2] = {};
    constexpr uint32_t Player2JoinBox[2] = { 0x81312183, 0x90409AA3 };
    int g_redirectSlot = -1, g_redirectPlayer = -1;
    bool g_gamePanels = false; // the HUD updated Players 1 and 2's panels this frame (not during a portal prompt)

    uint32_t WidgetKey(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t widget)
    {
        const uint32_t head = scene + 88;
        uint32_t node = g_memory.Read<uint32_t>(head), last = node;
        while (g_memory.Read<uint32_t>(node + 4) != node)
        {
            last = node;
            node = g_memory.Read<uint32_t>(node);
        }
        int n = 0;
        for (uint32_t at = last; at != head && at != 0 && n < 4096;
            at = GuestCall(ctx, base, GAME_FUNC_Tree_Next, at, 1), n++)
            for (uint32_t off = 12; off <= 24; off += 4)
                if (g_memory.Read<uint32_t>(at + off) == widget)
                    return g_memory.Read<uint32_t>(at + 12);
        return 0;
    }

    // Every widget of the game's HUD and the spare's with the same key: a spare widget whose counterpart the game hides
    // is hidden too (the join prompt and the combo text the game hides for a player who is in).
    std::vector<std::pair<uint32_t, uint32_t>> g_mirror;
    std::vector<uint32_t> g_hideAlways; // the spare's widgets kept hidden every frame

    void PairWidgets(PPCContext& ctx, uint8_t* base, uint32_t game, uint32_t spare)
    {
        const uint32_t head = game + 88;
        uint32_t node = g_memory.Read<uint32_t>(head), last = node;
        while (g_memory.Read<uint32_t>(node + 4) != node)
        {
            last = node;
            node = g_memory.Read<uint32_t>(node);
        }
        int n = 0;
        for (uint32_t at = last; at != head && at != 0 && n < 4096;
            at = GuestCall(ctx, base, GAME_FUNC_Tree_Next, at, 1), n++)
        {
            const uint32_t theirs =
                GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, spare, g_memory.Read<uint32_t>(at + 12));
            if (theirs != 0)
                g_mirror.emplace_back(theirs, g_memory.Read<uint32_t>(at + 16));
        }
        // Widgets the game keeps out of sight (below the screen, slid in when needed: the join prompt) come into view
        // with the panels moved up, and the combo text above a panel shows unless the game fades it: hidden.
        for (const auto& [theirs, gameWidget] : g_mirror)
        {
            const float y = F(theirs + 820);
            const bool text = (g_memory.Read<uint32_t>(theirs + 20) & 0x10) != 0;
            // The game's copy slid away from where it rests (+752/+756): the join prompt.
            const float away = std::fabs(F(gameWidget + 816) - F(gameWidget + 752)) +
                               std::fabs(F(gameWidget + 820) - F(gameWidget + 756));
            if (away > 30.0f || y < -240.0f || (text && y > -115.0f && y < -60.0f))
            {
                g_memory.Write<uint8_t>(theirs + 16, 0);
                g_hideAlways.push_back(theirs);
            }
        }
        for (int i = 0; i < 2; i++)
        {
            g_joinWidgets[1][i] = GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, spare, Player2JoinBox[i]);
            const uint32_t theirs = GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, game, Player2JoinBox[i]);
            g_joinWidgets[0][i] = 0;
            for (const auto& [mine, gameWidget] : g_mirror)
                if (theirs != 0 && gameWidget != theirs && std::fabs(F(gameWidget + 816) + F(theirs + 816)) < 3.0f &&
                    std::fabs(F(gameWidget + 820) - F(theirs + 820)) < 3.0f)
                    g_joinWidgets[0][i] = mine;
        }
        for (const auto& slot : g_joinWidgets)
            for (uint32_t widget : slot)
                std::erase(g_hideAlways, widget);
        // The box where the game shows it (the spare's sits where the game keeps it hidden): the game's Player 2 box's
        // place, mirrored for Player 1's panel.
        for (int i = 0; i < 2; i++)
        {
            const uint32_t theirs = GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, game, Player2JoinBox[i]);
            for (int slot = 0; slot < 2 && theirs != 0; slot++)
            {
                const uint32_t mine = g_joinWidgets[slot][i];
                if (mine == 0)
                    continue;
                for (uint32_t off : { 752u, 816u })
                    for (uint32_t k = 0; k < 2; k++)
                    {
                        float v = F(theirs + off + 4 * k);
                        if (k == 0 && slot == 0)
                            v = -v;
                        uint32_t w;
                        std::memcpy(&w, &v, 4);
                        g_memory.Write<uint32_t>(mine + off + 4 * k, w);
                    }
            }
        }
    }

    void ResolvePanels(PPCContext& ctx, uint8_t* base, uint32_t scene0, uint32_t copy)
    {
        g_mirror.clear();
        g_hideAlways.clear();
        PairWidgets(ctx, base, scene0, copy);
        const uint32_t menu = HudMenu;
        for (int s = 0; s < 2; s++)
        {
            for (int i = 0; i < 10; i++)
            {
                const uint32_t key = WidgetKey(ctx, base, scene0, g_memory.Read<uint32_t>(menu + PanelWidgets[s][i]));
                g_copyWidgets[s][i] = key != 0 ? GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, copy, key) : 0;
            }
            g_copyGroups[s] = GuestCall(ctx, base, GAME_FUNC_Ui_FindGroup, copy, PanelGroups[s]);
            const uint32_t goldKey =
                WidgetKey(ctx, base, scene0, g_memory.Read<uint32_t>(menu + 344 + 4 * uint32_t(s)));
            g_goldWidget[s] = goldKey != 0 ? GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, copy, goldKey) : 0;
            g_gold[s] = 0xFFFFFFFF;
            if (g_scratch[s] == 0)
                g_scratch[s] = g_memory.SystemAlloc(0x480);
            g_memory.Write<uint32_t>(g_scratch[s] + 428, g_memory.Read<uint32_t>(menu + 428));
            g_memory.Write<uint8_t>(g_scratch[s] + 141 + uint32_t(s), 1);
            g_memory.Write<uint8_t>(g_scratch[s] + 1068, 1);
            // The update also shows the menu's widget at +340: the spare's.
            const uint32_t key340 = WidgetKey(ctx, base, scene0, g_memory.Read<uint32_t>(menu + 340));
            g_memory.Write<uint32_t>(
                g_scratch[s] + 340, key340 != 0 ? GuestCall(ctx, base, GAME_FUNC_Ui_FindWidget, copy, key340) : 0);
        }
    }

    // The character's gold (its script variable, as the HUD reads Players 1 and 2's), -1 when it has none.
    uint32_t CharacterGold(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        constexpr uint32_t GoldVariable = 0x47A91D51;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 256;
        const uint32_t sp = ctx.r1.u32;
        g_memory.Write<uint32_t>(sp + 200, 0);
        g_memory.Write<uint32_t>(sp + 204, 0);
        ctx.r3.u64 = sp + 200;
        ctx.r4.u64 = character + 300;
        GAME_FUNC_Handle_Get(ctx, base);
        const uint32_t table = g_memory.Read<uint32_t>(sp + 200), reference = g_memory.Read<uint32_t>(sp + 204);
        uint32_t gold = 0xFFFFFFFF;
        if (table != 0)
        {
            g_memory.Write<uint32_t>(sp + 152, 0);
            ctx.r3.u64 = sp + 152;
            ctx.r4.u64 = table;
            ctx.r5.u64 = GoldVariable;
            GAME_FUNC_Property_Find(ctx, base);
            if (const uint32_t node = g_memory.Read<uint32_t>(sp + 152); node != 0)
            {
                ctx.r3.u64 = node + 12;
                GAME_FUNC_Property_Value(ctx, base);
                gold = ctx.r3.u32;
            }
        }
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return gold;
    }

    // Players 3 and 4's gold number, written as the HUD writes Players 1 and 2's (its "%d" at 0x820A8474), when it
    // changes.
    void ShowGold(PPCContext& ctx, uint8_t* base, int s, uint32_t character)
    {
        const uint32_t widget = g_goldWidget[s];
        const uint32_t gold = widget != 0 ? CharacterGold(ctx, base, character) : 0xFFFFFFFF;
        if (gold == 0xFFFFFFFF || gold == g_gold[s])
            return;
        g_gold[s] = gold;
        g_memory.Write<uint8_t>(widget + 16, 1);
        const PPCContext saved = ctx;
        ctx.r3.u64 = widget + 432; // the widget's text
        ctx.r4.u64 = 0x820A8474;
        ctx.r5.u64 = gold;
        GAME_FUNC_Ui_FormatText(ctx, base);
        ctx = saved;
    }

    // Whether Player 3's (s 0) or 4's (s 1) empty panel shows "Press A to join": Players 1 and 2 in, no join
    // running, and a pad connected that is not yet in (record 2 or 3, unlocked), one more for Player 4 when Player 3
    // is not in either.
    bool JoinHint(int s)
    {
        const bool ready = (g_memory.Read<uint32_t>(PlayerBits) & 6) == 6 && g_join.index == 0 &&
                           g_memory.Read<uint32_t>(game::FigureTable) != 0 &&
                           g_memory.Read<uint32_t>(game::FigureTable + 4) != 0;
        int free = 0;
        for (int r = 2; r < 4; r++)
            free += GamepadConnected(r) && g_memory.Read<uint8_t>(game::PadLocks + uint32_t(r)) == 0 ? 1 : 0;
        if (!ready)
            return false;
        return s == 0 || g_extra[0].character != 0 ? free >= 1 : free >= 2;
    }

    // Players 3 and 4's panels: the game's panel update for slot 0 or 1 on the copy, with the player's character,
    // figure and nickname standing in for that slot's during the call.
    void UpdateExtraPanels(PPCContext& ctx, uint8_t* base, double dt)
    {
        if (g_hudCopy <= 1)
            return;
        const uint32_t menu = HudMenu;
        for (int s = 0; s < 2; s++)
        {
            const Extra& extra = g_extra[s];
            const uint32_t group = g_copyGroups[s];
            if (group == 0)
                continue;
            const uint32_t realGroup = g_memory.Read<uint32_t>(menu + 704 + 4 * uint32_t(s));
            const bool show = g_gamePanels && extra.character != 0 &&
                              PlayerCharacter(ctx, base, s + 2) == extra.character &&
                              (g_memory.Read<uint32_t>(extra.character + 420) & 0x200) == 0 && realGroup != 0 &&
                              g_memory.Read<uint8_t>(realGroup + 37) != 0;
            bool widgets = g_memory.Read<uint32_t>(g_scratch[s] + 340) != 0;
            for (uint32_t w : g_copyWidgets[s])
                widgets = widgets && w != 0;
            const bool hint = !show && widgets && g_gamePanels && extra.character == 0 && JoinHint(s);
            GuestCall(ctx, base, GAME_FUNC_Ui_ShowGroup, group, (show || hint) && widgets ? 1 : 0);
            for (uint32_t box : g_joinWidgets[s])
                if (box != 0)
                {
                    g_memory.Write<uint8_t>(box + 16, hint ? 1 : 0);
                    // The game slides its box up 130 from where it rests (below the screen) when it shows it.
                    const float y = F(box + 756) + (hint ? 130.0f : 0.0f);
                    uint32_t w;
                    std::memcpy(&w, &y, 4);
                    g_memory.Write<uint32_t>(box + 820, w);
                }
            if (hint)
            {
                // As the game's empty Player 2 panel: the panel's widgets off, the join box on.
                for (uint32_t w : g_copyWidgets[s])
                    g_memory.Write<uint8_t>(w + 16, 0);
                if (g_goldWidget[s] != 0)
                    g_memory.Write<uint8_t>(g_goldWidget[s] + 16, 0);
                g_gold[s] = 0xFFFFFFFF;
            }
            if (!show || !widgets)
                continue;
            uint8_t keptName[32];
            const uint32_t figureWord = game::FigureTable + 4 * uint32_t(s);
            const uint32_t nameBlock = game::FigureTable + 157 + 32 * uint32_t(s);
            const uint32_t keptFigure = g_memory.Read<uint32_t>(figureWord);
            std::memcpy(keptName, g_memory.Translate(nameBlock), 32);
            g_memory.Write<uint32_t>(figureWord, extra.figure);
            std::memcpy(g_memory.Translate(nameBlock), extra.name, 32);
            g_redirectSlot = s;
            g_redirectPlayer = s + 2;
            const PPCContext saved = ctx;
            ctx.r1.u64 -= 256;
            const uint32_t sp = ctx.r1.u32;
            g_memory.Write<uint32_t>(sp + 152, extra.character);
            g_memory.Write<uint32_t>(sp + 156, 0);
            const uint32_t* w = g_copyWidgets[s];
            for (int i = 0; i < 5; i++)
                g_memory.Write<uint32_t>(sp + 84 + 8 * uint32_t(i), w[5 + i]);
            g_memory.Write<uint32_t>(sp + 124, group);
            g_memory.Write<uint8_t>(sp + 135, 0);
            ctx.r3.u64 = g_scratch[s];
            ctx.r4.u64 = uint64_t(s);
            ctx.r5.u64 = sp + 152;
            ctx.f1.f64 = dt;
            ctx.r6.u64 = w[0];
            ctx.r7.u64 = w[1];
            ctx.r8.u64 = w[2];
            ctx.r9.u64 = w[3];
            ctx.r10.u64 = w[4];
            GAME_HOOK(Hud_PanelUpdate)(ctx, base);
            ctx = saved;
            g_redirectSlot = g_redirectPlayer = -1;
            ShowGold(ctx, base, s, extra.character);
            g_memory.Write<uint32_t>(figureWord, keptFigure);
            std::memcpy(g_memory.Translate(nameBlock), keptName, 32);
        }
        for (uint32_t widget : g_hideAlways)
            g_memory.Write<uint8_t>(widget + 16, 0);
    }

    bool g_building = false, g_resolved = false;
    uint32_t g_fresh = 0; // the game's HUD scene, built after the spare
    int g_panelDepth = 0; // inside the panel update

    template <typename F>
    void ForEachNode(PPCContext& ctx, uint8_t* base, uint32_t head, int limit, F&& f)
    {
        uint32_t node = g_memory.Read<uint32_t>(head), last = node;
        while (g_memory.Read<uint32_t>(node + 4) != node)
        {
            last = node;
            node = g_memory.Read<uint32_t>(node);
        }
        int n = 0;
        for (uint32_t at = last; at != head && at != 0 && n < limit;
            at = GuestCall(ctx, base, GAME_FUNC_Tree_Next, at, 1), n++)
            f(at);
    }

    // The key a group of `scene` is filed under (its group tree, +72), 0 when not there.
    uint32_t GroupKey(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t group)
    {
        uint32_t key = 0;
        ForEachNode(ctx, base, scene + 72, 256, [&](uint32_t at) {
            if (g_memory.Read<uint32_t>(at + 16) == group)
                key = g_memory.Read<uint32_t>(at + 12);
        });
        return key;
    }

    // Right after the game builds its HUD scene in slot 0: a second one from the file becomes the game's (its widgets
    // re-resolved to it, and the loader's caller is handed it), and the first stays as the spare in slot 1.
    void BuildSpare(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t scene0 = g_memory.Read<uint32_t>(UiManager + 368);
        if (scene0 == 0 || GuestCall(ctx, base, GAME_FUNC_Ui_FindGroup, scene0, PanelGroups[0]) == 0)
            return;
        const uint32_t slot1 = g_memory.Read<uint32_t>(UiManager + 372);
        if (slot1 != 0)
        {
            if (slot1 == g_hudCopy)
            {
                g_fresh = scene0;
                g_resolved = false;
            }
            return;
        }
        g_memory.Write<uint32_t>(UiManager + 368, 0);
        g_building = true;
        const uint32_t loaded = GuestCall(ctx, base, GAME_HOOK(Ui_LoadScene), UiManager, 0);
        g_building = false;
        const uint32_t fresh = g_memory.Read<uint32_t>(UiManager + 368);
        if (fresh == 0)
        {
            g_memory.Write<uint32_t>(UiManager + 368, scene0);
            fprintf(stderr, "[players] the HUD for Players 3 and 4 was not built (%u)\n", loaded);
            return;
        }
        g_memory.Write<uint32_t>(UiManager + 372, scene0);
        g_memory.Write<uint32_t>(scene0, 1);
        g_hudCopy = scene0;
        g_fresh = fresh;
        g_resolved = false;
        g_copyGroups[0] = g_copyGroups[1] = 0;
        ForEachNode(ctx, base, scene0 + 72, 256,
            [&](uint32_t at) { GuestCall(ctx, base, GAME_FUNC_Ui_ShowGroup, g_memory.Read<uint32_t>(at + 16), 0); });
        constexpr float dy = 290.0f; // Players 3 and 4's panels, above Players 1 and 2's
        for (uint32_t hash : PanelGroups)
        {
            const uint32_t group = GuestCall(ctx, base, GAME_FUNC_Ui_FindGroup, scene0, hash);
            if (group == 0)
                continue;
            const float matrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, dy, 0, 1 };
            for (int i = 0; i < 16; i++)
            {
                uint32_t w;
                std::memcpy(&w, &matrix[i], 4);
                g_memory.Write<uint32_t>(group + 48 + 4 * uint32_t(i), w);
            }
            g_memory.Write<uint8_t>(group + 43, 1);
        }
    }

    void StepHud(PPCContext& ctx, uint8_t* base)
    {
        if (g_hudCopy > 1 && g_memory.Read<uint32_t>(UiManager + 372) != g_hudCopy)
        {
            g_hudCopy = 0;
            g_copyGroups[0] = g_copyGroups[1] = 0;
            g_resolved = false;
        }
        const uint32_t scene0 = g_memory.Read<uint32_t>(UiManager + 368);
        if (g_hudCopy <= 1 || scene0 == 0)
            return;
        const uint32_t menu = HudMenu;
        if (!g_resolved && scene0 == g_fresh && g_memory.Read<uint32_t>(menu + 704) != 0 &&
            g_memory.Read<uint32_t>(menu + 704) == GuestCall(ctx, base, GAME_FUNC_Ui_FindGroup, scene0, PanelGroups[0]))
        {
            g_resolved = true;
            ResolvePanels(ctx, base, scene0, g_hudCopy);
        }
        g_memory.Write<uint8_t>(g_hudCopy + 4, g_memory.Read<uint8_t>(scene0 + 4));
        g_memory.Write<uint8_t>(g_hudCopy + 5, g_memory.Read<uint8_t>(scene0 + 5));
    }
}

// The UI manager's scene loader (manager r3, slot r4): the HUD's spare is built with slot 0.
PPC_FUNC_IMPL(GAME_IMP(Ui_LoadScene));
PPC_FUNC(GAME_HOOK(Ui_LoadScene))
{
    const uint32_t slot = ctx.r4.u32;
    const uint32_t before = slot < 9 ? g_memory.Read<uint32_t>(UiManager + 368 + 4 * slot) : 0;
    GAME_IMP(Ui_LoadScene)(ctx, base);
    if (!Enabled() || g_building)
        return;
    if (slot == 0 && before == 0 && ctx.r3.u32 != 0)
    {
        BuildSpare(ctx, base);
        ctx.r3.u64 = g_memory.Read<uint32_t>(UiManager + 368);
    }
}

// The panel update: whether the game ran Players 1 and 2's this frame.
PPC_FUNC_IMPL(GAME_IMP(Hud_PanelUpdate));
PPC_FUNC(GAME_HOOK(Hud_PanelUpdate))
{
    if (g_panelDepth == 0 && ctx.r3.u32 == HudMenu)
        g_gamePanels = true;
    g_panelDepth++;
    GAME_IMP(Hud_PanelUpdate)(ctx, base);
    g_panelDepth--;
}

// The coin animation on Players 3 and 4's panels: the game never updates the spare's animated widgets, so the
// animation's widgets whose time (+640) stood still since last frame are updated here while it runs.
PPC_EXTERN_FUNC(GAME_FUNC_Map_Find);
PPC_EXTERN_FUNC(GAME_FUNC_Ui_WidgetUpdate);
namespace
{
    // The spare's coin animation widgets per panel, their animation and the time seen last frame.
    struct CopyAnim
    {
        uint32_t anim = 0, widgets[8] = {}, count = 0;
        float last[8] = {};
        int frames = 0;
    } g_copyAnim[2];

    uint32_t AnimOf(PPCContext& ctx, uint8_t* base, uint32_t group, uint32_t hash)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 256;
        const uint32_t sp = ctx.r1.u32;
        g_memory.Write<uint32_t>(sp + 200, hash);
        ctx.r3.u64 = sp + 80;
        ctx.r4.u64 = group + 1296;
        ctx.r5.u64 = sp + 200;
        GAME_FUNC_Map_Find(ctx, base);
        const uint32_t node = g_memory.Read<uint32_t>(sp + 80);
        ctx = saved;
        return node != 0 && node != group + 1296 ? g_memory.Read<uint32_t>(node + 16) : 0;
    }

}

// The HUD's update (UIHUDMenu r3, dt f1): Players 3 and 4's panels after the game's.
PPC_FUNC_IMPL(GAME_IMP(Hud_Update));
PPC_FUNC(GAME_HOOK(Hud_Update))
{
    const double dt = ctx.f1.f64;
    g_gamePanels = false;
    GAME_IMP(Hud_Update)(ctx, base);
    if (Enabled())
        UpdateExtraPanels(ctx, base, dt);
    for (int s = 0; s < 2; s++)
    {
        CopyAnim& c = g_copyAnim[s];
        if (c.frames <= 0)
            continue;
        c.frames--;
        int running = 0;
        for (uint32_t k = 0; k < c.count; k++)
        {
            const uint32_t w = c.widgets[k];
            // The animation waits at +628 until the widget's first update moves it to +624, where it runs.
            if (g_memory.Read<uint32_t>(w + 624) != c.anim && g_memory.Read<uint32_t>(w + 628) != c.anim)
                continue;
            running++;
            if (F(w + 640) == c.last[k])
            {
                const PPCContext saved = ctx; // the widget's update (widget r3, dt f1)
                ctx.r3.u64 = w;
                ctx.f1.f64 = dt;
                GAME_FUNC_Ui_WidgetUpdate(ctx, base);
                ctx = saved;
            }
            c.last[k] = F(w + 640);
        }
        if (running == 0)
            c.frames = 0, c.count = 0;
    }
}

namespace
{
    // While an action button trigger runs (sub_8278AFD0): the player standing in for player 0 and 1, -1 none.
    thread_local int t_standIn[2] = { -1, -1 };
}

// Player n's character (out r3, n r4): during Players 3 and 4's panel update their slot is them, and while a stand-in
// is set (WithStandIns) players 0 and 1 are the stand-ins.
PPC_FUNC_IMPL(GAME_IMP(Character_OfPlayer));
PPC_FUNC(GAME_HOOK(Character_OfPlayer))
{
    if (g_redirectSlot >= 0 && int(ctx.r4.u32) == g_redirectSlot)
        ctx.r4.u64 = uint64_t(g_redirectPlayer);
    else if (ctx.r4.u32 < 2 && t_standIn[ctx.r4.u32] >= 0)
        ctx.r4.u64 = uint64_t(t_standIn[ctx.r4.u32]);
    GAME_IMP(Character_OfPlayer)(ctx, base);
}

// Players 3 and 4's rings at their feet. The game's rings are prefab instances of the global effects
// library ("PlayerIdentifier_<n>_Instance", n 0 or 1, made by sub_827F15F8 at level setup), placed every frame by
// sub_827F0540 (flat on the ground under the character, facing the camera) and destroyed by sub_827EBB38. Two more
// are made with them and placed the same way.
PPC_EXTERN_FUNC(GAME_FUNC_Transform_Default);
PPC_EXTERN_FUNC(GAME_FUNC_Crc_OfString);
PPC_EXTERN_FUNC(GAME_FUNC_Library_Instantiate);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Assign);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_SetHidden);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_SetVisible);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_UpdateTransform);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Destroy);
PPC_EXTERN_FUNC(GAME_FUNC_Render_View);
namespace
{
    constexpr uint32_t GameRings = 0x82C4D8C4, RingsOn = 0x82BB49E7;
    constexpr uint32_t Constants = 0x820A5E40; // the floats the game's ring code reads (1, the lift, -1000, ...)

    uint32_t g_rings = 0; // two 8-byte handles {object, holder} in guest memory
    bool g_ringShown[2] = {};

    // Where each extra ring was placed lately: the draws come from another thread, a few frames behind the placing.
    struct RingPlaces
    {
        float at[8][3] = {};
        uint32_t next = 0, count = 0;
    };
    std::mutex g_placesMutex;
    RingPlaces g_places[2];

    void RememberPlace(int k, const float* p)
    {
        std::lock_guard lock(g_placesMutex);
        RingPlaces& places = g_places[k];
        std::memcpy(places.at[places.next], p, sizeof(places.at[0]));
        places.next = (places.next + 1) % 8;
        places.count = std::min(places.count + 1, 8u);
    }

    // How many placings ago ring `k` was at `p` (0 the last), or -1.
    int PlacedAt(int k, const float* p)
    {
        std::lock_guard lock(g_placesMutex);
        const RingPlaces& places = g_places[k];
        for (uint32_t back = 0; back < places.count; back++)
        {
            const float* q = places.at[(places.next + 7 - back) % 8];
            if (std::fabs(q[0] - p[0]) < 1e-3f && std::fabs(q[1] - p[1]) < 1e-3f && std::fabs(q[2] - p[2]) < 1e-3f)
                return int(back);
        }
        return -1;
    }

    float Fl(uint32_t a) { return F(a); }
    void SetF(uint32_t a, float v)
    {
        uint32_t w;
        std::memcpy(&w, &v, 4);
        g_memory.Write<uint32_t>(a, w);
    }

    void ShowRing(PPCContext& ctx, uint8_t* base, uint32_t object, bool on)
    {
        const uint32_t flags = g_memory.Read<uint32_t>(object + 96);
        g_memory.Write<uint32_t>(object + 96, on ? flags & ~1u : flags | 1u);
        GuestCall(ctx, base, GAME_FUNC_Entity_SetHidden, object, on ? 0 : 1);
        GuestCall(ctx, base, GAME_FUNC_Entity_SetVisible, object, on ? 1 : 0);
    }

    void MakeRings(PPCContext& ctx, uint8_t* base)
    {
        if (g_rings == 0)
            g_rings = g_memory.SystemAlloc(16);
        const uint32_t library = g_memory.Read<uint32_t>(GuestCall(ctx, base, GAME_FUNC_LevelManager_Get, 0, 0) + 188);
        if (library == 0)
            return;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 512;
        const uint32_t sp = ctx.r1.u32;
        for (uint32_t k = 0; k < 2; k++)
        {
            const uint32_t handle = g_rings + 8 * k;
            g_memory.Write<uint32_t>(handle, 0);
            g_memory.Write<uint32_t>(handle + 4, 0);
            // The game's transform for a new ring (sub_827F15F8): its default, moved to its constants' place.
            ctx.r3.u64 = sp + 112;
            ctx.r4.u64 = sp + 80;
            GAME_FUNC_Transform_Default(ctx, base);
            g_memory.Write<uint32_t>(sp + 148, g_memory.Read<uint32_t>(Constants + 52));
            g_memory.Write<uint32_t>(sp + 152, g_memory.Read<uint32_t>(Constants + 52));
            g_memory.Write<uint32_t>(sp + 156, g_memory.Read<uint32_t>(Constants + 548));
            char name[40];
            snprintf(name, sizeof(name), "PlayerIdentifier_%u_Instance", k);
            for (uint32_t i = 0; i <= std::strlen(name); i++)
                g_memory.Write<uint8_t>(sp + 160 + i, uint8_t(name[i]));
            ctx.r3.u64 = sp + 160;
            ctx.r4.u64 = 0;
            GAME_FUNC_Crc_OfString(ctx, base);
            const uint32_t crc = ctx.r3.u32;
            g_memory.Write<uint32_t>(sp + 96, 0);
            g_memory.Write<uint32_t>(sp + 100, 0);
            ctx.r3.u64 = sp + 96;
            ctx.r4.u64 = library;
            ctx.r5.u64 = crc;
            ctx.r6.u64 = sp + 112;
            GAME_FUNC_Library_Instantiate(ctx, base);
            ctx.r4.u64 = ctx.r3.u64;
            ctx.r3.u64 = handle;
            GAME_FUNC_Handle_Assign(ctx, base);
            if (const uint32_t holder = g_memory.Read<uint32_t>(sp + 100); holder != 0)
            {
                ctx.r3.u64 = holder;
                GAME_FUNC_Ref_Release(ctx, base);
            }
            const uint32_t object = g_memory.Read<uint32_t>(handle);
            if (object != 0)
                ShowRing(ctx, base, object, false);
            g_ringShown[k] = false;
        }
        ctx = saved;
    }

    void DestroyRings(PPCContext& ctx, uint8_t* base)
    {
        for (uint32_t k = 0; k < 2 && g_rings != 0; k++)
        {
            const uint32_t handle = g_rings + 8 * k, object = g_memory.Read<uint32_t>(handle);
            if (object == 0)
                continue;
            GuestCall(ctx, base, GAME_FUNC_Entity_Destroy, object, 0);
            const uint32_t holder = g_memory.Read<uint32_t>(handle + 4);
            g_memory.Write<uint32_t>(handle, 0);
            g_memory.Write<uint32_t>(handle + 4, 0);
            if (holder != 0)
                GuestCall(ctx, base, GAME_FUNC_Ref_Release, holder, 0);
            g_ringShown[k] = false;
        }
    }

    // The ring flat under the character, its x axis across the camera's view (sub_827F0540's loop over players).
    void PlaceRing(PPCContext& ctx, uint8_t* base, int k, uint32_t object, uint32_t character)
    {
        const uint32_t node = g_memory.Read<uint32_t>(character + 12) + 16;
        float up[3] = { Fl(node + 24), Fl(node + 28), Fl(node + 32) };
        const float pos[3] = { Fl(node + 36), Fl(node + 40), Fl(node + 44) };
        const float eps = Fl(Constants + 320), one = Fl(Constants + 56), lift = Fl(Constants + 136);
        auto normalize = [&](float* v) {
            const float length = float(std::sqrt(double(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])));
            if (length > eps)
                for (int i = 0; i < 3; i++)
                    v[i] *= one / length;
        };
        normalize(up);
        const uint32_t view = GuestCall(ctx, base, GAME_FUNC_Render_View, 0, 0) + 1108;
        const uint32_t camera = g_memory.Read<uint32_t>(view);
        if (int32_t(g_memory.Read<uint32_t>(view + 20)) <= 0 || (g_memory.Read<uint32_t>(view + 16) & 1) == 0 ||
            camera == 0)
            return;
        float a[3] = { -Fl(camera + 16), -Fl(camera + 20), -Fl(camera + 24) };
        const float b[3] = { -Fl(camera + 28), -Fl(camera + 32), -Fl(camera + 36) };
        const float dot = a[0] * up[0] + a[1] * up[1] + a[2] * up[2];
        const float* v = std::fabs(dot) > Fl(Constants + 1644) ? b : a;
        float x[3] = { v[1] * up[2] - v[2] * up[1], v[2] * up[0] - v[0] * up[2], v[0] * up[1] - v[1] * up[0] };
        normalize(x);
        float y[3] = { up[1] * x[2] - up[2] * x[1], up[2] * x[0] - up[0] * x[2], up[0] * x[1] - up[1] * x[0] };
        normalize(y);
        for (uint32_t i = 0; i < 3; i++)
        {
            SetF(object + 16 + 4 * i, x[i]);
            SetF(object + 28 + 4 * i, y[i]);
            SetF(object + 40 + 4 * i, up[i]);
            SetF(object + 52 + 4 * i, pos[i] + up[i] * lift);
        }
        g_memory.Write<uint32_t>(object + 96, g_memory.Read<uint32_t>(object + 96) | 0x100);
        GuestCall(ctx, base, GAME_FUNC_Entity_UpdateTransform, object, 0xFFFFFFFF);
        const float placed[3] = { F(object + 52), F(object + 56), F(object + 60) };
        RememberPlace(k, placed);
    }

    void StepRings(PPCContext& ctx, uint8_t* base)
    {
        if (g_rings == 0 || g_memory.Read<uint8_t>(RingsOn) == 0)
            return;
        const uint32_t game = g_memory.Read<uint32_t>(GameRings);
        const bool gameShown = game != 0 && (g_memory.Read<uint32_t>(game + 96) & 1) == 0;
        for (uint32_t k = 0; k < 2; k++)
        {
            const uint32_t object = g_memory.Read<uint32_t>(g_rings + 8 * k);
            if (object == 0)
                continue;
            const uint32_t character = g_extra[k].character;
            const bool show = gameShown && character != 0 && g_join.index == 0 &&
                              PlayerCharacter(ctx, base, int(k) + 2) == character &&
                              (g_memory.Read<uint32_t>(character + 420) & 0x200) == 0;
            if (show != g_ringShown[k])
            {
                ShowRing(ctx, base, object, show);
                g_ringShown[k] = show;
            }
            if (show)
                PlaceRing(ctx, base, int(k), object, character);
        }
    }
}

// Players 3 and 4's ring pictures. The four rings share two materials (P3's is Player 1's, P4's Player 2's) whose one
// texture record (hash RingPicture) holds the ring's picture. Each extra ring gets its own texture object (a copy of the
// game's with its own pixels: green 3, purple 4), bound in place of the game's only while that ring is drawn.
PPC_EXTERN_FUNC(GAME_FUNC_Entity_RenderInstance);
namespace
{
    constexpr uint32_t RingPicture = 0xC5D22A50; // the ring material's picture record
    constexpr uint32_t PreviousNode =
        0x82BB4F58; // the draw before (a draw with its state skips the material's binding)
    constexpr float RingHue[2] = { 120.0f, 55.0f }; // P3 green, P4 yellow

    struct RingLook
    {
        uint32_t material = 0, picture = 0; // the game's (Player 1's or Player 2's)
        uint32_t texture = 0; // ours
    };
    RingLook g_ringLook[2];

    uint32_t RingMaterial(PPCContext& ctx, uint8_t* base, uint32_t object)
    {
        if (object == 0)
            return 0;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 256;
        const uint32_t out = ctx.r1.u32 + 96;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = object;
        GAME_FUNC_Entity_RenderInstance(ctx, base);
        const uint32_t instance = g_memory.Read<uint32_t>(out), holder = g_memory.Read<uint32_t>(out + 4);
        uint32_t material = 0;
        if (instance != 0)
            if (const uint32_t mesh = g_memory.Read<uint32_t>(instance + 44);
                mesh != 0 && g_memory.Read<uint32_t>(mesh + 12) == 1)
                if (const uint32_t section = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(mesh + 16) + 4);
                    section != 0)
                    material = g_memory.Read<uint32_t>(section + 48);
        if (holder != 0)
        {
            ctx.r3.u64 = holder;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return material;
    }

    // The texture object of the material's picture record, in its first pass that has one.
    uint32_t MaterialPicture(uint32_t material)
    {
        const uint32_t tables = material != 0 ? g_memory.Read<uint32_t>(material + 52) : 0;
        for (uint32_t pass = 0; pass < 13 && tables != 0; pass++)
        {
            const uint32_t table = tables + 520 * pass, count = g_memory.Read<uint32_t>(table);
            const uint32_t records = g_memory.Read<uint32_t>(table + 4);
            for (uint32_t r = 0; r < count && r < 16 && records != 0; r++)
                if (g_memory.Read<uint32_t>(records + 16 * r) == RingPicture)
                    return g_memory.Read<uint32_t>(records + 16 * r + 12);
        }
        return 0;
    }

    d3d::xenos::TextureFetch Fetch(uint32_t texture)
    {
        d3d::xenos::TextureFetch fetch{};
        for (uint32_t i = 0; i < 6; i++)
            fetch.dword[i] = g_memory.Read<uint32_t>(texture + 48 + 4 * i);
        return fetch;
    }

    // A tiled DXT5 2D texture's base level, or an empty picture when it is not one.
    ssarings::Picture ReadPicture(uint32_t texture)
    {
        const d3d::xenos::TextureFetch fetch = Fetch(texture);
        const uint32_t w = fetch.Width(), h = fetch.Height();
        const uint32_t guest = PhysicalToGuest(fetch.BaseAddress());
        if (fetch.Type() != 2 || fetch.Dimension() != 1 || fetch.Format() != 0x14 || !fetch.Tiled() || w % 4 != 0 ||
            h % 4 != 0 || guest == 0)
            return {};
        const uint32_t pitch = ((fetch.Pitch() / 4) + 31) & ~31u;
        std::vector<uint8_t> blocks(size_t(w / 4) * (h / 4) * 16);
        for (uint32_t y = 0; y < h / 4; y++)
            for (uint32_t x = 0; x < w / 4; x++)
            {
                uint8_t* block = blocks.data() + (size_t(y) * (w / 4) + x) * 16;
                std::memcpy(block, g_memory.Translate(guest + d3d::xenos::Tiled2D(x, y, pitch, 4)), 16);
                d3d::xenos::SwapEndian(block, 16, fetch.Endian());
            }
        return ssarings::DecodeDxt5(blocks.data(), w, h);
    }

    // Our texture object for an extra ring: the game's picture object copied, with its own pixels in its own memory.
    uint32_t MakeRingTexture(uint32_t picture, const ssarings::Picture& pixels)
    {
        d3d::xenos::TextureFetch fetch = Fetch(picture);
        const uint32_t pitch = ((fetch.Pitch() / 4) + 31) & ~31u;
        const uint32_t rows = ((pixels.height / 4) + 31) & ~31u;
        const uint32_t guest = PhysicalAlloc(pitch * rows * 16, 4096, 0xA0000000);
        const uint32_t texture = g_memory.SystemAlloc(0x80, 0x10);
        if (guest == 0 || texture == 0)
            return 0;
        const std::vector<uint8_t> blocks = ssarings::EncodeDxt5(pixels);
        for (uint32_t y = 0; y < pixels.height / 4; y++)
            for (uint32_t x = 0; x < pixels.width / 4; x++)
            {
                uint8_t block[16];
                std::memcpy(block, blocks.data() + (size_t(y) * (pixels.width / 4) + x) * 16, 16);
                d3d::xenos::SwapEndian(block, 16, fetch.Endian());
                std::memcpy(g_memory.Translate(guest + d3d::xenos::Tiled2D(x, y, pitch, 4)), block, 16);
            }
        std::memcpy(g_memory.Translate(texture), g_memory.Translate(picture), 0x48);
        g_memory.Write<uint32_t>(texture + 16, g_memory.Read<uint32_t>(texture + 16) & ~1u); // one picture, not a list
        fetch.dword[1] = (guest & 0xFFFFF000) | (fetch.dword[1] & 0xFFF);
        fetch.dword[4] &= ~(0xFu << 6); // the base level only
        fetch.dword[5] &= 0xFFF;
        for (uint32_t i = 0; i < 6; i++)
            g_memory.Write<uint32_t>(texture + 48 + 4 * i, fetch.dword[i]);
        return texture;
    }

    // Players 3 and 4's ring textures, made once from Player 1's and Player 2's pictures (again if those move).
    void MakeRingLooks(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t material[2] = { RingMaterial(ctx, base, g_memory.Read<uint32_t>(GameRings)),
            RingMaterial(ctx, base, g_memory.Read<uint32_t>(GameRings + 8)) };
        const uint32_t picture[2] = { MaterialPicture(material[0]), MaterialPicture(material[1]) };
        if (picture[0] == 0 || picture[1] == 0)
        {
            fprintf(stderr, "[players] ring pictures not found (materials %08X %08X)\n", material[0], material[1]);
            return;
        }
        if (g_ringLook[0].picture == picture[0] && g_ringLook[1].picture == picture[1] && g_ringLook[0].texture != 0 &&
            g_ringLook[1].texture != 0)
        {
            g_ringLook[0].material = material[0], g_ringLook[1].material = material[1];
            return;
        }
        const ssarings::Picture one = ReadPicture(picture[0]), two = ReadPicture(picture[1]);
        const ssarings::Box box = ssarings::NumberBox(one, two);
        if (one.rgba.empty() || two.rgba.empty() || box.width == 0)
        {
            fprintf(stderr, "[players] ring pictures not read (%ux%u, %ux%u, number box %ux%u)\n", one.width,
                one.height, two.width, two.height, box.width, box.height);
            return;
        }
        const float outline = std::max(1.0f, float(box.height) / 14.0f);
        for (int k = 0; k < 2; k++)
        {
            const std::vector<float> digit = glyphs::draw::TextCoverage(box.width, box.height, k == 0 ? "3" : "4",
                float(box.width) / 2.0f, float(box.height) / 2.0f, float(box.width) - 2.0f * outline - 2.0f,
                float(box.height) - 2.0f * outline - 2.0f);
            const ssarings::Picture ring = ssarings::PlayerRing(one, two, RingHue[k], box, digit, outline);
            g_ringLook[k] = { material[k], picture[k], MakeRingTexture(picture[k], ring) };
        }
        fprintf(stderr, "[players] ring pictures for Players 3 and 4: %08X %08X (number box %u,%u %ux%u, font %d)\n",
            g_ringLook[0].texture, g_ringLook[1].texture, box.x, box.y, box.width, box.height,
            int(glyphs::draw::FontLoaded()));
    }

    // While one of our rings is drawn (render thread): its draw object and which ring.
    thread_local uint32_t t_ringObject = 0;
    thread_local int t_ring = -1;
}

PPC_FUNC_IMPL(
    GAME_IMP(Render_ShaderNode)); // a mesh section drawn (r3 its node: +12 the draw's object, +24 its material)
PPC_FUNC(GAME_HOOK(Render_ShaderNode))
{
    const uint32_t node = ctx.r3.u32, object = g_memory.Read<uint32_t>(node + 12);
    const uint32_t material = g_memory.Read<uint32_t>(node + 24);
    int k = -1;
    for (int i = 0; i < 2; i++)
        if (material != 0 && material == g_ringLook[i].material && g_ringLook[i].texture != 0)
            k = i;
    if (k < 0)
    {
        GAME_IMP(Render_ShaderNode)(ctx, base);
        return;
    }
    // Every ring draw binds its material's textures (the uncached path, none taking the state of the draw before):
    // ours bind our picture, and the game's theirs again after ours.
    g_memory.Write<uint32_t>(PreviousNode, 0);
    g_memory.Write<uint8_t>(object + 356, 1);
    const float at[3] = { F(object + 48), F(object + 52), F(object + 56) };
    if (PlacedAt(k, at) >= 0)
    {
        t_ringObject = object;
        t_ring = k;
    }
    GAME_IMP(Render_ShaderNode)(ctx, base);
    t_ringObject = 0;
    t_ring = -1;
}

PPC_FUNC_IMPL(
    GAME_IMP(Render_BindTextures)); // a material's textures bound (r3 its pass's records, r4 the draw's object)
PPC_FUNC(GAME_HOOK(Render_BindTextures))
{
    if (t_ring < 0 || ctx.r4.u32 != t_ringObject)
    {
        GAME_IMP(Render_BindTextures)(ctx, base);
        return;
    }
    // Our ring: its picture record holds our texture for the call.
    const RingLook& look = g_ringLook[t_ring];
    const uint32_t table = ctx.r3.u32, count = g_memory.Read<uint32_t>(table),
                   records = g_memory.Read<uint32_t>(table + 4);
    uint32_t swapped[16];
    uint32_t n = 0;
    for (uint32_t r = 0; r < count && r < 16; r++)
        if (const uint32_t at = records + 16 * r + 12; g_memory.Read<uint32_t>(at) == look.picture)
        {
            g_memory.Write<uint32_t>(at, look.texture);
            swapped[n++] = at;
        }
    GAME_IMP(Render_BindTextures)(ctx, base);
    for (uint32_t i = 0; i < n; i++)
        g_memory.Write<uint32_t>(swapped[i], look.picture);
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Make)); // the game's rings made at level setup
PPC_FUNC(GAME_HOOK(Rings_Make))
{
    GAME_IMP(Rings_Make)(ctx, base);
    if (Enabled() && g_memory.Read<uint8_t>(RingsOn) != 0)
    {
        MakeRings(ctx, base);
        MakeRingLooks(ctx, base);
    }
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Place)); // the game's rings placed
PPC_FUNC(GAME_HOOK(Rings_Place))
{
    GAME_IMP(Rings_Place)(ctx, base);
    if (Enabled())
        StepRings(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Destroy)); // the game's rings destroyed
PPC_FUNC(GAME_HOOK(Rings_Destroy))
{
    if (Enabled())
        DestroyRings(ctx, base);
    GAME_IMP(Rings_Destroy)(ctx, base);
}

// Players 3 and 4's figure data: a character's data handler (lux::SpyroPlayerDataHandler) loads and saves its figure through the
// portal object's place of its player (the portal manager's +40/+44, place 0 when the player has none), so Players 3
// and 4 got Player 2's figure (the place their character spawns on) and never saved. While a handler of theirs runs,
// the four toy accessors (portal object r3, place r4) use their figure's slot.
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Character);
namespace
{
    int g_slotOverride = -1; // the portal slot a handler of Player 3 or 4 uses, -1: the place's

    uint32_t HandlerCharacter(PPCContext& ctx, uint8_t* base, uint32_t handler)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t out = ctx.r1.u32 + 80;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = g_memory.Read<uint32_t>(handler + 12);
        GAME_FUNC_Entity_Character(ctx, base);
        const uint32_t character = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return character;
    }

    // -2: leave the handler alone this time (Player 2's, or the character a join set aside, while a join runs), -1:
    // the place's figure, else the portal slot of the handler's figure.
    int HandlerSlot(PPCContext& ctx, uint8_t* base, uint32_t handler)
    {
        const uint32_t character = HandlerCharacter(ctx, base, handler);
        const uint32_t controller = character != 0 ? g_memory.Read<uint32_t>(character + 396) : 0;
        if (controller == 0)
            return -1;
        const uint32_t index = g_memory.Read<uint32_t>(controller + 28);
        if (g_join.index != 0)
        {
            if (controller == g_join.controller || (g_join.old != 0 && controller == g_join.old))
                return -2;
            if (index == 1)
                return g_join.slot >= 0 ? g_join.slot : -2;
        }
        if (index == 2 || index == 3)
            return g_extra[index - 2].slot >= 0 ? g_extra[index - 2].slot : -2;
        return -1;
    }

    // Runs a handler function under its figure's slot; `skip` leaves it out when the handler must wait.
    template <typename F>
    void UnderSlot(PPCContext& ctx, uint8_t* base, F&& original)
    {
        if (!Enabled())
        {
            original(ctx, base);
            return;
        }
        const int slot = HandlerSlot(ctx, base, ctx.r3.u32);
        if (slot == -2)
            return;
        g_slotOverride = slot;
        original(ctx, base);
        g_slotOverride = -1;
    }

    // A toy accessor with place 0 standing for the override slot for the call (Players 1 and 2's places are both
    // held while Players 3 and 4 play, so the portal thread assigns nothing meanwhile), the slot's "no place" bit off.
    template <typename F>
    void OnSlot(PPCContext& ctx, uint8_t* base, F&& original)
    {
        if (g_slotOverride < 0)
        {
            original(ctx, base);
            return;
        }
        const uint32_t portal = ctx.r3.u32, slot = uint32_t(g_slotOverride);
        const uint32_t place0 = portal + 5032, word = portal + 5060 + 4 * slot;
        const uint32_t keptPlace = g_memory.Read<uint32_t>(place0), keptBits = g_memory.Read<uint32_t>(word) & 0x20;
        g_memory.Write<uint32_t>(place0, portal + 4 + 88 * slot);
        g_memory.Write<uint32_t>(word, g_memory.Read<uint32_t>(word) & ~0x20u);
        ctx.r4.u64 = 0;
        original(ctx, base);
        g_memory.Write<uint32_t>(place0, keptPlace);
        g_memory.Write<uint32_t>(word, g_memory.Read<uint32_t>(word) | keptBits);
    }
}

PPC_FUNC_IMPL(GAME_IMP(FigureData_Update)); // the handler's update: finishes a load, saves
PPC_FUNC(GAME_HOOK(FigureData_Update)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Update)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_ArrivalLoad)); // the reload when a figure arrives
PPC_FUNC(GAME_HOOK(FigureData_ArrivalLoad)) { UnderSlot(ctx, base, GAME_IMP(FigureData_ArrivalLoad)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_Load)); // the load
PPC_FUNC(GAME_HOOK(FigureData_Load)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Load)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_Reset)); // the reset
PPC_FUNC(GAME_HOOK(FigureData_Reset)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Reset)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_Header)); // the slot's header
PPC_FUNC(GAME_HOOK(Toy_Header)) { OnSlot(ctx, base, GAME_IMP(Toy_Header)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_Data)); // the slot's 112 bytes of figure data
PPC_FUNC(GAME_HOOK(Toy_Data)) { OnSlot(ctx, base, GAME_IMP(Toy_Data)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_QueueWrite)); // queues a write of them
PPC_FUNC(GAME_HOOK(Toy_QueueWrite)) { OnSlot(ctx, base, GAME_IMP(Toy_QueueWrite)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_QueueReset)); // queues a reset
PPC_FUNC(GAME_HOOK(Toy_QueueReset)) { OnSlot(ctx, base, GAME_IMP(Toy_QueueReset)); }

// The nickname copied into the figure table's 32-byte block of player r4: the table has blocks for Players 1 and 2
// only (Player 3's or 4's would run past it).
PPC_FUNC_IMPL(GAME_IMP(FigureTable_SetName));
PPC_FUNC(GAME_HOOK(FigureTable_SetName))
{
    if (Enabled() && ctx.r4.u32 >= 2)
        return;
    GAME_IMP(FigureTable_SetName)(ctx, base);
}

// Each frame: a pad on record 2 or 3 pressing A joins, and the joining player's steps run.
PPC_FUNC_IMPL(GAME_IMP(Portal_Frame));
PPC_FUNC(GAME_HOOK(Portal_Frame))
{
    GAME_IMP(Portal_Frame)(ctx, base);
    if (!Enabled())
        return;
    StepHud(ctx, base);
    if (g_join.index != 0)
    {
        StepJoin(ctx, base);
        return;
    }
    const uint32_t bits = g_memory.Read<uint32_t>(PlayerBits);
    const bool ready = (bits & 6) == 6 && g_memory.Read<uint32_t>(game::FigureTable) != 0 &&
                       g_memory.Read<uint32_t>(game::FigureTable + 4) != 0 &&
                       g_memory.Read<uint32_t>(game::PortalManager + 56) == 0 &&
                       g_memory.Read<uint32_t>(game::PortalManager + 52) == 0;
    for (int k = 0; k < 2 && ready; k++)
    {
        if (g_extra[k].figure == 0)
            continue;
        if (PlayerCharacter(ctx, base, k + 2) != g_extra[k].character)
        {
            if (PlayerCharacter(ctx, base, 0) != 0 && PlayerCharacter(ctx, base, 1) != 0 &&
                !GameHoldsPlayers(ctx, base))
            {
                StartRespawn(ctx, base, k + 2);
                return;
            }
            continue;
        }
        if (!SlotHolds(g_extra[k].slot, g_extra[k].toy))
        {
            StartRejoin(ctx, base, k + 2);
            return;
        }
    }
    int record = -1;
    for (int r = 2; r < 4; r++)
    {
        const bool a = g_memory.Read<uint8_t>(game::PadLocks + uint32_t(r)) == 0 &&
                       (g_memory.Read<uint32_t>(game::PadCopies + uint32_t(r) * game::PadCopyStride) & ButtonA) != 0;
        if (a && !g_lastA[r - 2] && record < 0)
            record = r;
        g_lastA[r - 2] = a;
    }
    if (record < 0 || (g_extra[0].figure != 0 && g_extra[1].figure != 0))
        return;
    if (!ready)
    {
        fprintf(stderr, "[players] pad record %d pressed A, not now (players %X, portal mode %u state %u)\n", record,
            bits, g_memory.Read<uint32_t>(game::PortalManager + 56), g_memory.Read<uint32_t>(game::PortalManager + 52));
        return;
    }
    StartJoin(ctx, base, record);
}

// The figure on the portal no player holds: a joining player's next one is theirs, and Players 3 and 4's are kept
// from the game.
PPC_FUNC_IMPL(GAME_IMP(Portal_ExtraFigure));
PPC_FUNC(GAME_HOOK(Portal_ExtraFigure))
{
    const uint32_t portal = ctx.r3.u32;
    GAME_IMP(Portal_ExtraFigure)(ctx, base);
    if (!Enabled())
        return;
    // The game reports the first slot no place holds: Players 3 and 4's are left out for the call, so a figure after
    // them is seen.
    uint32_t masked[4] = {};
    bool any = false;
    while (Hidden(ctx.r3.u32))
    {
        const int slot = ExtraSlot();
        if (slot < 0 || masked[slot] != 0)
        {
            ctx.r3.u64 = 0;
            break;
        }
        const uint32_t word = game::PortalObject + 5060 + 4 * uint32_t(slot);
        masked[slot] = g_memory.Read<uint32_t>(word) + 1;
        any = true;
        g_memory.Write<uint32_t>(word, 0);
        ctx.r3.u64 = portal;
        GAME_IMP(Portal_ExtraFigure)(ctx, base);
    }
    const int reported = ctx.r3.u32 != 0 ? ExtraSlot() : -1;
    if (any)
        for (uint32_t i = 0; i < 4; i++)
            if (masked[i] != 0)
                g_memory.Write<uint32_t>(game::PortalObject + 5060 + 4 * i, masked[i] - 1);
    const uint32_t figure = ctx.r3.u32;
    if (figure == 0)
        return;
    if (g_join.index != 0 && g_join.figure == 0)
    {
        g_join.figure = figure;
        g_join.slot = reported;
        g_join.toy = reported >= 0 ? SlotToy(reported) : 0;
        fprintf(stderr, "[players] Player %d: figure %08X is theirs (portal slot %d)\n", g_join.index + 1, figure,
            reported);
        ctx.r3.u64 = 0;
    }
}

// The pad locks: Players 3 and 4's records are locked too, or the pad poll clears them before their controllers read.
PPC_FUNC_IMPL(GAME_IMP(Pad_Locks));
PPC_FUNC(GAME_HOOK(Pad_Locks))
{
    GAME_IMP(Pad_Locks)(ctx, base);
    if (!Enabled())
        return;
    for (int k = 0; k < 2; k++)
        if (g_extra[k].character != 0)
            g_memory.Write<uint8_t>(game::PadLocks + 2 + uint32_t(k), 1);
}
// The action button triggers (talk to someone, get into a cannon): sub_8278AFD0 (trigger r3, dt f1) shows the button
// when a player comes near and takes the player who presses it within reach (+112) into +180. It looks at players 0
// and 1 only, through a two-entry buffer, so while it runs player 0 stands for one of Players 1 and 3 and player 1 for
// one of Players 2 and 4: the one pressing the button within reach, else the nearer; the farther when the trigger
// wants every player in (+128).
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Position);
PPC_EXTERN_FUNC(GAME_FUNC_Character_Input);
PPC_FUNC_IMPL(GAME_IMP(ActionTrigger_Update));
PPC_FUNC(GAME_HOOK(ActionTrigger_Update))
{
    const uint32_t trigger = ctx.r3.u32;
    if (!Enabled() || (g_extra[0].character == 0 && g_extra[1].character == 0))
    {
        GAME_IMP(ActionTrigger_Update)(ctx, base);
        return;
    }
    constexpr uint32_t ActionButton = 0x82C4DB80; // the pad bits of the action button
    const PPCContext saved = ctx;
    ctx.r1.u64 -= 128;
    const uint32_t at = GuestCall(ctx, base, GAME_FUNC_Entity_Position, ctx.r1.u32 + 80, trigger);
    const float position[3] = { F(at), F(at + 4), F(at + 8) };
    const bool everyone = g_memory.Read<uint8_t>(trigger + 128) != 0;
    int standIn[2] = { -1, -1 };
    for (int k = 0; k < 2; k++)
    {
        int chosen = -1;
        float chosenDistance = 0;
        bool chosenPressing = false;
        for (const int player : { k, k + 2 })
        {
            const uint32_t character = PlayerCharacter(ctx, base, player);
            if (character == 0)
                continue;
            const uint32_t node = g_memory.Read<uint32_t>(character + 12);
            const float dx = F(node + 52) - position[0], dy = F(node + 56) - position[1],
                        dz = F(node + 60) - position[2];
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            bool pressing = false;
            if (!everyone && distance < F(trigger + 112) && F(character + 688) > F(Constants + 52) &&
                (g_memory.Read<uint32_t>(character + 420) & 8) == 0)
            {
                const uint32_t input = GuestCall(ctx, base, GAME_FUNC_Character_Input, character, 0);
                pressing =
                    input != 0 && (g_memory.Read<uint32_t>(input + 148) & g_memory.Read<uint32_t>(ActionButton)) != 0;
            }
            const bool better =
                chosen < 0 || (pressing && !chosenPressing) ||
                (pressing == chosenPressing && (everyone ? distance > chosenDistance : distance < chosenDistance));
            if (better)
            {
                chosen = player;
                chosenDistance = distance;
                chosenPressing = pressing;
            }
        }
        standIn[k] = chosen != k ? chosen : -1;
    }
    ctx = saved;
    t_standIn[0] = standIn[0];
    t_standIn[1] = standIn[1];
    GAME_IMP(ActionTrigger_Update)(ctx, base);
    t_standIn[0] = t_standIn[1] = -1;
}

// The game's loops over the players that stop at 2 (config/SSA.toml, SsaPlayersLoop; `index` already counted up, the
// loop's own compare made): true sends the loop back to its top, for Players 3 and 4 while they are in.
bool SsaPlayersLoop(PPCRegister& index);

bool SsaPlayersLoop(PPCRegister& index)
{
    if (!Enabled())
        return false;
    const int players = g_extra[1].character != 0 ? 4 : g_extra[0].character != 0 ? 3 : 2;
    return index.s32 >= 2 && index.s32 < players;
}

namespace
{
    // f(out r3, arg r4) writes a handle (object, reference) to out: the object, the reference released.
    uint32_t HandleOf(PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), uint32_t arg)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t out = ctx.r1.u32 + 80;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = arg;
        f(ctx, base);
        const uint32_t object = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return object;
    }

    // Runs f with player lookups 0 and 1 answered by standIn's players (-1: their own), as the action button does.
    void WithStandIns(PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), const int (&standIn)[2])
    {
        const int kept[2] = { t_standIn[0], t_standIn[1] };
        for (int k = 0; k < 2; k++)
            if (standIn[k] >= 0)
                t_standIn[k] = standIn[k];
        f(ctx, base);
        t_standIn[0] = kept[0];
        t_standIn[1] = kept[1];
    }

    bool ExtrasIn() { return Enabled() && (g_extra[0].character != 0 || g_extra[1].character != 0); }
}

// Keys, bombs and the other carried items: sub_8272FD38 (item r3) answers which player is close enough to take the item
// (+80 reach, under the constant at +192 in height), 0 or 1, else -1; the index goes to the item's +124 and back to
// the player lookup only. Players 3 and 4 are asked after them.
PPC_EXTERN_FUNC(GAME_FUNC_Character_DistanceTo);
PPC_FUNC_IMPL(GAME_IMP(Item_PlayerInReach));
PPC_FUNC(GAME_HOOK(Item_PlayerInReach))
{
    const uint32_t item = ctx.r3.u32;
    GAME_IMP(Item_PlayerInReach)(ctx, base);
    if (!ExtrasIn() || ctx.r3.s32 != -1)
        return;
    const uint32_t node = g_memory.Read<uint32_t>(item + 12);
    for (int p = 2; p < 4; p++)
    {
        const uint32_t character = g_extra[p - 2].character != 0 ? PlayerCharacter(ctx, base, p) : 0;
        if (character == 0)
            continue;
        const PPCContext saved = ctx;
        ctx.r3.u64 = character;
        ctx.r4.u64 = node + 52;
        GAME_FUNC_Character_DistanceTo(ctx, base);
        const double distance = ctx.f1.f64;
        ctx = saved;
        const uint32_t at = g_memory.Read<uint32_t>(character + 12);
        if (distance < F(item + 80) && std::fabs(F(at + 60) - F(node + 60)) < F(Constants + 192))
        {
            ctx.r3.u64 = uint64_t(int64_t(p));
            return;
        }
    }
}

// Presents (the box shaken open): two places, one per player, at +640 (the character's handle, then the shaking at
// +648) and +652 (+660). The touch message (0xCF8006A1, its +4 the toucher) takes the toucher into the place of the
// player lookup it matches, 0 or 1, and the update (sub_828D3800) reads those two players' sticks. Player 3 takes
// Player 1's place, Player 4 Player 2's, or the other one when it is held by someone else.
PPC_FUNC_IMPL(GAME_IMP(Present_Message));
PPC_FUNC(GAME_HOOK(Present_Message))
{
    const uint32_t present = ctx.r3.u32, message = ctx.r4.u32;
    int standIn[2] = { -1, -1 };
    if (ExtrasIn() && g_memory.Read<uint32_t>(message) == 0xCF8006A1)
    {
        const uint32_t entity = HandleOf(ctx, base, GAME_FUNC_Handle_Get, message + 4);
        const uint32_t toucher = entity != 0 ? HandleOf(ctx, base, GAME_FUNC_Entity_Character, entity) : 0;
        for (int p = 2; p < 4 && toucher != 0; p++)
            if (toucher == g_extra[p - 2].character)
            {
                const uint32_t place = present + 640 + 12 * uint32_t(p - 2);
                const bool free = g_memory.Read<uint32_t>(place + 4) == 0 || g_memory.Read<uint32_t>(place) == toucher;
                standIn[free ? p - 2 : 3 - p] = p;
            }
    }
    WithStandIns(ctx, base, GAME_IMP(Present_Message), standIn);
}

PPC_FUNC_IMPL(GAME_IMP(Present_Update));
PPC_FUNC(GAME_HOOK(Present_Update))
{
    const uint32_t present = ctx.r3.u32;
    int standIn[2] = { -1, -1 };
    if (ExtrasIn())
        for (int k = 0; k < 2; k++)
        {
            const uint32_t held = g_memory.Read<uint32_t>(present + 640 + 12 * uint32_t(k));
            for (int p = 2; p < 4; p++)
                if (held != 0 && held == g_extra[p - 2].character)
                    standIn[k] = p;
        }
    WithStandIns(ctx, base, GAME_IMP(Present_Update), standIn);
}

// Dialogs and menus while the game holds the players still (GameHoldsPlayers): the "Continue" of a soul gem, a treasure or a hat found reads
// Players 1 and 2's controllers only. After the pad poll (sub_828989E0), the buttons Players 3 and 4 pressed this frame
// count as pressed on Players 1 and 2's records (game::PadButtons) too.
PPC_FUNC_IMPL(GAME_IMP(Pad_Poll));
PPC_FUNC(GAME_HOOK(Pad_Poll))
{
    GAME_IMP(Pad_Poll)(ctx, base);
    if (!ExtrasIn())
        return;
    const bool held = GameHoldsPlayers(ctx, base);
    for (uint32_t k = 0; k < 2; k++)
    {
        const uint32_t pressed = g_memory.Read<uint32_t>(game::PadButtons + (k + 2) * game::PadStride);
        if (!held || pressed == 0 || g_extra[k].character == 0)
            continue;
        const uint32_t into = game::PadButtons + k * game::PadStride;
        g_memory.Write<uint32_t>(into, g_memory.Read<uint32_t>(into) | pressed);
    }
}

// Gold taken: sub_826BBBE0 (the HUD menu r3) refreshes Players 1 and 2's gold and plays each panel's coin animation
// (0x3A57B2C5 on Player 1's group, 0xA35EE37F on Player 2's). Players 3 and 4's panels, copies of those two, play theirs.
PPC_EXTERN_FUNC(GAME_FUNC_Ui_PlayAnimation);
PPC_FUNC_IMPL(GAME_IMP(Hud_GoldTaken));
PPC_FUNC(GAME_HOOK(Hud_GoldTaken))
{
    GAME_IMP(Hud_GoldTaken)(ctx, base);
    if (!ExtrasIn() || g_hudCopy <= 1)
        return;
    constexpr uint32_t CoinAnimation[2] = { 0x3A57B2C5, 0xA35EE37F };
    const uint32_t menu = HudMenu;
    const uint32_t scene0 = g_memory.Read<uint32_t>(UiManager + 368);
    for (int s = 0; s < 2; s++)
    {
        const uint32_t group = g_copyGroups[s];
        if (group == 0 || g_extra[s].character == 0 || g_memory.Read<uint8_t>(group + 37) == 0)
            continue;
        // The animation lives in the group the menu keeps at +704/+708: the spare's group of the same key.
        const uint32_t real = g_memory.Read<uint32_t>(menu + 704 + 4 * uint32_t(s));
        const uint32_t key = real != 0 && scene0 != 0 ? GroupKey(ctx, base, scene0, real) : 0;
        const uint32_t target = key != 0 ? GuestCall(ctx, base, GAME_FUNC_Ui_FindGroup, g_hudCopy, key) : 0;
        uint32_t played[2] = {};
        for (int i = 0; i < 2; i++)
        {
            const uint32_t g = i == 0 ? target : group;
            if (g == 0)
                continue;
            const PPCContext saved = ctx;
            ctx.r3.u64 = g;
            ctx.r4.u64 = CoinAnimation[s];
            ctx.r5.u64 = 0;
            ctx.r6.u64 = 0;
            GAME_FUNC_Ui_PlayAnimation(ctx, base);
            played[i] = ctx.r3.u32;
            ctx = saved;
            if (played[i] != 0)
                break;
        }
        if (played[0] != 0 || played[1] != 0)
        {
            CopyAnim& c = g_copyAnim[s];
            const uint32_t g = played[0] != 0 ? target : group;
            c.anim = AnimOf(ctx, base, g, CoinAnimation[s]);
            c.count = 0;
            for (uint32_t t = c.anim != 0 ? g_memory.Read<uint32_t>(c.anim + 96) : 0;
                t != 0 && t != c.anim + 92 && c.count < 8; t = g_memory.Read<uint32_t>(t + 4))
            {
                c.widgets[c.count] = g_memory.Read<uint32_t>(t + 8);
                c.last[c.count] = F(c.widgets[c.count] + 640);
                c.count++;
            }
            c.frames = 900;
        }
    }
}

// Shared pickups (share_pickups, on by default): the gold, food or experience a loot pickup gives (+448: 0, 1 or 3; the
// amount at +452) goes to every other player in the game too, the full amount each, as from Swap Force on. The game
// gives it to the player at +316 only. Given before the game's collect, so its gold refresh shows every player's.
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Character_AddGold);
PPC_EXTERN_FUNC(GAME_FUNC_Character_AddXp);
PPC_EXTERN_FUNC(GAME_FUNC_Character_SetHealth);
namespace
{
    void SharePickup(PPCContext& ctx, uint8_t* base, uint32_t pickup)
    {
        const uint32_t type = g_memory.Read<uint32_t>(pickup + 448), amount = g_memory.Read<uint32_t>(pickup + 452);
        if ((type != 0 && type != 1 && type != 3) || amount == 0)
            return;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 256;
        const uint32_t out = ctx.r1.u32 + 80;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = pickup + 316;
        GAME_FUNC_Ref_Get(ctx, base);
        const uint32_t collector = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        if (collector == 0)
            return;
        for (int k = 0; k < 4; k++)
        {
            const uint32_t character = PlayerCharacter(ctx, base, k);
            if (character == 0 || character == collector)
                continue;
            ctx.r1.u64 -= 256;
            const uint32_t holder = ctx.r1.u32 + 80;
            g_memory.Write<uint32_t>(holder, character);
            g_memory.Write<uint32_t>(holder + 4, 0);
            ctx.r3.u64 = holder;
            ctx.r4.u64 = amount;
            ctx.r5.u64 = g_memory.Read<uint8_t>(pickup + 456);
            if (type == 0)
                GAME_FUNC_Character_AddGold(ctx, base);
            else if (type == 3)
                GAME_FUNC_Character_AddXp(ctx, base);
            else if (const float health = F(character + 688); health > 0.0f) // not a character out of health
            {
                ctx.r3.u64 = character;
                ctx.f1.f64 = double(health + float(int32_t(amount)));
                GAME_FUNC_Character_SetHealth(ctx, base);
            }
            ctx = saved;
        }
    }
}

PPC_FUNC_IMPL(GAME_IMP(Loot_Collect));
PPC_FUNC(GAME_HOOK(Loot_Collect))
{
    if (SharePickups())
        SharePickup(ctx, base, ctx.r3.u32);
    GAME_IMP(Loot_Collect)(ctx, base);
}

#endif
