#include "netplay/clock.h"
#include "netplay/cost.h"
#include "netplay/delivery.h"
#include "netplay/scheduler.h"
#include "netplay/events.h"
#include "netplay/inputs.h"
#include "netplay/net_sim.h"
#include "netplay/state_hash.h"
#ifdef ARKEYAN_NETPLAY_TRACE
#include "netplay/trace.h"
#endif
#include "netplay/session.h"
#include "netplay/session_end.h"
#include "netplay/session_runtime.h"
#include "netplay/session_settings.h"
#include "host/portal.h"
#include "xbox360/kernel/files.h"
#include "xbox360/kernel/objects.h"
#include "kernel/video.h"
#include "game.h"
#include "vfs.h"
#include <image.h>
#include "host/env.h"
#include "host/launcher.h"
#include "host/profiles.h"
#include "host/secure_random.h"
#include "host/log.h"
#include "host/log_problem.h"
#include "platform/platform.h"
#include "memory.h"
#include "xbox360/thread.h"
#include <SDL3/SDL_events.h>
#include <algorithm>
#include <filesystem>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <ppc_config.h>

extern const GameInfo g_gameInfo;

namespace netplay
{
    namespace
    {
        std::atomic<EndReason> g_endReason{ EndReason::None };
        std::atomic<Session*> g_activeSession{ nullptr };
        std::mutex g_sessionExitMutex, g_pendingMutex;
        EventBatch g_pending;
        std::atomic<bool> g_leftLocally{ false };
        std::array<char, 256> g_endMessage{};

        void ExitSession(const SessionFailure& failure);
        void SessionRefuse(const char* message, EndReason reason = EndReason::Invalid)
        {
            fprintf(stderr, "[netplay] session refused: %s\n", message);
            ExitSession({ reason });
        }

        struct NetworkOptions
        {
            bool enabled = false, host = false, crossPlatform = false;
            uint16_t port = 0;
            uint32_t delay = 0;
            std::string address, password, dump, error;
            uint64_t testDesync = 0;
            std::string testDesyncKind = "memory";
            UdpOptions udp; // the launcher's punched path: the joiner's local port, the host's knock target
            uint32_t testSlowMs = 0;
            std::optional<NetSim> testNet;
            EndReason errorReason = EndReason::Invalid;

            NetworkOptions()
            {
                const char* hosting = arkeyanenv::Get("ARKEYAN_NETPLAY_HOST");
                const char* joining = arkeyanenv::Get("ARKEYAN_NETPLAY_JOIN");
                if (!hosting && !joining)
                    return;
                enabled = true;
                if (hosting && joining)
                {
                    error = "HOST and JOIN are mutually exclusive";
                    return;
                }
                const auto is = [](const char* name, std::string_view expected) {
                    const char* value = arkeyanenv::Get(name);
                    return value && std::string_view(value) == expected;
                };
                if (!is("ARKEYAN_NETPLAY_DETERMINISTIC", "1") || !is("ARKEYAN_NETPLAY_DELIVERY", "frame") ||
                    !is("ARKEYAN_NETPLAY_SCHEDULE", "cooperative"))
                {
                    error = "HOST/JOIN require deterministic=1, delivery=frame and schedule=cooperative";
                    return;
                }
                if (arkeyanenv::Get("ARKEYAN_NETPLAY_RECORD") || arkeyanenv::Get("ARKEYAN_NETPLAY_REPLAY"))
                {
                    error = "HOST/JOIN cannot be used with record or replay";
                    return;
                }
                if (!SessionFrameRate(arkeyanenv::Get("ARKEYAN_NETPLAY_FPS")))
                {
                    error = "ARKEYAN_NETPLAY_FPS is required and must be 30 or 60";
                    errorReason = EndReason::Fps;
                    return;
                }
                host = hosting != nullptr;
                uint64_t number = 0;
                if (host)
                {
                    if (!ParseCount(hosting, 1, 65535, false, number))
                    {
                        error = "HOST must be a UDP port from 1 to 65535";
                        return;
                    }
                    port = uint16_t(number);
                }
                else if (!ParseEndpoint(joining, address, port))
                {
                    error = "JOIN must be host:port or [IPv6]:port";
                    return;
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_LOCAL_PORT"))
                {
                    if (host || !ParseCount(value, 1, 65535, false, number))
                    {
                        error = "LOCAL_PORT is a joiner's UDP port from 1 to 65535";
                        return;
                    }
                    udp.localPort = uint16_t(number);
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_PEER"))
                {
                    if (!host || !ParseEndpoint(value, udp.knockHost, udp.knockPort))
                    {
                        error = "PEER is the joiner's address for a host, host:port or [IPv6]:port";
                        return;
                    }
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_DELAY"))
                {
                    if (!ParseCount(value, 1, netplay::MaxInputDelay, false, number))
                    {
                        error = "DELAY must be from 1 to 15 frames";
                        return;
                    }
                    delay = uint32_t(number);
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_PASSWORD"))
                    password = value;
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_DESYNC_DUMP"))
                    dump = value;
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_TEST_DESYNC"))
                {
                    const std::string_view text(value);
                    const size_t colon = text.find(':');
                    if (colon != std::string_view::npos)
                        testDesyncKind = text.substr(colon + 1);
                    if (!ParseCount(text.substr(0, colon), 30, UINT32_MAX, false, testDesync) || testDesync % 30 ||
                        (testDesyncKind != "memory" && testDesyncKind != "schedule" && testDesyncKind != "clock"))
                    {
                        error = "ARKEYAN_NETPLAY_TEST_DESYNC is <checkpoint frame>[:memory|schedule|clock]";
                        return;
                    }
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_TEST_NET"))
                {
                    testNet.emplace();
                    if (!ParseNetSim(value, *testNet, error))
                    {
                        error = "ARKEYAN_NETPLAY_TEST_NET: " + error;
                        return;
                    }
                }
                if (const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_TEST_SLOW"))
                {
                    if (!ParseCount(value, 0, UINT32_MAX, false, number))
                    {
                        error = "ARKEYAN_NETPLAY_TEST_SLOW must be milliseconds from 0 to 4294967295";
                        return;
                    }
                    testSlowMs = uint32_t(number);
                }
                crossPlatform = is("ARKEYAN_NETPLAY_CROSS_PLATFORM", "1");
            }
        };
        const NetworkOptions& Network()
        {
            static const NetworkOptions options;
            return options;
        }

        // The session's inputs (both players' pads, frame by frame), recorded in its folder: an unrepaired desync keeps
        // them beside the game's log, to replay the session alone (ARKEYAN_NETPLAY_REPLAY) and find where it went apart.
        std::filesystem::path SessionInputs()
        {
            return std::filesystem::path(PortalSessionFolder()) / "online-inputs.rec";
        }
        void KeepDesyncInputs()
        {
            std::error_code error;
            const std::filesystem::path log = LogPath();
            if (log.empty() || !std::filesystem::exists(SessionInputs(), error))
                return;
            const auto kept = log.parent_path() / "netplay-desync.rec";
            if (std::filesystem::copy_file(
                    SessionInputs(), kept, std::filesystem::copy_options::overwrite_existing, error))
                fprintf(stderr,
                    "[netplay] desync report: the session's inputs are in netplay-desync.rec beside this log (replay "
                    "alone with ARKEYAN_NETPLAY_REPLAY; figure changes made during the session are not in it)\n");
            else
                fprintf(
                    stderr, "[netplay] desync report: cannot copy the session's inputs: %s\n", error.message().c_str());
        }

        void ExitSession(const SessionFailure& failure)
        {
            std::lock_guard lock(g_sessionExitMutex);
            if (g_endReason.load(std::memory_order_relaxed) != EndReason::None)
                return;
            if (failure.reason == EndReason::Desync)
            {
                fprintf(stderr, "[netplay] session ended: desync frame %llu local=%016llx remote=%016llx\n",
                    static_cast<unsigned long long>(failure.frame), static_cast<unsigned long long>(failure.localHash),
                    static_cast<unsigned long long>(failure.remoteHash));
                KeepDesyncInputs();
            }
            else
            {
                const bool refused = (failure.reason >= EndReason::Protocol && failure.reason <= EndReason::Seats) ||
                                     failure.reason == EndReason::Password;
                fprintf(
                    stderr, "[netplay] session %s: %s\n", refused ? "refused" : "ended", ReasonText(failure.reason));
            }
            auto* session = g_activeSession.load(std::memory_order_acquire);
            // A game that closes knows the reason only: the session knows whose it was.
            SessionFailure known = session ? session->Failure() : failure;
            if (known.reason != failure.reason)
                known = failure;
            fprintf(stderr, "[netplay] end: %s (frame %llu)\n",
                EndText(known.reason, known.fromPeer, known.established, known.silentMs).c_str(),
                static_cast<unsigned long long>(known.atFrame));
            PlatformSetProcessAhead(false);
            fflush(stderr);
            const bool continues = session && session->ContinuingSolo() && !g_leftLocally.load();
            if (continues)
            {
                g_savePolicy.End(Hosting(), true, failure.reason, false);
                PortalPeerLeft(failure.reason == EndReason::Desync);
                if (failure.reason == EndReason::Desync)
                    snprintf(g_endMessage.data(), g_endMessage.size(), "%s%s", EndMessage(failure.reason),
                        Hosting() ? "" : " Nothing will be saved.");
                else if (Hosting())
                    snprintf(g_endMessage.data(), g_endMessage.size(), "%s left the game",
                        profiles::Current()[1].name.c_str());
                else
                    snprintf(g_endMessage.data(), g_endMessage.size(),
                        "The host left. You can keep playing, but nothing will be saved.");
            }
            else
                snprintf(g_endMessage.data(), g_endMessage.size(), "%s",
                    g_leftLocally.load() ? "You left the session" : EndMessage(failure.reason));
            g_continuingSolo.store(continues, std::memory_order_release);
            const auto reason =
                continues && failure.reason == EndReason::Transport ? EndReason::Timeout : failure.reason;
            if (!WriteEndFile(PortalSessionFolder(), reason))
                fprintf(stderr, "[netplay] cannot write online-ended.txt\n");
            g_endReason.store(reason, std::memory_order_release);
        }

        const char* PlatformName()
        {
#if defined(_WIN32)
            constexpr const char* Os = "windows";
#elif defined(__APPLE__)
            constexpr const char* Os = "macos";
#else
            constexpr const char* Os = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
            constexpr const char* Cpu = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
            constexpr const char* Cpu = "x64";
#else
            constexpr const char* Cpu = "other";
#endif
            static const std::string name = std::string(Os) + "/" + Cpu;
            return name.c_str();
        }

        struct NetworkWait
        {
            NetworkWait() { GuestScheduler().NetworkWait(true); }
            ~NetworkWait() { GuestScheduler().NetworkWait(false); }
        };

        struct Probe;
        std::atomic<Probe*> g_probe{ nullptr };
        // Render-only ranges marked by guest code, taken into the hash's skips at the next frame's hash.
        std::mutex g_renderOnlyMutex;
        std::vector<Range> g_renderOnly;
        bool g_renderOnlyChanged = false;
        std::atomic<uint32_t> g_bundle{ 0 };
        std::mutex g_inputMutex;
        InputLatch g_latch;
#ifdef ARKEYAN_NETPLAY_TRACE
        std::atomic<uint32_t> g_frame{ 0 };
#endif

        [[noreturn]] void Refuse(const char* message)
        {
            // Not exit(): the guest's threads are running (as at the runtime's other exits).
            fprintf(stderr, "[netplay] refused: %s\n", message);
            LogExit(1);
        }

        FILE* Open(const char* path, const char* mode)
        {
            FILE* file = fopen(path, mode);
            if (!file)
                Refuse("cannot open probe file");
            return file;
        }

        void Write(FILE* file, const void* data, size_t size)
        {
            if (fwrite(data, 1, size, file) != size)
                Refuse("probe file write failed");
        }

        void WriteLE(FILE* file, uint64_t value, size_t size)
        {
            uint8_t bytes[8];
            for (size_t i = 0; i < size; ++i)
                bytes[i] = uint8_t(value >> (8 * i));
            Write(file, bytes, size);
        }

        void Seek(FILE* file, long offset, int origin)
        {
            if (fseek(file, offset, origin) != 0)
                Refuse("probe file seek failed");
        }

        // The simulation's state on the host side, outside guest memory, at a checkpoint's barrier: a scheduling or timing
        // divergence shows here before it reaches the memory, and a memory repair cannot put it back.
        uint64_t HostDigest()
        {
            uint64_t hash = DigestGuestThreads(HashSeed);
            hash = GuestScheduler().Digest(hash);
            hash = Mix(Mix(hash, g_clock.Steps()), g_clock.Idle());
            hash = g_audioDeliveries.Digest(g_vblankDeliveries.Digest(hash));
            return DigestKernelObjects(hash);
        }

        void WriteBundle()
        {
            if (const uint32_t bundle = g_bundle.load(std::memory_order_acquire))
            {
                const uint64_t elapsed = g_clock.Elapsed();
                g_memory.Write<uint64_t>(bundle, elapsed);
                g_memory.Write<uint64_t>(bundle + 8, EpochFileTime + elapsed);
                g_memory.Write<uint32_t>(bundle + 16, uint32_t(elapsed / 10000));
            }
        }

        struct Probe : BlockSource
        {
            std::mutex mutex;
            Replay replay;
            bool replaying = false, ended = false, finished = false;
            FILE* record = nullptr;
            FILE* totals = nullptr;
            FILE* sidecar = nullptr;
            std::optional<EventLog> events;
            std::unique_ptr<Session> session;
            uint64_t frames = 0, hashed = 0, hashEvery = 1, blockBytes = 0x10000;
            double totalMs = 0, maxMs = 0;
            std::vector<Range> skips, imageRanges;
            std::vector<Block> blocks;
            std::vector<netplay::Allocation> allocations; // of the hash being made
            std::array<std::vector<netplay::Allocation>, 30> slices; // the network window's parts (PlanWindow)
            std::vector<Block> windowBlocks;
            bool windowFull = false, discardWindow = false;
            uint64_t postedFrame = 0; // the checkpoint whose hash went out, compared at the window's LateCheck frame
            // The other player's hash rides on its inputs, which come within its input delay.
            static constexpr uint64_t LateCheck = netplay::MaxInputDelay;
            std::vector<uint64_t> ends; // each block's end, while locating blocks
            std::vector<Range> repairRanges;
            bool locatingBlocks = false;
            bool listed = false; // `blocks` holds ListBlocks' list (WriteBlock keeps its hashes current)
            uint64_t plannedChanges = ~0ull; // g_allocationChanges when the window was last planned
            // What the state check costs online (the `[netplay] cost:` line, ARKEYAN_NETPLAY_COST frame by frame).
            struct Costs
            {
                CostSeries frame, hash, plan, wait, file, walked;
            };
            struct FrameCost
            {
                double hashMs = 0, planMs = 0, waitMs = 0, fileMs = 0;
                uint64_t walked = 0;
                bool repaired = false;
            };
            std::unique_ptr<Costs> costs;
            FILE* costFile = nullptr;
            std::chrono::steady_clock::time_point lastFrame{};
            uint64_t walkedBytes = 0; // by the last TotalHash
            double listMs = 0, applyMs = 0, verifyMs = 0; // the last repair's parts

            static double Since(std::chrono::steady_clock::time_point start)
            {
                return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }

            Probe()
            {
                PrepareSessionSetup();
                if (SessionEndReason() != EndReason::None)
                {
                    g_probe.store(this, std::memory_order_release);
                    return;
                }
                if (const char* path = arkeyanenv::Get("ARKEYAN_NETPLAY_REPLAY"))
                {
                    FILE* file = Open(path, "rb");
                    Seek(file, 0, SEEK_END);
                    const long size = ftell(file);
                    if (size < 0 || uint64_t(size) > MaxReplayBytes)
                        Refuse("oversize or unreadable replay");
                    Seek(file, 0, SEEK_SET);
                    std::vector<uint8_t> bytes(static_cast<size_t>(size));
                    const size_t got = fread(bytes.data(), 1, bytes.size(), file);
                    fclose(file);
                    std::string error;
                    if (got != bytes.size())
                        Refuse("truncated replay read");
                    if (!ParseReplay(bytes, replay, error))
                        Refuse(error.c_str());
                    if (replay.gameId != g_gameInfo.id)
                        Refuse("replay game id does not match this runtime");
                    replaying = true;
                }
                if (const char* path = arkeyanenv::Get("ARKEYAN_NETPLAY_RECORD"))
                {
                    if (replaying)
                        Refuse("record and replay are mutually exclusive");
                    record = Open(path, "wb");
                    const auto header = InputHeader(g_gameInfo.id, 0);
                    Write(record, header.data(), header.size());
                }
                else if (Network().enabled)
                {
                    // An online session always records its inputs, for the desync report.
                    std::error_code error;
                    std::filesystem::create_directories(SessionInputs().parent_path(), error);
                    record = Open(SessionInputs().string().c_str(), "wb");
                    const auto header = InputHeader(g_gameInfo.id, 0);
                    Write(record, header.data(), header.size());
                }
                const char* hashPath = arkeyanenv::Get("ARKEYAN_NETPLAY_HASH");
                if (hashPath || Network().enabled)
                {
                    std::string error;
                    const char* skip = arkeyanenv::Get("ARKEYAN_NETPLAY_HASH_SKIP");
                    if (!ParseSkips(skip ? skip : "", skips, error))
                        Refuse(error.c_str());
                    for (const auto& [begin, end] : game::Current().stateCheckSkips)
                        if (AddSkip(skips, { begin, end }))
                            fprintf(stderr,
                                "[netplay] left out of the state check (the game's uninitialised copies): "
                                "%08x-%08x\n",
                                begin, end);
                    std::vector<uint8_t> headers(std::min(size_t(PPC_IMAGE_SIZE), size_t(1 << 20)));
                    for (size_t i = 0; i < headers.size(); ++i)
                        headers[i] = g_memory.Read<uint8_t>(PPC_IMAGE_BASE + uint32_t(i));
                    if (!WritableSections(headers, PPC_IMAGE_BASE, imageRanges, error, PPC_IMAGE_SIZE))
                        Refuse(error.c_str());
                    if (const char* every = arkeyanenv::Get("ARKEYAN_NETPLAY_HASH_EVERY"))
                        if (!ParseCount(every, 1, 100000, false, hashEvery))
                            Refuse("ARKEYAN_NETPLAY_HASH_EVERY is not a count from 1 to 100000");
                    if (const char* size = arkeyanenv::Get("ARKEYAN_NETPLAY_HASH_BLOCK"))
                        if (!ParseCount(size, 256, 0x10000, true, blockBytes))
                            Refuse("ARKEYAN_NETPLAY_HASH_BLOCK is not a power of two from 256 to 65536");
                    // The guest address space bounds the number of page fragments, even with one allocation per page.
                    blocks.reserve(size_t((1ull << 32) / std::min(blockBytes, uint64_t(0x1000))));
                    if (hashPath)
                        totals = Open(hashPath, "w");
                    const char* blockMode = arkeyanenv::Get("ARKEYAN_NETPLAY_HASH_BLOCKS");
                    if (hashPath && blockMode && std::string_view(blockMode) == "1")
                    {
                        sidecar = Open((std::string(hashPath) + ".blocks").c_str(), "wb");
                        Write(sidecar, "SKYBLK01", 8);
                        WriteLE(sidecar, 1, 4);
                    }
                }
                if (const char* path = arkeyanenv::Get("ARKEYAN_NETPLAY_EVENTS"))
                {
                    events.emplace(Open(path, "w"));
                    g_events.store(&*events, std::memory_order_release);
                }
                if (Network().enabled)
                    costs = std::make_unique<Costs>();
                if (const char* path = arkeyanenv::Get("ARKEYAN_NETPLAY_COST"))
                {
                    costFile = Open(path, "w");
                    fputs("frame\tframe_ms\thash_ms\tplan_ms\twait_ms\tfile_ms\twalked_mb\trepaired\n", costFile);
                }
                if (Network().enabled)
                {
                    const auto xex = g_disc.ReadAll("default.xex");
                    const auto image = Image::ParseImage(xex.data(), xex.size());
                    if (!image.data)
                    {
                        SessionRefuse("cannot read executable image for SHA-256");
                        g_probe.store(this, std::memory_order_release);
                        return;
                    }
                    SessionConfig config;
                    config.hello = MakeHello(g_gameInfo.id, Sha256Hex({ image.data.get(), size_t(image.size) }),
                        ARKEYAN_VERSION, PlatformName(), FrameRateLimit(), Network().crossPlatform, Network().host);
                    if (!securerandom::Fill(config.hello.nonce))
                    {
                        SessionRefuse("no secure random bytes from the system");
                        g_probe.store(this, std::memory_order_release);
                        return;
                    }
                    fprintf(stderr, "[netplay] start: %s, %s\n", Network().host ? "host" : "guest",
                        DescribeHello(config.hello).c_str());
                    const char* room = arkeyanenv::Get("ARKEYAN_NETPLAY_ROOM");
                    if (const std::string text = RoomText(room ? room : ""); !text.empty())
                        fprintf(stderr, "[netplay] %s\n", text.c_str());
                    config.password = Network().password;
                    config.delay = Network().delay;
                    // A lost connection holds both games and resumes on its own; after a minute the player decides.
                    config.timeoutMs = 60000;
                    config.lostMs = 3000;
                    config.askBeforeEnding = true;
                    config.adaptiveDelay = true;
                    config.balanceAdvantage = true;
                    // As the 60 -> 30 fallback (kernel/video.cpp): the 5 s after a file opens are a load.
                    config.loading = [] {
                        const uint64_t opened = LastFileOpenNs();
                        const auto now = std::chrono::steady_clock::now().time_since_epoch();
                        return opened &&
                               uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()) - opened <
                                   5'000'000'000;
                    };
                    config.slotPlayers = PortalOnlinePlayers();
                    config.prepareEvent = PortalPrepareOnline;
                    config.applyEvents = PortalApplyOnline;
                    config.blocks = this;
                    config.ended = [](const SessionFailure& failure) {
                        // A desync is handled at its hash barrier, where the guest's block dump is still available.
                        if (failure.reason != EndReason::Desync)
                        {
                            ExitSession(failure);
                        }
                    };
                    std::string error;
                    auto transport = OpenUdp(Network().address, Network().port, Network().host, error, Network().udp);
                    if (!transport)
                    {
                        SessionRefuse(error.c_str(), EndReason::Transport);
                        g_probe.store(this, std::memory_order_release);
                        return;
                    }
                    if (const auto& simulated = Network().testNet)
                        transport = SimulateNetwork(std::move(transport), *simulated, [] {
                            return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                    .count());
                        });
                    session = std::make_unique<Session>(std::move(config), std::move(transport));
                    g_activeSession.store(session.get(), std::memory_order_release);
                    PlatformSetProcessAhead(true);
                }
                g_probe.store(this, std::memory_order_release);
            }

            ~Probe() override { Finish(); }

            void Finish()
            {
                if (finished)
                    return;
                finished = true;
                if (session)
                    session->Stop();
                PortalFinishOnline();
                if (record)
                    fclose(record);
                if (totals)
                    fclose(totals);
                if (sidecar)
                    fclose(sidecar);
                if (events)
                {
                    g_events.store(nullptr, std::memory_order_release);
                    events->Close();
                }
                if (costFile)
                    fclose(costFile);
                if (costs && costs->frame.count)
                {
                    fprintf(stderr, "[netplay] cost over %zu frames (p50/p99/max):",
                        std::min(costs->frame.count, CostSeries::Frames));
                    const std::pair<const char*, const CostSeries*> series[] = { { "frame", &costs->frame },
                        { "hash", &costs->hash }, { "plan", &costs->plan }, { "wait", &costs->wait },
                        { "probe file", &costs->file } };
                    for (const auto& [name, values] : series)
                        fprintf(stderr, " %s %.2f/%.2f/%.2f ms,", name, values->Percentile(0.5),
                            values->Percentile(0.99), values->max);
                    fprintf(stderr, " walked %.1f/%.1f/%.1f MB\n", costs->walked.Percentile(0.5),
                        costs->walked.Percentile(0.99), costs->walked.max);
                }
                if (hashed)
                    fprintf(stderr, "[netplay] hashes: %llu frames, mean %.3f ms, max %.3f ms\n",
                        static_cast<unsigned long long>(hashed), totalMs / double(hashed), maxMs);
            }

            void Latch()
            {
                InputFrame frame{};
                if (session)
                {
                    NetworkWait waiting;
                    if (!session->ContinuingSolo() && !session->WaitReady())
                    {
                        SessionExit();
                        if (!session->ContinuingSolo())
                            return;
                    }
                    EventBatch pending;
                    {
                        std::lock_guard lock(g_pendingMutex);
                        pending.count = g_pending.count;
                        std::copy_n(g_pending.events.begin(), pending.count, pending.events.begin());
                        g_pending.count = 0;
                    }
                    if (pending.count && !session->QueueEvents(std::span(pending.events).first(pending.count)) &&
                        !session->ContinuingSolo())
                    {
                        ExitSession({ EndReason::Invalid });
                        return;
                    }
                    uint32_t ignored = 0;
                    const Pad local{ GetGamepad(ignored, 0), GamepadConnected(0) };
                    if (!session->Exchange(frames, local, frame))
                    {
                        SessionExit();
                        return;
                    }
                    if (session->ContinuingSolo())
                        SessionExit();
                }
                else if (replaying)
                {
                    frame = ReplayFrame(replay, frames);
                    if (frames >= replay.frames.size() && !ended)
                    {
                        ended = true;
                        fprintf(stderr, "[netplay] replay ended; neutral pads, recorded connections retained\n");
                    }
                }
                else
                    for (int user = 0; user < NetUsers; ++user)
                    {
                        uint32_t ignored = 0;
                        frame[size_t(user)].state = GetGamepad(ignored, user);
                        frame[size_t(user)].connected = GamepadConnected(user);
                    }
                {
                    std::lock_guard lock(g_inputMutex);
                    g_latch.Latch(frame);
                }
                if (record)
                {
                    if (frames >= MaxReplayFrames)
                        Refuse("recording exceeds frame limit");
                    const auto bytes = EncodeFrame(frame);
                    Write(record, bytes.data(), bytes.size());
                    Seek(record, 16, SEEK_SET);
                    WriteLE(record, frames + 1, 8);
                    Seek(record, 0, SEEK_END);
                    if (fflush(record) != 0)
                        Refuse("recording flush failed");
                }
            }

            void Allocation(uint32_t address, uint32_t size, Heap heap)
            {
                const auto* bytes = static_cast<const uint8_t*>(g_memory.Translate(address));
                allocations.push_back({ std::span(bytes, size), address, heap });
            }

            // ARKEYAN_NETPLAY_TEST_DESYNC=<frame>[:<kind>] (a session test, ARKEYAN_NETPLAY_TEST=1), at that frame's barrier on
            // the guest: `memory` flips one hashed byte, which the repair must put back before any guest code runs again;
            // `schedule` moves the first runnable context to the queue's end and `clock` adds idle time, which no repair
            // can put back: the session must end.
            void BreakState()
            {
                if (Network().testDesyncKind == "schedule")
                {
                    GuestScheduler().RotateQueue();
                    fprintf(stderr, "[netplay] test: moved the first runnable context to the end of the queue\n");
                    return;
                }
                if (Network().testDesyncKind == "clock")
                {
                    g_clock.AdvanceTo(g_clock.Elapsed() + 1);
                    fprintf(stderr, "[netplay] test: added idle time to the clock\n");
                    return;
                }
                ListBlocks();
                std::vector<uint8_t> bytes;
                const size_t index = repairRanges.size() / 2;
                if (repairRanges.empty() || !ReadBlock(index, bytes) || bytes.empty())
                    return;
                bytes[0] ^= 0x5A;
                if (WriteBlock(index, bytes))
                    fprintf(stderr, "[netplay] test: changed one byte at %08llx\n",
                        static_cast<unsigned long long>(repairRanges[index].begin));
            }

            std::span<const Block> ListBlocks() override
            {
                // Extents come from the probe's allocations, never from a peer-supplied address or size.
                const auto start = std::chrono::steady_clock::now();
                repairRanges.clear();
                locatingBlocks = true;
                TotalHash();
                locatingBlocks = false;
                listed = true;
                listMs = Since(start);
                applyMs = verifyMs = 0;
                return blocks;
            }

            bool ReadBlock(size_t index, std::vector<uint8_t>& bytes) override
            {
                if (index >= repairRanges.size())
                    return false;
                const auto range = repairRanges[index];
                const auto* memory = static_cast<const uint8_t*>(g_memory.Translate(uint32_t(range.begin)));
                PackBlock({ memory, size_t(range.end - range.begin) }, uint32_t(range.begin), skips, bytes);
                return true;
            }

            bool WriteBlock(size_t index, std::span<const uint8_t> bytes) override
            {
                if (index >= repairRanges.size())
                    return false;
                const auto range = repairRanges[index];
                const auto start = std::chrono::steady_clock::now();
                auto* memory = static_cast<uint8_t*>(g_memory.Translate(uint32_t(range.begin)));
                const std::span<uint8_t> block(memory, size_t(range.end - range.begin));
                const bool applied = ApplyBlock(block, uint32_t(range.begin), skips, bytes);
                if (applied && listed)
                    blocks[index].hash = HashBytes(block, range.begin, skips);
                applyMs += Since(start);
                return applied;
            }

            // The memory is held from ListBlocks to here, so only the written blocks changed: their hashes, kept by
            // WriteBlock, give what a whole new walk would (the repair's second walk of 512 MB).
            uint64_t RepairedTotal() override
            {
                const auto start = std::chrono::steady_clock::now();
                const uint64_t total = listed ? CombineBlocks(blocks) : TotalHash();
                verifyMs = Since(start);
                return total;
            }

            size_t BlockBytes(size_t index) override
            {
                if (index >= repairRanges.size())
                    return 0;
                const auto range = repairRanges[index];
                return PackedBytes(size_t(range.end - range.begin), uint32_t(range.begin), skips);
            }

            void Scan(const GuestHeap& heap, Heap kind, uint32_t begin)
            {
                // NextAllocation avoids the allocating map copy made by ForEachAllocation while the guest is held, and
                // goes from one allocation to the next instead of page by page through the free space.
                for (uint64_t at = begin; at <= UINT32_MAX && heap.Contains(uint32_t(at));)
                {
                    uint32_t size = 0;
                    const uint32_t base = heap.NextAllocation(uint32_t(at), &size);
                    if (!base || !heap.Contains(base))
                        break;
                    const uint32_t address = kind == Heap::Physical ? PhysicalToGuest(base) : base;
                    if (address)
                        Allocation(address, size, kind);
                    at = uint64_t(base) + size;
                }
            }

            void WriteBlocks(FILE* file)
            {
                WriteLE(file, frames, 8);
                WriteLE(file, blocks.size(), 4);
                for (const auto& block : blocks)
                {
                    WriteLE(file, block.address, 4);
                    WriteLE(file, uint32_t(block.heap), 4);
                    WriteLE(file, block.hash, 8);
                }
            }

            void SessionExit()
            {
                if (ended)
                    return;
                ended = true;
                const auto failure = session->Failure();
                if (failure.reason == EndReason::Desync && !Network().dump.empty())
                {
                    FILE* file = fopen(Network().dump.c_str(), "wb");
                    bool saved = file != nullptr;
                    if (file)
                    {
                        const auto number = [file](uint64_t value, size_t size) {
                            std::array<uint8_t, 8> bytes{};
                            for (size_t index = 0; index < size; ++index)
                                bytes[index] = uint8_t(value >> (index * 8));
                            return fwrite(bytes.data(), 1, size, file) == size;
                        };
                        saved = fwrite("SKYBLK01", 1, 8, file) == 8 && number(1, 4) && number(frames, 8) &&
                                number(blocks.size(), 4);
                        for (const auto& block : blocks)
                            saved = saved && number(block.address, 4) && number(uint32_t(block.heap), 4) &&
                                    number(block.hash, 8);
                        saved = fclose(file) == 0 && saved;
                    }
                    if (!saved)
                        fprintf(stderr, "[netplay] cannot write desync block dump\n");
                }
                ExitSession(failure);
            }

            uint64_t TotalHash() override
            {
                listed = false;
                blocks.clear();
                Scan(g_virtualHeap4K, Heap::Virtual4K, 0x00010000);
                Scan(g_virtualHeap64K, Heap::Virtual64K, 0x40000000);
                Scan(g_physicalHeap, Heap::Physical, 0x00010000);
                for (const auto range : imageRanges)
                    Allocation(uint32_t(range.begin), uint32_t(range.end - range.begin), Heap::Image);
                walkedBytes = 0;
                for (const auto& allocation : allocations)
                    walkedBytes += allocation.bytes.size();
                HashAllocations(allocations, skips, blocks, uint32_t(blockBytes), locatingBlocks ? &ends : nullptr);
                allocations.clear();
                if (locatingBlocks)
                    for (size_t i = 0; i < blocks.size(); ++i)
                        repairRanges.push_back({ blocks[i].address, ends[i] });
                return CombineBlocks(blocks);
            }

            // The checkpoint's memory cut into 30 parts of about the same size, on block boundaries: one is hashed at
            // each frame of the window (at 60 FPS a whole hash would take a frame and more at once). Both games are at
            // the same frame, so each block is hashed at the same moment on both sides.
            void PlanWindow()
            {
                // The same allocations give the same parts: walk the heaps again only when one changed.
                const uint64_t changes = g_allocationChanges.load(std::memory_order_acquire);
                if (changes == plannedChanges)
                    return;
                plannedChanges = changes;
                allocations.clear();
                Scan(g_virtualHeap4K, Heap::Virtual4K, 0x00010000);
                Scan(g_virtualHeap64K, Heap::Virtual64K, 0x40000000);
                Scan(g_physicalHeap, Heap::Physical, 0x00010000);
                for (const auto range : imageRanges)
                    Allocation(uint32_t(range.begin), uint32_t(range.end - range.begin), Heap::Image);
                SliceAllocations(allocations, uint32_t(blockBytes), slices);
                allocations.clear();
            }

            void RecordCost(std::chrono::steady_clock::time_point start, const FrameCost& cost)
            {
                const double frameMs = lastFrame == std::chrono::steady_clock::time_point{}
                                           ? 0
                                           : std::chrono::duration<double, std::milli>(start - lastFrame).count();
                lastFrame = start;
                const double walkedMb = double(cost.walked) / double(1 << 20);
                if (costs)
                {
                    if (frameMs > 0)
                        costs->frame.Add(float(frameMs));
                    costs->hash.Add(float(cost.hashMs));
                    costs->plan.Add(float(cost.planMs));
                    costs->wait.Add(float(cost.waitMs));
                    costs->file.Add(float(cost.fileMs));
                    costs->walked.Add(float(walkedMb));
                }
                if (costFile)
                {
                    fprintf(costFile, "%llu\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.2f\t%d\n",
                        static_cast<unsigned long long>(frames), frameMs, cost.hashMs, cost.planMs, cost.waitMs,
                        cost.fileMs, walkedMb, cost.repaired ? 1 : 0);
                    // A game stopped from outside never reaches Finish: a window's lines at most are lost.
                    if (frames % 30 == 0)
                        fflush(costFile);
                }
            }

            void Hash()
            {
                {
                    std::lock_guard lock(g_renderOnlyMutex);
                    if (std::exchange(g_renderOnlyChanged, false))
                        for (const auto range : g_renderOnly)
                            AddSkip(skips, range);
                }
                const bool online = session && !session->ContinuingSolo();
                const bool fileHash = totals && frames % hashEvery == 0;
                if (!online && !fileHash)
                    return;
                const auto start = std::chrono::steady_clock::now();
                FrameCost cost;
                if (online)
                {
                    const uint64_t phase = frames % slices.size();
                    if (phase == 0)
                    {
                        if (!Hosting() && Network().testDesync != 0 && frames == Network().testDesync)
                            BreakState();
                        // The window that just ended: its hash goes out with the inputs, and is compared LateCheck
                        // frames later, when the other player's has come, so the game never holds for it. A window
                        // that saw a repair is not posted (both games repaired at the same frame).
                        if (windowFull && !discardWindow)
                        {
                            if (!session->PostHash(frames, CombineBlocks(windowBlocks), HostDigest()))
                            {
                                SessionExit();
                                return;
                            }
                            postedFrame = frames;
                            PortalCheckpoint(false);
                        }
                        discardWindow = false;
                        const auto planned = std::chrono::steady_clock::now();
                        PlanWindow();
                        cost.planMs = Since(planned);
                        windowBlocks.clear();
                        windowFull = false;
                    }
                    else if (phase == LateCheck && postedFrame)
                    {
                        NetworkWait waiting;
                        bool repaired = false;
                        const auto waited = std::chrono::steady_clock::now();
                        if (!session->CheckPostedHash(std::exchange(postedFrame, 0), repaired))
                        {
                            SessionExit();
                            return;
                        }
                        cost.waitMs = Since(waited);
                        cost.repaired = repaired;
                        if (repaired)
                            fprintf(stderr,
                                "[netplay] cost: the repair held the game %.1f ms: list %.1f ms, apply %.1f ms, "
                                "verify %.1f ms, the rest the transfer\n",
                                cost.waitMs, listMs, applyMs, verifyMs);
                        // The window's first frames were hashed before the repair.
                        if (repaired)
                        {
                            // Equal digests kept the host objects equal: the copied headers must match them.
                            if (const uint32_t header = Network().testDesync ? DispatcherHeaderApart() : 0)
                                fprintf(stderr,
                                    "[netplay] test: after the repair the header at %08x is apart from its object\n",
                                    header);
                            windowBlocks.clear();
                            discardWindow = true;
                        }
                        else
                            PortalCheckpoint(true);
                    }
                    const auto sliced = std::chrono::steady_clock::now();
                    HashAllocations(slices[phase], skips, windowBlocks, uint32_t(blockBytes));
                    cost.hashMs = Since(sliced);
                    for (const auto& allocation : slices[phase])
                        cost.walked += allocation.bytes.size();
                    windowFull = phase + 1 == slices.size();
                }
                if (!fileHash)
                {
                    if (online)
                        RecordCost(start, cost);
                    const double ms =
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                    totalMs += ms;
                    maxMs = std::max(maxMs, ms);
                    ++hashed;
                    return;
                }
                const auto filed = std::chrono::steady_clock::now();
                const uint64_t total = TotalHash();
                cost.fileMs = Since(filed);
                cost.walked += walkedBytes;
                if (online)
                    RecordCost(start, cost);
                {
                    if (fprintf(totals, "%llu %016llx %016llx\n", static_cast<unsigned long long>(frames),
                            static_cast<unsigned long long>(total), static_cast<unsigned long long>(HostDigest())) < 0)
                        Refuse("hash totals write failed");
                    if (sidecar)
                        WriteBlocks(sidecar);
                    if (fflush(totals) != 0 || (sidecar && fflush(sidecar) != 0))
                        Refuse("hash output flush failed");
                }
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                totalMs += ms;
                maxMs = std::max(maxMs, ms);
                ++hashed;
            }
        };
    }

    void PrepareSessionSetup()
    {
        static std::once_flag checked;
        std::call_once(checked, [] {
            if (!Network().enabled)
                return;
            std::error_code error;
            std::filesystem::remove(std::filesystem::path(PortalSessionFolder()) / "online-ended.txt", error);
            if (!Network().error.empty())
                SessionRefuse(Network().error.c_str(), Network().errorReason);
        });
    }

    OnlineStatus SessionStatus()
    {
        if (auto* session = g_activeSession.load(std::memory_order_acquire))
            return session->Stats();
        return {};
    }
    EndReason SessionEndReason() { return g_endReason.load(std::memory_order_acquire); }
    const char* SessionEndMessage() { return SessionEndReason() == EndReason::None ? "" : g_endMessage.data(); }
    void SetMenuOpen(bool open)
    {
        if (auto* session = g_activeSession.load(std::memory_order_acquire))
            session->SetMenuOpen(open);
    }
    void SkipRenderOnly(uint32_t begin, uint32_t end)
    {
        std::lock_guard lock(g_renderOnlyMutex);
        if (AddSkip(g_renderOnly, { begin, end }))
        {
            g_renderOnlyChanged = true;
            fprintf(stderr, "[netplay] render-only memory left out of the state check: %08x-%08x\n", begin, end);
        }
    }

    void ContinueAlone()
    {
        if (auto* session = g_activeSession.load(std::memory_order_acquire))
            session->ContinueAlone();
    }
    void KeepWaiting()
    {
        if (auto* session = g_activeSession.load(std::memory_order_acquire))
            session->KeepWaiting();
    }
    void PlayTogetherAgain()
    {
        if (!WriteReplayFile(PortalSessionFolder()))
            fprintf(stderr, "[netplay] cannot write online-replay.txt\n");
        fprintf(stderr, "[netplay] the player chose to play together again: quitting to the launcher\n");
        LeaveSession();
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    std::string OtherPlayerName() { return profiles::Current()[Hosting() ? 1 : 0].name; }
    void LeaveSession()
    {
        g_leftLocally = true;
        if (auto* session = g_activeSession.load(std::memory_order_acquire))
            session->Stop();
        ExitSession({ EndReason::Quit });
    }
    bool QueuePortalEvents(std::span<const PortalEvent> events)
    {
        std::lock_guard lock(g_pendingMutex);
        if (SessionEndReason() != EndReason::None || events.empty() || !events.back().last ||
            events.size() > MaxFrameEvents - g_pending.count)
            return false;
        std::copy(events.begin(), events.end(), g_pending.events.begin() + g_pending.count);
        g_pending.count += events.size();
        return true;
    }

#ifdef ARKEYAN_NETPLAY_TRACE
    uint32_t ProbeFrame() { return g_frame.load(std::memory_order_relaxed); }
#endif

    void SetTimeStampBundle(uint32_t address)
    {
        g_bundle.store(address, std::memory_order_release);
        if (Cooperative())
            g_clock.SetAdvanceHook(WriteBundle);
        WriteBundle();
    }

    void OnFrame(uint32_t presentInterval)
    {
        static Probe probe;
        std::unique_lock lock(probe.mutex);
        const auto park = [&] {
            if (SessionEndReason() == EndReason::None || SessionContinues())
                return;
            lock.unlock();
            NetworkWait waiting;
            static std::mutex mutex;
            static std::condition_variable stopped;
            std::unique_lock waitLock(mutex);
            stopped.wait(waitLock, [] { return false; });
        };
        park();
        if (probe.finished)
            return;
        if (Network().testSlowMs)
            std::this_thread::sleep_for(std::chrono::milliseconds(Network().testSlowMs));
        if (probe.events && !probe.events->EndFrame(probe.frames))
            Refuse("event log write failed");
#ifdef ARKEYAN_NETPLAY_TRACE
        if (g_trace)
            g_trace->EndFrame(ProbeFrame());
#endif
        g_clock.Advance(presentInterval);
        WriteBundle();
        probe.Latch();
        park();
        ++probe.frames;
#ifdef ARKEYAN_NETPLAY_TRACE
        g_frame.store(uint32_t(probe.frames), std::memory_order_relaxed);
#endif
        probe.Hash();
        park();
    }

    void Finish()
    {
        if (Online())
        {
            if (auto* session = g_activeSession.load(std::memory_order_acquire))
                session->Stop();
            ExitSession({ EndReason::Quit });
        }
        if (!g_probe.load(std::memory_order_acquire))
            PortalFinishOnline();
        if (Probe* probe = g_probe.load(std::memory_order_acquire))
        {
            std::lock_guard lock(probe->mutex);
            probe->Finish();
#ifdef ARKEYAN_NETPLAY_TRACE
            FinishTrace(ProbeFrame());
#endif
        }
#ifdef ARKEYAN_NETPLAY_TRACE
        else
            FinishTrace(ProbeFrame());
#endif
    }

    bool LatchedConnected(int user)
    {
        std::lock_guard lock(g_inputMutex);
        uint32_t ignored;
        return g_latch.Get(user, ignored).connected;
    }

    bool ReadPad(int user, GamepadState& state, uint32_t& packet)
    {
        if (Enabled())
        {
            std::lock_guard lock(g_inputMutex);
            const Pad pad = g_latch.Get(user, packet);
            state = pad.state;
            return pad.connected;
        }
        if (!GamepadConnected(user))
            return false;
        state = GetGamepad(packet, user);
        return true;
    }
}
