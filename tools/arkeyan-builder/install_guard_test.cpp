// Real install steps with invented inputs. Every child call is intercepted; no program or game is launched.
#define Run GuardRun
#define RunStartError GuardStartError
#define main ArkeyanBuilderMain
#include "main.cpp" // NOLINT(bugprone-suspicious-include): the real main, with its calls intercepted
#undef main
#undef RunStartError
#undef Run
#include "rso_link_fixture.h"
#include "zip_fixture.h"
#include "ctr_fixture.h"
int Run(const std::vector<std::string>& args, const RunOptions& options); // process.cpp's, for the real compiler
#ifdef _WIN32
#include <io.h>
#define dup _dup
#define dup2 _dup2
#define close _close
#define fileno _fileno
#else
#include <unistd.h>
#endif

static int checks = 0, failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

static std::function<int(const std::vector<std::string>&, const RunOptions&)> child;
static unsigned long startError = 0;
int GuardRun(const std::vector<std::string>& args, const RunOptions& options)
{
    startError = 0;
    if (!child)
        throw std::runtime_error("unexpected child request");
    return child(args, options);
}
unsigned long GuardStartError() { return startError; }
// The start hint for an antivirus block (225, 226): Windows' advice there, the system's error elsewhere.
static std::string Blocked(const std::string& program)
{
#ifdef _WIN32
    return "Windows Security blocked " + program;
#else
    return program + " could not start";
#endif
}

static void Put(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    WriteText(path, text);
}

static void Container(const fs::path& path)
{
    std::string bytes(0x48, '\0');
    bytes[0] = 0x10;
    bytes[1] = 0x2A;
    bytes[2] = 0x11;
    bytes[3] = path.extension() == ".vs" ? 1 : 0;
    bytes[7] = 0x40;
    bytes[11] = 8;
    Put(path, bytes);
}

static std::string Failed(const std::function<void()>& action)
{
    try
    {
        action();
    }
    catch (const Failure& failure)
    {
        return failure.message;
    }
    catch (const std::runtime_error& error) // main's other catch: shown the same way
    {
        return error.what();
    }
    CHECK(false);
    return {};
}

// What `action` prints on stdout (the @ events), and its result.
static std::pair<int, std::string> Capture(const std::function<int()>& action)
{
    FILE* capture = tmpfile();
    if (!capture)
        throw std::runtime_error("cannot capture test output");
    fflush(stdout);
    int saved = dup(fileno(stdout));
    if (saved < 0 || dup2(fileno(capture), fileno(stdout)) < 0)
        throw std::runtime_error("cannot redirect test output");
    int status = action();
    fflush(stdout);
    dup2(saved, fileno(stdout));
    close(saved);
    if (fseek(capture, 0, SEEK_SET) != 0)
        throw std::runtime_error("cannot read test output");
    std::string text;
    char buffer[4096];
    for (size_t n; (n = fread(buffer, 1, sizeof(buffer), capture)) != 0;)
        text.append(buffer, n);
    fclose(capture);
    return { status, text };
}

static std::pair<int, std::string> CaptureMain(std::vector<std::string> args)
{
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (auto& arg : args)
        argv.push_back(arg.data());
    return Capture([&] { return ArkeyanBuilderMain(int(argv.size()), argv.data()); });
}

static Build Fixture(const fs::path& root)
{
    Build build;
    build.options.out = root / "output";
    build.options.kit = root / "kit";
    build.options.iso = root / "disc";
    build.work = build.options.out / "ssabuild-work";
    build.game = ReadGame("synthetic", { { "runtime", "SyntheticRuntime" }, { "movie_shaders", "2" } });
    build.platform = "windows-x64";
    fs::create_directories(build.work / "logs");
    fs::create_directories(build.work / "ppc");
    Put(build.options.iso / "gamedata.manifest", "synthetic\n");
    Put(build.options.iso / "default.xex", "invented bytes, no executable code\n");
    Put(build.options.kit / "bin" / (std::string("XenosRecomp") + Exe), "synthetic translator\n");
    Put(build.options.kit / "share" / "shader_common.h", "synthetic common\n");
    Put(build.work / "shaders/input/disc.ps", "synthetic disc input\n");
    build.exe = build.options.out / "SyntheticRuntime";
    return build;
}

static void TestInventory(Build& build)
{
    fs::path input = build.work / "shaders/input";
    std::string inventory = DiscShaderInventory(input);
    CHECK(!inventory.empty());
    Container(input / "runtime/0000000000000001.ps");
    CHECK(DiscShaderInventory(input) == inventory);
    CHECK(RuntimeShaders(input / "runtime").size() == 1);
    Put(input / "runtime/0000000000000002.ps", "partial");
    Container(input / "runtime/wrong.ps");
    Container(input / "runtime/0000000000000003.vs");
    fs::resize_file(input / "runtime/0000000000000003.vs", 12);
    CHECK(RuntimeShaders(input / "runtime").size() == 1);
    Put(input / "disc.ps", "changed\n");
    CHECK(DiscShaderInventory(input) != inventory);
    fs::remove(input / "disc.ps");
    CHECK(DiscShaderInventory(input).empty());
    fs::remove_all(input / "runtime");
    Put(input / "disc.ps", "restored\n");
}

static void TestTranslation(Build& build)
{
    fs::path runtime = build.work / "shaders/input/runtime";
    Container(runtime / "0000000000000001.ps");
    child = [&](const auto&, const RunOptions&) {
        startError = 225;
        return -1;
    };
    std::string error = Failed([&] { TranslateShaders(build); });
    CHECK(error.find(Blocked("XenosRecomp")) != std::string::npos);
    CHECK(!fs::exists(build.work / "shaders/stamp.txt"));
    // A successful translator may still have dropped the required shader.
    child = [&](const auto&, const RunOptions& run) {
        Put(run.cwd / "shaders/shader_cache.cpp", "\t{ 0x2, 0 },\n");
        Put(run.log, "Skipped 0000000000000001\nNo DXIL for 0000000000000002\n");
        return 0;
    };
    CHECK(Failed([&] { TranslateShaders(build); }).find("was not translated") != std::string::npos);
    CHECK(!fs::exists(build.work / "shaders/stamp.txt"));
    child = [&](const auto&, const RunOptions& run) {
        Put(run.cwd / "shaders/shader_cache.cpp", "\t{ 0x1, 0 },\n");
        Put(run.log, "Skipped 0000000000000002\nNo DXIL for 0000000000000001\n");
        return 0;
    };
    TranslateShaders(build);
    CHECK(fs::exists(build.work / "shaders/stamp.txt"));
    child = {};
    TranslateShaders(build); // cached install still verifies the retained shader
    Put(build.work / "ppc/shader_cache.cpp", "\t{ 0x2, 0 },\n");
    CHECK(Failed([&] { TranslateShaders(build); }).find("was not translated") != std::string::npos);
    fs::remove_all(runtime);
    fs::remove(build.work / "shaders/stamp.txt");
    child = [&](const auto&, const RunOptions& run) {
        Put(run.cwd / "shaders/shader_cache.cpp", "// no entries\n");
        return 0;
    };
    CHECK(Failed([&] { TranslateShaders(build); }).find("no translated shaders") != std::string::npos);
}

static void TestMovies(Build& build)
{
    fs::path runtime = build.work / "shaders/input/runtime";
    fs::path stamp = build.work / "movies/done.txt";
    Put(build.work / "ppc/shader_cache.cpp", "\t{ 0x99, 0 },\n");
    Put(build.work / "shaders/skipped.txt", "");
    Put(stamp, "1\n");
    child = [&](const auto&, const RunOptions& run) {
        Container(run.cwd / "dump/0000000000000001.ps");
        CHECK(!run.poll());
        return -2;
    };
    CHECK(Failed([&] { AddMovieShaders(build); }).find("1 of 2") != std::string::npos);
    CHECK(RuntimeShaders(runtime).size() == 1);
    CHECK(!fs::exists(stamp));
    // Resume keeps the old container; the poll target includes it, and a duplicate contributes nothing.
    SetEnv("ARKEYAN_PRESS", "test-previous");
    child = [&](const auto&, const RunOptions& run) {
        CHECK(GetEnv("ARKEYAN_PRESS").empty());
        Container(run.cwd / "dump/0000000000000001.ps");
        CHECK(!run.poll());
        Container(run.cwd / "dump/0000000000000002.vs");
        CHECK(run.poll());
        return -3;
    };
    CHECK(AddMovieShaders(build));
    CHECK(GetEnv("ARKEYAN_PRESS") == "test-previous");
    SetEnv("ARKEYAN_PRESS", "");
    CHECK(RuntimeShaders(runtime).size() == 2);
    CHECK(!fs::exists(stamp)); // capture alone cannot commit completion
    child = {};
    CHECK(!AddMovieShaders(build)); // complete capture retries the rebuild without another child
    Put(stamp, "2\n");
    CHECK(!AddMovieShaders(build));
    fs::remove(runtime / "0000000000000002.vs");
    child = [&](const auto&, const RunOptions&) {
        startError = 226;
        return -1;
    };
    std::string error = Failed([&] { AddMovieShaders(build); });
    CHECK(error.find("install incomplete") != std::string::npos);
    CHECK(error.find(Blocked("SyntheticRuntime")) != std::string::npos);
    CHECK(!fs::exists(stamp));
    build.game.movieShaders = 0;
    CHECK(Failed([&] { AddMovieShaders(build); }).find("install incomplete") != std::string::npos);
    build.game.movieShaders = 2;
    build.cross = true;
    CHECK(Failed([&] { AddMovieShaders(build); }).find("native kit") != std::string::npos);
    build.cross = false;
}

// The window and the presses count from the first file open (a 92 s start used to take the whole window).
static void TestMoviePassClock()
{
    using namespace std::chrono_literals;
    const auto launch = MoviePassClock::Clock::time_point{} + 1h;
    MoviePassClock clock("a:10,b:2:0.5,x", launch);
    CHECK(clock.Check(launch + 299s) == MoviePassClock::State::Starting);
    CHECK(clock.DuePresses(launch + 200s).empty());
    CHECK(clock.WindowSeconds(launch + 200s) == 0);
    clock.Feed("[thread] 21 resumed\n[file] op", launch + 91s);
    CHECK(!clock.Started());
    clock.Feed("en \\archives\\permanent_xenon.pak -> 0x00000000 at 92.235 s\n", launch + 92s);
    CHECK(clock.Started());
    CHECK(clock.StartSeconds() == 92);
    CHECK(clock.Check(launch + 200s) == MoviePassClock::State::Running);
    CHECK(clock.DuePresses(launch + 93s).empty());
    std::vector<std::string> due = clock.DuePresses(launch + 94s);
    CHECK(due.size() == 1 && due[0] == "b:0.5");
    CHECK(clock.DuePresses(launch + 95s).empty()); // each press once
    due = clock.DuePresses(launch + 120s);
    CHECK(due.size() == 1 && due[0] == "a");
    CHECK(clock.WindowSeconds(launch + 120s) == 28);
    CHECK(clock.Check(launch + 212s) == MoviePassClock::State::Running);
    CHECK(clock.Check(launch + 213s) == MoviePassClock::State::TimedOut);

    MoviePassClock silent("", launch);
    silent.Feed("[thread] 1 created\n[lzma] 4096 calls\n", launch + 10s);
    CHECK(!silent.Started());
    CHECK(silent.Check(launch + 301s) == MoviePassClock::State::NoStart);
}

// movie_short=warn: a short pass installs the game with a warning and no stamp; a game that never started still fails.
static void TestShortMovies(Build& build)
{
    fs::path runtime = build.work / "shaders/input/runtime";
    fs::path stamp = build.work / "movies/done.txt";
    fs::remove_all(runtime);
    Container(runtime / "0000000000000001.ps");
    CHECK(ReadGame("synthetic", { { "movie_short", "warn" } }).movieShortWarns);
    CHECK(!ReadGame("synthetic", { { "movie_short", "fail" } }).movieShortWarns);
    build.game.movieShortWarns = true;
    build.game.moviePress = "a:10,a:12";
    child = [&](const auto&, const RunOptions& run) {
        CHECK(GetEnv("ARKEYAN_PRESS").empty());
        CHECK(GetEnv("ARKEYAN_PRESS_FILE") == "presses.txt");
        CHECK(fs::exists(run.cwd / "presses.txt") && fs::file_size(run.cwd / "presses.txt") == 0);
        Put(run.log, "[file] open \\archives\\legal.pak -> 0x00000000 at 0.500 s\n");
        CHECK(!run.poll());
        return -2;
    };
    auto [rebuild, output] = Capture([&] { return int(AddMovieShaders(build)); });
    CHECK(!rebuild); // nothing new: the game already built stays
    CHECK(build.moviesShort);
    CHECK(
        output.find("@warn movies-incomplete the movie pass (timed out) produced no new shader") != std::string::npos);
    CHECK(output.find("the game started after 0 s") != std::string::npos);
    CHECK(output.find("@error") == std::string::npos);
    CHECK(!fs::exists(stamp));

    build.moviesShort = false;
    child = [&](const auto&, const RunOptions& run) {
        Container(run.cwd / "dump/0000000000000003.ps");
        Container(run.cwd / "dump/0000000000000002.vs");
        Container(run.cwd / "dump/0000000000000002.ps");
        return 0;
    };
    build.game.movieShaders = 5;
    std::tie(rebuild, output) = Capture([&] { return int(AddMovieShaders(build)); });
    CHECK(rebuild); // new shaders: translated and linked in
    CHECK(build.moviesShort);
    CHECK(output.find("collected 4 of 5 required run-time shaders") != std::string::npos);
    CHECK(RuntimeShaders(runtime).size() == 4);

    build.moviesShort = false;
    child = [&](const auto&, const RunOptions&) {
        startError = 225;
        return -1;
    };
    CHECK(Failed([&] { AddMovieShaders(build); }).find(Blocked("")) != std::string::npos);
    CHECK(!build.moviesShort);

    // Without the key, the same short pass is still the install's error.
    build.game.movieShortWarns = false;
    child = [&](const auto&, const RunOptions&) { return -2; };
    CHECK(Failed([&] { AddMovieShaders(build); }).find("(timed out) produced no new shader") != std::string::npos);
    child = [&](const auto&, const RunOptions&) { return -1073741795; };
    std::string error = Failed([&] { AddMovieShaders(build); });
    CHECK(error.find("instruction this processor does not have") != std::string::npos);
    CHECK(error.find("SSE4.2 and POPCNT") != std::string::npos);
    CHECK(error.find("retry the install") == std::string::npos);
    build.game.movieShortWarns = true;
    CHECK(Failed([&] { AddMovieShaders(build); }).find("SSE4.2 and POPCNT") != std::string::npos);
    build.game.movieShortWarns = false;
    build.game.movieShaders = 2;
    build.game.moviePress.clear();
    child = {};
}

static void TestMainFailure(Build& build)
{
    // Let main use cached synthetic disc inputs, then fake code translation and a blocked shader tool.
    fs::remove_all(build.work / "shaders/input/runtime");
    fs::remove(build.work / "shaders/stamp.txt");
    const std::string xex = ReadText(build.options.iso / "default.xex");
#ifdef _WIN32
    const std::string platform = "windows-x64";
#elif defined(__APPLE__)
    const std::string platform = "macos-arm64";
#else
    const std::string platform = "linux-x64";
#endif
    Put(build.options.kit / "kit.txt", "games=synthetic\nplatform=" + platform + "\nzig=0.17.0\n");
    Put(build.options.kit / "config/synthetic/game.txt",
        "runtime=SyntheticRuntime\nxex_sha256=" + Sha256Text(xex) + "\nmovie_shaders=2\ntoml=synthetic.toml\n");
    Put(build.options.kit / "config/synthetic/synthetic.toml", "synthetic config\n");
    Put(build.options.kit / "bin" / (std::string("XenonRecomp") + Exe), "synthetic translator\n");
    Put(build.options.kit / "share/ppc_context.h", "synthetic context\n");
    build.kit = ReadKeyValues(build.options.kit / "kit.txt");
    const std::string header = "synthetic header\n";
    Put(build.options.kit / "kit.txt", ReadText(build.options.kit / "kit.txt") + "ppc_config_sha256.synthetic=" +
                                           Sha256Text(header) + "\nppc_context_sha256=" + Sha256Text(header) + "\n");
    Put(build.work / "disc/default.xex", xex);
    Put(build.work / "disc/stamp.txt", DiscStamp(build));
    Put(build.work / "disc/shaders.txt", DiscShaderInventory(build.work / "shaders/input"));
    fs::path toolchain = build.options.out / "toolchain";
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    Put(toolchain / Compiler.compiler, "synthetic compiler\n");
#endif
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        if (args[0] == "xcrun")
        {
            Put(run.log, "synthetic SDK\n");
            return 0;
        }
        if (args.back() == "--version" || args.back() == "version")
        {
            Put(run.log, "synthetic compiler 1\n");
            return 0;
        }
        if (fs::path(args[0]).stem() == "XenonRecomp")
        {
            Put(run.cwd / "ppc/ppc_config.h", header);
            Put(run.cwd / "ppc/ppc_context.h", header);
            return 0;
        }
        CHECK(fs::path(args[0]).stem() == "XenosRecomp");
        startError = 225;
        return -1;
    };
    auto [status, output] =
        CaptureMain({ "Arkeyan-Builder", "--iso", Slashes(build.options.iso), "--out", Slashes(build.options.out),
            "--kit", Slashes(build.options.kit), "--toolchain", Slashes(toolchain), "--jobs", "2" });
    CHECK(status == 1);
    CHECK(output.find("@error XenosRecomp failed") != std::string::npos);
    CHECK(output.find(Blocked("XenosRecomp")) != std::string::npos);
    CHECK(output.find("@done") == std::string::npos);
    CHECK(!fs::exists(build.work / "movies/done.txt"));
}

// What a stopped Publish leaves, and a folder replaced whole.
static void TestPublishRecovery(const fs::path& root)
{
    Build build = Fixture(root);
    build.platform = "linux-x64";
    const fs::path stage = StageFolder(build), out = build.options.out;
    Put(stage / "fonts/a.ttf", "new font\n");
    Put(stage / "SyntheticRuntime", "new game\n");
    // Stopped between a folder's two renames: its complete copy goes in.
    Put(out / "fonts.new/a.ttf", "new font\n");
    Put(out / "fonts.old/a.ttf", "old font\n");
    // Stopped while copying: the previous file stays, the partial copy goes.
    Put(out / "SyntheticRuntime", "old game\n");
    Put(out / "SyntheticRuntime.new", "new ga");
    RecoverPublish(build);
    CHECK(ReadText(out / "fonts/a.ttf") == "new font\n" && ReadText(out / "SyntheticRuntime") == "old game\n");
    CHECK(
        !fs::exists(out / "fonts.new") && !fs::exists(out / "fonts.old") && !fs::exists(out / "SyntheticRuntime.new"));
    // Stopped before the copy began: nothing to do.
    Put(out / "fonts.old/a.ttf", "old font\n");
    fs::remove_all(out / "fonts");
    RecoverPublish(build);
    CHECK(ReadText(out / "fonts/a.ttf") == "old font\n" && !fs::exists(out / "fonts.old"));

    Put(out / "fonts/stale.ttf", "only in the previous game\n");
    build.exe = stage / "SyntheticRuntime";
    Publish(build);
    CHECK(build.exe == out / "SyntheticRuntime" && ReadText(out / "SyntheticRuntime") == "new game\n");
    CHECK(ReadText(out / "fonts/a.ttf") == "new font\n" && !fs::exists(out / "fonts/stale.ttf"));
    // Unchanged entries keep their file.
    const auto time = fs::last_write_time(out / "SyntheticRuntime");
    build.exe = stage / "SyntheticRuntime";
    Publish(build);
    CHECK(fs::last_write_time(out / "SyntheticRuntime") == time);
}

// kit_format=: a legacy kit, format 2 with every ABI id and a record, refused otherwise.
static void TestKitFormat()
{
    Build build;
    const std::string id(64, 'a');
    build.kit = { { "games", "one,two" } };
    CheckKitFormat(build);
    build.kit["layout_record"] = "1";
    CHECK(Failed([&] { CheckKitFormat(build); }).find("no kit_format") != std::string::npos);
    build.kit = { { "games", "one,two" }, { "kit_format", "3" }, { "layout_record", "1" } };
    CHECK(Failed([&] { CheckKitFormat(build); }).find("format (3)") != std::string::npos);
    build.kit["kit_format"] = "2";
    build.kit.erase("layout_record");
    CHECK(Failed([&] { CheckKitFormat(build); }).find("no layout_record") != std::string::npos);
    build.kit["layout_record"] = "1";
    CHECK(Failed([&] { CheckKitFormat(build); }).find("abi.context") != std::string::npos);
    build.kit["abi.context"] = id;
    build.kit["abi.policy.one"] = id;
    CHECK(Failed([&] { CheckKitFormat(build); }).find("abi.policy.two") != std::string::npos);
    build.kit["abi.policy.two"] = "A" + id.substr(1);
    CHECK(Failed([&] { CheckKitFormat(build); }).find("abi.policy.two") != std::string::npos);
    build.kit["abi.policy.two"] = id;
    CheckKitFormat(build);
    // The policy lines tools/abi/headers.py compares: PPC_CONFIG_ definitions only, whole, in order.
    CHECK(PolicyLines("#pragma once\n#define PPC_CONFIG_H_INCLUDED\n # define\tPPC_CONFIG_SKIP_LR 1\r\n"
                      "#define PPC_CONFIG_x\n#define PPC_CONFIGX\n#definePPC_CONFIG_A\n#define PPC_IMAGE_BASE 0x1ull\n"
                      "//#define PPC_CONFIG_B\n#define PPC_CONFIG_CR_AS_LOCAL") ==
          "#define PPC_CONFIG_H_INCLUDED\n # define\tPPC_CONFIG_SKIP_LR 1\n#define PPC_CONFIG_CR_AS_LOCAL\n");
}

// A format-2 kit's translation: checked against the ABI ids, stamped with the headers' own hashes (a legacy kit's
// stamp of the same translation stays up to date), refused when a header does not carry the kit's ABI.
static void TestAbiTranslation(Build& build)
{
    const std::string config = "#pragma once\n#define PPC_CONFIG_CTR_AS_LOCAL\n#define PPC_IMAGE_BASE 0x82000000ull\n";
    const std::string context = "synthetic public context\n";
    int translations = 0;
    std::string written = config;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        CHECK(fs::path(args[0]).stem() == "XenonRecomp");
        translations++;
        Put(run.cwd / "ppc/ppc_config.h", written);
        Put(run.cwd / "ppc/ppc_context.h", context);
        return 0;
    };
    fs::remove_all(build.work / "ppc");
    build.kit = { { "games", "synthetic" }, { "ppc_config_sha256.synthetic", Sha256Text(config) },
        { "ppc_context_sha256", Sha256Text(context) } };
    TranslateCode(build);
    CHECK(translations == 1);
    const std::string legacy = ReadText(build.work / "ppc/stamp.txt");

    build.kit = { { "games", "synthetic" }, { "kit_format", "2" }, { "layout_record", "1" },
        { "abi.context", Sha256Text(context) },
        { "abi.policy.synthetic", Sha256Text("#define PPC_CONFIG_CTR_AS_LOCAL\n") } };
    TranslateCode(build);
    CHECK(translations == 1);
    CHECK(ReadText(build.work / "ppc/stamp.txt") == legacy);

    // Another policy: retranslated, refused, nothing stamped.
    build.kit["abi.policy.synthetic"] = Sha256Text("#define PPC_CONFIG_SKIP_LR\n");
    CHECK(Failed([&] { TranslateCode(build); }).find("ppc_config.h differs") != std::string::npos);
    CHECK(translations == 2);
    build.kit["abi.policy.synthetic"] = Sha256Text("#define PPC_CONFIG_CTR_AS_LOCAL\n");
    build.kit["abi.context"] = Sha256Text("another context\n");
    CHECK(Failed([&] { TranslateCode(build); }).find("ppc_context.h differs") != std::string::npos);
    build.kit["abi.context"] = Sha256Text(context);
    // Other bounds, the same policy: accepted here (the record step checks the bounds), a new stamp.
    written = "#pragma once\n#define PPC_CONFIG_CTR_AS_LOCAL\n#define PPC_IMAGE_BASE 0x83000000ull\n";
    fs::remove(build.work / "ppc/stamp.txt");
    TranslateCode(build);
    CHECK(translations == 4);
    CHECK(ReadText(build.work / "ppc/ppc_config.h") == written);
    CHECK(ReadText(build.work / "ppc/stamp.txt") != legacy);
    TranslateCode(build);
    CHECK(translations == 4);
    child = {};
}

static void TestExecutableResources(Build& build)
{
    build.vars["CXX"] = Slashes(build.options.kit / "compiler/bin/clang++");
    build.kit["game_version." + build.game.id] = "1.2.3";
    // Cache invented icon files so this check reads no disc artwork and only exercises resource compilation.
    for (const char* extension : { "png", "ico", "icns" })
        Put(build.options.out / (std::string("game_icon.") + extension), "synthetic icon\n");
    Put(build.work / "icon/game_icon.key", DiscStamp(build) + "recipe=2\n");
    fs::path object = build.work / "icon/game_icon.o";
    Put(object, "old resource\n");
    int calls = 0;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        CHECK(fs::path(args[0]).stem().string().find("windres") != std::string::npos);
        ++calls;
        if (calls == 1)
        {
            Put(run.cwd / "game_icon.o", "partial resource\n");
            return 1;
        }
        if (calls == 3)
            Put(run.cwd / "game_icon.o", "complete resource\n");
        return 0;
    };
    CHECK(Failed([&] { ExecutableResources(build); }).find("executable resources") != std::string::npos);
    CHECK(!fs::exists(object));
    // Success without producing an object is also an error; neither failure may become a cached success.
    CHECK(Failed([&] { ExecutableResources(build); }).find("executable resources") != std::string::npos);
    CHECK(!fs::exists(object));
    CHECK(ExecutableResources(build) == "icon/game_icon.o");
    CHECK(ExecutableResources(build) == "icon/game_icon.o");
    CHECK(calls == 3);
}

// An invented executable: data, code, a data gap, code. Code bounds: the envelope of the two code sections.
static GuestLayout InventedLayout()
{
    const GuestSection sections[] = { { 0x82000000, 0x10000, false }, { 0x82010000, 0x40000, true },
        { 0x82050000, 0x10000, false }, { 0x82060000, 0xB0000, true } };
    return ParsedGuestLayout(0x82000000, 0x200000, sections);
}

static std::string GeneratedConfig(const GuestLayout& layout)
{
    char text[256];
    snprintf(text, sizeof(text),
        "#pragma once\n#define PPC_CONFIG_SKIP_LR\n\n#define PPC_IMAGE_BASE 0x%Xull\n#define PPC_IMAGE_SIZE 0x%Xull\n"
        "#define PPC_CODE_BASE 0x%Xull\n#define PPC_CODE_SIZE 0x%Xull\n\n",
        layout.imageBase, layout.imageSize, layout.codeBase, layout.codeSize);
    return text;
}

// The record the builder writes, compiled and linked by the real compiler with the runtime's checks: accepted for its
// image, refused for another image of the same layout; no record or two records do not link.
static void CompileLayoutRecord(const Build& build, const std::string& imageSha256)
{
    std::string compiler = GetEnv("ARKEYAN_ACCENTS_COMPILER");
    if (compiler.empty())
        compiler = ARKEYAN_ACCENTS_COMPILER;
    if (compiler.empty())
    {
        printf("layout record: compiler execution unverified (cross build; set ARKEYAN_ACCENTS_COMPILER)\n");
        return;
    }
    fs::path dir = build.work / "layout";
    const GuestLayout layout = InventedLayout();
    Put(dir / "check.cpp",
        "#include \"guest_layout.h\"\n#include <cstdio>\n#include <cstdlib>\n"
        "int main(int, char** argv)\n{\n"
        "    const GuestLayout parsed{ uint32_t(strtoul(argv[1], 0, 16)), uint32_t(strtoul(argv[2], 0, 16)),\n"
        "        uint32_t(strtoul(argv[3], 0, 16)), uint32_t(strtoul(argv[4], 0, 16)) };\n"
        "    std::string problem = CheckGuestLayout(g_guestLayoutRecord, parsed, argv[5]);\n"
        "    fprintf(stderr, \"%s\\n\", problem.c_str());\n    return problem.empty() ? 0 : 1;\n}\n");
    RunOptions run;
    run.cwd = dir;
    run.log = dir / "compiler.log";
    auto compile = [&](std::vector<std::string> args) {
        args.insert(args.begin(), { compiler, "-std=c++20" });
#ifdef _WIN32
        args.push_back("-static");
#endif
        return Run(args, run);
    };
    const std::string runtime = ARKEYAN_RUNTIME_DIR "/guest_layout.cpp";
    const std::string program = Slashes(dir / "check.exe");
    CHECK(compile({ "-c", "guest_layout_record.cpp", "-o", "record.o" }) == 0);
    fs::copy_file(dir / "record.o", dir / "record2.o", fs::copy_options::overwrite_existing);
    CHECK(compile({ "check.cpp", runtime, "record.o", "-o", program }) == 0);
    char bounds[4][16];
    snprintf(bounds[0], 16, "%X", layout.imageBase);
    snprintf(bounds[1], 16, "%X", layout.imageSize);
    snprintf(bounds[2], 16, "%X", layout.codeBase);
    snprintf(bounds[3], 16, "%X", layout.codeSize);
    CHECK(Run({ program, bounds[0], bounds[1], bounds[2], bounds[3], imageSha256 }, run) == 0);
    CHECK(Run({ program, bounds[0], bounds[1], bounds[2], bounds[3], std::string(64, 'e') }, run) == 1);
    CHECK(ReadText(run.log).find("another executable") != std::string::npos);
    snprintf(bounds[3], 16, "%X", layout.codeSize - 0x10000);
    CHECK(Run({ program, bounds[0], bounds[1], bounds[2], bounds[3], imageSha256 }, run) == 1);
    fs::remove(program);
    CHECK(compile({ "check.cpp", runtime, "-o", program }) != 0); // no record
    CHECK(compile({ "check.cpp", runtime, "record.o", "record2.o", "-o", program }) != 0); // two records
    for (const char* name : { "check.cpp", "check.exe", "record.o", "record2.o", "compiler.log" })
        fs::remove(dir / name);
}

// A kit with layout_record=: the record checked and written, compiled with its own key, linked exactly once; a
// cancelled compile or a failed link keeps the previous game; an old kit links none.
static void TestLayoutRecord(Build& build)
{
    const GuestLayout layout = InventedLayout();
    const std::string sha = Sha256Text("invented image");
    build.platform = "linux-x64";
    build.options.jobs = 2;
    build.exe = build.options.out / "SyntheticRuntime";
    build.vars["KIT"] = Slashes(build.options.kit);
    build.vars["CXX"] = "zig"; // "zig c++": arguments on the command line, no response file to parse here
    build.kit = { { "games", "synthetic" }, { "platform", "linux-x64" }, { "kit_format", "2" },
        { "layout_record", "1" } };
    Put(build.options.kit / "share/guest_layout.h", ReadText(ARKEYAN_RUNTIME_DIR "/guest_layout.h"));
    Put(build.options.kit / "commands/synthetic/compile.args", "${CXX}\nc++\n-c\n${SRC}\n-o\n${OBJ}\n");
    Put(build.options.kit / "commands/synthetic/link.args",
        "${CXX}\nc++\n-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/synthetic/runtime/loader.cpp.o\n");
    Put(build.options.kit / "lib/synthetic/runtime/loader.cpp.o", "invented runtime object\n");
    Put(build.options.kit / "include/indirect_call_guard.h", "// invented\n");
    fs::remove_all(build.work / "ppc");
    Put(build.work / "ppc/ppc_recomp.0.cpp", "// invented translation\n");
    fs::path config = build.work / "ppc/ppc_config.h";

    // The generated bounds must be the executable's, and fit guest memory; the image hash is required.
    Put(config, "#pragma once\n");
    CHECK(Failed([&] { WriteLayoutRecord(build, layout, sha); }).find("no code layout") != std::string::npos);
    Put(config, GeneratedConfig(layout) + "#define PPC_CODE_SIZE 0x10ull\n");
    CHECK(Failed([&] { WriteLayoutRecord(build, layout, sha); }).find("no code layout") != std::string::npos);
    GuestLayout other = layout;
    other.codeSize -= 0x10000;
    Put(config, GeneratedConfig(other));
    CHECK(Failed([&] { WriteLayoutRecord(build, layout, sha); }).find("does not match") != std::string::npos);
    GuestLayout low = layout;
    low.imageBase = 0x70000000;
    low.codeBase = 0x70010000;
    Put(config, GeneratedConfig(low));
    CHECK(Failed([&] { WriteLayoutRecord(build, low, sha); }).find("cannot be used") != std::string::npos);
    Put(config, GeneratedConfig(layout));
    CHECK(Failed([&] { WriteLayoutRecord(build, layout, ""); }).find("SHA-256") != std::string::npos);
    CHECK(!fs::exists(build.work / "layout/guest_layout_record.cpp"));
    CHECK(Failed([&] { Compile(build); }).find("no code layout record") != std::string::npos);
    WriteLayoutRecord(build, layout, sha);
    fs::path source = build.work / "layout/guest_layout_record.cpp";
    CHECK(ReadText(source).find("\"" + sha + "\"") != std::string::npos);
    CHECK(ReadText(source).find("#include \"guest_layout.h\"") != std::string::npos);
    CompileLayoutRecord(build, sha);

    // The step itself: another record version or no header refused; an unreadable executable refused, nothing
    // stamped; the stamp makes a rerun cheap.
    build.kit["layout_record"] = "2";
    CHECK(Failed([&] { LayoutRecord(build); }).find("version 2") != std::string::npos);
    build.kit["layout_record"] = "1";
    CHECK(Failed([&] { LayoutRecord(build); }).find("cannot read the disc's executable") != std::string::npos);
    CHECK(!fs::exists(build.work / "layout/stamp.txt"));
    Put(build.work / "layout/stamp.txt", DiscStamp(build) + "config=" + Sha256File(config) + "\nheader=" +
                                             Sha256File(build.options.kit / "share/guest_layout.h") + "\nrecord=1\n");
    LayoutRecord(build);
    fs::rename(build.options.kit / "share/guest_layout.h", build.options.kit / "share/guest_layout.h.away");
    CHECK(Failed([&] { LayoutRecord(build); }).find("no share/guest_layout.h") != std::string::npos);
    fs::rename(build.options.kit / "share/guest_layout.h.away", build.options.kit / "share/guest_layout.h");

    // Compile: the record with the game code's recipe; a cancelled compile leaves no object and no key.
    std::vector<std::string> compiled;
    std::mutex compiledMutex; // Compile runs the child calls on several threads
    int result = 0;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        {
            std::lock_guard<std::mutex> lock(compiledMutex);
            CHECK(args.size() == 6 && args[1] == "c++" && args[4] == "-o");
            compiled.push_back(args[3]);
        }
        if (result == 0)
            Put(run.cwd / args[5], "invented object\n");
        return result;
    };
    Compile(build);
    std::sort(compiled.begin(), compiled.end());
    CHECK((compiled == std::vector<std::string>{ "layout/guest_layout_record.cpp", "ppc/ppc_recomp.0.cpp" }));
    child = {};
    Compile(build); // up to date
    Put(build.work / "layout/guest_layout.h", ReadText(build.work / "layout/guest_layout.h") + "// changed\n");
    compiled.clear();
    result = -3;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        {
            std::lock_guard<std::mutex> lock(compiledMutex);
            compiled.push_back(args[3]);
        }
        Put(run.cwd / args[5], "partial object\n");
        fs::remove(run.cwd / args[5]);
        return result;
    };
    CHECK(Failed([&] { Compile(build); }).find("guest_layout_record.cpp failed") != std::string::npos);
    CHECK((compiled == std::vector<std::string>{ "layout/guest_layout_record.cpp" }));
    CHECK(!fs::exists(build.work / "obj/guest_layout_record.o") &&
          !fs::exists(build.work / "obj/guest_layout_record.key"));
    CHECK(fs::exists(build.work / "obj/ppc_recomp.0.o"));
    result = 0;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        {
            std::lock_guard<std::mutex> lock(compiledMutex);
            compiled.push_back(args[3]);
        }
        Put(run.cwd / args[5], "invented object\n");
        return 0;
    };
    Compile(build);
    CHECK(compiled.size() == 2 && compiled[1] == "layout/guest_layout_record.cpp");
    CHECK((ObjectList(build) == std::vector<std::string>{ "obj/guest_layout_record.o", "obj/ppc_recomp.0.o" }));

    // Link: the record exactly once; a failed or cancelled link keeps the previous game and its next run relinks.
    for (const char* extension : { "png", "ico", "icns" })
        Put(build.options.out / (std::string("game_icon.") + extension), "synthetic icon\n");
    Put(build.work / "icon/game_icon.key", DiscStamp(build) + "recipe=2\n");
    Put(build.options.kit / "res/THIRD_PARTY_NOTICES.md", "invented notices\n");
    Put(build.options.kit / "res/fonts/invented.ttf", "invented font\n");
    const fs::path published = build.options.out / "SyntheticRuntime";
    Put(published, "previous game\n");
    Put(build.work / "link.key", "previous key\n");
    for (int failure : { 1, -3 })
    {
        child = [&](const std::vector<std::string>& args, const RunOptions&) {
            CHECK(std::count(args.begin(), args.end(), "obj/guest_layout_record.o") == 1);
            return failure;
        };
        CHECK(Failed([&] { Link(build); }).find("linking failed") != std::string::npos);
        CHECK(ReadText(published) == "previous game\n");
        CHECK(!fs::exists(build.work / "link.key"));
    }
    child = [&](const std::vector<std::string>&, const RunOptions&) {
        Put(build.exe, "new game\n");
        return 0;
    };
    Link(build);
    // Linked but not published: an install stopped before its end (an update above all) leaves the previous game.
    CHECK(ReadText(build.exe) == "new game\n" && fs::exists(build.work / "link.key"));
    CHECK(ReadText(published) == "previous game\n" && !fs::exists(build.options.out / "fonts"));
    Publish(build);
    CHECK(build.exe == published && ReadText(published) == "new game\n");
    CHECK(ReadText(build.options.out / "fonts/invented.ttf") == "invented font\n");
    CHECK(ReadText(build.options.out / "THIRD_PARTY_NOTICES.md") == "invented notices\n");
    CHECK(!fs::exists(WithSuffix(published, ".new")) && !fs::exists(build.options.out / "fonts.old"));
    child = {};
    Link(build); // up to date
    Put(build.options.kit / "commands/synthetic/link.args",
        ReadText(build.options.kit / "commands/synthetic/link.args") +
            "${KIT}/lib/synthetic/runtime/guest_layout_record.cpp.o\n");
    CHECK(Failed([&] { Link(build); }).find("2 code layout records, not 1") != std::string::npos);
    CHECK(ReadText(build.exe) == "new game\n");

    // An old kit: no step, no record compiled or linked; a kit record object in its link is refused too.
    build.kit.erase("layout_record");
    build.kit.erase("kit_format");
    CHECK((ObjectList(build) == std::vector<std::string>{ "obj/ppc_recomp.0.o" }));
    CHECK(Failed([&] { Link(build); }).find("1 code layout records, not 0") != std::string::npos);
    Put(build.options.kit / "commands/synthetic/link.args",
        "${CXX}\nc++\n-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/synthetic/runtime/loader.cpp.o\n");
    LayoutRecord(build); // nothing to do: child = {} would throw on any request
    child = [&](const std::vector<std::string>& args, const RunOptions&) {
        CHECK(std::count(args.begin(), args.end(), "obj/guest_layout_record.o") == 0);
        Put(build.exe, "old kit game\n");
        return 0;
    };
    Compile(build); // the ppc object is still fresh: no compile
    Link(build);
    CHECK(ReadText(build.exe) == "old kit game\n");
    child = {};
}

static void TestWiiTranslation(const fs::path& root)
{
    Build build = Fixture(root);
    build.game =
        ReadGame("synthetic", { { "platform", "wii" }, { "toml", "Synthetic.toml" }, { "wii_elf", "files/source.elf" },
                                  { "wii_rso", "files/module.rso" }, { "wii_module", "81800000" },
                                  { "wii_exports", "80010100" }, { "wii_export_count", "1" } });
    const auto fixture = rso_fixture::Synthetic();
    PrepareWiiDisc(build.game, build.work, DiscStamp(build),
        [&](const std::string& path) { return path == build.game.wii.elf ? fixture.elf : fixture.rso; });
    const fs::path config = GameDir(build, "config") / build.game.toml;
    Put(GameDir(build, "config") / "game.txt", "platform=wii\n");
    build.kit = { { "games", "synthetic" }, { "kit_format", "2" }, { "layout_record", "1" },
        { "abi.context", std::string(64, 'a') } };
    CheckKitFormat(build);
    Put(config, "[main]\nfile_path = '../input/linked.elf'\nout_directory_path = '../ppc'\n");
    Put(build.options.kit / "bin" / (std::string("XenonRecomp") + Exe), "synthetic code translator\n");
    Put(build.options.kit / "share/ppc_context.h", "synthetic context\n");
    fs::remove_all(build.work / "shaders");
    size_t calls = 0;
    bool broken = false;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        ++calls;
        CHECK(args.size() == 3 && fs::path(args[0]).stem() == "XenonRecomp");
        CHECK(args[1] == "config/Synthetic.toml" && args[2] == "ppc_context.h");
        CHECK(ReadText(run.cwd / "input/linked.elf") == ReadText(build.work / "disc/main.elf"));
        CHECK(ReadText(run.cwd / "ppc_context.h") == "synthetic context\n");
        fs::remove_all(run.cwd / "ppc");
        Put(run.cwd / "ppc/ppc_config.h", "synthetic policy\n");
        if (broken)
            return 1;
        Put(run.cwd / "ppc/ppc_context.h", "synthetic context\n");
        Put(run.cwd / "ppc/ppc_recomp.0.cpp", "synthetic translation\n");
        return 0;
    };
    const auto translated = [&] {
        TranslateWii(build);
        CHECK(!fs::exists(build.work / "shaders"));
        CHECK(!fs::exists(build.work / "obj"));
        CHECK(!fs::exists(build.exe));
    };
    translated();
    CHECK(calls == 1 && fs::is_regular_file(build.work / "ppc/stamp.txt"));
    CHECK(ReadText(build.work / "ppc/ppc_module_link.h") == ReadText(build.work / "disc/ppc_module_link.h"));
    translated();
    CHECK(calls == 1);
    fs::remove(build.work / "ppc/ppc_module_link.h");
    translated();
    CHECK(calls == 2);
    fs::remove(build.work / "ppc/ppc_config.h");
    translated();
    CHECK(calls == 3);
    Put(config, ReadText(config) + "paired_singles = true\n");
    translated();
    CHECK(calls == 4);
    Put(build.options.kit / "bin" / (std::string("XenonRecomp") + Exe), "changed translator\n");
    broken = true;
    CHECK(Failed([&] { TranslateWii(build); }).find("XenonRecomp failed") != std::string::npos);
    CHECK(!fs::exists(build.work / "ppc/stamp.txt"));
    broken = false;
    translated();
    CHECK(calls == 6);
    fs::remove(build.work / "ppc/ppc_recomp.0.cpp");
    translated();
    CHECK(calls == 7);
    child = {};
}

static void TestAndroidTranslation(const fs::path& root)
{
    Build build = Fixture(root);
    const std::string apk = MakeZip({ { "lib/game.so", "synthetic library" } }), obb = "synthetic data";
    const std::map<std::string, std::string> recipe{ { "platform", "android" }, { "apk_sha256", Sha256Text(apk) },
        { "obb", "synthetic.obb" }, { "obb_sha256", Sha256Text(obb) }, { "apk_library", "lib/game.so" } };
    std::string text;
    for (const auto& [key, value] : recipe)
        text.append(key).append("=").append(value).append("\n");
    Put(GameDir(build, "config") / "game.txt", text);
    build.kit = { { "games", "synthetic" }, { "kit_format", "2" }, { "layout_record", "1" },
        { "abi.context", std::string(64, 'a') } };
    CheckKitFormat(build); // without an abi.policy
    build.options.iso = root / "game.xapk";
    Put(build.options.iso, MakeZip({ { "game.apk", "modified" }, { "synthetic.obb", obb } }));
    CHECK(Failed([&] { IdentifyGame(build); }).find("must be the original one") != std::string::npos);
    Put(build.options.iso, MakeZip({ { "game.apk", apk }, { "synthetic.obb", obb } }));
    build.game = {};
    IdentifyGame(build);
    CHECK(build.game.id == "synthetic" && !LayoutRecordKit(build));

    const fs::path translator = build.options.kit / "bin" / (std::string("ArkeyanArmRecomp") + Exe);
    Put(translator, "synthetic translator\n");
    size_t calls = 0;
    bool broken = false;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        ++calls;
        CHECK(args.size() == 4 && fs::path(args[0]).stem() == "ArkeyanArmRecomp");
        CHECK(ReadText(run.cwd / args[1]) == "synthetic library" && args[2] == "ppc" && args[3] == "10000000");
        CHECK(fs::is_empty(run.cwd / "ppc"));
        Put(run.cwd / "ppc/arm_func_mapping.cpp", "synthetic mapping\n");
        Put(run.cwd / "ppc/image.bin", "synthetic image " + std::to_string(calls));
        return broken ? 1 : 0;
    };
    const fs::path image = build.work / "stage/game-image.bin";
    TranslateAndroid(build);
    CHECK(calls == 1 && ReadText(image) == "synthetic image 1");
    CHECK(ReadText(build.options.out / "game-files/synthetic.obb") == obb);
    fs::remove(image);
    TranslateAndroid(build);
    CHECK(calls == 1 && ReadText(image) == "synthetic image 1");
    fs::remove(build.work / "ppc/arm_func_mapping.cpp");
    TranslateAndroid(build);
    CHECK(calls == 2 && ReadText(image) == "synthetic image 2");
    Put(translator, "changed translator\n");
    broken = true;
    CHECK(Failed([&] { TranslateAndroid(build); }).find("ArkeyanArmRecomp failed") != std::string::npos);
    broken = false;
    TranslateAndroid(build);
    CHECK(calls == 4);
    child = {};
}
static void TestCtrTranslation(const fs::path& root)
{
    Build build = Fixture(root);
    build.kit = { { "games", "synthetic" } };
    Put(GameDir(build, "config") / "game.txt",
        "platform=3ds\nctr_products=CTR-P-TEST\ncode_sha256=" + Sha256Text(MakeCtrCode()) + "\n");
    build.options.iso = root / "game.3ds";
    Put(build.options.iso, MakeCtrDump());
    IdentifyGame(build);
    CHECK(build.game.platform == "3ds" && !LayoutRecordKit(build));
    const fs::path translator = build.options.kit / "bin" / (std::string("ArkeyanArmRecomp") + Exe);
    Put(translator, "translator");
    size_t calls = 0;
    bool broken = false;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        ++calls;
        CHECK(args.size() == 5 && args[1] == "--3ds" && args[2] == "disc/code.bin" && args[3] == "disc/exheader.bin" &&
              args[4] == "ppc");
        CHECK(ReadText(run.cwd / args[2]) == MakeCtrCode() && ReadText(run.cwd / args[3]).size() == 0x400);
        Put(run.cwd / "ppc/arm_func_mapping.cpp", "mapping");
        return broken ? 1 : 0;
    };
    TranslateCtr(build);
    // The game reads the player's file in place.
    CHECK(calls == 1 && !fs::exists(GameFiles(build)) && ReadText(build.options.iso) == MakeCtrDump());
    TranslateCtr(build);
    CHECK(calls == 1);
    fs::remove(build.work / "ppc/arm_func_mapping.cpp");
    TranslateCtr(build);
    CHECK(calls == 2);
    Put(translator, "changed");
    broken = true;
    CHECK(Failed([&] { TranslateCtr(build); }).find("ArkeyanArmRecomp failed") != std::string::npos);
    broken = false;
    TranslateCtr(build);
    CHECK(calls == 4 && GameIcon(build).png.empty());
    // Another region of the game is built too, another game is not, an encrypted file says so.
    Put(build.options.iso, MakeCtrDump("CTR-P-TESE"));
    IdentifyGame(build);
    CHECK(build.game.id == "synthetic");
    Put(build.options.iso, MakeCtrDump("CTR-P-NONE"));
    CHECK(Failed([&] { IdentifyGame(build); }).find("not supported by this kit") != std::string::npos);
    Put(build.options.iso, MakeCtrDump("CTR-P-TEST", true));
    CHECK(Failed([&] { IdentifyGame(build); }).find("is encrypted") != std::string::npos);
    child = {};
}

// A Wii U game's folders, with and without its update: the player adds it, then takes it away. Each run is a new install
// over the same folder; the update's executable gives less code, so the base's extra file must not be linked with it.
static void TestWiiU(const fs::path& root)
{
    const fs::path base = root / "Game", update = root / "Update", other = root / "Other", kit = root / "kit";
    const auto title = [](const fs::path& folder, const std::string& id, const std::string& version) {
        Put(folder / "code/app.xml", "<app><title_id type=\"hexBinary\" length=\"8\">" + id +
                                         "</title_id><title_version type=\"hexBinary\" length=\"2\">" + version +
                                         "</title_version></app>");
        Put(folder / "code/game.rpx", "executable " + version);
        Put(folder / "content/archives/shaders.pak", "shaders " + version);
    };
    title(base, "0005000012345600", "0001");
    title(update, "0005000E12345600", "0061");
    fs::remove_all(update / "content/archives/shaders.pak");
    Put(update / "content/archives/update.pak", "patches");
    title(other, "0005000E12345700", "0061");
    Put(kit / "config/synthetic/game.txt",
        "name=Synthetic\nruntime=SyntheticRuntime\nplatform=wiiu\nwiiu_titles=0005000012345600\n"
        "wiiu_product=BXY\n"
        "wiiu_rpx=code/game.rpx\nwiiu_rpx_sha256=" +
            Sha256Text("executable 0001") + "," + Sha256Text("executable 0061") +
            "\nwiiu_shaders=content/archives/shaders.pak,content/archives/update.pak\nreleases=1.0;Update 97\n");
    Put(kit / "config/synthetic/hooks.txt", "invented_name\n");
    Put(kit / "share/ppc_context.h", "synthetic context\n");
    Put(kit / "share/shader_common.h", "synthetic common\n");
    for (const char* program : { "XenonRecomp", "ArkeyanLatteRecomp" })
        Put(kit / "bin" / (std::string(program) + Exe), "synthetic program\n");
    Put(kit / "commands/synthetic/compile.args", "${CXX}\nc++\n-c\n${SRC}\n-o\n${OBJ}\n");
    Put(kit / "commands/synthetic/shader_cache.args", "${CXX}\nc++\n-c\n${SRC}\n-o\n${OBJ}\n");
    Put(kit / "commands/synthetic/link.args", "${CXX}\nc++\n-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/synthetic/main.cpp.o\n");
    Put(kit / "lib/synthetic/main.cpp.o", "synthetic runtime\n");
    Put(kit / "include/x.h", "synthetic\n");
    Put(kit / "res/THIRD_PARTY_NOTICES.md", "synthetic notices\n");
    Put(kit / "res/fonts/synthetic.ttf", "synthetic font\n");

    size_t links = 0, translations = 0, shaders = 0, compiles = 0;
    std::vector<std::string> lacks;
    g_wiiuLinker = [&](const std::vector<uint8_t>& rpx, const std::string& hooks, wiiu::loader::Translation& out,
                       std::string&) {
        ++links;
        CHECK(hooks == "invented_name\n");
        out.elf = rpx;
        out.missing = lacks;
        out.files = { { WiiUConfig, "config" }, { "switches.toml", "" },
            { WiiUGlue, "glue of " + std::string(rpx.begin(), rpx.end()) } };
        return true;
    };
    const auto text = [](const fs::path& file) { return ReadText(file); };
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        const std::string program = fs::path(args[0]).stem().string();
        if (program == "XenonRecomp")
        {
            ++translations;
            CHECK(args.size() == 3 && args[1] == WiiUConfig && text(run.cwd / args[2]) == "synthetic context\n");
            const std::string elf = text(run.cwd / WiiUElf);
            Put(run.cwd / "ppc_config.h", "config of " + elf);
            Put(run.cwd / "ppc_context.h", "synthetic context\n");
            Put(run.cwd / "ppc_recomp.0.cpp", "the same code\n");
            if (elf == "executable 0001")
                Put(run.cwd / "ppc_recomp.1.cpp", "code of the base alone\n");
        }
        else if (program == "ArkeyanLatteRecomp")
        {
            ++shaders;
            CHECK(args.size() == (links % 2 == 0 ? 8u : 7u)); // the update's archive too
            CHECK(text(args[1]).starts_with("executable ") && text(args[2]) == "shaders 0001" &&
                  (args.size() == 7 || text(args[3]) == "patches"));
            Put(run.cwd / args[args.size() - 4],
                "\t{ 0x0000000000000001, 0 },\n// " + std::to_string(args.size()) + "\n");
        }
        else if (program.find("windres") != std::string::npos)
            Put(run.cwd / "game_icon.o", "synthetic resource\n");
        else if (args[2] == "-c")
        {
            ++compiles;
            Put(run.cwd / args[5], "object of " + text(run.cwd / args[3]));
        }
        else
        {
            std::string program_text;
            for (size_t i = 4; i < args.size() && args[i].rfind("obj/", 0) == 0; i++)
                program_text += text(run.cwd / args[i]);
            Put(args[3], program_text);
        }
        return 0;
    };
    const auto identify = [&](const fs::path& folder, const fs::path& its) {
        Build build;
        build.options.iso = folder;
        build.options.update = its;
        build.options.kit = kit;
        build.options.out = root / "output";
        build.options.jobs = 1;
        build.options.jobsGiven = true;
        build.work = WorkFolder(build.options.out);
        build.platform = "windows-x64";
        build.kit = { { "games", "synthetic" }, { "version", "1" }, { "build", "a" } };
        build.vars = { { "CXX", "fake-compiler" }, { "KIT", Slashes(kit) }, { "PPC", "ppc" } };
        fs::create_directories(build.work / "logs");
        IdentifyGame(build);
        return build;
    };
    const auto install = [&](const fs::path& its) {
        Build build = identify(base, its);
        TranslateWiiU(build);
        Compile(build);
        Link(build);
        Publish(build);
        return text(build.exe);
    };
    const std::string first = install({});
    CHECK(first.find("code of the base alone") != std::string::npos &&
          first.find("glue of executable 0001") != std::string::npos);
    CHECK(links == 1 && translations == 1 && shaders == 1);
    size_t before = compiles;
    CHECK(install({}) == first && links == 1 && translations == 1 && shaders == 1 && compiles == before);
    // The update added: its executable, both shader archives, nothing of the base's translation left.
    const std::string second = install(update);
    CHECK(second.find("code of the base alone") == std::string::npos &&
          second.find("glue of executable 0061") != std::string::npos);
    CHECK(second.find("// 8") != std::string::npos); // the shader cache of both archives
    CHECK(links == 2 && translations == 2 && shaders == 2 &&
          !fs::exists(root / "output/arkeyan-work/ppc/ppc_recomp.1.cpp"));
    before = compiles;
    CHECK(install(update) == second && links == 2 && compiles == before);
    // The update removed: the first game again.
    CHECK(install({}) == first && links == 3 && translations == 3 && shaders == 3);
    // The player's folders are only read.
    CHECK(text(base / "code/game.rpx") == "executable 0001" && text(update / "code/game.rpx") == "executable 0061");

    CHECK(Failed([&] { identify(base, other); }).find("another game or another region") != std::string::npos);
    CHECK(Failed([&] { identify(update, {}); }).find("base game") != std::string::npos);
    CHECK(Failed([&] { identify(base, base); }).find("is not a Wii U update") != std::string::npos);
    CHECK(Failed([&] { identify(root / "kit", {}); }).find("Wii U") != std::string::npos);
    // A version nobody tried: built when it has every function the port needs, refused before anything else is done. The
    // versions the port was made with are never refused for one.
    Put(update / "code/game.rpx", "executable of a later update");
    lacks = { "invented_name" };
    before = translations;
    CHECK(Failed([&] { install(update); }).find("not supported yet") != std::string::npos && translations == before);
    CHECK(install({}) == first);
    lacks.clear();
    CHECK(install({}) == first && install(update).find("glue of executable of a later update") != std::string::npos);
    // Another region: its own title ID, the game's product code.
    const fs::path region = root / "region";
    title(region, "0005000012345E00", "0001");
    CHECK(Failed([&] { identify(region, {}); }).find("title ID 0005000012345E00") != std::string::npos);
    Put(region / "meta/meta.xml", "<menu><product_code type=\"string\" length=\"32\">WUP-P-BXYE</product_code></menu>");
    CHECK(identify(region, {}).game.id == "synthetic" && identify(region, {}).wiiuTried);
    Put(region / "code/game.rpx", "executable of another region");
    CHECK(!identify(region, {}).wiiuTried);
    // An Xbox game takes no update.
    Put(root / "disc.iso", "synthetic");
    CHECK(Failed([&] { identify(root / "disc.iso", update); }).find("--update") != std::string::npos);
    g_wiiuLinker = LinkWiiUExecutable;
    child = {};
}

static void TestWiiCompileLink(const fs::path& root)
{
    for (const std::string platform : { "windows-x64", "macos-arm64", "linux-x64" })
    {
        Build build = Fixture(root / platform);
        build.game = ReadGame("racing", { { "platform", "wii" }, { "runtime", "Synthetic Racing" } });
        build.platform = platform;
        build.macos = platform == "macos-arm64";
        build.options.jobs = 1;
        build.options.jobsGiven = true;
        build.kit = { { "kit_format", "2" }, { "layout_record", "1" } };
        build.vars = { { "CXX", "fake-compiler" }, { "KIT", Slashes(build.options.kit) }, { "PPC", "ppc" } };
        fs::remove_all(build.work / "shaders");
        Put(build.work / "ppc/ppc_recomp.0.cpp", "synthetic translation\n");
        Put(build.work / "ppc/ppc_func_mapping.cpp", "synthetic mapping\n");
        Put(build.work / "ppc/ppc_config.h", "synthetic config\n");
        Put(build.work / "ppc/ppc_module_link.h", "synthetic module hash\n");
        Put(build.options.kit / "include/wii/gather_pipe.h", "synthetic gather\n");
        Put(GameDir(build, "commands") / "compile.args",
            "${CXX}\nc++\n-isystem\n${PPC}\n-include\n${KIT}/include/wii/gather_pipe.h\n-c\n${SRC}\n-o\n${OBJ}\n");
        Put(GameDir(build, "commands") / "link.args",
            "${CXX}\nc++\n-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/racing/runtime/main.cpp.o\n");
        Put(build.options.kit / "lib/racing/runtime/main.cpp.o", "synthetic runtime\n");
        Put(build.options.kit / "res/THIRD_PARTY_NOTICES.md", "synthetic notices\n");
        Put(build.options.kit / "res/fonts/synthetic.ttf", "synthetic font\n");
        Put(build.options.kit / "res/ArkeyanRuntime.icns", "synthetic icon\n");
        Put(build.options.kit / "res/racing/Info.plist", "synthetic plist\n");
        size_t compiles = 0, links = 0, signs = 0, resources = 0;
        int result = 0;
        // Its Windows executable takes the details and icon resource an Xbox game's does.
        const std::vector<std::string> resource =
            platform == "windows-x64" ? std::vector<std::string>{ "icon/game_icon.o" } : std::vector<std::string>{};
        child = [&](const std::vector<std::string>& args, const RunOptions& run) {
            if (args[0] == "codesign")
            {
                ++signs;
                return 0;
            }
            if (fs::path(args[0]).stem().string().find("windres") != std::string::npos)
            {
                ++resources;
                Put(run.cwd / "game_icon.o", "synthetic resource\n");
                return 0;
            }
            CHECK(args[0] == "fake-compiler" && args[1] == "c++");
            CHECK(run.cwd == build.work);
            if (args[2] == "-isystem")
            {
                ++compiles;
                CHECK(args.size() == (result == 0 ? 10u : 11u) && args[3] == "ppc" && args[4] == "-include");
                CHECK(args[5] == Slashes(build.options.kit / "include/wii/gather_pipe.h"));
                CHECK(args[6] == "-c" && args[8] == "-o");
                CHECK(args[7] == "ppc/ppc_recomp.0.cpp" || args[7] == "ppc/ppc_func_mapping.cpp");
                if (result == 0)
                    Put(run.cwd / args[9], "synthetic object\n");
            }
            else
            {
                ++links;
                std::vector<std::string> expected{ "fake-compiler", "c++", "-o", Slashes(build.exe),
                    "obj/ppc_func_mapping.o", "obj/ppc_recomp.0.o" };
                expected.insert(expected.end(), resource.begin(), resource.end());
                expected.push_back(Slashes(build.options.kit / "lib/racing/runtime/main.cpp.o"));
                CHECK(args == expected);
                if (result == 0)
                    Put(build.exe, "synthetic executable\n");
            }
            return result;
        };
        CHECK(!LayoutRecordKit(build));
        Compile(build);
        CHECK(compiles == 2);
        const auto key = ReadText(build.work / "obj/ppc_recomp.0.key");
        CHECK(key.size() == 64);
        Link(build);
        CHECK(links == 1 && fs::is_regular_file(build.exe));
        CHECK(build.exe.filename() == (build.platform == "windows-x64" ? "Synthetic Racing.exe" : "Synthetic Racing"));
        CHECK(ReadText(build.work / "link.key").size() == 64);
        Compile(build);
        Link(build);
        CHECK(compiles == 2 && links == 1);
        Put(build.options.kit / "include/wii/gather_pipe.h", "changed gather\n");
        Compile(build);
        CHECK(compiles == 4 && ReadText(build.work / "obj/ppc_recomp.0.key") != key);
        Link(build);
        CHECK(links == 2);
        Put(build.options.kit / "lib/racing/runtime/main.cpp.o", "changed runtime\n");
        Compile(build);
        Link(build);
        CHECK(compiles == 4 && links == 3);
        Put(GameDir(build, "commands") / "compile.args",
            ReadText(GameDir(build, "commands") / "compile.args") + "-DSYNTHETIC=1\n");
        result = 1;
        CHECK(Failed([&] { Compile(build); }).find("failed") != std::string::npos);
        CHECK(!fs::exists(build.work / "obj/ppc_recomp.0.key"));
        CHECK(!fs::exists(build.work / "obj/ppc_func_mapping.key"));
        result = 0;
        auto recipe = ReadText(GameDir(build, "commands") / "compile.args");
        recipe.resize(recipe.size() - std::string("-DSYNTHETIC=1\n").size());
        Put(GameDir(build, "commands") / "compile.args", recipe);
        Compile(build);
        CHECK(ReadText(build.work / "obj/ppc_recomp.0.key").size() == 64);
        CHECK(ReadText(build.work / "obj/ppc_func_mapping.key").size() == 64);
        const auto executable = ReadText(build.exe);
        Put(build.options.kit / "lib/racing/runtime/main.cpp.o", "failed link runtime\n");
        result = 1;
        CHECK(Failed([&] { Link(build); }).find("linking failed") != std::string::npos);
        CHECK(!fs::exists(build.work / "link.key"));
        CHECK(ReadText(build.exe) == executable);
        result = 0;
        Link(build);
        CHECK(ReadText(build.work / "link.key").size() == 64);
        CHECK(!fs::exists(build.work / "shaders") && !fs::exists(build.work / "layout"));
        // The synthetic disc has no logo: no icon, and the resource compiled once.
        CHECK(!fs::exists(build.options.out / "game_icon.png") && resources == resource.size());
        CHECK(signs == (build.macos ? 5u : 0u));
        child = {};
    }
}

// Android: the game links as libgame.so in the work folder, then becomes <runtime>.apk, signed with --apk-key's key
// (made there the first time); an up-to-date link leaves the APK as it is.
static void TestAndroidLink(const fs::path& root)
{
    Build build = Fixture(root);
    build.platform = "android-arm64";
    build.kit = { { "game_version.synthetic", "1.2.3" } };
    build.options.apkKey = root / "keys" / "apk.key";
    build.vars = { { "CXX", "fake-compiler" }, { "KIT", Slashes(build.options.kit) }, { "PPC", "ppc" } };
    Put(build.work / "ppc/ppc_recomp.0.cpp", "synthetic translation\n");
    Put(build.work / "obj/ppc_recomp.0.o", "synthetic object\n");
    Put(GameDir(build, "commands") / "link.args",
        "${CXX}\n-shared\n-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/synthetic/runtime/main.cpp.o\n");
    Put(build.options.kit / "lib/synthetic/runtime/main.cpp.o", "synthetic runtime\n");
    size_t links = 0;
    child = [&](const std::vector<std::string>& args, const RunOptions&) {
        ++links;
        CHECK(args[0] == "fake-compiler");
        CHECK(ReadText(build.work / "link.rsp").find(Slashes(build.work / "libgame.so")) != std::string::npos);
        Put(build.work / "libgame.so", "synthetic library\n");
        return 0;
    };
    CHECK(Failed([&] { Link(build); }).find("android/classes.dex") != std::string::npos);
    Put(build.options.kit / "android/classes.dex", "synthetic dex\n");
    Link(build);
    const fs::path apk = build.options.out / "SyntheticRuntime.apk";
    CHECK(links == 2 && build.exe == apk && fs::is_regular_file(apk));
    CHECK(fs::is_regular_file(build.options.apkKey));
    const std::string bytes = ReadText(apk);
    CHECK(bytes.find("synthetic library") != std::string::npos && bytes.find("synthetic dex") != std::string::npos);
    CHECK(bytes.find("APK Sig Block 42") != std::string::npos);
    CHECK(!fs::exists(build.options.out / "fonts") && !fs::exists(build.options.out / "SyntheticRuntime"));
    const auto written = fs::last_write_time(apk);
    Link(build);
    CHECK(links == 2 && fs::last_write_time(apk) == written);
    child = {};
}

// The functions' declarations every ppc_recomp file includes, precompiled once per compile and dropped after it; the
// other files, and a game without that header, compile as before.
static void TestSharedHeaderPch(const fs::path& root, const std::string& prefix)
{
    const std::string name = prefix + "_recomp"; // ppc, or arm: an Android or 3DS game
    Build build = Fixture(root);
    build.platform = "linux-x64";
    build.options.jobs = 2;
    build.options.jobsGiven = true;
    build.kit = { { "kit_format", "2" } };
    build.vars = { { "CXX", "zig" }, { "KIT", Slashes(build.options.kit) }, { "PPC", "ppc" } };
    Put(GameDir(build, "commands") / "compile.args", "${CXX}\nc++\n-I${PPC}\n-c\n${SRC}\n-o\n${OBJ}\n");
    Put(build.options.kit / "include/indirect_call_guard.h", "// invented\n");
    Put(build.work / ("ppc/" + name + "_shared.h"), "// invented declarations\n");
    Put(build.work / ("ppc/" + name + ".0.cpp"), "// invented translation\n");
    Put(build.work / ("ppc/" + name + ".1.cpp"), "// invented translation\n");
    Put(build.work / ("ppc/" + prefix + "_func_mapping.cpp"), "// invented mapping\n");
    const std::vector<std::string> pch = { "zig", "c++", "-Ippc", "-x", "c++-header", "ppc/" + name + "_shared.h", "-o",
        "obj/" + name + "_shared.pch" };
    std::vector<std::vector<std::string>> calls;
    std::mutex callsMutex;
    int pchResult = 0;
    bool pchSeen = false, expectPch = true;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        std::lock_guard lock(callsMutex);
        calls.push_back(args);
        if (args == pch)
        {
            if (pchResult == 0)
                Put(run.cwd / ("obj/" + name + "_shared.pch"), "invented pch\n");
            pchSeen = true;
            return pchResult;
        }
        // Every object is compiled after the header, which exists then; the template ends "-o ${OBJ}".
        CHECK(!expectPch || (pchSeen && fs::exists(run.cwd / ("obj/" + name + "_shared.pch"))));
        Put(run.cwd / args.back(), "invented object\n");
        return 0;
    };
    Compile(build);
    CHECK(calls.size() == 4 && calls[0] == pch);
    for (size_t i = 1; i < calls.size(); i++)
    {
        const auto& args = calls[i];
        const std::string& source = args[args.size() - 3];
        const bool recomp = source.rfind("ppc/" + name + ".", 0) == 0;
        CHECK(recomp || source == "ppc/" + prefix + "_func_mapping.cpp");
        const std::vector<std::string> head = { "zig", "c++", "-Ippc", "-include-pch", "obj/" + name + "_shared.pch" };
        CHECK(recomp == (args.size() > 5 && std::equal(head.begin(), head.end(), args.begin())));
    }
    CHECK(!fs::exists(build.work / ("obj/" + name + "_shared.pch")));

    // Up to date: no header to precompile.
    calls.clear();
    Compile(build);
    CHECK(calls.empty());

    // One file to compile again: the header is precompiled again first.
    Put(build.work / ("ppc/" + name + ".1.cpp"), "// changed translation\n");
    fs::remove(build.work / ("obj/" + name + ".1.key"));
    calls.clear();
    pchSeen = false;
    Compile(build);
    CHECK(calls.size() == 2 && calls[0] == pch);

    // A header that does not compile fails the install, before any object.
    fs::remove(build.work / ("obj/" + name + ".0.key"));
    calls.clear();
    pchSeen = false;
    pchResult = 1;
    CHECK(Failed([&] { Compile(build); }).find(name + "_shared.h") != std::string::npos);
    CHECK(calls.size() == 1);
    pchResult = 0;

    // No shared header (an older translation, a Wii game): no precompiled header, the same commands as before.
    fs::remove(build.work / ("ppc/" + name + "_shared.h"));
    calls.clear();
    expectPch = false;
    Compile(build);
    CHECK(!calls.empty());
    for (const auto& args : calls)
        CHECK(std::find(args.begin(), args.end(), "-include-pch") == args.end() && args != pch);
}

// An object is reused only for the same source bytes and compiler, whatever the file times say (a restored or copied
// source keeps an old time), and the game is linked again when an object changed.
static void TestContentKeys(const fs::path& root)
{
    Build build = Fixture(root);
    build.platform = "linux-x64";
    build.options.jobs = 1;
    build.options.jobsGiven = true;
    build.kit = { { "kit_format", "2" } };
    build.vars = { { "CXX", "zig" }, { "KIT", Slashes(build.options.kit) }, { "PPC", "ppc" } };
    build.compilerVersion = "synthetic compiler 1";
    Put(GameDir(build, "commands") / "compile.args", "${CXX}\nc++\n-c\n${SRC}\n-o\n${OBJ}\n");
    Put(GameDir(build, "commands") / "link.args", "${CXX}\nc++\n-o\n${OUT}\n${OBJECTS}\n");
    Put(build.options.kit / "include/indirect_call_guard.h", "// invented\n");
    Put(build.options.kit / "res/THIRD_PARTY_NOTICES.md", "invented notices\n");
    fs::create_directories(build.options.kit / "res/fonts");
    const fs::path source = build.work / "ppc/ppc_recomp.0.cpp", object = build.work / "obj/ppc_recomp.0.o";
    Put(source, "// invented translation\n");
    size_t compiles = 0, links = 0;
    child = [&](const std::vector<std::string>& args, const RunOptions& run) {
        if (args[2] == "-c") // the object is a copy of its source
        {
            ++compiles;
            Put(run.cwd / args.back(), ReadText(run.cwd / args[3]));
        }
        else
        {
            ++links;
            Put(build.exe, "invented game\n");
        }
        return 0;
    };
    auto install = [&] {
        Compile(build);
        Link(build);
    };
    install();
    CHECK(compiles == 1 && links == 1);
    install();
    CHECK(compiles == 1 && links == 1); // up to date

    // New bytes behind an old time: compiled and linked again.
    const auto old = fs::last_write_time(object) - std::chrono::hours(1);
    Put(source, "// changed translation\n");
    fs::last_write_time(source, old);
    install();
    CHECK(compiles == 2 && links == 2 && ReadText(object) == "// changed translation\n");

    // Another compiler at the same path (an Xcode update, a --toolchain): compiled and linked again.
    build.compilerVersion = "synthetic compiler 2";
    install();
    CHECK(compiles == 3 && links == 3);
    install();
    CHECK(compiles == 3 && links == 3);
    child = {};
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    try
    {
        fs::path root = fs::absolute(argv[1]);
        fs::remove_all(root);
        Build build = Fixture(root);
        TestInventory(build);
        TestTranslation(build);
        TestMovies(build);
        TestMoviePassClock();
        TestShortMovies(build);
        TestMainFailure(build);
        TestKitFormat();
        TestAbiTranslation(build);
        TestExecutableResources(build);
        Build layout = Fixture(root / "layout");
        TestLayoutRecord(layout);
        TestPublishRecovery(root / "publish");
        TestWiiTranslation(root / "wii");
        TestAndroidTranslation(root / "android-package");
        TestCtrTranslation(root / "ctr-package");
        TestWiiCompileLink(root / "wii-build");
        TestWiiU(root / "wiiu");
        TestSharedHeaderPch(root / "pch", "ppc");
        TestSharedHeaderPch(root / "pch-arm", "arm");
        TestContentKeys(root / "content-keys");
        TestAndroidLink(root / "android");
        fs::remove_all(root);
    }
    catch (const std::exception& error)
    {
        fprintf(stderr, "test exception: %s\n", error.what());
        return 1;
    }
    catch (const Failure& error)
    {
        fprintf(stderr, "unexpected install failure: %s\n", error.message.c_str());
        return 1;
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
