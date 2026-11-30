// One job on its own thread, beside the install's steps (the compiler download during the disc steps).
#pragma once

#include <atomic>
#include <exception>
#include <functional>
#include <thread>
#include <utility>

// Runs a job on a thread at once. Wait() joins it and rethrows its exception; destroying it before then sets the
// job's stop flag and joins, so a failed install does not leave the job running into the process's exit.
class BackgroundTask
{
public:
    using Job = std::function<void(const std::atomic<bool>& stop)>;

    explicit BackgroundTask(Job job)
        : thread_([this, job = std::move(job)]() {
              try
              {
                  job(stop_);
              }
              catch (...)
              {
                  error_ = std::current_exception();
              }
          })
    {}
    BackgroundTask(const BackgroundTask&) = delete;
    BackgroundTask& operator=(const BackgroundTask&) = delete;

    ~BackgroundTask()
    {
        stop_ = true;
        if (thread_.joinable())
            thread_.join();
    }

    void Wait()
    {
        if (thread_.joinable())
            thread_.join();
        // join() orders the thread's write of error_ before this read.
        if (std::exception_ptr error = std::exchange(error_, nullptr))
            std::rethrow_exception(error);
    }

private:
    std::atomic<bool> stop_{ false };
    std::exception_ptr error_;
    std::thread thread_; // last: starts after stop_ and error_ exist
};
