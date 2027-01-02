// An ARM Linux program with no library (record_samples.py builds and runs it): reads samples, each a count and its
// words, runs each one from every state of sample_state.h and writes its checksum, 0xDEAD for one that faults.
#include "sample_state.h"

using namespace armsample;

extern "C"
{
    State g_in, g_out;
    uint32_t g_code[16] __attribute__((aligned(4096)));
    bool g_fault;
    void RunSample();
    void AfterSample();
    void SignalReturn();

    void* memset(void* to, int value, unsigned size)
    {
        for (unsigned i = 0; i < size; i++)
            static_cast<volatile char*>(to)[i] = char(value);
        return to;
    }
    void* memcpy(void* to, const void* from, unsigned size)
    {
        for (unsigned i = 0; i < size; i++)
            static_cast<volatile char*>(to)[i] = static_cast<const char*>(from)[i];
        return to;
    }
}

// Every register and the flags from g_in, the sample, and all of them to g_out.
asm(R"(
    .arm
    .globl RunSample
RunSample:
    push {r4-r11, lr}
    ldr r0, =g_in
    add r1, r0, #64
    vldmia r1!, {d0-d15}
    vldmia r1!, {d16-d31}
    ldr r1, [r0, #60]
    msr apsr_nzcvq, r1
    ldr lr, [r0, #56]
    ldm r0, {r0-r12}
    b g_code
    .globl AfterSample
AfterSample:
    push {r0-r12, lr}
    mrs r2, apsr
    ldr r0, =g_out
    str r2, [r0, #60]
    add r1, r0, #64
    vstmia r1!, {d0-d15}
    vstmia r1!, {d16-d31}
    pop {r1-r12}
    stmia r0!, {r1-r12}
    pop {r1, r2}
    str r1, [r0]
    str r2, [r0, #8]
    pop {r4-r11, pc}
    .ltorg
    .globl SignalReturn
SignalReturn:
    mov r7, #173
    svc 0
    .globl _start
_start:
    mov r0, sp
    bl Main
)");

namespace
{
    enum : long
    {
        Exit = 1,
        Read = 3,
        Write = 4,
        Protect = 125,
        SignalAction = 174,
        Map = 192,
        FlushCode = 0xF0002,
    };

    long Call(long number, long a, long b = 0, long c = 0, long d = 0, long e = 0, long f = 0)
    {
        register long r7 asm("r7") = number;
        register long r0 asm("r0") = a;
        register long r1 asm("r1") = b;
        register long r2 asm("r2") = c;
        register long r3 asm("r3") = d;
        register long r4 asm("r4") = e;
        register long r5 asm("r5") = f;
        asm volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
        return r0;
    }

    void OnFault(int, void*, uint32_t* context)
    {
        g_fault = true;
        context[23] = uint32_t(&AfterSample); // the saved pc
    }

    bool ReadAll(void* to, uint32_t size)
    {
        for (uint32_t got = 0; got < size;)
        {
            const long read = Call(Read, 0, long(to) + long(got), long(size - got));
            if (read <= 0)
                return false;
            got += uint32_t(read);
        }
        return true;
    }
}

extern "C" void Main()
{
    auto* memory = reinterpret_cast<uint8_t*>(Call(Map, Memory, MemorySize, 3, 0x32, -1, 0));
    if (uint32_t(memory) != Memory)
        Call(Exit, 1);
    Call(Protect, long(g_code), 4096, 7);
    uint32_t action[5] = { uint32_t(&OnFault), 0x44000004, uint32_t(&SignalReturn), 0, 0 };
    static const long signals[] = { 4, 7, 11 }; // SIGILL, SIGBUS, SIGSEGV
    for (const long signal : signals)
        Call(SignalAction, signal, long(action), 0, 8);

    uint32_t count, words[8];
    while (ReadAll(&count, 4) && count <= 8 && ReadAll(words, count * 4))
    {
        uint64_t sum = ChecksumStart;
        for (int state = 0; state < States && sum != 0xDEAD; state++)
        {
            Start(state, words, int(count), g_in, memory);
            for (uint32_t i = 0; i < count; i++)
                g_code[i] = words[i];
            g_code[count] = 0xEA000000 | ((uint32_t(&AfterSample) - uint32_t(&g_code[count]) - 8) >> 2 & 0xFFFFFF);
            Call(FlushCode, long(g_code), long(g_code + 16), 0);
            g_fault = false;
            RunSample();
            sum = g_fault ? 0xDEAD : Checksum(sum, g_out, memory);
        }
        Call(Write, 1, long(&sum), 8);
    }
    Call(Exit, 0);
}
