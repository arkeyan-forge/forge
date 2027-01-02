# ArmRecomp: Android ARMv7 libraries to C++

> **Purpose:** how do a game's native Android libraries, or a 3DS program, become C++, and how is the translation checked? · **Status:** current (2026-12-24) · **Tags:** [Android]

`tools/recompilers/armrecomp/`, our own code, written from ARM's public manuals: the ARMv7-A reference (DDI 0406C), the procedure
call standard (IHI 0042) and the ELF for ARM supplement (IHI 0044). It is the counterpart of
[XenonRecomp](xenonrecomp.md) for a game that comes as an `.so` for `armeabi` or `armeabi-v7a`. Its
output runs on the [Android host](../../runtime/android_guest/README.md).

```sh
ninja -C build ArkeyanArmRecomp
build/tools/recompilers/armrecomp/ArkeyanArmRecomp <library.so> private/<id>/arm [base address, hexadecimal [library.so...]]
```
A game made of several libraries names the others after the base address, each after the ones it uses: see
[Several libraries](#several-libraries). A 3DS program: see [A 3DS program](#a-3ds-program).

The output comes from the game: it stays in `private/`, like `ppc/`. Exit code 1 and one line per instruction when some
word is not translated (it becomes a trap).

## What it writes
| File | Holds |
|---|---|
| `image.bin` | the library as the Android loader would lay it out at the base address, relocated, imports filled in |
| `arm_recomp.N.cpp` | the functions, about 768 KB of C++ per file |
| `arm_recomp_shared.h` | the declarations |
| `arm_func_mapping.cpp` | `g_armLayout` (the image's and the code's addresses), `g_armFunctions` (guest address to host function), `g_armImports`, `g_armExports` (the C symbols, functions and data, by name), `g_armInitializers` (`.init_array`, to call in order) |
| `exports.txt` | the exported names and their addresses |

The host reads these through `arm_context.h` (with `arm_lanes.h`, the operations on lanes) and includes nothing of the translation, so a kit holds it already built.
The base is fixed at translation time (`0x10000000` by default), so addresses are constants in the C++. Imported
functions get addresses just below the base, which the code can store and call like its own; imported objects (`stdout`,
`__stack_chk_guard`) get 1 KB each after the image, for the host to fill.

## Several libraries
They become one program: one `image.bin`, one table of functions, so the host loads them as it loads one. Each library
goes after the one before it, with 64 KB left for its imported functions, and is analysed on its own.
- A symbol comes from the first earlier library that exports it, else from the system. A call from one library to
  another is then a direct call, and a weak symbol an earlier library has is found.
- What two libraries both import from the system (`malloc`, `__stack_chk_guard`) has one address and one entry.
- A library that uses a later one gets a missing import, reported by name at the first call: change the order.
- `g_armExports` and `exports.txt` list the libraries' names in order; two libraries may export the same one
  (`JNI_OnLoad`), and each entry of `g_armExports` names its library's file, for the host's `dlsym`.
  `g_armInitializers` runs them in order too.
- A relocatable object (an assembler's `.o`, under any name) is laid out as a linker would make a shared library of it:
  code and constants, then data on a new page, its global symbols exported, `R_ARM_CALL`, `R_ARM_JUMP24` and
  `R_ARM_REL32` applied, each `R_ARM_ABS32` word left to the load. An object may not use a symbol it does not define.
  It is how the kit gives Mono's ahead-of-time modules ([Cloud Patrol](https://github.com/arkeyan-forge/cloud-patrol/blob/main/cloudpatrol/README.md)) without
  an ARM linker.

## A 3DS program
```sh
build/ArkeyanRuntime/ArkeyanCtrTest --disc <game.3ds> --code private/3ds/<id>/code.bin --exheader private/3ds/<id>/exheader.bin
build/tools/recompilers/armrecomp/ArkeyanArmRecomp --3ds private/3ds/<id>/code.bin private/3ds/<id>/exheader.bin private/3ds/<id>/arm
```
The decompressed ExeFS `.code` and the extended header ([the 3DS files](../../runtime/3ds/containers.md)). `image.bin`
is the program as Horizon lays it out: text, read-only data and data from the header's addresses (text at
`0x00100000`), each segment on the page after the one before, then BSS right after the data, zeroed. There are no
symbols, imports or relocations: the entry is the text's start, the read-only data and the data are constants for the
translation (up to the data's start), and starts are found as for a library, plus the static constructors and two
guesses. The constructors' table ends the text: words that each hold a constructor's distance from the word itself,
backwards, which the start-up code walks (`add lr, pc, #4; add r0, r0, r4; mov pc, r0`, a call). SuperChargers Racing's is at the
read-only data's end instead (four entries at least), some of them Thumb functions (odd). The guesses:
- each word of the read-only data and the data that holds an aligned address in the text (vtables, callbacks), kept
  when the code from there reads as code;
- each constant the code loads from pc that is such an address (the GOT's place is 0);
- in a console's program, each address an `add` or `sub rX, pc, #n` makes outside the function (the this-adjusting
  thunks of C++), with the `add rX, rX, #n` right after it when there is one (an address too far for one immediate).
  A library's leads to data, which may read as code: the handle its startup code gives the loader, between functions;
- each function address a slot holds whose address the code loads from pc (`ldr r1, =slot; ldr r1, [r1]; blx r1`);
- in a console's program, each address an `add lr, pc, #n` sets, inside the function too: hand-written code sets lr
  itself before a plain branch (`add lr, pc, #4; beq decode`), and the code there runs when that lr is returned to.
A guess that is a label inside a function cuts it in two, with the same result.

The ARM compiler's code has three more shapes the translation follows:
- a call through a register with lr set up to 16 instructions before the jump (`add lr, pc, #n`), other work between
  that leaves lr and pc alone, multiplies and pushes included (its `printf` and `scanf` call their character
  callbacks so);
- a switch through `ldr pc, [pc, rX, lsl #2]` whose bound check is up to 16 instructions before it;
- a call to a helper that opens with `ldr rX, [lr], #4` reads the word after the call and returns past it (its
  floating-point exceptions): the caller goes on 8 bytes after the call;
- a word after a call that a `ldr rX, [pc, #n]` of the function loads, up to 4 KiB before it, is its constant pool,
  not code: the call is taken as never returning there (Giants' allocation failure calls a handler that returns, and
  its pool follows).

`svc #n` calls `ArmSystemCall(ctx, n)`, which the host defines: every register goes out to the context before and comes
back after, so the kernel reads its arguments and writes its results there. `mrs` gives the flags and user mode
(`0x10`); `msr` writes the flags (its other fields do nothing in user mode, nor does `cps`).

## Thumb
ARMv6K Thumb (Thumb-1 and the BL/BLX pairs) is translated with the ARM code. A function is Thumb when an ARM
`blx #imm`, a Thumb `bl`, an odd pointer or an odd symbol reaches it; a Thumb `blx` goes back to ARM. Names and the
mapping use the even address; `arm::Target` drops bit 0 and the function table has a slot per halfword. A Thumb call
puts its return address with bit 0 set in lr. A library's BL/BLX pair may also be ARMv7's, which reaches past 4 MB.
- Flow: two-byte steps, four for a BL/BLX pair; `bx lr` and `pop {..., pc}` return; `bx rX` and `mov pc, rX` return
  when rX holds the function's own lr (`pop {r3}; bx r3`), else jump; the literal pool after a branch or a return is
  not read. Thumb `svc` goes to `ArmSystemCall` as ARM's does.
- Writer: each data and load or store instruction is re-encoded as its ARM word and written by the ARM paths, pc read
  as pc+4 (aligned to 4 for `ldr` literal and `add rd, pc, #`); low-register data operations set the flags, high-register
  `add` and `mov` do not.
- Thumb is known from a call (`blx #imm`, `bl`), an odd constructor, or an ARM veneer (`add r12, pc, #1; bx r12`); an
  odd address `add rX, pc` makes for anything else is data (a string). A bare odd constant of a program without
  relocations (a 3DS one) is tried last, once the code calls lead to is known, and only in a program known to hold
  Thumb, when it reaches a return (`bx lr`, `pop {..., pc}`, a tail branch to a known Thumb function) and neither runs into nor leaves to the ARM code found.
- An Android library's Thumb function is translated when its symbol's code decodes as ARMv6K Thumb; a Thumb-2 one is
  left out as before (a call to it finds no function, unless the host replaces it).
- Not done: `setend` (little-endian only), computed Thumb jumps (switch tables), Thumb-2.

`sample_thumb.s` (in `sample_thumb.inc`, the object's bytes after a `// clang-format off` line; rebuild with
`clang -target armv6k-none-eabi -c sample_thumb.s`) is translated and run with the other sample libraries: calls both
ways, an odd pointer, lr, flags, a loop, literals, loads and stores, a frame. Decoder checks cover branch offsets and
malformed call pairs.

## The generated code
- A guest function is `sub_XXXXXXXX`, a weak wrapper around `__imp__sub_XXXXXXXX`: a hook is a strong definition of the
  first that may call the second, as with XenonRecomp. An import is a weak `imp_<name>` that calls `ArmMissingImport`.
- r0-r14, the flags and the VFP/NEON bank are locals of the C++ function, read from `ArmContext` at its start. A call
  writes r0-r12, lr and sp to the context and reads r0-r3 back; r4-r11 and d8-d15 are the callee's to preserve, so they
  stay in locals. A hook that changes r4-r11 therefore has no effect on the caller. A return writes r0-r11 too: at each
  call and return the context holds the registers, where a garbage collector reads a stopped thread's. In a console's
  program (`--3ds`) every register r0-r12 comes back after a call and r12 goes out at a return, as on the hardware:
  SuperChargers Racing's hand-written video decoder keeps its bit reader's state in r1-r3 and r12 across its calls. A function that
  calls keeps its sp in a local even when it never names it (a part of a function cut in two): the callee leaves its
  own sp in the context. The VFP/NEON bank goes out and comes back at every call and return too: a library built for
  soft-float (`EF_ARM_ABI_FLOAT_HARD` is refused) still hands floats over in s0-s3 between its own functions (Unity 4
  passes a rectangle so), and gets them back in s0.
- A jump to another function (a tail call, or a function that runs into the next one) hands over every register with
  `[[clang::musttail]]`, and the flags in `ctx.flags`: the ARM compiler's division branches into its own loop, which
  other code calls as a function.
- After a compare, conditions test the two operands directly rather than N, Z, C and V. The flags do not cross a call:
  libgcc's compares that answer in them (`__aeabi_cdcmple`, `__aeabi_cdrcmple`, `__aeabi_cfcmple` and their `eq`
  forms) are not called but compared in place, as `vcmp` sets them.
- A loaded pc (`pop {..., pc}`, `ldr pc, [sp], #4`) is a return when it is the lr the function came with. Another
  function's start is a jump there: Mono's interface thunk pops the method it found. Any other value (a return address
  of a function cut in two) is still a return. In a console's program each call keeps its return address in the context
  (`arm::PushReturn`, 64 deep), and a loaded pc is first checked against them: the innermost is a return, an outer one
  leaves every frame between (`ctx.unwind`, checked by `arm::PopReturn` after each call). SuperChargers Racing's video
  decoder calls its block routines with lr set to the next block's code, and a routine that ends the macroblock pops
  the return address its caller's caller pushed, as hand-written code may: the hardware's stack just drops the frames.
  A loaded pc no frame waits for is a jump there, even when it is the lr the function came with: that lr was set by
  hand before a branch, not by a call.
- A backward branch in a console's program checks `ctx.preempt` and calls `ArmSystemCall(ctx, ArmYield)` when it is
  set: the host kernel's chance to give the core to a thread of better priority.
- A call into the middle of the caller's own sized symbol is a subroutine that shares its frame (a C# `finally` block,
  which reads the caller's r11): every register goes there and back. Such a subroutine returns through the register it
  kept lr in; a jump through a register that finds no function is then its return.
- `setjmp` is called in the generated function itself, with the buffer `ArmSetjmpBuffer` gives; the host's `longjmp`
  restores the context it saved.
- A runtime's handler (a C# `catch` or filter block) is code inside its method's symbol that the method never reaches
  and that opens with `str lr, [rN, #n]`: it is a start. Mono calls a filter with the method's frame in r11
  (`call_filter`), and resumes a `catch` by loading every register at once, sp and pc with them (`restore_context`'s
  `ldm ip, {r0-r15}`). Such an `ldm` calls `ArmResume`, and a method holding a handler runs through `ArmResumable`
  (its weak `sub_` wrapper), which keeps its place with `setjmp`: `ArmResume` goes back there with `longjmp`, the host
  frames of the throw dropped, and the method runs on from its handler. A host function replacing such a method loses
  that.
- Compile it with clang, `-ffp-contract=off` (the guest rounds each product) and `-fno-strict-aliasing`.

## Finding the functions
The starts are the exported symbols, the relocated pointers into code, `.init_array` and the unwind index
(`.ARM.exidx`), then, until nothing new turns up: the targets of `bl` and of branches out of a function, addresses made
from the GOT's or from pc when what is there reads as code (a constant can fall among others by chance), and code after
a function's last instruction that opens with `push {..., lr}`. Each function's control flow is followed from its start,
so the constants between functions are never read as code. A start that is only a label splits a function in two; the
first part then jumps to the second, with the same result. A function that starts at a sized symbol is read up to the
symbol's end, past the starts inside it (a C# `finally` block its method calls): their code is translated twice. A
function given no size (a runtime's stubs written as bytes) spans up to the next symbol, when it opens with an
instruction that always runs; a label such as a table's end (`plt_end`) is followed by data.

**The static symbols**, when the library kept them (`.symtab`): each function with a size is a start, even one nothing
calls by name, and the assembler's marks say where data sits among the instructions (`$d`, until the next `$a` or
`$t`): a table there is never read as code, nor exported as a function. A compiler that writes machine code as bytes
gets it marked as data too, so what a function's symbol spans stays code. Mono's ahead-of-time compiler does both.

A computed jump is `add<cond> pc, pc, rX, lsl #2`, or `ldr<cond> pc, [pc, rX, lsl #2]` with the cases' addresses in
the words after the default's branch (the ARM compiler), with the case count from the compare before it (`ls`: up to
the compared value, `lo`: below it), or `add<cond> pc, rA, rB` with one register made from pc (`sub rA, pc, #n`) and
the other loaded from the words there (`ldr rB, [rA, rI, lsl #2]`, or `[rA, rI]` with a byte index), each the distance of a case (hand-written ARM in a
video decoder): the cases are read up to the first word that is no such distance, at most 64; with lr set before it
is a call, else a switch by the case's address. Mono's switch loads
the table's address from the GOT, then the case's address from it, and jumps with `mov pc`: the table is filled when
the module is loaded, so any instruction of the method's symbol may be a case, and each is a label (not a constant
that an `ldr` or `vldr` from pc reads). A jump to a register or to a loaded address (`bx`, `mov pc`, `ldr pc`) right
after `mov lr, pc` with the same condition is a call (or one arithmetic instruction after it that leaves lr and pc
alone): older compilers wrote indirect calls so, and the code after it
runs on return (12,005 of them in Unity 4's `libunity.so`). After `add lr, pc, #n` it is a call that returns past
words the callee may read: Mono calls through an interface so, with a word of data after the jump.

**Calls that never return.** Compilers put constants right after them, which must not be read as code. `abort`, `exit`,
`longjmp`, `pthread_exit` and a few others are known by name, and so is a function whose every path ends in one of them,
in a loop without end or in a store to address 0: each time one is found, the functions are searched again, since the
constants may have led to false ones. The code after such a call is a trap. For any other, what follows the call decodes
to nothing, or is a constant an `ldr` from pc reads. After a call through a register, data is a runtime's stub (Mono's
trampolines), even past the end of its symbol: the callee reads the word through lr, then goes on to where the stub's
caller returns; translated, it comes back, so the stub returns.

An undefined instruction (`udf`, and `0xE6000010`, which Mono writes for a breakpoint) and `bkpt` are traps; the code
after one still runs when its condition fails.

## Limits
- An Android library's `svc` is `cacheflush` alone, which does nothing here; another system call is a trap.
- ARMv6's parallel additions and subtractions (every form, with `sel`, `sxtb16`, `uxtb16` and their adds): the GE
  bits live in the function, so a `sel` in another function than its `uadd8` reads 0; the Q flag is not kept (`mrs`
  reads them as 0). `usad8` and `usada8` are missing.
- NEON and VFP: the forms compilers emit for this kind of game, and the ones Unity 4's engine has by hand. Missing: the
  doubling and polynomial ones, the saturating left shifts, and the register shifts that round or saturate. Another form
  is reported with its address and its word.
- iWMMXt loads and stores are traps: GCC's unwinder holds them for a processor no ARMv7 device has.
- The Q flag `ssat` and `usat` set is not kept.
- FPSCR's rounding mode and flush-to-zero are kept but not applied, and NEON's own flush of denormals to zero is not
  reproduced.
- `ldrex`/`strex` compare the value, not the reservation: a value changed and put back between the two goes unseen.
  `ldrex` acquires and `strex` (and `swp`) acquire and release: the 3DS SDK's locks have no barrier, and with relaxed
  ordering the host lost what they guarded between two cores (Racing's allocator lists, at its first race).

## The test
`ArkeyanArmRecompTest` (clang, native builds) runs six things, all invented:
1. **Samples** (`arm_samples.inc`): an instruction or a short sequence, translated at build time, run from four starting
   states (edge values, infinities and NaN included); the checksum of every register, the flags and the memory must be
   the one recorded on an ARM processor.
2. **Small libraries** (`sample_library.s`, `sample_library_2.s` and `sample_library_3.s` and `sample_thumb.s`, built in the `.inc`
   files): relocations,
   imports, a switch, recursion, tail calls, pointers made from the GOT, `setjmp`, calls that never return, d8 across a
   call, then one library's calls, pointers and weak symbols into the other, and a local Thumb function; the third keeps its static symbols: code written as bytes, a
   table among the instructions, a static function, a trap word, a stub with its argument after the call, a `finally`
   subroutine, a filter called from outside and a `catch` block resumed into (run by `ArkeyanAndroidGuestTest`).
3. **A mixed library**: the same one with a Thumb function and a relocated constant in its code.
4. **An object** (`sample_object.s`): a call, a relative word, an absolute one and zeroed data, laid out and translated.
5. **Damaged libraries**: cut or with a byte changed, refused or loaded but never read out of bounds.
6. **A 3DS program**: its layout, the constructors' table, an `svc` handed to the host with the registers, a function
   only a pointer in the data leads to, a pointer to what is no code, and extended headers whose segments do not hold.
   Next to it, the ARM compiler's switch through `ldr pc` (its bound check near or far), its call with lr set
   before the jump, the word after a call, a thunk only `sub rX, pc` leads to, and the flags across a jump.

### Recording the samples
Add `{ "<assembly>", {}, 0 },` to `arm_samples.inc` (instructions separated by `; `, r13 is not available, a load's base
register gets a valid address), then, with clang and lld on PATH and an ARM processor or `qemu-arm`:
```sh
python3 -I tools/recompilers/armrecomp/record_samples.py <scratch folder> qemu-arm -cpu cortex-a9
```
The libraries (here the first; the third without `-s`, which keeps its static symbols), with GNU binutils for ARM (its GOT is laid out as Android's toolchain did; lld's is not):
```sh
arm-linux-gnueabi-as sample_library.s -o sample_library.o
arm-linux-gnueabi-ld -shared -z max-page-size=4096 -z noexecstack --hash-style=sysv -s sample_library.o -o sample.so
```
`ArkeyanArmRecompSampleGen <header> <words>` translates samples from a file instead (each a count and its words, the
format `sample_runner.cpp` reads), to compare any number of instructions with a processor.

## Measures
The five 3DS games' programs (Europe, 2026-12-25), translated with `--3ds`:

| Game | Functions | Instructions | Not translated | Time |
|---|---|---|---|---|
| Spyro's Adventure | 26,322 | 831,477 | 0 | 0.9 s |
| Giants | 26,387 | 839,428 | 0 | 1.2 s |
| Swap Force | 26,896 | 856,729 | 0 | 0.9 s |
| Trap Team | 31,616 | 1,038,923 | 0 | 1.1 s |
| SuperChargers Racing | 27,770 | 1,475,481 | 0 (204 Thumb functions called from ARM, the video decoder's ARMv6 arithmetic and jump tables) | 1.8 s |

Cloud Patrol's three libraries and its ten C# modules compiled ahead of time (2026-12-21): 87,151 functions, 4,090,518
instructions, 521 imports, none left untranslated; 432 files.

Unity 4.3.3's `libmono.so`, `libmain.so` and `libunity.so` in one program (2026-12-20): 37,227 functions, 2,673,801
instructions, 521 imports, none left untranslated; 11 s to translate, 256 files.

Battlegrounds 1.3.3, `libBattleGrounds.so` (2026-12-20): 51,809 functions, 1,828,594 instructions, none left
untranslated; 8 s to translate, 190 MB of C++ in 215 files. Compiled on a Windows PC with clang at `-O2`: 144 s with
four jobs, about 213 MB of memory per compiler at most (three files measured), a 31 MB program. Compared with
`qemu-arm`, one instruction at a time: 12,929 words of the library, 651 mnemonics, no difference that is the
translator's.
