# The 3DS host's services and window

> **Purpose:** which Horizon services does the host answer, how, and what does the window show? · **Status:** current (2026-12-24) · **Tags:** none

Code: [`3ds/services.{h,cpp}`](../../../runtime/3ds/services.cpp) (the service manager, the stubs),
[`3ds/ipc.h`](../../../runtime/3ds/ipc.h) (a request in the thread's IPC buffer), one file per service, and
[`3ds/window.{h,cpp}`](../../../runtime/3ds/window.cpp) (the window, the input, the GPU engines). What they share:
[`3ds/host.h`](../../../runtime/3ds/host.h) (`ctr::Host`). Test: `ArkeyanCtrKernelTest` (the kernel and the IPC).

## The services
`ConnectToPort("srv:")` gives the service manager; its `GetServiceHandle` makes each service once, by name. A request
is the IPC command at TLS `+0x80`: header, normal words, then translate descriptors (handles, static buffers, buffer
mappings), answered in place. A service nobody answers is a `StubService`: every command succeeds with zeros, and the
first of each command is logged.

| Service | File | Answered |
|---|---|---|
| `srv:` | `services.cpp` | registration, `GetServiceHandle`, the notification semaphore |
| `APT:U` (`:A`, `:S`) | `apt.cpp` | the lock, the notification and resume events, the start parameter; no HOME menu; a library applet (the error display Swap Force and Trap Team open after their StreetPass read) answers the program's request and closes as it starts, its buffer given back |
| `fs:USER` | `fs.cpp` | the RomFS read raw (the program parses it itself), the save data in `<ARKEYAN_SAVE_DIR>/3ds/<program id>/` |
| `gsp::Gpu` | `gsp.cpp` | the shared memory: the interrupt queues, the command queue (DMA, command lists, fills, transfers to the GPU engines, run by a thread of the host beside the program, as the console's GPU runs beside its CPU; each command, its command list and the memory a DMA reads are copied when the program queues it, since the program writes its next lists there while the slower host GPU still draws: read later, a list mixes two frames), the framebuffers each screen shows; the vertical blanks at 59.83 Hz |
| `ir:USER` | `ir.cpp` | the wireless portal's link, answered by the host's portal, the reports read through the service or written to the program's shared memory ([portal.md](portal.md)) |
| `hid:USER` | `hid.cpp` | the pad, the circle pad and the touch screen written to shared memory at each vertical blank, and its events |
| `dsp::DSP` | `dsp.cpp` | the component loaded, the pipe the sound library reads its structures' addresses from, the frame interrupt every 160 samples, the mixing and the SDL stream ([sound.md](sound.md)) |
| `y2r:u` | `y2r.cpp` | a movie frame's YUV planes (4:2:2, 4:2:0 or interleaved) converted to RGB at `StartConversion`, in lines or the GPU's 8x8 tiles, with BT.601 or BT.709 coefficients; never busy, the end event signalled at once. Racing sends a 16x2 frame from address 0 once: skipped. The unit and gap words are halfwords (Racing leaves junk in the gap's top half). Rotation and the 16-bit inputs are not done |
| `cfg:u`, `ptm:u`, `ac:u` | `system.cpp` | the console's region, language and model; full battery; no network |

## The window
`ArkeyanCtrRuntime` opens one window: the top screen (400 x 240) above the bottom one (320 x 240), scaled to fit.
Each vertical blank it reads the input, ticks the services, then decodes both framebuffers through the GPU
([pica.md](pica.md)). Without a window (no display) the services tick alone.

| Input | 3DS |
|---|---|
| a pad, in the 3DS layout | A right, B down, X up, Y left, L and R the shoulders, Start, Select (Back), the D-pad; the left stick is the circle pad |
| the keyboard | X A, Z B, S X, A Y, Q L, W R, Return Start, Backspace Select, I J K L the D-pad, the arrows the circle pad |
| the mouse | held on the bottom screen: a finger there |

The Toy Box ([figures.md](../host/figures.md#code)) draws over both screens, letterboxed to the window as on the
other hosts, with the shared keys and pad shortcuts (`[input]`: F6 or View + Y, hold Tab or View for the wheel). While
it or its wheel is open the game gets no input. It does not pause the game, and neither the F3 menu nor opening by
itself on the game's prompt is there (no game adapter). The window stands for the Xbox host's renderer: it keeps the
few `gpu/gpu.h` functions the Toy Box calls (`window.cpp`). The catalogue gives each 3DS game one seat, the portal's
one place, taking every toy its console game takes.

## Scripted runs
`SDL_VIDEO_DRIVER=offscreen` draws on the CPU. `ARKEYAN_DUMP_FRAME=f<N>` (or `e<N>`, every Nth) saves both screens
as `<ARKEYAN_DUMP_PREFIX>frame-<N>.bmp`. `ARKEYAN_3DS_PRESS=<frame>=<what>;...` holds a button (`A`, `B`, `X`, `Y`,
`L`, `R`, `START`, `SELECT`, `UP`, `DOWN`, `LEFT`, `RIGHT`), a finger (`t<x>,<y>`, on the bottom screen) or the
circle pad (`c<x>,<y>`, -156 to 156, up positive) for 8 frames, or changes the emulated portal at that frame
(`place=<figure>` in its one place, `remove=<slot>`, `remove=all`). `ARKEYAN_3DS_SECONDS` ends the run (exit code 0). `ARKEYAN_3DS_TRACE=1` logs every request to a service and
every `ControlMemory`, `2` every system call too.

## Measures
Spyro's Adventure (Europe, 2026-12-24), on this Mac: the language screen, the auto-save notice, the logos, the title,
the save slots, then a new game's opening movie in 3D. A tap on English at frame 650 and on Play at frame 3700 get
there in 70 seconds. The window decodes a screen only when the GPU is not drawing: it keeps the last picture rather than
wait, so the input is read at each vertical blank.

SuperChargers Racing (Europe, 2026-12-25): the language screen, the intro movie (its frames through `y2r:u`), the title,
the story's opening scenes, the tour map and the driver roster. The roster's portal tab (a tap at 160,12) opens
`ir:USER`; the emulated portal's Stormblade is summoned and becomes a level 20 driver. A tap on ✓ then asks for a sky
vehicle: Stormblade lifted and Jet Stream placed once the prompt shows, Jet Stream is summoned and the first race,
Pandercastle Skyride, loads and runs (lap 2 of 3 after four minutes of A held, no steering).

## Not done
The HOME menu and sleep.
