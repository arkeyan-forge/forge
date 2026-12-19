// Test of AsyncPortal (host/portal_async.h) with a fake device (host/portal_stall.h): the game-side calls return at
// once whatever the device does, and the reopen attempts back off. Run with no arguments; exit code 0 = pass.
#include "host/portal_async.h"
#include "host/portal_stall.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>
#endif

namespace
{
    int g_checks;
    int g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    using Clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    using std::chrono::seconds;

    double Ms(Clock::duration duration) { return std::chrono::duration<double, std::milli>(duration).count(); }

    // Polls like the title (one read, then one write, every 12 ms) for `duration`; returns the slowest call in ms.
    double PollLikeTheTitle(AsyncPortal& portal, milliseconds duration, int* reports = nullptr)
    {
        double slowest = 0;
        const uint8_t status[] = { 'S' };
        for (Clock::time_point end = Clock::now() + duration; Clock::now() < end;)
        {
            Clock::time_point start = Clock::now();
            uint8_t report[32];
            if (portal.IsConnected() && portal.Read(report, sizeof(report)) > 0 && reports != nullptr)
                (*reports)++;
            portal.Write(status, sizeof(status));
            slowest = std::max(slowest, Ms(Clock::now() - start));
            std::this_thread::sleep_for(milliseconds(12));
        }
        return slowest;
    }

    // The first Windows PC: writes block for 1 s, then fail and close the portal.
    void TestFailingWrites()
    {
        auto device = std::make_unique<StallingPortal>(milliseconds(1000), true, milliseconds(0));
        StallingPortal& fake = *device;
        AsyncPortal portal(std::move(device), false, { milliseconds(200), milliseconds(500), milliseconds(2) });
        double slowest = PollLikeTheTitle(portal, milliseconds(3500));
        fprintf(stderr, "failing writes: slowest game-side call %.3f ms, %d opens, %d writes\n", slowest,
            fake.opens.load(), fake.writes.load());
        // Far under the device's 1 s stalls, and over a busy machine's preemptions.
        CHECK(slowest < 100);
        // Open at 0, write fails at 1 s, reopen 0.2 s later, fails at 2.2 s, reopen 0.4 s later: 3 opens in 3.5 s.
        CHECK(fake.opens == 3);
        CHECK(fake.writes == 3);
    }

    // Every write fails and closes it; it opens again only when the test lets it, so the test reads each wait before
    // the next attempt however late its thread runs.
    class GatedPortal final : public PortalBackend
    {
    public:
        const char* Name() const override { return "gated"; }
        bool IsConnected() override
        {
            while (!m_open && opensAllowed <= 0)
                std::this_thread::sleep_for(milliseconds(1));
            if (!m_open)
                opensAllowed--;
            m_open = true;
            return true;
        }
        bool IsOpen() override { return m_open; }
        bool Write(const uint8_t*, size_t) override
        {
            m_open = false;
            return false;
        }
        size_t Read(uint8_t*, size_t) override { return 0; }
        std::atomic<int> opensAllowed{ 1 };

    private:
        std::atomic<bool> m_open{ false };
    };

    // Backoff: 2x per failed attempt up to the maximum.
    void TestBackoff()
    {
        auto device = std::make_unique<GatedPortal>();
        GatedPortal& fake = *device;
        AsyncPortal portal(std::move(device), false, { milliseconds(20), milliseconds(100), milliseconds(1) });
        std::vector<long long> delays;
        const uint8_t status[] = { 'S' };
        for (Clock::time_point end = Clock::now() + seconds(30);
            Clock::now() < end && (delays.empty() || delays.back() < 100);)
        {
            if (portal.IsConnected())
                portal.Write(status, sizeof(status));
            long long delay = portal.RetryDelay().count();
            if (delay != 0 && (delays.empty() || delays.back() != delay))
            {
                delays.push_back(delay);
                fake.opensAllowed++;
            }
            std::this_thread::sleep_for(milliseconds(1));
        }
        fake.opensAllowed = 1 << 20; // the portal's thread may wait in IsConnected: let it reach its stop
        fprintf(stderr, "backoff:");
        for (long long delay : delays)
            fprintf(stderr, " %lld", delay);
        fprintf(stderr, " ms\n");
        CHECK((delays == std::vector<long long>{ 20, 40, 80, 100 }));
    }

    // A slow device that works: the game never waits, the portal stays connected and its reports come through.
    void TestSlowWrites()
    {
        auto device = std::make_unique<StallingPortal>(milliseconds(300), false, milliseconds(0));
        StallingPortal& fake = *device;
        AsyncPortal portal(std::move(device), false, { milliseconds(20), milliseconds(100), milliseconds(2) });
        int reports = 0;
        double slowest = PollLikeTheTitle(portal, milliseconds(1000), &reports);
        fprintf(stderr, "slow writes: slowest game-side call %.3f ms, %d writes, %d report(s)\n", slowest,
            fake.writes.load(), reports);
        CHECK(slowest < 100);
        CHECK(portal.IsConnected());
        CHECK(fake.opens == 1);
        CHECK(fake.writes >= 3);
        CHECK(reports == 1);
        CHECK(portal.RetryDelay().count() == 0);
    }

    // Not connected: writes are refused at once, nothing is queued for later.
    void TestDisconnected()
    {
        auto device = std::make_unique<StallingPortal>(milliseconds(0), true, milliseconds(60000));
        StallingPortal& fake = *device;
        fake.IsConnected(); // found once; the next scan is a minute away
        fake.Write(nullptr, 0);
        AsyncPortal portal(std::move(device), false, { milliseconds(20), milliseconds(100), milliseconds(1) });
        std::this_thread::sleep_for(milliseconds(50));
        const uint8_t status[] = { 'S' };
        CHECK(!portal.IsConnected());
        CHECK(!portal.Write(status, sizeof(status)));
        uint8_t report[32];
        CHECK(portal.Read(report, sizeof(report)) == 0);
    }

    // A real portal's pace: a status report every millisecond (its first one says a toy arrived in slot 0), each
    // command answered at once.
    class StreamingPortal final : public PortalBackend
    {
    public:
        const char* Name() const override { return "streaming"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override
        {
            std::lock_guard lock(m_mutex);
            m_answers.emplace_back(command, command + size);
            return true;
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            std::lock_guard lock(m_mutex);
            std::vector<uint8_t> next;
            if (!m_answers.empty())
            {
                next = m_answers.front();
                m_answers.erase(m_answers.begin());
                m_answered++;
                m_answerInFlight = true;
            }
            else
            {
                m_answerInFlight = false;
                if (Clock::now() - m_last >= milliseconds(1))
                {
                    m_last = Clock::now();
                    next = { 'S', uint8_t(m_first ? 3 : 1), 0, 0, 0, uint8_t(m_counter++), 1 };
                    m_first = false;
                }
            }
            const size_t size = std::min(next.size(), capacity);
            std::copy(next.begin(), next.begin() + long(size), report);
            return size;
        }
        int Reports()
        {
            std::lock_guard lock(m_mutex);
            return m_counter;
        }
        // The portal's thread queues what it read before it reads the device again.
        int AnswersQueued()
        {
            std::lock_guard lock(m_mutex);
            return m_answered - (m_answerInFlight ? 1 : 0);
        }

    private:
        std::mutex m_mutex;
        std::vector<std::vector<uint8_t>> m_answers;
        Clock::time_point m_last{};
        int m_counter = 0;
        int m_answered = 0;
        bool m_answerInFlight = false;
        bool m_first = true;
    };

    // A busy machine only delays them; a hang still fails the checks that follow.
    void WaitForReports(StreamingPortal& fake, int count)
    {
        for (const auto deadline = Clock::now() + seconds(30); fake.Reports() < count && Clock::now() < deadline;)
            std::this_thread::sleep_for(milliseconds(1));
    }

    // Answers before the status reports, which wait as one: the latest, with every change (issue #20, Giants' resets).
    void TestAnswersFirst()
    {
        auto device = std::make_unique<StreamingPortal>();
        StreamingPortal& fake = *device;
        AsyncPortal portal(std::move(device), true, { milliseconds(20), milliseconds(100), milliseconds(1) });
        // Waits for the reports rather than a fixed time: under emulation (Wine, the sanitizers) 60 ms gave fewer. One
        // more than the 22 checked: the 22nd is queued once the device is read again.
        WaitForReports(fake, 23);
        uint8_t report[32];
        // Sixty reports came; the one waiting still says the toy arrived (changed), and is the newest.
        CHECK(portal.Read(report, sizeof(report)) == 7 && report[0] == 'S' && report[1] == 3 && report[5] > 20);
        int answered = 0;
        for (uint8_t block = 1; block <= 20; block++)
        {
            const uint8_t query[] = { 'Q', 0x10, block };
            portal.Write(query, sizeof(query));
            std::this_thread::sleep_for(milliseconds(12));
            for (const auto deadline = Clock::now() + seconds(30);
                fake.AnswersQueued() < block && Clock::now() < deadline;)
                std::this_thread::sleep_for(milliseconds(1));
            // The title's next read is the answer, however many status reports came meanwhile.
            if (portal.Read(report, sizeof(report)) == 3 && report[0] == 'Q' && report[2] == block)
                answered++;
        }
        CHECK(answered == 20);
        WaitForReports(fake, fake.Reports() + 2);
        CHECK(portal.Read(report, sizeof(report)) == 7 && report[0] == 'S' && report[1] == 1);
    }

    // A Traptanium portal's speaker: the title streams a sound block every 4 ms, and this portal takes one every 8 ms.
    class SlowSpeakerPortal final : public PortalBackend
    {
    public:
        const char* Name() const override { return "speaker"; }
        bool IsConnected() override { return true; }
        bool TakesSound() override { return true; }
        bool WriteSound(const uint8_t*, size_t) override
        {
            std::this_thread::sleep_for(milliseconds(8));
            return true;
        }
        bool Write(const uint8_t* command, size_t size) override
        {
            std::lock_guard lock(m_mutex);
            m_answers.emplace_back(command, command + size);
            return true;
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            std::lock_guard lock(m_mutex);
            if (m_answers.empty())
                return 0;
            const size_t size = std::min(m_answers.front().size(), capacity);
            std::copy(m_answers.front().begin(), m_answers.front().begin() + long(size), report);
            m_answers.erase(m_answers.begin());
            return size;
        }

    private:
        std::mutex m_mutex;
        std::vector<std::vector<uint8_t>> m_answers;
    };

    // The title's queries keep their answers while the speaker streams faster than the portal takes it (a Wii Traptanium
    // portal froze and stopped answering when the sound filled the queue the commands shared).
    void TestSoundNeverDropsCommands()
    {
        AsyncPortal portal(
            std::make_unique<SlowSpeakerPortal>(), true, { milliseconds(20), milliseconds(100), milliseconds(1) });
        std::atomic<bool> streaming{ true };
        std::thread speaker([&] {
            const uint8_t block[32] = {};
            while (streaming)
            {
                portal.WriteSound(block, sizeof(block));
                std::this_thread::sleep_for(milliseconds(4));
            }
        });
        std::this_thread::sleep_for(milliseconds(500)); // the sound queue is full long before this
        int answered = 0;
        uint8_t report[32];
        for (uint8_t block = 1; block <= 20; block++)
        {
            const uint8_t query[] = { 'Q', 0x10, block };
            portal.Write(query, sizeof(query));
            // Generous: a dropped command is never answered, a busy machine only answers late.
            for (Clock::time_point end = Clock::now() + seconds(2); Clock::now() < end;)
            {
                if (portal.Read(report, sizeof(report)) == 3 && report[0] == 'Q' && report[2] == block)
                {
                    answered++;
                    break;
                }
                std::this_thread::sleep_for(milliseconds(1));
            }
        }
        streaming = false;
        speaker.join();
        CHECK(answered == 20);
    }
}

namespace
{
    // At exit: the commands queued go out before the device is let go (the deactivation must reach the portal).
    void TestDrain()
    {
        auto device = std::make_unique<StallingPortal>(milliseconds(30), false, milliseconds(0));
        StallingPortal& fake = *device;
        CHECK(fake.IsConnected());
        AsyncPortal portal(std::move(device), true, { milliseconds(200), milliseconds(500), milliseconds(2) });
        const uint8_t deactivate[] = { 'A', 0x00 };
        for (int i = 0; i < 3; i++)
            portal.Write(deactivate, sizeof(deactivate));
        CHECK(portal.Drain(milliseconds(1000)));
        CHECK(fake.writes == 3);
        // A device that never takes the command: the wait ends at its limit.
        auto stuck = std::make_unique<StallingPortal>(milliseconds(1000), false, milliseconds(0));
        CHECK(stuck->IsConnected());
        AsyncPortal slow(std::move(stuck), true, { milliseconds(200), milliseconds(500), milliseconds(2) });
        slow.Write(deactivate, sizeof(deactivate));
        const Clock::time_point start = Clock::now();
        CHECK(!slow.Drain(milliseconds(50)));
        CHECK(Ms(Clock::now() - start) < 500);
    }
}

int main()
{
#ifdef _WIN32
    timeBeginPeriod(1); // as PlatformInit does: Windows' default 15.6 ms waits stretch the 1 ms polls
#endif
    TestFailingWrites();
    TestBackoff();
    TestSlowWrites();
    TestDisconnected();
    TestAnswersFirst();
    TestSoundNeverDropsCommands();
    TestDrain();
    fprintf(stderr, "%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
