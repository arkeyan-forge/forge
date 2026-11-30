// BackgroundTask: the job runs beside the caller, Wait() hands back its exception, and dropping the task stops the job.
#include "background_task.h"
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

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

int main()
{
    using namespace std::chrono_literals;

    // The job's result is visible after Wait(), and it ran on another thread.
    {
        int value = 0;
        std::thread::id ran;
        BackgroundTask task([&](const std::atomic<bool>&) {
            ran = std::this_thread::get_id();
            value = 42;
        });
        task.Wait();
        CHECK(value == 42);
        CHECK(ran != std::this_thread::get_id());
        task.Wait(); // a second wait is a no-op
        CHECK(value == 42);
    }

    // The caller keeps working while the job runs.
    {
        std::atomic<bool> release{ false };
        std::atomic<bool> finished{ false };
        BackgroundTask task([&](const std::atomic<bool>&) {
            while (!release)
                std::this_thread::sleep_for(1ms);
            finished = true;
        });
        std::this_thread::sleep_for(20ms);
        CHECK(!finished);
        release = true;
        task.Wait();
        CHECK(finished);
    }

    // The job's exception comes back from Wait(), once.
    {
        BackgroundTask task([](const std::atomic<bool>&) { throw std::runtime_error("no compiler"); });
        std::string message;
        try
        {
            task.Wait();
        }
        catch (const std::runtime_error& error)
        {
            message = error.what();
        }
        CHECK(message == "no compiler");
        bool threwAgain = false;
        try
        {
            task.Wait();
        }
        catch (...)
        {
            threwAgain = true;
        }
        CHECK(!threwAgain);
    }

    // Dropping a running task (the install failed elsewhere) asks the job to stop and waits for it.
    {
        std::atomic<bool> sawStop{ false };
        auto start = std::chrono::steady_clock::now();
        {
            BackgroundTask task([&](const std::atomic<bool>& stop) {
                for (int i = 0; i < 10000 && !stop; i++)
                    std::this_thread::sleep_for(1ms);
                sawStop = stop.load();
            });
            std::this_thread::sleep_for(5ms);
        }
        CHECK(sawStop);
        CHECK(std::chrono::steady_clock::now() - start < 5s);
    }

    // A failed job that nobody waited for does not take the program down.
    {
        BackgroundTask task([](const std::atomic<bool>&) { throw std::runtime_error("ignored"); });
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
