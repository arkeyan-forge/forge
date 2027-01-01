// The F3 menu's settings for the next start: offered only where the game has them, saved as Arkeyan Launcher saves them.
#include "host/toybox/start_rows.h"
#include <cstdio>

using namespace startrows;

namespace
{
    int g_failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            printf("FAIL: %s\n", what);
            g_failures++;
        }
    }
    std::string Values(const Row& row)
    {
        std::string all;
        for (size_t i = 0; i < row.choices.size(); i++)
            all += (i == 0 ? "" : "|") + row.choices[i].value;
        return all;
    }
    bool Shown(Id id, const LauncherConfig& config, const Offer& offer)
    {
        return Read(id, config, "a", offer).choices.size() > 1;
    }
}

int main()
{
    LauncherConfig config;
    config["a"] = { { "disc_text_languages", "fr,en,xx" }, { "disc_voice_languages", "en,fr" } };
    config["b"] = { { "disc_text_languages", "en" }, { "disc_voice_languages", "en" } };

    // The languages are the disc's, in the launcher's order, and the one in use shows until one is saved.
    Offer offer;
    offer.language = "fr";
    Row row = Read(Id::Language, config, "a", offer);
    Check(Values(row) == "en|fr" && row.at == 1, "the disc's languages, the one in use shown");
    Write(Id::Language, config, "a", "en");
    Check(config["a"]["language"] == "en" && Read(Id::Language, config, "a", offer).at == 0, "a saved language wins");
    Check(Values(Read(Id::Voices, config, "a", offer)) == "|en|fr", "the voices can follow the text");
    Check(Read(Id::Language, config, "b", offer).choices.size() < 2 &&
              Read(Id::Voices, config, "b", offer).choices.size() < 2 &&
              Read(Id::Language, config, "never checked", offer).choices.empty(),
        "one language, or none known: no row");
    offer.voices = false;
    Check(!Shown(Id::Voices, config, offer), "no voices row when they come with the text");

    // A row only for the games that have it.
    offer.window = false;
    for (Id id : { Id::Nightmare, Id::FourPlayers, Id::SharePickups, Id::PortalOutput, Id::WindowSize })
        Check(!Shown(id, config, offer), KeyOf(id));
    offer.nightmare = offer.fourPlayers = offer.sharePickups = offer.portalOutput = offer.window = true;
    offer.outputs = { "Speakers", "Pad", "Pad" };
    for (Id id : { Id::Nightmare, Id::FourPlayers, Id::SharePickups, Id::PortalOutput, Id::WindowSize })
        Check(Shown(id, config, offer), KeyOf(id));

    // The launcher's defaults, keys and sections.
    Check(Read(Id::SharePickups, config, "a", offer).at == 1 && Read(Id::FourPlayers, config, "a", offer).at == 0 &&
              Read(Id::AutoOpen, config, "a", offer).at == 1 && Read(Id::KeepCopies, config, "a", offer).at == 0 &&
              Read(Id::ShareCollection, config, "a", offer).at == 0,
        "the defaults");
    for (Id id : { Id::Nightmare, Id::FourPlayers, Id::AutoOpen, Id::KeepCopies, Id::ShareCollection })
        Write(id, config, "a", "1");
    Write(Id::SharePickups, config, "a", "0");
    Check(config["a"]["nightmare_from_start"] == "1" && config["a"]["four_players"] == "1" &&
              config["a"]["share_pickups"] == "0" && config["portal"]["toybox_auto_open"] == "1" &&
              config["portal"]["keep_real_copies"] == "1" && config["collection"]["share"] == "1",
        "the switches' keys");

    // The window: the last size, the launcher's four, or the one typed there.
    Check(Values(Read(Id::WindowSize, config, "a", offer)) == "|1280x720|1600x900|1920x1080|2560x1440",
        "the window sizes");
    config["a.video"]["window_size"] = "1700x800";
    row = Read(Id::WindowSize, config, "a", offer);
    Check(row.choices.size() == 6 && row.at == 5, "a custom size stays");
    Write(Id::WindowSize, config, "a", "");
    Check(!config["a.video"].contains("window_size"), "the last size has no key");

    // The trap's voice: each output once, and the saved one even when it is not connected.
    Check(Values(Read(Id::PortalOutput, config, "a", offer)) == "|Speakers|Pad", "the outputs");
    Write(Id::PortalOutput, config, "a", "Other pad");
    row = Read(Id::PortalOutput, config, "a", offer);
    Check(config["a.audio"]["portal_sound_device"] == "Other pad" && row.at == 3, "an output not connected stays");

    // The controllers: the two-player entries of an older version read as Separated, and a choice clears them.
    config["input"] = { { "device", "auto" }, { "keyboard_player", "player2" }, { "glyphs", "xbox" } };
    Check(Read(Id::Controllers, config, "a", offer).at == 1, "an older two-player entry");
    Write(Id::Controllers, config, "a", "auto");
    Check(config["input"]["keyboard_player"] == "shared" && Read(Id::Controllers, config, "a", offer).at == 0,
        "the controllers");
    Check(Read(Id::ButtonPictures, config, "a", offer).at == 2, "the older name of the Xbox One pictures");

    // The portal to use: the launcher's three, an older version's two ways to a real one shown as Real.
    LauncherConfig portal;
    Check(Values(Read(Id::PortalMode, portal, "a", offer)) == "auto|emulated|real", "the portals");
    Write(Id::PortalMode, portal, "a", "real");
    Check(portal["portal"]["mode"] == "real" && Read(Id::PortalMode, portal, "a", offer).at == 2, "a real portal");
    portal["portal"]["mode"] = "hid";
    Check(Read(Id::PortalMode, portal, "a", offer).at == 2, "an older version's real portal");

    if (g_failures == 0)
        puts("PASS: the settings for the next start");
    return g_failures == 0 ? 0 : 1;
}
