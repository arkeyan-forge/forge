#pragma once

// What any file of the runtime uses to report a problem in the game log. In a header: the tests that compile such a file
// need no log.cpp.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace logproblem
{
    [[gnu::format(printf, 3, 0)]] inline void Print(
        const char* tag, const char* level, const char* format, va_list values)
    {
        // One write: a line of another thread never lands inside it.
        char text[1024];
        const int start = std::max(0, snprintf(text, sizeof(text), "[%s] %s: ", tag, level));
        vsnprintf(text + start, sizeof(text) - size_t(start), format, values);
        fprintf(stderr, "%s\n", text);
    }

    // LogInit's: says how the run ended and waits for the log's copy. Null in a program without a log.
    inline void (*g_ending)(int code) = nullptr;
}

// A problem, which the summary of a report lists: "[gpu] ERROR: ...", "[gpu] WARNING: ...". `tag` without its brackets,
// `format` without the line's end.
[[gnu::format(printf, 2, 3)]] inline void LogError(const char* tag, const char* format, ...)
{
    va_list values;
    va_start(values, format);
    logproblem::Print(tag, "ERROR", format, values);
    va_end(values);
}

[[gnu::format(printf, 2, 3)]] inline void LogWarning(const char* tag, const char* format, ...)
{
    va_list values;
    va_start(values, format);
    logproblem::Print(tag, "WARNING", format, values);
    va_end(values);
}

// The end of the process under the game's running threads (no atexit handler, no static destructor), said in the log.
[[noreturn]] inline void LogExit(int code)
{
    if (logproblem::g_ending != nullptr)
        logproblem::g_ending(code);
    fflush(nullptr);
    std::_Exit(code);
}
