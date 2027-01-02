// Checks the settings parser: launcher.ini, ARKEYAN_* variables (and the older SKY_* and SSA_* names) and the command line, and their precedence.
// usage: ArkeyanSettingsTest
#include "host/cheats.h"
#include "host/env.h"
#include "host/debug_screen.h"
#include "host/gamemenu.h"
#include "host/log_text.h"
#include "host/pad_map.h"
#include "host/settings.h"
#include "host/window_size.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    int g_checks = 0;
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    struct Run
    {
        RuntimeSettings settings;
        std::vector<std::string> warnings;
        std::string error;
        bool ok;
    };

    Run Parse(
        const LauncherConfig& config, const std::map<std::string, std::string>& env, std::vector<std::string> args)
    {
        Run run;
        std::vector<char*> argv{ const_cast<char*>("SSARecomp") };
        for (std::string& arg : args)
            argv.push_back(arg.data());
        auto getEnv = [&](const char* name) -> const char* {
            auto it = env.find(name);
            return it != env.end() ? it->second.c_str() : nullptr;
        };
        run.ok =
            ParseSettings(config, "ssa", getEnv, int(argv.size()), argv.data(), run.settings, run.warnings, run.error);
        return run;
    }

    size_t KeyIndex(const char* action)
    {
        for (size_t i = 0; i < std::size(g_keyActions); i++)
            if (std::string_view(g_keyActions[i].name) == action)
                return i;
        return 0;
    }

    struct SettingCase
    {
        std::string section;
        std::string key;
        std::string first;
        std::string second;
        std::string invalid;
        std::string expected;
        std::string option{};
        std::string environment{};
        bool perGame = true;
        std::string argumentPrefix{};
    };

    template <typename Read, typename Value>
    void CheckSetting(const SettingCase& test, Read read, Value firstValue, Value secondValue)
    {
        const auto defaults = Parse({}, {}, {}).settings;
        auto check = [&](const Run& run, const auto& value, const std::vector<std::string>& warnings) {
            CHECK(run.ok && run.error.empty());
            CHECK(read(run.settings) == value);
            CHECK(run.warnings == warnings);
        };
        auto warning = [&](const std::string& source, const std::string& key) {
            return std::vector<std::string>{ source + ": " + key + "=" + test.invalid + " is not " + test.expected +
                                             "; ignored" };
        };
        LauncherConfig config{ { test.section, { { test.key, test.first } } } };
        check(Parse(config, {}, {}), firstValue, {});
        config[test.section][test.key] = test.second;
        check(Parse(config, {}, {}), secondValue, {});
        if (!test.expected.empty())
        {
            config[test.section][test.key] = test.invalid;
            check(Parse(config, {}, {}), read(defaults), warning("launcher.ini", test.key));
        }
        config[test.section][test.key] = test.first;
        if (test.perGame)
        {
            config["ssa." + test.section][test.key] = test.second;
            config["giants." + test.section][test.key] = test.first;
            check(Parse(config, {}, {}), secondValue, {});
            if (!test.expected.empty())
            {
                config["ssa." + test.section][test.key] = test.invalid;
                check(Parse(config, {}, {}), firstValue, warning("launcher.ini", test.key));
            }
            config.erase("ssa." + test.section);
            config.erase("giants." + test.section);
        }
        std::map<std::string, std::string> env;
        if (!test.environment.empty())
        {
            const std::string tail = test.environment.substr(std::string_view("ARKEYAN_").size());
            const std::string sky = "SKY_" + tail, old = "SSA_" + tail;
            for (const auto& name : { old, sky, test.environment })
            {
                check(Parse(config, { { name, test.second } }, {}), secondValue, {});
                if (!test.expected.empty())
                {
                    const bool usesVariableKey =
                        test.key == "texture_dump" || test.key == "texture_packs" || test.key == "hd_textures";
                    check(Parse(config, { { name, test.invalid } }, {}), firstValue,
                        warning(test.environment, usesVariableKey ? test.environment : test.key));
                }
            }
            env = { { old, test.second }, { sky, test.second }, { test.environment, test.first } };
            check(Parse(config, env, {}), firstValue, {});
        }
        if (!test.option.empty())
        {
            check(Parse(config, env, { test.option, test.argumentPrefix + test.second }), secondValue, {});
            check(Parse(config, env, { test.option + "=" + test.argumentPrefix + test.second }), secondValue, {});
            check(
                Parse(config, env,
                    { test.option, test.argumentPrefix + test.first, test.option, test.argumentPrefix + test.second }),
                secondValue, {});
            if (!test.expected.empty())
                check(Parse(config, env, { test.option, test.argumentPrefix + test.invalid }), firstValue,
                    warning("command line", test.key));
            const auto missing = Parse(config, env, { test.option });
            CHECK(!missing.ok && missing.error == test.option + " needs a value (see --help)");
            CHECK(missing.warnings.empty() && read(missing.settings) == firstValue);
        }
    }

    template <typename Value>
    void CheckMember(const SettingCase& test, Value RuntimeSettings::* member, Value firstValue, Value secondValue)
    {
        CheckSetting(
            test, [member](const RuntimeSettings& settings) { return settings.*member; }, firstValue, secondValue);
    }

    void CheckScalarSettings()
    {
        CheckMember({ "video", "resolution_scale", "2", "4", "11", "auto or 1 to 10", "--scale" },
            &RuntimeSettings::resolutionScale, 2u, 4u);
        CheckMember({ "video", "aspect", "auto", "16:9", "wide", "auto, fill or 16:9", "--aspect" },
            &RuntimeSettings::aspectAuto, true, false);
        CheckMember({ "video", "anisotropy", "2", "16", "3", "1, 2, 4, 8 or 16", "--anisotropy" },
            &RuntimeSettings::anisotropy, 2u, 16u);
        CheckMember({ "video", "fps_limit", "60", "30", "bad", "30 or 60", "--fps-limit" }, &RuntimeSettings::fpsLimit,
            60u, 30u);
        CheckMember({ "video", "debug_screen", "1", "2", "3", "0 (off), 1 (compact) or 2 (full)" },
            &RuntimeSettings::debugScreen, 1u, 2u);
        CheckMember({ "video", "edge_smoothing", "game", "off", "bad", "auto, game, light or off", "--edge-smoothing" },
            &RuntimeSettings::edgeSmoothing, edgesmoothing::Game, edgesmoothing::Off);
        CheckMember({ "video", "upscaler", "off", "fsr1", "bad", "off, fsr1 or fsr3", "", "ARKEYAN_UPSCALER" },
            &RuntimeSettings::upscaler, upscalemode::Upscaler::Off, upscalemode::Upscaler::Fsr1);
        CheckMember({ "video", "fsr_quality", "native", "balanced", "bad",
                        "native, quality, balanced, performance or ultra_performance", "", "ARKEYAN_FSR_QUALITY" },
            &RuntimeSettings::fsrQuality, upscalemode::Quality::Native, upscalemode::Quality::Balanced);
        CheckMember(
            { "video", "fsr_frame_generation", "off", "on", "bad", "off or on", "", "ARKEYAN_FSR_FRAME_GENERATION" },
            &RuntimeSettings::fsrFrameGeneration, false, true);
        CheckMember({ "video", "gpu_backend", "d3d12", "vulkan", "bad", "d3d12 or vulkan" },
            &RuntimeSettings::gpuBackend, gpubackend::Backend::D3D12, gpubackend::Backend::Vulkan);
        CheckMember(
            { "audio", "volume", "25", "75", "101", "a number from 0 to 100" }, &RuntimeSettings::volume, 25u, 75u);
        CheckMember({ "ssa", "hud_edge", "40", "100", "101", "a number from 0 to 100", "--hud-edge", "ARKEYAN_HUD_EDGE",
                        false },
            &RuntimeSettings::hudEdge, 40u, 100u);
        CheckMember({ "audio", "speakers", "stereo", "5.1", "bad", "auto, stereo or 5.1", "", "ARKEYAN_SPEAKERS" },
            &RuntimeSettings::speakers, speakers::Stereo, speakers::Surround);
        CheckMember({ "input", "device", "separated", "gamepad", "mouse", "auto or separated", "--input", "", false },
            &RuntimeSettings::inputDevice, std::string("separated"), std::string("gamepad"));
        CheckMember({ "input", "keyboard_player", "player1", "player2", "player3", "shared, player1 or player2",
                        "--keyboard-player", "", false },
            &RuntimeSettings::keyboardPlayer, std::string("player1"), std::string("player2"));
        CheckMember({ "input", "glyphs", "xbox360", "keyboard", "bad",
                        "auto, xbox, xbox360, xboxone, playstation, nintendo or keyboard", "--glyphs", "", false },
            &RuntimeSettings::glyphs, std::string("xbox360"), std::string("keyboard"));
        // These strings are deliberately unrestricted, including empty and unrecognised values.
        CheckMember({ "input", "gamepad", "not-a-guid", "", "", "", "--gamepad", "", false }, &RuntimeSettings::gamepad,
            std::string("not-a-guid"), std::string());
        CheckMember({ "ssa", "language", "not-a-code", "", "", "", "--language", "ARKEYAN_LANGUAGE", false },
            &RuntimeSettings::language, std::string("not-a-code"), std::string());
        CheckMember(
            { "ssa", "voice_language", "not-a-code", "", "", "", "--voice-language", "ARKEYAN_VOICE_LANGUAGE", false },
            &RuntimeSettings::voiceLanguage, std::string("not-a-code"), std::string());
    }

    void CheckBooleanSettings()
    {
        struct BooleanCase
        {
            const char* section;
            const char* key;
            bool RuntimeSettings::* member;
            const char* option = "";
            const char* environment = "";
            bool perGame = true;
        };
        const BooleanCase cases[] = {
            { "video", "vsync", &RuntimeSettings::vsync, "--vsync" },
            { "video", "fullscreen", &RuntimeSettings::fullscreen },
            { "video", "fps_auto_fallback", &RuntimeSettings::fpsAutoFallback },
            { "video", "skip_intro_movies", &RuntimeSettings::skipIntroMovies },
            { "video", "show_fps", &RuntimeSettings::showFps },
            { "video", "reduce_motion", &RuntimeSettings::reduceMotion },
            { "video", "texture_dump", &RuntimeSettings::textureDump, "--texture-dump", "ARKEYAN_TEXTURE_DUMP" },
            { "video", "texture_packs", &RuntimeSettings::texturePacks, "--texture-packs", "ARKEYAN_TEXTURE_PACKS" },
            { "video", "original_resolution", &RuntimeSettings::originalResolution, "--original-resolution" },
            { "audio", "portal_sound", &RuntimeSettings::portalSound },
            { "ssa", "nightmare_from_start", &RuntimeSettings::nightmareFromStart, "--nightmare-from-start",
                "ARKEYAN_NIGHTMARE_FROM_START", false },
            { "ssa", "hd_textures", &RuntimeSettings::hdTextures, "", "ARKEYAN_HD_TEXTURES", false },
            { "ssa", "share_pickups", &RuntimeSettings::sharePickups, "--share-pickups", "ARKEYAN_SHARE_PICKUPS",
                false },
            { "ssa", "four_players", &RuntimeSettings::fourPlayers, "--four-players", "ARKEYAN_FOUR_PLAYERS", false },
            { "portal", "toybox_auto_open", &RuntimeSettings::toyboxAutoOpen, "", "ARKEYAN_TOYBOX_AUTO_OPEN", false },
            { "portal", "keep_real_copies", &RuntimeSettings::keepRealCopies, "", "ARKEYAN_KEEP_REAL_COPIES", false },
            { "collection", "share", &RuntimeSettings::shareCollection, "", "ARKEYAN_SHARE_COLLECTION", false },
        };
        for (const auto& test : cases)
            CheckMember(
                { test.section, test.key, "0", "1", "yes", "0 or 1", test.option, test.environment, test.perGame },
                test.member, false, true);
    }

    void CheckCheats()
    {
        CheckSetting(
            { "ssa", "cheats", "gold, invincible", "none", "gold,flying",
                "a list of cheats (gold, invincible, levels, gates, revive)", "--cheats", "ARKEYAN_CHEATS", false },
            [](const RuntimeSettings& settings) { return settings.cheats; },
            uint32_t(cheats::Gold | cheats::Invincible), uint32_t(0));
        CHECK(cheats::Parse("gates,levels") == (cheats::Gates | cheats::Levels));
        CHECK(cheats::Format(cheats::Levels | cheats::Gold) == "gold,levels");
        CHECK(cheats::Format(0) == "none");
        std::string unknown;
        CHECK(cheats::Parse(" gold ,x, ,y", &unknown) == cheats::Gold && unknown == "x,y");
        CheckMember({ "ssa", "cheat_xp", "5", "0", "3", "0, 1, 2, 5 or 10", "--cheat-xp", "ARKEYAN_CHEAT_XP", false },
            &RuntimeSettings::cheatXp, 5u, 0u);
        CheckMember(
            { "ssa", "cheat_gold", "5", "0", "3", "0, 1, 2, 5 or 10", "--cheat-gold", "ARKEYAN_CHEAT_GOLD", false },
            &RuntimeSettings::cheatGold, 5u, 0u);
        // 0.10.3's one setting still sets both; a new key wins over it.
        for (const auto member : { &RuntimeSettings::cheatXp, &RuntimeSettings::cheatGold })
            CheckMember({ "ssa", "cheat_multiplier", "5", "10", "3", "0, 1, 2, 5 or 10", "--cheat-multiplier",
                            "ARKEYAN_CHEAT_MULTIPLIER", false },
                member, 5u, 10u);
        const RuntimeSettings mixed =
            Parse({ { "ssa", { { "cheat_multiplier", "5" }, { "cheat_xp", "0" } } } }, {}, {}).settings;
        CHECK(mixed.cheatXp == 0 && mixed.cheatGold == 5);
        CHECK(cheats::ParseMultiplier("off") == 1 && cheats::ParseMultiplier("2") == 2 &&
              cheats::ParseMultiplier("0") == 0 && !cheats::ParseMultiplier(""));
        // Not online: both games must earn the same.
        const RuntimeSettings online = Parse(
            {}, { { "ARKEYAN_NETPLAY_HOST", "1" }, { "ARKEYAN_CHEAT_XP", "0" }, { "ARKEYAN_CHEAT_GOLD", "5" } }, {})
                                           .settings;
        CHECK(online.cheatXp == 1 && online.cheatGold == 1);
        CHECK(cheats::Parse("revive") == cheats::Revive &&
              cheats::Format(cheats::Revive | cheats::Gates) == "gates,revive");
        // Revive: a Skylander the portal brings in with no health plays again; one out of health in play is left to the
        // game (it asks for another figure), and a healthy one keeps its health.
        CHECK(cheats::ReviveOnArrival(true, 0.0f));
        CHECK(cheats::ReviveOnArrival(true, -0.5f));
        CHECK(!cheats::ReviveOnArrival(false, 0.0f));
        CHECK(!cheats::ReviveOnArrival(true, 270.0f));
    }

    void CheckBindings()
    {
        for (size_t i = 0; i < std::size(g_keyActions); i++)
        {
            const std::string action = g_keyActions[i].name;
            CheckSetting(
                { "input", "key_" + action, "G", "H", "NotAKey", "an SDL key name or none", "--key", "", true,
                    action + "=" },
                [i](const RuntimeSettings& settings) { return settings.keys[i]; }, std::string("G"), std::string("H"));
            CheckSetting(
                { "ssa.input", "mouse_" + action, "Mouse Left", "none", "Mouse 9",
                    "a mouse button (Mouse Left, Wheel Up...) or none", "", "", false },
                [i](const RuntimeSettings& settings) { return settings.mouse.stored[i]; }, mouse::Left, mouse::None);
            const auto run = Parse({ { "ssa.input", { { "mouse_" + action, "none" } } } }, {}, {});
            CHECK(run.settings.mouse.set[i]);
        }
        for (int i = 0; i < PadButtonCount; i++)
        {
            const std::string button = g_padButtons[i];
            CheckSetting(
                { "input", "pad_" + button, "b", "none", "bad", "a pad button or none", "--pad", "", true,
                    button + "=" },
                [i](const RuntimeSettings& settings) { return settings.padMap.target[i]; }, int8_t(PadButtonIndex("b")),
                int8_t(-1));
        }
        const char* const toyboxKeys[] = { "key_toybox", "key_toybox_add", "key_toybox_clear", "key_toybox_takeoff",
            "key_screens" };
        for (size_t i = 0; i < std::size(toyboxKeys); i++)
            CheckSetting(
                { "input", toyboxKeys[i], "G", "H", "NotAKey", "an SDL key name or none", "", "", false },
                [i](const RuntimeSettings& settings) { return settings.toyboxKeys[i]; }, std::string("G"),
                std::string("H"));
        for (int i = 0; i < 2; i++)
            CheckSetting(
                { "input", i == 0 ? "rumble_p1" : "rumble_p2", "low", "strong", "bad", "off, low, normal or strong" },
                [i](const RuntimeSettings& settings) { return settings.rumble[i]; }, std::string("low"),
                std::string("strong"));
        CheckSetting(
            { "input", "touch", "0", "1", "yes", "0 or 1", "", "", false },
            [](const RuntimeSettings& settings) { return settings.touch.enabled; }, false, true);
        CheckSetting(
            { "input", "touch_size", "50", "150", "151", "a number from 50 to 150", "", "", false },
            [](const RuntimeSettings& settings) { return settings.touch.size; }, 50, 150);
        CheckSetting(
            { "input", "touch_opacity", "10", "100", "9", "a number from 10 to 100", "", "", false },
            [](const RuntimeSettings& settings) { return settings.touch.opacity; }, 10, 100);
        CheckSetting(
            { "input", "touch_stick", "fixed", "floating", "bad", "floating or fixed", "", "", false },
            [](const RuntimeSettings& settings) { return settings.touch.fixedStick; }, true, false);
        CheckSetting(
            { "ssa.input", "mouse", "0", "1", "yes", "0 or 1", "", "", false },
            [](const RuntimeSettings& settings) { return settings.mouse.enabled; }, false, true);
    }

    void CheckIgnoredKeysAndErrors()
    {
        LauncherConfig config;
        for (const char* section :
            { "video", "ssa.video", "audio", "ssa.audio", "input", "ssa.input", "portal", "ssa" })
            config[section]["unknown_key"] = "invalid";
        // Shared sections are the older layout. Unsupported section names and keys stay ignored.
        config["graphics"] = { { "resolution_scale", "4" } };
        config["sound"] = { { "volume", "25" } };
        config["controls"] = { { "device", "keyboard" } };
        config["input"] = { { "key_toybox_extra", "NotAKey" } };
        config["ssa.input"] = { { "device", "keyboard" }, { "gamepad", "ignored" }, { "glyphs", "keyboard" } };
        const auto run = Parse(config, { { "ARKEYAN_SCALE", "4" }, { "ARKEYAN_GPU_BACKEND", "vulkan" } }, {});
        CHECK(run.ok && run.warnings.empty() && run.error.empty());
        CHECK(run.settings.resolutionScale == 0 && run.settings.volume == 100 && run.settings.inputDevice == "auto");
        CHECK(!run.settings.mouse.enabled && !run.settings.mouse.set[KeyIndex("a")]);
        CHECK(run.settings.gamepad.empty() && run.settings.glyphs == "auto");
        CHECK(run.settings.gpuBackend == gpubackend::RuntimeDefault && run.settings.toyboxTab);
        const auto unknown = Parse({ { "input", { { "key_missing", "Space" }, { "pad_missing", "a" } } },
                                       { "ssa.input", { { "key_toybox", "O" }, { "mouse_missing", "Mouse Left" } } } },
            {}, {});
        CHECK(unknown.ok &&
              unknown.warnings == (std::vector<std::string>{ "launcher.ini: no keyboard action \"missing\"; ignored",
                                      "launcher.ini: no pad button \"missing\"; ignored",
                                      "launcher.ini: no keyboard action \"toybox\"; ignored",
                                      "launcher.ini: no action \"missing\" for the mouse; ignored" }));
        CHECK(unknown.settings.toyboxTab && unknown.settings.toyboxKeys[0] == "F6");
        for (const char* option : { "--key", "--pad" })
        {
            const auto malformed = Parse({}, {}, { option, "missing" });
            const std::string expected = std::string(option) == "--key"
                                             ? "--key takes <action>=<key>, e.g. --key a=Space"
                                             : "--pad takes <button>=<button>, e.g. --pad rb=b";
            CHECK(!malformed.ok && malformed.error == expected && malformed.warnings.empty());
        }
        const auto badOption = Parse({}, {}, { "--unknown=value", "--help" });
        CHECK(!badOption.ok && badOption.error == "unknown option --unknown (see --help)" && !badOption.settings.help);
        const auto flags = Parse({}, {},
            { "--portal-probe=ignored", "--portal-toys", "--help=ignored", "--version", "--list-gamepads",
                "--fullscreen=0", "--windowed=1", "-x", "a=b" });
        CHECK(flags.ok && flags.warnings.empty() && flags.settings.portalProbe && flags.settings.portalToys &&
              flags.settings.help && flags.settings.version && flags.settings.listGamepads &&
              !flags.settings.fullscreen);
        CHECK(flags.settings.arguments == (std::vector<std::string>{ "-x", "a=b" }));
        const auto rumble = Parse({}, {}, { "--rumble=bad" });
        CHECK(rumble.ok && rumble.settings.rumble[0] == "normal" && rumble.settings.rumble[1] == "normal");
        CHECK(rumble.warnings ==
              (std::vector<std::string>{ "command line: rumble_p1=bad is not off, low, normal or strong; ignored",
                  "command line: rumble_p2=bad is not off, low, normal or strong; ignored" }));
        const auto missingRumble = Parse({}, {}, { "--rumble" });
        CHECK(!missingRumble.ok && missingRumble.error == "--rumble needs a value (see --help)");
    }

    void CheckPublicationAndAliases()
    {
        CHECK(Parse({ { "video", { { "skip_intro_movies", "1" }, { "fps_auto_fallback", "0" } } } }, {}, {}).ok);
        CHECK(SkipIntroMovies() && !FpsAutoFallback());
        const auto failed = Parse({}, {}, { "--scale" });
        CHECK(!failed.ok && !failed.settings.skipIntroMovies && failed.settings.fpsAutoFallback);
        CHECK(SkipIntroMovies() && !FpsAutoFallback());
        CHECK(Parse({}, {}, {}).ok && !SkipIntroMovies() && FpsAutoFallback());
        const auto invalidFallback = Parse(
            { { "video", { { "fps_auto_fallback", "0" } } }, { "ssa.video", { { "fps_auto_fallback", "bad" } } } }, {},
            {});
        CHECK(invalidFallback.ok && invalidFallback.settings.fpsAutoFallbackSet && !FpsAutoFallback());
        for (const char* prefix : { "SSA_", "SKY_", "ARKEYAN_" })
        {
            const auto internal = Parse({}, { { std::string(prefix) + "UPSCALER", "metalfx" } }, {});
            CHECK(internal.ok && internal.warnings.empty() &&
                  internal.settings.upscaler == upscalemode::Upscaler::MetalFx);
        }
        const auto fileInternal = Parse({ { "video", { { "upscaler", "metalfx" } } } }, {}, {});
        CHECK(fileInternal.ok && fileInternal.settings.upscaler == upscalemode::Upscaler::Off);
        CHECK(fileInternal.warnings ==
              (std::vector<std::string>{ "launcher.ini: upscaler=metalfx is not off, fsr1 or fsr3; ignored" }));
        const auto emptyCurrent = Parse({}, { { "SSA_SPEAKERS", "5.1" }, { "SKY_SPEAKERS", "" } }, {});
        CHECK(emptyCurrent.ok && emptyCurrent.settings.speakers == speakers::Auto);
        CHECK(emptyCurrent.warnings ==
              (std::vector<std::string>{ "ARKEYAN_SPEAKERS: speakers= is not auto, stereo or 5.1; ignored" }));
        for (const char* value : { "0", "1" })
        {
            const auto generation =
                Parse({ { "video", { { "fsr_frame_generation", value }, { "upscaler", "0" } } } }, {}, {});
            CHECK(generation.ok && generation.warnings.empty() &&
                  generation.settings.fsrFrameGeneration == (value[0] == '1'));
            CHECK(generation.settings.upscaler == upscalemode::Upscaler::Off);
        }
    }

    // [video] window_size and the remembered window_last (host/window_size.h).
    void CheckWindowSize()
    {
        using windowsize::Size;
        Run none = Parse({}, {}, {});
        CHECK(none.warnings.empty() && none.settings.windowSize == Size{} && none.settings.windowLast == Size{});
        Run chosen = Parse({ { "video", { { "window_size", "1600x900" } } } }, {}, {});
        CHECK(chosen.warnings.empty() && chosen.settings.windowSize == (Size{ 1600, 900 }));
        Run game = Parse(
            { { "video", { { "window_size", "1600x900" } } }, { "ssa.video", { { "window_size", "" } } } }, {}, {});
        CHECK(game.warnings.empty() && game.settings.windowSize == Size{}); // the game's own section: the last size
        Run small = Parse({ { "ssa.video", { { "window_size", "320x200" } } } }, {}, {});
        CHECK(small.warnings.empty() && small.settings.windowSize == (Size{ 640, 360 }));
        for (const char* bad : { "0x0", "abc", "1600", "1600x", "-5x400", "1600x900x2" })
        {
            Run wrong = Parse({ { "ssa.video", { { "window_size", bad } } } }, {}, {});
            CHECK(wrong.warnings.size() == 1 && wrong.settings.windowSize == Size{});
        }
        Run last = Parse({ { "ssa.video", { { "window_last", "1920x1080" } } } }, {}, {});
        CHECK(last.warnings.empty() && last.settings.windowLast == (Size{ 1920, 1080 }));
    }
}

// arkeyanenv: the current ARKEYAN_ name, then the older spellings, whichever spelling the caller asks for.
void CheckEnvironmentNames()
{
    auto table = [](std::initializer_list<std::pair<std::string_view, const char*>> set) {
        std::vector<std::pair<std::string_view, const char*>> values(set);
        return [values](const char* name) -> const char* {
            for (const auto& [variable, value] : values)
                if (variable == name)
                    return value;
            return nullptr;
        };
    };
    auto read = [](const char* name, const auto& lookup) {
        const char* value = arkeyanenv::Get(name, lookup);
        return std::string(value != nullptr ? value : "<unset>");
    };

    auto games = table({ { "ARKEYAN_LEVEL", "new" }, { "SKY_LEVEL", "sky" }, { "SSA_LEVEL", "ssa" },
        { "SKY_PRESS", "sky" }, { "SSA_PRESS", "ssa" }, { "SSA_PORTAL", "ssa" } });
    CHECK(read("ARKEYAN_LEVEL", games) == "new");
    CHECK(read("ARKEYAN_LEVEL", games) == "new"); // code not renamed yet reads the current name too
    CHECK(read("ARKEYAN_PRESS", games) == "sky");
    CHECK(read("ARKEYAN_PORTAL", games) == "ssa");
    CHECK(read("ARKEYAN_SAVE_DIR", games) == "<unset>");

    auto launcher = table({ { "ARKEYAN_LAUNCHER_ENVTEST_INI", "new" }, { "SKY_LAUNCHER_ENVTEST_INI", "sky" },
        { "SKY_LAUNCHER_ENVTEST_SHOTS", "sky" }, { "SKYLAUNCHER_ENVTEST_SHOTS", "older" },
        { "SKYLAUNCHER_ENVTEST_NAV", "older" }, { "SSA_LAUNCHER_ENVTEST_NAV", "ssa" },
        { "SSA_LAUNCHER_ENVTEST_KIT", "ssa" } });
    CHECK(read("ARKEYAN_LAUNCHER_ENVTEST_INI", launcher) == "new");
    CHECK(read("ARKEYAN_LAUNCHER_ENVTEST_INI", launcher) == "new");
    CHECK(read("ARKEYAN_LAUNCHER_ENVTEST_SHOTS", launcher) == "sky");
    CHECK(read("ARKEYAN_LAUNCHER_ENVTEST_NAV", launcher) == "older");
    CHECK(read("ARKEYAN_LAUNCHER_ENVTEST_KIT", launcher) == "ssa");

    // Renamed tails: the data folder, and the trace file (ARKEYAN_NETPLAY_TRACE is the CMake option).
    auto renamed = table({ { "ARKEYAN_DATA", "data" }, { "ARKEYAN_NETPLAY_TRACE_FILE", "trace" } });
    CHECK(read("ARKEYAN_DATA", renamed) == "data");
    CHECK(read("SKYLANDERS_DATA", table({ { "ARKEYAN_DATA", "new" } })) == "new");
    CHECK(read("ARKEYAN_NETPLAY_TRACE_FILE", renamed) == "trace");
    CHECK(read("ARKEYAN_DATA", table({ { "ARKEYAN_DATA", "new" }, { "SKYLANDERS_DATA", "data" } })) == "new");

    // Set, even empty, wins (through a table: Windows has no empty variable, _putenv_s(name, "") removes it).
    CHECK(read("ARKEYAN_SKIP_MOVIES", table({ { "ARKEYAN_SKIP_MOVIES", "" }, { "SKY_SKIP_MOVIES", "1" } })).empty());
    CHECK(read("ARKEYAN_SKIP_MOVIES", table({ { "SKY_SKIP_MOVIES", "" }, { "SSA_SKIP_MOVIES", "1" } })).empty());

    // Every spelling, the current one first: what a caller sets or clears for a child process.
    const arkeyanenv::Names launcherNames = arkeyanenv::AllNames("ARKEYAN_LAUNCHER_ENVTEST_SHOTS");
    CHECK(launcherNames[0] == "ARKEYAN_LAUNCHER_ENVTEST_SHOTS" && launcherNames[1] == "SKY_LAUNCHER_ENVTEST_SHOTS" &&
          launcherNames[2] == "SKYLAUNCHER_ENVTEST_SHOTS" && launcherNames[3] == "SSA_LAUNCHER_ENVTEST_SHOTS");
    const arkeyanenv::Names gameNames = arkeyanenv::AllNames("ARKEYAN_LEVEL");
    CHECK(gameNames[0] == "ARKEYAN_LEVEL" && gameNames[1] == "SKY_LEVEL" && gameNames[2] == "SSA_LEVEL" &&
          gameNames[3].empty());
    const arkeyanenv::Names dataNames = arkeyanenv::AllNames("ARKEYAN_DATA");
    CHECK(dataNames[0] == "ARKEYAN_DATA" && dataNames[1] == "SKYLANDERS_DATA" && dataNames[2].empty());

    // Other names are plain.
    const arkeyanenv::Names plain = arkeyanenv::AllNames("SDL_AUDIO_DRIVER");
    CHECK(plain[0] == "SDL_AUDIO_DRIVER" && plain[1].empty());
    CHECK(read("SSA_ISO", table({ { "SSA_ISO", "disc" } })) == "disc");
    CHECK(arkeyanenv::Get("PATH") == std::getenv("PATH")); // NOLINT(concurrency-mt-unsafe)
}

int main()
{
    CheckScalarSettings();
    CheckBooleanSettings();
    CheckCheats();
    CheckBindings();
    CheckIgnoredKeysAndErrors();
    CheckPublicationAndAliases();
    CheckWindowSize();
    CheckEnvironmentNames();

    // Defaults.
    Run run = Parse({}, {}, {});
    CHECK(run.ok && run.warnings.empty());
    CHECK(run.settings.resolutionScale == 0 && run.settings.vsync && !run.settings.fullscreen); // 0: auto
    CHECK(run.settings.anisotropy == 1 && run.settings.fpsLimit == 30 && run.settings.inputDevice == "auto");
    CHECK(!run.settings.skipIntroMovies);
    CHECK(!SkipIntroMovies());
    CHECK(run.settings.fpsAutoFallback && FpsAutoFallback() && !run.settings.fpsAutoFallbackSet);
    for (const char* game : { "ssa", "giants", "swapforce", "trapteam" })
    {
        RuntimeSettings settings;
        std::vector<std::string> warnings;
        std::string error;
        char program[] = "runtime";
        char* argv[] = { program };
        LauncherConfig fallbackConfig{ { "video", { { "fps_auto_fallback", "1" } } },
            { std::string(game) + ".video", { { "fps_auto_fallback", "0" }, { "fps_limit", "60" } } } };
        CHECK(ParseSettings(
            fallbackConfig, game, [](const char*) -> const char* { return nullptr; }, 1, argv, settings, warnings,
            error));
        CHECK(!settings.fpsAutoFallback && !FpsAutoFallback() && settings.fpsLimit == 60 && warnings.empty());
        CHECK(settings.fpsAutoFallbackSet);
    }
    run = Parse(
        { { "video", { { "fps_auto_fallback", "0" } } }, { "ssa.video", { { "fps_auto_fallback", "1" } } } }, {}, {});
    CHECK(run.settings.fpsAutoFallback && FpsAutoFallback());
    run = Parse({ { "ssa.video", { { "fps_auto_fallback", "invalid" } } } }, {}, {});
    CHECK(run.settings.fpsAutoFallback && run.warnings.size() == 1 && !run.settings.fpsAutoFallbackSet);
    CHECK(DescribeSettings(run.settings).find("fps auto fallback on") != std::string::npos);

    CHECK(run.settings.glyphs == "auto");
    CHECK(run.settings.gamepad.empty() && run.settings.language.empty() && run.settings.arguments.empty());
    CHECK(run.settings.keys[KeyIndex("a")] == "Space" && run.settings.keys[KeyIndex("dpad_right")] == "Right");

    // launcher.ini alone.
    LauncherConfig config;
    config["video"] = { { "resolution_scale", "3" }, { "vsync", "0" }, { "fullscreen", "1" }, { "anisotropy", "8" },
        { "fps_limit", "30" }, { "skip_intro_movies", "1" }, { "unknown_key", "kept" } };
    config["input"] = { { "device", "keyboard" }, { "gamepad", "0300abcd" }, { "key_a", "Return" },
        { "key_left_up", "Up" }, { "glyphs", "nintendo" } };
    config["ssa"] = { { "language", "fr" }, { "voice_language", "de" }, { "iso", "/a.iso" } };
    run = Parse(config, {}, {});
    CHECK(run.ok && run.warnings.empty());
    CHECK(run.settings.resolutionScale == 3 && !run.settings.vsync && run.settings.fullscreen &&
          run.settings.anisotropy == 8);
    CHECK(run.settings.skipIntroMovies);
    CHECK(run.settings.inputDevice == "keyboard" && run.settings.gamepad == "0300abcd" &&
          run.settings.glyphs == "nintendo");
    CHECK(SkipIntroMovies());
    CHECK(run.settings.keys[KeyIndex("a")] == "Return" && run.settings.keys[KeyIndex("left_up")] == "Up");
    CHECK(run.settings.keys[KeyIndex("b")] == "X");
    CHECK(run.settings.language == "fr" && run.settings.voiceLanguage == "de");

    // ARKEYAN_* variables over the file, the command line over both. The older SKY_* and SSA_* names still work, and the
    // newer one wins.
    run = Parse(config, { { "SSA_LANGUAGE", "it" }, { "SSA_VOICE_LANGUAGE", "es" } }, {});
    CHECK(run.settings.language == "it" && run.settings.voiceLanguage == "es");
    run = Parse(config, { { "SSA_LANGUAGE", "it" }, { "SKY_LANGUAGE", "pt" } }, {});
    CHECK(run.settings.language == "pt");
    run = Parse(config, { { "ARKEYAN_LANGUAGE", "it" }, { "ARKEYAN_VOICE_LANGUAGE", "es" } }, {});
    CHECK(run.settings.language == "it" && run.settings.voiceLanguage == "es");
    // An online session's lower scale for a slow GPU, over the file's.
    run = Parse(config, { { "ARKEYAN_RESOLUTION_SCALE", "1" } }, {});
    CHECK(run.settings.resolutionScale == 1);
    run = Parse(config, { { "ARKEYAN_LANGUAGE", "it" } },
        { "--language", "en", "--scale", "2", "--vsync=1", "--windowed", "--anisotropy", "16", "--input", "gamepad",
            "--gamepad", "ffff", "--key", "a=Space", "--glyphs=playstation", "game.iso" });
    CHECK(run.ok && run.warnings.empty());
    CHECK(run.settings.language == "en" && run.settings.voiceLanguage == "de");
    CHECK(run.settings.resolutionScale == 2 && run.settings.vsync && !run.settings.fullscreen &&
          run.settings.anisotropy == 16);
    CHECK(run.settings.inputDevice == "gamepad" && run.settings.gamepad == "ffff" &&
          run.settings.keys[KeyIndex("a")] == "Space");
    CHECK(run.settings.glyphs == "playstation");
    CHECK(run.settings.arguments == (std::vector<std::string>{ "game.iso" }));
    // The runtime's own disc picker is gone: its flags are unknown options.
    for (const char* option : { "--select-iso", "--launcher" })
        CHECK(!Parse({}, {}, { option }).ok);

    // The last of repeated options wins.
    run = Parse({}, {}, { "--windowed", "--fullscreen", "--scale", "4", "--scale", "5" });
    CHECK(run.settings.fullscreen && run.settings.resolutionScale == 5);

    // Bad values warn and keep the previous source's value.
    config["video"] = { { "resolution_scale", "11" }, { "anisotropy", "3" }, { "vsync", "yes" } };
    config["input"] = { { "device", "mouse" }, { "key_a", "NoSuchKey" }, { "key_jump", "Space" },
        { "glyphs", "sega" } };
    run = Parse(config, {}, { "--scale", "0" });
    CHECK(run.ok && run.warnings.size() == 8 && run.settings.glyphs == "auto");
    CHECK(run.settings.resolutionScale == 0 && run.settings.anisotropy == 1 && run.settings.vsync);
    CHECK(run.settings.inputDevice == "auto" && run.settings.keys[KeyIndex("a")] == "Space");
    run = Parse({ { "video", { { "resolution_scale", "6" } } } }, {}, { "--scale", "abc" });
    CHECK(run.settings.resolutionScale == 6 && run.warnings.size() == 1);
    // "auto" (the default) from either source.
    run = Parse({ { "video", { { "resolution_scale", "3" } } } }, {}, { "--scale", "auto" });
    CHECK(run.ok && run.warnings.empty() && run.settings.resolutionScale == 0);
    run = Parse({ { "video", { { "resolution_scale", "auto" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.resolutionScale == 0);
    run = Parse({ { "video", { { "skip_intro_movies", "yes" } } } }, {}, {});
    CHECK(run.ok && !run.settings.skipIntroMovies && run.warnings.size() == 1);

    // original_resolution: off by default; [video], then the game's [<game>.video], then the command line.
    CHECK(!Parse({}, {}, {}).settings.originalResolution);
    run = Parse({ { "video", { { "original_resolution", "1" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.originalResolution);
    run =
        Parse({ { "video", { { "original_resolution", "1" } } }, { "ssa.video", { { "original_resolution", "0" } } } },
            {}, {});
    CHECK(run.ok && !run.settings.originalResolution);
    run = Parse({ { "ssa.video", { { "original_resolution", "1" } } } }, {}, { "--original-resolution", "0" });
    CHECK(run.ok && !run.settings.originalResolution);
    run = Parse({}, {}, { "--original-resolution=1" });
    CHECK(run.ok && run.settings.originalResolution &&
          DescribeSettings(run.settings).find("original resolution") != std::string::npos);
    run =
        Parse({ { "swapforce.video", { { "original_resolution", "1" } } } }, {}, {}); // another game's section: ignored
    CHECK(run.ok && !run.settings.originalResolution);

    // gpu_backend (desktop Windows' API): D3D12 by default; d3d12 or vulkan in [video] or [<game>.video], the game's wins.
    CHECK(Parse({}, {}, {}).settings.gpuBackend == gpubackend::Backend::D3D12);
    run = Parse({ { "ssa.video", { { "gpu_backend", "vulkan" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.gpuBackend == gpubackend::Backend::Vulkan);
    run = Parse(
        { { "video", { { "gpu_backend", "vulkan" } } }, { "ssa.video", { { "gpu_backend", "d3d12" } } } }, {}, {});
    CHECK(run.ok && run.settings.gpuBackend == gpubackend::Backend::D3D12);
    run = Parse({ { "ssa.video", { { "gpu_backend", "opengl" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && run.settings.gpuBackend == gpubackend::Backend::D3D12);
    run = Parse({ { "giants.video", { { "gpu_backend", "vulkan" } } } }, {}, {}); // another game's: ignored
    CHECK(run.ok && run.settings.gpuBackend == gpubackend::Backend::D3D12);

    // fsr_frame_generation: off by default; off or on in [video] or [<game>.video]; ARKEYAN_FSR_FRAME_GENERATION over both.
    CHECK(!Parse({}, {}, {}).settings.fsrFrameGeneration);
    run = Parse({ { "video", { { "fsr_frame_generation", "on" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.fsrFrameGeneration);
    run = Parse(
        { { "video", { { "fsr_frame_generation", "on" } } }, { "ssa.video", { { "fsr_frame_generation", "off" } } } },
        {}, {});
    CHECK(run.ok && !run.settings.fsrFrameGeneration);
    run = Parse(
        { { "ssa.video", { { "fsr_frame_generation", "off" } } } }, { { "ARKEYAN_FSR_FRAME_GENERATION", "on" } }, {});
    CHECK(run.ok && run.settings.fsrFrameGeneration);
    run = Parse({ { "video", { { "fsr_frame_generation", "maybe" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && !run.settings.fsrFrameGeneration);
    run = Parse({ { "swapforce.video", { { "fsr_frame_generation", "on" } } } }, {}, {}); // another game's: ignored
    CHECK(run.ok && !run.settings.fsrFrameGeneration);
    CHECK(DescribeSettings(Parse({}, {}, {}).settings).find("frame generation") == std::string::npos);
    CHECK(DescribeSettings(Parse({}, { { "ARKEYAN_FSR_FRAME_GENERATION", "1" } }, {}).settings)
              .find("frame generation") != std::string::npos);

    // edge_smoothing: not chosen by default (auto); [video], then the game's [<game>.video], then the command line.
    CHECK(Parse({}, {}, {}).settings.edgeSmoothing == edgesmoothing::Auto);
    run = Parse({ { "video", { { "edge_smoothing", "off" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.edgeSmoothing == edgesmoothing::Off);
    run = Parse(
        { { "video", { { "edge_smoothing", "off" } } }, { "ssa.video", { { "edge_smoothing", "light" } } } }, {}, {});
    CHECK(run.ok && run.settings.edgeSmoothing == edgesmoothing::Light);
    run = Parse({ { "ssa.video", { { "edge_smoothing", "off" } } } }, {}, { "--edge-smoothing", "game" });
    CHECK(run.ok && run.settings.edgeSmoothing == edgesmoothing::Game);
    run = Parse({ { "swapforce.video", { { "edge_smoothing", "off" } } } }, {}, {}); // another game's section: ignored
    CHECK(run.ok && run.settings.edgeSmoothing == edgesmoothing::Auto);
    run = Parse({}, {}, { "--edge-smoothing=bogus" });
    CHECK(run.ok && run.warnings.size() == 1 && run.settings.edgeSmoothing == edgesmoothing::Auto);
    run = Parse({ { "video", { { "edge_smoothing", "auto" } } } }, {}, { "--edge-smoothing=light" });
    CHECK(run.ok && DescribeSettings(run.settings).find("edge smoothing light") != std::string::npos);
    CHECK(DescribeSettings(Parse({}, {}, {}).settings).find("edge smoothing") == std::string::npos);
    // Not chosen: light from resolution scale 2, game at 1; a choice stays whatever the scale.
    CHECK(edgesmoothing::Resolve(edgesmoothing::Auto, 1, false) == edgesmoothing::Game);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Auto, 2, false) == edgesmoothing::Light);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Auto, 4, false) == edgesmoothing::Light);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Game, 4, false) == edgesmoothing::Game);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Light, 1, false) == edgesmoothing::Light);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Off, 2, false) == edgesmoothing::Off);
    // The title and the menus keep the game's pass at any scale unless a mode was chosen (Trap Team's logo).
    CHECK(edgesmoothing::Resolve(edgesmoothing::Auto, 2, true) == edgesmoothing::Game);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Auto, 1, true) == edgesmoothing::Game);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Light, 2, true) == edgesmoothing::Light);
    CHECK(edgesmoothing::Resolve(edgesmoothing::Off, 2, true) == edgesmoothing::Off);

    // The game's own [<game>.video] wins over [video] for every video key (a game started without the launcher's PLAY).
    run =
        Parse({ { "video", { { "fps_limit", "30" }, { "skip_intro_movies", "0" } } },
                  { "ssa.video", { { "fps_limit", "60" }, { "skip_intro_movies", "1" }, { "resolution_scale", "3" } } },
                  { "giants.video", { { "fps_limit", "30" }, { "skip_intro_movies", "0" } } } },
            {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.fpsLimit == 60 && run.settings.skipIntroMovies &&
          SkipIntroMovies());
    run = Parse({ { "ssa.video", { { "fps_limit", "60" } } } }, {}, { "--fps-limit", "30" });
    CHECK(run.ok && run.settings.fpsLimit == 30);
    // The F3 menu's keys: the volume ([audio], then the game's own [<game>.audio]) and the FPS counter ([<game>.video] show_fps).
    run = Parse({}, {}, {});
    CHECK(run.ok && run.settings.volume == 100 && !run.settings.showFps);
    run = Parse({ { "audio", { { "volume", "40" } } }, { "ssa.audio", { { "volume", "90" } } },
                    { "giants.audio", { { "volume", "10" } } }, { "ssa.video", { { "show_fps", "1" } } } },
        {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.volume == 90 && run.settings.showFps &&
          DescribeSettings(run.settings).find("fps counter") != std::string::npos &&
          DescribeSettings(run.settings).find("volume 90") != std::string::npos);
    run = Parse({ { "audio", { { "volume", "150" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && run.settings.volume == 100);
    // portal_sound: on by default; [audio], then the game's own [<game>.audio]; a bad value warns and keeps it on.
    CHECK(Parse({}, {}, {}).settings.portalSound);
    run = Parse({ { "audio", { { "portal_sound", "1" } } }, { "ssa.audio", { { "portal_sound", "0" } } },
                    { "giants.audio", { { "portal_sound", "1" } } } },
        {}, {});
    CHECK(run.ok && run.warnings.empty() && !run.settings.portalSound &&
          DescribeSettings(run.settings).find("portal sound off") != std::string::npos);
    run = Parse({ { "ssa.audio", { { "portal_sound", "yes" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && run.settings.portalSound);
    // portal_sound_device: empty by default (the voices in the game's sound); [audio], then the game's own
    // [<game>.audio], whose empty value goes back to the game's sound. The output's name, as written.
    CHECK(Parse({}, {}, {}).settings.portalSoundDevice.empty());
    run = Parse({ { "audio", { { "portal_sound_device", "Speakers (Realtek(R) Audio)" } } },
                    { "ssa.audio", { { "portal_sound_device", "Speakers (Wireless Controller)" } } } },
        {}, {});
    CHECK(
        run.ok && run.warnings.empty() && run.settings.portalSoundDevice == "Speakers (Wireless Controller)" &&
        DescribeSettings(run.settings).find("portal sound on \"Speakers (Wireless Controller)\"") != std::string::npos);
    run = Parse({ { "audio", { { "portal_sound_device", "Speakers (Realtek(R) Audio)" } } },
                    { "ssa.audio", { { "portal_sound_device", "" } } } },
        {}, {});
    CHECK(run.ok && run.settings.portalSoundDevice.empty() &&
          DescribeSettings(run.settings).find("portal sound on") == std::string::npos);
    // speakers: auto by default; [audio], then the game's own [<game>.audio], then ARKEYAN_SPEAKERS; a bad value warns and
    // keeps the previous source's.
    run = Parse({}, {}, {});
    CHECK(run.settings.speakers == speakers::Auto &&
          DescribeSettings(run.settings).find("speakers") == std::string::npos);
    run = Parse({ { "audio", { { "speakers", "stereo" } } }, { "ssa.audio", { { "speakers", "5.1" } } },
                    { "giants.audio", { { "speakers", "stereo" } } } },
        {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.speakers == speakers::Surround &&
          DescribeSettings(run.settings).find("speakers 5.1") != std::string::npos);
    run = Parse({ { "ssa.audio", { { "speakers", "5.1" } } } }, { { "ARKEYAN_SPEAKERS", "stereo" } }, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.speakers == speakers::Stereo);
    run = Parse({ { "ssa.audio", { { "speakers", "stereo" } } } }, { { "ARKEYAN_SPEAKERS", "auto" } }, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.speakers == speakers::Auto);
    run = Parse({ { "ssa.audio", { { "speakers", "7.1" } } } }, { { "ARKEYAN_SPEAKERS", "surround" } }, {});
    CHECK(run.ok && run.warnings.size() == 2 && run.settings.speakers == speakers::Auto);
    // reduce_motion: off by default; [video] or the game's own [<game>.video]; a bad value warns and keeps the default.
    run = Parse({}, {}, {});
    CHECK(!run.settings.reduceMotion && DescribeSettings(run.settings).find("reduced motion") == std::string::npos);
    run = Parse({ { "ssa.video", { { "reduce_motion", "1" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.reduceMotion &&
          DescribeSettings(run.settings).find("reduced motion") != std::string::npos);
    run = Parse({ { "video", { { "reduce_motion", "maybe" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && !run.settings.reduceMotion);
    // Keys: [input], then the game's own [<game>.input] (another game's section is ignored).
    run = Parse({ { "input", { { "key_y", "G" } } }, { "ssa.input", { { "key_y", "H" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.keys[KeyIndex("y")] == "H" &&
          run.settings.keys[KeyIndex("x")] == "C");
    run = Parse({ { "input", { { "key_y", "G" } } }, { "giants.input", { { "key_y", "H" } } } }, {}, {});
    CHECK(run.ok && run.settings.keys[KeyIndex("y")] == "G");
    // The global layout: a key in [input] alone reaches the game; the game's line wins (launcher's "All games" keys).
    run = Parse({ { "input", { { "key_left_up", "Z" }, { "key_start", "P" }, { "global", "1" } } },
                    { "ssa.input", { { "key_start", "O" } } } },
        {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.keys[KeyIndex("left_up")] == "Z" &&
          run.settings.keys[KeyIndex("start")] == "O");

    // aspect: auto by default; 16:9 from the file or the command line (the last wins); anything else warns.
    run = Parse({}, {}, {});
    CHECK(run.settings.aspectAuto);
    run = Parse({ { "video", { { "aspect", "16:9" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && !run.settings.aspectAuto);
    run = Parse({ { "video", { { "aspect", "16:9" } } } }, {}, { "--aspect", "auto" });
    CHECK(run.ok && run.warnings.empty() && run.settings.aspectAuto);
    run = Parse({}, {}, { "--aspect=16:9" });
    CHECK(run.ok && run.warnings.empty() && !run.settings.aspectAuto);
    run = Parse({ { "video", { { "aspect", "21:9" } } } }, {}, {});
    CHECK(run.ok && run.warnings.size() == 1 && run.settings.aspectAuto && !run.settings.aspectFill);
    // fill: auto on a wider window, and the 16:9 frame covers a narrower one; off unless asked.
    run = Parse({}, {}, {});
    CHECK(!run.settings.aspectFill);
    run = Parse({ { "video", { { "aspect", "fill" } } } }, {}, {});
    CHECK(run.ok && run.warnings.empty() && run.settings.aspectAuto && run.settings.aspectFill);
    CHECK(DescribeSettings(run.settings).find(", aspect fill") != std::string::npos);
    run = Parse({ { "video", { { "aspect", "fill" } } } }, {}, { "--aspect", "16:9" });
    CHECK(run.ok && run.warnings.empty() && !run.settings.aspectAuto && !run.settings.aspectFill);
    run = Parse({ { "video", { { "aspect", "16:9" } } } }, {}, { "--aspect=fill" });
    CHECK(run.ok && run.warnings.empty() && run.settings.aspectAuto && run.settings.aspectFill);
    run = Parse({ { "video", { { "aspect", "fill" } } } }, {}, { "--aspect", "auto" });
    CHECK(run.ok && run.warnings.empty() && run.settings.aspectAuto && !run.settings.aspectFill);

    // Texture packs: packs on and dump off by default; launcher.ini < variable < command line.
    run = Parse({}, {}, {});
    CHECK(!run.settings.textureDump && run.settings.texturePacks);
    run = Parse({ { "video", { { "texture_dump", "1" }, { "texture_packs", "0" } } } }, {}, {});
    CHECK(run.settings.textureDump && !run.settings.texturePacks && run.warnings.empty());
    run = Parse({ { "video", { { "texture_dump", "1" } } } },
        { { "ARKEYAN_TEXTURE_DUMP", "0" }, { "ARKEYAN_TEXTURE_PACKS", "0" } }, {});
    CHECK(!run.settings.textureDump && !run.settings.texturePacks);
    run = Parse({}, { { "ARKEYAN_TEXTURE_PACKS", "0" } }, { "--texture-packs", "1", "--texture-dump=1" });
    CHECK(run.settings.textureDump && run.settings.texturePacks);
    run = Parse({}, { { "ARKEYAN_TEXTURE_DUMP", "yes" } }, {});
    CHECK(!run.settings.textureDump && run.warnings.size() == 1);
    // HD textures ([<game>] hd_textures, the launcher's switch): on when not set, and texture_packs has no say in them.
    run = Parse({ { "video", { { "texture_packs", "0" } } } }, {}, {});
    CHECK(run.settings.hdTextures && !run.settings.texturePacks);
    run = Parse({ { "ssa", { { "hd_textures", "0" } } }, { "giants", { { "hd_textures", "1" } } } }, {}, {});
    CHECK(!run.settings.hdTextures && run.settings.texturePacks && run.warnings.empty() &&
          DescribeSettings(run.settings).find("HD textures off") != std::string::npos);
    run = Parse({ { "ssa", { { "hd_textures", "0" } } } }, { { "ARKEYAN_HD_TEXTURES", "1" } }, {});
    CHECK(run.settings.hdTextures);

    // fps_limit: 30 or 60. An older limit above 60 (120, 144, 240) and no limit (0) read as 60, another number as the
    // rate below it, with a warning.
    run = Parse({ { "video", { { "fps_limit", "60" } } } }, {}, {});
    CHECK(run.settings.fpsLimit == 60 && run.warnings.empty());
    run = Parse({}, {}, { "--fps-limit", "30" });
    CHECK(run.settings.fpsLimit == 30 && run.warnings.empty());
    for (const char* rate : { "120", "144", "240", "0", "165", "1000", "100" })
    {
        run = Parse({ { "video", { { "fps_limit", rate } } } }, {}, {});
        CHECK(run.settings.fpsLimit == 60 && run.warnings.size() == 1);
    }
    run = Parse({ { "video", { { "fps_limit", "display" } } } }, {}, {});
    CHECK(run.settings.fpsLimit == 60 && run.warnings.empty());
    run = Parse({}, {}, { "--fps-limit", "45" });
    CHECK(run.settings.fpsLimit == 30 && run.warnings.size() == 1);

    // The F3 menu offers 30 and 60; any other value stands for one of them, so opening it never lowers 60.
    for (uint32_t rate : gamemenu::FrameRates)
        CHECK(gamemenu::NormalFrameRate(rate) == rate);
    CHECK(std::size(gamemenu::FrameRates) == 2 && gamemenu::NormalFrameRate(144) == 60 &&
          gamemenu::NormalFrameRate(0) == 60 && gamemenu::NormalFrameRate(45) == 30);

    // A game's cap (Giants 60): higher rates and no limit are lowered to it, lower ones stay, 0 is no cap.
    CHECK(gamemenu::CapFrameRate(120, 60) == 60 && gamemenu::CapFrameRate(0, 60) == 60 &&
          gamemenu::CapFrameRate(30, 60) == 30);
    CHECK(gamemenu::CapFrameRate(60, 60) == 60 && gamemenu::CapFrameRate(0, 0) == 0 &&
          gamemenu::CapFrameRate(240, 0) == 240);

    // [portal] toybox_auto_open: on by default, launcher.ini turns it off, ARKEYAN_TOYBOX_AUTO_OPEN overrides, bad values warn.
    CHECK(Parse({}, {}, {}).settings.toyboxAutoOpen);
    LauncherConfig portal;
    portal["portal"] = { { "mode", "auto" }, { "toybox_auto_open", "0" } };
    run = Parse(portal, {}, {});
    CHECK(run.ok && run.warnings.empty() && !run.settings.toyboxAutoOpen);
    CHECK(DescribeSettings(run.settings).find("toybox auto-open off") != std::string::npos);
    CHECK(DescribeSettings(Parse({}, {}, {}).settings).find("auto-open") == std::string::npos);
    run = Parse(portal, { { "ARKEYAN_TOYBOX_AUTO_OPEN", "1" } }, {});
    CHECK(run.warnings.empty() && run.settings.toyboxAutoOpen);
    portal["portal"]["toybox_auto_open"] = "maybe";
    run = Parse(portal, {}, {});
    CHECK(run.settings.toyboxAutoOpen && run.warnings.size() == 1);
    // [portal] keep_real_copies: off by default.
    CHECK(!Parse({}, {}, {}).settings.keepRealCopies);
    portal["portal"] = { { "keep_real_copies", "1" } };
    CHECK(DescribeSettings(Parse(portal, {}, {}).settings).find("real toy copies") != std::string::npos);
    // [collection] share: off by default.
    CHECK(!Parse({}, {}, {}).settings.shareCollection);
    portal["collection"] = { { "share", "1" } };
    CHECK(DescribeSettings(Parse(portal, {}, {}).settings).find("shared collection") != std::string::npos);

    // Pad remapping and rumble: [input] then the game's [ssa.input]; a bad value or button warns; --pad and --rumble.
    CHECK(Parse({}, {}, {}).settings.padMap.Identity() && Parse({}, {}, {}).settings.rumble[0] == "normal");
    LauncherConfig pads;
    pads["input"] = { { "pad_rb", "b" }, { "rumble_p1", "low" } };
    pads["ssa.input"] = { { "pad_rb", "x" }, { "pad_lt", "none" }, { "pad_a", "dpad_up" }, { "rumble_p2", "strong" } };
    pads["giants.input"] = { { "pad_y", "a" } };
    run = Parse(pads, {}, {});
    CHECK(run.ok && run.warnings.empty() && !run.settings.padMap.Identity());
    CHECK(run.settings.padMap.target[PadButtonIndex("rb")] == PadButtonIndex("x")); // the game's wins over [input]
    CHECK(run.settings.padMap.target[PadButtonIndex("lt")] == -1 &&
          run.settings.padMap.target[PadButtonIndex("a")] == PadButtonIndex("dpad_up"));
    CHECK(run.settings.padMap.target[PadButtonIndex("y")] == PadButtonIndex("y")); // another game's remap is not read
    CHECK(run.settings.rumble[0] == "low" && run.settings.rumble[1] == "strong");
    CHECK(DescribeSettings(run.settings).find("rb->x") != std::string::npos);
    LauncherConfig badPads;
    badPads["ssa.input"] = { { "pad_rb", "banana" }, { "pad_nothing", "a" }, { "rumble_p1", "huge" } };
    run = Parse(badPads, {}, {});
    CHECK(run.warnings.size() == 3 && run.settings.padMap.Identity() && run.settings.rumble[0] == "normal");
    run = Parse({}, {}, { "--pad", "lb=a", "--rumble", "off" });
    CHECK(run.ok && run.settings.padMap.target[PadButtonIndex("lb")] == PadButtonIndex("a") &&
          run.settings.rumble[1] == "off");
    CHECK(!Parse({}, {}, { "--pad", "lb" }).ok);

    // The mouse (host/mouse.h): off by default, a file without its lines reads as before; the switch and mouse_ lines in
    // [input], then the game's section; a bad name warns. The Toy Box keys in [input]; Tab opens it too until key_toybox is set.
    {
        Run plain = Parse(pads, {}, {});
        CHECK(!plain.settings.mouse.enabled && plain.settings.toyboxKeys[0] == "F6" &&
              plain.settings.toyboxKeys[1] == "F7" && plain.settings.toyboxKeys[2] == "F8" &&
              plain.settings.toyboxKeys[3] == "F9" && plain.settings.toyboxTab);
        bool none = true;
        for (bool set : plain.settings.mouse.set)
            none = none && !set;
        CHECK(none);
        LauncherConfig mice;
        mice["input"] = { { "mouse", "1" }, { "key_toybox", "O" }, { "key_toybox_clear", "P" } };
        mice["ssa.input"] = { { "mouse", "1" }, { "mouse_y", "Mouse Middle" }, { "mouse_a", "none" },
            { "mouse_b", "Wheel Up" } };
        mice["giants.input"] = { { "mouse_x", "Mouse 4" } };
        run = Parse(mice, {}, {});
        CHECK(run.ok && run.warnings.empty() && run.settings.mouse.enabled);
        CHECK(run.settings.mouse.set[KeyIndex("y")] && run.settings.mouse.stored[KeyIndex("y")] == mouse::Middle);
        CHECK(run.settings.mouse.set[KeyIndex("a")] && run.settings.mouse.stored[KeyIndex("a")] == mouse::None);
        CHECK(run.settings.mouse.stored[KeyIndex("b")] == mouse::WheelUp && !run.settings.mouse.set[KeyIndex("x")]);
        CHECK(run.settings.toyboxKeys[0] == "O" && !run.settings.toyboxTab && run.settings.toyboxKeys[1] == "F7" &&
              run.settings.toyboxKeys[2] == "P");
        LauncherConfig onlyShared;
        onlyShared["input"] = { { "mouse", "1" }, { "mouse_start", "Mouse Middle" } }; // the global layout's mouse
        run = Parse(onlyShared, {}, {});
        CHECK(run.ok && run.warnings.empty() && run.settings.mouse.enabled &&
              run.settings.mouse.set[KeyIndex("start")] &&
              run.settings.mouse.stored[KeyIndex("start")] == mouse::Middle);
        onlyShared["ssa.input"] = { { "mouse", "0" }, { "mouse_start", "none" } }; // the game's own lines win
        run = Parse(onlyShared, {}, {});
        CHECK(!run.settings.mouse.enabled && run.settings.mouse.stored[KeyIndex("start")] == mouse::None);
        LauncherConfig badMice;
        badMice["ssa.input"] = { { "mouse", "maybe" }, { "mouse_y", "Mouse 9" }, { "mouse_nothing", "Mouse Left" } };
        badMice["input"] = { { "key_toybox", "NotAKey" } };
        run = Parse(badMice, {}, {});
        CHECK(run.warnings.size() == 4 && !run.settings.mouse.enabled && run.settings.toyboxKeys[0] == "F6" &&
              run.settings.toyboxTab);
    }

    {
        LauncherConfig paddleConfig;
        CHECK(RemapPad({}, PadMap(), 0x0F).buttons == 0);
        paddleConfig["input"] = { { "pad_right_paddle1", "x" }, { "pad_left_paddle1", "rt" },
            { "pad_right_paddle2", "b" }, { "pad_left_paddle2", "y" } };
        paddleConfig["ssa.input"]["pad_right_paddle1"] = "a";
        const auto paddleRun = Parse(paddleConfig, {}, {});
        CHECK(paddleRun.ok && paddleRun.warnings.empty());
        const PadMap& map = paddleRun.settings.padMap;
        GamepadState pad;
        CHECK(RemapPad(pad, map, 0x01).buttons == Button::A);
        CHECK(RemapPad(pad, map, 0x00).buttons == 0);
        pad.buttons = Button::A;
        CHECK(RemapPad(pad, map, 0x01).buttons == Button::A);
        CHECK(RemapPad(pad, map, 0x00).buttons == Button::A);
        pad.buttons = 0;
        CHECK(RemapPad(pad, map, 0x01).buttons == Button::A);
        CHECK(RemapPad(pad, map, 0x02).rightTrigger == 255);
        CHECK(RemapPad(pad, map, 0x0C).buttons == (Button::B | Button::Y));
        const auto off = Parse(paddleConfig, {}, { "--pad", "right_paddle1=none" });
        CHECK(off.ok && RemapPad(pad, off.settings.padMap, 0x01).buttons == 0);
        const auto invalid = Parse({}, {}, { "--pad", "a=right_paddle1" });
        CHECK(!invalid.ok || !invalid.warnings.empty());
    }

    {
        PadMap map;
        GamepadState pad;
        pad.buttons = Button::RightShoulder | Button::A;
        pad.thumbLX = 1234;
        CHECK(RemapPad(pad, map).buttons == pad.buttons); // nothing remapped: untouched
        map.target[PadButtonIndex("rb")] = int8_t(PadButtonIndex("b"));
        GamepadState out = RemapPad(pad, map);
        CHECK(out.buttons == (Button::B | Button::A) && out.thumbLX == 1234); // RB does B's job and no longer RB's
        map.target[PadButtonIndex("a")] = int8_t(PadButtonIndex("b")); // two buttons on one
        CHECK(RemapPad(pad, map).buttons == Button::B);
        map = PadMap();
        map.target[PadButtonIndex("a")] = int8_t(PadButtonIndex("b")); // a swap
        map.target[PadButtonIndex("b")] = int8_t(PadButtonIndex("a"));
        pad.buttons = Button::A;
        CHECK(RemapPad(pad, map).buttons == Button::B);
        pad.buttons = Button::B;
        CHECK(RemapPad(pad, map).buttons == Button::A);
        pad.buttons = Button::A | Button::B;
        CHECK(RemapPad(pad, map).buttons == (Button::A | Button::B));
        map = PadMap();
        map.target[PadButtonIndex("a")] = -1; // off
        pad.buttons = Button::A | Button::X;
        CHECK(RemapPad(pad, map).buttons == Button::X);
        map =
            PadMap(); // triggers: LT -> A (digital past 30), B -> RT (all the way), RT stays analog under another name
        map.target[PadButtonIndex("lt")] = int8_t(PadButtonIndex("a"));
        map.target[PadButtonIndex("b")] = int8_t(PadButtonIndex("rt"));
        pad = GamepadState();
        pad.leftTrigger = 200;
        pad.buttons = Button::B;
        out = RemapPad(pad, map);
        CHECK(out.buttons == Button::A && out.leftTrigger == 0 && out.rightTrigger == 255);
        pad.leftTrigger = 20; // under the threshold: not pressed
        CHECK(RemapPad(pad, map).buttons == 0);
        map = PadMap();
        map.target[PadButtonIndex("lt")] = int8_t(PadButtonIndex("rt"));
        pad = GamepadState();
        pad.leftTrigger = 90;
        out = RemapPad(pad, map);
        CHECK(out.leftTrigger == 0 && out.rightTrigger == 90);
    }
    CHECK(
        ScaleRumble(40000, "off") == 0 && ScaleRumble(40000, "normal") == 40000 && ScaleRumble(40000, "low") == 16000);
    CHECK(ScaleRumble(20000, "strong") == 32000 && ScaleRumble(60000, "strong") == 65535 &&
          ScaleRumble(40000, "bogus") == 40000);

    // Errors: unknown option, missing value, malformed --key.
    CHECK(!Parse({}, {}, { "--frobnicate" }).ok);
    CHECK(!Parse({}, {}, { "--scale" }).ok);
    CHECK(!Parse({}, {}, { "--key", "Space" }).ok);

    // Flags that end the run.
    CHECK(Parse({}, {}, { "--help" }).settings.help && Parse({}, {}, { "-h" }).settings.help);
    CHECK(Parse({}, {}, { "--version" }).settings.version);
    CHECK(Parse({}, {}, { "--list-gamepads" }).settings.listGamepads);
    CHECK(SettingsHelp("SSARecomp").find("--anisotropy") != std::string::npos);
    CHECK(
        DescribeSettings(Parse({}, {}, { "--scale", "2" }).settings).find("scale 2 (2240x1408)") != std::string::npos);

    // Debug screen: off by default, per-game persistence, strict booleans and isolation.
    CHECK(!Parse({}, {}, {}).settings.debugScreen);
    CHECK(Parse({ { "ssa.video", { { "debug_screen", "1" } } } }, {}, {}).settings.debugScreen);
    CHECK(!Parse({ { "giants.video", { { "debug_screen", "1" } } } }, {}, {}).settings.debugScreen);
    CHECK(!Parse({ { "video", { { "debug_screen", "1" } } }, { "ssa.video", { { "debug_screen", "0" } } } }, {}, {})
            .settings.debugScreen);
    run = Parse({ { "ssa.video", { { "debug_screen", "bad" } } } }, {}, {});
    CHECK(!run.settings.debugScreen && run.warnings.size() == 1);
    CHECK(Parse({ { "ssa.video", { { "debug_screen", "2" } } } }, {}, {}).settings.debugScreen == 2);
    run = Parse({ { "ssa.video", { { "debug_screen", "3" } } } }, {}, {});
    CHECK(run.settings.debugScreen == 0 && run.warnings.size() == 1);
    CHECK(DescribeSettings(Parse({ { "ssa.video", { { "debug_screen", "2" } } } }, {}, {}).settings)
              .find(", debug screen full") != std::string::npos);
    using namespace debugscreen;
    Rate rate;
    CHECK(rate.Update(0, 10) && rate.fps == 0 && !rate.ready);
    CHECK(!rate.Update(RefreshNs - 1, 25));
    CHECK(rate.Update(RefreshNs, 25) && rate.fps == 30 && rate.ready);
    CHECK(rate.Update(2 * RefreshNs, 25) && rate.fps == 0);
    CHECK(rate.Update(3 * RefreshNs, 1) && rate.fps == 0); // renderer reset
    CHECK(rate.Update(1, 1) && rate.fps == 0); // clock reset
    CHECK(LowOnePercent({}) == 0);
    std::array<uint64_t, 200> durations;
    durations.fill(10'000'000);
    CHECK(LowOnePercent(durations) == 100);
    durations[0] = 100'000'000;
    durations[1] = 50'000'000;
    CHECK(std::abs(LowOnePercent(durations) - 1000.0 / 75.0) < 0.00001);
    CHECK(LowOnePercent(std::span(durations).first(100)) == 10);
    CHECK(LowOnePercent(std::span(durations).first(99)) == 10);
    CHECK(std::abs(LowOnePercent(std::span(durations).first(101)) - 1000.0 / 75.0) < 0.00001);
    CHECK(durations[0] == 100'000'000 && durations[1] == 50'000'000); // sorting preserves graph order
    durations.fill(0);
    CHECK(LowOnePercent(durations) == 0);
    std::array<uint64_t, MaxFrames + 1> bounded;
    bounded.fill(10'000'000);
    bounded[0] = 1'000'000'000;
    CHECK(LowOnePercent(bounded) == 100); // the old sample lies outside the bounded history

    // The accent: a readable glow stays as it is, Trap Team's red is lightened to 4.5:1 on the strips.
    CHECK(ReadableAccent(0x6BBAFF) == 0x6BBAFF && ReadableAccent(0xBFE04A) == 0xBFE04A);
    uint32_t red = ReadableAccent(0xDE0018);
    CHECK(red != 0xDE0018 && (Luminance(red) + 0.05) / (Luminance(0x15171C) + 0.05) >= 4.5);
    CHECK(NextLevel(Off) == Compact && NextLevel(Compact) == Full && NextLevel(Full) == Off);

    char text[32];
    Bytes(text, sizeof(text), 3ull << 29);
    CHECK(std::string_view(text) == "1.50 GiB");
    Bytes(text, sizeof(text), 100ull << 20);
    CHECK(std::string_view(text) == "100 MiB");
    Bytes(text, sizeof(text), 0, false);
    CHECK(std::string_view(text) == "n/a");
    Label(text, sizeof(text), "folder/private");
    CHECK(std::string_view(text) == "n/a");
    Label(text, 5, "abcdef");
    CHECK(std::string_view(text) == "abcd");
    Label(text, sizeof(text), "a\nb");
    CHECK(std::string_view(text) == "a b");
    Label(text, 2, "écran");
    CHECK(std::string_view(text).empty());
    Label(text, 3, "écran");
    CHECK(std::string_view(text) == "é");
    Label(text, sizeof(text), "C:\\private\\data");
    CHECK(std::string_view(text) == "n/a");
    Label(text, sizeof(text), "Skylanders: Trap Team");
    CHECK(std::string_view(text) == "Skylanders: Trap Team");
    Label(text, sizeof(text), "game n/a  host 2");
    CHECK(std::string_view(text) == "game n/a  host 2");
    Label(text, sizeof(text), "an/a/b");
    CHECK(std::string_view(text) == "n/a");
    Label(text, sizeof(text), "@");
    CHECK(std::string_view(text) == "n/a");
    Panel panel;
    panel.Add(Group::Frame, "fps", "30");
    panel.Add(Group::Frame, "frame", "33.3 ms");
    panel.Add(Group::Guest, "level", "level_027");
    CHECK(panel.count == 3 && panel.StartsGroup(0) && !panel.StartsGroup(1) && panel.StartsGroup(2));
    for (int row = 0; row < 50; row++)
        panel.Add(Group::Frame, "fps", "30");
    CHECK(panel.count == panel.rows.size());

    // The log's first lines name what differs from the defaults: a new setting's default must be known there too.
    const std::string changed = logtext::ChangedSettings(DescribeSettings(Parse({}, {}, {}).settings));
    CHECK(changed == "all as by default");
    if (changed != "all as by default")
        printf("not known as defaults: %s\n", changed.c_str());

    printf("settings test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
