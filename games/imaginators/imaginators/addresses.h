// Skylanders Imaginators: the guest functions the runtime hooks and the guest data it reads. Same names as the other
// games' addresses.h. A hook the game does not define is compiled out. A data global is a constexpr in namespace game, 0
// while the address is not known. Never reuse another game's address: every one here was re-found in Imaginators' own
// binary (tools/sigmatch against SuperChargers', Trap Team's and Swap Force's inventories, tools/xmatch.py as the second
// witness; games/imaginators/imaginators/docs/research.md has the numbers).
#pragma once

// D3D (consoles/xbox360/d3d/*.cpp): XDK D3D9 2.0.21256, Trap Team's and SuperChargers'. All eleven are strict matches (1.0) of
// SuperChargers' functions, Resolve included (Trap Team's: 0.62, shape 0.87); tools/xmatch.py offsets against Trap Team's
// ten others finds no device offset that moved (the displacements that differ are global addresses) [V].
#define GAME_HOOK_D3DDevice_NextRingSegment sub_82876E38
#define GAME_HOOK_D3DDevice_KickOff sub_82877C90
#define GAME_HOOK_D3DDevice_BlockOnFence sub_82877D90
#define GAME_HOOK_D3DDevice_InsertCallback sub_82877E88
#define GAME_HOOK_D3DDevice_DrawVertices sub_828840D0
#define GAME_HOOK_D3DDevice_DrawIndexedVertices sub_828844E8
#define GAME_HOOK_D3DDevice_Resolve sub_828829C0
#define GAME_HOOK_D3DDevice_ClearF_Worker sub_82881BF8
#define GAME_HOOK_D3DDevice_Swap sub_8287B638
#define GAME_HOOK_D3DVertexShader_Init sub_828804A8
#define GAME_HOOK_D3DPixelShader_Init sub_828802B0

// XMA (consoles/xbox360/kernel/xma.cpp): the same two engines. Xma1_Init, Xma1_VoiceKick, Xma2_VoiceLock, Xma2_VoiceKick and
// Xma1_LockAll are strict matches of SuperChargers', Trap Team's and Swap Force's; Xma2_Init, Xma1_VoiceClear and
// Xma2_VoiceClear are loose (0.9), the same candidate from each inventory [?].
#define GAME_HOOK_Xma1_Init sub_8366CCD8
#define GAME_HOOK_Xma2_Init sub_827F64A0
#define GAME_HOOK_Xma1_VoiceClear sub_8366CD38
#define GAME_HOOK_Xma1_VoiceKick sub_8366D6D0
#define GAME_HOOK_Xma2_VoiceClear sub_82870E10
#define GAME_HOOK_Xma2_VoiceLock sub_82870FB8
#define GAME_HOOK_Xma2_VoiceKick sub_82871268
#define GAME_HOOK_Xma1_LockAll sub_8366D560

// LZMA (engines/alchemy/lzma.cpp): the LZMA SDK's LzmaDec_DecodeReal, strict against all three inventories.
#define GAME_HOOK_LzmaDec_DecodeReal sub_8253F2C0

// Bink 2 (consoles/xbox360/d3d/bink_display.cpp): BinkOpen and BinkClose loose (0.9) against SuperChargers' (Trap Team's: 0.58 and
// 0.74, the same candidates) [?].
#define GAME_HOOK_BinkOpen sub_8329F798
#define GAME_HOOK_BinkClose sub_832A04B8

// ARKEYAN_LEVEL (engines/alchemy/zone_request.cpp): the zone list's lookup by name, (list, const char* name) -> the zone or 0, a
// strict shape match (1.00, 70 instructions) of SuperChargers' sub_82DF1C58 (tools/xmatch.py shape). Entering the zone the game
// asked for next: SuperChargers' sub_82DF9528 matches sub_82D82B50 (0.66), which reads the request global +44 and calls the
// lookup above (the call at 0x82D82C1C), as SuperChargers' does [V].
#define GAME_HOOK_Zone_Find sub_82D7B450
#define GAME_HOOK_Zone_Enter sub_82D82B50

// Languages (games/imaginators/imaginators/language.cpp, games/imaginators/imaginators/docs/boot.md "Text and voice language"): Language_Get, XGetLanguage
// (sub_8363D968, ExGetXConfigSetting 3, 9) to an IG_CORE_LANGUAGE value by a jump table, SuperChargers' sub_824D7E10 case for
// case (French 4 -> 8, Dutch 16 -> 5), the same byte global after it. The two users of "%s/%s_%s.pak" (0x823CA3C0) open a
// sound set's localized package, each asking Language_Get. Movie_Open is BinkOpen's only caller (the description at +32,
// the language's Bink track id at +56, passed to BinkSetSoundTrack), SuperChargers' shape.
#define GAME_HOOK_Language_Get sub_8250C898
#define GAME_HOOK_Language_SoundPak sub_8277EB80
#define GAME_HOOK_Language_SoundPak2 sub_8277F000
#define GAME_HOOK_Movie_Open sub_8270DAE0

// Ultrawide (games/imaginators/imaginators/ultrawide.cpp, SuperChargers'; docs/runtime/gpu/ultrawide.md): SuperChargers' sub_826E8718
// is sub_826F96D0 (shape 0.87; tools/xmatch.py offsets: no structure displacement differs, +32/+36, +40/+44, +92/+96
// kept), sub_82600C10 (the scene's tiles) is sub_82614310 (1.00), the world camera sub_82B0BC00 is sub_82BA8430 (1.00),
// whose call at the same place (0x82BA84D0) goes to the projection builder sub_82547C30 (its frustum code inlined, hence
// shape 0.30; the same arguments).
#define GAME_HOOK_Ultrawide_ScenePass sub_826F96D0
#define GAME_HOOK_Ultrawide_Projection sub_82547C30
#define GAME_HOOK_Scene_Tiles sub_82614310
#define GAME_ULTRAWIDE_COMPOSITE_INDEXED

// Nightmare difficulty (engines/alchemy/nightmare.cpp): (storage) -> whether the save's "nightmare_difficulty_unlocked"
// property is 1. Swap Force's sub_829CC788 instruction for instruction (the slot's data at +44, not +40); the one reader of
// the property (its writer, sub_829C4350, is the script's unlockNightmareDifficultyLevel). Its two callers are the
// difficulty menu's (sub_8317D680, sub_8317D888): the fourth portrait is locked while it answers 0.
#define GAME_HOOK_NightmareUnlocked sub_829BE430

// Imaginite chests added from the launcher (games/imaginators/imaginators/chests.cpp; games/imaginators/imaginators/docs/research.md, "The
// chest pile"). The in-game chest award, (show a popup, two floats for it): it rolls a loot with Chests_LootRoll
// (system, 236, 0, 5, 0, 0, 0), makes the chest's id with Chests_ToyId (236, 0, 0), adds the chest to the pile and
// marks it to be saved; the purchased chests' path (sub_82BC6B40) and the portal's (sub_82A3B218) do the same with
// their type and variant. The slot the player starts or continues: (options storage, slot), the setter of
// "most_recent_save_slot". A zone entered: engines/alchemy/zone_request.cpp calls ChestsZoneEntered.
#define GAME_FUNC_Chests_AwardInGame sub_82E47920
#define GAME_HOOK_Chests_LootRoll sub_829F3288
#define GAME_HOOK_Chests_ToyId sub_82D181F8
#define GAME_HOOK_Chests_SlotSet sub_829BE628
#define GAME_ZONE_ENTERED ChestsZoneEntered

// "Complete this save" (games/imaginators/imaginators/complete_save.cpp, games/imaginators/imaginators/docs/complete_save.md). A handle's object
// (r3 the handle's address). A zone save's stars (save, 3 stars, -1: the difficulty played), what a level's end calls.
// The collectible tracker system's collect (system, tracker, player, popup): the reward, the zone's stars, the save mark;
// it skips a tracker already collected. The game state's set (state, key below 286, value, mode 3: raise only), the
// write behind the emblems' counters. An emblem's claim (emblem): every reached tier, its reward, as the emblems screen.
// A game variable's int get (variable) and set (variable, value), the bool set (variable, value): the script natives'.
// The script native unlockNightmareDifficultyLevel's body. The save manager's slot write (manager, content, ...) and
// read (manager, ?, ?, content), each opening the content (an XCONTENT_DATA in the manager's table: the four slots, then
// the options) for writing or reading [V: runs of 2026-12-25 in the Academy]. A creation class made (classes, class 1 to
// 16), what a creation's first build calls. A race zone save's best time and second record, get (save, difficulty,
// player) and set (save, value, difficulty, player), as a race's end; the player in play (players)
// [V: runs of 2026-12-29].
#define GAME_FUNC_Complete_Handle sub_82494D40
#define GAME_FUNC_Complete_ZoneStars sub_82E0E958
#define GAME_FUNC_Complete_Collect sub_82A14D28
#define GAME_FUNC_Complete_GameStateSet sub_829F8EE8
#define GAME_FUNC_Complete_EmblemClaim sub_82F17740
#define GAME_FUNC_Complete_IntGet sub_82A1AA78
#define GAME_FUNC_Complete_IntSet sub_82A1AB00
#define GAME_FUNC_Complete_BoolSet sub_82A1AC68
#define GAME_FUNC_Complete_NightmareUnlock sub_829C4350
#define GAME_FUNC_Complete_ClassMade sub_829E0758
#define GAME_FUNC_Complete_RaceTimeGet sub_82E07448
#define GAME_FUNC_Complete_RaceTimeSet sub_82E074E0
#define GAME_FUNC_Complete_RaceSecondGet sub_82E075A8
#define GAME_FUNC_Complete_RaceSecondSet sub_82E07640
#define GAME_FUNC_Complete_PlayerInPlay sub_82D70B28
#define GAME_HOOK_Complete_SlotWrite sub_82F566E8
#define GAME_HOOK_Complete_SlotRead sub_82F56498
// The shared collection (engines/alchemy/shared_toys.cpp, called by complete_save.cpp in the Academy after a slot's
// read): each toy's tracker marked through Tracker_SetCollected (tracker, collected, player 2, 1), as the save's load
// (sub_82A146E8) marks them. A toy put on the portal finds its tracker with sub_82A15060 (toy_trackers.h: the plain one
// of year 5).
#define GAME_FUNC_Tracker_SetCollected sub_829EFC40
#define GAME_SHARED_TOYS 1

// The visual scripts' frame updates (games/imaginators/imaginators/script_rate.cpp, #134), each its class's update (vtable +80). An
// update node's, sub_82DFCDC8(node, f1 the frame time) (CUpdateNodeUpdater), adds the time to +0x1C; with an interval
// (+0x18) above 0 it calls the script once more than the interval has passed and keeps the rest, with -1 it calls it
// every frame; the script's update is its callback delegate (+0x10). An input listener's, sub_829032A0(listener)
// (CInputListener), reads its button or stick and calls its callbacks; the holding one at +0x24. A delegate is a list of
// (target, method) pairs (count +0xC, pairs +0x14); the target is a handle (its object at +0x14), a method's declaring
// class at +0x24, the class's name at +8. A script object's class at +0x14 lists its fields (count +0xC, list +0x14); a
// field's offset is the 16-bit word at +0x10, its name at +0x1C [V: runs of 2026-12-04 and 2026-12-05 in level_503].
#define GAME_HOOK_ScriptUpdateNode sub_82DFCDC8
#define GAME_HOOK_InputListenerUpdate sub_829032A0

// A physics body's box for the step (games/imaginators/imaginators/physics_box.cpp): (r3 the body, r4 its motion, r6 the world's
// step data: the step at +0x20, its inverse at +0x30, the substep at +0x40, its inverse at +0x50, four floats each).
// It writes the body's 16-bit box at +0x50 (bodies 0x90 apart, the transform first, the entity at +0x8C). Found by a
// write watch on a shot's body in level_500: called every step, on Havok's worker threads; given a step of 1/30 s at 60
// FPS the shot's box is as long as at 30 and its path is unchanged [V: runs of 2026-12-08].
#define GAME_HOOK_Physics_BodyBox sub_8360ADE0

// "Press Start" with the Start button's picture (engines/alchemy/prompt_text.cpp, games/imaginators/imaginators/docs/art.md,
// "Button pictures"). The string table's intern (r3 the table, *0x83884D98; r4 a C string; returns the shared copy):
// the IGZ loader's TSTR helper sub_824E3180 is Swap Force's sub_82433D90 (shape 1.00) and calls it; the intern itself
// was rewritten (shape 0.19: a refcounted header before each copy) with the same arguments and result. The font's
// character lookup: Swap Force's sub_82553E48 (shape 0.82, the same lists at +0x40 and +0x44; a missing character falls
// back to a global, not "_").
#define GAME_HOOK_String_Intern sub_82485F28
#define GAME_HOOK_Font_CharMetrics sub_826AE8E0

#include <cstdint>
#include <string_view>

// Cheats (engines/alchemy/cheats.cpp). CanDamage, the damage check of the debug god mode (its option GodMode, registered
// with 0 at start: the hook sets the byte before each check): with the byte set it zeroes a hit (amount +36) on an actor
// whose +92 has bit 0x20000 (the heroes), unless the attack's +104 byte says to ignore god mode. Its string: "Damage
// reduced when in God-Mode".
#define GAME_HOOK_GodModeDamageFilter sub_82A11758
#define GAME_ACTOR_PLAYER 0xF0
// The player stat change (stats r3, stat r4, player r5, amount f1, cap f2, mode r7: 0 add, 1 set) and its variant with
// an explicit cap: every gain and purchase. Gold is spent with a negative add: sub_82A2BF38, sub_82A36910, sub_82DF6B20 (the script native spendCoin).
#define GAME_HOOK_PlayerStatChange sub_829F9238
#define GAME_HOOK_PlayerStatChangeCapped sub_829F92D8
// The script native testSkylanderElement (entity r3, element r4, the true and false answers' bytes r5 r6, whole figure or
// one swapper half r7 r8): what an elemental gate's script asks.
// The portal's Load step (state 8 of the magic moment r3): the figure coming in (+392) with a health fraction (its virtual
// +104, sub_82D15888: the stats of its virtual +88, +24) within 5e-7 of 0 enters Dead (sub_82A51BA8).
#define GAME_HOOK_MagicMomentLoad sub_82A57208
#define GAME_MAGIC_MOMENT_HEALTH_FRACTION
#define GAME_HOOK_TestSkylanderElement sub_82DEFC28

namespace game
{
    // The shared collection (GAME_SHARED_TOYS): the collectible types, the plain tracker's year, the load's arguments.
    constexpr uint32_t CollectibleTypes = 47;
    constexpr int32_t SharedToysPlainYear = 5;
    constexpr uint32_t SetCollectedPlayer = 2, SetCollectedNotify = 1;
    constexpr uint32_t GodModeFlag = 0x837F83EC; // a byte (GAME_HOOK_GodModeDamageFilter)
    constexpr uint32_t GoldStat = 13; // the player's gold, a float among the player stats
    constexpr uint32_t XpStat = 11; // the experience (a figure's own loaded with mode 1, a pickup added with mode 0)
    constexpr uint32_t MagicMomentCharacter = 392; // GAME_HOOK_MagicMomentLoad: the figure coming in
    constexpr uint32_t CharacterStatsSlot = 88, CharacterHealthSlot = 104, StatsHealthFraction = 24;
    constexpr uint32_t GoldCap = 65000; // Infinite gold's value: the most a figure's gold field holds

    // D3D: the offsets the runtime reads, Trap Team's (Giants'), carried by the strict matches above [?].
    constexpr uint32_t DeviceVertexDeclaration = 0x2FD0;
    constexpr bool DrawIndexedBaseVertex = false; // DrawIndexedVertices: (device, primitive, start, count)
    constexpr bool ExpandTiledTargets = true;
    constexpr bool ResolveHasLevel = false; // Resolve: slice r8, color r9
    constexpr uint32_t DeviceStateShift = 0x80;
    constexpr uint32_t LanguageIndex = 0;
    constexpr uint32_t LanguageCodes = 0;
    constexpr uint32_t NglCurrentScene = 0;
    constexpr uint32_t Engine1CriticalSection =
        0x837AA970; // sigmatch 1.0 (Trap Team's and Swap Force's), via Xma1_LockAll
    constexpr uint32_t DeviceGlobal = 0;
    constexpr uint32_t UltrawideDisplayAspect = 0;
    // The scene's 1040x620, SuperChargers' (its root pass's explicit size) [?].
    constexpr uint32_t UltrawideSceneWidth = 1040, UltrawideSceneHeight = 620;
    constexpr bool UltrawideSceneKeepsArea = true;
    constexpr uint32_t UltrawideCompositeVertices = 6;
    constexpr int UltrawideCompositeSlot = 0;
    constexpr bool UltrawideCompositeVpos = false;
    constexpr uint64_t UltrawideHudVertexShader = 0; // not looked for (d3d/frame_anchor.h)
    constexpr uint32_t UltrawideHudMatrix = 0; // its position matrix: c0-c3
    constexpr uint64_t UltrawideHudFadePixelShader = 0; // 0: every HUD draw is placed
    constexpr uint64_t UltrawideBackdropPixelShader = 0; // none seen (d3d/ultrawide.h, FillsFrame)
    constexpr uint32_t UltrawideBackdropVposParams = 0;
    constexpr uint64_t UltrawideBackdropDimVertexShader = 0;
    constexpr uint32_t UltrawideBackdropDimMatrix = 0;
    constexpr uint64_t UltrawideSceneVeilVertexShader = 0; // none seen (d3d/frame_anchor.h, SceneVeilScaleX)
    // Upscaling (d3d/upscale.h): the vertex constant where the position matrix starts (Alchemy: c0-c3, row vectors, as
    // Giants'; checked by the camera vote's "[upscale] last 900 frames" line).
    constexpr int32_t UpscalePositionMatrix = 0;
    constexpr uint32_t UltrawideWorldCameraCall = 0x82BA84D4; // the return of sub_82BA8430's projection call
    constexpr uint64_t HostKernelPixelShader = 0;
    constexpr uint32_t HostKernelThreshold = 0;
    // ARKEYAN_LEVEL: the return address of the zone lookup that enters a zone; the request global (its object holds the next
    // zone's name at +44, a string object, as SuperChargers'); the first zone a new game enters after the menus.
    constexpr uint32_t ZoneEnterReturn = 0x82D82C20;
    constexpr uint32_t ZoneRequest = 0x837E7A64, ZoneRequestName = 44;
    constexpr std::string_view ZoneAfterIntro = "2016/level_508/level_508"; // the first level, its opening inside
    constexpr std::string_view ZonePrefix =
        "2016/"; // zones are 2016/<map>/<map>: 2016/hub_2016/hub_2016, 2016/level_508/level_508
    // The chest pile (games/imaginators/imaginators/chests.cpp): the collectible manager's global, its slot's tracker system at
    // +0x20, the pile's list at +0x30 (a list: count +8, items +0x14); a chest's id at +8, opened at +0x18. The Academy,
    // where the chests are added.
    constexpr uint32_t ChestManager = 0x837E8C68, ChestSystem = 0x20, ChestPile = 0x30;
    constexpr std::string_view ChestZone = "2016/hub_2016/hub_2016";
    // "Complete this save" (games/imaginators/imaginators/complete_save.cpp). The game framework (CMetaGameFramework): its game
    // state (CGameState) at +0x10, emblems (CEmblemManager) at +0x1C, collectible trackers at +0x20, players at +8,
    // creation classes at +0x2C.
    namespace complete
    {
        struct List
        {
            static constexpr uint32_t Count = 8, Items = 0x14;
        };
        constexpr uint32_t Framework = 0x837E8C68, GameState = 0x10, EmblemManager = 0x1C, Trackers = 0x20;
        constexpr uint32_t Players = 8, CreationClasses = 0x2C, ClassCount = 16;
        // The trackers by type: 12-byte entries (count, ?, items); a tracker's collected byte.
        constexpr uint32_t TrackersByType = 0xC, TrackerEntrySize = 12, TrackerEntryItems = 8, TrackerCollected = 0x2A;
        // The zone system's global, its zones (a list of handles); a zone's type (3: not a level) and save.
        constexpr uint32_t ZoneSystem = 0x837E6FF8, ZoneSystemList = 16, ZoneType = 100, ZoneTypeExcluded = 3;
        constexpr uint32_t ZoneSave = 212;
        // The zone system's zones as objects (a list), a zone's kind (1: a race), a race's difficulties.
        constexpr uint32_t ZoneSystemZones = 24, ZoneKind = 36, ZoneKindRace = 1, RaceDifficulties = 3;
        // The emblems (a list), each emblem's tiers (a list), last tier rewarded (-1: none), variables (a list of
        // handles) or game state key; a tier's targets. The classes told apart by their vtables.
        constexpr uint32_t EmblemList = 8, EmblemTiers = 0x20, EmblemLastRewardedTier = 0x14;
        constexpr uint32_t EmblemVariables = 0x1C, EmblemGameStateKey = 0x1C;
        constexpr uint32_t TierVariableTarget = 0x20, TierGameStateTarget = 0x1C, GameStateRaise = 3;
        constexpr uint32_t EmblemGameVariablesVtable = 0x821429F0, EmblemGameStateVtable = 0x82142998;
        constexpr uint32_t BoolVariableVtable = 0x8211BA10;
        // The game variables: the store at +0xB1C of the game state, its hash table at +8 (keys: their size in bytes at
        // +0x10, their array at +0x14); a key is a handle, its name's hash at +8 (complete_save.h, NameHash).
        constexpr uint32_t GameStateVariables = 0xB1C, VariableTable = 8, VariableKeysBytes = 0x10, VariableKeys = 0x14;
        constexpr uint32_t HandleNameHash = 8;
        // The save manager (a static object): the slot in play (0 to 3), each slot's content (XCONTENT_DATA, 308 bytes),
        // each slot's header record (36 bytes: credits watched +20, story completed +21; the header written from it).
        constexpr uint32_t SaveManager = 0x8381DE40, SaveSlot = 28, SlotCount = 4, SlotContents = 284;
        constexpr uint32_t ContentDataSize = 308, SaveRecords = 68, SaveRecordSize = 36;
        constexpr uint32_t RecordCreditsWatched = 20, RecordStoryCompleted = 21;
    }
}

// The portal library's signature check (games/imaginators/imaginators/docs/toybox.md, "Signature"): sub_831FD948(work, data, 96, key)
// verifies a 2016 toy's factory signature; `data` is blocks 2, 4, 34 and 62 (the signature) then blocks 0 and 1, and 0 means
// verified. Two callers: the tag check when the toy arrives (sub_831F27C0: result+8 bit 0x80000000) and the check before
// a write (sub_831F4238); without it the toy is "maybe corrupted, repair it". Found by the signature's words read in a run
// (a load watch: sub_831FC850, the hash under it), then up the calls [V].
#define GAME_HOOK_Portal_TagSignatureVerify sub_831FD948

// A created character's HUD portrait (#47, games/imaginators/imaginators/docs/research.md, "The created character's portrait"):
// sub_82A328F8 (the job's "cachedScene", "standard_renderer") draws the character into the frame, resolves it to a
// 1280x720 texture, then copies a 480x480 crop of that texture's memory into an igImage2 with sub_8268CB80 (source,
// destination: the engine's texture objects, their D3D texture at +4; r5 the rectangle), shrunk to 128x128 on the CPU
// (sub_82642188) for the HUD's material. Its only caller is sub_8268AD50, called there [V: runs of 2026-11-11].
#define GAME_HOOK_Texture_CpuCopy sub_8268CB80
// The HUD component's shrink of that 480x480 image (r4) into its 128x128 one (r3): sub_82642188(dest, source, 128, 128, 1),
// called from sub_82E480C8 (return address 0x82E486C0). igImage2 here: u16 width +52, height +54; format +64 (bits per
// pixel at its +20); memory handle +76, the pixels' address at handle +12, else +4 (sub_824A1BB8). The 128x128 image is
// 32-bit ARGB, linear, its bottom row first [V: a run of 2026-12-14].
#define GAME_HOOK_Portrait_Shrink sub_82642188
#define GAME_PORTRAIT_SHRINK_RETURN 0x82E486C0

// The XDK's resource lock (consoles/xbox360/d3d/resource_lock.cpp): (resource, ..., address, ..., flags in r8) -> the CPU address;
// with D3DLOCK_READONLY (0x10) it returns 0xC0000000 + the physical address (the cached view, `addis r25, r11, -0x4000` at
// 0x828757A4), which does not alias the allocation here. Called by the texture lock sub_828799B0 (flags 0x10 from the
// portrait's texture-to-image download, sub_8268C860) and seven other engine functions [V: run of 2026-11-11, #47].
#define GAME_HOOK_D3D_LockResource sub_828754C0

// Bink's async decode thread polls its mailbox (engines/alchemy/bink_poll.cpp): (thread, wait, out, size) -> 0 while no
// message came; its caller loops on it with no kernel call in between.
#define GAME_HOOK_BinkAsync_Poll sub_832BC430

// The job queue's help (engines/alchemy/job_wait.cpp): (job set) -> runs one queued job, or finds none (r3's low byte
// 0); a thread waiting for its jobs to end calls it in a loop with no kernel call in between (sub_8253E150).
#define GAME_HOOK_JobQueue_Help sub_8253D678
