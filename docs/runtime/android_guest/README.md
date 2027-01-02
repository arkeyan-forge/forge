# Android host: running an Android game's translated library

> **Purpose:** how does an Android game's translated ARM code run without Android, and where is each piece? · **Status:** current (2026-12-21) · **Tags:** [Android]

`consoles/mobile/` is the system side of a game translated by [ArmRecomp](../../tools/toolchain/armrecomp.md).
Not to be confused with the forge's own Android build, which runs the other games *on* Android. Its users
are [Battlegrounds](https://github.com/arkeyan-forge/battlegrounds/blob/main/battlegrounds/README.md) and [Lost Islands](https://github.com/arkeyan-forge/lost-islands/blob/main/lostislands/README.md):
they draw, play their sound and take the mouse, the wheel, the keyboard and controllers.
Battlegrounds reads figures too ([portal.md](portal.md)).

## The pieces
| File | What |
|---|---|
| `guest.h`, `guest.cpp` | the process: address space, function table, heap, threads' contexts, calls both ways, `ANDROID_IMPORT` |
| `text.cpp` | character classes and wide characters (32 bits), the "C" locale with UTF-8 text, the same on every host |
| `libc.cpp` | bionic's C library, the compiler's `__aeabi_*` helpers, the few C++ library functions; the network is absent |
| `process.cpp` | memory maps (`mmap`, heap blocks of whole pages), the environment, ids, no other process, threads' stacks for a garbage collector |
| `signals.cpp` | signals between the game's threads (`sigaction`, the masks, `pthread_kill`, `tkill`, `sigsuspend`), as a garbage collector stops the others |
| `threads.cpp` | pthreads, semaphores: each guest thread is a host thread |
| `zlib.cpp` | zlib's stream functions and `crc32`, on miniz, for the libraries that import them |
| `files.cpp` | descriptors, pipes, streams (with their descriptor where bionic's `fileno` macro reads it), folders, inside the data folder |
| `ndk.cpp` | the log, the assets, the looper, the input queue, the window, the activity's end |
| `jni.cpp` | the Java virtual machine's two function tables; a game answers its Java methods and fields with `jni::Answer` (whatever the form of the call: `...`, a `va_list` or an array of `jvalue`), and calls the native methods the libraries register with `jni::Native`; a method or field found by reflection is a string that names it (`FromReflectedMethod`) |
| `window.cpp` | the window, EGL on its context, the mouse and the controllers as a finger, the test hooks below |
| `pad_pointer.h` | the pointer a controller moves (`ArkeyanPadPointerTest`) |
| `gles.cpp` | the OpenGL ES 2 calls, passed to the machine's own driver |
| `overlay.cpp` | the Toy Box over the picture, with an OpenGL context of its own |
| `portal.cpp` | the Portal of Power, for the driver the libraries hold ([portal.md](portal.md)) |
| `input.cpp` | the wheel as two fingers, the text typed into the game's keyboard |
| `preferences.cpp` | Java's `SharedPreferences`, kept as text files |
| `fmod_java.cpp` | FMOD's Java output (`org.fmod.FMODAudioDevice`) on the sound device |
| `mono_aot.cpp` | Mono's ahead-of-time compiler, run from a Unity game's `libmono.so` for the kit (`ARKEYAN_MONO_AOT`, no window) |
| `../host/art/etc1.cpp` | ETC1 and ETC2 (with its EAC alpha) textures as RGBA: desktop drivers do not read them |
| `launch.cpp` | where the game's files are: beside the installed program, or the arguments (`ArkeyanAndroidLaunchTest`) |
| `main.cpp` | the start: the image, `JNI_OnLoad`, `ANativeActivity_onCreate`, the activity's callbacks, then the game's `Started` (a Unity game starts its engine from Java); Java's `System.loadLibrary` gives a later library its `JNI_OnLoad` |
| `android_game.h` | what `games/*/<id>/` gives: the package, its languages, the activity's class, its Java answers |

## Memory and calls
The guest gets 4 GB of reserved address space, so a guest address is an offset from `g_base`; both sides are
little-endian and structures are read in place.

| Addresses | Holds |
|---|---|
| 64 KB below the code | host functions with a guest address (`AddFunction`): JNI tables, callbacks |
| `0x10000000` | the imports, the image, the imported objects |
| `0x20000000` - `0x80000000` | small heap blocks |
| `0x80000000` - `0xF0000000` | blocks of 1 MB or more, and the threads' stacks |

A heap block starts 8 bytes after an 8-byte header. `memalign` takes a larger block and puts a header of its own before
the aligned address, which `free` and `realloc` follow back to the block.

A call to Linux's helpers for ARM user code at the top of the address space (`0xFFFF0FA0` barrier, `0xFFFF0FC0`
`cmpxchg`, `0xFFFF0F60` `cmpxchg64`, `0xFFFF0FE0` `get_tls`), as older compilers' atomic operations make, lands in
`ArmBadCall`, which does it. The data folder holds a `/proc/cpuinfo` and a `/proc/self/maps` that lists the image as
writable: a garbage collector looks there for its roots, and a `/proc/stat` with four processors. The libraries' imported
objects `__page_size` and `environ` are filled.

`Export(library, name)` gives a library's exported symbol, and `ReplaceFunction(address, function)` puts a host function
at a guest address, a Thumb one included (odd: the table holds only ARM ones, so `ArmBadCall` finds it).

`ANDROID_IMPORT(strlen, [](const char* text) {...})` answers an import: the arguments come from r0-r3 and the stack by the
soft-float convention (a 64-bit value starts on an even word), pointers are turned into host ones, and a last `VarArgs`
reads what follows a `...`. An import nobody answers is logged once with its caller and returns 0.

## Signals
A garbage collector stops the other threads with a signal, each answering in its handler, then waiting in `sigsuspend`
for the one that restarts it; it then reads their stacks. A handler runs on its thread, on its guest stack below where
it stopped, with the registers in a `ucontext_t` there:
- a thread in translated code takes it as its next import returns;
- a thread in a host wait (`Blocking`: a mutex, a condition, a semaphore, `usleep`, a pipe, a join) has it run at once
  by another host thread that stands for it (`StandFor`), as a phone's kernel interrupts the wait; the wait ends only
  once the handler is done.

The translation keeps r0-r11 in the thread's context at each call and return
([ArmRecomp](../../tools/toolchain/armrecomp.md#the-generated-code)), and `setjmp` writes them in the guest's buffer, so
the collector finds every pointer in memory. A thread that runs for long without an import is not stopped.

## Pictures
The game's OpenGL ES 2 calls go to the driver through SDL: an ES 3 context, which runs
ES 2, or OpenGL 4.1 core where there is none
(macOS, untried), which needs a vertex array, a `#version` line in the shaders and swizzles for the luminance formats.
The window's sRGB encoding, which AMD's Windows driver turns on by itself in ES, is turned off: the colours came out pale.
The game asks for the screen's size once, at its start. It draws a 16:9 picture as large as the display allows
(`ARKEYAN_PICTURE=1280x720` sets another size), in a framebuffer that stands for number 0; each `eglSwapBuffers` copies it
to the window, scaled, with black bars where the proportions differ. So the window can be resized and maximised at any time.
The game has one context, which its threads make current in turn. This path does not use plume: no upscaler.
The Toy Box hands its image to the few functions of `gpu/gpu.h` that `overlay.cpp` defines here. It is drawn after the
copy by a second context on the same window, so the game's OpenGL state needs no saving.
A game's hook replaces the wait of its own frame limit with `PaceFrame(60)`, which keeps the rate on a faster display.
[Battlegrounds](https://github.com/arkeyan-forge/battlegrounds/blob/main/battlegrounds/README.md#60-fps) does.

## Mouse, controllers and keys
The games are made for touch. Battlegrounds reads only touches and the Back key: its menus (Juice) ask the touch screen,
its scripts never call the engine's controller functions on the map or in the menus. So the host gives a game one finger:
- the mouse's left button;
- a pointer moved by the left stick or the directions of any controller, pressed with the lower button (A, cross): held,
  it slides. It is drawn on the window, over the picture, from the controller's first use until the mouse moves.

The wheel is two fingers (`input.cpp`); a controller has nothing for it yet. A game that reads its touches from Java
(Unity's player) takes them with `TakeInput` (`ndk.h`) instead of the looper's queue, and hands them over as
`MotionEvent`s. The right button (B, circle) and Escape are
Android's Back key, which closes the game's keyboard first when it is open.

## Sound
`dlopen` gives the translated libraries, by file name or path, and `dlsym` their exported C functions; besides them
it gives one library, OpenSL ES (`opensl.cpp`): the engine, the output mix and one player of 16-bit PCM with its
buffer queue. SDL takes the queued bytes on the device's thread (`sound.cpp`); a thread of the guest's own then calls the
game back for each finished buffer, where FMOD mixes the next. Without a sound device, SDL's silent one keeps the time.
A game whose FMOD plays through Java (`org.fmod.FMODAudioDevice`, Unity's) calls `fmodjava::Start` instead
(`fmod_java.cpp`): a thread of the guest's asks FMOD its rate and block size (`fmodGetInfo`), then each block
(`fmodProcess`) into a direct buffer, keeping about 100 ms ahead of the device, as the class's own thread does.

## Settings
The launcher's settings file (`ARKEYAN_SETTINGS`, `host/launcher_config.h`) is read at the start (`ReadSettings` in
`launch.cpp`): `[<game>.video] fullscreen`, `[<game>.audio] volume` (0 to 100) and `[<game>] language`, one of the game's
`Languages`, else English; `ARKEYAN_LANGUAGE` wins. `[<game>.video] fps_limit` (30, or 60) is `FrameRate()` in `ndk.h`:
only Lost Islands reads it. F11 and Alt+Enter change fullscreen for the run.

## Files
`SharedPreferences` (`preferences.cpp`, for a game that keeps its settings through Java: `jni::AnswerPreferences`) are one
text file per name in the folder the game gives, written aside then renamed, so a crash leaves the old file whole.
An installed game has `game-image.bin` and `game-files/` (the OBB, `assets/`) beside its program, and keeps its storage in
`<saves folder>/device`; its running marker and lock are those of the other games (`save_backup.h`).
The storage folder is the guest's `/`. A `..` stops there, and a path cannot name another drive or a network share.
The OBB is read from where it is (`MapFile`). `/proc/cpuinfo` is written at each start: FMOD refuses to run on a
processor without `vfp` and `vfpv3`, and its stereo mixer gives silence without `neon`: it then mixes only the last
samples of a block.

## Looking into a run
- The log names what is missing: imports, Java methods (with their signature), JNI functions by index, assets. A
  crash also lists where each thread made its last calls.
- `ARKEYAN_ANDROID_FILES=1` logs each opened file.
- A run with a duration ends with each thread's last call and the code addresses on its stack; `exports.txt`
  ([ArmRecomp](../../tools/toolchain/armrecomp.md#what-it-writes)) gives their names. A fault prints the same for its
  thread, then the host's backtrace, where each guest function is a `sub_XXXXXXXX`.
- Closing the window pauses and stops the activity, as leaving the game on a phone does: a game may save then. The
  program ends by itself, or after 5 seconds.
- `ARKEYAN_HIDDEN_WINDOW=1` keeps the window hidden. `ARKEYAN_DUMP_FRAME=f<N>` saves the picture of frame N, `e<N>` of
  every Nth, as `<ARKEYAN_DUMP_PREFIX>frame-<frame>.bmp`.
- `ARKEYAN_TOUCHES="300:640,600 400:660,290-860,270"` taps at frame 300 and slides at frame 400, in points of a
  1280x720 picture; `500:back` presses Back.
- `ARKEYAN_TYPE="350:30"` types "30" into the game's open keyboard at frame 350, then Enter.
- To trace a function, define `sub_XXXXXXXX` in a source of your own, log, and call `__imp__sub_XXXXXXXX`.

## The test
`ArkeyanAndroidGuestTest` (clang, native builds) loads the invented library of `tools/recompilers/armrecomp` and calls the system
functions as ARM code does: heap and aligned blocks, memory maps, the environment, threads' stacks, Linux's atomic helpers, wide characters, printf and scanf, sorting and searching with a guest callback, zlib's streams, signals to a waiting and a running thread, files and path escapes, threads, the
JNI tables, the looper with a pipe and a touch, the wheel and the keyboard, the ETC1 and ETC2 decoders, a sound player and FMOD's Java output, `strftime`, `strtoul`, the shared preferences. No
game data.
