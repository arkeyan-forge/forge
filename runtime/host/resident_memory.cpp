// machine::ReadResident, apart from machine_state.cpp: the renderer's [perf] line uses it too, in every program that
// links ArkeyanRecompGpu.
#include "host/machine_state.h"
#ifdef __APPLE__
#include <mach/mach.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

uint64_t machine::ReadResident(bool& known)
{
    known = false;
#ifdef __APPLE__
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
    {
        known = true;
        return info.resident_size;
    }
#elif defined(_WIN32)
#if !defined(PLUME_D3D12_COREWINDOW)
    PROCESS_MEMORY_COUNTERS info{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &info, sizeof(info)))
    {
        known = true;
        return info.WorkingSetSize;
    }
#endif
#else
    int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        char text[128]{};
        ssize_t size = read(fd, text, sizeof(text) - 1);
        close(fd);
        unsigned long long pages = 0, resident = 0;
        long pageSize = sysconf(_SC_PAGESIZE);
        if (size > 0 && pageSize > 0 && sscanf(text, "%llu %llu", &pages, &resident) == 2)
        {
            known = true;
            return resident * uint64_t(pageSize);
        }
    }
#endif
    return 0;
}
