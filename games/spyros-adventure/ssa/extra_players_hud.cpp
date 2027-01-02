// Spyro's Adventure: Players 3 and 4's HUD panels (extra_players.h).
#include "extra_players.h"
#include "host/input.h"
#include "host/settings.h"
#include "hud_edge.h"
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)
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

using namespace ssaextra;

// Players 3 and 4's panels: a second HUD scene built from scene 0's file node into slot 1.
namespace
{
    constexpr uint32_t UiManager = 0x82C590B0, PanelGroups[2] = { 0x7F5A7357, 0xE65322ED };
    uint32_t g_hudCopy = 0;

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
        constexpr float dy = ssahud::SpareRise; // Players 3 and 4's panels, above Players 1 and 2's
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

}

void ssaextra::StepHud(PPCContext& ctx, uint8_t* base)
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

namespace
{
    // [ssa] hud_edge: each panel group's translation (its matrix's +48 and +52, then the dirty flag): its own place
    // (Players 3 and 4's raised) moved toward its corner. The game leaves these matrices alone, so a write holds until
    // the HUD is built again.
    void PlacePanels()
    {
        const uint32_t percent = HudEdge();
        for (uint32_t player = 0; player < 4; player++)
        {
            const uint32_t group = player < 2      ? g_memory.Read<uint32_t>(HudMenu + 704 + 4 * player)
                                   : g_hudCopy > 1 ? g_copyGroups[player - 2]
                                                   : 0;
            if (group == 0)
                continue;
            const ssahud::Offset o = ssahud::EdgeOffset(player, percent);
            const float place[2] = { o.x, o.y + (player < 2 ? 0 : ssahud::SpareRise) };
            if (F(group + 96) == place[0] && F(group + 100) == place[1])
                continue;
            for (uint32_t i = 0; i < 2; i++)
            {
                uint32_t w;
                std::memcpy(&w, &place[i], 4);
                g_memory.Write<uint32_t>(group + 96 + 4 * i, w);
            }
            g_memory.Write<uint8_t>(group + 43, 1);
        }
    }
}

// The HUD's update (UIHUDMenu r3, dt f1): the panels' places, and Players 3 and 4's panels after the game's.
PPC_FUNC_IMPL(GAME_IMP(Hud_Update));
PPC_FUNC(GAME_HOOK(Hud_Update))
{
    const double dt = ctx.f1.f64;
    g_gamePanels = false;
    GAME_IMP(Hud_Update)(ctx, base);
    PlacePanels();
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

#endif
