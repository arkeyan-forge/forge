# The 3DS's GPU, the PICA200

> **Purpose:** how are the console's GPU commands run and drawn in high resolution? · **Status:** current (2026-12-29) · **Tags:** none

## In high resolution, on the host's GPU
The games draw through [`pica/host_renderer.h`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/pica/host_renderer.h): `ctr::pica::Gpu` reads the
commands and runs the vertex programs on the CPU, then hands the clip-space triangles and the registers to
`HostRenderer`, which draws them with [`gpu/pica.h`](https://github.com/arkeyan-forge/runtime/blob/main/gpu/pica.h) (D3D12, Vulkan or Metal).

- **One pixel program**, [`pica_fragment.h`](https://github.com/arkeyan-forge/runtime/blob/main/gpu/shaders/pica_fragment.h), shared by `pica.hlsl` and
  `pica.metal`, reads the combiners, the lights with their tables, the fog and the alpha test from the draw's constants:
  no shader is made while playing. The names in it must be no Metal nor HLSL keyword.
- **In four lengths**, as the whole of it costs a GPU 1 to 2 ms a full-screen layer at scale 2: `PicaPS` has it all,
  `PicaUnlitPS` no lights, `PicaPlainPS` one stage on two textures at most then up to three products (most layers of a
  menu, a sky or a scenery), `PicaWPS` writes its own depth. `ctr::pica::Plain` finds the plain draws and `StagePasses`
  drops the stages that change nothing: a tint that is off, a light added while the lights are off. A menu of twenty
  layers went from 22 to 58 pictures a second on an M1 Pro.
- **A solid draw has a program without the alpha test** (`PicaSolidPS`, `PicaUnlitSolidPS`, `PicaPlainSolidPS`): a GPU
  shades what a pixel hides as long as the program on top may drop it, even when the test is off. A close-up in Racing
  went from 32 to 18 ms a picture at scale 3 on an M1 Pro.
- **The pictures stay on the host's GPU.** A colour or depth buffer is a texture `resolution_scale` times the 720 lines
  the scale 1 gives, and so is what a display transfer copies out of it; a texture read at such an address is that
  picture. A fill, a DMA or a write by the program drops it, and memory is read again.
- **Textures** are decoded on the CPU, kept by the hash of their bytes, and looked up in the texture packs
  ([texture_packs.md](../gpu/texture_packs.md)); the ones that hold button pictures are redrawn for the pad
  ([screens.md](screens.md#the-inputs)).
- **The view** is longer than the console's in a wide window: [screens.md](screens.md#wider-than-the-console).
- **The right eye** is not drawn (`Wants`).

Logged once each and drawn without: cube and shadow textures, a scissor that keeps the outside, clipping planes, gas,
logic operations between colours (a blend stands for them).

## The reference, on the CPU
[`consoles/3ds/pica/gpu.h`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/pica/gpu.h) exposes `ctr::pica::Gpu`. Without a renderer it draws into
the console's memory on the CPU, each call done when it returns: the tests compare against it. The triangles, assembled
and clipped in order, are rasterized on every core (at most 8) in bands of 8 rows, one band per thread, so they still
reach each pixel in order (a draw under 2048 pixels stays on one thread). The threads spin 50 µs before they sleep:
draws come closer together than a thread wakes. Its `Memory` callback takes a physical address and byte count and
returns a writable pointer, or null for an unmapped span. Every access must fit VRAM (0x18000000–0x18600000) or FCRAM
(0x20000000–0x28000000). The callback owns memory and must keep it stable throughout a call. No graphics API or game
files are required.

The implementation follows the public [register descriptions](https://www.3dbrew.org/wiki/GPU/Internal_Registers),
[shader instruction formats](https://www.3dbrew.org/wiki/GPU/Shader_Instruction_Set),
[transfer registers](https://www.3dbrew.org/wiki/GPU/External_Registers) and
[vertex submission guide](https://www.3dbrew.org/wiki/GPU/Programming_Guide).

## Commands and transfers

- `RunCommandList(physical, size)`: little-endian parameter/header pairs, byte masks, repeated or consecutive extra
  parameters and padding to eight bytes. Invalid addresses, alignment and truncated commands increment `Faults()`.
  Register state persists between lists; the draw-array and draw-element registers trigger rendering. Finalize
  ends the current list. `Register(id)` and `Draws()` expose state and draw counts for callers and tests.
- `MemoryFill(start, end, value, control)`: physical byte addresses, exclusive end, with the control register's
  16-, 24- or 32-bit repeating pattern. A final incomplete pattern writes only the remaining bytes.
- `DisplayTransfer(input, output, inputDimensions, outputDimensions, flags)`: dimensions have width in the low
  half and height in the high half. Addresses are physical bytes. Flags select linear-to-tiled, tiled-to-linear or
  tiled-to-tiled copying, vertical flip, input/output format and 2x1/2x2 box reduction. Output dimensions describe
  the rectangle before reduction. Formats 0–4 are RGBA8, RGB8, RGB565, RGB5A1 and RGBA4. Entire spans are validated
  before writes; a transfer snapshot permits overlapping input and output.
- `TextureCopy(input, output, size, inputDimensions, outputDimensions, flags)`: raw bytes with independent source
  and destination row widths and gaps. Each dimension word packs width in the low half and gap in the high half,
  both in 16-byte units. Size counts payload bytes. Zero width with no gap means contiguous copying.
- `DecodeScreen(physical, format, stride, width, height, rgba)`: a rotated LCD buffer becomes an upright image.
  Stride is bytes per column; the first stored pixel is the bottom left. Output words have R in bits 0–7, G in
  8–15, B in 16–23 and A in 24–31. The caller supplies space for width times height words. Invalid input returns
  false before writing.

Transfer methods take GSP payload values, with addresses already translated to physical bytes. They do not signal
interrupts, acquire service rights or translate virtual addresses. The service layer must supply those pieces.

## Vertices and fragments

Attribute loaders support signed bytes, unsigned bytes, signed shorts and floats, component alignment, padding,
strides, fixed f24 attributes, immediate submission and 8/16-bit indices. Triangles, strips and fans feed fixed-size
clipping arrays. The vertex programs accept program/descriptor uploads, both uniform encodings, integer and
boolean uniforms, input permutation and sparse output maps. Arithmetic, comparisons, address registers, MAD/MADI,
conditional jumps, calls, if/else, loops and breaks run with a bounded stack and instruction budget. Invalid shaders
increment the fault counter instead of hanging the caller.

**The vertex programs, on one thread.** The shader runs once per distinct vertex of a draw, 16 at a time
(`Shader::Batch`, [`shader.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/pica/shader.cpp)). `Shader::Prepare` makes a program into a list of
operations the first time a draw needs it with these booleans and integers, and keeps it: each operation works on one
component of a register for the whole batch, a swizzle is only the place of its operand, and the calls, the loops and the
choices by a boolean are gone. A branch on a comparison ends a block of the list; when the vertices of a batch part
there, each side runs to its end on its own copy of the registers. The results are those of the same program run one
vertex at a time, bit for bit. The vertices are not split between threads: with one core, waking the others and waiting
for them cost more than the programs did.

Clip-space vertices are clipped against positive w and all six view-volume planes (depth from -w through zero),
then divided by w and mapped to the viewport. Rasterization uses pixel centres and a shared-edge inclusion rule.
Colour and texture coordinates are perspective-correct. Face culling, scissor, flat colour, depth range and
w-buffering precede the fragment tests. Colour/depth buffers use 8x8 Morton tiles in guest memory.

Two conventions the games' data settles. Window y and texture t grow upwards, rows in memory downwards: a fragment at
window y goes to the buffer's row height - 1 - y, and t = 0 reads the last row (a texture a game renders to reads back
the right way up). A vector of float24 values (fixed attributes, immediate vertices, float uniforms) comes as three
words, the first holding w and the top of z, the last the bottom of y and x, as the 32-bit uniform mode gives w first.

Texture units 0–2 read RGBA8, RGB8, RGB5A1, RGB565, RGBA4, IA8, HILO8, I8, A8, IA4, I4, A4, ETC1 and ETC1A4.
Texture format codes 2 and 3 have the opposite order from LCD/transfer format codes. Samplers implement nearest,
bilinear, edge/border clamp, repeat and mirrored repeat. Six combiners provide independent RGB/alpha sources,
operands, functions, scales, constants and buffer feedback. Alpha rejection precedes stencil/depth tests and writes;
blending or a logic operation then respects individual colour write masks, and the switches of 0x113 (colour) and
0x115 (depth, stencil) turn the writes off whatever the masks say: a pass that only marks the stencil draws no
colour. Depth formats are D16, D24 and D24S8.

Per draw, the texture units the combiners read and the target buffers are looked up once; without an alpha or
stencil test, a fragment the depth test rejects skips its texturing and combiners, and a combiner stage that only
passes the previous colour on is skipped.

Geometry shader requests skip the draw and report once per GPU instance. Fragment lighting is drawn with flat lights
(reported once): the fragment's primary colour is the global ambient plus each light's ambient and half its diffuse,
the same for the whole draw (no normals, tables, spots or specular; the secondary colour stays black), so Giants'
characters show their colours instead of black. Fog requests report once and draw without fog. No buffers are allocated per vertex or pixel; transfers allocate one snapshot.

## Limits and verification

The CPU's drawing is a reference, not a way to play: no fragment lighting beyond flat lights, no fog. Neither renderer
has geometry shaders. Cube/shadow/procedural textures, mipmap selection, 32x32 framebuffer
tiles and hardware cache/interrupt timing are not implemented. A list goes on with another through the command buffer
channels (a write to 0x23c or 0x23d; at most 65536 such jumps a list). Shader arithmetic uses host
float precision rather than reproducing every f24 intermediate rounding and transcendental approximation. Pixel
coverage and colour rounding have synthetic regressions; exact hardware subpixel precision is not claimed.

`ArkeyanPicaTest` builds only these sources and runs entirely on synthetic memory and commands. It checks command
masks and alignment, shader arithmetic and control flow, texture decoding, flat/textured tiled triangles, vertex
inputs, combiners, fragment operations, fills, transfers and rotated LCD decoding. It is registered in `ctest`, the
quality checks and `tools/test_all.sh`. The suite is also exercised with address and undefined-behaviour
sanitizers. No cartridge or captured GPU commands are part of the suite.
