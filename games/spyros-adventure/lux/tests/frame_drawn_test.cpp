// The wait for a sent frame to be drawn (games/spyros-adventure/lux/frame_drawn.h), online: it hands over to the job that draws, and
// gives up in guest time when the frame is never drawn. No game needed: ./ArkeyanFrameDrawnTest
#include "../frame_drawn.h"
#include <cstdio>
#include <cstdlib>

namespace
{
    void Check(bool condition, const char* message)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", message);
            std::_Exit(1); // at once: the other context may wait for a baton this thread will never pass
        }
    }

    // The guest time the wait took, with a job that draws the frame, or one that ends without drawing it.
    uint64_t Wait(bool draws)
    {
        netplay::Clock clock;
        netplay::Scheduler scheduler(clock);
        const auto game = scheduler.Register();
        const auto job = scheduler.Register();
        std::atomic<uint32_t> drawn{ 0 };
        std::thread worker([&] {
            scheduler.Enter(job);
            if (draws)
                drawn.fetch_add(1);
            scheduler.Exit();
        });
        scheduler.Enter(game);
        lux::WaitFrameDrawn(drawn, 1, scheduler, clock);
        Check((drawn.load() == 1) == draws, "the job that draws runs while the game thread waits");
        lux::WaitFrameDrawn(drawn, drawn.load(), scheduler, clock);
        scheduler.Exit();
        worker.join();
        return clock.Elapsed();
    }
}

int main()
{
    Check(Wait(true) == 0, "a drawn frame costs no guest time");
    Check(Wait(false) == 1'000'000, "a frame never drawn is given up after 100 ms of guest time");

    netplay::Clock clock;
    netplay::Scheduler offline(clock, false);
    std::atomic<uint32_t> drawn{ 0 };
    std::thread worker([&] { drawn.fetch_add(1); });
    lux::WaitFrameDrawn(drawn, 1, offline, clock);
    worker.join();
    Check(clock.Elapsed() == 0, "off line the guest clock is left alone");
    puts("frame_drawn_test: PASS");
}
