// Players 3 and 4 [TrapTeam] with [trapteam] four_players (games/trapteam/docs/players.md).
//
// The start-up script sets the player list's count to two, then gives each record its number and controller; its branches
// already cover controllers 3 and 4 and the sets keep room for four. Asked for four records instead, the script makes them
// and the game lets pads 3 and 4 join like Player 2. The portal takes as many characters as players playing, capped by
// the mode's 'max minion tags' (2 in the story): the step raises that 2 to 4.
#include "extra_players.h"
#include "game_hooks.h"
#include "host/settings.h"
#include "memory.h"
#include "netplay/clock.h"
#include "script_objects.h"
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <ppc_config.h>
#include <ppc_context.h>
#include <string_view>

bool trapteam::FourPlayers() { return ::FourPlayers() && !netplay::Enabled(); }

namespace
{
    using namespace trapteam::script;
    constexpr std::string_view PlayerRecord = "Portal - Player Data";

    Global g_interface("portal player interface");
    // The streams' area for Skylanders: its 'slots available' (trapteam::CharacterSlots).
    Global g_charArea("stream load area - char");

    // The player records, in the order of the list ('players').
    uint32_t Record(uint32_t iface, uint32_t index) { return Item(Member(iface, "players"), index); }

    // A panel's root sprite: 'hud data'.'hud main container', a placement whose object is at +0x1C. Its anchor byte is
    // the screen point and the panel's own point, a nibble each, 0 to 8 across then down (0x66 bottom left, 0x88 bottom
    // right); the height from the anchor (up) is a float.
    constexpr uint32_t SpriteVtable = 0x820F1F78, SpriteAnchor = 0xAA, SpriteHeight = 0xC0;
    uint32_t PanelRoot(uint32_t record)
    {
        const uint32_t sprite = W(Member(Target(Member(record, "hud data")), "hud main container") + 0x1C);
        return W(sprite) == SpriteVtable ? sprite : 0;
    }

    // Players 3 and 4's panels, made as Player 1's and Player 2's, go to the top corners: the anchor's row turns from
    // bottom to top and the height turns down by as much. The step moves a panel again when the game laid it out again.
    struct Placed
    {
        uint32_t root = 0, height = 0, bottom = 0; // the height written, the game's
    };
    Placed g_placed[2], g_prompt;

    // A sprite anchored at the bottom moved to the top row at `anchor`'s column; its height turned once per layout.
    void PlaceTop(uint32_t root, uint8_t anchor, Placed& p)
    {
        if (const uint8_t top = trapteam::TopAnchor(anchor); g_memory.Read<uint8_t>(root + SpriteAnchor) != top)
            g_memory.Write<uint8_t>(root + SpriteAnchor, top);
        const uint32_t height = W(root + SpriteHeight);
        if (p.root == root && height == p.height)
            return;
        p = { root, std::bit_cast<uint32_t>(trapteam::TopHeight(std::bit_cast<float>(height))), height };
        g_memory.Write<uint32_t>(root + SpriteHeight, p.height);
    }

    void PlacePanel(uint32_t record, int extra)
    {
        if (const uint32_t root = PanelRoot(record); root != 0)
            PlaceTop(root, g_memory.Read<uint8_t>(root + SpriteAnchor), g_placed[extra]);
    }

    // A player's character: 'minion data'.'minion', a placement whose object is at +0x1C; its place at +0x3C.
    constexpr uint32_t ActorPosition = 0x3C;
    uint32_t Character(uint32_t record) { return W(Member(Member(record, "minion data"), "minion") + 0x1C); }

    trapteam::Spot At(uint32_t actor)
    {
        return { std::bit_cast<float>(W(actor + ActorPosition)), std::bit_cast<float>(W(actor + ActorPosition + 4)),
            std::bit_cast<float>(W(actor + ActorPosition + 8)) };
    }

    // Players 3 and 4's characters held to Player 1's (trapteam::Leash).
    void Hold(int extra, uint32_t actor, uint32_t anchor)
    {
        static trapteam::Spot last[2];
        static uint32_t known[2]; // the character last[extra] is of
        if (actor == 0 || anchor == 0 || actor == anchor || W(actor) != W(anchor))
        {
            known[extra] = 0;
            return;
        }
        const trapteam::Spot a = At(anchor), p = At(actor);
        bool warped = false;
        const trapteam::Spot to = trapteam::Leash(a, p, known[extra] == actor ? &last[extra] : nullptr, warped);
        if (warped)
            fprintf(stderr, "[players] Player %d warped to Player 1 (%.0f units away)\n", extra + 3,
                std::hypot(p.x - a.x, p.z - a.z));
        const float from[3] = { p.x, p.y, p.z }, put[3] = { to.x, to.y, to.z };
        for (uint32_t i = 0; i < 3; i++)
            if (put[i] != from[i])
                g_memory.Write<uint32_t>(actor + ActorPosition + 4 * i, std::bit_cast<uint32_t>(put[i]));
        last[extra] = to;
        known[extra] = actor;
    }

    // Each frame: the mode's cap of 2 characters becomes 4; Players 3 and 4's panels.
    void Step()
    {
        const uint32_t iface = g_interface.Get();
        if (iface == 0)
            return;
        const uint32_t cap = Member(Member(iface, "operation params"), "max minion tags");
        if (W(cap) == NumberVtable && trapteam::CharacterCap(Value(cap)) != Value(cap))
        {
            g_memory.Write<uint32_t>(cap + NumberValue, trapteam::CharacterCap(Value(cap)));
            static std::once_flag logged;
            std::call_once(logged, [] { fprintf(stderr, "[players] the portal takes up to 4 characters\n"); });
        }
        if (const uint32_t slots = Member(g_charArea.Get(), "slots available"); W(slots) == NumberVtable)
            if (const uint32_t raised = trapteam::CharacterSlots(Value(slots), true); raised != Value(slots))
            {
                g_memory.Write<uint32_t>(slots + NumberValue, raised);
                static std::once_flag once;
                std::call_once(once, [] { fprintf(stderr, "[players] the script streams 6 Skylanders\n"); });
            }
        const uint32_t first = Character(Record(iface, 0));
        for (int extra = 0; extra < 2; extra++)
            if (const uint32_t record = Record(iface, 2 + extra); record != 0)
            {
                PlacePanel(record, extra);
                Hold(extra, Character(record), first);
            }
    }

    // 'check value' ops on a HUD macro's player number ('player.player', 'input player.player'): the path is the macro's
    // parameter (+0x38 its macro) then the record's member 'player' (a variable: its name at +0x1C). Remembered per op.
    constexpr uint32_t PathVtable = 0x82107C80, ParameterVtable = 0x8210B0E0, ParameterMacro = 0x38;
    constexpr uint32_t VariableVtable = 0x821098A0, VariableName = 0x1C;
    bool HudCheck(uint32_t op)
    {
        static uint32_t seen[4096], hud[4096];
        const uint32_t slot = (op >> 2) & 4095;
        if (seen[slot] == op)
            return hud[slot] != 0;
        const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
        const uint32_t parameter = W(items), member = W(items + 4);
        const bool is = W(path) == PathVtable && W(path + ListCount) == 2 && W(parameter) == ParameterVtable &&
                        W(member) == VariableVtable && NameAt(member, VariableName) == "player" &&
                        trapteam::HudMacro(NameOf(W(parameter + ParameterMacro)));
        seen[slot] = op;
        hud[slot] = is;
        return is;
    }

    // Script names point one character into their text.
    bool Named(uint8_t* base, uint32_t object, std::string_view name)
    {
        const uint32_t text = PPC_LOAD_U32(object + 8);
        if (text < 0x40000001u)
            return false;
        const char* s = reinterpret_cast<const char*>(base + text - 1);
        return strncmp(s, name.data(), name.size()) == 0 && s[name.size()] == 0;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_ListResize));
PPC_FUNC(GAME_HOOK(Players_ListResize))
{
    const uint32_t countAt = ctx.r3.u32, list = PPC_LOAD_U32(ctx.r4.u32), asked = PPC_LOAD_U32(countAt);
    uint32_t records = asked;
    if (asked == 2 && list != 0 && trapteam::FourPlayers())
    {
        const uint32_t definition = PPC_LOAD_U32(list + ListDefinition);
        const bool playerRecord = definition != 0 && PPC_LOAD_U32(definition) == StructureDefinitionVtable &&
                                  Named(base, definition, PlayerRecord);
        records = trapteam::PlayerRecords(asked, PPC_LOAD_U32(list + ListCount), playerRecord, true);
    }
    if (records == asked)
        return GAME_IMP(Players_ListResize)(ctx, base);
    // The count is the script's constant 2, shared with other lines: it is put back once the list has grown.
    PPC_STORE_U32(countAt, records);
    GAME_IMP(Players_ListResize)(ctx, base);
    PPC_STORE_U32(countAt, asked);
    fprintf(stderr, "[players] %u player records (Players 3 and 4 on)\n", records);
}

PPC_FUNC_IMPL(GAME_IMP(Players_PadRead));
PPC_FUNC(GAME_HOOK(Players_PadRead))
{
    if (trapteam::FourPlayers())
        Step();
    GAME_IMP(Players_PadRead)(ctx, base);
}

namespace
{
    // The join prompt's check: 'Portal UI - Join Prompt - Check Visibility' runs 'Portal - Player Interface - Check if
    // Join Allowed', then checks the players playing. A macro's body runs after its 'use macro' returns, so the
    // macros used in a row tell where the script is: 2 once both were used, 0 at any other macro.
    int g_joinCheck = 0;

    void JoinStep(uint32_t op)
    {
        static uint32_t seen[1024], kind[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            const bool one = W(path + ListCount) == 1 && W(macro) == MacroVtable;
            seen[slot] = op;
            kind[slot] = !one                                                                   ? 0
                         : NameOf(macro) == "Portal UI - Join Prompt - Check Visibility"        ? 1
                         : NameOf(macro) == "Portal - Player Interface - Check if Join Allowed" ? 2
                                                                                                : 0;
        }
        g_joinCheck = kind[slot] == 1 ? 1 : kind[slot] == 2 && g_joinCheck == 1 ? 2 : 0;
    }

    // A check of 'portal player interface'.'players playing'.count: where that count is kept, else 0.
    uint32_t PlayingCountCheck(uint32_t op)
    {
        const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
        if (W(path) != PathVtable || W(path + ListCount) != 3 ||
            NameAt(W(items + 4), VariableName) != "players playing")
            return 0;
        const uint32_t storage = W(Member(g_interface.Get(), "players playing") + SetStorage);
        return storage != 0 ? storage + ListCount : 0;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_CheckValue));
PPC_FUNC(GAME_HOOK(Players_CheckValue))
{
    if (g_joinCheck == 2 && trapteam::FourPlayers())
        if (const uint32_t count = PlayingCountCheck(ctx.r3.u32); count != 0)
        {
            g_joinCheck = 0;
            // The prompt shows while one player plays: with four players, while one to three play.
            const uint32_t playing = W(count);
            g_memory.Write<uint32_t>(count, trapteam::JoinPromptPlayers(playing));
            GAME_IMP(Players_CheckValue)(ctx, base);
            g_memory.Write<uint32_t>(count, playing);
            return;
        }
    uint32_t numbers[2] = {}, saved[2] = {};
    const uint32_t iface = trapteam::FourPlayers() && HudCheck(ctx.r3.u32) ? g_interface.Get() : 0;
    for (uint32_t extra = 0; iface != 0 && extra < 2; extra++)
        if (const uint32_t n = Member(Record(iface, 2 + extra), "player"); W(n) == NumberVtable)
        {
            numbers[extra] = n;
            saved[extra] = Value(n);
            g_memory.Write<uint32_t>(n + NumberValue, trapteam::HudPlayer(saved[extra]));
        }
    GAME_IMP(Players_CheckValue)(ctx, base);
    for (uint32_t extra = 0; extra < 2; extra++)
        if (numbers[extra] != 0)
            g_memory.Write<uint32_t>(numbers[extra] + NumberValue, saved[extra]);
}

namespace
{
    // The script's controllers (vtable 0x821094C0, 0x1C bytes each, in a row: 'controller 1' to 'controller 4'); the
    // name at +8 points to its text.
    constexpr uint32_t ControllerVtable = 0x821094C0, ControllerSize = 0x1C, MembershipPath = 0x24;
    std::string_view ControllerName(uint32_t controller)
    {
        // Unlike a script object's name, a controller's points to the start of its text.
        const uint32_t text = W(controller) == ControllerVtable ? W(controller + 8) : 0;
        if (text < 0x40000000u || text >= 0xE0000000u)
            return {};
        const char* s = static_cast<const char*>(g_memory.Translate(text));
        return std::string_view(s, strnlen(s, 16));
    }

    // 'Menu - Draw Menu Page': a page shown for no controller in particular adds 'controller 1' then 'controller 2' to
    // its 'active controllers'. Returns where that second item is kept, 0 for any other op. Remembered per op.
    uint32_t SecondController(uint32_t op)
    {
        static uint32_t seen[1024], slot2[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] == op)
            return slot2[slot];
        const uint32_t set = W(op + 0x1C), item = W(op + MembershipPath);
        const uint32_t to = W(set + ListItems), at = W(item + ListItems);
        const bool is = W(set + ListCount) == 1 && W(W(to)) == ParameterVtable &&
                        NameAt(W(to), VariableName) == "active controllers" && W(item + ListCount) == 1 &&
                        ControllerName(W(at)) == "controller 2";
        seen[slot] = op;
        slot2[slot] = is ? at : 0;
        return slot2[slot];
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_ChangeMembership));
PPC_FUNC(GAME_HOOK(Players_ChangeMembership))
{
    const uint32_t op = ctx.r3.u32;
    GAME_IMP(Players_ChangeMembership)(ctx, base);
    const uint32_t at = trapteam::FourPlayers() ? SecondController(op) : 0;
    if (at == 0)
        return;
    const uint32_t second = W(at);
    for (uint32_t k = 1; k <= 2; k++)
    {
        const uint32_t next = second + k * ControllerSize;
        if (ControllerName(next) != (k == 1 ? "controller 3" : "controller 4"))
            break;
        g_memory.Write<uint32_t>(at, next);
        ctx.r3.u32 = op;
        GAME_IMP(Players_ChangeMembership)(ctx, base);
    }
    g_memory.Write<uint32_t>(at, second);
    static std::once_flag logged;
    std::call_once(logged, [] { fprintf(stderr, "[players] menus for any player take controllers 3 and 4\n"); });
}

PPC_FUNC_IMPL(GAME_IMP(Players_StreamTypes));
PPC_FUNC(GAME_HOOK(Players_StreamTypes))
{
    const uint32_t listAt = ctx.r3.u32;
    GAME_IMP(Players_StreamTypes)(ctx, base);
    if (!trapteam::FourPlayers())
        return;
    constexpr uint32_t TypeName = 8, TypeSlots = 0x24;
    const uint32_t list = W(listAt), items = W(list + ListItems);
    for (uint32_t i = 0, n = W(list + ListCount); i < n && i < 16; i++)
    {
        const uint32_t type = W(items + 4 * i), text = W(type + TypeName);
        if (text == 0 || strcmp(static_cast<const char*>(g_memory.Translate(text)), "character") != 0)
            continue;
        const uint32_t slots = W(type + TypeSlots), raised = trapteam::CharacterSlots(slots, true);
        g_memory.Write<uint32_t>(type + TypeSlots, raised);
        fprintf(stderr, "[players] the character stream keeps %u Skylanders (was %u)\n", raised, slots);
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_UseMacro));
PPC_FUNC(GAME_HOOK(Players_UseMacro))
{
    if (trapteam::FourPlayers())
        JoinStep(ctx.r3.u32);
    GAME_IMP(Players_UseMacro)(ctx, base);
}

namespace
{
    trapteam::script::Global g_portalUi("portal ui");

    // The join prompt's sprite: 'portal ui'.'join prompt'.'prompt', a placement whose object is at +0x1C.
    uint32_t PromptSprite()
    {
        uint32_t prompt = Member(g_portalUi.Get(), "join prompt");
        if (W(prompt) == ReferenceVtable)
            prompt = Target(prompt);
        const uint32_t sprite = W(Member(prompt, "prompt") + 0x1C);
        return W(sprite) == SpriteVtable ? sprite : 0;
    }

    // The first of Players 3 and 4's records free while Players 1 and 2 play: 2 or 3, else 0.
    uint32_t FreeExtraRecord()
    {
        const uint32_t iface = g_interface.Get(), playing = Member(iface, "players playing");
        bool in[4] = {};
        for (uint32_t i = 0; i < 4; i++)
            for (uint32_t k = 0; k < 4; k++)
                if (const uint32_t record = Record(iface, k); record != 0 && Item(playing, i) == record)
                    in[k] = true;
        if (!in[0] || !in[1])
            return 0;
        return !in[2] ? 2 : !in[3] ? 3 : 0;
    }

    // 'set value' on the join prompt's sprite ('portal ui'.'join prompt'.'prompt'.<a member>). Remembered per op.
    bool PromptSet(uint32_t op)
    {
        static uint32_t seen[1024], is[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
            seen[slot] = op;
            is[slot] = W(path + ListCount) == 4 && NameAt(W(items + 4), VariableName) == "join prompt" &&
                       NameAt(W(items + 8), VariableName) == "prompt";
        }
        return is[slot] != 0;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_SetValue));
PPC_FUNC(GAME_HOOK(Players_SetValue))
{
    const uint32_t op = ctx.r3.u32;
    GAME_IMP(Players_SetValue)(ctx, base);
    if (!trapteam::FourPlayers() || !PromptSet(op))
        return;
    // The game puts the prompt where Player 2's panel is; with Players 1 and 2 playing, it goes where the next
    // player's panel will be, at the top.
    const uint32_t sprite = PromptSprite();
    if (sprite == 0)
        return;
    if (const uint32_t record = FreeExtraRecord(); record != 0)
        PlaceTop(sprite, record == 2 ? 0x66 : 0x88, g_prompt);
    else if (g_prompt.root == sprite && W(sprite + SpriteHeight) == g_prompt.height)
    {
        g_memory.Write<uint32_t>(sprite + SpriteHeight, g_prompt.bottom);
        g_prompt = {};
    }
}
