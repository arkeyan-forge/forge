// Skylanders: Swap Force: the guest functions the runtime hooks and the guest data it reads. Same names as
// games/ssa/addresses.h and games/giants/addresses.h. It starts empty: no hook exists in a Swap Force build until its
// line is added here, e.g.
//     #define GAME_HOOK_D3DDevice_DrawVertices sub_XXXXXXXX
// A data global is a constexpr in namespace game, 0 while the address is not known. Never reuse another game's address:
// every one is re-found in Swap Force's own binary (docs/porting/day1.md).
#pragma once

// D3D (runtime/d3d/*.cpp): XDK D3D9 2.0.21250 (not LTCG), found with tools/xmatch.py against Giants (`.:giants`) and SSA
// (games/swapforce/docs/boot.md, "Direct3D"). As in Giants: no command buffers, no Create*Shader (the shader Init
// functions instead), no BeginVertices (it exists, sub_82F64CF8, shape 1.00 against SSA's, but only D3D's own Swap
// helper sub_82F5C4B0 calls it).
#define GAME_HOOK_D3DDevice_NextRingSegment sub_82F58760 // same code as Giants' sub_823D0DB8 (asm side by side)
#define GAME_HOOK_D3DDevice_KickOff sub_82F59840 // call graph from VdInitializeRingBuffer's caller (SSA symbols)
#define GAME_HOOK_D3DDevice_BlockOnFence                                                                               \
    sub_82F58460 // call graph (SSA symbols); takes one more argument (r7) than Giants'
#define GAME_HOOK_D3DDevice_InsertCallback sub_82F58EF0 // shape 1.00 against Giants', same callees
#define GAME_HOOK_D3DDevice_DrawVertices sub_82F651B8 // mapped callees, same size 0x418
#define GAME_HOOK_D3DDevice_DrawIndexedVertices                                                                        \
    sub_82F655D0 // same size 0x478; base vertex back in r5 (VGT_INDX_OFFSET)
#define GAME_HOOK_D3DDevice_Resolve                                                                                    \
    sub_82F64AB0 // the public Resolve: SSA's arguments, forwarded to the worker sub_82F63958
#define GAME_HOOK_D3DDevice_ClearF_Worker sub_82F626B0 // shape 1.00 against Giants' and SSA's, same size 0x680
#define GAME_HOOK_D3DDevice_Swap sub_82F5D018 // only caller of VdSwap
#define GAME_HOOK_D3DVertexShader_Init sub_82F527F8 // identical to Giants' sub_823DC7E8
#define GAME_HOOK_D3DPixelShader_Init sub_82F51A10 // identical to Giants' sub_823DC5F0

// XMA (runtime/kernel/xma.cpp): the same two engines as SSA and Giants (shape similarity 1.00 each). Unlike Giants, engine
// 2 has its own init again (sub_82F9FA20 reads 0x7FEA1800 like engine 1's; called from the voice set-up sub_8268B9F0,
// Giants' sub_823561C0).
#define GAME_HOOK_Xma1_Init sub_82FAB058
#define GAME_HOOK_Xma2_Init sub_82F9FA20
#define GAME_HOOK_Xma1_VoiceClear sub_82FAB0B8
#define GAME_HOOK_Xma1_VoiceKick sub_82FABA50
#define GAME_HOOK_Xma2_VoiceClear sub_82F9FAF0
#define GAME_HOOK_Xma2_VoiceLock sub_82F9FCF0
#define GAME_HOOK_Xma2_VoiceKick sub_82F9FED8
#define GAME_HOOK_Xma1_LockAll sub_82FAB8E0

// LZMA (engines/alchemy/lzma.cpp): the LZMA SDK's LzmaDec_DecodeReal (9.x), the inner loop of every archive chunk's
// decode, found by its constants (kTopValue lis 256, the literal table at probs + 3692 bytes, kMatchSpecLenStart 274);
// the same code, byte for byte in its asm, in Giants and Swap Force.
#define GAME_HOOK_LzmaDec_DecodeReal sub_82476EF8

// Bink 2 (runtime/d3d/bink_display.cpp): BinkOpen calls the header reader sub_83081CE8 (shape 1.00 against Giants');
// BinkClose sets HBINK+76, then frees (0.94 against Giants', the same first 30 instructions).
#define GAME_HOOK_BinkOpen sub_83083260
#define GAME_HOOK_BinkClose sub_83084128

// ARKEYAN_LEVEL (engines/alchemy/zone.cpp): the zone list's lookup by name, (list, const char* name) -> index or -1; it
// hashes the name (sub_8295FE60) and looks it up (sub_82461980). Found from the level loader sub_829EC0F0, which reads
// the zone's archives (the "generated/maps/%s_characters" format) after this lookup.
#define GAME_HOOK_Zone_IndexByName sub_829EA688

// The save tasks (games/swapforce/save_tasks.cpp): the storage object's poll, (storage) -> busy; it finishes a task once
// its worker thread set the done flag (game::SaveTaskDone). Its start, sub_829CF218, clears that flag after starting
// the thread, so a worker that ends first loses it (the stop at the save slots).
#define GAME_HOOK_SaveTask_Poll sub_829CF1C0

// The render thread's wait for its last swap (games/swapforce/swap_wait.cpp): (device, out) -> out[2] = swaps not shown
// yet; its only caller, the scene's end sub_82515D68, spins on it before D3DDevice_Swap.
#define GAME_HOOK_SwapWait_Status sub_82F5CB30

// Bink's async decode thread polls its mailbox (engines/alchemy/bink_poll.cpp): (thread, wait, out, size) -> 0 while no
// message came; its caller sub_830845E0 loops on it with no kernel call in between.
#define GAME_HOOK_BinkAsync_Poll sub_8309EA98

// The out-of-memory handler (games/swapforce/out_of_memory.cpp): the pointer at 0x83403E9C that a memory pool's allocate
// (sub_82472370 and its three siblings) calls when it has no room, with (pool, 0, bytes asked, the pool's allocation count,
// 1, -1 x 4) on the stack. The title installs this one: it clears to green (0xFF009900) and presents for ever, the
// green picture of forge issue #84; the pool's lock stays held, so the main thread stops too.
#define GAME_HOOK_OutOfMemory sub_82B15F58

// Nightmare difficulty (engines/alchemy/nightmare.cpp): (storage) -> whether the save's "nightmare_difficulty_unlocked"
// property is 1 (a script variable of the slot that the story's end sets through tryUnlockNightmareDifficultyLevel). Its one
// caller, the difficulty menu's availability check sub_82C12BC0 (difficulty index >= 3 asks it), shows the padlock and "Beat
// the game to unlock Nightmare difficulty." while it answers 0.
#define GAME_HOOK_NightmareUnlocked sub_829CC788

// The jump component's stuck-falling check (games/swapforce/fall_check.cpp): (component) -> void, called every frame; it
// compares the squared distance moved since the last frame (the position at +144..+152 against the object's) with
// (the config's threshold at +92 x the float at +104 of the component)^2. Found by its reflection names and read in the
// recompiled code; the same address as the other Swap Force port's note, checked here.
#define GAME_HOOK_FallCheck sub_82A4A828

// The collectible manager's attract step (games/swapforce/collect_catch.cpp): (manager; f1 the time step) -> void, called
// every frame by the manager's update sub_82985708 after the pickup scan sub_82985420. For each attracted pickup it moves
// it `speed x dt` toward its player, adds the template's acceleration x dt to its speed and collects it (sub_82980EA8) when
// what is left is within the template's collect radius. Found from the reflection field names of CCollectible and
// CCollectibleData (their offset tables, read by the class registration sub_8242DD40) and the step read in the recompiled
// code.
#define GAME_HOOK_CollectAttract sub_829816E8

// Havok Behavior's look-at modifier, its modify step (games/swapforce/look_at.cpp): (modifier, context, output; f1 the
// time step) -> void, called every frame for each character whose behaviour graph turns its head toward a target. It moves
// the look-at weight (+192) toward 1 (on) or 0 (off) by a fixed share per call, the on gain (+132) or the off gain (+136),
// whatever the time step. Found from the class's RTTI and reflection (newTargetGain +128, onGain +132, offGain +136,
// lookAtWeight +192), its constructor sub_82EEE090 and the blend `w += (target - w) * gain` read in the recompiled code.
#define GAME_HOOK_LookAtModify sub_82F0E3B8

// Languages (games/swapforce/language.cpp, boot.md "Text and voice language"): Language_Get is the title's one reader of the
// console language, XGetLanguage mapped to an IG_CORE_LANGUAGE value (6 English, 8 French), returned in r3; Language_SoundPak
// opens one sound package of a sound set ("<set>_<abbreviation>.pak", the abbreviation from that same value); Movie_Open
// starts a movie (r3: the movie; its description at +32, the language's Bink track id at +56 of the description), calling
// BinkSetSoundTrack sub_8307EC40 then BinkOpen. Found by hand (the strings "%s/%s_%s.pak", "LocalizationData.xmlb" and the
// call graph); Giants' counterparts are not in the same place (tools/xmatch.py shape: 0.55 for Movie_Open, none for the rest).
#define GAME_HOOK_Language_Get sub_823EFC68
#define GAME_HOOK_Language_SoundPak sub_825F5B48
#define GAME_HOOK_Movie_Open sub_825A71D0

// The string table's intern (engines/alchemy/prompt_text.cpp, art.md "Button pictures"): r3 the table (*0x83403DB0), r4
// a C string; returns the shared copy, looked up by content (sub_823EBFF0) or allocated and copied (sub_823EC3B8,
// memcpy). Every string of the IGZ files (the TSTR records, sub_82433D90) and of the igx text goes through it. Found
// from the IGZ loader's TSTR case (sub_82459898) by hand.
#define GAME_HOOK_String_Intern sub_823EC0D8
// A font's character lookup (engines/alchemy/prompt_text.cpp): r3 the igBitmapFont, r4 a u16* character code, r5 a u8*
// set to 1 when the character is in the alternate list (drawn from the font's "button" image); returns the
// igCharMetrics or 0. A binary search of the main list (+0x40), then the alternate one (+0x44); nothing cached. Found
// from the CPU text renderer (sub_82557560, sub_82557A48) by hand.
#define GAME_HOOK_Font_CharMetrics sub_82553E48

// Ultrawide and the full-resolution scene (games/swapforce/ultrawide.cpp, docs/runtime/gpu/ultrawide.md "Swap Force"): a
// render-target pass computes its size in sub_8258EBE8 (an explicit size, its parent's or the display's, times its scales);
// the scene's chain starts at a pass with an explicit 1040x620 (81 % of 1280x720) and its children, half, quarter and the
// reductions, read their parent's; the world camera's set-up (sub_82B992A8) reads the
// display's aspect from its viewport object (+8: 16:9). The full-screen composite and the HUD are drawn by cameras that
// read the same aspect and need 16:9, so only the world camera gets the window's. Giants' Ultrawide_* hooks are not in this
// engine version (shape similarity under 0.2); these were found with a store watch (docs/porting/debugging.md).
#define GAME_HOOK_Ultrawide_ScenePass sub_8258EBE8
#define GAME_HOOK_Ultrawide_WorldCamera sub_82B992A8
// The scene at full resolution (game::Adapter::fullScene): sub_825138F8 splits a set of targets into tiles when they need
// more than the console's 2048 EDRAM tiles (10 MB; the 1280x720 G-buffer does): the hook keeps them in one piece.
// sub_82516EB8 counts a surface's EDRAM tiles; the scene's EDRAM plan (sub_82593870, which calls it) gets the original
// size's count, so every pass keeps the console's EDRAM base (games/swapforce/docs/boot.md, "The scene at full resolution").
#define GAME_HOOK_Scene_Tiles sub_825138F8
#define GAME_HOOK_Scene_SurfaceTiles sub_82516EB8
// The final composite (the scene into the frame) is an indexed quad here (6 indices), not Giants' 4 vertices.
#define GAME_ULTRAWIDE_COMPOSITE_INDEXED

// Cheats (engines/alchemy/cheats.cpp). The damage filter of the debug god mode: the only reader of GodModeFlag (no code
// writes it); with the flag set it zeroes a hit (amount +36) on an actor with flag bit 27 (the heroes) unless the damage
// says _ignoreGodMode. Its string: "Damage reduced when in God-Mode".
#define GAME_HOOK_GodModeDamageFilter sub_82975BD0
// The player stat change (stats, stat r4, player r5, amount f1, cap f2, mode r7: 0 add, 1 set, 2 max, 3 min,
// sub_8298AD10): every gain and purchase. The upgrade purchase native (sub_829DF260) reads GoldStat, then adds -cost.
#define GAME_HOOK_PlayerStatChange sub_8299DEA8

#include <cstdint>
#include <string_view>

namespace game
{
    constexpr uint32_t GodModeFlag = 0x8320825D; // a byte, 0 in the image (GAME_HOOK_GodModeDamageFilter)
    constexpr uint32_t GoldStat = 13; // loaded from the figure's gold (sub_82A9F050, mode 1), beside XP (stat 11)

    // D3D: XDK 2.0.21250 (D3D9). The device layout is Giants' (XDK 21076): every offset the runtime reads was checked in
    // Swap Force's own setters and draws (games/swapforce/docs/boot.md, "Direct3D").
    constexpr uint32_t DeviceVertexDeclaration = 0x2FD0; // SetVertexDeclaration sub_82F51E68: stw r4,0x2FD0(r3)
    constexpr bool DrawIndexedBaseVertex = true; // (device, primitive, base vertex, start, count), as SSA
    constexpr bool ExpandTiledTargets = true;
    constexpr bool ResolveHasLevel = true; // the public Resolve has SSA's (.., level, slice, color) again
    constexpr uint32_t DeviceStateShift = 0x80;
    constexpr uint32_t LanguageIndex = 0;
    constexpr uint32_t LanguageCodes = 0;
    constexpr uint32_t NglCurrentScene = 0;
    constexpr uint32_t Engine1CriticalSection = 0x831106E4; // Xma1_LockAll enters it first
    constexpr uint32_t DeviceGlobal = 0;
    constexpr uint32_t UltrawideDisplayAspect = 0;
    constexpr uint32_t UltrawideSceneWidth = 1040, UltrawideSceneHeight = 620;
    constexpr bool UltrawideSceneKeepsArea = true;
    constexpr uint32_t UltrawideCompositeVertices = 6;
    constexpr int UltrawideCompositeSlot = 0;
    constexpr bool UltrawideCompositeVpos = false;
    constexpr uint64_t UltrawideHudVertexShader = 0xDF3C5215E245B5A9ull; // JuiceStandard (the UI; d3d/frame_anchor.h)
    constexpr uint32_t UltrawideHudMatrix = 1; // its position matrix: c1-c4 (c0.x turns the vertex colour on)
    // Only its plain-colour quads over the whole frame (fades, flashes) are widened; its pictures stay centred.
    constexpr uint64_t UltrawideHudFadePixelShader = 0x5706B1968D6427E5ull;
    constexpr uint64_t UltrawideBackdropPixelShader = 0; // none seen (d3d/ultrawide.h, FillsFrame)
    constexpr uint32_t UltrawideBackdropVposParams = 0;
    constexpr uint64_t UltrawideBackdropDimVertexShader = 0;
    constexpr uint32_t UltrawideBackdropDimMatrix = 0;
    constexpr uint64_t UltrawideSceneVeilVertexShader = 0; // none seen (d3d/frame_anchor.h, SceneVeilScaleX)
    // Upscaling (d3d/upscale.h): the vertex constant where the position matrix starts: c0-c3, row vectors (Alchemy, as
    // Giants'; the camera vote's "[upscale] last 900 frames" line checks it).
    constexpr int32_t UpscalePositionMatrix = 0;
    // The post pass whose constants and fetch offsets give its kernel in guest pixels: at scale N, in host pixels.
    constexpr uint64_t HostKernelPixelShader = 0x123B15C5DE8896D4ull; // FXAA 3.11 (games/swapforce/docs/shaders.md)
    // Where the pass keeps its contrast threshold in the pixel constants (a float index; the minimum follows): the edge smoothing setting.
    constexpr uint32_t HostKernelThreshold =
        12; // FXAA 3.11's threshold (c3) and minimum (c4), after c2 (sharpness): games/swapforce/docs/shaders.md
    constexpr std::string_view FirstZone =
        "tutorial\\tutorial_a\\tutorial_a"; // a new game's first zone (ARKEYAN_LEVEL)
    // The engine's name table (sub_8294EA00 turns a name handle into its string, sub_82954BA0 returns the table, sub_82954080
    // clears it): a u32 generation, 32768 u32 string offsets, at +0x20004 the u32 end of the strings, at +0x20008 the
    // strings, packed and NUL-terminated. A new game's first zone is the table's last string when it is looked up, so
    // ARKEYAN_LEVEL can write a longer zone name there and move the end (engines/alchemy/zone.cpp).
    constexpr uint32_t NameTable = 0x831379A8;
    // The game mode (ARKEYAN_LEVEL in a survival arena, engines/alchemy/zone.cpp). The game object is a function-local
    // static (sub_829B05A8 returns it, built before the title); it holds the mode at +1184 (sub_82989648 reads it;
    // SetGameMode sub_829A8928 stores it and tells the mode's systems) and the next zone's mode at +1188 (sub_82989658
    // stores it). Entering a zone (sub_829C6220) keeps the mode at +1180 and calls SetGameMode with the next one.
    // Logged from the menus [V]: Story Mode 1, Arena Modes > Solo Survival 64 (sub_82BDE3E8, from the menu item).
    // A survival arena's objective (sub_82A621F8, the component's start) builds its rules object at +28 only in modes 4,
    // 32, 64, 128 and 256; in Story Mode it stays null and the arena faults at its first wave (sub_82A5D168 reads it).
    constexpr uint32_t GameInstance = 0x83209B18;
    constexpr uint32_t GameModeOffset = 1184, NextGameModeOffset = 1188, GameModeSoloSurvival = 64;
    constexpr std::string_view SurvivalZones = "multiplayer\\survival\\"; // the survival arenas' zone names
    // The save tasks ("SL_LOAD_SLOTS", "SL_SAVE_OPTIONS", ...: sub_829CC7F0 names the thread by task): the storage object
    // has its busy byte at +185 and its igThread at +188 (that thread's "running" byte at +16, set before the thread is
    // resumed and cleared by the thread's trampoline sub_823F3B70 after the worker returns); every worker sets the done
    // byte as its last store (sub_829CAA90 ...).
    constexpr uint32_t FallCheckScaleOffset =
        104; // the float multiplying the stuck-falling threshold in a jump component
    // The attract step's pickups (collect_catch.cpp): the manager's list at +24 (count +8, items +20); a CCollectible's
    // template at +16, its attract target (a handle, 0 when not attracted) at +88 and its current speed at +92; a
    // CCollectibleData's collect radius at +20.
    constexpr uint32_t CollectAttractListOffset = 24, CollectListCountOffset = 8, CollectListItemsOffset = 20;
    constexpr uint32_t PickupDataOffset = 16, PickupAttractTargetOffset = 88, PickupAttractSpeedOffset = 92;
    constexpr uint32_t PickupCollectRadiusOffset = 20;
    constexpr uint32_t LookAtOnGainOffset = 132, LookAtOffGainOffset = 136; // hkbLookAtModifier's per-call gains
    constexpr uint32_t SaveTaskDone = 0x8320ABC1;
    constexpr uint32_t SaveTaskBusyOffset = 185, SaveTaskThreadOffset = 188, ThreadRunningOffset = 16;
    // The D3D device's swap counts (games/swapforce/swap_wait.cpp): issued (D3DDevice_Swap) and shown (the vertical
    // blank callback sub_82F5C128, at a pending swap's blank).
    constexpr uint32_t SwapsIssuedOffset = 16968, SwapsShownOffset = 16976;
    // The out-of-memory report (games/swapforce/out_of_memory.cpp): the block pools of this class (the 247 MB physical
    // pool 10 among them) allocate first fit from a list of free blocks at +664, a vector (count +8, data +20) of
    // {address, bytes} (its allocate sub_8246EA48).
    constexpr uint32_t BlockPoolClass = 0x8229F520, BlockPoolFreeListOffset = 664;
}

// Players 3 and 4 (games/swapforce/extra_players.cpp, games/swapforce/docs/players.md).
// The game: two players (sys = 0x83209B18: hero handles +0x94/+0x98, character name words +8/+0xC, the hero's player
// at hero +0x408), a character manager with two players' slots (sub_82B150C8: masks +0x1AC hero, +0x1AD/+0x1AE swapper
// half subs, buffers +0x1B4..+0x1D8), a ref count per character name (sub_8299C2E0 +0xC), the portal's character
// entries (CPortalStatus +0xC, owner at entry +0x14, units at +0x14: whole 2, half 1).
#define GAME_HOOK_Players_Poll sub_8251FCC8 // the controller manager's poll, once a frame on the game thread
#define GAME_HOOK_Players_Pad sub_82B06CC0 // (manager, player): the player's controller record, players 0..1
#define GAME_HOOK_Players_HeroesOf sub_829A0F48 // (sys, list out, player): the player's hero handles, -1: all
// A figure's update (toy r3, once a frame): its player at +0x618; the part that loads the figure's stats into the
// player's counters and asks for its saves (state +0x78) runs for players 0..1 only (Players_ToyUpdate replays it).
#define GAME_HOOK_Players_ToyUpdate sub_82AA67B0
// A stat change of a player (stat r3, player r4, through the game state's listeners): the player's figure (the lookup
// sub_82A97020) is marked changed and, for players 0..1 only, asked to save (+0x611).
// The magic moment's figure check (mm, states 7, 9, 10): a lifted figure (sub_82A91118 for its player +328) asks for
// it again; in states 9 and 10 it then reads its hero's +728 unchecked.
#define GAME_HOOK_Players_MagicMomentLift sub_829BF6E8
#define GAME_HOOK_Players_ToyChangedA sub_82A970C0
#define GAME_HOOK_Players_ToyChangedB sub_82A97158
#define GAME_HOOK_Players_ToyChangedC sub_82A971F0
// The pickups' attract step (GAME_HOOK_CollectAttract) gives the experience it took in to every living hero of
// Players_AllHeroes' list, Player 1's first, through the stat change (stats, stat r4, player r5, amount f1, cap f2,
// mode r7) at 0x829819C0, stat 11.
#define GAME_HOOK_Players_CameraCentre sub_82A023F0 // (out, heroes[2], average, count): the camera's aim
#define GAME_HOOK_Players_StatGet sub_8298D410 // (stats, stat, player): a counter
// (sys, i): player i's hero (0 or 1), by the handle the players' system keeps at +0x94 + 4 * i
#define GAME_HOOK_Players_HeroAt sub_82992938
// (component): an interaction component listens to the events of players 0 and 1's heroes (their held buttons and
// stick, Players_HeroAt); run by the game when the players' heroes change
#define GAME_HOOK_Players_InteractListen sub_82A0BB58
// The players' control locks, a count per player for players 0 and 1 (the players' system +1156 + 4 * player); player
// 2 means every player. A script's SetControlsEnabled and the levers' and cranks' components pass a hero's own number
// (hero +0x408), a cutscene a constant 2. ControlsEnabled is what a hero's move reads (its +0x408) before it takes the
// stick.
#define GAME_HOOK_Players_ControlsOn sub_8298C068 // (sys, player): one lock fewer
#define GAME_HOOK_Players_ControlsOff sub_829BB638 // (sys, player, stop): one lock more
#define GAME_HOOK_Players_ControlsEnabled sub_82989500 // (sys, player): no lock left (its byte at sys +1164 + player)
#define GAME_HOOK_Players_StatGetInt sub_8298D2E8 // (stats, stat, player): a whole-number one (12: the level)
#define GAME_HOOK_Players_StatAdd sub_829A2AB0
// A pickup's effect (sub_82985028, the collector r26, the heroes r8: Players_AllHeroes' list) gives gold to every living
// hero of the list through this stat change with a cap (the same arguments), at 0x82985264, stat 13, and heals each
// (hero r3, amount f1) at 0x82985168.
#define GAME_HOOK_Players_StatAddCapped sub_829A2B20
// The collectible manager's pickup scan (manager): each pickup goes to the nearest hero of Players_AllHeroes' list
// within its reach (two entries), through the pickup's effect (manager, pickup, hero r5, list r6, index r7, heroes r8).
#define GAME_HOOK_Players_PickupScan sub_82985420
#define GAME_HOOK_Players_PickupEffect sub_82985028
#define GAME_HOOK_Players_Heal sub_8296D8F0
#define GAME_HOOK_Players_AllHeroes                                                                                    \
    sub_829927E8 // (sys, list out, player or -1): Players 1 and 2's hero objects, 2 entries
// An interaction component (a character to talk to, a lever) keeps a flag per player at +0x51, two bytes, set by the
// range check and read by the others with Players_AllHeroes' list.
#define GAME_HOOK_Players_InteractRange sub_82A1A9D0 // (component, f1 radius, f2 margin): a player in range? sets +0x51
#define GAME_HOOK_Players_InteractCan sub_82A0EA78 // (component): may a player in range use it?
#define GAME_HOOK_Players_InteractPress sub_82A0EB48 // (component): a player in range pressed the key? +0x28 = player
// (component): does a hero of Players 1 and 2 hold the component's button (input +0x45C, +12, held bits at +12)? An
// interaction held or mashed (a chest) goes on while one does.
#define GAME_HOOK_Players_InteractHeld sub_82A154C8
#define GAME_HOOK_Players_StoreHandle sub_82992880 // (sys, &handle, slot): sys +0x94 + 4 * slot, -1 the first free
// Calls of the portal screen (CMagicMoment) that pass its player on (extra_players.cpp's ScreenCode).
#define GAME_HOOK_Screen_Call1 sub_829A10C0 // (sys, player, ...)
#define GAME_HOOK_Screen_Call2 sub_829A35C0 // (mm, player)
#define GAME_HOOK_Screen_Call3 sub_829B8370 // (sys, player, ...)
#define GAME_HOOK_Screen_Call4 sub_829B9AF8 // (mm, player)
#define GAME_HOOK_Screen_Call5 sub_829BEF58 // (mm, player)
#define GAME_HOOK_Screen_Call6 sub_82A20E48 // (hud, player)
#define GAME_HOOK_Screen_Call7 sub_82A90E80 // (portal, player)
#define GAME_HOOK_Screen_Call8 sub_82A90EF0 // (portal, player)
#define GAME_HOOK_Screen_Call9 sub_82A95410 // (portal, player)
#define GAME_HOOK_Screen_Call10 sub_82A95558 // (portal, player)
#define GAME_HOOK_Screen_Call11 sub_829B94D0 // (mm, player)
#define GAME_HOOK_Screen_Call12 sub_82A90F80 // (portal, ..., r6 player)
#define GAME_HOOK_Screen_Call13 sub_82B07780 // (manager, player)
#define GAME_HOOK_Screen_Join sub_8298A218 // join manager vfunc 0x18: (manager, player, controller), players 0..1
#define GAME_HOOK_Screen_Unjoin sub_8298A348 // join manager vfunc 0x1C: (manager, player)
#define GAME_HOOK_Screen_PlayerLabel sub_82B07BE8 // (out string, manager, player): "Player 1" or "Player 2"
#define GAME_HOOK_Screen_Text sub_82BE4BA0 // (..., r7 player)
#define GAME_HOOK_Players_HeroOf sub_829B6A88 // (sys, player): the player's hero object
#define GAME_HOOK_Players_SetCharacter sub_829BB940 // (sys, name, player, r6, r7): players 0..1; "" drops the hero
#define GAME_HOOK_Players_LevelStart sub_829B9F48 // spawns players 1 and 2 (sub_8297CBD8, then sub_829B6D88)
#define GAME_HOOK_Players_Name sub_829A1010 // (sys, player): the player's character name word, players 0..1
#define GAME_HOOK_Players_IsPlayersCharacter sub_82999C10 // (sys, name): a player's character (or its half)?
#define GAME_HOOK_Players_ResourceReset sub_82BD2958 // (sub_828570B8(), player): per-player reset in the drop
#define GAME_HOOK_Players_TagAdd sub_82AA5608 // (portal status, tag): a whole tag makes an entry
#define GAME_HOOK_Players_HalfPair sub_82A9EBB8 // pairs swapper halves while the entry list holds fewer than 2
#define GAME_HOOK_Players_TagRemove sub_82AA3E88 // (portal status, tag): a figure lifted
#define GAME_HOOK_Players_ToyRoom sub_82A91118 // (portal status): units recounted
#define GAME_HOOK_Players_ToyCount sub_82A8AA60 // (portal status, allowed): characters over the limit
#define GAME_HOOK_Players_HeapOfId sub_823E0B48 // (id): a character heap
#define GAME_HOOK_Players_HeapById sub_82B163A8 // r5: a heap id
#define GAME_HOOK_Players_ActorHeap sub_82B0D368 // r4: a heap id
#define GAME_HOOK_Players_TableInsert sub_827D2B20 // the name map's insert (r5: &id); also its re-inserts
#define GAME_HOOK_Players_CharacterId sub_82B18A60 // (manager, name, half): its id, 0x65 when not registered
#define GAME_HOOK_Players_RegisterHero sub_82B166F8 // (manager, name)
#define GAME_HOOK_Players_RegisterHalf sub_82B16988 // (manager, name, half)
#define GAME_HOOK_Players_ReleaseHero sub_82B18AF0 // (manager, name)
#define GAME_HOOK_Players_ReleaseHalf sub_82B18C20 // (manager, name, half)
#define GAME_HOOK_Players_HalfUnload sub_82AA1390 // (?, id, name, ?): unloads ids 0x46..0x49 only
#define GAME_HOOK_Players_HeroHeapCheck sub_82B0AB40 // r3: an id checked by range
#define GAME_HOOK_Players_HeroHeapCheck2 sub_82A8CF20 // r3: an id checked by range
// (pool): the heap id of a memory pool; the player tests below check it against the players' heaps (0x42..0x4B)
#define GAME_HOOK_Players_HeapIdOfPool sub_82B0CF70
// (system): shows the players' rings, in co-op only when heroes 0 and 1 look alike or flag 0x40 of +1124 asks
#define GAME_HOOK_Players_Rings sub_829B7158
// (system, hero, used[4]): a hero's ring, Player 2's (Player2RingEffect) for player 1, Player 1's for any other
#define GAME_HOOK_Players_RingOf sub_82992D20
#define GAME_HOOK_Players_FindAsset sub_82B18998 // (?, key "<heap id>:<name>")
#define GAME_HOOK_Players_PoolSizes sub_82B0AA30 // sets the memory pools' sizes (MP_SOUND, the main pool...)
// (this, bytes): the physical pool (pool 10, 247 MB) the game makes at boot, from XPhysicalAlloc(bytes, write-combined)
#define GAME_HOOK_Players_PhysicalPool sub_82426790
#define GAME_HOOK_Players_MakeHeap sub_82B0E408 // (desc {id, bytes, ...}): makes and names a heap (0x43: MP_HERO1)
// (registry, group, heap id): releases the spawn pools of a group's names made in that heap; the hero's drop
// (Players_SetCharacter, its return PoolDropInDrop) releases its spawnables' made in its player's hero heap
#define GAME_HOOK_Players_PoolDrop sub_8295D690
#define GAME_HOOK_Players_HeroHeap sub_82B0D330 // (player): the player's hero heap id, 0x42 or 0x43
// (?, player r4, ?, &hat r6): a hat to put on a player's hero, kept at the hats' +36 + 4 * player (players 0..1) until
// the hats' step puts it on (sub_829C22E0, through Players_HatWear)
#define GAME_HOOK_Players_HatPending sub_829A3630
// (hats): a free hat heap (MP_HERO_HAT_0 or _1, 0x4A 0x4B), by the heaps of the two players' hat records (+16, +28)
#define GAME_HOOK_Players_HatHeap sub_8298D6A0
// (stats, stat, player, ...): sets a per-player stat; stat 10, the hat worn, tells the hats step (Players_HatPending)
#define GAME_HOOK_Players_StatSet sub_8299DB48
// (player): the portal screen keeps the player's figure as required while a scene shows it (a swap zone's challenge):
// a record per player at +268, 20 bytes apart, for players 0 and 1, and a count at +384.
#define GAME_HOOK_Players_RequireToy sub_829AA220
#define GAME_HOOK_Players_UnrequireToy sub_829A3C18 // (player): the same record let go
#define GAME_HOOK_Players_StatSet2 sub_829A2A48 // (stats, stat, player, ...): the same, through the stat's own record
#define GAME_HOOK_Players_PadOfSeat sub_82B068C8 // (seats, seat): the controller of seat 0 or 1, else -1
#define GAME_HOOK_Players_MenuSeat sub_82BCD1E0 // (code): the seat a menu's controller code (1-4: a pad + 1) stands for
#define GAME_HOOK_Players_MenuPad sub_82BCD2D8 // (code): the pad a menu's controller code stands for
#define GAME_HOOK_Players_PadOfMenuSeat sub_82B06900 // (seats): the controller of the seat at +0x28, 0 or 1, else -1
#define GAME_HOOK_Players_HudElement sub_8266D388 // (igJuicePlaceable): runs its behaviour (+0xA4) for the frame
// (igJuicePlaceable, event): hands a UI event to the placeable and its children, at once, for every open project. A
// player HUD's level text redraws on its show message, its player first set from the project's seat when not 0 or 1.
#define GAME_HOOK_Players_HudEvent sub_8266D308
// (manager, event): sends a UI event to the open projects. A hit hero sends a player HUD shake (sub_828454D8, its player
// at +8) from game::HudShakeSend; the HUD of that player shakes.
#define GAME_HOOK_Players_JuiceSend sub_82BCF4F8
// Script natives on a hero (the script's arguments at +12: the hero, then a flag): free (1) or lock (0) its controls
// (sub_82715BE8), make it invulnerable (1) or not (sub_829B52F8). A script for every player runs them on Players 1 and 2
// (its own natives for their heroes, sub_8278CFB0 and sub_8278D040) in turn: a treasure chest locks them while it opens.
// (): the current player's hero (the players' current player +40, 0 or 1), for the script native sub_82917310; a chest
// opened by a player takes that hero as its opener, whose mash it counts
#define GAME_HOOK_Players_ScriptPlayerHero sub_82ABF9C0
#define GAME_HOOK_Players_ScriptControls sub_82716378
#define GAME_HOOK_Players_ScriptSafe sub_82886808
namespace game
{
    constexpr uint32_t PlayersSystem = 0x83209B18;
    constexpr uint32_t ScriptArgObject = 0x824B7B18, ScriptArgBool = 0x824B7B28; // a script argument as these
    constexpr uint32_t HeroControls = 0x82715BE8, HeroSafe = 0x829B52F8; // (hero, flag): as the natives above
    // A hero's component of a kind (hero, *kind): its respawn component's kind is at RespawnKind, respawning while its
    // +28 is set. A fallen hero's respawn (sub_829B0998): Respawn (component, RespawnFall, 0).
    constexpr uint32_t HeroComponent = 0x8298FA10, RespawnKind = 0x83132F58, Respawn = 0x82A4A5D0;
    constexpr uint32_t RespawnFall = 3;
    // A type made on first use (slot, class) and the is-a test (object, type); the XP change event's slot and class (its
    // player at +8, read by the XP bar's handler sub_82C24D90).
    constexpr uint32_t TypeOf = 0x82431A08, IsA = 0x824316D8;
    constexpr uint32_t XpEventTypeSlot = 0x83130C04, XpEventClass = 0x82844110;
    constexpr uint32_t PoolDropInDrop = 0x829BBC7C; // lr of Players_PoolDrop in the hero's drop
    constexpr uint32_t HudShakeSend = 0x82976378; // lr of the hit hero's HUD shake send (sub_82976258)
    constexpr uint32_t PlayersSeatPads = 0x832B1CC0; // seat 0's pad, seat 1's pad, then each pad's seat (-1: none)
    constexpr uint32_t PlayersGameState = 0x83132108; // *(+16): the stats; *(stats +16): per-player blocks [4]
    constexpr uint32_t PlayersHeroBufferSize = 0x830E7C14; // the hero slot's buffer size
    // Return addresses of the player tests on a heap id (Players_HeapIdOfPool).
    inline constexpr uint32_t PlayersHeapTestReturns[] = {
        0x829973F0, // a component only players' heroes get
        0x82A1CC38, // a hero's behaviour handlers: _playerOnly ones (ground detection, take-hit logic) need a player
        0x82C4CF3C, // a native the game's scripts call
    };
    constexpr uint32_t PoolMainBytes = 0x831258B0; // the pool every heap comes from, 170 MB
    constexpr uint32_t PlayersHalfBufferSizes = 0x832B2D38; // two pairs of half buffer sizes (B 0/1, A 0/1)
    constexpr uint32_t PlayersEmptyName = 0x822340F8; // ""
    constexpr uint32_t PlayersMagicMoment = 0x83131BE0; // state +0x20 (0: idle)
    constexpr uint32_t PlayersCharacterIdOf = 0x82B18A60; // Players_CharacterId
    constexpr uint32_t OrbsAward = 0x829819C4, ExperienceStat = 11; // the attract step's stat change
    constexpr uint32_t PickupGold = 0x82985268, PickupHeal = 0x8298516C; // a pickup's per-hero gold and healing
    constexpr uint32_t ToyOfStat = 0x82A97020; // (portal, stat, player): the player's figure
    constexpr uint32_t ToyLoadStats = 0x82A9F050, ToyLoadMore = 0x82AA3F10, ToyLoadRest = 0x82A9F6A0,
                       ToySave = 0x82AA56C8; // (toy): the steps of GAME_HOOK_Players_ToyUpdate's player part
    constexpr uint32_t GameText = 0x82968640; // (): the localized text table (+0x44 "Player %d")
    constexpr uint32_t TextFormat = 0x82574228; // (small string, format, ...): printf
    constexpr uint32_t StringAssign = 0x82433F70; // (string, text)
    constexpr uint32_t TextFree = 0x823E73A0; // (small string)
    constexpr uint32_t HeroInState = 0x8298B288; // (hero, state): the camera leaves out a hero in state 13
    constexpr uint32_t ScreenUnjoin = 0x829C8AE0; // (mm): the portal screen's "Unjoin Game"
    constexpr uint32_t ScreenUnjoinPress = 0x82C01158; // lr of Players_MenuSeat: who pressed the screen's Unjoin
    constexpr uint32_t PlayersMagicMomentAsk = 0x829B8970; // (mm, reason, player): opens the portal screen
    constexpr uint32_t PlayersHeroOf = 0x829B6A88; // (sys, player): the player's hero object
    constexpr uint32_t PlayersHats = 0x827E1070; // (): the hats: a record of 12 bytes per player at +8, players 0..1
    constexpr uint32_t PlayersHatWear = 0x829BD580; // (hats, player, hat): puts it on the player's hero; 0: done
    constexpr uint32_t PlayersPortal = 0x82955C78; // (): the portal's status, whose entries Screen_Call7 looks up
    constexpr uint32_t PlayersPortalEntry = 0x82A90E80; // (portal, player): the player's figure entry, 0 if none
    constexpr uint32_t PlayersAllHeroes = 0x829927E8; // GAME_HOOK_Players_AllHeroes, called back
    // (hero, shown): the spawn leaves a hero hidden (0); the portal screen's end and the level's start show theirs (1).
    constexpr uint32_t PlayersShowHero = 0x829612B8;
    constexpr uint32_t PlayersSetCharacterFn = 0x829BB940; // Players_SetCharacter
    // The Juice projects (igJuiceProject: +8 its root igJuicePlaceable, +0x20 the controllers it takes, a bit each;
    // a placeable: +0x14 its project, +0x30 its position x, y on the 1280x720 canvas, +0xA0 its alpha).
    constexpr uint32_t PlaceableHidden = 0x20, PlaceableDirty = 0x80; // a placeable's +8 bits (_hidden, _dirty)
    constexpr uint32_t GuiManager = 0x828570B8; // (): the GUI manager, the projects' owner
    constexpr uint32_t GuiOpen = 0x82BD0618; // (manager, name, params, layer): the project opened, 0 if none
    constexpr uint32_t GuiOpenTop = 0x82BD2160; // (manager, name, params): the same on the manager's own layer
    constexpr uint32_t GuiClose = 0x82BD1F80; // (manager, 0, 0, project)
    constexpr uint32_t HandleSet = 0x82433A80; // (&handle, object): a handle to the object, cleared when it goes
    constexpr uint32_t HandleResolve = 0x82429878; // (&handle): its object, for a handle with flags 0x03000000
    constexpr uint32_t Player1HudName = 0x82155D2C, Player2HudName = 0x82155D10, JoinName = 0x82112328;
    // The player HUD's behaviours (CJuiceBehaviorPlayerHud*: element icon, gold, health bar, health text, level text,
    // nickname, portrait, portrait and elements, resurrection icons, experience bar, Turbo zone, Turbo icon), by their
    // vtables: each keeps its player at +8.
    constexpr uint32_t JoinBehavior = 0x8206B65C; // CJuiceBehaviorJoinGame's vtable: the "(A) JOIN" prompt
    constexpr uint32_t JuiceAnimate =
        0x82BEE1E0; // (behaviour, animation, placeable, loop): plays one of its animations
    constexpr uint32_t HudPlayerBehaviors[] = { 0x8207993C, 0x8207AB0C, 0x820799D4, 0x82079A6C, 0x82079B04, 0x82079B9C,
        0x8207AF64, 0x82079C34, 0x8207B0A4, 0x8207B6D4, 0x8207B454, 0x82079D14 };
    constexpr uint32_t PlayersRefs = 0x8299C2E0;
    constexpr uint32_t PlayersRefUp = 0x8297CBD8; // (refs, name, 0x65): loads and registers the character
    constexpr uint32_t PlayersSpawn = 0x829B6D88; // (sys, name, slot, player, pos, rot)
    constexpr uint32_t PlayersActivate = 0x82A755D0; // (hero + 0x10): set-character's step after a spawn
    constexpr uint32_t PlayersPlaced = 0x82A83278; // (hero + 0x10, 0): after the hero's placement (vtable +0x7C)
    constexpr uint32_t PlayersClaim = 0x82A73BD0; // (entry, player): the entry's owner
    constexpr uint32_t PlayersStringAssign = 0x828A2618; // (word, char*): interns a string
    constexpr uint32_t PlayersListPush = 0x824368D0; // (list, item): takes a reference
    constexpr uint32_t PlayersHeapManager = 0x829684E8, PlayersHeapFree = 0x8295CBF0, PlayersUnload = 0x8296C3C0;
    constexpr uint32_t PlayersTransitionDrop = 0x829C5DF0; // lr of the level change's drop of each player
    constexpr uint32_t PlayersInsertHero = 0x82B168F0,
                       PlayersInsertHalf = 0x82B16A9C; // lr of the registrations' inserts
}
