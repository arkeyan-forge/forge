// Checks what the runtime does when a swap chain's acquire or present fails (gpu/swapchain_recovery.h).
// usage: ArkeyanSwapChainRecoveryTest
#include "gpu/swapchain_recovery.h"
#include <cstdio>
#include <cstring>

int main()
{
    int checks = 0, failures = 0;
    auto check = [&](bool ok, const char* what) {
        checks++;
        if (!ok)
        {
            fprintf(stderr, "FAIL %s\n", what);
            failures++;
        }
    };
    using namespace gpu::swapchain;

    // Out of date: the swap chain first, then the surface with it; five in a row, then one every 2 s.
    Recovery recovery;
    check(recovery.Presented() == 0, "no failure yet");
    check(recovery.Failed(OutOfDate, 1000) == Action::Rebuild, "first failure: rebuild the swap chain");
    check(recovery.Failed(OutOfDate, 1016) == Action::RebuildSurface, "second failure: the surface too");
    for (uint64_t now = 1032; recovery.Failures() < Recovery::FastAttempts; now += 16)
        check(recovery.Failed(OutOfDate, now) == Action::RebuildSurface, "fast attempts rebuild the surface");
    check(recovery.Failed(OutOfDate, 1100) == Action::RebuildSurface, "the sixth attempt still goes");
    check(recovery.Failures() == Recovery::FastAttempts + 1, "six attempts counted");
    check(recovery.Failed(OutOfDate, 1116) == Action::Wait, "then it waits");
    check(recovery.Failed(OutOfDate, 1100 + Recovery::SlowIntervalMs - 1) == Action::Wait, "for 2 s");
    check(recovery.Failures() == Recovery::FastAttempts + 1, "waits are not attempts");
    check(recovery.Failed(OutOfDate, 1100 + Recovery::SlowIntervalMs) == Action::RebuildSurface, "2 s later, again");
    check(recovery.Failed(OutOfDate, 1200 + Recovery::SlowIntervalMs) == Action::Wait, "and waits again");
    check(recovery.Presented() == Recovery::FastAttempts + 2, "a frame through: the attempts it took");
    check(recovery.Failures() == 0, "starts over");
    check(recovery.Failed(OutOfDate, 9000) == Action::Rebuild, "a new streak starts with the swap chain");

    // A lost surface is rebuilt at once.
    Recovery lost;
    check(lost.Failed(SurfaceLost, 0) == Action::RebuildSurface, "surface lost: the surface at once");

    // The log names the first streaks only, then every 100th.
    Recovery streaks;
    for (int i = 1; i <= 5; i++)
    {
        streaks.Failed(OutOfDate, 0);
        streaks.Presented();
    }
    check(streaks.LogStreak(), "the fifth streak is logged");
    streaks.Failed(OutOfDate, 0);
    check(!streaks.LogStreak(), "the sixth is not");

    check(strcmp(ResultName(OutOfDate), "VK_ERROR_OUT_OF_DATE_KHR") == 0, "out of date's name");
    check(strcmp(ResultName(SurfaceLost), "VK_ERROR_SURFACE_LOST_KHR") == 0, "surface lost's name");
    check(strcmp(ResultName(12345), "another VkResult") == 0, "an unknown code");

    // D3D12: DXGI's HRESULTs. A swap chain error is rebuilt as on Vulkan; a gone device is not the swap chain's.
    check(IsHresult(DxgiInvalidCall) && IsHresult(DxgiDeviceRemoved) && IsHresult(OutOfMemoryHr), "HRESULTs");
    check(!IsHresult(OutOfDate) && !IsHresult(SurfaceLost) && !IsHresult(FullScreenExclusiveLost) && !IsHresult(0),
        "VkResults are not");
    check(DeviceGone(DxgiDeviceRemoved) && DeviceGone(DxgiDeviceReset) && DeviceGone(DxgiDeviceHung) &&
              DeviceGone(DxgiDriverInternalError) && DeviceGone(DeviceLost),
        "removed, reset, hung, driver error: the device");
    check(!DeviceGone(DxgiInvalidCall) && !DeviceGone(OutOfDate) && !DeviceGone(SurfaceLost) && !DeviceGone(0),
        "the rest: the swap chain");
    Recovery dxgi;
    check(dxgi.Failed(DxgiInvalidCall, 0) == Action::Rebuild, "DXGI invalid call: ResizeBuffers first");
    check(dxgi.Failed(DxgiInvalidCall, 16) == Action::RebuildSurface, "then a new swap chain on the window");
    check(strcmp(ResultName(DxgiDeviceRemoved), "DXGI_ERROR_DEVICE_REMOVED") == 0, "device removed's name");
    check(strcmp(ResultName(int32_t(0x80004005u)), "another HRESULT") == 0, "an unknown HRESULT");

    // Android: a lost surface waits for the app's return; nothing is rebuilt in the background.
    WindowLife life;
    life.SurfaceMade();
    check(!life.Hold(OutOfDate, true), "out of date in the foreground: rebuilt");
    check(life.Hold(SurfaceLost, true), "surface lost before the background event: wait");
    check(life.Hold(NativeWindowInUse, true), "window in use before the background event: wait");
    life.Background();
    check(life.Hold(SurfaceLost, true) && life.Hold(OutOfDate, true), "in the background: wait");
    check(life.Hold(SurfaceLost, false), "in the background, no surface: wait");
    life.Foreground();
    check(!life.Hold(SurfaceLost, true), "back: the surface is rebuilt on the new window");
    life.SurfaceMade();
    check(!life.Hold(SurfaceLost, false), "a failed creation is retried in the foreground");
    check(life.Hold(SurfaceLost, true), "the new surface lost: wait for the next return");
    WindowLife late; // the present thread sees the loss only after the app came back
    late.SurfaceMade();
    late.Background();
    late.Foreground();
    check(!late.Hold(SurfaceLost, true), "lost after a return: rebuilt at once");

    // While it waits, the present thread leaves the swap chain alone: a resize's size query reads the freed window.
    WindowLife away;
    away.SurfaceMade();
    check(!away.Waiting() && !away.Returned(), "in the foreground: presented");
    away.Background();
    check(away.Waiting(), "in the background: no resize, no acquire");
    away.Foreground();
    check(!away.Waiting() && away.Returned(), "back: the surface is made again on the new window first");
    away.SurfaceMade();
    check(!away.Returned(), "made again: presented as usual");
    check(away.Hold(SurfaceLost, true) && away.Waiting(), "lost before the background event: waits too");
    away.Background();
    away.Foreground();
    check(!away.Waiting() && away.Returned(), "then back: made again");

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
