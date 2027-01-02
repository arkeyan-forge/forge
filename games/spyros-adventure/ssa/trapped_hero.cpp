// Spyro's Adventure: a hero the edge guard holds for good is put back where it last stood free (#728). The guard looks
// for ground under the hero on each step; finding none, it writes the last allowed x and y back and stops the hero. A
// hero that sank between a wall and a steep slope is under the ground there too, so every step is undone whatever the
// stick does. The original game has it as well; the shorter physics step of 60 FPS gets there from more places.
// trapped_hero.h decides, from guest state and the step's own time, so both computers of an online game put the hero
// back on the same step.
#include "extra_players.h"
#include "trapped_hero.h"
#include <cstdio>

#if defined(GAME_HOOK_Physics_Step) && defined(GAME_FUNC_Body_SetVelocity)
PPC_EXTERN_FUNC(GAME_FUNC_Character_Input);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Get);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Busy);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_UpdateTransform);
PPC_EXTERN_FUNC(GAME_FUNC_Body_SetVelocity);

using ssaextra::F;

namespace
{
    constexpr int MostContacts = 32;
    constexpr uint32_t PadStick = 156; // a pad record's left stick, x and y
    constexpr uint32_t MovementRefused = 832; // a byte: the edge guard undid this step

    struct Player
    {
        uint32_t character = 0, level = 0;
        ssatrap::Detector detector;
    };
    Player g_players[4];

    uint32_t R(uint32_t address) { return g_memory.Read<uint32_t>(address); }

    void Write(uint32_t address, const ssatrap::Vec& v)
    {
        const float values[3] = { v.x, v.y, v.z };
        for (uint32_t i = 0; i < 3; i++)
        {
            uint32_t word;
            std::memcpy(&word, &values[i], 4);
            g_memory.Write<uint32_t>(address + 4 * i, word);
        }
    }

    // What touches the body: a list of pairs of bodies (A +448, B +452, each with its next pair at +460 and +464), each
    // with its contacts (88 bytes, their count at +440), whose normal at +48 points from B to A. The physics does
    // not move a body with no rigid part (+164): the terrain, a push block.
    int Contacts(uint32_t body, ssatrap::Contact (&contacts)[MostContacts])
    {
        int count = 0;
        for (uint32_t pair = R(body + 484); pair != 0 && count < MostContacts;)
        {
            const uint32_t a = R(pair + 448), other = a == body ? R(pair + 452) : a, touching = R(pair + 440);
            const float side = a == body ? 1.0f : -1.0f;
            for (uint32_t i = 0; i < touching && count < MostContacts; i++)
            {
                const uint32_t normal = pair + 88 * i + 48;
                contacts[count++] = { { side * F(normal), side * F(normal + 4), side * F(normal + 8) },
                    R(other + 164) == 0 };
            }
            pair = R(pair + (a == body ? 460 : 464));
        }
        return count;
    }

    void PutBack(PPCContext& ctx, uint8_t* base, uint32_t entity, uint32_t body, const ssatrap::Vec& place)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t still = ctx.r1.u32 + 80;
        Write(still, {});
        Write(entity + 52, place);
        ssaextra::GuestCall(ctx, base, GAME_FUNC_Body_SetVelocity, body, still);
        ssaextra::GuestCall(ctx, base, GAME_FUNC_Entity_UpdateTransform, entity, 0xFFFFFFFF);
        ctx = saved;
    }

    void Follow(PPCContext& ctx, uint8_t* base, int index, float dt, bool held)
    {
        Player& player = g_players[index];
        const uint32_t character = held ? 0 : ssaextra::PlayerCharacter(ctx, base, index);
        const uint32_t movement = character != 0 ? R(character + 408) : 0, level = R(game::LevelManager + 12);
        // +1082 of the movement: 0 while something else moves the hero (a ride, the co-op pull).
        const uint32_t body = movement != 0 && g_memory.Read<uint8_t>(movement + 1082) != 0 ? R(movement + 44) : 0;
        const uint32_t pad = body != 0 ? ssaextra::GuestCall(ctx, base, GAME_FUNC_Character_Input, character, 0) : 0;
        if (pad == 0 || character != player.character || level != player.level)
            player = { pad != 0 ? character : 0, level, {} };
        if (pad == 0)
            return;

        ssatrap::Contact contacts[MostContacts];
        const uint32_t entity = R(character + 12);
        const ssatrap::Vec at = { F(entity + 52), F(entity + 56), F(entity + 60) };
        const ssatrap::Step step = { dt, F(pad + PadStick), F(pad + PadStick + 4), at, contacts,
            Contacts(body, contacts), g_memory.Read<uint8_t>(movement + MovementRefused) != 0 };
        ssatrap::Vec back;
        if (!player.detector.Update(step, back))
            return;
        PutBack(ctx, base, entity, body, back);
        fprintf(stderr, "[players] Player %d was stuck at %.1f %.1f %.1f in level %08X, put back at %.1f %.1f %.1f\n",
            index + 1, at.x, at.y, at.z, level, back.x, back.y, back.z);
    }
}

PPC_FUNC_IMPL(GAME_IMP(Physics_Step));
PPC_FUNC(GAME_HOOK(Physics_Step))
{
    const float dt = float(ctx.f1.f64);
    GAME_IMP(Physics_Step)(ctx, base);
    if (dt <= 0)
        return;
    const uint32_t manager = ssaextra::GuestCall(ctx, base, GAME_FUNC_LevelManager_Get, 0, 0);
    const bool held = R(game::ControlLocks) != 0 || g_memory.Read<uint8_t>(game::ControlLockCount) != 0 ||
                      ssaextra::GuestCall(ctx, base, GAME_FUNC_LevelManager_Busy, manager, 0) != 0;
    for (int i = 0; i < (ssaextra::Enabled() ? 4 : 2); i++)
        Follow(ctx, base, i, dt, held);
}

#endif
