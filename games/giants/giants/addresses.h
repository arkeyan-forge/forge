// Skylanders: Giants: the guest functions the runtime hooks and the guest data it reads. Same names as
// games/spyros-adventure/ssa/addresses.h (docs/giants/ssa_hooks.json). It starts empty: no hook exists in a Giants build until its line
// is added here, e.g.
//     #define GAME_HOOK_D3DDevice_DrawVertices sub_XXXXXXXX
// A data global is a constexpr in namespace game, 0 while the address is not known (the hooks that read it need
// their GAME_HOOK_ line too, so they stay out of the build until both are there).
#pragma once

// D3D (consoles/xbox360/d3d/*.cpp): XDK D3D9LTCG 2.0.21076, found with tools/xmatch.py (games/giants/giants/docs/boot.md). No command buffers: Alchemy
// does not record any. No Create*Shader: Alchemy calls the shader Init functions on objects it builds itself.
#define GAME_HOOK_D3DDevice_NextRingSegment sub_823D0DB8
#define GAME_HOOK_D3DDevice_KickOff sub_823D1C10
#define GAME_HOOK_D3DDevice_BlockOnFence sub_823D1D10
#define GAME_HOOK_D3DDevice_InsertCallback sub_823D1E08
#define GAME_HOOK_D3DDevice_DrawVertices sub_823E03E0
#define GAME_HOOK_D3DDevice_DrawIndexedVertices sub_823E07F8
#define GAME_HOOK_D3DDevice_Resolve sub_823DED00
#define GAME_HOOK_D3DDevice_ClearF_Worker sub_823DDF38
#define GAME_HOOK_D3DDevice_Swap sub_823DA640
#define GAME_HOOK_D3DVertexShader_Init sub_823DC7E8
#define GAME_HOOK_D3DPixelShader_Init sub_823DC5F0

// XMA (consoles/xbox360/kernel/xma.cpp): the same two engines as SSA (shape similarity 1.00). Engine 2 has no init of its own: its
// read of the context array register is inline in sub_823561C0 (a voice setup), hooked as its init.
#define GAME_HOOK_Xma1_Init sub_82436480
#define GAME_HOOK_Xma2_Init sub_823561C0
#define GAME_HOOK_Xma1_VoiceClear sub_824364E0
#define GAME_HOOK_Xma1_VoiceKick sub_82436E78
#define GAME_HOOK_Xma2_VoiceClear sub_823CD048
#define GAME_HOOK_Xma2_VoiceLock sub_823CD1F0
#define GAME_HOOK_Xma2_VoiceKick sub_823CD4A0
#define GAME_HOOK_Xma1_LockAll sub_82436D08

// Ultrawide (engines/alchemy/ultrawide.cpp, games/giants/giants/adapter.cpp): sub_8219B900 reads the video mode and stores the
// display's aspect (game::UltrawideDisplayAspect); sub_8218ED90 gives the 3D scene's width (the back buffer's, at most
// 1000; sub_8218EDD8 the height, at most 600).
// Two more callers cap the width at 1000 inline and pass it on: sub_821939E0 to sub_82196150 (r4), sub_8219E0A8 to
// sub_8219EC20 (r4).
#define GAME_HOOK_Ultrawide_CameraAspect sub_8219B900
#define GAME_HOOK_Ultrawide_SceneWidth sub_8218ED90
#define GAME_HOOK_Ultrawide_SceneHeight sub_8218EDD8
#define GAME_HOOK_Ultrawide_SceneTargets sub_82196150
#define GAME_HOOK_Ultrawide_ScenePasses sub_8219EC20

// LZMA (engines/alchemy/lzma.cpp): the LZMA SDK's LzmaDec_DecodeReal (9.x), the inner loop of every archive chunk's
// decode, found by its constants (kTopValue lis 256, the literal table at probs + 3692 bytes, kMatchSpecLenStart 274);
// the same code, byte for byte in its asm, in Giants and Swap Force.
#define GAME_HOOK_LzmaDec_DecodeReal sub_822BBA60

// Bink 2 (consoles/xbox360/d3d/bink_display.cpp): BinkOpen calls the header reader sub_82153BE8 (tsapZ/GiantsRecomp: 0x82153DB0).
#define GAME_HOOK_BinkOpen sub_821550A0
#define GAME_HOOK_BinkClose sub_82155B08 // tsapZ/GiantsRecomp: 0x82155B08; sets HBINK+76, then frees

// Voice language (games/giants/giants/language.cpp): the resource loader that sub_8217A0C0 calls for each archive's language
// pack ("<archive>.bld:/<LANGUAGE>.pak") and level.bld; the movie start that sets the Bink voice track (sub_823344B0,
// BinkSetSoundTrack sub_82150BF0 then BinkOpen).
#define GAME_HOOK_Language_LoadPack sub_822A8590
// The text language (games/giants/giants/language.cpp): sub_8217F2D8 sets the app's _appLanguage from the console language
// (sub_8223C248) and then keeps it only if the region allows it (a bitmask of IG_CORE_LANGUAGE values: with an NTSC AV
// region English, French, Latin-American Spanish and Portuguese; with PAL ten others), else English.
#define GAME_HOOK_Language_Region sub_8217F2D8
#define GAME_HOOK_Movie_Open sub_823344B0

// Level flight (games/giants/giants/flight_level.cpp): the movement update of one actor (movement parameters r3, movement state
// r4, f1 the frame's seconds). It copies "tilts with ground" (parameters +0x44) to the state's flags; sub_82254D58 then
// turns the actor with the ground, at most 2.0944 radians a second, only when that flag is set.
#define GAME_HOOK_Movement_Update sub_821A5A80

// The script variables' integer type (engines/alchemy/cheats.cpp, the XP and gold multiplier): its type object, filled by
// sub_821AE2A0, names the getter sub(record, int* out) (+0x0C) and the setter sub(record, const int* value) (+0x10); the
// value is at +0x20 of the record, its name pointer at +8. Every script write of an integer or float variable goes
// through the setter (Trap Team's pair, sub_82251158 and sub_82251170, takes its arguments by reference).
#define GAME_HOOK_ScriptValue_Get sub_821AE320
#define GAME_HOOK_ScriptValue_Set sub_821F7C10

// The 100% save (games/giants/giants/complete_save.cpp): sub_822EEA38 reads both players' pads, once a frame on the game's
// thread. sub_8226C800 opens one of the save's files for the game's script, r4 the request (game::SaveRequestMode, Path);
// sub_8226CC80 closes it (the same request): a slot read's words are in the script's list then, not yet read by it.
#define GAME_HOOK_CompleteSave_Frame sub_822EEA38
#define GAME_HOOK_SaveContent_Open sub_8226C800
#define GAME_HOOK_SaveContent_Close sub_8226CC80

#include <cstdint>

namespace game
{
    constexpr bool ScriptArgumentsByReference = false; // GAME_HOOK_ScriptValue_Get and _Set take the record itself
    constexpr uint32_t ScriptNameOffset = 0; // a script variable's name pointer points at its first character

    // D3D device fields from the vertex declaration on sit this many bytes later than in SSA's XDK (d3d/device.h).
    constexpr uint32_t DeviceVertexDeclaration = 0x2FD0; // the current vertex declaration on the device
    // D3DDevice_DrawIndexedVertices takes a base vertex (r5) before the start index and count.
    constexpr bool DrawIndexedBaseVertex = false;
    // Render targets of a predicated-tiling pass cover all the tiles (d3d/render.cpp TargetFor). SSA renders without.
    constexpr bool ExpandTiledTargets = true;
    // D3DDevice_Resolve takes a destination level (r8) before the slice and the clear color.
    constexpr bool ResolveHasLevel = false;
    constexpr uint32_t DeviceStateShift = 0x80;
    constexpr uint32_t LanguageIndex = 0;
    // The app object (sub_8217BF48 returns it; set by sub_8223C248) and its _appLanguage (an IG_CORE_LANGUAGE value,
    // from the console language by sub_82297910): text, voices and movie tracks all follow it.
    constexpr uint32_t AppObject = 0x826F4258;
    constexpr uint32_t AppLanguageOffset = 56;
    constexpr uint32_t LanguageCodes = 0;
    // Level flight (games/giants/giants/flight_level.cpp): the movement parameters' actor and move type (1: a flight), the
    // actor's angles in degrees (its heading is between them, at +76), and the flags in the movement state's first word.
    constexpr uint32_t MovementActor = 8, MovementType = 64, MovementTypeFlight = 1;
    constexpr uint32_t ActorPitch = 72, ActorRoll = 80;
    constexpr uint32_t MovementPlayer = 0x1, MovementTilts = 0x10000;
    // The 100% save: a save file request's mode and path (giants::ClassifySaveOpen); the script's lists, structures and
    // the variables holding an object (their vtables; docs/engines/alchemy/complete_save.md).
    constexpr uint32_t SaveRequestMode = 0x20, SaveRequestPath = 0x24;
    constexpr uint32_t ScriptListVtable = 0x820DF2A8, ScriptStructureVtable = 0x820E1038;
    constexpr uint32_t NglCurrentScene = 0;
    constexpr uint32_t Engine1CriticalSection = 0x82627B90; // sigmatch, via Xma1_LockAll
    constexpr uint32_t DeviceGlobal = 0; // holds the device pointer
    constexpr uint32_t UltrawideDisplayAspect = 0x826565C0; // float: the display's aspect, which every camera reads
    // Ultrawide (d3d/ultrawide.h): the 3D scene's 16:9 size, and its composite into the frame: one non-indexed quad in
    // pixels (vertex constant c0 = 2 / 1280), so it fills a wider viewport as it is. The scene is in slot 0 (the HUD's
    // quads keep stale scene-sized textures in other slots).
    constexpr uint32_t UltrawideSceneWidth = 1000, UltrawideSceneHeight = 600;
    constexpr bool UltrawideSceneKeepsArea = true; // d3d/ultrawide.h
    constexpr uint32_t UltrawideCompositeVertices = 4;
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
    // Upscaling (d3d/upscale.h): the vertex constant where the position matrix starts. The scene's vertex shaders keep
    // the object's world x view x projection in c0-c3 as row vectors: clip = x c0 + y c1 + z c2 + c3 (a level frame).
    constexpr int32_t UpscalePositionMatrix = 0;
    // The post pass whose constants and fetch offsets give its kernel in guest pixels: at scale N, in host pixels.
    constexpr uint64_t HostKernelPixelShader = 0; // no such pass
    // Where the pass keeps its contrast threshold in the pixel constants (a float index; the minimum follows): the edge smoothing setting.
    constexpr uint32_t HostKernelThreshold = 0; // no known FXAA pass
}
