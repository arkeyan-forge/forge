// Spyro's Adventure: the guest functions the runtime hooks and the guest data it reads. Names are those of
// docs/giants/ssa_hooks.json. A hook exists in a build only if its GAME_HOOK_<name> macro is defined here
// (runtime/game_hooks.h); a game that lacks the macro has no such hook.
#pragma once

#include <cstdint>

// zlib (runtime/inflate.cpp)
#define GAME_HOOK_inflateInit2_ sub_825F2298
#define GAME_HOOK_inflate sub_825F24F8
#define GAME_HOOK_inflateEnd sub_825F3B80

// Language (games/ssa/language.cpp)
#define GAME_HOOK_Audio_SetLanguage sub_82864B90
#define GAME_HOOK_Movie_VoiceTrack sub_827F4400

// NGL engine and heap (engines/lux/patches.cpp)
#define GAME_HOOK_Ngl_SceneTraversal sub_82631098
#define GAME_HOOK_Ngl_ListSubmit sub_822895E0
#define GAME_HOOK_Heap_Free sub_828A25F8
// A particle Action's scalar deleting destructor (r3 the Action, vtable 0x820BA99C), and the frame hand-off it waits
// for (engines/lux/patches.cpp): nglListSend queues the frame, the ListSendModule job draws it.
#define GAME_HOOK_Ngl_ListSend sub_829075F8
#define GAME_HOOK_Ngl_ListSendModule sub_826320C8
#define GAME_HOOK_Particle_ActionDelete sub_82261138

// XMA (runtime/kernel/xma.cpp)
#define GAME_HOOK_Xma1_Init sub_82503F40
#define GAME_HOOK_Xma2_Init sub_82616A80
#define GAME_HOOK_Xma1_VoiceClear sub_82503FA0
#define GAME_HOOK_Xma1_VoiceKick sub_82504938
#define GAME_HOOK_Xma2_VoiceClear sub_82616B50
#define GAME_HOOK_Xma2_VoiceLock sub_82616D10
#define GAME_HOOK_Xma2_VoiceKick sub_82616EF8
#define GAME_HOOK_Xma1_LockAll sub_825047C8

// Portal (runtime/kernel/portal.cpp)
#define GAME_HOOK_Portal_Log sub_826434D8

// D3D (runtime/d3d/*.cpp)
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

// Ultrawide (engines/lux/ultrawide.cpp, games/ssa/adapter.cpp)
#define GAME_HOOK_Ultrawide_CameraAspect sub_827F56A0
#define GAME_HOOK_Ultrawide_CreateTexture sub_829611D8
#define GAME_HOOK_Ultrawide_TextureHeader sub_823B38E0
#define GAME_HOOK_Ultrawide_LightManagerSetup sub_828924B8

// Bink (runtime/d3d/bink_display.cpp, engines/lux/movie.cpp)
#define GAME_HOOK_BinkDoFrame sub_829EDCF8
#define GAME_HOOK_Movie_Update sub_82852D90

// Text (games/ssa/stick_text.cpp): Text_Lookup(r3 the output string handle, r4 the text database, r5 the CRC-32 key)
// finds the raw UTF-8 text in three maps (db+32, db+16 the level's, db+0 the language's global text), then
// Text_Compile(r3 the raw text) copies it, expands $NAME$ and compiles the &ICON(...) markup (sub_82860798). Found from
// the "MissingText: %08x" string by hand.
#define GAME_HOOK_Text_Lookup sub_82861060
#define GAME_HOOK_Text_Compile sub_82860FC8

// Menus (games/ssa/menu_hook.cpp): the UI copies the pads' buttons into its manager, once a frame (r3 the manager).
#define GAME_HOOK_Ui_ReadPads sub_82677DE0

// Spoken lines (engines/lux/dialogue_skip.cpp): lux::UITextDialog's update (r3 the box), lux::CinemaTrigger's update
// (r3 the cinematic, f1 its time step: 0 while it waits) and its end. Found from the voice events posted with markers
// during level_027's cinematic, and the classes' RTTI names.
#define GAME_HOOK_TextDialog_Update sub_826C1930
#define GAME_HOOK_Cinematic_Update sub_827C79A0
#define GAME_HOOK_Cinematic_End sub_827C3338

// Level end, test-only (engines/lux/level_complete.cpp): lux::LevelTrigger's field load (r3 the trigger, after the
// original: nextLevel at +68, levelComplete at +72, mode at +76) and its firing (r3 the trigger: completion in the save,
// the results, the switch to nextLevel). Found from the class's RTTI name, its vtable (slots 10 and 6) and the fields'
// CRC-32 keys.
#define GAME_HOOK_LevelTrigger_Load sub_8220B5E0
#define GAME_FUNC_LevelTrigger_Fire sub_8220B7F0
// The story chain (ARKEYAN_LEVEL_CHAIN): the level manager (returned in r3) and its switch to a level (r3 the manager,
// r4 the level's CRC-32, r5 1), as LevelTrigger_Fire switches to nextLevel.
#define GAME_FUNC_LevelManager_Get sub_82808C60
#define GAME_FUNC_LevelManager_Switch sub_82808620
// The 100% save (engines/lux/complete_save.cpp): the save's progress (returned in r3) and its record of a level's end
// (r3 the progress, r4 the level's CRC-32, r5 1 for a Heroic Challenge won), which LevelTrigger_Fire calls unless the
// trigger's mode is 2; the record ends by asking the save manager to save. The save manager writes and reads a slot
// (r3 the manager, r4 a request whose first word is the slot, 0 to 3) by opening "Skylanders - Slot <n>".
#define GAME_FUNC_Progress_Get sub_827663A0
#define GAME_FUNC_Progress_RecordLevel sub_8276D9E0
#define GAME_HOOK_SaveSlot_Write sub_828538E8
#define GAME_HOOK_SaveSlot_Read sub_828539F8

// Guest data
// Cheats (engines/lux/cheats.cpp).
// A Character's hit handler (character r3, hit r4), reached from the delegate its constructor sub_82828AB90 builds: it
// returns before any reaction when CharacterFlags has CharacterInvulnerable (PlayerInvincibleTrigger, sub_827902A8, sets
// it on players 0 and 1). Character_IsPlayer (character r3 -> bool): its controller at +396 is a player's.
#define GAME_HOOK_Character_OnHit sub_82829498
#define GAME_FUNC_Character_IsPlayer sub_82206618
// Property::Subtract (handle r3, amount r4): the upgrade purchase (sub_8274B040) and the 1P/2P gold transfer
// (sub_82687DA0) take gold through it; AddGold (sub_8275A440) adds to GoldProperty, capped at 65000.
#define GAME_HOOK_Property_Subtract sub_82955438
// SpyroElementalGate's update (gate r3, dt f1): opens when the gate's element equals ElementTable[player's element]
// for player 0 or 1.
#define GAME_HOOK_ElementalGate_Update sub_82754D20
// The chapter select's refresh asks StoryFlag_Get (progress r3, hash r4 -> bool) for each chapter's "Level_NNN" CRC-32;
// Continue (sub_826BE078) and the hub ask it too.
#define GAME_HOOK_ChapterSelect_Refresh sub_8268D9A8
#define GAME_HOOK_StoryFlag_Get sub_827640B0

namespace game
{
    constexpr uint32_t CharacterFlags = 424, CharacterInvulnerable = 0x10; // GAME_HOOK_Character_OnHit
    constexpr uint32_t GoldProperty = 0x47A91D51; // the gold property's hash (AddGold); XP is 0xAF511216
    constexpr uint32_t GateElement = 40; // a SpyroElementalGate's element CRC
    constexpr uint32_t ElementTable = 0x82AA5A38, ElementCount = 10; // the element CRCs, by a character's element

    // The level manager: the current level's CRC-32 at LevelCurrent, the one asked for at LevelRequested (sub_82808620).
    // lux::LevelTrigger's vtable.
    constexpr uint32_t LevelManager = 0x82CA3700, LevelCurrent = 12, LevelRequested = 16;
    constexpr uint32_t LevelTriggerVtable = 0x820AAB20;
    // Spoken lines (engines/lux/dialogue_skip.cpp). The pads' state: four records of PadStride bytes from PadButtons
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
    constexpr uint32_t DeviceGlobal = 0x82BB4F94; // holds the device pointer
}
