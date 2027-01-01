// The Toy Box's default host (host/toybox_host.h): no F3 menu; its settings keep their defaults and nothing changes.
#include "host/gamemenu.h"
#include "host/toybox_host.h"

bool ToyboxHasGameMenu() { return false; }

namespace gamemenu
{
    const Values& Current()
    {
        static const Values values;
        return values;
    }
    bool SetVolume(uint32_t) { return false; }
    bool SetPortalSound(bool) { return false; }
    bool SetSpeakers(uint32_t) { return false; }
    bool SetShowFps(bool) { return false; }
    bool SetDebugScreen(uint32_t) { return false; }
    bool CycleDebugScreen() { return false; }
    bool SetPerfLog(bool) { return false; }
    bool PerfLogOn() { return false; }
    bool UpdateDebugScreen() { return false; }
    void DrawDebugScreen(const DebugFonts&) {}
    bool ToggleDebugGraphs() { return false; }
    bool ToggleDebugThreads() { return false; }
    std::string DebugScreenText() { return {}; }
    bool RecordPerfLogFor(uint64_t) { return false; }
    std::string FinishedPerfLog() { return {}; }
    void AddDebugScreenCost(uint64_t) {}
    bool SetFullscreen(bool) { return false; }
    bool SetFpsLimit(uint32_t) { return false; }
    bool SetFpsAutoFallback(bool) { return false; }
    bool SetScale(uint32_t) { return false; }
    bool SetAnisotropy(uint32_t) { return false; }
    bool SetVsync(bool) { return false; }
    bool SetScreens(uint32_t) { return false; }
    void ChangeScreens() {}
    bool SetSkipIntroMovies(bool) { return false; }
    bool SetCheat(uint32_t, bool) { return false; }
    bool SetCheatMultiplier(uint32_t) { return false; }
    bool SetCheatXpLock(bool) { return false; }
    bool SetHudEdge(uint32_t) { return false; }
    bool SetGpuBackend(uint32_t) { return false; }
    bool SetEdgeSmoothing(uint32_t) { return false; }
    bool SetUpscaler(uint32_t) { return false; }
    bool SetFsrQuality(uint32_t) { return false; }
    bool SetFrameGeneration(bool) { return false; }
    FrameGenerationBlock FrameGenerationBlocked() { return FrameGenerationBlock::Game; }
    uint32_t EdgeSmoothingNow() { return 0; }
    std::string FpsText() { return {}; }
    ReportResult WriteProblemReport() { return { .ok = false, .path = {}, .error = "no game menu" }; }
    bool CopyGameLog() { return false; }
    void LogMoment(const std::string&) {}
}
