// Spyro's Adventure: the guest functions the runtime hooks and the guest data it reads. Names are those of
// docs/giants/ssa_hooks.json. A hook exists in a build only if its GAME_HOOK_<name> macro is defined here
// (runtime/game_hooks.h); a game that lacks the macro has no such hook.
#pragma once

#include <cstdint>

// zlib (consoles/xbox360/inflate.cpp)
#define GAME_HOOK_inflateInit2_ sub_825F2298
#define GAME_HOOK_inflate sub_825F24F8
#define GAME_HOOK_inflateEnd sub_825F3B80

// Language (games/spyros-adventure/ssa/language.cpp)
#define GAME_HOOK_Audio_SetLanguage sub_82864B90
#define GAME_HOOK_Movie_VoiceTrack sub_827F4400

// NGL engine and heap (games/spyros-adventure/lux/patches.cpp)
#define GAME_HOOK_Ngl_SceneTraversal sub_82631098
#define GAME_HOOK_Ngl_ListSubmit sub_822895E0
#define GAME_HOOK_Heap_Free sub_828A25F8
// A particle Action's scalar deleting destructor (r3 the Action, vtable 0x820BA99C), and the frame hand-off it waits
// for (games/spyros-adventure/lux/patches.cpp): nglListSend queues the frame, the ListSendModule job draws it.
#define GAME_HOOK_Ngl_ListSend sub_829075F8
#define GAME_HOOK_Ngl_ListSendModule sub_826320C8
#define GAME_HOOK_Particle_ActionDelete sub_82261138

// XMA (consoles/xbox360/kernel/xma.cpp)
#define GAME_HOOK_Xma1_Init sub_82503F40
#define GAME_HOOK_Xma2_Init sub_82616A80
#define GAME_HOOK_Xma1_VoiceClear sub_82503FA0
#define GAME_HOOK_Xma1_VoiceKick sub_82504938
#define GAME_HOOK_Xma2_VoiceClear sub_82616B50
#define GAME_HOOK_Xma2_VoiceLock sub_82616D10
#define GAME_HOOK_Xma2_VoiceKick sub_82616EF8
#define GAME_HOOK_Xma1_LockAll sub_825047C8

// Portal (consoles/xbox360/kernel/portal.cpp)
#define GAME_HOOK_Portal_Log sub_826434D8

// D3D (consoles/xbox360/d3d/*.cpp)
#define GAME_HOOK_D3DDevice_BeginCommandBuffer sub_822A6BC8
#define GAME_HOOK_D3DDevice_EndCommandBuffer sub_822A6FB8
#define GAME_HOOK_D3DDevice_RunCommandBuffer sub_822A73D8
#define GAME_HOOK_D3DDevice_NextRingSegment sub_822A2D78
#define GAME_HOOK_D3DDevice_CreateVertexShader sub_82290508
#define GAME_HOOK_D3DDevice_CreatePixelShader sub_82290160
#define GAME_HOOK_D3DDevice_KickOff sub_822A3BB0
#define GAME_HOOK_D3DDevice_BlockOnFence sub_822A3CB8
#define GAME_HOOK_D3DDevice_InsertCallback sub_822A3DB0
#define GAME_HOOK_D3DDevice_DrawVertices sub_8229AD58
#define GAME_HOOK_D3DDevice_DrawIndexedVertices sub_8229B170
#define GAME_HOOK_D3DDevice_BeginVertices sub_8229A850
#define GAME_HOOK_D3DDevice_Resolve sub_822A1560
#define GAME_HOOK_D3DDevice_ClearF_Worker sub_822ADDE0
#define GAME_HOOK_D3DDevice_Swap sub_822A95C0
#define GAME_HOOK_LightTile_ClassifyJob sub_821404D8

// Ultrawide (games/spyros-adventure/lux/ultrawide.cpp, games/spyros-adventure/ssa/adapter.cpp)
#define GAME_HOOK_Ultrawide_CameraAspect sub_827F56A0
#define GAME_HOOK_Ultrawide_CreateTexture sub_829611D8
#define GAME_HOOK_Ultrawide_TextureHeader sub_823B38E0
#define GAME_HOOK_Ultrawide_LightManagerSetup sub_828924B8

// Bink (consoles/xbox360/d3d/bink_display.cpp, games/spyros-adventure/lux/movie.cpp)
#define GAME_HOOK_BinkDoFrame sub_829EDCF8
#define GAME_HOOK_Movie_Update sub_82852D90

// Text (games/spyros-adventure/ssa/stick_text.cpp): Text_Lookup(r3 the output string handle, r4 the text database, r5 the CRC-32 key)
// finds the raw UTF-8 text in three maps (db+32, db+16 the level's, db+0 the language's global text), then
// Text_Compile(r3 the raw text) copies it, expands $NAME$ and compiles the &ICON(...) markup (sub_82860798). Found from
// the "MissingText: %08x" string by hand.
#define GAME_HOOK_Text_Lookup sub_82861060
#define GAME_HOOK_Text_Compile sub_82860FC8

// Menus (games/spyros-adventure/ssa/menu_hook.cpp): the UI copies the pads' buttons into its manager, once a frame (r3 the manager).
#define GAME_HOOK_Ui_ReadPads sub_82677DE0

// Spoken lines (games/spyros-adventure/lux/dialogue_skip.cpp): lux::UITextDialog's update (r3 the box), lux::CinemaTrigger's update
// (r3 the cinematic, f1 its time step: 0 while it waits) and its end. Found from the voice events posted with markers
// during level_027's cinematic, and the classes' RTTI names.
#define GAME_HOOK_TextDialog_Update sub_826C1930
#define GAME_HOOK_Cinematic_Update sub_827C79A0
#define GAME_HOOK_Cinematic_End sub_827C3338

// Level end, test-only (games/spyros-adventure/lux/level_complete.cpp): lux::LevelTrigger's field load (r3 the trigger, after the
// original: nextLevel at +68, levelComplete at +72, mode at +76) and its firing (r3 the trigger: completion in the save,
// the results, the switch to nextLevel). Found from the class's RTTI name, its vtable (slots 10 and 6) and the fields'
// CRC-32 keys.
#define GAME_HOOK_LevelTrigger_Load sub_8220B5E0
#define GAME_FUNC_LevelTrigger_Fire sub_8220B7F0
// The story chain (ARKEYAN_LEVEL_CHAIN): the level manager (returned in r3) and its switch to a level (r3 the manager,
// r4 the level's CRC-32, r5 1), as LevelTrigger_Fire switches to nextLevel.
#define GAME_FUNC_LevelManager_Get sub_82808C60
#define GAME_FUNC_LevelManager_Switch sub_82808620
// The 100% save (games/spyros-adventure/lux/complete_save.cpp): the save's progress (returned in r3) and its record of a level's end
// (r3 the progress, r4 the level's CRC-32, r5 1 for a Heroic Challenge won), which LevelTrigger_Fire calls unless the
// trigger's mode is 2; the record ends by asking the save manager to save. The save manager writes and reads a slot
// (r3 the manager, r4 a request whose first word is the slot, 0 to 3) by opening "Skylanders - Slot <n>".
#define GAME_FUNC_Progress_Get sub_827663A0
#define GAME_FUNC_Progress_RecordLevel sub_8276D9E0
#define GAME_HOOK_SaveSlot_Write sub_828538E8
#define GAME_HOOK_SaveSlot_Read sub_828539F8
// Its finds (docs/engines/lux/complete_save.md, "The finds"): a property table (a level's record, or the progress's
// tallies at +8) is a sorted tree; Property_Make (out r3, table r4, hash r5, 1 r6, 0 r7, 0 r8) adds a key as the
// pickup does, Value_Set (value r3, {type 1, integer} r4) writes it. Progress_Rewards (progress r3, kind r4: 1
// legendary treasures, 2 soul gems, 3 hats, 4 story scrolls) gives what the tallies have earned, as a pickup asks it.
#define GAME_FUNC_Property_Make sub_82955770
#define GAME_FUNC_Value_Set sub_8220CAA8
#define GAME_FUNC_Progress_Rewards sub_8276B788
// Property_Commit (table r3, key r4; 0: every key but a level's totals): copies the values into the save manager's
// registry, which is what the slot holds; a value only written in the table is lost at the next load.
#define GAME_FUNC_Property_Commit sub_829561D8
// Progress_ReadChallenges (progress r3): sets each Heroic Challenge's "unlocked" from the tallies' mask, as a load does.
#define GAME_FUNC_Progress_ReadChallenges sub_827641D8
// "Gotta buy them all" (games/spyros-adventure/ssa/upgrades_achievement.cpp). Upgrade_Buy (character reference r3, upgrade r4 -> 0 when
// bought) awards it when the upgrade word is 0x1FF or 0x2FF. Progress_FigureArrived (progress r3, character reference
// r4): a figure's data read, once per arrival. Progress_Owns (progress r3, character reference r4 -> bool): the figure
// belongs to the save. Achievements_Get (-> the achievements), Achievements_Award (achievements r3, id r4).
#define GAME_HOOK_Upgrade_Buy sub_8274B040
#define GAME_HOOK_Progress_FigureArrived sub_8276DFD8
#define GAME_FUNC_Progress_Owns sub_8276D0D0
#define GAME_FUNC_Achievements_Get sub_8264B298
#define GAME_FUNC_Achievements_Award sub_8264B300

// Guest data
// Cheats (games/spyros-adventure/lux/cheats.cpp).
// A Character's hit handler (character r3, hit r4), reached from the delegate its constructor sub_82828AB90 builds: it
// returns before any reaction when CharacterFlags has CharacterInvulnerable (PlayerInvincibleTrigger, sub_827902A8, sets
// it on players 0 and 1). Character_IsPlayer (character r3 -> bool): its controller at +396 is a player's.
#define GAME_HOOK_Character_OnHit sub_82829498
#define GAME_FUNC_Character_IsPlayer sub_82206618
// Property::Subtract (handle r3, amount r4): the upgrade purchase (sub_8274B040) and the 1P/2P gold transfer
// (sub_82687DA0) take gold through it; AddGold (sub_8275A440) adds to GoldProperty, capped at 65000.
#define GAME_HOOK_Property_Subtract sub_82955438
#define GAME_HOOK_Character_AddGold sub_8275A440 // GAME_FUNC_Character_AddGold, for Infinite gold
// AddXp (holder r3, amount r4, flag r5): Loot_Collect (a pickup) and sub_82706C00 call it.
#define GAME_HOOK_Character_AddXp sub_8275A550 // GAME_FUNC_Character_AddXp, for the XP and gold multiplier
// SpyroElementalGate's update (gate r3, dt f1): opens when the gate's element equals ElementTable[player's element]
// for player 0 or 1.
#define GAME_HOOK_ElementalGate_Update sub_82754D20
// The chapter select's refresh asks StoryFlag_Get (progress r3, hash r4 -> bool) for each chapter's "Level_NNN" CRC-32;
// Continue (sub_826BE078) and the hub ask it too.
#define GAME_HOOK_ChapterSelect_Refresh sub_8268D9A8
#define GAME_HOOK_StoryFlag_Get sub_827640B0
// A level's stats for the chapter select and the loading screen (games/spyros-adventure/ssa/area_total.cpp; progress r3, level's CRC-32
// r4 -> stats), read from the level's record. Progress_FindRecord (out r3: record, reference; progress r4, level r5).
#define GAME_HOOK_Progress_LevelStats sub_827650D0
#define GAME_FUNC_Progress_FindRecord sub_82764D68
// Players 3 and 4 (games/spyros-adventure/ssa/extra_players.cpp, docs/engines/lux/players.md). Portal_Frame (portal manager r3): each
// frame's portal update and arrival. Portal_ExtraFigure (portal object r3 -> figure id): a figure on the portal that no
// player holds, 0 when none. Pad_Locks: sets the pad records' lock bytes (game::PadLocks).
#define GAME_HOOK_Portal_Frame sub_827EB1D8
// Revive (games/spyros-adventure/ssa/extra_players.cpp). Portal_Arrival (portal manager r3): a figure's arrival steps; one hides the
// character (Character_Hide, character r3) and then says "needs to rest" when its health is 0. Portal_RestFigure (the
// portal manager's +12 list r3, figure key r4): a figure that must rest until the next level.
#define GAME_HOOK_Portal_Arrival sub_827E5078
#define GAME_HOOK_Character_Hide sub_82822738
#define GAME_HOOK_Portal_RestFigure sub_82212530
#define GAME_HOOK_Portal_ExtraFigure sub_82645278
#define GAME_HOOK_Pad_Locks sub_827F6218
// Pad_Swap (record r3, record r4, force r5). Portal_FigurePlaced (portal manager r3, place r4, figure r5): the portal
// object's report of a figure placed on a place (0 or 1: the player at +40 + 4 * place; 2: the magic item), queued with
// the key of the slot the place holds. Portal_FigureRemoved (portal manager r3, place r4, figure r5, its key r6: a
// pointer to 4 bytes): the report of one taken off.
// Character_OfPlayer (out r3: character, reference; player r4); Ref_Release (reference r3).
#define GAME_FUNC_Pad_Swap sub_82854808
#define GAME_FUNC_Portal_FigurePlaced sub_827E2768
#define GAME_FUNC_Portal_FigureRemoved sub_827E24E8
#define GAME_FUNC_Character_OfPlayer sub_82821220
#define GAME_FUNC_Ref_Release sub_821395F0
// Players 3 and 4, the rest (games/spyros-adventure/ssa/extra_players.cpp, docs/engines/lux/players.md): hooks.
#define GAME_HOOK_Ui_LoadScene sub_82684878 // manager r3, slot r4 -> scene: builds a UI scene slot from the UI file
#define GAME_HOOK_Hud_PanelUpdate                                                                                      \
    sub_826D2070 // UIHUDMenu r3, slot r4, dt f1, widgets r6-r10 and stack: one player panel
#define GAME_HOOK_Hud_Update sub_826D4788 // UIHUDMenu r3, dt f1
#define GAME_HOOK_Hud_GoldTaken sub_826BBBE0 // UIHUDMenu r3: refreshes the gold numbers and plays the coin animations
#define GAME_HOOK_Character_OfPlayer sub_82821220
#define GAME_HOOK_Render_ShaderNode                                                                                    \
    sub_8285C540 // node r3: a mesh section drawn (+12 the draw's object, +24 its material)
#define GAME_HOOK_Render_BindTextures sub_8285F488 // a pass's texture records r3, the draw's object r4
#define GAME_HOOK_Rings_Make sub_827F15F8 // the players' rings made at level setup
#define GAME_HOOK_Rings_Place sub_827F0540 // the players' rings placed each frame
#define GAME_HOOK_Rings_Destroy sub_827EBB38 // the players' rings destroyed
#define GAME_HOOK_FigureData_Update sub_8275D370 // a character's data handler r3: finishes a load, saves
#define GAME_HOOK_FigureData_ArrivalLoad sub_8275CD28 // handler r3: the reload when a figure arrives
#define GAME_HOOK_FigureData_Load sub_8275CA80 // handler r3
#define GAME_HOOK_FigureData_Reset sub_8275BEC8 // handler r3
#define GAME_HOOK_Toy_Header sub_82645800 // portal object r3, place r4: the slot's header
#define GAME_HOOK_Toy_Data sub_826456D8 // portal object r3, place r4: the slot's 112 bytes of figure data
#define GAME_HOOK_Toy_QueueWrite sub_82649D58 // portal object r3, place r4
#define GAME_HOOK_Toy_QueueReset sub_82649F30 // portal object r3, place r4
#define GAME_HOOK_FigureTable_SetName                                                                                  \
    sub_827F2758 // table r3, player r4: the nickname copied into the player's 32-byte block
#define GAME_HOOK_ActionTrigger_Update sub_8278AFD0 // trigger r3, dt f1: talk, cannons
#define GAME_HOOK_Item_PlayerInReach sub_8272FD38 // item r3 -> player 0 or 1, -1: keys, bombs
#define GAME_HOOK_Present_Message sub_828D4330 // present r3, message r4
#define GAME_HOOK_Present_Update sub_828D3800 // present r3
#define GAME_HOOK_Pad_Poll sub_828989E0 // the four pads polled
#define GAME_HOOK_Loot_Collect sub_8273B3D8 // pickup r3: a coin, food or experience taken
#define GAME_HOOK_Coop_Update sub_827EF120 // dt f1: the co-op teleport points, and the pull of Players 1 and 2
#define GAME_HOOK_Coop_Link sub_827EEA08 // PlayerCentroid component r3: the line between Players 1 and 2, and its fade
// A trapped hero put back (games/spyros-adventure/ssa/trapped_hero.cpp).
#define GAME_HOOK_Physics_Step sub_8283FF28 // dt f1: one step of every body, once a frame
#define GAME_FUNC_Body_SetVelocity sub_82146E08 // body r3, velocity r4 (x, y, z)
// And the functions they call.
#define GAME_FUNC_Entity_RenderInstance sub_82138BA8 // out r3 (instance, reference), entity r4
#define GAME_FUNC_Tree_Next sub_82139480 // node r3, 1 r4 -> the next node
#define GAME_FUNC_Entity_Position sub_8214D680 // out r3, entity r4
#define GAME_FUNC_Entity_UpdateTransform sub_8214F568 // entity r3, -1 r4
#define GAME_FUNC_Entity_SetHidden sub_8214F718 // entity r3, hidden r4
#define GAME_FUNC_Entity_SetVisible sub_8214F798 // entity r3, visible r4
#define GAME_FUNC_Entity_Destroy sub_8215AD18 // entity r3
#define GAME_FUNC_Game_Get sub_82204058 // -> the game object (+4 bit 0: paused)
#define GAME_FUNC_FigureModels_Get sub_8220FBF0 // -> the figure models (+17124 + 32 * slot: a slot's model list)
#define GAME_FUNC_Entity_SetState sub_82205E20 // entity r3, state hash r4, 0 r5, 1 r6
#define GAME_FUNC_Entity_Character sub_822047F8 // out r3 (character, reference), entity r4
#define GAME_FUNC_Transform_Default sub_822072A8 // out r3, scratch r4
#define GAME_FUNC_Property_Value sub_8220C988 // value r3 -> int
#define GAME_FUNC_Handle_Assign sub_8222C388 // handle r3, object r4
#define GAME_FUNC_Ref_Get sub_82234318 // out r3 (object, reference), handle r4
#define GAME_FUNC_Handle_Get sub_8223B830 // out r3 (object, reference), handle r4
#define GAME_FUNC_Character_DistanceTo sub_82240100 // character r3, point r4 -> f1
#define GAME_FUNC_Map_Find sub_82255020 // out r3, map r4, key pointer r5
#define GAME_FUNC_Ui_FindWidget sub_82678120 // scene r3, key r4 -> widget
#define GAME_FUNC_Ui_FindGroup sub_82678188 // scene r3, key r4 -> group
#define GAME_FUNC_Ui_FormatText sub_82679EC8 // text r3, format r4, value r5
#define GAME_FUNC_Ui_ShowGroup sub_8267D6E0 // group r3, shown r4
#define GAME_FUNC_Ui_PlayAnimation sub_8267E1A0 // group r3, hash r4 -> 1 when found
#define GAME_FUNC_Ui_WidgetUpdate sub_826810A0 // widget r3, dt f1
#define GAME_FUNC_Character_AddGold sub_8275A440 // holder r3, amount r4, flag r5
#define GAME_FUNC_Character_AddXp sub_8275A550 // holder r3, amount r4, flag r5
#define GAME_FUNC_Character_Input sub_8281F378 // character r3 -> its pad record
#define GAME_FUNC_Character_SetHealth sub_82826C20 // character r3, health f1
#define GAME_FUNC_LevelManager_Busy sub_828084C0 // level manager r3 -> true in a cinematic
#define GAME_FUNC_Render_View sub_82856AA8 // -> the render object (+1108 the view)
#define GAME_FUNC_Library_Instantiate sub_82878078 // out r3, library r4, name CRC r5, transform r6
#define GAME_FUNC_Crc_OfString sub_82898750 // string r3, 0 r4 -> CRC
#define GAME_FUNC_Property_Find sub_82954D28 // out r3, table r4, hash r5

namespace game
{
    constexpr uint32_t CharacterFlags = 424, CharacterInvulnerable = 0x10; // GAME_HOOK_Character_OnHit
    constexpr uint32_t GoldProperty = 0x47A91D51; // the gold property's hash (AddGold); XP is 0xAF511216
    constexpr uint32_t GoldCap = 65000; // AddGold's cap
    constexpr uint32_t AreaTotalProperty = 0xD20ED98B; // a level record's number of areas (Progress_FindRecord)
    constexpr uint32_t ProgressTallies = 8; // the progress's table of the story and the tallies of finds
    constexpr uint32_t ProgressSeen = 24; // the progress's table of the Skylanders seen (the Collection's Skylanders)
    // The progress's Heroic Challenges, a list (sentinel at +200, first node at +204, next at +4): index +8, level
    // CRC-32 +12, its Skylander +16, unlocked +65 (Progress_ReadChallenges).
    constexpr uint32_t ProgressChallenges = 200, ChallengeIndex = 8, ChallengeUnlocked = 65;
    constexpr uint32_t LevelStatsFlags =
        108; // Progress_LevelStats: Chapter Select's bits (8 story, 0x100 dare, 0x4000 finds)
    constexpr uint32_t GateElement = 40; // a SpyroElementalGate's element CRC
    constexpr uint32_t ElementTable = 0x82AA5A38, ElementCount = 10; // the element CRCs, by a character's element

    // The level manager: the current level's CRC-32 at LevelCurrent, the one asked for at LevelRequested (sub_82808620).
    // lux::LevelTrigger's vtable.
    constexpr uint32_t LevelManager = 0x82CA3700, LevelCurrent = 12, LevelRequested = 16;
    constexpr uint32_t LevelTriggerVtable = 0x820AAB20;
    // Spoken lines (games/spyros-adventure/lux/dialogue_skip.cpp). The pads' state: four records of PadStride bytes from PadButtons
    // (the buttons pressed this frame), each connected when bit 0 of the word PadConnected bytes before is set. The mask
    // of the button that skips cutscenes (B) is at SkipMask. The game is paused while the word at PausedFlag or
    // the one at MenuState is not 0 (the conditions the cinematic's own skip checks).
    constexpr uint32_t PadButtons = 0x82BC8DE8 + 148, PadStride = 252, PadConnected = 140, PadCount = 4;
    constexpr uint32_t SkipMask = 0x82C4DAA8 + 244;
    constexpr uint32_t PausedFlag = 0x82C569B0 + 56, MenuState = 0x82C58EE0 + 172;
    // Two copies of one object that sub_828F3C18 and sub_828578E8 make every frame (sub_8215A890) from a stack object
    // sub_829025D0 fills only in part: one word of each is whatever the stack held there, different from one run to the
    // next (two runs of one x86-64 build differ there from frame 21, and nowhere else).
    constexpr uint32_t UninitialisedCopyA = 0x82C5C5DC, UninitialisedCopyB = 0x82C8022C;
    // The hero's controls are locked while the word at ControlLocks (one bit per reason: 0x10000 the level script's
    // game_lock_control, 0x100000 a text box that freezes the hero) or the byte at ControlLockCount is not 0.
    constexpr uint32_t ControlLocks = 0x82CA3700 + 80, ControlLockCount = 0x82CA3700 + 116;
    // D3D device fields from the vertex declaration on sit this many bytes later than in SSA's XDK (d3d/device.h).
    constexpr uint32_t DeviceVertexDeclaration = 0x2F58; // the current vertex declaration on the device
    // D3DDevice_DrawIndexedVertices takes a base vertex (r5) before the start index and count.
    constexpr bool DrawIndexedBaseVertex = true;
    // Render targets of a predicated-tiling pass cover all the tiles (d3d/render.cpp TargetFor). SSA renders without.
    constexpr bool ExpandTiledTargets = false;
    // D3DDevice_Resolve takes a destination level (r8) before the slice and the clear color.
    constexpr bool ResolveHasLevel = true;
    constexpr uint32_t DeviceStateShift = 0;
    constexpr uint32_t LanguageIndex = 0x82AA7048;
    constexpr uint32_t LanguageCodes = 0x82AA5EBC;
    constexpr uint32_t NglCurrentScene = 0x82BB4F4C; // scene list nglListSend handed to ListSendModule
    constexpr uint32_t Engine1CriticalSection = 0x82A3CC30;
    constexpr uint32_t UltrawideDisplayAspect = 0x82BB45EC; // float: the video mode's width over its height
    constexpr uint32_t UltrawideSceneHeaderReturn = 0x82929FCC; // sub_82929EE8's call of the texture header setup
    // Ultrawide (d3d/ultrawide.h): the 3D scene's 16:9 size, and the pass that copies it into the frame (the composite):
    // one non-indexed triangle whose pixel constant c0 (VposParams) maps 1280 pixels to the scene, from any texture slot.
    constexpr uint32_t UltrawideSceneWidth = 1120, UltrawideSceneHeight = 704;
    constexpr bool UltrawideSceneKeepsArea = false; // d3d/ultrawide.h
    constexpr uint32_t UltrawideCompositeVertices = 3;
    constexpr int UltrawideCompositeSlot = -1;
    constexpr bool UltrawideCompositeVpos = true;
    constexpr uint64_t UltrawideHudVertexShader = 0; // not looked for (d3d/frame_anchor.h)
    constexpr uint32_t UltrawideHudMatrix = 0; // its position matrix: c0-c3
    constexpr uint64_t UltrawideHudFadePixelShader = 0; // 0: every HUD draw is placed
    // The pause menu's backdrop: a 3D sheet that shows the paused scene (d3d/ultrawide.h, FillsFrame).
    constexpr uint64_t UltrawideBackdropPixelShader = 0x0185D30A5599D079ull;
    constexpr uint32_t UltrawideBackdropVposParams = 12; // its pixel constant VposParams
    // Its dimming: a quad of the HUD's vertex shader over the whole frame, position matrix in c8-c11 (mLocalToScreen).
    constexpr uint64_t UltrawideBackdropDimVertexShader = 0xCDEA3CD041CF5CFAull;
    constexpr uint32_t UltrawideBackdropDimMatrix = 8;
    constexpr uint64_t UltrawideSceneVeilVertexShader = 0; // none seen (d3d/frame_anchor.h, SceneVeilScaleX)
    // Upscaling (d3d/upscale.h): the vertex constant where the position matrix starts: c0-c3, row vectors (Lux), checked
    // by the camera vote agreeing in 900 of 900 frames of level_008.
    constexpr int32_t UpscalePositionMatrix = 0;
    // The post pass whose constants and fetch offsets give its kernel in guest pixels: at scale N, in host pixels.
    constexpr uint64_t HostKernelPixelShader = 0; // no such pass
    // Where the pass keeps its contrast threshold in the pixel constants (a float index; the minimum follows): the edge smoothing setting.
    constexpr uint32_t HostKernelThreshold = 0; // no known FXAA pass
    // "Gotta buy them all" (games/spyros-adventure/ssa/upgrades_achievement.cpp): the upgrade property's hash (games/spyros-adventure/ssa/upgrades.h), and
    // the byte of the achievements the game reads before each award.
    constexpr uint32_t UpgradesProperty = 0xE6DB5005, AchievementsReady = 40;
    constexpr uint32_t DeviceGlobal = 0x82BB4F94; // holds the device pointer
    // Players 3 and 4 (games/spyros-adventure/ssa/extra_players.cpp). The portal manager (+52 state, +56 mode: 0 in play, +60 the
    // arrival's step, +36 and +188 Player 2's figure key and id), the figure table (+0 Player 1's figure, +4 Player
    // 2's, +8 the players' bits 2 and 4, +12 a 48-byte place per player, +157 a 32-byte block per player), the copies
    // of the pad records the pad poll makes for unlocked records (44 bytes each, buttons at +0), a lock byte per pad
    // record, the portal object (four slots of 88 bytes from +4: a pointer to the slot's state at +0, 1 or 3 while a figure is there;
    // +5032, +5036 and +5040 the slots places 0, 1 and 2 hold; +5060 a word per slot, 32 when it can be reported). A
    // slot's state is one of the sixteen records, one per slot of the portal, from PortalReports.
    constexpr uint32_t PortalManager = 0x82C569B0, FigureTable = 0x82C58DB0, PadCopies = 0x82BB6050, PadCopyStride = 44,
                       PadLocks = 0x82B80828, PortalObject = 0x82C5E980, PortalReports = 0x82C4EFB4,
                       PortalReportSize = 1060;
}
