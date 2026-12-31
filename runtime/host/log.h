#pragma once

#include "host/log_problem.h"
#include "host/log_text.h"
#include <filesystem>
#include <string>

struct RuntimeSettings;

// The game log, the same on every host. Everything the runtime prints on stderr goes straight to Arkeyan.log in the
// game's data folder (datadir.h: %APPDATA%\Arkeyan\SSA on Windows, ~/Library/Application Support/Arkeyan/SSA on macOS,
// ~/.local/share/Arkeyan/SSA on Linux): each line is there as soon as it is printed, a crash loses nothing. A thread
// makes the clear log from it (host/log_text.h: times, repeated lines folded) for the terminal, which the launcher keeps
// as its own file; without a launcher it goes to Arkeyan.clear.log. The previous session's are kept as .prev.
// ARKEYAN_LOG=<file> writes that file instead and the terminal gets the lines as they are (test runs), or the clear log
// with ARKEYAN_LOG_CLEAR=1; an empty ARKEYAN_LOG writes none. Call first thing in main, before anything prints.
void LogInit();
// Before the process ends without the copy having caught up (a crash, _Exit): waits for it, 1 s at most.
void LogFinish();

// The game and its console ("Wii U"), as its host knows them.
struct LogGame
{
    std::string name, version, console;
};
// The first lines of the log: version and build, system, CPU, memory, the game, then the settings. The GPU, the window
// and the resolution scale follow from gpu::Init.
void LogHeader(const RuntimeSettings& settings, const LogGame& game = {});
// The edition in the player's file, once it is open ("title 00050000101B8500, version 1"), and what kind of file it is.
void LogGameFile(const std::string& edition, const std::filesystem::path& file);

// How the run ends, said once (the first call), then LogFinish. A main that returns without it did not start the game.
void LogEnd(logtext::Reason reason, int code = 0);
// PlatformInstallFaultHandler's end.
void LogCrashed();

// The game log being written and the previous run's (empty when there is none); the F3 menu's report reads them.
std::string LogPath();
std::string PreviousLogPath();

// Read-only identity shared by the log and debug screen. System strings are cached at initialization.
// No account or host name is included. LogBuild identifies this configured binary, including its dirty suffix.
const char* LogBuild();
const char* SystemOsName();
const char* SystemCpuName();
