# The 3DS host's services

> **Purpose:** which Horizon services does the host answer, and how? · **Status:** current (2026-12-29) · **Tags:** none

Code: [`3ds/services.{h,cpp}`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/services.cpp) (the service manager, the stubs),
[`3ds/ipc.h`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/ipc.h) (a request in the thread's IPC buffer) and one file per service. What they share:
[`3ds/host.h`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/host.h) (`ctr::Host`). Test: `ArkeyanCtrKernelTest` (the kernel and the IPC).

## The services
`ConnectToPort("srv:")` gives the service manager; its `GetServiceHandle` makes each service once, by name. A request
is the IPC command at TLS `+0x80`: header, normal words, then translate descriptors (handles, static buffers, buffer
mappings), answered in place. A service nobody answers is a `StubService`: every command succeeds with zeros, and the
first of each command is logged.

| Service | File | Answered |
|---|---|---|
| `srv:` | `services.cpp` | registration, `GetServiceHandle`, the notification semaphore |
| `APT:U` (`:A`, `:S`) | `apt.cpp` | the lock, the notification and resume events, the start parameter; no HOME menu; a library applet (the error display Swap Force and Trap Team open after their StreetPass read) answers the program's request and closes as it starts, its buffer given back |
| `fs:USER` | `fs.cpp` | the RomFS read raw (the program parses it itself), the save data in the game's save folder, `<title id>/`: each region has its own |
| `gsp::Gpu` | `gsp.cpp` | the shared memory: the interrupt queues, the command queue (DMA, command lists, fills, transfers to the GPU engines, run by a thread of the host beside the program, as the console's GPU runs beside its CPU; each command, its command list and the memory a DMA reads are copied when the program queues it, since the program writes its next lists there while the slower host GPU still draws: read later, a list mixes two frames), the framebuffers each screen shows (the left eye's); the vertical blanks |
| `ir:USER` | `ir.cpp` | the wireless portal's link, answered by the host's portal, the reports read through the service or written to the program's shared memory ([portal.md](portal.md)) |
| `hid:USER` | `hid.cpp` | the pad, the circle pad and the touch screen written to shared memory at each vertical blank, and its events |
| `dsp::DSP` | `dsp.cpp` | the component loaded, the pipe the sound library reads its structures' addresses from, the frame interrupt every 160 samples, the mixing and the SDL stream ([sound.md](sound.md)) |
| `y2r:u` | `y2r.cpp` | a movie frame's YUV planes (4:2:2, 4:2:0 or interleaved) converted to RGB at `StartConversion`, in lines or the GPU's 8x8 tiles, with BT.601 or BT.709 coefficients; never busy, the end event signalled at once. Racing sends a 16x2 frame from address 0 once: skipped. The unit and gap words are halfwords (Racing leaves junk in the gap's top half). Rotation and the 16-bit inputs are not done |
| `cfg:u`, `ptm:u`, `ac:u` | `system.cpp` | the console's region, language and model; full battery; no network |

## Scripted runs
As the other games' ([debugging.md](../../porting/debugging.md)): `ARKEYAN_PRESS` or `ARKEYAN_PRESS_FILE` for the pad
(`b` is the console's A, `a` its B) and the bottom screen (`touch500x250`), `ARKEYAN_GPU_SNAPSHOT` for the pictures,
`ARKEYAN_PORTAL=emulated` and `ARKEYAN_PORTAL_PLACE` for a figure. `ARKEYAN_3DS_SECONDS` ends the run (exit code 0).
`ARKEYAN_3DS_TRACE=1` logs every request to a service and every `ControlMemory`, `2` every system call too.

## Measures
SuperChargers Racing (Europe, 2026-12-25): the language screen, the intro movie (its frames through `y2r:u`), the title,
the story's opening scenes, the tour map and the driver roster. The roster's portal tab (a tap at 160,12) opens
`ir:USER`; the emulated portal's Stormblade is summoned and becomes a level 20 driver. A tap on ✓ then asks for a sky
vehicle: Stormblade lifted and Jet Stream placed once the prompt shows, Jet Stream is summoned and the first race,
Pandercastle Skyride, loads and runs (lap 2 of 3 after four minutes of A held, no steering).

## Not done
The HOME menu and sleep.
