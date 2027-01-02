// Skylanders: Trap Team: the guest functions the runtime hooks and the guest data it reads. Same names as
// games/spyros-adventure/ssa/addresses.h, games/giants/giants/addresses.h and games/swap-force/swapforce/addresses.h. A hook the game does not define is
// compiled out. A data global is a constexpr in namespace game, 0 while the address is not known. Never reuse another
// game's address: every one here was re-found in Trap Team's own binary (tools/sigmatch against Giants' inventory, or the
// loose shape search against Swap Force's functions; docs/porting/day1.md), games/trap-team/trapteam/docs/status.md has the evidence.
#pragma once

// D3D (consoles/xbox360/d3d/*.cpp): XDK D3D9 2.0.21256 (Swap Force 21250, Giants 21076). All eleven are strict matches (1.0) of
// Giants' functions, offsets included, so the device layout is Giants' until a boot says otherwise [?].
#define GAME_HOOK_D3DDevice_NextRingSegment sub_8252FA00
#define GAME_HOOK_D3DDevice_KickOff sub_82530858
#define GAME_HOOK_D3DDevice_BlockOnFence sub_82530958
#define GAME_HOOK_D3DDevice_InsertCallback sub_82530A50
#define GAME_HOOK_D3DDevice_DrawVertices sub_8253F0B0
#define GAME_HOOK_D3DDevice_DrawIndexedVertices sub_8253F4C8
#define GAME_HOOK_D3DDevice_Resolve sub_8253D9D0
#define GAME_HOOK_D3DDevice_ClearF_Worker sub_8253CC08
#define GAME_HOOK_D3DDevice_Swap sub_8253A948
#define GAME_HOOK_D3DVertexShader_Init sub_82531C70
#define GAME_HOOK_D3DPixelShader_Init sub_82531A78

// XMA (consoles/xbox360/kernel/xma.cpp): the same two engines as the other games. Xma1_Init, Xma1_VoiceKick, Xma2_VoiceLock,
// Xma2_VoiceKick and Xma1_LockAll are strict matches; Xma2_Init, Xma1_VoiceClear and Xma2_VoiceClear are loose (0.9) [?].
#define GAME_HOOK_Xma1_Init sub_825C5810
#define GAME_HOOK_Xma2_Init sub_824AEAD0
#define GAME_HOOK_Xma1_VoiceClear sub_825C5870
#define GAME_HOOK_Xma1_VoiceKick sub_825C6208
#define GAME_HOOK_Xma2_VoiceClear sub_8252BC90
#define GAME_HOOK_Xma2_VoiceLock sub_8252BE38
#define GAME_HOOK_Xma2_VoiceKick sub_8252C0E8
#define GAME_HOOK_Xma1_LockAll sub_825C6098

// LZMA (engines/alchemy/lzma.cpp): the LZMA SDK's LzmaDec_DecodeReal, found by an 80-instruction loose match (branch targets
// and 16-bit immediates masked) of Swap Force's, unique in the image.
#define GAME_HOOK_LzmaDec_DecodeReal sub_8239F0C0

// Bink 2 (consoles/xbox360/d3d/bink_display.cpp): the same 80-instruction loose match of Swap Force's BinkOpen and BinkClose; the
// sigmatch against Giants gives the same BinkOpen (0.9).
#define GAME_HOOK_BinkOpen sub_821A52C8
#define GAME_HOOK_BinkClose sub_821A5FE8

// The language (games/trap-team/trapteam/language.cpp, boot.md "Language"): the title's one reader of the console language, XGetLanguage
// mapped to an IG_CORE_LANGUAGE value in r3 (17 cases; the same switch as Swap Force's); sigmatch 0.61, shape 0.83, read by
// hand: its three callers store the value in the objects that choose the language pack and the movie's voice track.
#define GAME_HOOK_Language_Get sub_823229A0
// The console language (XGetLanguage: ExGetXConfigSetting 3/9, then the game region when it is out of range), whose callers are
// Language_Get and the chooser sub_821D29B8: that one tests 3 (German), 4 (French) and 16 (Dutch) and which language files the disc
// has, and falls back to English, or to French where the disc has French and Dutch.
#define GAME_HOOK_Console_Language sub_8258A230
// sub_821CD058's pack-loading helper: r4 path, r5 directory, boolean result (unlike Giants' zero-on-success loader).
#define GAME_HOOK_Language_LoadPack sub_821CCFC0
// Movie worker: description at +32; track +56, audio mode +40. Calls BinkSetSoundTrack then BinkOpen.
#define GAME_HOOK_Movie_Open sub_824A2E40

// The graphics set-up that reads the config's "Gfx/@enableVramCopy" (default 1) into three copies of the flag, and "Gfx/@dumpShaderConstants"
// (games/trap-team/trapteam/vram_copy.cpp). Found from the string; the first level's vertex buffers fill the 298 MB video pool unless it is 0.
#define GAME_HOOK_Gfx_ConfigInit sub_823ED808

// Ultrawide (games/trap-team/trapteam/ultrawide.cpp, docs/runtime/gpu/ultrawide.md): Swap Force's engine again. sub_8243F650 computes a
// render-target pass's size (explicit +32 and +36, scales +40 and +44, result +92 and +96; sigmatch 0.60, asm read). The world
// camera's matrices are built by sub_823B1AF0 (shape 1.00 against Swap Force's sub_824906D8, found through the callers' aspect in
// a log): a horizontal field of view and an aspect, from sub_8243C700 (the scene target's shape) and sub_8230F3D8 (a 16:9 global).
#define GAME_HOOK_Ultrawide_ScenePass sub_8243F650
#define GAME_HOOK_Ultrawide_Projection sub_823B1AF0
// The scene at full resolution (game::Adapter::fullScene): sub_823EBCD0 splits a set of targets into tiles past the console's 2048
// EDRAM tiles, sub_823EF930 counts a surface's tiles (the plan, sub_82443DF8, calls it; sub_823EC8E0 sets the targets). Both
// read against Swap Force's (sigmatch 1.0 and 0.9, shape 1.00, the same offsets).
#define GAME_HOOK_Scene_Tiles sub_823EBCD0
#define GAME_HOOK_Scene_SurfaceTiles sub_823EF930

#include <cstdint>

// The script VM's variable read (engines/alchemy/nightmare.cpp, nightmare_gate.h): r3 holds a reference to a variable's record;
// it looks the variable's slot up among the running script's values (game::ScriptContext, +20), puts that value in the
// reference and calls the value's getter. Found from the difficulty menu's runs (games/trap-team/trapteam/docs/status.md, "Nightmare"):
// the records of the menu's "allow nightmare" and the title's "allow nightmare difficulty" both name it as their getter (+0x0C).
#define GAME_HOOK_ScriptVariable_Get sub_82279198
// Spoken lines (engines/alchemy/dialogue_skip.cpp): Giants' three functions. The play matches Giants' (xmatch shape 0.82,
// the same fallback to the stop); the stop and the setter were found through the callers they share with Giants'. The
// setter's arguments come by reference: its record is *r4 and its value *r3.
#define GAME_HOOK_Sound_Play sub_822266E0
#define GAME_HOOK_Sound_Stop sub_82225468
#define GAME_HOOK_ScriptValue_Set sub_82251170
// The getter beside it in the integer type's object (filled by sub_822510D8, +0x0C), sub(record**): the XP and gold
// multiplier (engines/alchemy/cheats.cpp) watches the reads of "exp value".
#define GAME_HOOK_ScriptValue_Get sub_82251158
// The script's assignment ('set value' and a macro's parameters): r3 the right-hand side, *r4 the object assigned to.
// Jumps above 30 FPS (games/trap-team/trapteam/jump.cpp).
#define GAME_HOOK_ScriptValue_Assign sub_822877A8
// The 100% save (complete_save.cpp): sub_823E01C0 updates the pads on the game thread, once a frame (it reads each user's
// pad through sub_82591450); sub_825913D8 opens a save's content for the save manager (sub_8235B068), its arguments
// XamContentCreateEx's (r5 the XCONTENT_DATA, r6 the creation flags).
#define GAME_HOOK_CompleteSave_Frame sub_823E01C0
#define GAME_HOOK_SaveContent_Open sub_825913D8

namespace game
{
    // D3D: the offsets the runtime reads, Giants' (the strict matches above carry them); the vertex declaration's 0x2FD0 is
    // stored by the device reset sub_82546B18 [?]. Not yet checked in a draw.
    constexpr uint32_t DeviceVertexDeclaration = 0x2FD0;
    constexpr bool DrawIndexedBaseVertex = false; // DrawIndexedVertices is Giants': (device, primitive, start, count)
    constexpr bool ExpandTiledTargets = true;
    constexpr bool ResolveHasLevel = false; // Resolve is Giants': slice r8, color r9
    constexpr uint32_t DeviceStateShift = 0x80;
    constexpr uint32_t LanguageIndex = 0;
    constexpr uint32_t LanguageCodes = 0;
    constexpr uint32_t LanguageAppObject = 0x828940DC; // sub_821CF530; app language at +12
    constexpr uint32_t NglCurrentScene = 0;
    constexpr uint32_t Engine1CriticalSection = 0x827F8640; // sigmatch (Giants' inventory), via Xma1_LockAll
    constexpr uint32_t DeviceGlobal = 0;
    constexpr uint32_t UltrawideDisplayAspect = 0;
    constexpr uint32_t UltrawideSceneWidth = 1040, UltrawideSceneHeight = 620;
    constexpr bool UltrawideSceneKeepsArea = true;
    constexpr uint32_t UltrawideCompositeVertices = 3; // one screen triangle, vertex constant c0 = 2/1280
    constexpr int UltrawideCompositeSlot = 0;
    constexpr bool UltrawideCompositeVpos = false;
    // The HUD's vertex shader (a float3 position through c0-c3, row vectors): its pieces in a corner of the 16:9 frame,
    // the menus' vignette, go to the window's corners (d3d/frame_anchor.h).
    constexpr uint64_t UltrawideHudVertexShader = 0x3C49092050CA673Full;
    constexpr uint32_t UltrawideHudMatrix = 0; // its position matrix: c0-c3
    constexpr uint64_t UltrawideHudFadePixelShader = 0; // 0: every HUD draw is placed
    constexpr uint64_t UltrawideBackdropPixelShader = 0; // none seen (d3d/ultrawide.h, FillsFrame)
    constexpr uint32_t UltrawideBackdropVposParams = 0;
    constexpr uint64_t UltrawideBackdropDimVertexShader = 0;
    constexpr uint32_t UltrawideBackdropDimMatrix = 0;
    // The swirl at the end of a villain fight: a mesh in front of the camera, sized to cover a 16:9 view, so stretched
    // across the wide scene (d3d/frame_anchor.h, SceneVeilScaleX).
    constexpr uint64_t UltrawideSceneVeilVertexShader = 0x02E5370C68A717D2ull;
    // Upscaling (d3d/upscale.h): the vertex constant where the position matrix starts: c0-c3, row vectors (Alchemy, as
    // Giants'; the camera vote's "[upscale] last 900 frames" line checks it).
    constexpr int32_t UpscalePositionMatrix = 0;
    // The post pass whose constants and fetch offsets give its kernel in guest pixels: at scale N, in host pixels.
    constexpr uint64_t HostKernelPixelShader =
        0x6BD91E6572C6581Cull; // tone map + FXAA 3.11 in one pass (c0, c1 = +-0.5, 8, -4 / size)
    // Where the pass keeps its contrast threshold in the pixel constants (a float index; the minimum follows): the edge smoothing setting.
    constexpr uint32_t HostKernelThreshold = 12; // the threshold (c3) and the minimum (c4), after c2 (sharpness)
    // The three bytes sub_823ED808 sets from "Gfx/@enableVramCopy" (the three stb after its config read, at offsets -11263..-11261 from 0x82860000; sub_823F0128 reads the last).
    constexpr uint32_t VramCopyFlags[] = { 0x8285D401, 0x8285D402, 0x8285D403 };
    // The running script (ScriptVariable_Get's lis 0x8285 / lwz -8768): its values' list at +20.
    constexpr uint32_t ScriptContext = 0x8284DDC0;
    // Spoken lines: _gameLogicScale (the float Giants' sub_821DE998 sets, here sub_82281EF0), the cutscene skip button
    // and the setter's argument convention (above).
    constexpr uint32_t GameLogicScale = 0x82826248;
    constexpr uint16_t DialogueSkipButton = 0x8000;
    constexpr bool ScriptArgumentsByReference = true;
    constexpr uint32_t ScriptNameOffset = 1; // the name pointer is one character in (as ScriptVariableName's)
    // A tfbSoundInfoImpl's properties word (its category getter, sub_82221DC0) and its playback, set while it plays.
    constexpr uint32_t SoundProperties = 0x30, SoundPlayback = 0x54;
}

// Bink's async decode thread polls its mailbox (engines/alchemy/bink_poll.cpp): (thread, wait, out, size) -> 0 while no
// message came; its caller loops on it with no kernel call in between.
#define GAME_HOOK_BinkAsync_Poll sub_821C1808

// Players 3 and 4 (games/trap-team/trapteam/docs/players.md). sub_82591450 reads one user's pad (XamInputGetState) and is called
// for each user every frame on the game thread: the per-frame step.
#define GAME_HOOK_Players_PadRead sub_82591450
// sub_822775D8 resizes a script list (r3: where the new count is, r4: where the list is); a list of structures makes its
// new records. The start-up script asks for two player records.
#define GAME_HOOK_Players_ListResize sub_822775D8
// The script's 'check value' (OpCheckValue's run; the op in r3, its path at +0x1C): the HUD's macros lay Players 3 and 4
// out as 1 and 2 (games/trap-team/trapteam/docs/players.md).
#define GAME_HOOK_Players_CheckValue sub_82285C88
// The script's 'set [set] to' (OpChangeMembership's run; the op in r3, the set's path at +0x1C, the item's at +0x24): a
// menu shown for no controller in particular takes 'controller 1' and 'controller 2'; 3 and 4 too with four players.
#define GAME_HOOK_Players_ChangeMembership sub_82278A58
// sub_82292CD8 makes the stream types (r3: where their list goes; each has its name at +8 and its slots at +0x24): the
// 'character' type keeps 4 Skylanders at once.
#define GAME_HOOK_Players_StreamTypes sub_82292CD8
// The script's 'use macro' (OpUseMacro's run; the op in r3, the macro's path at +0x1C): it runs the macro before it
// returns.
#define GAME_HOOK_Players_UseMacro sub_82268AF8
// The script's 'set value' (OpSetValue's run; the op in r3, the path set at +0x1C): the join prompt's place.
#define GAME_HOOK_Players_SetValue sub_82284A08
#define GAME_HOOK_Players_Spawn sub_82270EB0
// The script's 'set reference' (OpSetReference's run; the op in r3): a prompt (a chest, a cannon) takes its trigger
// from 'controller 1' for Player 1's character and 'controller 2' for any other.
#define GAME_HOOK_Players_SetReference sub_8227B2F8
// The script's 'remove' (OpRemove's run; the op in r3, the path at +0x1C): the camera's update removes the co-op line's
// objects while the camera is off; each other pair's go with them.
#define GAME_HOOK_Players_Remove sub_8226EB00
