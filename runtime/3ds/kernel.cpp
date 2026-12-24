#include "kernel.h"
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <thread>

namespace ctr
{
    namespace
    {
        constexpr uint64_t TickRate = 268111856; // the ARM11's clock, which GetSystemTick counts

        __attribute__((format(printf, 1, 2))) void Log(const char* format, ...)
        {
            va_list arguments;
            va_start(arguments, format);
            fprintf(stderr, "[3ds] ");
            vfprintf(stderr, format, arguments);
            fputc('\n', stderr);
            va_end(arguments);
        }
    }

    Kernel::Kernel(uint8_t* base) : m_base(base)
    {
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x02, 0x1D); // kernel 2.29: the release the header asks for
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x03, 2);
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x14, 1); // a retail console
        arm::Store<uint32_t>(m_base, ConfigMemory + 0x40, ApplicationMemory);
    }

    uint32_t Kernel::Open(std::string kind, std::string name)
    {
        const uint32_t handle = m_nextHandle++;
        m_handles[handle] = { std::move(kind), std::move(name) };
        return handle;
    }

    const Kernel::Object* Kernel::Find(uint32_t handle) const
    {
        const auto it = m_handles.find(handle);
        return it == m_handles.end() ? nullptr : &it->second;
    }

    std::string Kernel::GuestString(uint32_t address, uint32_t limit) const
    {
        std::string text;
        for (uint32_t i = 0; i < limit; i++)
        {
            const char c = char(arm::Load<uint8_t>(m_base, address + i));
            if (c == 0)
                break;
            text += c;
        }
        return text;
    }

    Kernel::Outcome Kernel::Call(ArmContext& ctx, uint32_t number)
    {
        uint32_t* r = ctx.r;
        switch (number)
        {
        case 0x01: // ControlMemory(operation, address, address 2, size, permissions) -> address
        {
            // The whole address space is there already, zeroed: committing is choosing the address.
            const uint32_t operation = r[0] & 0xFF, linear = r[0] & 0x10000, size = r[3];
            Log("ControlMemory(%08X, %08X, %08X, %08X, %u)", r[0], r[1], r[2], r[3], r[4]);
            if (operation == 3 && linear)
            {
                if (size > LinearEnd - m_linearNext)
                {
                    r[0] = InvalidAddress;
                    break;
                }
                r[1] = m_linearNext;
                m_linearNext += (size + 0xFFF) & ~0xFFFu;
            }
            else if (operation == 3 && (r[1] < HeapBase || r[1] >= HeapEnd || size > HeapEnd - r[1]))
            {
                r[0] = InvalidAddress;
                break;
            }
            // Else a commit at the address asked for, which r1 holds already; free, map and protect change nothing.
            r[0] = Success;
            break;
        }
        case 0x13: // CreateMutex(locked) -> handle
            Log("CreateMutex(%u)", r[1]);
            r[1] = Open("mutex");
            r[0] = Success;
            break;
        case 0x14: // ReleaseMutex(handle)
        case 0x18: // SignalEvent(handle)
        case 0x19: // ClearEvent(handle)
            r[0] = Find(r[0]) ? Success : InvalidHandle;
            break;
        case 0x17: // CreateEvent(reset type) -> handle
            r[1] = Open("event");
            r[0] = Success;
            Log("CreateEvent -> %08X", r[1]);
            break;
        case 0x21: // CreateAddressArbiter() -> handle
            r[1] = Open("arbiter");
            r[0] = Success;
            Log("CreateAddressArbiter -> %08X", r[1]);
            break;
        case 0x22: // ArbitrateAddress(arbiter, address, type, value, nanoseconds low, high)
        {
            // Signal (0) wakes nobody: one thread so far. A wait (1-4) happens when the word is below the value, 2 and 4
            // decrementing it first; with no other thread to change the word, it is over at once.
            const uint32_t type = r[2];
            if (Find(r[0]) == nullptr || type > 4)
            {
                r[0] = Find(r[0]) == nullptr ? InvalidHandle : NotImplemented;
                break;
            }
            const int32_t value = int32_t(arm::Load<uint32_t>(m_base, r[1]));
            const bool waits = type != 0 && value < int32_t(r[3]);
            if (waits && (type == 2 || type == 4))
                arm::Store<uint32_t>(m_base, r[1], uint32_t(value - 1));
            if (waits)
                Log("ArbitrateAddress(%08X): a wait for another thread (%d < %d), over at once", r[1], value,
                    int32_t(r[3]));
            r[0] = waits && type >= 3 ? Timeout : Success;
            break;
        }
        case 0x0A: // SleepThread(nanoseconds, low then high)
            std::this_thread::sleep_for(std::chrono::nanoseconds(int64_t(uint64_t(r[1]) << 32 | r[0])));
            break;
        case 0x27: // DuplicateHandle(handle) -> handle
            if (r[1] == CurrentThread || r[1] == CurrentProcess)
                r[1] = Open(r[1] == CurrentThread ? "thread" : "process");
            else if (const Object* original = Find(r[1]))
                r[1] = Open(original->kind, original->name);
            else
            {
                r[0] = InvalidHandle;
                break;
            }
            r[0] = Success;
            break;
        case 0x23: // CloseHandle(handle)
            r[0] = m_handles.erase(r[0]) ? Success : InvalidHandle;
            break;
        case 0x28: // GetSystemTick() -> ticks, low then high
        {
            static const auto start = std::chrono::steady_clock::now();
            const auto elapsed = std::chrono::steady_clock::now() - start;
            const uint64_t ticks = uint64_t(std::chrono::duration<double>(elapsed).count() * TickRate);
            r[0] = uint32_t(ticks);
            r[1] = uint32_t(ticks >> 32);
            break;
        }
        case 0x2D: // ConnectToPort(name) -> session handle
        {
            const std::string name = GuestString(r[1], 12);
            r[1] = Open("port", name);
            r[0] = Success;
            Log("ConnectToPort(\"%s\") -> %08X", name.c_str(), r[1]);
            break;
        }
        case 0x32: // SendSyncRequest(session): the command is in this thread's IPC buffer
        {
            const Object* session = Find(r[0]);
            if (session == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            const uint32_t header = arm::Load<uint32_t>(m_base, ctx.tls + 0x80);
            Log("SendSyncRequest(%08X, \"%s\"), command %08X", r[0], session->name.c_str(), header);
            if (session->name == "srv:")
            {
                char reason[64];
                snprintf(reason, sizeof(reason), "the first request to srv:, command %08X", header);
                m_stopReason = reason;
                return Outcome::Stop;
            }
            r[0] = NotImplemented;
            break;
        }
        case 0x35: // GetProcessId(process) -> id
            r[1] = 0x24;
            r[0] = Success;
            break;
        case 0x37: // GetThreadId(thread) -> id
            r[1] = 1;
            r[0] = Success;
            break;
        case 0x38: // GetResourceLimit(process) -> handle
            r[1] = Open("limit");
            r[0] = Success;
            Log("GetResourceLimit -> %08X", r[1]);
            break;
        case 0x3A: // GetResourceLimitCurrentValues(values, limit, names, count)
            for (uint32_t i = 0; i < r[3] && i < 16; i++)
                arm::Store<uint64_t>(m_base, r[0] + i * 8, 0);
            r[0] = Find(r[1]) ? Success : InvalidHandle;
            break;
        case 0x03: // ExitProcess()
            m_stopReason = "the program exited";
            return Outcome::Exit;
        case 0x3C: // Break(reason)
            m_stopReason = "the program broke into the debugger, reason " + std::to_string(r[0]);
            return Outcome::Exit;
        default:
            Log("svc 0x%02X is not answered (r0 %08X r1 %08X r2 %08X r3 %08X, from before %08X)", number, r[0], r[1],
                r[2], r[3], r[14]);
            r[0] = NotImplemented;
            break;
        }
        return Outcome::Continue;
    }
}
