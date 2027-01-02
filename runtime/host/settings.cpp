#include "host/settings.h"
#include "host/cheats.h"
#include "host/env.h"
#include "netplay/session_settings.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <atomic>
#include <optional>
#include <fmt/format.h>

const KeyAction g_keyActions[22] = {
    { "a", "Space" },
    { "b", "X" },
    { "x", "C" },
    { "y", "V" },
    { "start", "Return" },
    { "back", "Backspace" },
    { "lb", "Q" },
    { "rb", "E" },
    { "lt", "1" },
    { "rt", "3" },
    { "left_up", "W" },
    { "left_down", "S" },
    { "left_left", "A" },
    { "left_right", "D" },
    { "right_up", "I" },
    { "right_down", "K" },
    { "right_left", "J" },
    { "right_right", "L" },
    { "dpad_up", "Up" },
    { "dpad_down", "Down" },
    { "dpad_left", "Left" },
    { "dpad_right", "Right" },
};

bool KeyValue(const std::string& value)
{
    return value == "none" || SDL_GetScancodeFromName(value.c_str()) != SDL_SCANCODE_UNKNOWN;
}

namespace
{
    bool g_skipIntroMovies = false;
    bool g_sharePickups = true;
    bool g_fourPlayers = false;
    std::atomic<bool> g_fpsAutoFallback{ true };
    std::atomic<uint32_t> g_hudEdge{ 0 };

    bool ParseNumber(const std::string& text, uint32_t& value)
    {
        auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        return error == std::errc() && end == text.data() + text.size() && !text.empty();
    }

    // Each setter checks one value and reports where it came from when it is wrong.
    struct Setter
    {
        RuntimeSettings& s;
        std::vector<std::string>& warnings;

        bool Warn(const std::string& source, const std::string& key, const std::string& value, const char* expected)
        {
            warnings.push_back(fmt::format("{}: {}={} is not {}; ignored", source, key, value, expected));
            return false;
        }

        // A list with an unknown name is ignored whole, like any other wrong value.
        void Cheats(const std::string& source, const std::string& value)
        {
            std::string unknown;
            const uint32_t mask = cheats::Parse(value, &unknown);
            if (unknown.empty())
                s.cheats = mask;
            else
                Warn(source, "cheats", value, "a list of cheats (gold, invincible, levels, gates, revive)");
        }

        bool CheatFactor(const std::string& source, const std::string& key, const std::string& value, uint32_t& target)
        {
            const std::optional<uint32_t> factor = cheats::ParseMultiplier(value);
            if (!factor)
                return Warn(source, key, value, "0, 1, 2, 5 or 10");
            target = *factor;
            return true;
        }

        // The one setting for both, up to 0.10.3.
        void CheatMultiplier(const std::string& source, const std::string& value)
        {
            if (CheatFactor(source, "cheat_multiplier", value, s.cheatXp))
                s.cheatGold = s.cheatXp;
        }

        bool Scale(const std::string& source, const std::string& value)
        {
            uint32_t n = 0;
            if (value != "auto" && (!ParseNumber(value, n) || n < 1 || n > 10))
                return Warn(source, "resolution_scale", value, "auto or 1 to 10");
            s.resolutionScale = n;
            return true;
        }

        // Empty: not chosen (window_size then means the last size).
        bool WindowSize(const std::string& source, const char* key, const std::string& value, windowsize::Size& out)
        {
            windowsize::Size size;
            if (!value.empty() && !windowsize::Parse(value, size))
                return Warn(source, key, value, "<width>x<height> or empty");
            out = size;
            return true;
        }

        bool Bool(const std::string& source, const char* key, const std::string& value, bool& out)
        {
            if (value != "0" && value != "1")
                return Warn(source, key, value, "0 or 1");
            out = value == "1";
            return true;
        }

        bool DebugScreen(const std::string& source, const std::string& value)
        {
            if (value != "0" && value != "1" && value != "2")
                return Warn(source, "debug_screen", value, "0 (off), 1 (compact) or 2 (full)");
            s.debugScreen = uint32_t(value[0] - '0');
            return true;
        }

        bool Aspect(const std::string& source, const std::string& value)
        {
            if (value != "auto" && value != "fill" && value != "16:9")
                return Warn(source, "aspect", value, "auto, fill or 16:9");
            s.aspectAuto = value != "16:9";
            s.aspectFill = value == "fill";
            return true;
        }

        bool EdgeSmoothing(const std::string& source, const std::string& value)
        {
            if (!edgesmoothing::Parse(value, s.edgeSmoothing))
                return Warn(source, "edge_smoothing", value, "auto, game, light or off");
            return true;
        }

        bool Upscaler(const std::string& source, const std::string& value, bool internal)
        {
            if (!upscalemode::ParseUpscaler(value, s.upscaler, internal))
                return Warn(source, "upscaler", value, "off, fsr1 or fsr3");
            return true;
        }

        bool FsrQuality(const std::string& source, const std::string& value)
        {
            if (!upscalemode::ParseQuality(value, s.fsrQuality))
                return Warn(
                    source, "fsr_quality", value, "native, quality, balanced, performance or ultra_performance");
            return true;
        }

        bool FrameGeneration(const std::string& source, const std::string& value)
        {
            if (value != "off" && value != "on" && value != "0" && value != "1")
                return Warn(source, "fsr_frame_generation", value, "off or on");
            s.fsrFrameGeneration = value == "on" || value == "1";
            return true;
        }

        bool GpuBackend(const std::string& source, const std::string& value)
        {
            if (!gpubackend::Parse(value, s.gpuBackend))
                return Warn(source, "gpu_backend", value, "d3d12 or vulkan");
            return true;
        }

        bool Anisotropy(const std::string& source, const std::string& value)
        {
            uint32_t n;
            if (!ParseNumber(value, n) || (n != 1 && n != 2 && n != 4 && n != 8 && n != 16))
                return Warn(source, "anisotropy", value, "1, 2, 4, 8 or 16");
            s.anisotropy = n;
            return true;
        }

        bool FpsLimit(const std::string& source, const std::string& value)
        {
            if (value == "display") // an older launcher's default: the display's refresh rate, up to 60
            {
                s.fpsLimit = 60;
                return true;
            }
            uint32_t n;
            if (!ParseNumber(value, n))
                return Warn(source, "fps_limit", value, "30 or 60");
            // 30 and 60, the game's own pacing. A limit above 60 and no limit (0), which older versions offered, are 60;
            // another number below 60 is 30.
            const uint32_t fps = n == 0 || n >= 60 ? 60 : 30;
            if (n != fps)
                warnings.push_back(
                    fmt::format("{}: fps_limit={}: the frame rate is 30 or 60, using {}", source, value, fps));
            s.fpsLimit = fps;
            return true;
        }

        bool Percent(const std::string& source, const char* key, const std::string& value, int low, int high, int& out)
        {
            uint32_t n;
            if (!ParseNumber(value, n) || n < uint32_t(low) || n > uint32_t(high))
                return Warn(source, key, value, fmt::format("a number from {} to {}", low, high).c_str());
            out = int(n);
            return true;
        }

        bool TouchStick(const std::string& source, const std::string& value)
        {
            if (value != "floating" && value != "fixed")
                return Warn(source, "touch_stick", value, "floating or fixed");
            s.touch.fixedStick = value == "fixed";
            return true;
        }

        bool Volume(const std::string& source, const std::string& value)
        {
            uint32_t n;
            if (!ParseNumber(value, n) || n > 100)
                return Warn(source, "volume", value, "a number from 0 to 100");
            s.volume = n;
            return true;
        }

        bool HudEdge(const std::string& source, const std::string& value)
        {
            uint32_t n;
            if (!ParseNumber(value, n) || n > 100)
                return Warn(source, "hud_edge", value, "a number from 0 to 100");
            s.hudEdge = n;
            return true;
        }

        bool Speakers(const std::string& source, const std::string& value)
        {
            if (!speakers::Parse(value, s.speakers))
                return Warn(source, "speakers", value, "auto, stereo or 5.1");
            return true;
        }

        bool Device(const std::string& source, const std::string& value)
        {
            // keyboard and gamepad: before 0.10.0, read as auto (host/player_devices.h)
            if (value != "auto" && value != "separated" && value != "keyboard" && value != "gamepad")
                return Warn(source, "device", value, "auto or separated");
            s.inputDevice = value;
            return true;
        }

        bool KeyboardPlayer(const std::string& source, const std::string& value)
        {
            if (value != "shared" && value != "player1" && value != "player2")
                return Warn(source, "keyboard_player", value, "shared, player1 or player2");
            s.keyboardPlayer = value;
            return true;
        }

        bool Glyphs(const std::string& source, const std::string& value)
        {
            if (value != "auto" && value != "xbox" && value != "xbox360" && value != "xboxone" &&
                value != "playstation" && value != "nintendo" && value != "keyboard")
                return Warn(source, "glyphs", value, "auto, xbox, xbox360, xboxone, playstation, nintendo or keyboard");
            s.glyphs = value;
            return true;
        }

        bool Key(const std::string& source, const std::string& action, const std::string& value)
        {
            for (size_t i = 0; i < std::size(g_keyActions); i++)
            {
                if (action != g_keyActions[i].name)
                    continue;
                if (!KeyValue(value))
                    return Warn(source, "key_" + action, value, "an SDL key name or none");
                s.keys[i] = value;
                return true;
            }
            warnings.push_back(fmt::format("{}: no keyboard action \"{}\"; ignored", source, action));
            return false;
        }

        // mouse_<action>=<mouse name>|none (host/mouse.h).
        bool Mouse(const std::string& source, const std::string& action, const std::string& value)
        {
            for (size_t i = 0; i < std::size(g_keyActions); i++)
            {
                if (action != g_keyActions[i].name)
                    continue;
                mouse::Button button;
                if (!mouse::FromName(value, button))
                    return Warn(source, "mouse_" + action, value, "a mouse button (Mouse Left, Wheel Up...) or none");
                s.mouse.stored[i] = button;
                s.mouse.set[i] = true;
                return true;
            }
            warnings.push_back(fmt::format("{}: no action \"{}\" for the mouse; ignored", source, action));
            return false;
        }

        // key_toybox, key_toybox_add, key_toybox_clear, key_toybox_takeoff: the Toy Box's keys; key_screens.
        bool ToyboxKey(const std::string& source, const std::string& name, const std::string& value)
        {
            static const char* const Names[] = { "key_toybox", "key_toybox_add", "key_toybox_clear",
                "key_toybox_takeoff", "key_screens" };
            for (size_t i = 0; i < std::size(Names); i++)
            {
                if (name != Names[i])
                    continue;
                if (!KeyValue(value))
                    return Warn(source, name, value, "an SDL key name or none");
                s.toyboxKeys[i] = value;
                if (i == 0)
                    s.toyboxTab = false;
                return true;
            }
            return false;
        }

        // pad_<button>=<button>|none: the pad button `button` does the job of the named one.
        bool Pad(const std::string& source, const std::string& button, const std::string& value)
        {
            const int from = PadSourceIndex(button), to = PadButtonIndex(value);
            if (from < 0)
            {
                warnings.push_back(fmt::format("{}: no pad button \"{}\"; ignored", source, button));
                return false;
            }
            if (to < 0 && value != "none")
                return Warn(source, "pad_" + button, value, "a pad button or none");
            s.padMap.target[from] = int8_t(to);
            return true;
        }

        bool Rumble(const std::string& source, int player, const std::string& value)
        {
            if (value != "off" && value != "low" && value != "normal" && value != "strong")
                return Warn(source, player == 0 ? "rumble_p1" : "rumble_p2", value, "off, low, normal or strong");
            s.rumble[player] = value;
            return true;
        }
    };

    const std::map<std::string, std::string>& SettingsSection(const LauncherConfig& config, const char* name)
    {
        static const std::map<std::string, std::string> empty;
        auto it = config.find(name);
        return it != config.end() ? it->second : empty;
    }

    void ParseVideoSetting(const std::string& key, const std::string& value, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        if (key == "resolution_scale")
            set.Scale(file, value);
        else if (key == "aspect")
            set.Aspect(file, value);
        else if (key == "vsync")
            set.Bool(file, "vsync", value, s.vsync);
        else if (key == "fullscreen")
            set.Bool(file, "fullscreen", value, s.fullscreen);
        else if (key == "window_size")
            set.WindowSize(file, "window_size", value, s.windowSize);
        else if (key == "window_last")
            set.WindowSize(file, "window_last", value, s.windowLast);
        else if (key == "anisotropy")
            set.Anisotropy(file, value);
        else if (key == "fps_auto_fallback")
            s.fpsAutoFallbackSet |= set.Bool(file, "fps_auto_fallback", value, s.fpsAutoFallback);
        else if (key == "fps_limit")
            set.FpsLimit(file, value);
        else if (key == "skip_intro_movies")
            set.Bool(file, "skip_intro_movies", value, s.skipIntroMovies);
        else if (key == "debug_screen")
            set.DebugScreen(file, value);
        else if (key == "show_fps")
            set.Bool(file, "show_fps", value, s.showFps);
        else if (key == "reduce_motion")
            set.Bool(file, "reduce_motion", value, s.reduceMotion);
        else if (key == "texture_dump")
            set.Bool(file, "texture_dump", value, s.textureDump);
        else if (key == "texture_packs")
            set.Bool(file, "texture_packs", value, s.texturePacks);
        else if (key == "original_resolution")
            set.Bool(file, "original_resolution", value, s.originalResolution);
        else if (key == "edge_smoothing")
            set.EdgeSmoothing(file, value);
        else if (key == "upscaler")
            set.Upscaler(file, value, false);
        else if (key == "fsr_quality")
            set.FsrQuality(file, value);
        else if (key == "fsr_frame_generation")
            set.FrameGeneration(file, value);
        else if (key == "gpu_backend")
            set.GpuBackend(file, value);
    }

    void ParseAudioSettings(const std::map<std::string, std::string>& section, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        for (const auto& [key, value] : section)
            if (key == "volume")
                set.Volume(file, value);
            else if (key == "portal_sound")
                set.Bool(file, "portal_sound", value, s.portalSound);
            else if (key == "portal_sound_device")
                s.portalSoundDevice = value;
            else if (key == "speakers")
                set.Speakers(file, value);
    }

    void ParseSharedInputSettings(const std::map<std::string, std::string>& section, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        for (const auto& [key, value] : section)
        {
            if (key == "device")
                set.Device(file, value);
            else if (key == "gamepad")
                s.gamepad = value;
            else if (key == "glyphs")
                set.Glyphs(file, value);
            else if (key == "keyboard_player")
                set.KeyboardPlayer(file, value);
            else if (key == "mouse")
                set.Bool(file, "mouse", value, s.mouse.enabled);
            else if (key.starts_with("mouse_"))
                set.Mouse(file, key.substr(6), value);
            else if (key.starts_with("key_toybox") || key == "key_screens")
                set.ToyboxKey(file, key, value);
            else if (key.starts_with("key_"))
                set.Key(file, key.substr(4), value);
            else if (key == "touch")
                set.Bool(file, "touch", value, s.touch.enabled);
            else if (key == "touch_size")
                set.Percent(file, "touch_size", value, 50, 150, s.touch.size);
            else if (key == "touch_opacity")
                set.Percent(file, "touch_opacity", value, 10, 100, s.touch.opacity);
            else if (key == "touch_stick")
                set.TouchStick(file, value);
            else if (int action = toybox::pad::Line(key); action >= 0)
                s.toyboxPad.buttons[size_t(action)] = toybox::pad::Parse(action, value);
            else if (key.starts_with("pad_"))
                set.Pad(file, key.substr(4), value);
            else if (key == "rumble_p1")
                set.Rumble(file, 0, value);
            else if (key == "rumble_p2")
                set.Rumble(file, 1, value);
        }
    }

    void ParseGameInputSettings(const std::map<std::string, std::string>& section, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        for (const auto& [key, value] : section)
        {
            if (key == "mouse")
                set.Bool(file, "mouse", value, s.mouse.enabled);
            else if (key.starts_with("mouse_"))
                set.Mouse(file, key.substr(6), value);
            else if (key.starts_with("key_"))
                set.Key(file, key.substr(4), value);
            else if (key.starts_with("pad_") && toybox::pad::Line(key) < 0)
                set.Pad(file, key.substr(4), value);
            else if (key == "rumble_p1")
                set.Rumble(file, 0, value);
            else if (key == "rumble_p2")
                set.Rumble(file, 1, value);
        }
    }

    void ParsePortalSettings(const std::map<std::string, std::string>& section, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        for (const auto& [key, value] : section)
        {
            if (key == "toybox_auto_open")
                set.Bool(file, "toybox_auto_open", value, s.toyboxAutoOpen);
            else if (key == "keep_real_copies")
                set.Bool(file, "keep_real_copies", value, s.keepRealCopies);
        }
    }

    void ParseCollectionSettings(const std::map<std::string, std::string>& section, Setter& set)
    {
        if (auto it = section.find("share"); it != section.end())
            set.Bool("launcher.ini", "share", it->second, set.s.shareCollection);
    }

    void ParseGameSettings(const std::map<std::string, std::string>& game, Setter& set)
    {
        RuntimeSettings& s = set.s;
        const char* file = "launcher.ini";
        if (auto it = game.find("language"); it != game.end())
            s.language = it->second;
        if (auto it = game.find("voice_language"); it != game.end())
            s.voiceLanguage = it->second;
        if (auto it = game.find("nightmare_from_start"); it != game.end())
            set.Bool(file, "nightmare_from_start", it->second, s.nightmareFromStart);
        if (auto it = game.find("share_pickups"); it != game.end())
            set.Bool(file, "share_pickups", it->second, s.sharePickups);
        if (auto it = game.find("four_players"); it != game.end())
            set.Bool(file, "four_players", it->second, s.fourPlayers);
        if (auto it = game.find("hud_edge"); it != game.end())
            set.HudEdge(file, it->second);
        if (auto it = game.find("cheats"); it != game.end())
            set.Cheats(file, it->second);
        if (auto it = game.find("cheat_multiplier"); it != game.end())
            set.CheatMultiplier(file, it->second);
        if (auto it = game.find("cheat_xp"); it != game.end())
            set.CheatFactor(file, "cheat_xp", it->second, s.cheatXp);
        if (auto it = game.find("cheat_gold"); it != game.end())
            set.CheatFactor(file, "cheat_gold", it->second, s.cheatGold);
        if (auto it = game.find("hd_textures"); it != game.end())
            set.Bool(file, "hd_textures", it->second, s.hdTextures);
    }

    void ParseFileSettings(const LauncherConfig& config, const std::string& gameSection, Setter& set)
    {
        for (const auto& [key, value] : SettingsSection(config, "video"))
            ParseVideoSetting(key, value, set);
        // Per-game sections win over the shared sections when starting without the launcher.
        for (const auto& [key, value] : SettingsSection(config, (gameSection + ".video").c_str()))
            ParseVideoSetting(key, value, set);
        ParseAudioSettings(SettingsSection(config, "audio"), set);
        ParseAudioSettings(SettingsSection(config, (gameSection + ".audio").c_str()), set);
        ParseSharedInputSettings(SettingsSection(config, "input"), set);
        ParseGameInputSettings(SettingsSection(config, (gameSection + ".input").c_str()), set);
        ParsePortalSettings(SettingsSection(config, "portal"), set);
        ParseCollectionSettings(SettingsSection(config, "collection"), set);
        ParseGameSettings(SettingsSection(config, gameSection.c_str()), set);
    }

    void ParseEnvironmentSettings(const GetEnv& getEnv, Setter& set)
    {
        RuntimeSettings& s = set.s;
        if (const char* value = arkeyanenv::Get("ARKEYAN_LANGUAGE", getEnv))
            s.language = value;
        // An online session's scale for a PC whose GPU holds the frame rate back (the launcher's room): this run only,
        // never written to the settings.
        if (const char* value = arkeyanenv::Get("ARKEYAN_RESOLUTION_SCALE", getEnv))
            set.Scale("ARKEYAN_RESOLUTION_SCALE", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_VOICE_LANGUAGE", getEnv))
            s.voiceLanguage = value;
        if (const char* value = arkeyanenv::Get("ARKEYAN_NIGHTMARE_FROM_START", getEnv))
            set.Bool("ARKEYAN_NIGHTMARE_FROM_START", "nightmare_from_start", value, s.nightmareFromStart);
        if (const char* value = arkeyanenv::Get("ARKEYAN_SHARE_PICKUPS", getEnv))
            set.Bool("ARKEYAN_SHARE_PICKUPS", "share_pickups", value, s.sharePickups);
        if (const char* value = arkeyanenv::Get("ARKEYAN_FOUR_PLAYERS", getEnv))
            set.Bool("ARKEYAN_FOUR_PLAYERS", "four_players", value, s.fourPlayers);
        if (const char* value = arkeyanenv::Get("ARKEYAN_HUD_EDGE", getEnv))
            set.HudEdge("ARKEYAN_HUD_EDGE", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_CHEATS", getEnv))
            set.Cheats("ARKEYAN_CHEATS", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_CHEAT_MULTIPLIER", getEnv))
            set.CheatMultiplier("ARKEYAN_CHEAT_MULTIPLIER", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_CHEAT_XP", getEnv))
            set.CheatFactor("ARKEYAN_CHEAT_XP", "cheat_xp", value, s.cheatXp);
        if (const char* value = arkeyanenv::Get("ARKEYAN_CHEAT_GOLD", getEnv))
            set.CheatFactor("ARKEYAN_CHEAT_GOLD", "cheat_gold", value, s.cheatGold);
        if (const char* value = arkeyanenv::Get("ARKEYAN_TOYBOX_AUTO_OPEN", getEnv))
            set.Bool("ARKEYAN_TOYBOX_AUTO_OPEN", "toybox_auto_open", value, s.toyboxAutoOpen);
        if (const char* value = arkeyanenv::Get("ARKEYAN_KEEP_REAL_COPIES", getEnv))
            set.Bool("ARKEYAN_KEEP_REAL_COPIES", "keep_real_copies", value, s.keepRealCopies);
        if (const char* value = arkeyanenv::Get("ARKEYAN_SHARE_COLLECTION", getEnv))
            set.Bool("ARKEYAN_SHARE_COLLECTION", "share", value, s.shareCollection);
        if (const char* value = arkeyanenv::Get("ARKEYAN_SPEAKERS", getEnv))
            set.Speakers("ARKEYAN_SPEAKERS", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_UPSCALER", getEnv))
            set.Upscaler("ARKEYAN_UPSCALER", value, true);
        if (const char* value = arkeyanenv::Get("ARKEYAN_FSR_QUALITY", getEnv))
            set.FsrQuality("ARKEYAN_FSR_QUALITY", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_FSR_FRAME_GENERATION", getEnv))
            set.FrameGeneration("ARKEYAN_FSR_FRAME_GENERATION", value);
        if (const char* value = arkeyanenv::Get("ARKEYAN_TEXTURE_DUMP", getEnv))
            set.Bool("ARKEYAN_TEXTURE_DUMP", "ARKEYAN_TEXTURE_DUMP", value, s.textureDump);
        if (const char* value = arkeyanenv::Get("ARKEYAN_TEXTURE_PACKS", getEnv))
            set.Bool("ARKEYAN_TEXTURE_PACKS", "ARKEYAN_TEXTURE_PACKS", value, s.texturePacks);
        if (const char* value = arkeyanenv::Get("ARKEYAN_HD_TEXTURES", getEnv))
            set.Bool("ARKEYAN_HD_TEXTURES", "ARKEYAN_HD_TEXTURES", value, s.hdTextures);
    }

    struct CommandLine
    {
        int argc;
        char** argv;
        std::string& error;
        int index = 1;
        std::string option{};
        std::string value{};
        bool inlineValue = false;

        void ReadOption()
        {
            option = argv[index];
            value.clear();
            inlineValue = false;
            if (size_t equals = option.find('='); option.starts_with("--") && equals != std::string::npos)
            {
                value = option.substr(equals + 1);
                option.resize(equals);
                inlineValue = true;
            }
        }

        bool TakeValue()
        {
            if (inlineValue)
                return true;
            if (index + 1 >= argc)
            {
                error = option + " needs a value (see --help)";
                return false;
            }
            value = argv[++index];
            return true;
        }
    };

    // An empty result leaves the option to another group; false stops parsing on a missing or malformed value.
    std::optional<bool> ParseVideoOption(CommandLine& line, Setter& set)
    {
        const std::string& option = line.option;
        const std::string& value = line.value;
        RuntimeSettings& s = set.s;
        const char* cli = "command line";
        if (option == "--scale")
        {
            if (!line.TakeValue())
                return false;
            set.Scale(cli, value);
        }
        else if (option == "--aspect")
        {
            if (!line.TakeValue())
                return false;
            set.Aspect(cli, value);
        }
        else if (option == "--vsync")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "vsync", value, s.vsync);
        }
        else if (option == "--anisotropy")
        {
            if (!line.TakeValue())
                return false;
            set.Anisotropy(cli, value);
        }
        else if (option == "--fps-limit")
        {
            if (!line.TakeValue())
                return false;
            set.FpsLimit(cli, value);
        }
        else if (option == "--texture-dump")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "texture_dump", value, s.textureDump);
        }
        else if (option == "--texture-packs")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "texture_packs", value, s.texturePacks);
        }
        else if (option == "--original-resolution")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "original_resolution", value, s.originalResolution);
        }
        else if (option == "--edge-smoothing")
        {
            if (!line.TakeValue())
                return false;
            set.EdgeSmoothing(cli, value);
        }
        else
            return std::nullopt;
        return true;
    }

    std::optional<bool> ParseInputOption(CommandLine& line, Setter& set)
    {
        const std::string& option = line.option;
        const std::string& value = line.value;
        RuntimeSettings& s = set.s;
        const char* cli = "command line";
        std::string& error = line.error;
        if (option == "--input")
        {
            if (!line.TakeValue())
                return false;
            set.Device(cli, value);
        }
        else if (option == "--gamepad")
        {
            if (!line.TakeValue())
                return false;
            s.gamepad = value;
        }
        else if (option == "--keyboard-player")
        {
            if (!line.TakeValue())
                return false;
            set.KeyboardPlayer(cli, value);
        }
        else if (option == "--glyphs")
        {
            if (!line.TakeValue())
                return false;
            set.Glyphs(cli, value);
        }
        else if (option == "--key")
        {
            if (!line.TakeValue())
                return false;
            size_t equals = value.find('=');
            if (equals == std::string::npos)
            {
                error = "--key takes <action>=<key>, e.g. --key a=Space";
                return false;
            }
            set.Key(cli, value.substr(0, equals), value.substr(equals + 1));
        }
        else if (option == "--pad")
        {
            if (!line.TakeValue())
                return false;
            size_t equals = value.find('=');
            if (equals == std::string::npos)
            {
                error = "--pad takes <button>=<button>, e.g. --pad rb=b";
                return false;
            }
            set.Pad(cli, value.substr(0, equals), value.substr(equals + 1));
        }
        else if (option == "--rumble")
        {
            if (!line.TakeValue())
                return false;
            set.Rumble(cli, 0, value);
            set.Rumble(cli, 1, value);
        }
        else
            return std::nullopt;
        return true;
    }

    std::optional<bool> ParseGameOption(CommandLine& line, Setter& set)
    {
        const std::string& option = line.option;
        const std::string& value = line.value;
        RuntimeSettings& s = set.s;
        const char* cli = "command line";
        if (option == "--language")
        {
            if (!line.TakeValue())
                return false;
            s.language = value;
        }
        else if (option == "--voice-language")
        {
            if (!line.TakeValue())
                return false;
            s.voiceLanguage = value;
        }
        else if (option == "--nightmare-from-start")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "nightmare_from_start", value, s.nightmareFromStart);
        }
        else if (option == "--share-pickups")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "share_pickups", value, s.sharePickups);
        }
        else if (option == "--four-players")
        {
            if (!line.TakeValue())
                return false;
            set.Bool(cli, "four_players", value, s.fourPlayers);
        }
        else if (option == "--hud-edge")
        {
            if (!line.TakeValue())
                return false;
            set.HudEdge(cli, value);
        }
        else if (option == "--cheats")
        {
            if (!line.TakeValue())
                return false;
            set.Cheats(cli, value);
        }
        else if (option == "--cheat-multiplier")
        {
            if (!line.TakeValue())
                return false;
            set.CheatMultiplier(cli, value);
        }
        else if (option == "--cheat-xp")
        {
            if (!line.TakeValue())
                return false;
            set.CheatFactor(cli, "cheat_xp", value, s.cheatXp);
        }
        else if (option == "--cheat-gold")
        {
            if (!line.TakeValue())
                return false;
            set.CheatFactor(cli, "cheat_gold", value, s.cheatGold);
        }
        else
            return std::nullopt;
        return true;
    }

    bool ParseCommandLine(int argc, char** argv, Setter& set, std::string& error)
    {
        RuntimeSettings& s = set.s;
        CommandLine line{ argc, argv, error };
        for (; line.index < argc; line.index++)
        {
            line.ReadOption();
            const std::string& option = line.option;
            if (option == "--help" || option == "-h")
                s.help = true;
            else if (option == "--version")
                s.version = true;
            else if (option == "--list-gamepads")
                s.listGamepads = true;
            else if (option == "--portal-probe")
                s.portalProbe = true;
            else if (option == "--portal-toys")
                s.portalToys = true;
            else if (option == "--fullscreen")
                s.fullscreen = true;
            else if (option == "--windowed")
                s.fullscreen = false;
            else if (auto video = ParseVideoOption(line, set); video.has_value())
            {
                if (!*video)
                    return false;
            }
            else if (auto input = ParseInputOption(line, set); input.has_value())
            {
                if (!*input)
                    return false;
            }
            else if (auto game = ParseGameOption(line, set); game.has_value())
            {
                if (!*game)
                    return false;
            }
            else if (!option.starts_with("--"))
                s.arguments.push_back(argv[line.index]);
            else
            {
                error = "unknown option " + option + " (see --help)";
                return false;
            }
        }
        return true;
    }
}

bool ParseSettings(const LauncherConfig& config, const std::string& gameSection, const GetEnv& getEnv, int argc,
    char** argv, RuntimeSettings& settings, std::vector<std::string>& warnings, std::string& error)
{
    Setter set{ settings, warnings };
    for (size_t i = 0; i < std::size(g_keyActions); i++)
        settings.keys[i] = g_keyActions[i].defaultKey;

    ParseFileSettings(config, gameSection, set);
    ParseEnvironmentSettings(getEnv, set);
    if (!ParseCommandLine(argc, argv, set, error))
        return false;
    if (arkeyanenv::Get("ARKEYAN_NETPLAY_HOST", getEnv) || arkeyanenv::Get("ARKEYAN_NETPLAY_JOIN", getEnv))
    {
        if (const uint32_t fps = netplay::SessionFrameRate(arkeyanenv::Get("ARKEYAN_NETPLAY_FPS", getEnv)))
            settings.fpsLimit = fps;
        settings.aspectAuto = settings.aspectFill = false;
        settings.fpsAutoFallback = false;
        settings.fpsAutoFallbackSet = true;
        settings.nightmareFromStart = false;
        settings.sharePickups = true;
        settings.cheats = 0;
        settings.cheatXp = settings.cheatGold = 1; // local only: both games must earn the same
        settings.skipIntroMovies = false;
        settings.hudEdge = 0; // the panels' matrices are in the checked guest state
    }
    g_skipIntroMovies = settings.skipIntroMovies;
    g_sharePickups = settings.sharePickups;
    g_fourPlayers = settings.fourPlayers;
    g_hudEdge.store(settings.hudEdge);
    SetFpsAutoFallback(settings.fpsAutoFallback);
    return true;
}

bool FpsAutoFallback() { return g_fpsAutoFallback.load(); }
void SetFpsAutoFallback(bool enabled) { g_fpsAutoFallback.store(enabled); }

bool SkipIntroMovies() { return g_skipIntroMovies; }

bool SharePickups() { return g_sharePickups; }

bool FourPlayers() { return g_fourPlayers; }

uint32_t HudEdge() { return g_hudEdge.load(); }
void SetHudEdge(uint32_t percent) { g_hudEdge.store(percent > 100 ? 100 : percent); }

std::string SettingsHelp(const char* program)
{
    std::string text = fmt::format(
        "usage: {} [options] [<disc image .iso>]\n"
        "\n"
        "Options override launcher.ini ([video], [input], the game's language keys) and the SSA_* variables.\n"
        "\n"
        "  --scale <auto|1-10>         render the 3D at this multiple of 1120x704 (default auto: 1 on integrated\n"
        "                              GPUs, 2 on discrete GPUs and Apple silicon)\n"
        "  --aspect <auto|fill|16:9>   auto: a window wider than 16:9 shows more to the sides (default); fill: auto,\n"
        "                              and a narrower window is covered, the sides cut; 16:9: the game's own picture,\n"
        "                              with bars on a wider window\n"
        "  --vsync <0|1>               wait for the display's refresh (default 1)\n"
        "  --fullscreen, --windowed    desktop fullscreen or a window (default windowed)\n"
        "  --anisotropy <1|2|4|8|16>   anisotropic texture filtering (default 1)\n"
        "  --fps-limit <n>             30 or 60 (experimental); 0 and more than 60 mean 60\n"
        "  --texture-dump <0|1>        write the game's textures as DDS files (default 0; "
        "docs/runtime/gpu/texture_packs.md)\n"
        "  --texture-packs <0|1>       use the replacement textures of the textures folder (default 1)\n"
        "  --original-resolution <0|1> Swap Force: the console's 3D at 81 % of the frame, stretched (default 0: the "
        "3D\n"
        "                              at the frame's size)\n"
        "  --edge-smoothing <auto|game|light|off>\n"
        "                              the game's FXAA pass (Swap Force, Trap Team): game keeps it, light filters\n"
        "                              only strong edges, off draws a plain copy (default auto: light from\n"
        "                              resolution scale 2, game at 1)\n"
        "  --input <auto|keyboard|gamepad>\n"
        "                              what the game listens to (default auto: keyboard and gamepad)\n"
        "  --gamepad <key>             the gamepad to use (see --list-gamepads; default the first one)\n"
        "  --keyboard-player <shared|player1|player2>\n"
        "                              the keyboard and the mouse: with the first gamepad on Player 1 (default\n"
        "                              shared), or a player of their own, the first gamepad the other one\n"
        "  --key <action>=<key>        keyboard binding, SDL key names (e.g. --key a=Space)\n"
        "  --pad <button>=<button>     the first pad button does the job of the second (e.g. --pad rb=b; none: "
        "nothing)\n"
        "  --rumble <off|low|normal|strong>\n"
        "                              rumble strength, both players\n"
        "  --glyphs <auto|xbox|xbox360|xboxone|playstation|nintendo|keyboard>\n"
        "                              button glyphs shown by the game (default auto: the last device used)\n"
        "  --language <code>           text language: en fr de es it nl sv no da fi\n"
        "  --voice-language <code>     voice language, same codes\n"
        "  --nightmare-from-start <0|1>\n"
        "                              Swap Force, Trap Team, Imaginators: Nightmare before the story's end\n"
        "  --share-pickups <0|1>       Spyro's Adventure: gold, experience and food for every player (default 1)\n"
        "  --four-players <0|1>        Spyro's Adventure: Players 3 and 4 on this computer (default 0)\n"
        "  --hud-edge <0-100>          Spyro's Adventure: the players' panels toward the screen's corners (default 0)\n"
        "  --cheats <list>             gold, invincible, levels, gates, revive, comma-separated (none: off)\n"
        "  --cheat-xp <n>              XP gains times 0 (none), 1 (off), 2, 5 or 10; not online\n"
        "  --cheat-gold <n>            the same for the gold (--cheat-multiplier <n>: both)\n"
        "  --list-gamepads             print the connected gamepads and their key, then quit\n"
        "  --portal-probe              look for real portals, print one JSON line per portal, then quit\n"
        "  --portal-toys               read and write a real portal's toys for the launcher (JSON lines), no game\n"
        "  --help                      this text\n"
        "  --version                   print the version, then quit\n"
        "\n"
        "Keyboard actions and default keys:\n",
        program);
    for (const KeyAction& action : g_keyActions)
        text += fmt::format("  {:<12} {}\n", action.name, action.defaultKey);
    text += "(Escape also works as back.)\n\nPad sources for --pad:";
    for (int source = 0; source < PadSourceCount; source++)
        text += fmt::format(" {}", PadSourceName(source));
    text += "\n";
    return text;
}

std::string DescribeSettings(const RuntimeSettings& s)
{
    std::string keys;
    for (size_t i = 0; i < std::size(g_keyActions); i++)
        if (s.keys[i] != g_keyActions[i].defaultKey)
            keys += fmt::format("{}{}={}", keys.empty() ? "" : ",", g_keyActions[i].name, s.keys[i]);
    std::string padDescription;
    for (int i = 0; i < PadSourceCount; i++)
        if (s.padMap.target[i] != PadMap::DefaultTarget(i))
            padDescription += fmt::format("{}{}->{}", padDescription.empty() ? ", pad " : ",", PadSourceName(i),
                s.padMap.target[i] < 0 ? "none" : g_padButtons[s.padMap.target[i]]);
    if (s.rumble[0] != "normal" || s.rumble[1] != "normal")
        padDescription += fmt::format(", rumble {}/{}", s.rumble[0], s.rumble[1]);
    std::string scale = s.resolutionScale == 0 ? "auto"
                                               : fmt::format("{} ({}x{})", s.resolutionScale, 1120 * s.resolutionScale,
                                                     704 * s.resolutionScale);
    return fmt::format(
               "scale {}, vsync {}, {}, anisotropy {}, fps limit {}, intro movies {}, input {}, keyboard player {}, "
               "gamepad {}, keys {}, "
               "glyphs {}, language {}, voices {}{}{}",
               scale, s.vsync ? 1 : 0, s.fullscreen ? "fullscreen" : "windowed", s.anisotropy, s.fpsLimit,
               s.skipIntroMovies ? "skipped" : "played", s.inputDevice, s.keyboardPlayer,
               s.gamepad.empty() ? "first" : s.gamepad, keys.empty() ? "default" : keys, s.glyphs,
               s.language.empty() ? "game" : s.language, s.voiceLanguage.empty() ? "game" : s.voiceLanguage,
               s.toyboxAutoOpen ? "" : ", toybox auto-open off", padDescription) +
           fmt::format(", fps auto fallback {}", s.fpsAutoFallback ? "on" : "off") +
           (s.keepRealCopies ? ", real toy copies" : "") + (s.shareCollection ? ", shared collection" : "") +
           (s.aspectFill ? ", aspect fill" : "") + (s.aspectAuto ? "" : ", aspect 16:9") +
           (s.textureDump ? ", texture dump" : "") + (s.texturePacks ? "" : ", texture packs off") +
           (s.hdTextures ? "" : ", HD textures off") + (s.originalResolution ? ", original resolution" : "") +
           (s.edgeSmoothing != edgesmoothing::Auto
                   ? fmt::format(", edge smoothing {}", edgesmoothing::Name(s.edgeSmoothing))
                   : "") +
           (s.nightmareFromStart ? ", nightmare from the start" : "") + (s.sharePickups ? "" : ", pickups not shared") +
           (s.fourPlayers ? ", four players" : "") + (s.hudEdge != 0 ? fmt::format(", hud edge {}", s.hudEdge) : "") +
           (s.cheats != 0 ? ", cheats " + cheats::Format(s.cheats) : "") +
           (s.cheatXp != 1 ? fmt::format(", xp x{}", s.cheatXp) : "") +
           (s.cheatGold != 1 ? fmt::format(", gold x{}", s.cheatGold) : "") + (s.showFps ? ", fps counter" : "") +
           (s.debugScreen == 1      ? ", debug screen"
               : s.debugScreen == 2 ? ", debug screen full"
                                    : "") +
           (s.reduceMotion ? ", reduced motion" : "") + (s.volume != 100 ? fmt::format(", volume {}", s.volume) : "") +
           (s.portalSound ? "" : ", portal sound off") +
           (s.portalSoundDevice.empty() ? "" : fmt::format(", portal sound on \"{}\"", s.portalSoundDevice)) +
           (s.upscaler != upscalemode::Upscaler::Off
                   ? fmt::format(", upscaler {} {}", upscalemode::Name(s.upscaler), upscalemode::Name(s.fsrQuality))
                   : "") +
           (s.fsrFrameGeneration ? ", frame generation" : "") +
           (s.speakers != speakers::Auto ? fmt::format(", speakers {}", speakers::Name(s.speakers)) : "");
}
