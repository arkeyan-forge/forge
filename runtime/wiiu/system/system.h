#pragma once

// The console's services around the game: its files and saves (fs.h), settings, account, network (none), the end of the
// program (docs/runtime/wiiu/).
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace disc
{
    class WiiUTitle;
}

namespace wiiu::system
{
    // Before the guest starts: opens the title in g_disc (the update's files over the base's) for /vol/content, takes the
    // lock and the running marker of `saves` (savebackup::Root(game); empty: nothing is saved) for /vol/save. False with
    // the reason in `error`: the files cannot be read, or the game is already running.
    bool Init(const disc::WiiUTitle& title, const std::filesystem::path& saves, std::string& error);

    // The language of the settings ("fr", "es-419"...), before the guest starts. The console knows twelve; another one
    // reads as English there, and the game's own hook takes it from Language.
    void SetLanguage(std::string_view code);
    const std::string& Language();
    uint32_t ConsoleLanguage(); // the console's number for it (cafe.language)

    // The player closed the window, or the game left for the console's settings: the game is told at its next
    // ProcUIProcessMessages and ends by itself (_Exit).
    void RequestExit();
    bool Exiting(); // what ProcUIProcessMessages answers
    // A save file is open for writing: not the time to stop the process.
    bool WritingSaves();
    // Just before the process ends, on every path: drops the running marker.
    void Shutdown();

    // The console's region code of the title (meta.xml): 1 Japan, 2 America, 4 Europe.
    uint32_t Region();
}
