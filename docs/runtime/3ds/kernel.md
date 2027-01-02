# The 3DS host's kernel: threads, memory, handles and the system calls

> **Purpose:** how does a translated 3DS program start on the host, and what does each system call get back? · **Status:** current (2026-12-29) · **Tags:** none

Code: [`3ds/kernel.{h,cpp}`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/kernel.cpp) (the system calls),
[`3ds/main.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/main.cpp) (a game's program). Test: `ArkeyanCtrKernelTest`. The services the
program asks for: [services.md](services.md).

## Running it
```sh
build/tools/recompilers/armrecomp/ArkeyanArmRecomp --3ds private/3ds/<id>/code.bin private/3ds/<id>/exheader.bin private/3ds/<id>/arm
cmake -B build -DARKEYAN_SSA_3DS_ARM_DIR=$PWD/private/3ds/ssa_3ds/arm && ninja -C build ArkeyanSpyro3ds
build/ArkeyanSpyro3ds <decrypted game.3ds, .cci, .cia or .cxi>
```
The program's files come from [ArkeyanCtrTest](containers.md); the translation from [ArmRecomp](../../tools/toolchain/armrecomp.md#a-3ds-program).
The program checks that the game file's `.code` is the one translated (text address and size), reserves 4 GiB,
copies `.code` to `0x00100000` (BSS zeroed past it), protects the first 64 KiB against null pointers and runs the
entry. Exit codes: 0 when the window is closed or `ARKEYAN_3DS_SECONDS` is over, 1 when the game file cannot be used, 3
on a call to no function, a trap, `ExitProcess` or `Break`.

## The address space
| Address | What |
|---|---|
| `0x00100000` | text, then read-only data, data and BSS, each on its own pages (the extended header's addresses) |
| `0x08000000`-`0x10000000` | the heap: `ControlMemory` commits where the program asks |
| `0x10000000` | the main thread's stack top (`sp` at the entry) |
| `0x14000000`-`0x1C000000` | the linear heap: the kernel picks the address, page by page from the start; `0x30000000`-`0x38000000` for a program whose header asks for kernel 2.44 or later (Racing, 2.48) |
| `0x1FF80000` | configuration memory |
| `0x1FF81000` | the shared page (zero so far) |
| `0x1FF82000` | the thread's local storage (`ctx.tls`), its IPC command at `+0x80` |

Configuration memory, read before the heap is set up: the application's memory size at `+0x40` (64 MB, an original
3DS: the program sizes its heap from it, and asks for nearly 4 GB when it is zero), the console's kind at `+0x14`
(1: retail), the kernel version at `+0x02`/`+0x03` (2.29).

## Threads
Each guest thread is a host thread, but one runs at a time, as on the one core Horizon gives an application: the
ready thread of best priority (lowest number, first come among equals) takes the core when the running one waits,
sleeps, exits or makes a better one ready (checked as each system call starts and ends): a thread a signal wakes runs
before the one that signalled goes on when its priority is better, and a new thread is ready at once. A thread
preempted that way keeps its turn before the others of its priority: Giants sets a loader's "running" flag just after
creating it, and a loader run in between finished before the flag was set, which then stayed, the loading screen
forever. A thread blocked in a wait gives the core up and takes it back when woken. A timeout of 2^62 ns or more never
ends. `ExitThread` leaves the translated frames by a `longjmp` to `Kernel::Run`, so the host thread ends too: a game
makes some ten threads at each loading.

Each host thread sleeps on its own condition variable until it holds its core. Whoever changes an object (a signal, a
release, an exit) ends the waits this allows, best priority first, taking the object for the waiter: a one-shot event
belongs to the thread it woke, even before that thread runs. `Reschedule` then hands a free core to the best ready
thread and wakes that one alone, or sets the running thread's `ctx.preempt` when a better one is ready; a system call
that finds `preempt` clear does not take the kernel's lock for the scheduler. Only a thread waiting on a timer or with
a timeout wakes by itself. Waking every thread at each change cost most of the host's CPU. CPU seconds of the process
over 25 s, from 15 s after the start, before and after (Windows, 2026-12-29): Swap Force 60 and 6 to 10, Trap Team 62
and 5 to 16 (two runs each after, on a busy computer).

A thread that makes no system call is preempted at its next loop turn: the translated code of a console's program
checks `ctx.preempt` at each backward branch, which the kernel sets when a thread of better priority wants the core,
and yields (`ArmSystemCall(ctx, ArmYield)`). SuperChargers Racing's world thread computes for seconds between system
calls; without it the main thread, woken from a 2 ms sleep, waited for it each time and the intro movie never went
past its first read.

A thread created for processor 1 runs on the system core, beside the application's, as on the console: each core has
its running thread and its queue. Racing creates most of its workers there, at a priority below its world thread's.

## The system calls
Arguments and results in the registers, as the translated `svc` hands them over (`r0` the result code).

| svc | Call | Answer |
|---|---|---|
| `0x01` | `ControlMemory` | heap: commit at the address asked; linear (`0x10000`): the next pages; map (4) copies the original to the mirror, unmap (5) copies it back |
| `0x02` | `QueryMemory` | the region holding the address |
| `0x03`, `0x3C` | `ExitProcess`, `Break` | stop, exit code 3 |
| `0x08`, `0x09` | `CreateThread`, `ExitThread` | a host thread under the scheduler; 63 thread-local slots: an ended thread keeps its slot until its last handle is closed, then the next thread gets it cleared (Racing makes more than 63 threads before its first race) |
| `0x0A`-`0x0C`, `0x11` | `SleepThread`, priorities, `GetProcessorID` | as on the console; a sleep of 0 lets the others run, of a lower priority too |
| `0x13`-`0x1D` | mutexes, semaphores, events, timers | the objects, their reset types and their waits |
| `0x1E`-`0x20` | memory blocks | the shared memory the services hand out, mapped where asked |
| `0x21`, `0x22` | address arbiters | signal and wait, with timeouts |
| `0x23`, `0x27` | `CloseHandle`, `DuplicateHandle` | |
| `0x24`, `0x25` | `WaitSynchronization1`, `N` | any or all, with timeouts |
| `0x28` | `GetSystemTick` | the host's clock at 268,111,856 ticks a second |
| `0x2A`-`0x2C`, `0x35`-`0x3A` | system, process, thread and resource-limit queries | fixed values; `GetProcessInfo` 20: `0x20000000` less the linear heap's address, what the SDK adds to a linear address for the GPU (all of Racing's draws faulted with 0) |
| `0x2D`, `0x32` | `ConnectToPort`, `SendSyncRequest` | the request handed to the service ([services.md](services.md)) |
| `0x3D`, `0x52`-`0x54` | debug output, caches | logged; nothing to do on the host |
| any other | | logged, "not implemented" |

## Measures
Spyro's Adventure (Europe, 2026-12-24): 21 threads by the opening movie, its sound thread at priority 32 woken by the
DSP's frames ([services.md](services.md#measures)).

SuperChargers Racing (Europe, 2026-12-25): more than 30 threads by its intro movie, most on core 1; the movie decoder
runs at priority 49 on core 0.
