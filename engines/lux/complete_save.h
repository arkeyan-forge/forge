#pragma once

#include "level_complete.h"
#include <array>
#include <cstdint>

struct PPCContext;

// The 100% save [Lux] (docs/engines/lux/complete_save.md): the levels whose completion the game records, in the order the
// story ends them, recorded as their own end does (lux::LevelTrigger, mode 0). Named by their CRC-32, as the game names
// levels; no game data.
namespace lux
{
    inline constexpr uint32_t HubLevel = LevelComplete::Crc("Level_Hub");

    // Chapters 1 to 22 (the order of the game's English chapter titles), Kaos' arena after Chapter 22, then the four
    // adventure packs (Chapters 23 to 26).
    inline constexpr std::array<uint32_t, 27> StoryLevels = {
        LevelComplete::Crc("Level_027"),
        LevelComplete::Crc("Level_021"),
        LevelComplete::Crc("Level_018"),
        LevelComplete::Crc("Level_026"),
        LevelComplete::Crc("Level_014"),
        LevelComplete::Crc("Level_037"),
        LevelComplete::Crc("Level_006"),
        LevelComplete::Crc("Level_001"),
        LevelComplete::Crc("Level_019"),
        LevelComplete::Crc("Level_038"),
        LevelComplete::Crc("Level_017"),
        LevelComplete::Crc("Level_009"),
        LevelComplete::Crc("Level_040"),
        LevelComplete::Crc("Level_034"),
        LevelComplete::Crc("Level_023"),
        LevelComplete::Crc("Level_002"),
        LevelComplete::Crc("Level_032"),
        LevelComplete::Crc("Level_000"),
        LevelComplete::Crc("Level_024"),
        LevelComplete::Crc("Level_039"),
        LevelComplete::Crc("Level_025"),
        LevelComplete::Crc("Level_010"),
        LevelComplete::Crc("Level_010b"),
        LevelComplete::Crc("Level_003"),
        LevelComplete::Crc("Level_008"),
        LevelComplete::Crc("Level_036"),
        LevelComplete::Crc("Level_046"),
    };

    // One frame on the game's thread (games/ssa/menu_hook.cpp): a "Complete this save" asked for runs here, in the hub,
    // once the game is not paused.
    void CompleteSaveFrame(PPCContext& ctx, uint8_t* base);
}
