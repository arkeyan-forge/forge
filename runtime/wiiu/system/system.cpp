#include "wiiu/system/system.h"
#include "disc/wiiu_title.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "vfs.h"
#include "wiiu/system/fs.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace wiiu::system
{
    namespace
    {
        // Held to the end, as the Xbox host's (runtime/main.cpp).
        savebackup::SavesLock g_lock;
        std::filesystem::path g_saves;
        std::string g_language;
        uint32_t g_region = 4;
        std::atomic<bool> g_exit{ false };

        uint32_t RegionOf(const disc::WiiUTitle& title)
        {
            const std::string xml = savebackup::ReadFile(title.Resolve("meta/meta.xml"));
            const size_t open = xml.find("<region "), text = open == std::string::npos ? open : xml.find('>', open);
            const uint32_t region =
                text == std::string::npos ? 0 : uint32_t(strtoul(xml.c_str() + text + 1, nullptr, 16));
            for (const uint32_t known : { 4u, 2u, 1u })
                if ((region & known) != 0)
                    return known;
            fprintf(stderr, "[wiiu] no region in the title's meta.xml: Europe\n");
            return 4;
        }
    }

    bool Init(const disc::WiiUTitle& title, const std::filesystem::path& saves, std::string& error)
    {
        if (!g_disc.OpenWiiU(datadir::Text(title.Base()).c_str(), datadir::Text(title.Update()).c_str()))
        {
            error = "the game's files cannot be read";
            return false;
        }
        if (!saves.empty())
        {
            if (savebackup::GameRunning(saves) || !g_lock.Acquire(saves))
            {
                error = "the game is already running: close it before starting it again";
                return false;
            }
            savebackup::SetGameRunning(true, saves);
            g_saves = saves;
        }
        if (!fs::MountSaves(saves, title.Version(), error))
        {
            Shutdown();
            return false;
        }
        g_region = RegionOf(title);
        fprintf(stderr, "[wiiu] %zu files, region %u\n", g_disc.Files().size(), g_region);
        return true;
    }

    void Shutdown()
    {
        if (g_saves.empty())
            return;
        savebackup::SetGameRunning(false, g_saves);
        g_lock.Release();
        g_saves.clear();
    }

    void SetLanguage(std::string_view code) { g_language = code; }
    const std::string& Language() { return g_language; }

    uint32_t ConsoleLanguage()
    {
        static constexpr std::string_view Codes[] = { "ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru",
            "tw" };
        const std::string_view code = std::string_view(g_language).substr(0, 2); // "es-419", "pt-BR"
        for (uint32_t i = 0; i < std::size(Codes); i++)
            if (code == Codes[i])
                return i;
        return 1;
    }

    uint32_t Region() { return g_region; }

    void RequestExit() { g_exit = true; }
    bool WritingSaves() { return fs::WritingSaves(); }
    bool Exiting() { return g_exit && !fs::WritingSaves(); }
}
