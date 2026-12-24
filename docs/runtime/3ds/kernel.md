# The 3DS host's kernel: from the entry to the first service request

> **Purpose:** how does a translated 3DS program start on the host, and what does each system call get back? · **Status:** current (2026-12-24) · **Tags:** none

Code: [`3ds/kernel.{h,cpp}`](../../../runtime/3ds/kernel.cpp) (the system calls),
[`3ds/main.cpp`](../../../runtime/3ds/main.cpp) (`ArkeyanCtrRuntime`). Test: `ArkeyanCtrKernelTest`. One thread, no
service yet: the program runs until its first request to the service manager (`srv:`), which the host logs before it
stops with exit code 0.

## Running it
```sh
build/tools/armrecomp/ArkeyanArmRecomp --3ds private/3ds/<id>/code.bin private/3ds/<id>/exheader.bin private/3ds/<id>/arm
cmake -B build -DARKEYAN_3DS_ARM_DIR=$PWD/private/3ds/<id>/arm && ninja -C build ArkeyanCtrRuntime
build/ArkeyanCtrRuntime <decrypted game.3ds, .cci, .cia or .cxi>
```
The program's files come from [ArkeyanCtrTest](containers.md); the translation from [ArmRecomp](../../tools/toolchain/armrecomp.md#a-3ds-program).
`ArkeyanCtrRuntime` checks that the game file's `.code` is the one translated (text address and size), reserves 4 GiB,
copies `.code` to `0x00100000` (BSS zeroed past it), protects the first 64 KiB against null pointers and runs the
entry. Exit codes: 0 at the first `srv:` request, 1 when the game file cannot be used, 3 on a call to no function, a trap, `ExitProcess` or `Break`.

## The address space
| Address | What |
|---|---|
| `0x00100000` | text, then read-only data, data and BSS, each on its own pages (the extended header's addresses) |
| `0x08000000`-`0x10000000` | the heap: `ControlMemory` commits where the program asks |
| `0x10000000` | the main thread's stack top (`sp` at the entry) |
| `0x14000000`-`0x1C000000` | the linear heap: the kernel picks the address, page by page from the start |
| `0x1FF80000` | configuration memory |
| `0x1FF81000` | the shared page (zero so far) |
| `0x1FF82000` | the thread's local storage (`ctx.tls`), its IPC command at `+0x80` |

Configuration memory, read before the heap is set up: the application's memory size at `+0x40` (64 MB, an original
3DS: the program sizes its heap from it, and asks for nearly 4 GB when it is zero), the console's kind at `+0x14`
(1: retail), the kernel version at `+0x02`/`+0x03` (2.29).

## The system calls
Arguments and results in the registers, as the translated `svc` hands them over (`r0` the result code).

| svc | Call | Answer |
|---|---|---|
| `0x01` | `ControlMemory` | heap: success at the address asked, inside the heap; linear (`0x10000`): the next pages; anything else succeeds |
| `0x03` | `ExitProcess` | stop, exit code 3 |
| `0x0A` | `SleepThread` | sleeps |
| `0x13`, `0x17`, `0x21` | `CreateMutex`, `CreateEvent`, `CreateAddressArbiter` | a new handle |
| `0x14`, `0x18`, `0x19` | `ReleaseMutex`, `SignalEvent`, `ClearEvent` | success on a known handle |
| `0x22` | `ArbitrateAddress` | a signal wakes nobody; a wait (word below the value; types 2 and 4 decrement first) is over at once, with a timeout for types 3 and 4, and logged |
| `0x23` | `CloseHandle` | the handle is gone |
| `0x27` | `DuplicateHandle` | a new handle on the same object (the current thread or process included) |
| `0x28` | `GetSystemTick` | the host's clock at 268,111,856 ticks a second |
| `0x2D` | `ConnectToPort` | a session handle, named after the port |
| `0x32` | `SendSyncRequest` | on `srv:`: the stop; on another port: "not implemented" |
| `0x35`, `0x37` | `GetProcessId`, `GetThreadId` | fixed ids |
| `0x38`, `0x3A` | `GetResourceLimit`, `GetResourceLimitCurrentValues` | a handle; every value 0 |
| `0x3C` | `Break` | stop, exit code 3 |
| any other | | logged, "not implemented" |

With one thread, a wait for another thread can only end at once: an address arbiter's wait returns and the program
tries again, which is how its locks behave when nobody holds them.

## Measures
Spyro's Adventure (Europe, 2026-12-24), from the entry: `CreateAddressArbiter`, `GetResourceLimit`, two
`ControlMemory` (32 MB of heap, 32 MB of linear heap), its static constructors, `ConnectToPort("srv:")`, then the
first request (command `0x00010002`, the client's registration): exit code 0, under a second.

## Not done
Threads, services (the next step: `srv:` answered, then the services it hands out), the GPU, sound, input, the
portal. Giants, Swap Force, Trap Team and SuperChargers Racing are not run yet.
