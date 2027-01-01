// Arkeyan-Builder: builds the game on the player's machine from their disc and the player kit (docs/tools/arkeyan-builder.md).
//
//   Arkeyan-Builder --iso <iso or copied game data folder> --out <game dir> [--kit <kit dir>] [--jobs N] [--toolchain <dir>]
//
// The kit holds several games (kit.txt: games=ssa,giants,swapforce,trapteam). The disc's default.xex, by its SHA-256,
// identifies one (config/<id>/game.txt); everything below then comes from that game's part of the kit.
//
// Steps: the compiler (llvm-mingw on Windows, zig's clang on Linux and macOS: downloaded and checked), the disc's files
// (default.xex, its loaded image, the shader archives), the game code (XenonRecomp, a separate program of the kit), the
// shaders (XenosRecomp, likewise), the code layout record (a kit with layout_record=), compiling and linking against
// the kit's prebuilt runtime, then a short headless run of the new game that saves the shaders it builds at run time (Bink
// movies) and a rebuild of the shader cache with them; on macOS the new game then has the system compile its shaders.
// Work files stay in <game dir>/arkeyan-work (or its existing ssabuild-work), so a rerun only redoes what changed.
#include "host/collection/datadir.h"
#include "host/env.h"
#include <stb_image.h>
#include <stb_image_write.h>
#include "host/xex_title.h"
#include "game_icon.h"
#include "game_config.h"
#include "edition.h"
#include "guest_layout.h"
#include "install_guard.h"
#include "host/art/game_art.h"
#include "host/art/game_text.h"
#include "host/collection/json.h"
#include "hd_textures.h"
#include "language_layers.h"
#include "disc/languages.h"
#include "host/art/lux_images.h"
#include "host/texture_pack.h"
#include "igz_shaders.h"
#include "menu_music.h"
#include "movie_pass.h"
#include "apu/xma_decoder.h"
#include "process.h"
#include "rso_link.h"
#include "wii_build.h"
#include "wiiu_build.h"
#include "android_package.h"
#include "ctr_package.h"
#include "mono_aot.h"
#include "disc/wii_disc.h"
#include "host/art/ctr_disc.h"
#include "disc/wiiu_title.h"
#include "disc/wua.h"
#include "shader_cache_literals.h"
#include "compile_budget.h"
#include "sha256.h"
#include "kit_programs.h"
#include "game_apk.h"
#include "toolchain_fetch.h"
#include "background_task.h"
#include "version_resource.h"
#include "capabilities.h"
#ifndef ARKEYAN_BUILDER_VERSION // set by CMake for Arkeyan-Builder; a test that includes this file has none
#define ARKEYAN_BUILDER_VERSION "0.0.0"
#endif
#include "vfs.h"
#include <image.h>
#include <toml++/toml.hpp>
#include <algorithm>
#include <atomic>
#include <memory>
#include <charconv>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <optional>
#include <thread>

namespace
{
    using namespace arkeyan_builder;
    // The compiler Arkeyan-Builder downloads: the one the kit's runtime was built with (tools/make_kit.sh), pinned by SHA-256.
    struct Toolchain
    {
        const char* name;
        const char* folder; // the archive's top folder
        const char* url;
        const char* sha256;
        uint64_t size;
        unsigned extractedMB;
        const char* compiler; // in the folder
    };
#ifdef _WIN32
    constexpr Toolchain Compiler = { "llvm-mingw 20260922", "llvm-mingw-20260922-ucrt-x86_64",
        "https://github.com/mstorsjo/llvm-mingw/releases/download/20260922/llvm-mingw-20260922-ucrt-x86_64.zip",
        "e3ad77d117a4bea19a7a3b333341824d79a5a371004a10e25b8504e7b3047666", 190725905, 750,
        "bin/x86_64-w64-mingw32-clang++.exe" };
    constexpr const char* Exe = ".exe";
#elif !defined(__ANDROID__)
    // zig's clang with its own libc++, libc headers and stubs: no system compiler, headers, -dev package or Xcode is
    // needed; on Linux the game targets glibc 2.34 whatever the distribution (docs/tools/arkeyan-builder.md). The kit
    // records the same version.
    constexpr const char* ZigVersion = "0.17.0";
#ifdef __APPLE__
    constexpr Toolchain Compiler = { "zig 0.17.0", "zig-aarch64-macos-0.17.0",
        "https://ziglang.org/download/0.17.0/zig-aarch64-macos-0.17.0.tar.xz",
        "b607e9b9234790a008116ae5bdb71c6243b84b9fb42a53a9e70fde41c06c536a", 53985220, 422, "zig" };
#else
    constexpr Toolchain Compiler = { "zig 0.17.0", "zig-x86_64-linux-0.17.0",
        "https://ziglang.org/download/0.17.0/zig-x86_64-linux-0.17.0.tar.xz",
        "1cbe9df9f27e6b78d14ccbca43b6703a404ef79ef1c463de901d7f088d4e2026", 57332648, 410, "zig" };
#endif
    constexpr const char* Exe = "";
#else
    constexpr const char* Exe = "";
#endif

    std::mutex g_outputMutex;

    void Emit(const std::string& kind, const std::string& text)
    {
        std::string line = text;
        std::replace(line.begin(), line.end(), '\n', ' ');
        std::replace(line.begin(), line.end(), '\r', ' ');
        std::lock_guard lock(g_outputMutex);
        fprintf(stdout, "@%s%s%s\n", kind.c_str(), line.empty() ? "" : " ", line.c_str());
        fflush(stdout);
    }

    void Log(const std::string& text) { Emit("log", text); }
    // Each step's duration goes to the log when the next step (or the end) comes: "timing <id> <seconds> s".
    std::string g_stepId;
    std::chrono::steady_clock::time_point g_stepStart;

    void EndStep()
    {
        if (!g_stepId.empty())
        {
            auto seconds =
                std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - g_stepStart);
            Log("timing " + g_stepId + " " + std::to_string(seconds.count()) + " s");
        }
        g_stepId.clear();
    }

    void Step(const char* id, const char* title)
    {
        EndStep();
        g_stepId = id;
        g_stepStart = std::chrono::steady_clock::now();
        Emit("step", std::string(id) + " " + title);
    }
    void Progress(uint64_t done, uint64_t total)
    {
        Emit("progress", std::to_string(done) + " " + std::to_string(total));
    }

    struct Failure
    {
        std::string message;
    };

    [[noreturn]] void Fail(const std::string& message) { throw Failure{ message }; }

    // A compile whose compiler Windows could not start (CompilerDidNotStart): Compile fetches the compiler again.
    struct CompilerNotStarted : Failure
    {};

    std::string CompileFailure(const std::string& file, int result)
    {
        if (CompilerDidNotStart(result))
        {
            char code[16];
            snprintf(code, sizeof code, "0x%08X", unsigned(result));
            return std::string("the compiler cannot start (") + code +
                   "): one of its files is missing or blocked by an antivirus";
        }
        return "compiling " + file + " failed (exit code " + std::to_string(result) + ")";
    }

    // Moves a freshly written file or folder into place. On Windows an antivirus (Defender) opens new files to scan them,
    // and a rename of a folder whose files are open fails with "Access is denied" until it lets go: try again for about
    // ten seconds, then copy and delete instead (a tester's compiler extraction, 2026-11-12).
    bool RenameWithRetries(const fs::path& from, const fs::path& to, std::error_code& error)
    {
        for (int attempt = 0; attempt < 40; attempt++)
        {
            fs::rename(from, to, error);
            if (!error)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        return false;
    }

    [[maybe_unused]] void MoveIntoPlace(const fs::path& from, const fs::path& to)
    {
        std::error_code error;
        if (RenameWithRetries(from, to, error))
            return;
        const std::string renameError = error.message();
        fs::remove_all(to, error);
        fs::copy(from, to, fs::copy_options::recursive, error);
        if (error)
        {
            fs::remove_all(to, error);
            Fail("could not move " + Slashes(from.filename()) + " into place (" + renameError +
                 "): another program, often the antivirus, keeps its files open; press Retry in a minute");
        }
        fs::remove_all(from, error);
    }

    std::string ReadText(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    void WriteText(const fs::path& path, const std::string& text)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();
        if (!file)
            Fail("cannot write " + Slashes(path));
    }

    void WriteBytes(const fs::path& path, const void* data, size_t size)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(static_cast<const char*>(data), std::streamsize(size));
        file.close();
        if (!file)
            Fail("cannot write " + Slashes(path));
    }

    // The last lines of a tool's log, as @log lines.
    void LogTail(const fs::path& log, size_t lines = 25)
    {
        std::vector<std::string> all;
        std::ifstream file(log);
        for (std::string line; std::getline(file, line);)
            all.push_back(line);
        for (size_t i = all.size() > lines ? all.size() - lines : 0; i < all.size(); i++)
            Log(all[i]);
    }

    // A digest of the content of a file or of every file under a folder (names and bytes, in name order): what decides
    // whether a result is still valid, where a time or a path would change with each unpacked kit.
    std::string ContentDigest(const fs::path& path)
    {
        if (fs::is_regular_file(path))
            return Sha256File(path);
        std::map<std::string, std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(path))
            if (entry.is_regular_file())
                files[Slashes(fs::relative(entry.path(), path))] = Sha256File(entry.path());
        std::string text;
        for (const auto& [name, sha] : files)
            text.append(name).append("=").append(sha).append("\n");
        return Sha256Text(text);
    }

    // Copies when the content differs, so unchanged files keep their time (and their objects stay valid).
    bool CopyIfDifferent(const fs::path& from, const fs::path& to)
    {
        std::error_code error;
        if (fs::exists(to, error) && fs::file_size(from) == fs::file_size(to, error) && ReadText(from) == ReadText(to))
            return false;
        fs::copy_file(from, to, fs::copy_options::overwrite_existing);
        return true;
    }

    struct Options
    {
        fs::path iso;
        fs::path update; // --update <folder>: a Wii U game's update, only when the player gave it
        fs::path out;
        fs::path kit;
        fs::path toolchain;
        unsigned jobs = 0;
        bool jobsGiven = false; // --jobs: that many compilers, whatever the memory
        bool iconOnly = false; // --icon-only: make the game's icon (GameIcon) and stop; a check, no build
        fs::path
            menuMusic; // --menu-music <file.wav>: write the game's main menu theme there (MenuMusic) and stop; no build
        fs::path logo, scenes; // --logo <file.png>, --scenes <list.txt>: write those pictures (Pictures), no build
        std::string hdTextures; // --hd-textures <off|2x|auto>: the HD texture step (HdTextures); alone without --out
        fs::path languages; // --languages <disc>|off: another edition's languages (Languages); alone without --out
        bool editionReport = false; // --edition-report <disc>: print what the disc is (EditionReportCommand) and stop
        fs::path apkKey; // --apk-key <file>: Android, the key that signs the game's APK (made there the first time)
    };

    struct Build
    {
        Options options;
        Game game;
        fs::path work;
        std::map<std::string, std::string> kit; // kit.txt
        std::string platform; // windows-x64, macos-arm64, linux-x64
        std::map<std::string, std::string> vars; // ${NAME} in the command templates
        fs::path exe; // the built game
        bool macos = false; // the kit's platform
        bool cross = false; // a Windows kit driven from another OS (a developer check)
        bool moviesShort = false; // the movie pass ended short and the game allows it: installed, but not stamped
        std::unique_ptr<BackgroundTask> toolchainTask; // the compiler's download, which Compile waits for
        fs::path toolchainRoot; // the downloaded compiler; written by toolchainTask, read after it is waited for
        std::string compilerVersion; // in every compile key (CompilerVersion)
        disc::WiiUTitle wiiu; // a Wii U game's folders (IdentifyGame)
        std::string wiiuStamp; // ... and their DiscStamp
        bool wiiuTried = true; // ... and whether game.txt lists their executable
    };

    // Per-game folder of a kit part: <kit>/<part>/<game id>/.
    fs::path GameDir(const Build& build, const char* part) { return build.options.kit / part / build.game.id; }

    // A program the install runs: in the kit's bin/, or on Android beside Arkeyan-Builder (kit_programs.h).
    fs::path KitProgramPath(const Build& build, const std::string& program)
    {
        return KitProgram(HostProgramLayout, build.options.kit, ExecutableDirectory(), program, Exe);
    }

    // A command line as the freshness key sees it: the kit's folder (a new one for every update) written as <kit>.
    std::string CommandText(const Build& build, const std::vector<std::string>& args)
    {
        const std::string kit = Slashes(build.options.kit);
        std::string text;
        for (std::string arg : args)
        {
            for (size_t at = arg.find(kit); at != std::string::npos; at = arg.find(kit, at + 5))
                arg.replace(at, kit.size(), "<kit>");
            text += arg + "\n";
        }
        return text;
    }

    // One argument per line, ${NAME} replaced; a line that is exactly ${OBJECTS} becomes the object list.
    std::vector<std::string> ExpandTemplate(
        const Build& build, const char* name, const std::vector<std::string>& objects)
    {
        std::vector<std::string> args;
        std::ifstream file(GameDir(build, "commands") / name);
        if (!file)
            Fail("the kit has no commands/" + build.game.id + "/" + name);
        for (std::string line; std::getline(file, line);)
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
                continue;
            if (line == "${OBJECTS}")
            {
                args.insert(args.end(), objects.begin(), objects.end());
                continue;
            }
            for (const auto& [key, value] : build.vars)
            {
                std::string token = "${" + key + "}";
                for (size_t at = line.find(token); at != std::string::npos; at = line.find(token, at + value.size()))
                    line.replace(at, token.size(), value);
            }
            if (line.find("${") != std::string::npos)
                Fail(std::string("unknown variable in commands/") + name + ": " + line);
            args.push_back(line);
        }
        return args;
    }

    // Arguments after the program go through a response file: no command line length limit, and paths with spaces or
    // accents are passed as they are (clang reads it as UTF-8, GNU quoting). zig's driver (Linux, macOS) gets them
    // all on the command line instead: its own response-file reader opens a quote at any apostrophe and never closes
    // it ("Spyro's", a home folder "O'Brien"), and their command line has room for the whole link.
    std::vector<std::string> WithResponseFile(const std::vector<std::string>& args, const fs::path& rsp)
    {
        if (args.size() > 1 && (args[1] == "c++" || args[1] == "cc"))
            return args;
        std::string text;
        for (size_t i = 1; i < args.size(); i++)
        {
            std::string quoted = "\"";
            for (char c : args[i])
            {
                if (c == '"' || c == '\\')
                    quoted += '\\';
                quoted += c;
            }
            text += quoted + "\"\n";
        }
        if (ReadText(rsp) != text)
            WriteText(rsp, text);
        return { args[0], "@" + Slashes(rsp) };
    }

    // --- toolchain -------------------------------------------------------------------------------------------------

    // The first line the compiler prints about itself, for the compile keys: its path can stay the same for another
    // compiler (--toolchain). The other lines name its folder, which an Android update moves.
    std::string CompilerVersion(const Build& build, const std::vector<std::string>& command)
    {
        RunOptions run;
        run.log = build.work / "logs" / "compiler_version.txt";
        if (Run(command, run) != 0)
        {
            LogTail(run.log, 10);
            Fail("the compiler does not start (" + command.front() + ")");
        }
        std::string text = ReadText(run.log);
        return text.substr(0, text.find_first_of("\r\n"));
    }

#ifndef __ANDROID__
    bool HasCompiler(const fs::path& root) { return fs::exists(root / Compiler.compiler); }
    bool ToolchainReady(const fs::path& root) { return HasCompiler(root) && fs::exists(root / "ssabuild-ready.txt"); }

    // Downloads, checks and extracts Compiler into the cache; returns its folder. It runs beside the next steps:
    // no @progress (the running step owns it), and `stop` ends it when the install fails meanwhile.
    fs::path DownloadToolchain(const fs::path& logs, const fs::path& cache, const std::atomic<bool>& stop)
    {
        fs::path root = cache / Compiler.folder;
        fs::path ready = root / "ssabuild-ready.txt";
        fs::create_directories(cache);
        // The launcher builds two games at once with one cache: the other install may be fetching this compiler, and
        // the paths below are shared. Its result is used once it is done.
        FileLock lock;
        fs::path lockFile = root;
        lockFile += ".lock";
        if (!lock.Acquire(
                lockFile, [&]() { return stop.load(); },
                []() { Log("waiting for another install's compiler download"); }))
            Fail("could not lock " + Slashes(lockFile) + " to prepare the compiler");
        if (ToolchainReady(root))
            return root;
        std::string url = Compiler.url;
        fs::path archive = cache / url.substr(url.rfind('/') + 1);
        if (!fs::exists(archive) || fs::file_size(archive) != Compiler.size)
        {
            Log("downloading " + url + " (" + std::to_string(Compiler.size >> 20) + " MB)");
            fs::path part = archive;
            part += ".part";
            fs::remove(part);
#ifdef _WIN32
            // In-process (WinHTTP): no curl.exe is started, and no program that antivirus heuristics distrust.
            std::string failure;
            bool downloaded = HttpDownload(url, part, [&](uint64_t) { return !stop; }, failure);
            if (!downloaded)
                Fail(std::string("could not download the compiler (") + Compiler.name +
                     "): check the internet connection (" + failure + ")");
#else
            RunOptions run;
            run.cwd = cache;
            run.log = logs / "download.log";
            run.poll = [&]() { return stop.load(); };
            // curl, else wget (a desktop has one of them; neither needs root).
            int result =
                Run({ "curl", "-fL", "--retry", "3", "--retry-delay", "5", "-o", part.filename().string(), url }, run);
            if (result == -1 || result == 127)
                result = Run({ "wget", "-q", "--tries=3", "-O", part.filename().string(), url }, run);
            if (result != 0)
            {
                LogTail(run.log, 10);
                Fail(std::string("could not download the compiler (") + Compiler.name +
                     "): check the internet connection" + (result == -1 ? " (no curl or wget found)" : ""));
            }
#endif
            MoveIntoPlace(part, archive);
        }
        Log("checking " + Slashes(archive.filename()));
        std::string sha = Sha256File(archive);
        if (sha != Compiler.sha256)
        {
            fs::remove(archive);
            Fail("the downloaded compiler does not match its SHA-256 (" + sha + "); it was deleted, try again");
        }
        Log("extracting the compiler (about " + std::to_string(Compiler.extractedMB) + " MB)");
        fs::path staging = cache / "extracting";
        fs::remove_all(staging);
        fs::remove_all(root);
        fs::create_directories(staging);
#ifdef _WIN32
        std::string failure;
        if (!ExtractZip(
                archive, staging, [&](uint64_t, uint64_t) { return !stop; }, failure) ||
            !HasCompiler(staging / Compiler.folder))
            Fail("could not extract " + Slashes(archive) + (failure.empty() ? "" : " (" + failure + ")"));
#else
        RunOptions run;
        run.cwd = staging;
        run.log = logs / "extract.log";
        run.poll = [&]() { return stop.load(); };
        int result = Run({ "tar", "-xJf", archive.string() }, run);
        if (result != 0 || !HasCompiler(staging / Compiler.folder))
        {
            LogTail(run.log, 10);
            Fail("could not extract " + Slashes(archive));
        }
#endif
        MoveIntoPlace(staging / Compiler.folder, root);
        fs::remove_all(staging);
        WriteText(ready, std::string(Compiler.sha256) + "\n");
        std::error_code error;
        fs::remove(archive, error); // the extracted copy no longer needs it
        return root;
    }

    void UseToolchain(Build& build, const fs::path& root)
    {
#ifdef _WIN32
        build.vars["CXX"] = Slashes(root / Compiler.compiler);
        build.compilerVersion = CompilerVersion(build, { build.vars["CXX"], "--version" });
        Log("compiler: " + build.vars["CXX"]);
#else
        // zig builds its libc++ for this target on the first link (a few minutes, once) into its global cache, next
        // to the compiler; its local cache keeps a copy of every object and of the game, so it goes in the work
        // folder and is emptied after each compile and link (ClearCompilerCache).
        SetEnv("ZIG_GLOBAL_CACHE_DIR", (root.parent_path() / (std::string(Compiler.folder) + "-cache")).string());
        SetEnv("ZIG_LOCAL_CACHE_DIR", (build.work / "zig-cache").string());
        build.vars["CXX"] = (root / Compiler.compiler).string();
        build.compilerVersion = CompilerVersion(build, { build.vars["CXX"], "version" });
        Log("compiler: " + build.vars["CXX"] + " (" + Compiler.name + ")");
#endif
    }

    // A compiler at hand is used at once; else its download (a few hundred MB, once per computer) starts beside the
    // disc, code and shader steps, which do not need it, and Compile waits for it (WaitForToolchain).
    void FindOrFetchToolchain(Build& build)
    {
        fs::path cache = build.options.toolchain;
        if (!cache.empty() && HasCompiler(cache))
            return UseToolchain(build, cache);
        if (cache.empty())
        {
            cache = datadir::Toolchains(); // <data root>/toolchains (datadir.h)
            if (cache.empty())
                cache = build.work / "toolchains";
        }
        if (ToolchainReady(cache / Compiler.folder))
        {
            build.toolchainRoot = cache / Compiler.folder;
            return UseToolchain(build, build.toolchainRoot);
        }
        Log("downloading " + std::string(Compiler.name) + " beside the next steps");
        build.toolchainTask = std::make_unique<BackgroundTask>([&build, cache, logs = build.work / "logs"](
                                                                   const std::atomic<bool>& stop) {
            auto start = std::chrono::steady_clock::now();
            build.toolchainRoot = DownloadToolchain(logs, cache, stop);
            auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start);
            Log("compiler ready after " + std::to_string(seconds.count()) + " s");
        });
    }
#endif

    // Before the first compile: the compiler's download, if it was started; a failed download fails the install here.
    void WaitForToolchain(Build& build)
    {
#ifndef __ANDROID__
        if (!build.toolchainTask)
            return;
        Log("waiting for the compiler download");
        auto start = std::chrono::steady_clock::now();
        build.toolchainTask->Wait();
        build.toolchainTask.reset();
        auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start);
        Log("waited " + std::to_string(seconds.count()) + " s for the compiler");
        UseToolchain(build, build.toolchainRoot);
#else
        (void)build;
#endif
    }

    void PrepareToolchain(Build& build)
    {
        Step("toolchain", "Preparing the compiler");
#ifdef _WIN32
        FindOrFetchToolchain(build);
#else
        if (build.cross)
        {
            fs::path clang = build.options.toolchain / "bin" / "x86_64-w64-mingw32-clang++";
            if (!fs::exists(clang))
                Fail("a Windows kit on this OS needs --toolchain <an llvm-mingw 20260922 release for this OS>");
            build.vars["CXX"] = clang.string();
            build.compilerVersion = CompilerVersion(build, { clang.string(), "--version" });
            Log("compiler: " + clang.string() + " (cross build)");
            return;
        }
#if defined(__ANDROID__)
        // clang and lld ship beside Arkeyan-Builder in the app's native library folder (tools/android/build.sh).
        fs::path clang = KitProgramPath(build, "clang");
        if (!fs::exists(clang))
            Fail("no compiler at " + clang.string() + ": reinstall the launcher");
        build.vars["CXX"] = clang.string();
        build.compilerVersion = CompilerVersion(build, { clang.string(), "--version" });
        build.vars["LD"] = KitProgramPath(build, "lld-gnu-ld").string();
        Log("compiler: " + clang.string());
#else
        if (build.kit["zig"] != ZigVersion)
            Fail("the kit was built with zig " + build.kit["zig"] + ", this Arkeyan-Builder uses " + ZigVersion);
        FindOrFetchToolchain(build);
#endif
#endif
    }

    // --- disc ------------------------------------------------------------------------------------------------------

    // Identifies the disc image cheaply (path, size, time): a rerun with the same image skips the disc steps.
    std::string DiscStamp(const Build& build)
    {
        if (build.game.platform == "wiiu")
            return build.wiiuStamp;
        std::error_code error;
        // A copy of the game data (a folder, game_data.h) is stamped by its manifest, which changes with the copy.
        fs::path stamped =
            fs::is_directory(build.options.iso, error) ? build.options.iso / "gamedata.manifest" : build.options.iso;
        auto size = fs::file_size(stamped, error);
        auto time =
            std::chrono::duration_cast<std::chrono::seconds>(fs::last_write_time(stamped, error).time_since_epoch())
                .count();
        return "game=" + build.game.id + "\niso=" + Slashes(fs::absolute(build.options.iso)) +
               "\nsize=" + std::to_string(size) + "\ntime=" + std::to_string(static_cast<long long>(time)) + "\n";
    }

    // The kit's games: every config/<id>/game.txt of kit.txt's games=.
    std::vector<Game> KitGames(const Build& build)
    {
        std::vector<Game> games;
        for (const std::string& id : SplitList(build.kit.count("games") ? build.kit.at("games") : ""))
        {
            auto values = ReadKeyValues(build.options.kit / "config" / id / "game.txt");
            if (values.empty())
                Fail(std::string("the kit lists the game ")
                        .append(id)
                        .append(" but has no config/")
                        .append(id)
                        .append("/game.txt"));
            games.push_back(ReadGame(id, std::move(values)));
        }
        return games;
    }

    // A .wua, or a folder that is no copied game data (gamedata.manifest): only a Wii U game comes that way.
    bool IsWiiUGame(const fs::path& path)
    {
        return disc::WuaArchive::IsWua(path) ||
               (fs::is_directory(path) && !fs::is_regular_file(path / "gamedata.manifest"));
    }

    // The game's files as every reader of its pictures and sounds takes them.
    bool OpenGameFiles(const Build& build, DiscFileSystem& files)
    {
        if (build.game.platform == "wiiu")
            return files.OpenWiiU(Slashes(build.wiiu.Base()).c_str(), Slashes(build.wiiu.Update()).c_str());
        return files.Open(Slashes(build.options.iso).c_str());
    }

    // The same for its pictures alone, a 3DS game's too: `files` or `title`, the one opened, must outlive the result.
    std::optional<art::Disc> OpenPictures(const Build& build, DiscFileSystem& files, disc::CtrTitle& title)
    {
        std::string error;
        if (build.game.platform == "3ds")
            return title.Open(Slashes(build.options.iso).c_str(), error) ? std::optional(art::ReadFrom(title))
                                                                         : std::nullopt;
        return OpenGameFiles(build, files) ? std::optional(art::ReadFrom(files)) : std::nullopt;
    }

    WiiULinker g_wiiuLinker = LinkWiiUExecutable; // a test's own

    // A Wii U game's file for a program that opens it itself: one inside a .wua is copied to the work folder first.
    fs::path WiiUHostFile(const Build& build, const std::string& path)
    {
        std::string bytes;
        if (fs::path file = build.wiiu.Resolve(path); !file.empty() || !build.wiiu.Read(path, bytes))
            return file;
        const fs::path copy = build.work / "wua" / fs::path(path).filename();
        fs::create_directories(copy.parent_path());
        WriteText(copy, bytes);
        return copy;
    }

    // A Wii U game's folders: its title ID or product code says which game, its executable's SHA-256 which version (the
    // base game's or the update's). Another version or region is tried: its hooks are bound by name, and the link refuses
    // the one that lacks some (PrepareWiiUTitle). Everything below is keyed by the content of what this version uses,
    // never by the folders' paths.
    void IdentifyWiiU(Build& build, const std::vector<Game>& games)
    {
        const disc::WiiUProblem problem = build.wiiu.Open(build.options.iso, build.options.update);
        if (problem != disc::WiiUProblem::None)
            Fail(disc::WiiUProblemText(problem));
        char title[17];
        snprintf(title, sizeof title, "%016llX", (unsigned long long)build.wiiu.TitleId());
        const Game* game = FindGameByWiiUTitle(games, build.wiiu.TitleId(), build.wiiu.Product());
        if (game == nullptr)
            Fail(std::string("this Wii U game is not supported by this kit (title ID ") + title + ")");
        std::string bytes;
        if (!build.wiiu.Read(game->wiiu.rpx, bytes))
            Fail("the Wii U game has no " + game->wiiu.rpx + ": it is incomplete");
        const std::string sha = Sha256Text(bytes);
        const auto& known = game->wiiu.rpxSha256;
        const auto release = std::find(known.begin(), known.end(), sha);
        const std::string version = std::to_string(build.wiiu.Version());
        build.wiiuTried = release != known.end();
        build.game = *game;
        std::string shaders; // of the archives this version has
        for (const std::string& archive : game->wiiu.shaders)
            if (build.wiiu.Read(archive, bytes))
                shaders += "shaders=" + Sha256Text(bytes) + "\n";
        if (shaders.empty())
            Fail("the Wii U game has no " +
                 (game->wiiu.shaders.empty() ? std::string("shaders") : game->wiiu.shaders.front()) +
                 ": it is incomplete");
        build.wiiuStamp =
            "game=" + game->id + "\ntitle=" + title + "\nversion=" + version + "\nrpx=" + sha + "\n" + shaders;
        const size_t index = size_t(release - known.begin());
        const std::string region = disc::WiiURegion(build.wiiu.Product());
        if (!build.wiiuTried)
            Log("this version was never tried with these tools: " + (region.empty() ? "" : region + ", ") +
                "title ID " + title + ", " + fs::path(game->wiiu.rpx).filename().string() + " SHA-256 " + sha);
        Log("game: " + game->name + " (" +
            (index < game->releases.size() ? game->releases[index] : "version " + version) + ", " +
            (build.wiiu.HasUpdate() ? "with its update" : "without an update") + ")");
    }

    // Which of the kit's games the disc is: default.xex's SHA-256 against every config/<id>/game.txt, else its loaded
    // image against the supported releases' (another edition of the same code: docs/tools/edition_finder.md). An unknown
    // disc stops here, before anything is downloaded or built.
    void IdentifyGame(Build& build)
    {
        std::vector<Game> games = KitGames(build);
        if (games.empty())
            Fail("this kit lists no game (kit.txt has no games=)");

        if (IsWiiUGame(build.options.iso))
            return IdentifyWiiU(build, games);
        if (!build.options.update.empty())
            Fail("--update is for a Wii U game");
        std::string extension = build.options.iso.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return char(std::tolower(c)); });
        if (IsCtrPackage(build.options.iso))
        {
            const CtrMatch match = IdentifyCtr(games, build.options.iso);
            build.game = *match.game;
            const std::string region = CtrRegion(match.product);
            if (!match.tried)
                Log("this version was never tried with these tools: " + (region.empty() ? "" : region + ", ") +
                    "product code " + match.product + ", .code SHA-256 " + match.codeSha256);
            Log("game: " + build.game.name + " (" + (region.empty() ? match.product : region) + ")");
            return;
        }
        if (extension == ".rvz")
        {
            disc::WiiDisc disc;
            std::string error;
            if (!disc.Open(Slashes(build.options.iso).c_str(), error))
                Fail("cannot read the Wii RVZ disc: " + error);
            if (const Game* game = FindGameByWiiId(games, disc.GameId()))
            {
                build.game = *game;
                Log("game: " + game->name + " (Wii disc " + disc.GameId() + ")");
                return;
            }
            Fail("this Wii disc is not supported by this kit (disc ID " + disc.GameId() + ")");
        }
        if (IsAndroidPackage(build.options.iso))
        {
            // Beside the install when there is one; the pictures are asked for without one.
            const fs::path scratch =
                (build.work.empty() ? fs::temp_directory_path() : build.work) /
                ("android-package-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            const auto hashes = ApkHashes(build.options.iso, scratch);
            const Game* game = FindGameByApk(games, hashes);
            if (game == nullptr)
                Fail("this Android package is not supported by this kit: it must be the original one, not modified"
                     " (SHA-256 " +
                     (hashes.empty() ? std::string("none") : hashes.front()) + ")");
            build.game = *game;
            Log("game: " + game->name + " (Android)");
            return;
        }

        DiscFileSystem fileSystem;
        if (!fileSystem.Open(Slashes(build.options.iso).c_str()))
            Fail("not an Xbox 360 disc image: " + Slashes(build.options.iso));
        std::vector<uint8_t> xex = fileSystem.ReadAll("default.xex");
        if (xex.empty())
            Fail("the disc has no default.xex: it is not an Xbox 360 game disc");
        std::string sha = Sha256Text(std::string(reinterpret_cast<const char*>(xex.data()), xex.size()));
        if (const Game* game = FindGame(games, sha))
        {
            build.game = *game;
            Log("game: " + game->name + " (default.xex " + sha.substr(0, 12) + "...)");
            return;
        }
        auto execution = ReadExecutionInfo(xex);
        Image image = XexImageReadable(xex) ? Image::ParseImage(xex.data(), xex.size()) : Image{};
        size_t release = 0;
        if (execution && image.data != nullptr)
        {
            std::string imageSha = Sha256Bytes(image.data.get(), image.size);
            if (const Game* game = FindGameByImage(games, execution->titleId, imageSha, &release))
            {
                build.game = *game;
                Log("game: " + game->name + ", " + RegionLabel(ReadRegion(xex)) + " edition (default.xex " +
                    sha.substr(0, 12) + "...), the same game code as " +
                    (release < game->releases.size() ? game->releases[release] : std::string("a supported release")));
                return;
            }
        }
        std::string supported;
        for (const Game& game : games)
            supported += (supported.empty() ? "" : ", ") + game.name;
        Fail("this disc is not one of the games these tools build (" + supported +
             "): update the game tools (default.xex SHA-256 " + sha + ")");
    }

    // --edition-report: what the disc is, for a "New disc edition" issue (edition.h). Works without a kit.
    int EditionReportCommand(Build& build)
    {
        DiscFileSystem disc;
        if (!disc.Open(Slashes(build.options.iso).c_str()))
            Fail("not an Xbox 360 disc image, or the file is incomplete");
        std::string error;
        const std::vector<Game> games = KitGames(build);
        fingerprint::Code code;
        auto edition = ReadDiscEdition(disc, games, error, &code);
        if (!edition)
            Fail(error);
        std::string tools = "Arkeyan-Builder " + (build.kit.count("version") ? build.kit["version"] : std::string("?"));
        // Other game code: optional address diagnostics from supported-release references, when available.
        std::optional<std::vector<fingerprint::Found>> found;
        const EditionMatch match = MatchEdition(*edition, games);
        if (match.game != nullptr && match.sameXex < 0 && match.sameImage < 0 && !code.words.empty())
            found = FindEditionAddresses(code, build.options.kit / "config" / match.game->id / "fingerprints.txt");
        fputs(EditionReport(*edition, games, tools, found ? &*found : nullptr).c_str(), stdout);
        fflush(stdout);
        return 0;
    }

    // The cards' element and type icons and the hats' icons into the game's data folder (art::Icons, art::Hats), so that
    // every installed game's Toy Box and the launcher show them before this game is first played. Not needed to build: a
    // failure is only logged.
    void CardIcons(const Build& build)
    {
        DiscFileSystem fileSystem;
        if (!OpenGameFiles(build, fileSystem))
            return;
        art::Extraction found = art::Extract(build.game.id, art::ReadFrom(fileSystem), {}, art::Icons | art::Hats);
        // The icons found by their texture's pack hash, as the HD step names textures.
        int hashed = art::ExtractHashedIcons(build.game.id, art::ReadFrom(fileSystem),
            [](const art::alchemy::IgzFile& file, const art::alchemy::IgzFile::Picture& picture) -> uint64_t {
                hdtex::Source source;
                return hdtex::SourceOf(file, picture, source) ? source.hash : 0;
            });
        Log("card icons: " + std::to_string(found.icons + hashed) + " in " + Slashes(art::IconFolder(build.game.id)));
        if (found.hats > 0)
            Log("hat icons: " + std::to_string(found.hats) + " in " + Slashes(art::HatFolder(build.game.id)));
    }

    // The game is linked here and copied into --out only once the whole install succeeded (Publish): an install stopped
    // halfway, an update above all, leaves the previous game whole.
    fs::path StageFolder(const Build& build) { return build.work / "stage"; }

    // What an installed Android game reads, beside its program.
    fs::path GameFiles(const Build& build) { return build.options.out / "game-files"; }

    void ReadDisc(Build& build)
    {
        Step("disc", build.game.platform == "android" ? "Reading the game's package"
                     : build.game.platform == "wiiu"  ? "Reading the game's folders"
                     : build.game.platform == "3ds"   ? "Reading the game's file"
                                                      : "Reading the disc");
        if (build.game.platform == "3ds")
        {
            const bool changed = PrepareCtrPackage(build.options.iso, build.work);
            Log(changed ? "the game's program is unpacked" : "up to date");
            return;
        }
        if (build.game.platform == "wiiu")
        {
            const fs::path hooks = GameDir(build, "config") / "hooks.txt";
            if (!fs::is_regular_file(hooks))
                Fail("the kit has no config/" + build.game.id + "/hooks.txt: update the game tools");
            const bool changed =
                PrepareWiiUTitle(build.work, build.wiiuStamp, build.kit["version"] + " " + build.kit["build"],
                    WiiUHostFile(build, build.game.wiiu.rpx), ReadText(hooks), g_wiiuLinker, Log, build.wiiuTried);
            Log(changed ? "the game's executable is linked" : "up to date");
            return;
        }
        if (build.game.platform == "android")
        {
            const bool changed = PrepareAndroidPackage(
                build.game, build.options.iso, build.work, GameFiles(build), DiscStamp(build), Progress);
            Log(changed ? "the game's files are unpacked" : "up to date");
            return;
        }
        if (build.game.platform == "wii")
        {
            disc::WiiDisc image;
            bool open = false;
            const bool changed = PrepareWiiDisc(build.game, build.work, DiscStamp(build), [&](const std::string& path) {
                if (!open)
                {
                    std::string error;
                    if (!image.Open(Slashes(build.options.iso).c_str(), error))
                        Fail("cannot read the Wii RVZ disc: " + error);
                    if (!FindGameByWiiId({ build.game }, image.GameId()))
                        Fail("the Wii disc ID changed since identification");
                    open = true;
                }
                for (const auto& file : image.Files())
                    if (!file.directory && file.path == path)
                    {
                        std::vector<uint8_t> bytes(file.size);
                        if (!image.Read(file.offset, bytes.data(), bytes.size()))
                            Fail("cannot read " + path + " from the Wii disc");
                        return bytes;
                    }
                Fail("the Wii disc has no " + path);
            });
            Log(changed ? "ELF and RSO extracted and linked" : "up to date");
            return;
        }
        fs::path disc = build.work / "disc";
        fs::path input = build.work / "shaders" / "input";
        fs::path stamp = disc / "stamp.txt";
        std::string expected = DiscStamp(build);
        bool fromArchive = build.game.shaders.rfind("igz:", 0) == 0;
        size_t unsupported = 0;
        // Every extracted input must survive; one surviving container is not a complete extraction.
        std::string inventory = DiscShaderInventory(input);
        if (ReadText(stamp) == expected && fs::exists(disc / "default.xex") && !inventory.empty() &&
            ReadText(disc / "shaders.txt") == inventory)
        {
            if (auto warning = ReadText(disc / "warnings.txt"); !warning.empty())
                Emit("warn", warning);
            Log("up to date");
            return;
        }
        fs::remove(stamp);
        fs::create_directories(disc);
        // A changed disc or incomplete extraction also invalidates its captured run-time shaders.
        fs::remove_all(input);
        fs::remove_all(build.work / "movies");
        fs::create_directories(input);

        DiscFileSystem fileSystem;
        if (!fileSystem.Open(Slashes(build.options.iso).c_str()))
            Fail("not an Xbox 360 disc image: " + Slashes(build.options.iso));
        std::vector<uint8_t> xex = fileSystem.ReadAll("default.xex");
        if (xex.empty())
            Fail("the disc has no default.xex: is it " + build.game.name + "?");
        WriteBytes(disc / "default.xex", xex.data(), xex.size());

        if (fromArchive && build.game.shaders != "igz:all")
        {
            // Alchemy: every shader is in one IGA archive (games/giants/docs/shaders.md, games/swapforce/docs/shaders.md).
            std::string path = build.game.shaders.substr(4);
            std::vector<uint8_t> archive = fileSystem.ReadAll(path);
            Progress(1, 3);
            ShaderExtraction extraction;
            if (archive.empty() || !ExtractArchiveShaders(archive, input, extraction))
                Fail("the disc has no readable " + path + ": is it " + build.game.name + "?");
            Log(path + ": " + std::to_string(extraction.entries) + " entries, " + std::to_string(extraction.igz) +
                " IGZ, " + std::to_string(extraction.vertex + extraction.pixel) + " shaders (" +
                std::to_string(extraction.vertex) + " vertex, " + std::to_string(extraction.pixel) + " pixel)");
            unsupported += extraction.unsupported;
            if (extraction.vertex + extraction.pixel == 0)
                Fail("no shader found in " + path + ": is this the right disc?");
            Progress(3, 3);
        }
        else if (fromArchive)
        {
            // Trap Team scans the .arc/.bld pairs across the disc, deduplicating shared containers.
            std::vector<std::string> files;
            for (const auto& file : fileSystem.Files())
                files.push_back(file.first);
            auto paths = ShaderArchivePaths(build.game.shaders, files);
            if (paths.empty())
                Fail("no shader archive found: is this " + build.game.name + "?");
            // Decoding the archives (LZMA) is the long part: one per job at once, then written in disc order, so the
            // files, the counts and the log are those of a one-by-one pass.
            struct Decoded
            {
                bool ready = false, ok = false;
                ShaderExtraction extraction;
                std::vector<ArchiveShader> shaders;
            };
            std::vector<Decoded> decoded(paths.size());
            std::mutex mutex;
            std::condition_variable readyChanged;
            std::atomic<size_t> next = 0;
            std::atomic<bool> stop = false;
            std::vector<std::thread> workers;
            struct JoinOnExit // a failure below must not leave a thread running
            {
                std::atomic<bool>& stop;
                std::vector<std::thread>& workers;
                ~JoinOnExit()
                {
                    stop = true;
                    for (auto& worker : workers)
                        worker.join();
                }
            } joinOnExit{ stop, workers };
            for (unsigned t = 0; t < std::min<size_t>(build.options.jobs, paths.size()); t++)
            {
                workers.emplace_back([&]() {
                    for (size_t i; !stop && (i = next++) < paths.size();)
                    {
                        Decoded result;
                        try
                        {
                            std::vector<uint8_t> archive = fileSystem.ReadAll(paths[i]);
                            result.ok =
                                !archive.empty() && CollectArchiveShaders(archive, result.extraction, result.shaders);
                        }
                        catch (const std::exception&)
                        {
                            result.ok = false;
                        }
                        std::lock_guard lock(mutex);
                        decoded[i] = std::move(result);
                        decoded[i].ready = true;
                        readyChanged.notify_all();
                    }
                });
            }
            std::set<std::string> seen;
            size_t total = 0;
            for (size_t i = 0; i < paths.size(); i++)
            {
                const auto& path = paths[i];
                Decoded current;
                {
                    std::unique_lock lock(mutex);
                    readyChanged.wait(lock, [&]() { return decoded[i].ready; });
                    current = std::move(decoded[i]);
                }
                if (!current.ok)
                    Fail("the disc has no readable " + path + ": is it " + build.game.name + "?");
                ShaderExtraction& extraction = current.extraction;
                if (!WriteArchiveShaders(current.shaders, input, extraction, seen))
                    Fail("cannot write the shaders of " + path);
                Log(path + ": " + std::to_string(extraction.entries) + " entries, " + std::to_string(extraction.igz) +
                    " IGZ, " + std::to_string(extraction.vertex + extraction.pixel) + " shaders (" +
                    std::to_string(extraction.vertex) + " vertex, " + std::to_string(extraction.pixel) + " pixel)");
                unsupported += extraction.unsupported;
                total += extraction.vertex + extraction.pixel;
                Progress(i + 1, paths.size());
            }
            if (total == 0)
                Fail("no shader found in " + build.game.shaders + ": is this the right disc?");
            Log(std::to_string(total) + " distinct disc shaders");
        }
        else
        {
            for (const char* name : { "shaders.lsa", "effects.lsa" })
            {
                std::vector<uint8_t> data = fileSystem.ReadAll(name);
                if (data.empty())
                    Fail(std::string("the disc has no ") + name + ": is it " + build.game.name + "?");
                WriteBytes(input / name, data.data(), data.size());
            }
            Progress(3, 4);
            // The loaded image of default.xex: XenosRecomp finds the shaders embedded in it.
            Image image = Image::ParseImage(xex.data(), xex.size());
            if (image.data == nullptr)
                Fail("cannot decrypt default.xex");
            WriteBytes(input / "default.xex.image", image.data.get(), image.size);
            Log("default.xex: " + std::to_string(xex.size() >> 10) + " KB, image " + std::to_string(image.size >> 10) +
                " KB");
            Progress(4, 4);
        }
        std::string warning;
        if (unsupported)
            warning = std::to_string(unsupported) +
                      " unreadable or unsupported archive entries; some shaders may be missing. Update the game tools.";
        WriteText(disc / "warnings.txt", warning);
        if (!warning.empty())
            Emit("warn", warning);
        WriteText(disc / "shaders.txt", DiscShaderInventory(input));
        WriteText(stamp, expected);
    }

    // default.xex's loaded image; no data when it cannot be read.
    Image DiscImage(const Build& build)
    {
        const std::string bytes = ReadText(build.work / "disc" / "default.xex");
        const std::vector<uint8_t> xex(bytes.begin(), bytes.end());
        return XexImageReadable(xex) ? Image::ParseImage(xex.data(), xex.size()) : Image{};
    }

    // --- kit format ------------------------------------------------------------------------------------------------

    // kit.txt's kit_format= (#72, docs/release/launcher/kit_contract.md). None: a kit whose runtimes were compiled
    // against the headers XenonRecomp wrote for our own discs (ppc_config_sha256.<id>, ppc_context_sha256). 2: runtimes
    // compiled from public sources (tools/abi): the ABI ids of those headers (abi.context, abi.policy.<id>) and a code
    // layout record the install writes (layout_record=).
    bool PublicAbiKit(const Build& build) { return build.kit.count("kit_format") != 0; }

    // A kit.txt value, empty when the key is missing.
    std::string KitValue(const Build& build, const std::string& key)
    {
        auto found = build.kit.find(key);
        return found == build.kit.end() ? std::string() : found->second;
    }

    bool Sha256Like(const std::string& text)
    {
        return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
    }

    // Refuses a kit this Arkeyan-Builder cannot check, before any step.
    void CheckKitFormat(const Build& build)
    {
        if (!PublicAbiKit(build))
        {
            if (build.kit.count("layout_record"))
                Fail("this kit has a code layout record but no kit_format=: update the game tools");
            return;
        }
        if (KitValue(build, "kit_format") != "2")
            Fail("this kit's format (" + KitValue(build, "kit_format") +
                 ") is not one this Arkeyan-Builder knows: update the game tools");
        if (!build.kit.count("layout_record"))
            Fail("this kit (format 2) has no layout_record=: update the game tools");
        std::vector<std::string> keys = { "abi.context" };
        std::stringstream games(KitValue(build, "games"));
        for (std::string id; std::getline(games, id, ',');)
            if (!id.empty() &&
                ReadGame(id, ReadKeyValues(build.options.kit / "config" / id / "game.txt")).platform == "xbox360")
                keys.push_back("abi.policy." + id);
        for (const std::string& key : keys)
            if (!Sha256Like(KitValue(build, key)))
                Fail("this kit has no valid " + key + "=: update the game tools");
    }

    // The policy macros of a generated ppc_config.h, as tools/abi/headers.py compares them: every
    // "#define PPC_CONFIG_<NAME>" line (up to its end of line), in order, each followed by a newline.
    std::string PolicyLines(const std::string& config)
    {
        std::string lines;
        std::stringstream text(config);
        for (std::string line; std::getline(text, line);)
        {
            line = line.substr(0, line.find('\r'));
            size_t at = line.find_first_not_of(" \t");
            if (at == std::string::npos || line[at] != '#')
                continue;
            at = line.find_first_not_of(" \t", at + 1);
            if (at == std::string::npos || line.compare(at, 6, "define") != 0)
                continue;
            size_t name = line.find_first_not_of(" \t", at + 6);
            if (name == std::string::npos || name == at + 6 || line.compare(name, 11, "PPC_CONFIG_") != 0)
                continue;
            size_t end = line.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_", name + 11);
            if (end == name + 11 ||
                (end != std::string::npos && (isalnum((unsigned char)line[end]) || line[end] == '_')))
                continue;
            lines += line + "\n";
        }
        return lines;
    }

    // Which header of a translation (ppc/) does not carry a format-2 kit's ABI; empty if both do.
    std::string AbiMismatch(const Build& build, const fs::path& ppc)
    {
        if (!fs::is_regular_file(ppc / "ppc_config.h") ||
            Sha256Text(PolicyLines(ReadText(ppc / "ppc_config.h"))) != KitValue(build, "abi.policy." + build.game.id))
            return "ppc_config.h";
        if (!fs::is_regular_file(ppc / "ppc_context.h") ||
            Sha256File(ppc / "ppc_context.h") != KitValue(build, "abi.context"))
            return "ppc_context.h";
        return {};
    }

    // The kit's part of the translation's stamp. A legacy kit: its two header hashes. A format-2 kit: the SHA-256s of
    // the translated headers once they carry its ABI, the very values a legacy kit had checked them against, so moving
    // an install to this format translates nothing again; "abi" (never stamped) while they do not.
    std::string KitStamp(const Build& build, const fs::path& ppc)
    {
        if (!PublicAbiKit(build))
            return "\nkit_config=" + KitValue(build, "ppc_config_sha256." + build.game.id) +
                   "\nkit_context=" + KitValue(build, "ppc_context_sha256") + "\n";
        if (!AbiMismatch(build, ppc).empty())
            return "\nkit_config=abi\nkit_context=abi\n";
        return "\nkit_config=" + Sha256File(ppc / "ppc_config.h") +
               "\nkit_context=" + Sha256File(ppc / "ppc_context.h") + "\n";
    }

    // --- game code -------------------------------------------------------------------------------------------------

    // A new translation over the previous one: the files that are the same keep their objects, and the ones only the
    // previous one had (another version, with more code) go, or they would be compiled and linked with this one's.
    void TakeTranslation(const fs::path& from, const fs::path& ppc)
    {
        std::vector<fs::path> stale;
        for (const auto& entry : fs::directory_iterator(ppc))
            if (entry.path().filename() != "shader_cache.cpp" && !fs::exists(from / entry.path().filename()))
                stale.push_back(entry.path());
        for (const fs::path& file : stale)
            fs::remove(file);
        size_t changed = 0;
        size_t count = 0;
        for (const auto& entry : fs::directory_iterator(from))
        {
            count++;
            if (CopyIfDifferent(entry.path(), ppc / entry.path().filename()))
                changed++;
        }
        Log(std::to_string(count) + " files, " + std::to_string(changed) + " changed");
    }

    void TranslateCode(Build& build)
    {
        Step("recompile", "Translating the game code");
        fs::path ppc = build.work / "ppc";
        fs::path stamp = ppc / "stamp.txt";
        // What the translation depends on: the disc, XenonRecomp itself, its config and the context header it is given,
        // and the headers the kit's runtime expects. Not the kit's build or folder: a runtime-only update keeps ppc/.
        std::map<std::string, std::string> files;
        for (const auto& entry : fs::directory_iterator(GameDir(build, "config")))
            if (entry.path().filename() != "game.txt")
                files[Slashes(entry.path().filename())] = Sha256File(entry.path());
        std::string config;
        for (const auto& [name, sha] : files)
            config.append(name).append("=").append(sha).append(",");
        const bool wii = build.game.platform == "wii";
        const std::string module = wii ? "\nelf=" + Sha256File(build.work / "disc" / "main.elf") +
                                             "\nmodule=" + Sha256File(build.work / "disc" / "ppc_module_link.h")
                                       : std::string();
        const std::string base = DiscStamp(build) + "config=" + Sha256Text(config) +
                                 "\ntranslator=" + Sha256File(KitProgramPath(build, "XenonRecomp")) +
                                 "\ncontext=" + Sha256File(build.options.kit / "share" / "ppc_context.h") + module;
        const std::string inventory = wii ? WiiTranslationInventory(ppc) : std::string();
        const std::string expected = base + (wii ? "\nwii_translation=1\n" + inventory : KitStamp(build, ppc));
        const bool complete = !wii || (!inventory.empty() && Sha256File(ppc / "ppc_module_link.h") ==
                                                                 Sha256File(build.work / "disc" / "ppc_module_link.h"));
        if (ReadText(stamp) == expected && complete)
        {
            Log("up to date");
            return;
        }

        if (build.cross)
            Fail("a cross build reuses ppc/ and the shader cache of a native run (docs/tools/arkeyan-builder.md)");
        fs::remove(stamp);
        // XenonRecomp reads its paths relative to the TOML (../private/default.xex, ../ppc): lay it out that way, with
        // relative paths only (its file APIs may not take UTF-8).
        fs::path xenon = build.work / "xenon";
        fs::remove_all(xenon);
        fs::create_directories(xenon / "config");
        if (!wii)
            fs::create_directories(xenon / "private");
        fs::create_directories(xenon / "ppc");
        fs::create_directories(ppc);
        for (const auto& entry : fs::directory_iterator(GameDir(build, "config")))
            if (entry.path().filename() != "game.txt")
                fs::copy_file(entry.path(), xenon / "config" / entry.path().filename());
        if (wii)
        {
            const auto table = toml::parse(ReadText(GameDir(build, "config") / build.game.toml));
            StageWiiTranslation(build.work, xenon, table["main"]["file_path"].value_or(std::string()),
                table["main"]["out_directory_path"].value_or(std::string()));
        }
        else
            fs::copy_file(build.work / "disc" / "default.xex", xenon / "private" / "default.xex");
        fs::copy_file(build.options.kit / "share" / "ppc_context.h", xenon / "ppc_context.h");

        RunOptions run;
        run.cwd = xenon;
        run.log = build.work / "logs" / "xenonrecomp.log";
        int result =
            Run({ Slashes(KitProgramPath(build, "XenonRecomp")), "config/" + build.game.toml, "ppc_context.h" }, run);
        if (result != 0 || !fs::is_regular_file(xenon / "ppc" / "ppc_config.h") ||
            (wii && !fs::is_regular_file(xenon / "ppc" / "ppc_context.h")))
        {
            LogTail(run.log);
            Fail("XenonRecomp failed (exit code " + std::to_string(result) + ")");
        }
        if (wii)
        {
            fs::copy_file(build.work / "disc" / "ppc_module_link.h", xenon / "ppc" / "ppc_module_link.h",
                fs::copy_options::overwrite_existing);
            if (WiiTranslationInventory(xenon / "ppc").empty())
                Fail("XenonRecomp produced no Wii game code");
        }

        // The kit's runtime was compiled against these two headers (a format-2 kit: their public policy and context):
        // another disc version would not match it.
        std::string mismatch = !wii && PublicAbiKit(build) ? AbiMismatch(build, xenon / "ppc") : std::string();
        if (!mismatch.empty())
            Fail("this disc does not match the kit (" + mismatch + " differs): the kit's " + build.game.name +
                 " runtime was built for another version of the game");
        for (const char* header : { "ppc_config.h", "ppc_context.h" })
        {
            if (wii || PublicAbiKit(build))
                break;
            std::string key =
                std::string(header) == "ppc_config.h" ? "ppc_config_sha256." + build.game.id : "ppc_context_sha256";
            if (Sha256File(xenon / "ppc" / header) != build.kit[key])
                Fail(std::string("this disc does not match the kit (") + header + " differs): the kit's " +
                     build.game.name + " runtime was built for another version of the game");
        }

        TakeTranslation(xenon / "ppc", ppc);
        fs::remove_all(xenon);
        WriteText(
            stamp, wii ? base + "\nwii_translation=1\n" + WiiTranslationInventory(ppc) : base + KitStamp(build, ppc));
    }

    // The ARM library to ppc/, where Compile takes the code of every game, and its loaded image beside the program.
    // The Android game's libraries as ReadDisc unpacks them: its own first, then those it loads, in game.txt's order.
    std::vector<fs::path> AndroidLibraries(const Build& build)
    {
        std::vector<fs::path> files{ build.work / "disc" / "game.so" };
        for (const std::string& library : build.game.android.libraries)
            files.push_back(build.work / "disc" / PathFromUtf8(library).filename());
        return files;
    }

    // The libraries, then the C#'s modules, translated together (docs/tools/toolchain/armrecomp.md).
    void TranslateAndroid(Build& build, const std::vector<fs::path>& libraries)
    {
        Step("recompile", "Translating the game code");
        const fs::path ppc = build.work / "ppc", stamp = ppc / "stamp.txt";
        const fs::path translator = KitProgramPath(build, "ArkeyanArmRecomp");
        auto expected = [&] {
            std::map<std::string, std::string> files;
            for (const auto& entry : fs::directory_iterator(ppc))
                if (entry.is_regular_file() && entry.path() != stamp)
                    files[Slashes(entry.path().filename())] = Sha256File(entry.path());
            std::string text;
            for (const fs::path& library : libraries)
                text += "library=" + Sha256File(library) + "\n";
            text += "translator=" + Sha256File(translator) + "\n";
            for (const auto& [name, hash] : files)
                text.append(name).append("=").append(hash).append("\n");
            return text;
        };
        if (fs::is_regular_file(stamp) && ReadText(stamp) == expected())
            Log("up to date");
        else
        {
            fs::remove_all(ppc);
            fs::create_directories(ppc);
            RunOptions run;
            run.cwd = build.work;
            run.log = build.work / "logs" / "armrecomp.log";
            // The first library at the translator's usual base, the others after it.
            std::vector<std::string> command{ Slashes(translator), Slashes(libraries.front()), "ppc", "10000000" };
            for (size_t i = 1; i < libraries.size(); i++)
                command.push_back(Slashes(libraries[i]));
            const int result = Run(command, run);
            if (result != 0 || !fs::is_regular_file(ppc / "arm_func_mapping.cpp"))
            {
                LogTail(run.log);
                Fail("ArkeyanArmRecomp failed (exit code " + std::to_string(result) + ")");
            }
            WriteText(stamp, expected());
        }
        fs::create_directories(StageFolder(build));
        CopyIfDifferent(ppc / "image.bin", StageFolder(build) / "game-image.bin");
    }

    void Compile(Build& build);
    void Link(Build& build);

    // The compiler assembling for the game's processor: Mono writes ARM assembly, LLVM's assembler reads it.
    std::vector<std::string> ArmAssembler(const Build& build)
    {
        const std::string compiler = build.vars.at("CXX");
        if (PathFromUtf8(compiler).filename().string().rfind("zig", 0) == 0)
            return { compiler, "cc", "-target", "arm-linux-androideabi", "-mcpu=cortex_a9", "-c" };
        return { compiler, "--target=armv7a-linux-androideabi", "-mfloat-abi=softfp", "-mfpu=vfpv3", "-c" };
    }

    // Android: the first program's APK, which the launcher installs and starts once (@run-game) with every assembly to
    // compile in ARKEYAN_MONO_AOT; it writes each one's assembly into <data>/aot and creates the exit file when done.
    void CompileMonoOnDevice(Build& build, const fs::path& apk, const fs::path& image, const fs::path& obb,
        const fs::path& data, const std::vector<fs::path>& sources)
    {
        std::string names;
        for (const fs::path& source : sources)
            names += (names.empty() ? "" : ";") + Slashes(source.filename());
        const fs::path folder = data.parent_path(), exited = folder / "exited.txt", run = folder / "run.txt";
        fs::remove(exited);
        const std::vector<std::pair<std::string, std::string>> environment = { { "ARKEYAN_MONO_AOT", names },
            { "ARKEYAN_EXIT_FILE", exited.string() }, { "SDL_AUDIO_DRIVER", "dummy" } };
        const std::string request = GameRunRequest(apk.string(), GameApkPackage(build.game.id),
            { image.string(), obb.string(), (GameFiles(build) / "assets").string(), data.string() }, environment,
            exited.string());
        if (request.empty())
            Fail("a path of the C# step holds a line break");
        WriteText(run, request);
        Log("the launcher installs the game and runs it once to compile its C#");
        Emit("run-game", Slashes(run));
        // The player taps "Install" first, and grants the game its storage on a first start.
        const auto asked = std::chrono::steady_clock::now();
        while (!fs::exists(exited))
        {
            if (std::chrono::steady_clock::now() - asked > std::chrono::minutes(60))
                Fail("the game did not compile its C#: install incomplete, retry the install");
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    // A Unity game's C#, compiled ahead of time by its own Mono, as its build did (games/cloudpatrol/README.md): a first
    // program, translated from the libraries up to libmono.so, runs Mono's compiler on each assembly (mono_aot.h of the
    // runtime), then each module is assembled; the translator reads the objects as libraries. Returns the modules.
    std::vector<fs::path> MonoModules(Build& build)
    {
        const std::string& assemblies = build.game.android.monoAssemblies;
        if (assemblies.empty())
            return {};
        std::vector<fs::path> first = AndroidLibraries(build);
        const auto mono = std::find_if(
            first.begin(), first.end(), [](const fs::path& file) { return file.filename() == "libmono.so"; });
        if (mono == first.end())
            Fail("the game's recipe has assemblies but no libmono.so: update the game tools");
        first.erase(mono + 1, first.end());
        std::vector<fs::path> sources;
        for (const auto& entry : fs::directory_iterator(GameFiles(build) / PathFromUtf8(assemblies)))
            if (entry.path().extension() == ".dll")
                sources.push_back(entry.path());
        std::sort(sources.begin(), sources.end());
        if (sources.empty())
            Fail("the game's package has no C# assemblies");

        const fs::path aot = build.work / "aot", stamp = aot / "stamp.txt";
        std::vector<fs::path> modules;
        std::string expected = "mono_aot=1\n";
        for (const fs::path& library : first)
            expected += "library=" + Sha256File(library) + "\n";
        for (const fs::path& source : sources)
        {
            expected += Slashes(source.filename()) + "=" + Sha256File(source) + "\n";
            modules.push_back(aot / (source.filename().string() + ".so")); // the name Mono opens beside the assembly
        }
        if (ReadText(stamp) == expected &&
            std::all_of(modules.begin(), modules.end(), [](const fs::path& m) { return fs::is_regular_file(m); }))
            return modules;

        // The first program: the game's own runtime, which compiles instead of playing when asked (mono_aot.h). The
        // build's own steps make it, in a folder of its own.
        struct FirstProgram
        {
            Build& build;
            fs::path work, out;
            ~FirstProgram()
            {
                build.work = work;
                build.options.out = out;
            }
        };
        fs::path program, programWork = build.work / "mono";
        {
            const FirstProgram restore{ build, build.work, build.options.out };
            build.work = programWork;
            build.options.out = programWork / "out";
            fs::create_directories(build.work / "logs");
            TranslateAndroid(build, first);
            Compile(build);
            Link(build);
            program = build.exe;
        }

        Step("mono", "Compiling the game's C#");
        fs::remove(stamp);
        const fs::path data = aot / "data", library = data / "mono" / "lib" / "mono" / "2.0";
        fs::remove_all(data);
        fs::create_directories(library);
        fs::create_directories(data / "aot");
        for (const fs::path& source : sources)
            fs::copy_file(source, library / source.filename());
        fs::path obb;
        for (const auto& entry : fs::directory_iterator(GameFiles(build)))
            if (entry.path().extension() == ".obb")
                obb = entry.path();
        // Android runs code only from an installed app: the launcher installs the first program as the game and starts
        // it once, which compiles every assembly (docs/release/launcher/android.md, "A Unity game's C#").
        const bool device = build.platform == "android-arm64";
        if (device)
            CompileMonoOnDevice(build, program, programWork / "ppc" / "image.bin", obb, data, sources);
        for (size_t i = 0; i < sources.size(); i++)
        {
            const std::string name = Slashes(sources[i].filename());
            Progress(i, sources.size());
            RunOptions run;
            run.cwd = programWork;
            run.log = build.work / "logs" / ("mono-" + name + ".log");
            run.timeoutSeconds = 1800;
            int result = 0;
            if (!device)
            {
                SetEnv("ARKEYAN_MONO_AOT", name);
                result = Run({ Slashes(program), Slashes(programWork / "ppc" / "image.bin"), Slashes(obb),
                                 Slashes(GameFiles(build) / "assets"), Slashes(data) },
                    run);
                SetEnv("ARKEYAN_MONO_AOT", "");
            }
            const fs::path assembly = data / "aot" / (name + ".s");
            if (result != 0 || !fs::is_regular_file(assembly))
            {
                if (!device)
                    LogTail(run.log);
                Fail("Mono could not compile " + name + " (exit code " + std::to_string(result) + ")");
            }
            const fs::path prepared = aot / (name + ".s");
            WriteText(prepared, PrepareMonoAssembly(ReadText(assembly)));
            fs::remove(assembly);
            std::vector<std::string> command = ArmAssembler(build);
            command.insert(command.end(), { Slashes(prepared), "-o", Slashes(modules[i]) });
            run.log = build.work / "logs" / ("assemble-" + name + ".log");
            run.timeoutSeconds = 0;
            if (Run(command, run) != 0 || !fs::is_regular_file(modules[i]))
            {
                LogTail(run.log);
                Fail("the compiler could not assemble " + name);
            }
            fs::remove(prepared);
        }
        Progress(sources.size(), sources.size());
        fs::remove_all(data);
        WriteText(stamp, expected);
        Log(std::to_string(sources.size()) + " assemblies compiled");
        return modules;
    }

    // The package, the C#'s modules if the game has them, then the translation of all of it.
    void TranslateAndroid(Build& build)
    {
        ReadDisc(build);
        std::vector<fs::path> libraries = AndroidLibraries(build);
        for (const fs::path& module : MonoModules(build))
            libraries.push_back(module);
        TranslateAndroid(build, libraries);
    }

    void TranslateCtr(Build& build)
    {
        ReadDisc(build);
        Step("recompile", "Translating the game code");
        const fs::path ppc = build.work / "ppc", stamp = ppc / "stamp.txt";
        const fs::path translator = KitProgramPath(build, "ArkeyanArmRecomp");
        auto expected = [&] {
            std::string text = "ctr=1\ntranslator=" + Sha256File(translator) + "\n";
            for (const char* name : { "code.bin", "exheader.bin" })
                text += std::string(name) + "=" + Sha256File(build.work / "disc" / name) + "\n";
            std::map<std::string, std::string> files;
            if (fs::is_directory(ppc))
                for (const auto& entry : fs::directory_iterator(ppc))
                    if (entry.is_regular_file() && entry.path() != stamp)
                        files[entry.path().filename().string()] = Sha256File(entry.path());
            for (const auto& [name, hash] : files)
                text.append(name).append("=").append(hash).append("\n");
            return text;
        };
        if (fs::is_regular_file(ppc / "arm_func_mapping.cpp") && ReadText(stamp) == expected())
            return;
        fs::remove_all(ppc);
        fs::create_directories(ppc);
        RunOptions run;
        run.cwd = build.work;
        run.log = build.work / "logs" / "armrecomp.log";
        const int result = Run({ Slashes(translator), "--3ds", "disc/code.bin", "disc/exheader.bin", "ppc" }, run);
        if (result != 0 || !fs::is_regular_file(ppc / "arm_func_mapping.cpp"))
        {
            LogTail(run.log);
            Fail("ArkeyanArmRecomp failed (exit code " + std::to_string(result) + ")");
        }
        WriteText(stamp, expected());
    }

    void TranslateWii(Build& build)
    {
        ReadDisc(build);
        TranslateCode(build);
    }

    // --- code layout record ---------------------------------------------------------------------------------------

    // A kit with layout_record= (#72, docs/release/launcher/kits_without_disc.md) has runtimes built with
    // ARKEYAN_LAYOUT_RECORD and no record: the install writes one (runtime/guest_layout.h), which LoadXex checks.
    bool LayoutRecordKit(const Build& build)
    {
        return build.game.platform == "xbox360" && build.kit.count("layout_record") != 0;
    }

    const char* const LayoutRecordName = "guest_layout_record";

    // The four bounds XenonRecomp writes to ppc_config.h ("#define PPC_IMAGE_BASE 0x82000000ull"); false if one is
    // missing or malformed.
    bool GeneratedLayout(const std::string& config, GuestLayout& layout)
    {
        const std::pair<const char*, uint32_t*> fields[] = { { "PPC_IMAGE_BASE", &layout.imageBase },
            { "PPC_IMAGE_SIZE", &layout.imageSize }, { "PPC_CODE_BASE", &layout.codeBase },
            { "PPC_CODE_SIZE", &layout.codeSize } };
        for (const auto& [name, value] : fields)
        {
            const std::string prefix = std::string("\n#define ") + name + " 0x";
            size_t at = config.find(prefix);
            if (at == std::string::npos || config.find(prefix, at + 1) != std::string::npos)
                return false;
            const char* begin = config.data() + at + prefix.size();
            const char* end = config.data() + config.size();
            uint64_t parsed = 0;
            auto result = std::from_chars(begin, end, parsed, 16);
            if (result.ec != std::errc{} || parsed > UINT32_MAX ||
                std::string_view(result.ptr, end - result.ptr).rfind("ull\n", 0) != 0)
                return false;
            *value = uint32_t(parsed);
        }
        return true;
    }

    // Checks the bounds of the generated ppc_config.h against the executable the code was translated from (`parsed`,
    // its code range the envelope of its code sections, as XenonRecomp computes it) and writes layout/: the record's
    // source, which includes only guest_layout.h, and a copy of the kit's guest_layout.h.
    void WriteLayoutRecord(const Build& build, const GuestLayout& parsed, const std::string& imageSha256)
    {
        GuestLayout generated;
        if (!GeneratedLayout(ReadText(build.work / "ppc" / "ppc_config.h"), generated))
            Fail("the translated game code has no code layout (ppc_config.h): translate it again");
        if (!(generated == parsed))
            Fail("the translated game code does not match this disc's executable (code layout): translate it again");
        GuestLayoutRecord record{ GuestLayoutVersion, generated, {} };
        if (imageSha256.size() != 64 || imageSha256.find_first_not_of("0123456789abcdef") != std::string::npos)
            Fail("no SHA-256 of the executable's image for the code layout record");
        memcpy(record.imageSha256, imageSha256.data(), 64);
        std::string problem = CheckGuestLayout(record, parsed, imageSha256);
        if (!problem.empty())
            Fail("this game's code layout cannot be used: " + problem);

        fs::path dir = build.work / "layout";
        fs::create_directories(dir);
        CopyIfDifferent(build.options.kit / "share" / "guest_layout.h", dir / "guest_layout.h");
        char text[512];
        snprintf(text, sizeof(text),
            "// Written by Arkeyan-Builder: the code layout of this install's translated code "
            "(runtime/guest_layout.h).\n"
            "#include \"guest_layout.h\"\n\n"
            "const GuestLayoutRecord g_guestLayoutRecord = { %u, { 0x%08X, 0x%X, 0x%08X, 0x%X }, \"%s\" };\n",
            record.version, generated.imageBase, generated.imageSize, generated.codeBase, generated.codeSize,
            record.imageSha256);
        fs::path source = dir / (std::string(LayoutRecordName) + ".cpp");
        if (ReadText(source) != text)
            WriteText(source, text);
    }

    // Writes the record after the translation, when the disc, the translation or the kit's header changed. Part of the
    // recompile step for the launcher (no @step of its own: its checklist shows every step id as a row).
    void LayoutRecord(Build& build)
    {
        if (!LayoutRecordKit(build))
            return;
        const std::string version = build.kit.at("layout_record");
        if (version != std::to_string(GuestLayoutVersion))
            Fail("this kit's code layout record (version " + version +
                 ") is not the one this Arkeyan-Builder writes (" + std::to_string(GuestLayoutVersion) +
                 "): update the game tools");
        fs::path header = build.options.kit / "share" / "guest_layout.h";
        if (!fs::is_regular_file(header))
            Fail("the kit has no share/guest_layout.h: update the game tools");
        fs::path dir = build.work / "layout";
        fs::path stamp = dir / "stamp.txt";
        fs::path source = dir / (std::string(LayoutRecordName) + ".cpp");
        std::string expected = DiscStamp(build) + "config=" + Sha256File(build.work / "ppc" / "ppc_config.h") +
                               "\nheader=" + Sha256File(header) + "\nrecord=" + version + "\n";
        if (ReadText(stamp) == expected && fs::exists(source) && fs::exists(dir / "guest_layout.h"))
        {
            Log("code layout record: up to date");
            return;
        }
        std::error_code error;
        fs::remove(stamp, error);

        Image image = DiscImage(build);
        if (image.data == nullptr)
            Fail("cannot read the disc's executable for the code layout record");
        std::vector<GuestSection> sections;
        sections.reserve(image.sections.size());
        for (const Section& section : image.sections)
            sections.push_back({ uint32_t(section.base), section.size, (section.flags & SectionFlags_Code) != 0 });
        WriteLayoutRecord(build, ParsedGuestLayout(uint32_t(image.base), image.size, sections),
            Sha256Bytes(image.data.get(), image.size));
        fs::create_directories(dir);
        WriteText(stamp, expected);
        Log("code layout record: checked against the executable, written");
    }

    // --- shaders ---------------------------------------------------------------------------------------------------

    std::string RunStartHint(const std::string& program)
    {
#ifdef _WIN32
        return StartErrorHint(RunStartError(), program);
#else
        const auto error = int(RunStartError());
        return error == 0 ? "" : ": " + program + " could not start (" + std::generic_category().message(error) + ")";
#endif
    }

    std::string RuntimeShaderList(const Build& build)
    {
        std::set<std::string> names;
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(build.work / "shaders" / "input" / "runtime", error))
            names.insert(Slashes(entry.path().filename()));
        std::string list;
        for (const auto& name : names)
            list += name + ",";
        return list;
    }

    // An Alchemy game's run-time shaders are all compiled into default.xex: taken from there, they do not depend on how far
    // the movie pass gets on this computer (it then has nothing left to collect). SSA's are not found this way.
    void ReadImageShaders(const Build& build)
    {
        if (build.game.shaders.rfind("igz:", 0) != 0)
            return;
        const Image image = DiscImage(build);
        if (image.data == nullptr)
            return;
        ShaderExtraction written;
        std::set<std::string> seen;
        if (!WriteArchiveShaders(ImageShaders(image.data.get(), image.size),
                build.work / "shaders" / "input" / "runtime", written, seen))
            Fail("cannot write the shaders of default.xex");
        Log("default.xex: " + std::to_string(seen.size()) + " shaders");
    }

    void RequireRuntimeTranslations(const Build& build, const fs::path& cache)
    {
        const auto hashes = ShaderCacheHashes(cache);
        for (const auto& [name, path] : RuntimeShaders(build.work / "shaders" / "input" / "runtime"))
            if (!hashes.count(strtoull(path.stem().string().c_str(), nullptr, 16)))
                Fail("required run-time shader " + name +
                     " was not translated; install incomplete, retry with updated game tools");
    }

    void ShaderWarnings(const Build& build)
    {
        std::ifstream log(build.work / "logs" / "xenosrecomp.log");
        unsigned skipped = 0, withoutDxil = 0;
        for (std::string line; std::getline(log, line);)
        {
            skipped += line.rfind("Skipped ", 0) == 0;
            withoutDxil += line.rfind("No DXIL for ", 0) == 0;
        }
        if (skipped)
            Emit("warn", std::to_string(skipped) + " disc shaders could not be translated; some pictures may be "
                                                   "missing. Update the game tools and retry.");
        if (withoutDxil && build.platform == "windows-x64")
            Emit("warn", std::to_string(withoutDxil) +
                             " shaders have no D3D12 version; use Vulkan in video settings or update the game tools.");
    }

    // A child that prints "Progress <done> <total>" (flushed) as it goes: the step's progress bar.
    std::function<bool()> ChildProgress(const fs::path& path)
    {
        return [path, shown = std::pair<uint64_t, uint64_t>()]() mutable {
            std::ifstream log(path, std::ios::binary | std::ios::ate);
            if (!log)
                return false;
            std::streamoff size = log.tellg();
            std::string tail(size_t(std::min<std::streamoff>(size, 4096)), '\0');
            log.seekg(size - std::streamoff(tail.size()));
            log.read(tail.data(), std::streamsize(tail.size()));
            size_t at = tail.rfind("Progress ");
            unsigned long long done = 0, total = 0;
            if (at != std::string::npos && sscanf(tail.c_str() + at, "Progress %llu %llu", &done, &total) == 2 &&
                total > 0 && (done != shown.first || total != shown.second))
            {
                shown = { done, total };
                Progress(done, total);
            }
            return false;
        };
    }

    void TranslateShaders(Build& build)
    {
        Step("shaders", "Translating the shaders");
        fs::path shaders = build.work / "shaders";
        fs::path stamp = shaders / "stamp.txt";
        fs::path cache = build.work / "ppc" / "shader_cache.cpp";
        // The translator and shader_common.h decide the translated text; the compiled results are kept by the text's
        // hash (below), so a new translator redoes the translation but only compiles what changed.
        const bool wiiu = build.game.platform == "wiiu";
        const std::string program =
            wiiu ? "ArkeyanLatteRecomp" : "XenosRecomp"; // the same output, streams and log lines
        fs::path xenos = KitProgramPath(build, program);
        // Only the streams the game reads are made: the Metal text on macOS, the SPIR-V on Linux, the DXIL and the SPIR-V
        // on Windows. ARKEYAN_WINDOWS_SHADERS=1 adds Windows' two on another OS, for a cross build of a Windows kit from this
        // run's cache (a developer check); a player's install never sets it.
        bool windows = build.platform == "windows-x64";
        std::string streams = windows ? "dxil,spirv" : build.macos ? "msl" : "spirv";
        if (!windows && GetEnv("ARKEYAN_WINDOWS_SHADERS") == "1")
            streams = build.macos ? "dxil,spirv,msl" : "dxil,spirv";
        std::string expected =
            DiscStamp(build) + "runtime=" + RuntimeShaderList(build) + "\ntranslator=" + Sha256File(xenos) +
            "\ncommon=" + Sha256File(build.options.kit / "share" / "shader_common.h") + "\nstreams=" + streams + "\n";
        if (ReadText(stamp) == expected && fs::exists(cache))
        {
            RequireRuntimeTranslations(build, cache);
            ShaderWarnings(build);
            Log("up to date");
            return;
        }
        if (build.cross)
        {
            std::string text = ReadText(cache);
            if (text.empty() || text.find("g_dxilCacheDecompressedSize = 0;") != std::string::npos ||
                text.find("g_spirvCacheDecompressedSize = 0;") != std::string::npos)
                Fail("a cross build reuses ppc/ and the shader cache of a native run made with "
                     "ARKEYAN_WINDOWS_SHADERS=1 "
                     "(docs/tools/arkeyan-builder.md)");
            Log("the native run's shader cache, with the Windows shaders");
            return;
        }
        fs::remove(stamp);
        fs::copy_file(build.options.kit / "share" / "shader_common.h", shaders / "shader_common.h",
            fs::copy_options::overwrite_existing);

        // The compiled shaders stay in shaders/cache, keyed by the hash of their translated text (XenosRecomp): the movie
        // pass and a game update with a new translator compile only the shaders whose text is new. They are valid for
        // the same compilers only: the kit's DXC libraries (XenosRecomp checks shader_common.h itself).
        fs::path cacheStamp = shaders / "cache.txt";
        std::map<std::string, std::string> tools;
        for (const fs::path& file : ShaderCompilerFiles(HostProgramLayout, build.options.kit, ExecutableDirectory()))
            tools[Slashes(file.filename())] = Sha256File(file);
        std::string compilers;
        for (const auto& [name, sha] : tools)
            compilers.append(name).append("=").append(sha).append(",");
        std::string cacheId = "compilers=" + Sha256Text(compilers) + "\n";
        if (ReadText(cacheStamp) != cacheId)
        {
            fs::remove_all(shaders / "cache");
            WriteText(cacheStamp, cacheId);
        }

        RunOptions run;
        run.cwd = build.work;
        run.log = build.work / "logs" / "xenosrecomp.log";
        run.timeoutSeconds = 30 * 60;
        run.poll = ChildProgress(run.log);
        fs::remove(shaders / "shader_cache.cpp"); // a successful child must produce this run's output
        std::vector<std::string> command{ Slashes(xenos) };
        if (wiiu)
        {
            command.push_back(Slashes(WiiUHostFile(build, build.game.wiiu.rpx))); // the engine's own are in the program
            for (const std::string& path : build.game.wiiu.shaders)
                if (const fs::path archive = WiiUHostFile(build, path); !archive.empty())
                    command.push_back(Slashes(archive));
        }
        else
            command.push_back("shaders/input");
        command.insert(
            command.end(), { "shaders/shader_cache.cpp", "shaders/shader_common.h", "shaders/cache", streams });
        int result = Run(command, run);
        if (result != 0 || !fs::exists(shaders / "shader_cache.cpp"))
        {
            LogTail(run.log);
            Fail(program + " failed (exit code " + std::to_string(result) + ")" + RunStartHint(program));
        }
        // The shaders XenosRecomp could not translate (the movie step must not feed them back).
        std::string skipped;
        std::ifstream log(run.log);
        for (std::string line; std::getline(log, line);)
        {
            if (line.find("shaders translated") != std::string::npos || line.find("without DXIL") != std::string::npos)
                Log(line);
            if (line.rfind("Skipped ", 0) == 0)
                skipped += line.substr(8, 16) + "\n";
        }
        WriteText(shaders / "skipped.txt", skipped);
        RequireRuntimeTranslations(build, shaders / "shader_cache.cpp");
        if (ShaderCacheHashes(shaders / "shader_cache.cpp").empty())
            Fail(program + " produced no translated shaders; install incomplete");
        ShaderWarnings(build);
        CopyIfDifferent(shaders / "shader_cache.cpp", cache);
        fs::remove(shaders / "shader_cache.cpp");
        WriteText(stamp, expected);
    }

    // disc/ (PrepareWiiUTitle) to ppc/: the link wrote XenonRecomp's config, for a folder that holds everything.
    void TranslateWiiUCode(Build& build)
    {
        Step("recompile", "Translating the game code");
        const fs::path ppc = build.work / "ppc", stamp = ppc / "stamp.txt", linked = build.work / "disc" / "linked";
        const fs::path context = build.options.kit / "share" / "ppc_context.h";
        const std::string base = "linked=" + ContentDigest(linked) +
                                 "\ntranslator=" + Sha256File(KitProgramPath(build, "XenonRecomp")) +
                                 "\ncontext=" + Sha256File(context) + "\n";
        const std::string inventory = WiiTranslationInventory(ppc, WiiUGlue);
        if (!inventory.empty() && ReadText(stamp) == base + inventory)
        {
            Log("up to date");
            return;
        }
        if (build.cross)
            Fail("a cross build reuses ppc/ and the shader cache of a native run (docs/tools/arkeyan-builder.md)");
        fs::create_directories(ppc);
        fs::remove(stamp);
        const fs::path xenon = build.work / "xenon", output = xenon / "ppc";
        fs::remove_all(xenon);
        fs::create_directories(output);
        for (const auto& entry : fs::directory_iterator(linked))
            fs::copy_file(entry.path(), output / entry.path().filename());
        fs::copy_file(context, xenon / "ppc_context.h");
        RunOptions run;
        run.cwd = output;
        run.log = build.work / "logs" / "xenonrecomp.log";
        const int result = Run({ Slashes(KitProgramPath(build, "XenonRecomp")), WiiUConfig, "../ppc_context.h" }, run);
        for (const auto& entry : fs::directory_iterator(linked)) // XenonRecomp's input; the glue is code
            if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h")
                fs::remove(output / entry.path().filename());
        if (result != 0 || WiiTranslationInventory(output, WiiUGlue).empty())
        {
            LogTail(run.log);
            Fail("XenonRecomp failed (exit code " + std::to_string(result) + ")" + RunStartHint("XenonRecomp"));
        }
        TakeTranslation(output, ppc);
        fs::remove_all(xenon);
        WriteText(stamp, base + WiiTranslationInventory(ppc, WiiUGlue));
    }

    void TranslateWiiU(Build& build)
    {
        ReadDisc(build);
        TranslateWiiUCode(build);
        CardIcons(build);
        fs::create_directories(build.work / "shaders");
        TranslateShaders(build);
    }

    // --- compile and link ------------------------------------------------------------------------------------------

    // zig's copies of what it just built (Linux, macOS): Arkeyan-Builder keeps its own objects in obj/.
    void ClearCompilerCache(const Build& build)
    {
        std::error_code error;
        fs::remove_all(build.work / "zig-cache", error);
    }

    std::vector<std::string> ObjectList(const Build& build)
    {
        std::vector<std::string> objects;
        for (const auto& entry : fs::directory_iterator(build.work / "ppc"))
            if (entry.path().extension() == ".cpp")
                objects.push_back("obj/" + Slashes(entry.path().stem()) + ".o");
        if (LayoutRecordKit(build))
            objects.push_back("obj/" + std::string(LayoutRecordName) + ".o");
        std::sort(objects.begin(), objects.end());
        return objects;
    }

    // Compiles every ppc/*.cpp whose object is missing or made from another source, by another command or compiler, or
    // with other headers. All decided by content, never by file times (a copied or restored file keeps an old one): the
    // source, the command line with the kit's folder written as <kit>, the compiler's version, and a digest of the ppc/
    // headers and of the kit's include/ (an update unpacks the kit in a new folder, and its headers are mostly the same).
    void CompileFiles(Build& build)
    {
        fs::path ppc = build.work / "ppc";
        fs::path obj = build.work / "obj";
        fs::create_directories(obj);

        std::map<std::string, std::string> headerFiles;
        std::vector<fs::path> sources;
        for (const auto& entry : fs::directory_iterator(ppc))
        {
            if (entry.path().extension() == ".h")
                headerFiles[Slashes(entry.path().filename())] = Sha256File(entry.path());
            else if (entry.path().extension() == ".cpp")
                sources.push_back(entry.path());
        }
        std::string headers =
            "compiler=" + build.compilerVersion + "\ninclude=" + ContentDigest(build.options.kit / "include") + "\n";
        for (const auto& [name, sha] : headerFiles)
            headers.append(name).append("=").append(sha).append("\n");
        // The layout record (LayoutRecord): the game code's recipe, its own key with the header it includes.
        fs::path record = build.work / "layout" / (std::string(LayoutRecordName) + ".cpp");
        if (LayoutRecordKit(build))
        {
            if (!fs::is_regular_file(record))
                Fail("no code layout record to compile: run the install again");
            sources.push_back(record);
        }

        // Every ppc_recomp file includes ppc_recomp_shared.h, the declarations of all the game's functions (over 100,000):
        // parsed once into a precompiled header, it takes about half a second off each file, for the same object. An ARM
        // game's arm_recomp files and arm_recomp_shared.h too: about a third of their compile time.
        const bool arm = fs::is_regular_file(ppc / "arm_recomp_shared.h");
        const std::string recomp = arm ? "arm_recomp" : "ppc_recomp", shared = recomp + "_shared";
        const bool sharedHeader = arm || fs::is_regular_file(ppc / "ppc_recomp_shared.h");
        const std::string pch = "obj/" + shared + ".pch";
        auto withPch = [&](std::vector<std::string> args) {
            auto compileFlag = std::find(args.begin(), args.end(), "-c");
            if (compileFlag != args.end())
                args.insert(compileFlag, { "-include-pch", pch });
            return args;
        };
        bool needsPch = false;

        struct Job
        {
            fs::path source;
            std::vector<std::string> args;
            uintmax_t size;
            fs::path keyFile;
            std::string key;
            bool shaderCache;
        };
        std::vector<Job> jobs;
        for (const fs::path& source : sources)
        {
            std::string name = Slashes(source.stem());
            bool cache = name == "shader_cache";
            // The shader cache is compiled from a copy with its bytes as string literals (shader_cache_literals.h).
            build.vars["SRC"] = cache ? "obj/shader_cache_literals.cpp"
                                      : (source == record ? "layout/" : "ppc/") + Slashes(source.filename());
            build.vars["OBJ"] = "obj/" + name + ".o";
            std::vector<std::string> args = ExpandTemplate(build, cache ? "shader_cache.args" : "compile.args", {});
            const bool usesPch = sharedHeader && name.starts_with(recomp + ".");
            if (usesPch)
                args = withPch(std::move(args));
            fs::path rsp = obj / (name + ".rsp");
            fs::path keyFile = obj / (name + ".key");
            fs::path object = obj / (name + ".o");
            std::string key = CommandText(build, args) + headers + "src=" + Sha256File(source) + "\n";
            if (source == record)
                key += "layout=" + Sha256File(record.parent_path() / "guest_layout.h") + "\n";
            key = Sha256Text(key);
            args = WithResponseFile(args, rsp);
            bool fresh = ReadText(keyFile) == key && fs::exists(object);
            if (!fresh)
            {
                fs::remove(object);
                fs::remove(keyFile);
                if (cache)
                    WriteText(obj / "shader_cache_literals.cpp", ShaderCacheLiterals(ReadText(source)));
                jobs.push_back({ source, args, fs::file_size(source), keyFile, key, cache });
                needsPch = needsPch || usesPch;
            }
        }
        std::vector<std::string> pchArgs;
        if (needsPch)
        {
            // The compile recipe with the header as input: no "-c", and "-x c++-header" (the input's language) before it.
            const std::string header = "ppc/" + shared + ".h";
            build.vars["SRC"] = header;
            build.vars["OBJ"] = pch;
            pchArgs = ExpandTemplate(build, "compile.args", {});
            auto compileFlag = std::find(pchArgs.begin(), pchArgs.end(), "-c");
            if (compileFlag == pchArgs.end())
                Fail("the kit's compile recipe has no -c: update the game tools");
            pchArgs.erase(compileFlag);
            pchArgs.insert(std::find(pchArgs.begin(), pchArgs.end(), header), { "-x", "c++-header" });
            pchArgs = WithResponseFile(pchArgs, obj / (shared + ".rsp"));
        }
        build.vars.erase("SRC");
        build.vars.erase("OBJ");

        size_t total = sources.size();
        size_t done = total - jobs.size();
        if (jobs.empty())
        {
            Log("up to date");
            return;
        }
        // Largest first (the shader cache and the biggest ppc files are the long poles).
        std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.size > b.size; });
        Log("compiling " + std::to_string(jobs.size()) + " of " + std::to_string(total) + " files with " +
            std::to_string(build.options.jobs) + " jobs");
        Progress(done, total);
        if (needsPch)
        {
            RunOptions run;
            run.cwd = build.work;
            run.log = obj / (shared + ".log");
            int result = Run(pchArgs, run);
            if (result != 0)
            {
                LogTail(run.log, 30);
                if (CompilerDidNotStart(result))
                    throw CompilerNotStarted{ { CompileFailure(shared + ".h", result) } };
                Fail(CompileFailure(shared + ".h", result));
            }
            std::error_code error;
            fs::remove(run.log, error);
        }

        // An explicit --jobs is one unit per compiler, memory unchecked.
        unsigned units = build.options.jobsGiven ? build.options.jobs : compile_budget::Units(PhysicalMemoryBytes());
        compile_budget::Pool pool(units);
        std::error_code literalError;
        uintmax_t literalSize = fs::file_size(obj / "shader_cache_literals.cpp", literalError);
        std::atomic<size_t> next = 0;
        std::atomic<size_t> finished = done;
        std::atomic<bool> failed = false;
        bool notStarted = false;
        std::string failure;
        std::mutex failureMutex;
        std::vector<std::thread> threads;
        for (unsigned t = 0; t < std::min<size_t>(build.options.jobs, jobs.size()); t++)
        {
            threads.emplace_back([&]() {
                while (!failed)
                {
                    size_t index = next++;
                    if (index >= jobs.size())
                        return;
                    const Job& job = jobs[index];
                    unsigned held = compile_budget::FileUnits(literalError ? 0 : literalSize, job.shaderCache, units);
                    pool.Take(index, held);
                    struct GiveBack
                    {
                        compile_budget::Pool& pool;
                        unsigned units;
                        ~GiveBack() { pool.Give(units); }
                    } giveBack{ pool, held };
                    if (failed)
                        return;
                    try
                    {
                        RunOptions run;
                        run.cwd = build.work;
                        run.log = obj / (Slashes(job.source.stem()) + ".log");
                        int result = Run(job.args, run);
                        if (result != 0)
                        {
                            std::lock_guard lock(failureMutex);
                            if (!failed.exchange(true))
                            {
                                LogTail(run.log, 30);
                                notStarted = CompilerDidNotStart(result);
                                failure = CompileFailure(Slashes(job.source.filename()), result);
                            }
                            return;
                        }
                        std::error_code error;
                        fs::remove(run.log, error);
                        WriteText(job.keyFile, job.key);
                        Progress(++finished, total);
                    }
                    catch (const Failure& problem)
                    {
                        std::lock_guard lock(failureMutex);
                        if (!failed.exchange(true))
                            failure = problem.message;
                    }
                    catch (const std::exception& problem)
                    {
                        std::lock_guard lock(failureMutex);
                        if (!failed.exchange(true))
                            failure = problem.what();
                    }
                }
            });
        }
        for (auto& thread : threads)
            thread.join();
        ClearCompilerCache(build);
        std::error_code error;
        fs::remove(obj / "shader_cache_literals.cpp", error);
        fs::remove(build.work / pch, error); // about 50 MB, made again for the next compile that needs it
        if (notStarted)
            throw CompilerNotStarted{ { failure } };
        if (failed)
            Fail(failure);
    }

    void Compile(Build& build)
    {
        Step("compile", "Compiling the game");
        WaitForToolchain(build);
#ifndef __ANDROID__
        // An antivirus that quarantined part of the downloaded compiler leaves it unable to start, on every retry,
        // while its --version check still passes: fetch it again once. A compiler given with --toolchain is left alone.
        try
        {
            return CompileFiles(build);
        }
        catch (const CompilerNotStarted& problem)
        {
            if (build.toolchainRoot.empty())
                throw;
            Log(problem.message + "; downloading the compiler again");
            std::error_code error;
            fs::remove(build.toolchainRoot / "ssabuild-ready.txt", error);
            std::atomic<bool> stop = false;
            build.toolchainRoot = DownloadToolchain(build.work / "logs", build.toolchainRoot.parent_path(), stop);
            UseToolchain(build, build.toolchainRoot);
        }
#endif
        CompileFiles(build);
    }

    void CopyTree(const fs::path& from, const fs::path& to)
    {
        fs::create_directories(to);
        for (const auto& entry : fs::recursive_directory_iterator(from))
        {
            fs::path target = to / fs::relative(entry.path(), from);
            if (entry.is_directory())
                fs::create_directories(target);
            else
                CopyIfDifferent(entry.path(), target);
        }
    }

    // One disc-derived icon family for the executable, window, bundle and desktop shortcuts.
    // All sizes are rendered from the same cropped source with the same margin and transparency.
    struct GameIconFiles
    {
        fs::path png, ico, icns;
    };

    GameIconFiles GameIcon(const Build& build)
    {
        fs::path dir = build.work / "icon";
        GameIconFiles files{ build.options.out / "game_icon.png", build.options.out / "game_icon.ico",
            build.options.out / "game_icon.icns" };
        fs::path keyFile = dir / "game_icon.key";
        std::string key = DiscStamp(build) + "recipe=2\n";
        if (fs::exists(files.png) && fs::exists(files.ico) && fs::exists(files.icns) && ReadText(keyFile) == key)
            return files;
        fs::create_directories(dir);
        art::Image logo;
        auto decode = [&logo](const std::vector<uint8_t>& png) {
            int width = 0, height = 0, channels = 0;
            if (auto* pixels = stbi_load_from_memory(png.data(), int(png.size()), &width, &height, &channels, 4))
            {
                logo.width = uint32_t(width);
                logo.height = uint32_t(height);
                logo.rgba.resize(size_t(width) * height);
                memcpy(logo.rgba.data(), pixels, logo.rgba.size() * 4);
                stbi_image_free(pixels);
            }
        };
        DiscFileSystem fileSystem;
        disc::CtrTitle title;
        if (build.game.platform == "android")
        {
            const std::string png = ReadText(build.work / "disc" / "icon.png");
            decode({ png.begin(), png.end() });
        }
        else if (const auto pictures = OpenPictures(build, fileSystem, title); !pictures)
            Fail("not a disc image: " + Slashes(build.options.iso));
        else if (!art::ReadLogo(build.game.id, *pictures, logo) || FitLogoIcon(logo, 16).empty())
        {
            if (build.game.platform == "wiiu")
            {
                std::string tga;
                build.wiiu.Read("meta/iconTex.tga", tga);
                decode({ tga.begin(), tga.end() });
            }
            else if (build.game.platform != "3ds")
                decode(ReadTitleMetadata(fileSystem.ReadAll("default.xex")).iconPng);
            Log("icon: no readable logo, fitting the disc's title icon with the same recipe");
        }
        auto png = FitLogoIcon(logo, 512), ico = LogoIco(logo), icns = LogoIcns(logo);
        if (png.empty() || ico.empty() || icns.empty())
        {
            // Do not leave a previous disc's icon behind.
            for (const auto& file : { files.png, files.ico, files.icns, keyFile })
                fs::remove(file);
            Log("icon: no readable logo or title icon on the disc; platform default icons will be used");
            return {};
        }
        fs::create_directories(build.options.out);
        WriteBytes(files.png, png.data(), png.size());
        WriteBytes(files.ico, ico.data(), ico.size());
        WriteBytes(files.icns, icns.data(), icns.size());
        WriteText(keyFile, key);
        Log("icon: the disc's art, fitted into one icon family for every platform");
        return files;
    }

    fs::path BundleIcon(const Build& build)
    {
        auto files = GameIcon(build);
        return files.icns.empty() ? build.options.kit / "res" / "ArkeyanRuntime.icns" : files.icns;
    }

    // Windows: the executable's resources, which windres (llvm-mingw's) turns into an object linked with the game: its
    // VERSIONINFO and the complete disc-derived .ico family. Returns
    // the object's path relative to the build folder. A resource compiler failure stops the build.
    std::string ExecutableResources(Build& build)
    {
        fs::path dir = build.work / "icon";
        fs::path object = dir / "game_icon.o";
        fs::path script = dir / "game_icon.rc";
        fs::create_directories(dir);
        std::string rc =
            VersionResource(build.game.name, build.game.runtime, build.kit["game_version." + build.game.id]);
        GameIconFiles files = GameIcon(build);
        std::vector<uint8_t> ico;
        if (files.png.empty())
            Emit("warn", "icon: the disc has no icon, the executable gets none");
        else
        {
            std::string bytes = ReadText(files.ico);
            ico.assign(bytes.begin(), bytes.end());
            rc = "1 ICON \"game_icon.ico\"\n" + rc;
        }
        std::error_code error;
        if (fs::exists(object) && fs::exists(script) && ReadText(script) == rc &&
            (ico.empty() || fs::last_write_time(object, error) >= fs::last_write_time(files.ico, error)))
            return "icon/game_icon.o";
        if (!ico.empty())
            WriteBytes(dir / "game_icon.ico", ico.data(), ico.size());
        WriteBytes(script, rc.data(), rc.size());
        fs::path windres =
            fs::path(build.vars.at("CXX")).parent_path() / (std::string("x86_64-w64-mingw32-windres") + Exe);
        RunOptions run;
        run.cwd = dir;
        run.log = build.work / "logs" / "icon.log";
        if (Run({ Slashes(windres), "--output-format=coff", "--output=game_icon.o", "game_icon.rc" }, run) != 0 ||
            !fs::exists(object))
        {
            LogTail(run.log);
            fs::remove(object); // A failed resource object must not become a cache hit on the next attempt.
            Fail("could not embed the game's executable resources (see logs/icon.log)");
        }
        if (!ico.empty())
            Log("icon: the game's own");
        return "icon/game_icon.o";
    }

    fs::path WithSuffix(fs::path path, const char* suffix) { return path += suffix; }

    // macOS compiles the game's shaders and keeps them for this game (runtime/gpu/metal_shaders.h): done here, the first
    // start does not wait for it. After Publish: a copy at another path starts without them. The game does it itself
    // otherwise, so a failure is a warning.
    void PrepareShaders(const Build& build)
    {
        if (!build.macos)
            return;
        Step("prepare", "Preparing the graphics");
        RunOptions run;
        run.log = build.work / "logs" / "prepare-shaders.log";
        run.timeoutSeconds = 15 * 60;
        run.poll = ChildProgress(run.log);
        if (const int result = Run({ build.exe.string(), "--prepare-shaders" }, run); result != 0)
        {
            LogTail(run.log);
            Emit("warn", "the graphics could not be prepared (exit code " + std::to_string(result) +
                             "): the game does it at its first start");
        }
    }

    // Copies every staged entry (the runtime or its bundle, the fonts, the notices) over its --out copy, each switched by
    // renames. Only a folder's switch takes two renames (target to .old, .new to target); RecoverPublish finishes it.
    void Publish(Build& build)
    {
        if (build.platform == "android-arm64") // the APK is written beside --out by a rename already (game_apk.h)
        {
            // An Android package's loaded image, which the game's APK reads from --out (runtime/android_guest/launch.h).
            if (const fs::path image = StageFolder(build) / "game-image.bin"; fs::is_regular_file(image))
                CopyIfDifferent(image, build.options.out / image.filename());
            return;
        }
        Log("putting the game in place");
        const fs::path stage = StageFolder(build);
        for (const auto& entry : fs::directory_iterator(stage))
        {
            const fs::path target = build.options.out / entry.path().filename();
            std::error_code error;
            if (fs::exists(target, error) && ContentDigest(target) == ContentDigest(entry.path()))
                continue;
            const fs::path fresh = WithSuffix(target, ".new"), old = WithSuffix(target, ".old");
            fs::remove_all(fresh);
            // Permissions too: the runtime's execute bit.
            if (entry.is_directory())
            {
                CopyTree(entry.path(), fresh);
                for (const auto& file : fs::recursive_directory_iterator(entry.path()))
                    fs::permissions(fresh / fs::relative(file.path(), entry.path()), file.status().permissions());
            }
            else
            {
                fs::copy_file(entry.path(), fresh);
                fs::permissions(fresh, entry.status().permissions());
            }
            if (entry.is_directory() && fs::exists(target) && !RenameWithRetries(target, old, error))
                Fail("could not replace " + Slashes(target) + " (" + error.message() +
                     "): if the game is running, close it; else press Retry in a minute");
            if (!RenameWithRetries(fresh, target, error))
                Fail("could not put " + Slashes(target) + " in place (" + error.message() +
                     "): if the game is running, close it; else press Retry in a minute");
            fs::remove_all(old);
        }
        build.exe = build.options.out / fs::relative(build.exe, stage);
        arkeyan_builder::RemoveLegacyRuntime(build.game, build.options.out,
            build.macos                       ? ".app"
            : build.platform == "windows-x64" ? ".exe"
                                              : "");
    }

    // A Publish stopped between a folder's two renames left only <name>.old and the complete <name>.new: finish the
    // switch. A .new without an .old is a copy that may be partial: drop it.
    void RecoverPublish(const Build& build)
    {
        std::error_code error;
        if (!fs::is_directory(StageFolder(build), error))
            return;
        for (const auto& entry : fs::directory_iterator(StageFolder(build)))
        {
            const fs::path target = build.options.out / entry.path().filename();
            const fs::path fresh = WithSuffix(target, ".new"), old = WithSuffix(target, ".old");
            if (fs::exists(old) && !fs::exists(target))
                fs::rename(fs::exists(fresh) ? fresh : old, target);
            fs::remove_all(fresh);
            fs::remove_all(old);
        }
    }

    void Link(Build& build)
    {
        Step("link", "Linking the game");
        fs::path res = build.options.kit / "res";
        const std::string& name = build.game.runtime; // passed as one argument, including spaces and apostrophes
        const fs::path stage = StageFolder(build);
        fs::path app = stage / (name + ".app");
        const bool android = build.platform == "android-arm64";
        fs::create_directories(build.options.out);
        if (!android)
            fs::create_directories(stage);
        const GameIconFiles icon = GameIcon(build); // Linux needs the same window and shortcut icons too.
        if (build.macos)
        {
            fs::path contents = app / "Contents";
            fs::create_directories(contents / "MacOS");
            fs::create_directories(contents / "Resources");
            CopyIfDifferent(res / build.game.id / "Info.plist", contents / "Info.plist");
            CopyIfDifferent(BundleIcon(build), contents / "Resources" / "ArkeyanRuntime.icns"); // the plist names it
            if (fs::exists(build.options.out / "game_icon.png"))
                CopyIfDifferent(build.options.out / "game_icon.png", contents / "Resources" / "game_icon.png");
            CopyIfDifferent(res / "THIRD_PARTY_NOTICES.md", contents / "Resources" / "THIRD_PARTY_NOTICES.md");
            CopyTree(res / "fonts", contents / "Resources" / "fonts");
            build.exe = contents / "MacOS" / name;
        }
        else if (android)
            build.exe = build.work / "libgame.so"; // packed into the APK below (game_apk.h)
        else
        {
            CopyIfDifferent(res / "THIRD_PARTY_NOTICES.md", stage / "THIRD_PARTY_NOTICES.md");
            CopyTree(res / "fonts", stage / "fonts");
            build.exe = stage / (build.platform == "windows-x64" ? name + ".exe" : name);
        }
        build.vars["OUT"] = Slashes(build.exe);
        if (build.platform == "linux-x64") // names the published runtime, at the same path as the previous one
            WriteText(build.options.out / "game.desktop",
                GameDesktopEntry(build.game.name, Slashes(build.options.out / build.exe.filename()),
                    Slashes(build.options.out / "game_icon.png")));
        std::vector<std::string> objects = ObjectList(build);
        if (build.platform == "windows-x64")
            objects.push_back(ExecutableResources(build));
        // The link is fresh when its command (the kit's folder aside) and the content of the kit's libraries are the same.
        std::vector<std::string> command = ExpandTemplate(build, "link.args", objects);
        // One code layout record in a layout-record kit's link (the install's), none in another: the runtime would not
        // start with the wrong one, and the linker might not refuse a second one.
        size_t records = std::count_if(command.begin(), command.end(), [](const std::string& arg) {
            return fs::path(PathFromUtf8(arg.c_str())).filename().string().rfind(LayoutRecordName, 0) == 0;
        });
        if (records != (LayoutRecordKit(build) ? 1u : 0u))
            Fail("the game's link has " + std::to_string(records) + " code layout records, not " +
                 (LayoutRecordKit(build) ? "1" : "0") + ": update the game tools");
        std::string key = CommandText(build, command);
        const std::string kitPrefix = Slashes(build.options.kit);
        for (const std::string& arg : command)
        {
            std::error_code error;
            if (arg.rfind(kitPrefix, 0) == 0 && fs::is_regular_file(PathFromUtf8(arg.c_str()), error))
                key += Sha256File(PathFromUtf8(arg.c_str())) + "\n";
        }
        if (android && !icon.png.empty())
            key += Sha256File(icon.png) + "\n"; // the APK holds it
        // Each object by what made it: its compile key (Compile), else (the resources) its bytes.
        for (const std::string& object : objects)
        {
            fs::path objectKey = fs::path(build.work / object).replace_extension(".key");
            key += (fs::is_regular_file(objectKey) ? ReadText(objectKey) : Sha256File(build.work / object)) + "\n";
        }
        key = Sha256Text(key);
        fs::path linkKey = build.work / "link.key";
        std::vector<std::string> args = WithResponseFile(command, build.work / "link.rsp");
        bool fresh = fs::exists(build.exe) && ReadText(linkKey) == key;
        if (!fresh)
        {
            fs::remove(linkKey);
            RunOptions run;
            run.cwd = build.work;
            run.log = build.work / "logs" / "link.log";
            int result = Run(args, run);
            ClearCompilerCache(build);
            if (result != 0)
            {
                LogTail(run.log, 30);
                Fail("linking failed (exit code " + std::to_string(result) + "); if the game is running, close it");
            }
        }
        // Resource copies above can change an up-to-date bundle too: seal its final icon before retiring the old app.
        if (build.macos)
        {
            RunOptions sign;
            sign.log = build.work / "logs" / "codesign.log";
            if (Run({ "codesign", "--force", "--sign", "-", "--timestamp=none", app.string() }, sign) != 0)
            {
                LogTail(sign.log);
                Fail("codesign failed");
            }
        }
        if (android)
        {
            fs::path apk = build.options.out / (name + ".apk");
            if (!fresh || !fs::exists(apk))
            {
                GameApk game{ build.game.id, build.game.name, KitValue(build, "game_version." + build.game.id),
                    GameApkVersionCode(std::time(nullptr)), build.exe, build.options.kit / "android" / "classes.dex",
                    icon.png };
                if (!fs::is_regular_file(game.classesDex))
                    Fail("the kit has no android/classes.dex: update the game tools");
                try
                {
                    WriteGameApk(game, build.options.apkKey, apk);
                }
                catch (const std::exception& error)
                {
                    Fail(std::string("could not make the game's APK: ") + error.what());
                }
            }
            WriteText(linkKey, key);
            build.exe = apk;
            Log(fresh ? "up to date" : Slashes(apk) + ": " + std::to_string(fs::file_size(apk) >> 20) + " MB");
            return;
        }
        WriteText(linkKey, key);
        Log(fresh ? "up to date" : Slashes(build.exe) + ": " + std::to_string(fs::file_size(build.exe) >> 20) + " MB");
    }

    // --- movie shaders ---------------------------------------------------------------------------------------------

    // Hashes of the shader cache's entries ("\t{ 0x<hash>, ...").
    std::set<uint64_t> CachedShaders(const Build& build)
    {
        return ShaderCacheHashes(build.work / "ppc" / "shader_cache.cpp");
    }

    // The game builds the Bink movie shaders at run time (they are in no archive): run it headless for a few seconds
    // with ARKEYAN_DUMP_SHADERS, keep the containers the cache lacks, then rebuild the cache with them.
#ifdef __ANDROID__
    constexpr bool InstalledGameRun = true;
#else
    constexpr bool InstalledGameRun = false;
#endif

    // Android: the movie pass's game, which the launcher started (@run-game), watched as Run watches a child: `run.poll`
    // returning true asks it to quit through its press file. 0: it ended by itself; -3: asked to; -2: timed out.
    int WatchInstalledGame(const RunOptions& run, const fs::path& presses, const fs::path& exited)
    {
        const auto start = std::chrono::steady_clock::now();
        std::optional<std::chrono::steady_clock::time_point> quit;
        while (!fs::exists(exited))
        {
            const auto now = std::chrono::steady_clock::now();
            if (quit ? now - *quit > std::chrono::seconds(30) : now - start > std::chrono::seconds(run.timeoutSeconds))
                return -2;
            if (!quit && run.poll())
            {
                std::ofstream(presses, std::ios::binary | std::ios::app) << "quit\n";
                quit = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        return quit ? -3 : 0;
    }

    bool AddMovieShaders(Build& build)
    {
        Step("movies", "Adding the movie shaders");
        fs::path movies = build.work / "movies";
        fs::path stamp = movies / "done.txt";
        const Game& game = build.game;
        if (game.movieShaders == 0)
            Emit("warn",
                "the kit has no run-time shader target; completeness cannot be verified. Update the game tools.");
        fs::path runtime = build.work / "shaders" / "input" / "runtime";
        const auto retained = RuntimeShaders(runtime);
        const size_t kept = retained.size();
        if (fs::exists(stamp) && MoviePassDone(ReadText(stamp), game.movieShaders) && kept >= game.movieShaders &&
            kept > 0)
        {
            Log("up to date");
            return false;
        }
        // A previous capture may be complete even if its rebuild failed. The main flow retries that rebuild first.
        if (game.movieShaders != 0 && kept >= game.movieShaders)
            return false;
        if (build.cross)
        {
            Fail("run-time shaders are incomplete and the game cannot run on this OS; finish the install with the "
                 "native kit");
        }
        // What an earlier pass found stays: an update that repairs a short pass only looks for the rest.
        fs::remove_all(movies);
        fs::create_directories(movies / "dump");
        fs::create_directories(movies / "saves");
        fs::create_directories(movies / "collection");

        // Known: in the cache, or in the disc's shaders but untranslatable (feeding those again gains nothing).
        std::set<uint64_t> cached = CachedShaders(build);
        std::ifstream skipped(build.work / "shaders" / "skipped.txt");
        for (std::string line; std::getline(skipped, line);)
            cached.insert(strtoull(line.c_str(), nullptr, 16));
        auto missing = [&]() {
            std::vector<fs::path> files;
            for (const auto& [name, path] : RuntimeShaders(movies / "dump"))
                if (!retained.count(name) && cached.count(strtoull(path.stem().string().c_str(), nullptr, 16)) == 0)
                    files.push_back(path);
            return files;
        };

        // Nothing of the player's: no settings file, scratch data folder, log, saves and collection, no portal, no sound,
        // no window (ARKEYAN_DATA moves every folder the game writes, ARKEYAN_LOG its log). Test
        // variables a launcher may pass on (screenshots, skipped movies, presses) are removed ("": unset). A game whose
        // run-time shaders come later (game.txt: Swap Force's loading screen, after the menus) gets an empty emulated
        // portal (without one it stops at "PORTAL DISCONNECTED") and presses, sent through ARKEYAN_PRESS_FILE once the game
        // has started (MoviePassClock).
        // On Android the game is another app, which the launcher starts: its paths are absolute, and it always gets a
        // press file, the only way to end it ("quit").
        const std::string portal = game.moviePortal.empty() ? "none" : game.moviePortal;
        auto here = [&](const char* name) { return InstalledGameRun ? (movies / name).string() : std::string(name); };
        const std::string pressFile = game.moviePress.empty() && !InstalledGameRun ? "" : "presses.txt";
        const std::string dump = here("dump"), settings = here("settings.ini"), saves = here("saves"),
                          collection = here("collection"), presses = pressFile.empty() ? "" : here("presses.txt"),
                          data = here("data"), ini = here("none.ini"), runtimeLog = here("runtime.log"),
                          progressFile = InstalledGameRun && game.movieShaders != 0 ? here("progress.txt") : "",
                          exitFile = InstalledGameRun ? here("exited.txt") : "";
        const std::pair<const char*, const char*> environment[] = { { "ARKEYAN_HEADLESS", "1" },
            { "ARKEYAN_DUMP_SHADERS", dump.c_str() }, { "ARKEYAN_SETTINGS", settings.c_str() },
            { "ARKEYAN_SAVE_DIR", saves.c_str() }, { "ARKEYAN_COLLECTION", collection.c_str() },
            { "ARKEYAN_PORTAL", portal.c_str() }, { "ARKEYAN_PORTAL_PLACE", "" }, { "SDL_AUDIO_DRIVER", "dummy" },
            { "ARKEYAN_LAUNCHER_SHOTS", "" }, { "ARKEYAN_SKIP_MOVIES", "" }, { "ARKEYAN_PRESS", "" },
            { "ARKEYAN_PRESS_FILE", presses.c_str() }, { "ARKEYAN_DATA", data.c_str() },
            { "ARKEYAN_LAUNCHER_INI", ini.c_str() }, { "ARKEYAN_LOG", runtimeLog.c_str() },
            { "ARKEYAN_MOVIE_PROGRESS", progressFile.c_str() }, { "ARKEYAN_EXIT_FILE", exitFile.c_str() } };
        std::vector<std::string> previous; // the caller's values, put back after the run
        // Each name's other spellings (ARKEYAN_X, SSA_X, ARKEYAN_LAUNCHER_X...) go too: the game reads them before or after it,
        // and a launcher passes its test variables on under them (a screenshot folder there made the game skip the pass).
        std::vector<std::pair<std::string, std::string>> older; // name, the caller's value
        for (const auto& [name, value] : environment)
        {
            previous.push_back(GetEnv(name));
            SetEnv(name, value);
            for (const std::string& alias : arkeyanenv::AllNames(name))
                if (!alias.empty() && alias != name)
                {
                    older.emplace_back(alias, GetEnv(alias.c_str()));
                    SetEnv(alias.c_str(), "");
                }
        }

        if (!pressFile.empty())
            WriteText(movies / pressFile, "");
        const fs::path exited = movies / "exited.txt";
        if (InstalledGameRun)
        {
            std::vector<std::pair<std::string, std::string>> set;
            for (const auto& [name, value] : environment)
                if (*value != '\0')
                    set.emplace_back(name, value);
            const std::string request = GameRunRequest(
                build.exe.string(), GameApkPackage(game.id), { build.options.iso.string() }, set, exited.string());
            if (request.empty())
                Fail("a path of the movie pass holds a line break");
            WriteText(movies / "run.txt", request);
            Log("the launcher installs the game and runs it once to collect the shaders it builds at run time");
            Emit("run-game", Slashes(movies / "run.txt"));
            // The player taps "Install" first (and grants the game its storage on a first start): the clock starts
            // with the game's log.
            const auto asked = std::chrono::steady_clock::now();
            while (!fs::exists(movies / "runtime.log"))
            {
                if (fs::exists(exited) || std::chrono::steady_clock::now() - asked > std::chrono::minutes(15))
                    Fail("the movie pass: the game did not start; install incomplete, retry the install");
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
        const auto launch = std::chrono::steady_clock::now();
        MoviePassClock clock(game.moviePress, launch);
        MoviePassClock::State stopped = MoviePassClock::State::Running;
        std::chrono::steady_clock::time_point firstNew{};
        uint64_t logRead = 0;
        size_t shown = SIZE_MAX; // the count last written to progressFile
        RunOptions run;
        run.cwd = movies;
        run.log = movies / (InstalledGameRun ? "runtime.log" : "game.log");
        // A safety net only: the poll ends the run at the clock's limits.
        run.timeoutSeconds = int((MoviePassClock::StartLimit + MoviePassClock::Window).count()) + 30;
        run.poll = [&]() {
            auto now = std::chrono::steady_clock::now();
            if (!clock.Started())
            {
                std::ifstream log(run.log, std::ios::binary);
                log.seekg(std::streamoff(logRead));
                std::string text((std::istreambuf_iterator<char>(log)), std::istreambuf_iterator<char>());
                logRead += text.size();
                clock.Feed(text, now);
                if (clock.Started())
                    Log("the game started after " + std::to_string(clock.StartSeconds()) + " s");
            }
            const uint64_t window = uint64_t(MoviePassClock::Window.count());
            Progress(std::min(clock.WindowSeconds(now), window), window);
            if (std::vector<std::string> due = clock.DuePresses(now); !due.empty())
            {
                std::ofstream presses(movies / pressFile, std::ios::binary | std::ios::app);
                for (const std::string& line : due)
                    presses << line << "\n";
            }
            if (MoviePassClock::State state = clock.Check(now);
                state == MoviePassClock::State::NoStart || state == MoviePassClock::State::TimedOut)
            {
                stopped = state;
                return true;
            }
            size_t found = missing().size();
            // The game shows "<found> <needed>" on its screen (an Android player watches the pass).
            if (!progressFile.empty() && kept + found != shown)
            {
                shown = kept + found;
                WriteText(progressFile, std::to_string(shown) + " " + std::to_string(game.movieShaders) + "\n");
            }
            if (game.movieShaders != 0)
                return kept + found >= game.movieShaders;
            if (firstNew == std::chrono::steady_clock::time_point{} && found != 0)
                firstNew = now;
            // The movie shaders come together when the first movie starts: give the rest a few seconds.
            return firstNew != std::chrono::steady_clock::time_point{} && now - firstNew > std::chrono::seconds(8);
        };
        int result;
        if (InstalledGameRun)
            result = WatchInstalledGame(run, movies / pressFile, exited);
        else
        {
            Log("running the game headless to collect the shaders it builds at run time");
            result = Run({ ShortPath(build.exe), ShortPath(build.options.iso) }, run);
        }
        for (size_t i = 0; i < std::size(environment); i++)
            SetEnv(environment[i].first, previous[i]);
        for (const auto& [alias, value] : older)
            SetEnv(alias.c_str(), value);

        if (result == -1073741795) // Windows STATUS_ILLEGAL_INSTRUCTION
            Fail("the movie pass: the game stopped on an instruction this processor does not have; "
                 "the game needs a 64-bit CPU with SSE4.2 and POPCNT");

        // How the run ended, for the messages below: a timeout says where the time went.
        const std::string ended =
            stopped == MoviePassClock::State::NoStart
                ? "the game opened no file in " + std::to_string(MoviePassClock::StartLimit.count()) + " s"
            : stopped == MoviePassClock::State::TimedOut
                ? "timed out " + std::to_string(MoviePassClock::Window.count()) +
                      " s after the game started, which took " + std::to_string(clock.StartSeconds()) + " s"
            : result == -2 ? "timed out"
                           : "exit code " + std::to_string(result);
        std::vector<fs::path> found = missing();
        if (!found.empty())
        {
            fs::create_directories(runtime);
            for (const fs::path& file : found)
                CopyIfDifferent(file, runtime / file.filename());
        }
        size_t total = kept + found.size();
        if (found.empty() || total < game.movieShaders)
        {
            LogTail(run.log, 15);
            const std::string what = found.empty()
                                         ? "produced no new shader"
                                         : "collected " + std::to_string(total) + " of " +
                                               std::to_string(game.movieShaders) + " required run-time shaders";
            // No stamp either way: the next install or update tries again.
            if (!game.movieShortWarns || result == -1) // -1: the game did not start at all
                Fail("the movie pass (" + ended + ") " + what + "; install incomplete, retry the install" +
                     (found.empty() ? "" : " to resume") + RunStartHint(game.runtime));
            build.moviesShort = true;
            Emit("warn", std::string(MoviesIncomplete) + " the movie pass (" + ended + ") " + what +
                             "; some movies or loading screens may show black until the game is reinstalled");
            return !found.empty();
        }
        Log(std::to_string(total) + " shaders built at run time (Bink movies)");
        // Stamp only after the shaders have been translated, compiled and linked successfully.
        return true;
    }

    // --menu-music: the game's main menu theme, decoded from the disc into a WAV for the launcher's game page
    // (menu_music.h, docs/runtime/host/game_music.md). The kit links the runtime's XMA decoder for it; the launcher has none.
    void MenuMusic(const Build& build)
    {
        Step("music", "Reading the menu music");
        std::string error, source;
        std::optional<music::XmaStream> stream;
        if (build.game.platform == "android")
        {
            // Beside the WAV, on the disk the game is on: the system's temporary folder can be in memory.
            struct Scratch
            {
                fs::path folder;
                ~Scratch()
                {
                    std::error_code ignored;
                    fs::remove_all(folder, ignored);
                }
            } scratch{ PathFromUtf8(Slashes(build.options.menuMusic) + ".data") };
            const fs::path data = AndroidData(build.game, build.options.iso, scratch.folder);
            stream = music::ReadMenuMusic(build.game.id, music::ReadAndroidData(data), error, &source);
        }
        else
        {
            DiscFileSystem fileSystem;
            if (!OpenGameFiles(build, fileSystem))
                Fail("not a disc image: " + Slashes(build.options.iso));
            stream = music::ReadMenuMusic(build.game.id, art::ReadFrom(fileSystem), error, &source);
        }
        if (!stream)
            Fail("menu music: " + error);
        std::unique_ptr<XmaFrameDecoder> decoder = CreateXmaFrameDecoder();
        if (!decoder)
            Fail("menu music: this Arkeyan-Builder was built without the XMA decoder");
        Log("menu music: " + source + " (" + stream->container + ", " + std::to_string(stream->sampleRate) + " Hz, " +
            std::to_string(stream->channels) + " channels, " + std::to_string(stream->samples) + " samples)");
        std::vector<int16_t> pcm = stream->mpeg           ? music::DecodeMpeg(*stream)
                                   : stream->ima          ? music::DecodeIma(*stream)
                                   : !stream->dsp.empty() ? music::DecodeDsp(*stream)
                                                          : music::Decode(*decoder, *stream);
        if (pcm.empty())
            Fail("menu music: incomplete or invalid stream");
        if (!music::WriteWav(
                build.options.menuMusic, pcm, stream->sampleRate, stream->channels, stream->loopStart, stream->loopEnd))
            Fail("menu music: cannot write " + Slashes(build.options.menuMusic));
    }

    // --logo, --scenes: the game's logo (a PNG) or its scenes (<name>.png beside `file`, their names in it, one per
    // line), read from the disc for the launcher's pages. The launcher reads an Xbox 360 disc's pictures itself, but has
    // no reader for a Wii disc's image (docs/runtime/host/game_art.md).
    void Pictures(const Build& build, bool scenes, const fs::path& file)
    {
        Step(scenes ? "scenes" : "logo", "Reading the game's pictures");
        DiscFileSystem fileSystem;
        disc::CtrTitle title;
        const auto pictures = OpenPictures(build, fileSystem, title);
        if (!pictures)
            Fail("not a disc image: " + Slashes(build.options.iso));
        if (scenes)
        {
            std::string list;
            for (const std::string& name : art::WriteScenes(build.game.id, *pictures, file.parent_path()))
                list += name + "\n";
            if (list.empty())
                Fail("scenes: none readable on this disc");
            WriteBytes(file, list.data(), list.size());
            return;
        }
        art::Image picture;
        if (!art::ReadLogo(build.game.id, *pictures, picture))
            Fail("logo: none readable on this disc");
        std::vector<uint8_t> png;
        auto append = [](void* context, void* data, int count) {
            auto* bytes = static_cast<std::vector<uint8_t>*>(context);
            bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + count);
        };
        if (!stbi_write_png_to_func(
                append, &png, int(picture.width), int(picture.height), 4, picture.rgba.data(), int(picture.width) * 4))
            Fail("logo: cannot encode the picture");
        WriteBytes(file, png.data(), png.size());
    }

    // --languages: the disc of the game's other edition, and what the kit knows of it. Fails on another disc.
    void OpenLanguages(const Build& build, language_layers::Recipe& recipe, DiscFileSystem& other)
    {
        std::string error;
        const fs::path file = GameDir(build, "config") / "languages.json";
        if (!fs::is_regular_file(file))
            Fail(build.game.name + " takes no other disc's languages");
        if (!language_layers::ReadRecipe(ReadText(file), recipe, error))
            Fail("the kit's languages.json: " + error);
        if (!other.Open(Slashes(build.options.languages).c_str()) || other.Wii() == nullptr)
            Fail("cannot read this disc: " + Slashes(build.options.languages) + " (a Wii disc's .rvz is needed)");
        if (!language_layers::IsDisc(recipe, other.Wii()->GameId()))
            Fail("this disc is not " + recipe.discName + " (disc ID " + other.Wii()->GameId() + ")");
    }

    // <languages>/names.json, for the launcher: the names of the levels and the awards in each language added, read as the game
    // reads them, through the layers. The game's own files name them in its one language.
    void AddedNames(const Build& build, const fs::path& folder, const std::vector<std::string>& languages)
    {
        // By "levels" or "awards" and number, then by the language the game's files give them in. No code: the game's own.
        using Names = std::map<std::pair<std::string, std::string>, std::map<std::string, std::string>>;
        const auto namesOf = [&](const std::string& code) {
            Names names;
            DiscFileSystem files;
            if (!OpenGameFiles(build, files) || (!code.empty() && !disc::LayLanguages(files, folder, code, {})))
                return names;
            const art::Disc disc = art::ReadFrom(files);
            const collection::Json levels = art::ReadLevelNames(build.game.id, disc);
            for (const auto& [id, byLanguage] : levels.Members())
                for (const auto& [language, name] : byLanguage.Members())
                    names[{ "levels", id }][language] = name.AsString();
            for (const auto& [id, byLanguage] : art::ReadAwardNames(build.game.id, disc))
                names[{ "awards", std::to_string(id) }] = byLanguage;
            return names;
        };
        std::vector<std::future<Names>> reads; // a few seconds each
        reads.reserve(languages.size());
        for (const std::string& code : languages)
            reads.push_back(std::async(std::launch::async, namesOf, code));
        Names own = namesOf("");
        std::map<std::string, std::map<std::string, collection::Json>> lists;
        for (size_t i = 0; i < languages.size(); i++)
            for (const auto& [key, byLanguage] : reads[i].get())
                for (const auto& [language, name] : byLanguage)
                    if (own[key][language] != name) // the text the layers changed
                        lists[key.first]
                            .try_emplace(key.second, collection::Json::Object())
                            .first->second.Set(languages[i], name);
        collection::Json file = collection::Json::Object();
        for (auto& [kind, names] : lists)
        {
            collection::Json list = collection::Json::Object();
            for (auto& [id, byLanguage] : names)
                list.Set(id, std::move(byLanguage));
            file.Set(kind, std::move(list));
        }
        std::ofstream(folder / "names.json", std::ios::binary) << file.Dump();
        Log("languages: " + std::to_string(lists["levels"].size()) + " levels and " +
            std::to_string(lists["awards"].size()) + " awards named");
    }

    // The languages of the game's other edition, read from the player's own disc (language_layers.h,
    // docs/tools/disc_languages.md) into <game files>/languages/, which the game lays over its files. "off" removes them.
    void Languages(const Build& build)
    {
        Step("languages", "Adding the languages");
        const fs::path folder = disc::LanguagesFolder(build.game.id);
        if (folder.empty() || !folder.is_absolute())
            Fail("languages: no data folder");
        // Whole or not at all, whenever the run is stopped: made beside, and the languages in place leave by a rename.
        fs::path fresh = folder, old = folder;
        fresh += ".new";
        old += ".old";
        fs::remove_all(fresh);
        fs::remove_all(old);
        const auto drop = [&] {
            if (fs::exists(folder))
                fs::rename(folder, old);
        };
        if (build.options.languages == "off")
        {
            drop();
            fs::remove_all(old);
            Log("languages: removed");
            return;
        }
        language_layers::Recipe recipe;
        DiscFileSystem game, other;
        OpenLanguages(build, recipe, other);
        if (!OpenGameFiles(build, game))
            Fail("cannot read the game's files: " + Slashes(build.options.iso));
        fs::create_directories(fresh);
        struct Unfinished
        {
            const fs::path& folder;
            ~Unfinished()
            {
                std::error_code error;
                fs::remove_all(folder, error);
            }
        } unfinished{ fresh };
        language_layers::Made made;
        std::string error;
        const unsigned jobs =
            build.options.jobs ? build.options.jobs : std::max(1u, std::thread::hardware_concurrency());
        if (!language_layers::Make(
                art::ReadFrom(game), art::ReadFrom(other), recipe, fresh, jobs, Progress, made, error))
            Fail("languages: " + error);
        AddedNames(build, fresh, made.languages);
        drop();
        fs::rename(fresh, folder);
        std::error_code ignored;
        fs::remove_all(old, ignored);
        for (const std::string& note : made.notes)
            Log("languages: " + note);
        std::string codes;
        for (const std::string& code : made.languages)
            codes += (codes.empty() ? "" : ", ") + code;
        Log("languages: " + codes + "; " + std::to_string(made.texts) + " texts, " + std::to_string(made.voices) +
            " spoken lines and " + std::to_string(made.movies) + " movies each");
    }

    // [Lux] the HD step's other sources: "strm" streams (levels, UI) and bare APKF packages (textures/*.apk).
    bool IsLuxStream(const std::string& path)
    {
        std::string extension = fs::path(path).extension().string();
        return extension == ".str" || extension == ".apk";
    }

    // --hd-textures: the game's textures doubled by our classical pass (hd_textures.h, docs/tools/hd_textures.md) into
    // the player's pack folder <game data>/textures-hd/, from the disc's Alchemy archives and from <game
    // data>/textures-dump/ when the player has dumped textures (any game). The player's own textures/ win over it.
    void HdTextures(const Build& build)
    {
        Step("hdtextures", "Making HD textures");
        hdtex::Mode mode;
        if (!hdtex::ParseMode(build.options.hdTextures, mode))
            Fail("--hd-textures takes off, 2x or auto");
        fs::path game = datadir::Game(build.game.id);
        if (game.empty())
            Fail("HD textures: no data folder");
        fs::path folder = datadir::GameFiles(build.game.id) / "textures-hd", dump = game / "textures-dump";
        if (mode == hdtex::Mode::Off)
        {
            fs::remove_all(folder);
            Log("HD textures: off");
            return;
        }
        uint32_t maxSide = hdtex::MaxSide(mode, PhysicalMemoryBytes());
        std::vector<fs::path> dumped;
        std::error_code error;
        if (fs::is_directory(dump, error))
            for (const auto& entry : fs::directory_iterator(dump, error))
                if (entry.path().extension() == ".dds")
                    dumped.push_back(entry.path());
        std::sort(dumped.begin(), dumped.end());
        // Recipe 1: hd_upscale.cpp's pass as first written; 2: the 2x back-projected onto its source and the level of
        // the source's size made from the source (2026-11-17); 3: the source's grain added back where it is soft
        // (2026-12-13); 4: what the game's warp shader reads stays as it is, and no stray colour under a faint alpha
        // (2027-01-01). A new recipe (or mode, disc, dump) redoes the pack.
        std::string stamp = DiscStamp(build) + "recipe=4\nmode=" + hdtex::ModeName(mode) +
                            "\nmax=" + std::to_string(maxSide) + "\ndumped=" + std::to_string(dumped.size()) + "\n";
        if (ReadText(folder / "hd.txt") == stamp)
        {
            Log("HD textures: up to date");
            return;
        }
        fs::remove_all(folder);
        fs::create_directories(folder);

        std::vector<std::string> archives;
        {
            DiscFileSystem fileSystem;
            if (!OpenGameFiles(build, fileSystem))
                Fail("not a disc image: " + Slashes(build.options.iso));
            for (const auto& [path, entry] : fileSystem.Files())
            {
                std::string extension = fs::path(path).extension().string();
                if (extension == ".arc" || extension == ".bld" || extension == ".pak" || extension == ".str" ||
                    extension == ".apk")
                    archives.push_back(path);
            }
        }

        // One job per archive (then per dump file), each with its own reader of the disc; a texture already taken
        // (the same content in several archives) is done once.
        std::mutex mutex;
        std::set<uint64_t> seen, warps;
        std::vector<std::pair<hdtex::Source, hdtex::Outcome>> taken; // without the sources' texels
        std::map<std::string, size_t> kinds;
        std::vector<std::string> manifest; // one line per distinct texture: what it is and what was done
        size_t written = 0, tooLarge = 0, pictures = 0;
        uint64_t sourceBytes = 0, packBytes = 0;
        std::atomic<size_t> next{ 0 }, done{ 0 };
        size_t total = archives.size() + dumped.size();
        auto take = [&](hdtex::Source source) {
            {
                std::lock_guard lock(mutex);
                pictures++;
                if (source.warp)
                    warps.insert(source.hash);
                if (!seen.insert(source.hash).second)
                    return;
            }
            const hdtex::Outcome outcome = hdtex::Process(source, maxSide, folder);
            source.data = {};
            std::lock_guard lock(mutex);
            taken.emplace_back(std::move(source), outcome);
        };
        auto work = [&] {
            DiscFileSystem fileSystem;
            bool open = OpenGameFiles(build, fileSystem);
            for (size_t i; (i = next++) < total;)
            {
                if (i >= archives.size())
                {
                    hdtex::Source source;
                    if (hdtex::ReadDumpFile(dumped[i - archives.size()], source))
                        take(source);
                }
                else if (const DiscFileSystem::Entry* entry = open ? fileSystem.Find(archives[i]) : nullptr;
                    entry != nullptr && IsLuxStream(archives[i]))
                {
                    // [Lux] a "strm" stream (levels, UI) or a bare APKF package (textures/*.apk)
                    std::vector<uint8_t> bytes(entry->size), stream;
                    std::vector<hdtex::Source> sources;
                    if (fileSystem.Read(*entry, 0, bytes.data(), uint32_t(bytes.size())) == bytes.size())
                        hdtex::LuxPicturesOf(art::lux::UnpackStream(bytes, stream) ? stream : bytes, sources);
                    for (const hdtex::Source& source : sources)
                        take(source);
                }
                else if (entry != nullptr)
                {
                    auto reader = [&](uint64_t offset, size_t size, uint8_t* out) {
                        return fileSystem.Read(*entry, offset, out, uint32_t(size)) == size;
                    };
                    if (auto archive = art::alchemy::IgaArchive::Open(reader, entry->size))
                        for (size_t k = 0; k < archive->Count(); k++)
                            if (auto file = art::alchemy::IgzFile::Parse(archive->Read(k)))
                            {
                                std::vector<hdtex::Source> sources;
                                hdtex::PicturesOf(*file, sources);
                                for (const hdtex::Source& source : sources)
                                    take(source);
                            }
                }
                size_t finished = ++done;
                if (finished % 8 == 0 || finished == total)
                    Progress(finished, total);
            }
        };
        unsigned jobs = std::max(1u, build.options.jobs ? build.options.jobs : std::thread::hardware_concurrency());
        std::vector<std::thread> threads;
        for (unsigned j = 0; j < jobs; j++)
            threads.emplace_back(work);
        for (auto& thread : threads)
            thread.join();

        for (auto& [source, outcome] : taken)
        {
            // Drawn by the warp in one archive, by another material in the one read first: the game's own.
            if (outcome.analysis.kind == hdtex::Kind::Color && warps.contains(source.hash))
            {
                fs::remove(folder / (texpack::HashName(source.hash) + ".dds"));
                outcome = { .analysis = { hdtex::Kind::Warp, outcome.analysis.alpha } };
            }
            std::string kind = hdtex::KindName(outcome.analysis.kind);
            static constexpr const char* AlphaNames[] = { "opaque", "cutout", "blend" };
            static constexpr const char* FormatNames[] = { "dxt1", "dxt3", "dxt5", "rgba8", "l8" };
            manifest.push_back(texpack::HashName(source.hash) + " " + kind + " " +
                               AlphaNames[int(outcome.analysis.alpha)] + " " + FormatNames[int(source.format)] + " " +
                               std::to_string(source.width) + "x" + std::to_string(source.height) + " " +
                               (outcome.written       ? "doubled"
                                   : outcome.tooLarge ? "large"
                                                      : "kept") +
                               " " + source.name);
            kinds[outcome.written ? kind + " doubled" : outcome.tooLarge ? kind + " too large" : kind]++;
            written += outcome.written;
            tooLarge += outcome.tooLarge;
            if (outcome.written)
            {
                sourceBytes += outcome.sourceBytes;
                packBytes += outcome.packBytes;
            }
        }

        std::string summary;
        for (const auto& [kind, count] : kinds)
            summary += (summary.empty() ? "" : ", ") + std::to_string(count) + " " + kind;
        Log("HD textures (" + std::string(hdtex::ModeName(mode)) + ", up to " + std::to_string(maxSide) +
            " texels a side): " + std::to_string(archives.size()) + " archives and " + std::to_string(dumped.size()) +
            " dumped files, " + std::to_string(pictures) + " pictures, " + std::to_string(seen.size()) +
            " distinct: " + summary);
        Log("HD textures: " + std::to_string(written) + " written, " + std::to_string(packBytes >> 20) +
            " MB of video memory in place of " + std::to_string(sourceBytes >> 20) + " MB (" +
            std::to_string(tooLarge) + " left as they are, over the side)");
        std::sort(manifest.begin(), manifest.end());
        std::string list = "# hash kind alpha format size result source\n";
        for (const std::string& line : manifest)
            list += line + "\n";
        WriteText(folder / "manifest.txt", list);
        WriteText(folder / "hd.txt", stamp);
    }

    bool ParseLinkNumber(std::string_view text, uint32_t& value)
    {
        int base = 10;
        if (text.size() > 2 && text[0] == '0')
        {
            const char prefix = text[1];
            if (prefix == 'x' || prefix == 'X')
                base = 16;
            else if (prefix == 'o' || prefix == 'O')
                base = 8;
            else if (prefix == 'b' || prefix == 'B')
                base = 2;
            if (base != 10)
                text.remove_prefix(2);
        }
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
    }

    int RsoLinkCommand(int argc, char** argv)
    {
        uint32_t module = 0, bss = 0;
        if (argc < 7 || !ParseLinkNumber(argv[4], module) || !ParseLinkNumber(argv[5], bss))
            return 2;
        std::optional<rso_link::ExportTable> exports;
        fs::path hashPath;
        for (int i = 7; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            if (arg == "--exports" && i + 2 < argc && !exports)
            {
                rso_link::ExportTable table{};
                if (!ParseLinkNumber(argv[i + 1], table.address) || !ParseLinkNumber(argv[i + 2], table.count))
                    return 2;
                exports = table;
                i += 2;
            }
            else if (arg == "--hash" && i + 1 < argc && hashPath.empty())
                hashPath = PathFromUtf8(argv[++i]);
            else
                return 2;
        }
        try
        {
            const auto read = [](const fs::path& path) {
                std::ifstream file(path, std::ios::binary | std::ios::ate);
                if (!file || file.tellg() < 0)
                    Fail("cannot read " + Slashes(path));
                std::vector<uint8_t> bytes(size_t(file.tellg()));
                file.seekg(0);
                if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
                    Fail("cannot read " + Slashes(path));
                return bytes;
            };
            const auto elf = read(PathFromUtf8(argv[2]));
            const auto rso = read(PathFromUtf8(argv[3]));
            const auto result = rso_link::Link(elf, rso, module, bss, exports);
            if (!result.error.empty())
                Fail(result.error);
            WriteBytes(PathFromUtf8(argv[6]), result.elf.data(), result.elf.size());
            if (!hashPath.empty())
                WriteText(hashPath, result.hashHeader);
            return 0;
        }
        catch (const Failure& failure)
        {
            Emit("error", failure.message);
        }
        catch (const std::exception& exception)
        {
            Emit("error", exception.what());
        }
        return 1;
    }

    void Usage()
    {
        fprintf(stderr,
            "usage: Arkeyan-Builder --iso <disc image|.xapk|.apk|.3ds> --out <game dir> [--kit <kit dir>] [--jobs N] "
            "[--toolchain <dir>] [--icon-only] [--hd-textures off|2x|auto] [--apk-key <file>]\n"
            "       Arkeyan-Builder --iso <Wii U game folder or .wua> [--update <its update's>] "
            "[--languages <disc>] --out <game dir> ...\n"
            "       Arkeyan-Builder --iso <disc image> --menu-music <file.wav> [--kit <kit dir>]\n"
            "       Arkeyan-Builder --iso <disc image> --logo <file.png>|--scenes <list.txt> [--kit <kit dir>]\n"
            "       Arkeyan-Builder --iso <disc image> --hd-textures off|2x|auto [--kit <kit dir>] [--jobs N]\n"
            "       Arkeyan-Builder --iso <Wii U game> --languages <the other edition's disc>|off [--kit <kit dir>]\n"
            "       Arkeyan-Builder --edition-report <disc image> [--kit <kit dir>]\n"
            "       Arkeyan-Builder --capabilities [--json]\n"
            "       Arkeyan-Builder --rso-link <elf> <rso> <module addr> <bss addr> <out.elf> "
            "[--exports <addr> <count>] [--hash <file>]\n");
    }
}

int main(int argc, char** argv)
{
    StopChildrenOnSignal(); // a cancel ends the compilers too
    if (GetEnv("ARKEYAN_BUILD_PRIORITY") != "normal")
        LowerPriority(); // a build takes every thread: the player's own programs come first
    if (argc > 1 && std::string_view(argv[1]) == "--capabilities")
    {
        if (argc > 3 || (argc == 3 && std::string_view(argv[2]) != "--json"))
        {
            Usage();
            return 2;
        }
        fputs(capabilities::Json(ARKEYAN_BUILDER_VERSION).c_str(), stdout);
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--rso-link")
    {
        const int status = RsoLinkCommand(argc, argv);
        if (status == 2)
            Usage();
        return status;
    }
    Build build;
    Options& options = build.options;
    for (int i = 1; i < argc; i++)
    {
        std::string arg = argv[i];
        bool hasValue = i + 1 < argc;
        if ((arg == "--iso" || arg == "--edition-report") && hasValue)
        {
            options.editionReport = options.editionReport || arg == "--edition-report";
            options.iso = PathFromUtf8(argv[++i]);
        }
        else if (arg == "--update" && hasValue)
            options.update = PathFromUtf8(argv[++i]);
        else if (arg == "--out" && hasValue)
            options.out = PathFromUtf8(argv[++i]);
        else if (arg == "--kit" && hasValue)
            options.kit = PathFromUtf8(argv[++i]);
        else if (arg == "--toolchain" && hasValue)
            options.toolchain = PathFromUtf8(argv[++i]);
        else if (arg == "--apk-key" && hasValue)
            options.apkKey = PathFromUtf8(argv[++i]);
        else if (arg == "--icon-only")
            options.iconOnly = true;
        else if (arg == "--menu-music" && hasValue)
            options.menuMusic = PathFromUtf8(argv[++i]);
        else if (arg == "--logo" && hasValue)
            options.logo = PathFromUtf8(argv[++i]);
        else if (arg == "--scenes" && hasValue)
            options.scenes = PathFromUtf8(argv[++i]);
        else if (arg == "--jobs" && hasValue)
        {
            options.jobs = unsigned(std::max(1, atoi(argv[++i])));
            options.jobsGiven = true;
        }
        else if (arg == "--hd-textures" && hasValue)
            options.hdTextures = argv[++i];
        else if (arg == "--languages" && hasValue)
            options.languages = PathFromUtf8(argv[++i]);
        else
        {
            Usage();
            return 2;
        }
    }
    hdtex::Mode hdMode;
    if (options.iso.empty() ||
        (options.out.empty() && options.menuMusic.empty() && options.logo.empty() && options.scenes.empty() &&
            options.hdTextures.empty() && options.languages.empty() && !options.editionReport) ||
        (!options.hdTextures.empty() && !hdtex::ParseMode(options.hdTextures, hdMode)))
    {
        Usage();
        return 2;
    }

    auto started = std::chrono::steady_clock::now();
    try
    {
        if (options.kit.empty())
            options.kit = ExecutableDirectory();
        options.iso = fs::absolute(options.iso);
        if (!options.update.empty())
            options.update = fs::absolute(options.update);
        if (!options.out.empty())
            options.out = fs::absolute(options.out);
        options.kit = fs::absolute(options.kit);
        if (!options.toolchain.empty())
            options.toolchain = fs::absolute(options.toolchain);
        if (!options.apkKey.empty())
            options.apkKey = fs::absolute(options.apkKey);
        if (!options.languages.empty() && options.languages != "off")
            options.languages = fs::absolute(options.languages);
        if (!fs::is_regular_file(options.iso) && !fs::is_regular_file(options.iso / "gamedata.manifest") &&
            (options.editionReport || !IsWiiUGame(options.iso)))
            Fail("no disc image at " + Slashes(options.iso));
        build.kit = ReadKeyValues(options.kit / "kit.txt");
        if (options.editionReport)
            return EditionReportCommand(build);
        if (build.kit.empty())
            Fail("no kit at " + Slashes(options.kit) + " (kit.txt is missing)");
        CheckKitFormat(build);
        build.platform = build.kit["platform"];
        build.macos = build.platform.rfind("macos", 0) == 0;
#if defined(_WIN32)
        bool native = build.platform == "windows-x64";
#elif defined(__APPLE__)
        bool native = build.macos;
#elif defined(__ANDROID__)
        bool native = build.platform == "android-arm64";
#elif defined(__linux__) && defined(__x86_64__)
        bool native = build.platform == "linux-x64";
#else
        bool native = false;
#endif
        build.cross = !native && build.platform == "windows-x64";
        if (!native && !build.cross)
            Fail("this kit is for " + build.platform);

        if (!options.menuMusic.empty())
        {
            options.menuMusic = fs::absolute(options.menuMusic);
            IdentifyGame(build);
            if (build.game.platform == "wii" || build.game.platform == "3ds")
                Fail("menu music extraction is not for Wii or 3DS games");
            MenuMusic(build);
            EndStep();
            Emit("done", Slashes(options.menuMusic));
            return 0;
        }
        if (!options.logo.empty() || !options.scenes.empty())
        {
            const bool scenes = options.logo.empty();
            const fs::path file = fs::absolute(scenes ? options.scenes : options.logo);
            IdentifyGame(build);
            if (build.game.platform == "android")
                Fail("an Android package has no logo or scenes to read");
            Pictures(build, scenes, file);
            EndStep();
            Emit("done", Slashes(file));
            return 0;
        }
        if (options.jobs == 0)
            options.jobs = compile_budget::Jobs(std::thread::hardware_concurrency(), PhysicalMemoryBytes());

        if (options.out.empty() && !options.languages.empty()) // --languages alone
        {
            IdentifyGame(build);
            Languages(build);
            EndStep();
            Emit("done", Slashes(disc::LanguagesFolder(build.game.id)));
            return 0;
        }
        if (options.out.empty()) // --hd-textures alone
        {
            IdentifyGame(build);
            if (build.game.platform != "xbox360" && build.game.platform != "wiiu")
                Fail("HD texture extraction is only for Xbox 360 and Wii U games");
            HdTextures(build);
            EndStep();
            Emit("done", Slashes(datadir::GameFiles(build.game.id) / "textures-hd"));
            return 0;
        }

        build.work = WorkFolder(options.out);
        fs::create_directories(build.work / "logs");
        RecoverPublish(build);
        build.vars["KIT"] = Slashes(options.kit);
        build.vars["PPC"] = "ppc";
        Log("Arkeyan-Builder " + build.kit["version"] + " (" + build.kit["build"] + ", " + build.platform + "), kit " +
            Slashes(options.kit));

        std::error_code error;
        auto space = fs::space(options.out, error);
        if (!error && space.available < (6ull << 30))
            Emit("warn", "only " + std::to_string(space.available >> 20) +
                             " MB free on the game drive; about 5 GB "
                             "are needed");

        IdentifyGame(build);
        if (options.iconOnly)
        {
            if (build.game.platform == "android")
                ReadDisc(build); // unpacks the icon
            Step("icon", "Making the game's icon");
            GameIconFiles files = GameIcon(build);
            EndStep();
            Emit("done", Slashes(files.png));
            return 0;
        }
        build.vars["GAME"] = build.game.id;
        if (build.platform == "android-arm64" && options.apkKey.empty())
            Fail("an Android game needs --apk-key <file>: the key that signs its APK");
        if (!options.languages.empty() && options.languages != "off") // the wrong disc is said now, not after the build
        {
            language_layers::Recipe recipe;
            DiscFileSystem other;
            OpenLanguages(build, recipe, other);
        }
        PrepareToolchain(build);
        if (build.game.platform != "xbox360")
        {
            build.game.platform == "wii"    ? TranslateWii(build)
            : build.game.platform == "wiiu" ? TranslateWiiU(build)
            : build.game.platform == "3ds"  ? TranslateCtr(build)
                                            : TranslateAndroid(build);
            Compile(build);
            Link(build);
            if (!options.hdTextures.empty() && build.game.platform == "wiiu")
                HdTextures(build);
            if (!options.languages.empty())
                try
                {
                    Languages(build);
                }
                catch (const std::exception& problem) // the game is whole without them: they can be added later
                {
                    Emit("warn", problem.what());
                }
                catch (const Failure& problem)
                {
                    Emit("warn", problem.message);
                }
            Publish(build);
            PrepareShaders(build);
            EndStep();
            Emit("done", Slashes(build.exe));
            return 0;
        }
        ReadDisc(build);
        CardIcons(build);
        TranslateCode(build);
        LayoutRecord(build);
        ReadImageShaders(build);
        TranslateShaders(build);
        Compile(build);
        Link(build);
        if (AddMovieShaders(build))
        {
            // A failure here is the install's: without these shaders a game can lose its movies, its interface or its whole
            // picture. A rerun retries it (the shader step's stamp holds the run-time list).
            TranslateShaders(build);
            Compile(build);
            Link(build);
        }
        RequireRuntimeTranslations(build, build.work / "ppc" / "shader_cache.cpp");
        fs::create_directories(build.work / "movies");
        if (!build.moviesShort)
            WriteText(build.work / "movies" / "done.txt",
                std::to_string(RuntimeShaders(build.work / "shaders" / "input" / "runtime").size()) + "\n");
        if (!options.hdTextures.empty())
            HdTextures(build);
        Publish(build);
        PrepareShaders(build);
        EndStep();
        auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started);
        Log("finished in " + std::to_string(seconds.count()) + " s");
        Emit("done", Slashes(build.exe));
        return 0;
    }
    catch (const Failure& failure)
    {
        EndStep();
        Emit("error", failure.message);
    }
    catch (const std::exception& exception)
    {
        Emit("error", exception.what());
    }
    return 1;
}
