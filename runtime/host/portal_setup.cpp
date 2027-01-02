#include "host/portal_setup.h"
#include <atomic>
#include <cstdio>
#if defined(_WIN32) && !defined(PLUME_D3D12_COREWINDOW)
#define PORTAL_SETUP
#include "host/collection/datadir.h"
#include "host/env.h"
#include <filesystem>
#include <system_error>
#include <thread>
#include <windows.h>
#include <shellapi.h>
#endif

namespace portalsetup
{
    namespace
    {
        constexpr uint32_t FirstCode = 0x20000001;
        std::atomic<State> g_state{ State::Idle };

#ifdef PORTAL_SETUP
        std::filesystem::path Launcher()
        {
            const char* text = arkeyanenv::Get("ARKEYAN_LAUNCHER_EXE");
            const std::filesystem::path launcher = text != nullptr ? datadir::FromText(text) : std::filesystem::path();
            std::error_code error;
            return launcher.is_absolute() && std::filesystem::is_regular_file(launcher, error)
                       ? launcher
                       : std::filesystem::path();
        }

        State Run(const std::filesystem::path& launcher, HWND window)
        {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHELLEXECUTEINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            info.hwnd = window; // the prompt comes to the front
            info.lpVerb = L"runas";
            info.lpFile = launcher.c_str();
            info.lpParameters = L"--portal-driver";
            info.nShow = SW_HIDE;
            const bool started = ShellExecuteExW(&info) != FALSE;
            const DWORD error = GetLastError();
            if (SUCCEEDED(com))
                CoUninitialize();
            if (!started || info.hProcess == nullptr)
            {
                fprintf(stderr, "[portal] setup: not started, error %lu\n", error);
                return error == ERROR_CANCELLED ? State::Declined : State::Refused;
            }
            State state = State::Late;
            if (WaitForSingleObject(info.hProcess, 120'000) == WAIT_OBJECT_0)
            {
                DWORD code = 0;
                GetExitCodeProcess(info.hProcess, &code);
                fprintf(stderr, "[portal] setup: ended with 0x%08lX\n", code);
                state = FromExitCode(uint32_t(code));
            }
            CloseHandle(info.hProcess);
            return state;
        }
#endif
    }

    State Now() { return g_state; }

    State FromExitCode(uint32_t code)
    {
        constexpr uint32_t Count = uint32_t(State::Late) - uint32_t(State::Done) + 1;
        return code >= FirstCode && code - FirstCode < Count ? State(uint32_t(State::Done) + code - FirstCode)
                                                             : State::Refused;
    }

#ifdef PORTAL_SETUP
    bool Available() { return !Launcher().empty(); }

    void Start()
    {
        const std::filesystem::path launcher = Launcher();
        if (launcher.empty() || g_state.exchange(State::Running) == State::Running)
            return;
        HWND window = GetForegroundWindow();
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (process != GetCurrentProcessId())
            window = nullptr;
        fprintf(stderr, "[portal] setup: asking the launcher\n");
        std::thread([launcher, window] { g_state = Run(launcher, window); }).detach();
    }
#else
    bool Available() { return false; }
    void Start() {}
#endif
}
