#pragma once

// Horizon's kernel as a 3DS program calls it (svc), answered by the host: memory, handles, synchronisation objects, the
// connection to a service's port and its requests. What each system call takes and gives: docs/runtime/3ds/kernel.md.
#include "arm_context.h"
#include <cstdint>
#include <map>
#include <string>

namespace ctr
{
    // The address space's fixed places.
    constexpr uint32_t CodeBase = 0x00100000;
    constexpr uint32_t HeapBase = 0x08000000, HeapEnd = 0x10000000;
    constexpr uint32_t StackTop = 0x10000000; // the main thread's stack ends here
    constexpr uint32_t LinearBase = 0x14000000, LinearEnd = 0x1C000000;
    constexpr uint32_t ConfigMemory = 0x1FF80000, SharedPage = 0x1FF81000;
    constexpr uint32_t ThreadLocalBase = 0x1FF82000, ThreadLocalSize = 0x200; // one per thread; IPC at +0x80
    constexpr uint32_t CurrentThread = 0xFFFF8000, CurrentProcess = 0xFFFF8001;

    // Result codes.
    constexpr uint32_t Success = 0;
    constexpr uint32_t NotImplemented = 0xF8C007F4;
    constexpr uint32_t InvalidHandle = 0xD8E007F7;
    constexpr uint32_t InvalidAddress = 0xE0E01BF5;
    constexpr uint32_t Timeout = 0x09401BFE;

    constexpr uint32_t ApplicationMemory = 0x04000000; // an original 3DS's 64 MB for the application

    class Kernel
    {
    public:
        enum class Outcome
        {
            Continue,
            Stop, // the first request to the service manager: as far as the host goes so far
            Exit, // the program ended itself, or broke into a debugger
        };

        // Fills the configuration memory the program reads (its memory size, the console's kind, the kernel version).
        explicit Kernel(uint8_t* base);

        // svc #number with ctx's registers in, its results written back to them.
        Outcome Call(ArmContext& ctx, uint32_t number);

        const std::string& StopReason() const { return m_stopReason; }

    private:
        struct Object
        {
            std::string kind; // "port", "mutex", "event", "arbiter", "limit"
            std::string name; // a port's
        };

        uint8_t* m_base;
        std::map<uint32_t, Object> m_handles;
        uint32_t m_nextHandle = 0x10;
        uint32_t m_linearNext = LinearBase;
        std::string m_stopReason;

        uint32_t Open(std::string kind, std::string name = {});
        const Object* Find(uint32_t handle) const;
        std::string GuestString(uint32_t address, uint32_t limit) const;
    };
}
