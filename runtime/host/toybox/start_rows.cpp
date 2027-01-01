#include "host/toybox/start_rows.h"
#include "host/window_size.h"
#include <algorithm>

namespace startrows
{
    namespace
    {
        // `section`: a section every game shares, or null with the game's own `suffix` ([<game>.video]).
        struct Key
        {
            const char *section, *suffix, *key, *fallback;
        };
        constexpr Key Keys[size_t(Id::Count)] = {
            { nullptr, "", "language", "" },
            { nullptr, "", "voice_language", "" },
            { "input", "", "device", "auto" },
            { "input", "", "glyphs", "auto" },
            { nullptr, "", "nightmare_from_start", "0" },
            { nullptr, "", "four_players", "0" },
            { nullptr, "", "share_pickups", "1" },
            { nullptr, ".video", "window_size", "" },
            { "portal", "", "mode", "auto" },
            { nullptr, ".audio", "portal_sound_device", "" },
            { "portal", "", "toybox_auto_open", "1" },
            { "portal", "", "keep_real_copies", "0" },
            { "collection", "", "share", "0" },
        };

        // Arkeyan Launcher's list and order; the menu's font has no Cyrillic, Greek, Japanese, Korean or Chinese.
        const Choice Languages[] = { { "en", "English", "English" }, { "fr", "Français", "Français" },
            { "de", "Deutsch", "Deutsch" }, { "es", "Español", "Español" },
            { "es-419", "Español (Latinoamérica)", "Español (Latinoamérica)" }, { "it", "Italiano", "Italiano" },
            { "nl", "Nederlands", "Nederlands" }, { "pt", "Português", "Português" }, { "sv", "Svenska", "Svenska" },
            { "no", "Norsk", "Norsk" }, { "da", "Dansk", "Dansk" }, { "fi", "Suomi", "Suomi" },
            { "pl", "Polski", "Polski" }, { "ru", "Russian", "Russe" }, { "cs", "Čeština", "Čeština" },
            { "hu", "Magyar", "Magyar" }, { "tr", "Türkçe", "Türkçe" }, { "el", "Greek", "Grec" },
            { "ja", "Japanese", "Japonais" }, { "ko", "Korean", "Coréen" }, { "zh", "Chinese", "Chinois" } };

        std::string SectionOf(const Key& key, const std::string& game)
        {
            return key.section != nullptr ? key.section : game + key.suffix;
        }

        std::string Get(const LauncherConfig& config, const std::string& section, const std::string& key)
        {
            const auto at = config.find(section);
            if (at == config.end())
                return {};
            const auto value = at->second.find(key);
            return value == at->second.end() ? std::string() : value->second;
        }

        // The languages the launcher found on the disc ("en,fr,de"); one it does not know is not offered.
        std::vector<Choice> OnDisc(const LauncherConfig& config, const std::string& game, const char* key)
        {
            const std::string list = "," + Get(config, game, key) + ",";
            std::vector<Choice> found;
            for (const Choice& language : Languages)
                if (list.find("," + language.value + ",") != std::string::npos)
                    found.push_back(language);
            return found;
        }

        std::vector<Choice> OffOn(bool offered)
        {
            return offered ? std::vector<Choice>{ { "0", "Off", "Non" }, { "1", "On", "Oui" } } : std::vector<Choice>{};
        }
    }

    const char* KeyOf(Id id) { return Keys[size_t(id)].key; }

    Row Read(Id id, const LauncherConfig& config, const std::string& game, const Offer& offer)
    {
        const Key& key = Keys[size_t(id)];
        std::string saved = Get(config, SectionOf(key, game), key.key);
        if (saved.empty())
            saved = key.fallback;
        Row row;
        switch (id)
        {
        case Id::Language:
            row.choices = OnDisc(config, game, "disc_text_languages");
            if (saved.empty())
                saved = offer.language;
            break;
        case Id::Voices:
            if (offer.voices)
                row.choices = OnDisc(config, game, "disc_voice_languages");
            if (row.choices.size() > 1)
                row.choices.insert(row.choices.begin(), { "", "Same as text", "Comme le texte" });
            break;
        case Id::Controllers:
        {
            row.choices = { { "auto", "Automatic", "Automatique" }, { "separated", "Separated", "Séparés" } };
            // The two-player entries of an older version, as the launcher reads them.
            const std::string player = Get(config, "input", "keyboard_player");
            if (saved == "auto" && (player == "player1" || player == "player2"))
                saved = "separated";
            break;
        }
        case Id::ButtonPictures:
            row.choices = { { "auto", "Automatic", "Automatique" }, { "xbox360", "Xbox 360", "Xbox 360" },
                { "xboxone", "Xbox One / Series", "Xbox One / Series" },
                { "playstation", "PlayStation", "PlayStation" }, { "nintendo", "Nintendo", "Nintendo" },
                { "keyboard", "Keyboard", "Clavier" } };
            if (saved == "xbox")
                saved = "xboxone";
            break;
        case Id::Nightmare: row.choices = OffOn(offer.nightmare); break;
        case Id::FourPlayers: row.choices = OffOn(offer.fourPlayers); break;
        case Id::SharePickups: row.choices = OffOn(offer.sharePickups); break;
        case Id::WindowSize:
            if (!offer.window)
                break;
            row.choices = { { "", "Last used", "La dernière" }, { "1280x720" }, { "1600x900" }, { "1920x1080" },
                { "2560x1440" } };
            if (windowsize::Size size; !windowsize::Parse(saved, size))
                saved.clear();
            else if (saved = windowsize::Format(size);
                std::ranges::find(row.choices, saved, &Choice::value) == row.choices.end())
                row.choices.push_back({ saved }); // the launcher's Custom
            break;
        case Id::PortalMode:
            row.choices = { { "auto", "Automatic", "Automatique" }, { "emulated", "Virtual", "Virtuel" },
                { "real", "Real", "Vrai" } };
            if (saved == "hid" || saved == "usb") // an older version's
                saved = "real";
            break;
        case Id::PortalOutput:
            if (!offer.portalOutput)
                break;
            row.choices = { { "", "Game sound", "Son du jeu" } };
            for (const std::string& output : offer.outputs)
                if (std::ranges::find(row.choices, output, &Choice::value) == row.choices.end())
                    row.choices.push_back({ output });
            if (std::ranges::find(row.choices, saved, &Choice::value) == row.choices.end())
                row.choices.push_back({ saved }); // not connected now
            break;
        case Id::AutoOpen:
        case Id::KeepCopies:
        case Id::ShareCollection: row.choices = OffOn(true); break;
        case Id::Count: break;
        }
        const auto at = std::ranges::find(row.choices, saved, &Choice::value);
        row.at = at == row.choices.end() ? 0 : int(at - row.choices.begin());
        return row;
    }

    void Write(Id id, LauncherConfig& config, const std::string& game, const std::string& value)
    {
        const Key& key = Keys[size_t(id)];
        auto& section = config[SectionOf(key, game)];
        if (value.empty())
            section.erase(key.key);
        else
            section[key.key] = value;
        if (id == Id::Controllers)
            section["keyboard_player"] = "shared"; // clears an older version's two-player entry
    }
}
