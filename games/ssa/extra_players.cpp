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
// [ssa] four_players.
#include "extra_players.h"
#include "host/cheats.h"
#include "host/settings.h"
#include "host/toybox.h"
#include "player_pads.h"
#include "player_text.h"
#include "tether.h"
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)
PPC_EXTERN_FUNC(GAME_FUNC_Pad_Swap);
PPC_EXTERN_FUNC(GAME_FUNC_Portal_FigurePlaced);
PPC_EXTERN_FUNC(GAME_FUNC_Portal_FigureRemoved);
PPC_EXTERN_FUNC(GAME_FUNC_Character_OfPlayer);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Character);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Get);

using namespace ssaextra;

bool ssaextra::Enabled() { return FourPlayers(); }

bool ssaextra::ExtrasIn() { return Enabled() && (g_extra[0].character != 0 || g_extra[1].character != 0); }

uint32_t ssaextra::PlayerCharacter(PPCContext& ctx, uint8_t* base, int index)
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

namespace
{
    constexpr uint32_t PadRecords = game::PadButtons - 148;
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
    bool g_lastA[2] = {}; // A on pad records 2 and 3 last frame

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
        // The character keeps the player it was built for (Player 2's, 1) at +388 too: code reading it answered Player 2's
        // presses.
        g_memory.Write<uint32_t>(character + 388, uint32_t(index));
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

int ssaplayers::PlayerOfUser(int user)
{
    uint32_t users[4] = { 0, 1, 2, 3 };
    if (g_memory.base != nullptr)
        for (int record = 0; record < 4; record++)
            users[record] = RecordUser(record);
    return PlayerOfRecords(users, uint32_t(user), g_join.index, g_join.record);
}

int ssaplayers::PlayerOfSlot(int slot)
{
    if (g_memory.base == nullptr)
        return -1;
    Figures figures;
    for (uint32_t i = 0; i < 4; i++)
    {
        const uint32_t state = g_memory.Read<uint32_t>(game::PortalObject + 4 + 88 * i);
        if (state >= game::PortalReports)
            figures.portalSlot[i] = int((state - game::PortalReports) / game::PortalReportSize);
        for (uint32_t place = 0; place < 2; place++)
            if (g_memory.Read<uint32_t>(game::PortalObject + 5032 + 4 * place) == game::PortalObject + 4 + 88 * i)
                figures.place[place] = int(i);
    }
    for (uint32_t k = 0; k < 2; k++)
    {
        figures.player[k] = g_memory.Read<uint32_t>(game::PortalManager + 40 + 4 * k);
        figures.extra[k] = g_extra[k].figure != 0                             ? g_extra[k].slot
                           : g_join.index == int(k) + 2 && g_join.figure != 0 ? g_join.slot
                                                                              : -1;
    }
    return PlayerOfFigure(figures, slot);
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

// Revive (cheats::Revive, docs/runtime/host/cheats.md). A Skylander out of health puts its figure on the portal manager's
// list of figures that must rest until the next level, and a figure put back comes with no health: the arrival step
// then says "This Skylander needs to rest" and never shows it, whatever health it gets later. With the cheat on, the
// list stays empty, and the arrival step gives the character it hides with no health its full health (SetHealth caps
// it) just before it reads it, so the figure comes in as any other.
PPC_EXTERN_FUNC(GAME_FUNC_Character_SetHealth);
namespace
{
    thread_local bool t_arrival = false;
}

PPC_FUNC_IMPL(GAME_IMP(Portal_Arrival));
PPC_FUNC(GAME_HOOK(Portal_Arrival))
{
    t_arrival = true;
    GAME_IMP(Portal_Arrival)(ctx, base);
    t_arrival = false;
}

PPC_FUNC_IMPL(GAME_IMP(Character_Hide));
PPC_FUNC(GAME_HOOK(Character_Hide))
{
    const uint32_t character = ctx.r3.u32;
    GAME_IMP(Character_Hide)(ctx, base);
    if (!cheats::ReviveOnArrival(t_arrival && cheats::On(cheats::Revive), g_memory.Read<float>(character + 688)))
        return;
    const PPCContext saved = ctx;
    ctx.r3.u64 = character;
    ctx.f1.f64 = 1e9;
    GAME_FUNC_Character_SetHealth(ctx, base);
    ctx = saved;
    fprintf(stderr, "[cheats] revive: a Skylander out of health comes back with %g health\n",
        double(g_memory.Read<float>(character + 688)));
    ToyboxRevived();
}

PPC_FUNC_IMPL(GAME_IMP(Portal_RestFigure));
PPC_FUNC(GAME_HOOK(Portal_RestFigure))
{
    if (!cheats::On(cheats::Revive))
        GAME_IMP(Portal_RestFigure)(ctx, base);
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

// The tether (tether.h): sub_827EF120 (dt f1, each frame) pulls Players 1 and 2 together and never looks at Players 3
// and 4. A player's own move that takes them past the stop from another (a pair with Player 3 or 4) is undone, as the
// edge guard undoes a step: the last x and y written back, the body stopped. No one is pulled along.
PPC_EXTERN_FUNC(GAME_FUNC_Game_Get);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Busy);
PPC_EXTERN_FUNC(GAME_FUNC_Character_Input);
PPC_EXTERN_FUNC(GAME_FUNC_Body_SetVelocity);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_UpdateTransform);
namespace
{
    using namespace ssatether;

    // Moved by its own controls: not on its way back (+424 0x40000000), not held (+428 bit 0, the flags the game checks
    // on Players 1 and 2), shown (+420 0x200: hidden until its arrival ends), and its movement not given to something
    // else (+1082 of +408 at 0: a ride, the co-op pull).
    bool OwnMove(uint32_t character)
    {
        const uint32_t movement = g_memory.Read<uint32_t>(character + 408);
        return (g_memory.Read<uint32_t>(character + 424) & 0x40000000) == 0 &&
               (g_memory.Read<uint32_t>(character + 428) & 1) == 0 &&
               (g_memory.Read<uint32_t>(character + 420) & 0x200) == 0 && movement != 0 &&
               g_memory.Read<uint8_t>(movement + 1082) != 0;
    }

    // Its pad untouched: no button held (+144), the left stick (+156, +160) at rest.
    bool PadIdle(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        const uint32_t pad = GuestCall(ctx, base, GAME_FUNC_Character_Input, character, 0);
        return pad == 0 || (g_memory.Read<uint32_t>(pad + 144) == 0 && std::fabs(F(pad + 156)) < 0.2f &&
                               std::fabs(F(pad + 160)) < 0.2f);
    }

    void Place(PPCContext& ctx, uint8_t* base, uint32_t character, Spot to)
    {
        const uint32_t entity = g_memory.Read<uint32_t>(character + 12),
                       body = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(character + 408) + 44);
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t still = ctx.r1.u32 + 80;
        const float values[3] = { to.x, to.y, to.z };
        for (uint32_t i = 0; i < 3; i++)
        {
            uint32_t word;
            std::memcpy(&word, &values[i], 4);
            g_memory.Write<uint32_t>(entity + 52 + 4 * i, word);
            g_memory.Write<uint32_t>(still + 4 * i, 0);
        }
        if (body != 0)
            GuestCall(ctx, base, GAME_FUNC_Body_SetVelocity, body, still);
        GuestCall(ctx, base, GAME_FUNC_Entity_UpdateTransform, entity, 0xFFFFFFFF);
        ctx = saved;
    }

    void Tether(PPCContext& ctx, uint8_t* base, float dt)
    {
        static Spot last[4];
        static uint32_t known[4] = {};
        static float knownSince[4] = {}, holdingSince[4] = {}, heldAt[4] = {}, now = 0, quietUntil = 0;
        static Flight flights[4];
        now += dt;
        const uint32_t level = GuestCall(ctx, base, GAME_FUNC_LevelManager_Get, 0, 0);
        // A scene, a dialog, a menu (paused), the game holding the players: no tether until a moment after.
        if ((level != 0 && GuestCall(ctx, base, GAME_FUNC_LevelManager_Busy, level, 0) != 0) ||
            (g_memory.Read<uint32_t>(GuestCall(ctx, base, GAME_FUNC_Game_Get, 0, 0) + 4) & 1) != 0 ||
            GameHoldsPlayers(ctx, base))
            quietUntil = now + QuietFor;
        uint32_t characters[4] = {};
        bool in[4] = {};
        Spot at[4];
        for (int p = 0; p < 4; p++)
        {
            characters[p] = p < 2 || g_extra[p - 2].character != 0 ? PlayerCharacter(ctx, base, p) : 0;
            if (characters[p] == 0)
                continue;
            if (characters[p] != known[p])
                knownSince[p] = now;
            const uint32_t node = g_memory.Read<uint32_t>(characters[p] + 12);
            in[p] = now - knownSince[p] >= QuietFor;
            at[p] = { F(node + 52), F(node + 56), F(node + 60) };
        }
        bool warped[4] = {}, steady[4] = {}, anyFlying = false;
        for (int p = 0; p < 4; p++)
        {
            const bool seen = in[p] && known[p] == characters[p];
            warped[p] = seen && Warped(last[p], at[p], dt);
            if (!seen || warped[p])
                flights[p] = {};
            const bool flying = seen && !warped[p] && Flying(flights[p], at[p].z, at[p].z - last[p].z, dt, now);
            anyFlying = anyFlying || flying;
            steady[p] = seen && !warped[p] && !flying && OwnMove(characters[p]);
        }
        bool holding[4] = {};
        static int heldOf[4] = { -1, -1, -1, -1 }; // whom each last held back
        if (now >= quietUntil)
            for (int p = 0; p < 4; p++)
            {
                const bool moved[2] = { warped[0], warped[1] };
                if (!steady[p])
                    continue;
                if (const int to = p >= 2 ? FollowWarp(at, in, moved, last, p) : -1; to >= 0)
                {
                    fprintf(stderr, "[players] Player %d follows Player %d, moved by the game (%.1f across)\n", p + 1,
                        to + 1, Across(at[p], at[to]));
                    Place(ctx, base, characters[p], at[p] = Beside(at[to], at[p]));
                }
                else if (const int nearest = p >= 2 && !anyFlying ? LostFrom(at, in, p) : -1; nearest >= 0)
                {
                    fprintf(stderr, "[players] Player %d lost (%.1f across, %.1f up from Player %d): put back\n", p + 1,
                        Across(at[p], at[nearest]), at[p].z - at[nearest].z, nearest + 1);
                    Place(ctx, base, characters[p], at[p] = Beside(at[nearest], at[p]));
                }
                else if (const int by = HeldBy(at, steady, p, last[p]); by >= 0)
                {
                    Place(ctx, base, characters[p], at[p] = { last[p].x, last[p].y, at[p].z });
                    holding[by] = true;
                    heldOf[by] = p;
                }
            }
        for (int p = 0; p < 4; p++)
        {
            last[p] = at[p];
            known[p] = characters[p];
            // Only a Player 3 or 4 left idle is brought over: one who plays is never pulled. A held walker stopped
            // by the put-back does not move out every frame.
            if (holding[p])
                heldAt[p] = now;
            if (p < 2 || characters[p] == 0 || heldOf[p] < 0 || !in[heldOf[p]] || now - heldAt[p] > HoldGap ||
                !PadIdle(ctx, base, characters[p]))
                holdingSince[p] = 0;
            else if (holdingSince[p] == 0)
                holdingSince[p] = now;
            else if (now - holdingSince[p] >= HoldFor)
            {
                const int q = heldOf[p];
                fprintf(stderr, "[players] Player %d held Player %d back %.0f s, idle: put by them\n", p + 1, q + 1,
                    double(HoldFor));
                Place(ctx, base, characters[p], last[p] = Beside(at[q], at[p]));
                holdingSince[p] = 0;
            }
        }
    }
}

PPC_FUNC_IMPL(GAME_IMP(Coop_Update));
PPC_FUNC(GAME_HOOK(Coop_Update))
{
    const float dt = float(ctx.f1.f64);
    GAME_IMP(Coop_Update)(ctx, base);
    if (ExtrasIn())
        Tether(ctx, base, dt);
}

// The line between Players 1 and 2 when they drift apart (sub_827EEA08, each frame): an immediate draw per call, so
// with Player 3 or 4 in it is drawn again for every other pair the tether holds, the two standing in for Players 1 and
// 2 (the game's distances and look). The game's own call comes last: it also sets the fade of the PlayerLink instances
// at Players 1 and 2's feet, and those keep Players 1 and 2's.
PPC_FUNC_IMPL(GAME_IMP(Coop_Link));
PPC_FUNC(GAME_HOOK(Coop_Link))
{
    if (ExtrasIn() && g_join.index == 0)
        for (int q = 2; q < 4; q++)
        {
            const uint32_t character = g_extra[q - 2].character;
            if (character == 0 || PlayerCharacter(ctx, base, q) != character)
                continue;
            for (int p = 0; p < q; p++)
            {
                if (p == 2 && g_extra[0].character == 0)
                    continue;
                const PPCContext saved = ctx;
                t_standIn[0] = p;
                t_standIn[1] = q;
                GAME_IMP(Coop_Link)(ctx, base);
                t_standIn[0] = t_standIn[1] = -1;
                ctx = saved;
            }
        }
    GAME_IMP(Coop_Link)(ctx, base);
}

#endif
