# The Wii host's GX: the write-gather pipe, the FIFO and the command processor

> **Purpose:** how do GX's commands get from the game's code to the host, and what does the host read from them? · **Status:** current (2026-11-25) · **Tags:** [V]

## How GX feeds the hardware
GX, the SDK's graphics library, writes every command to one address, the **write-gather pipe** (`0xCC008000`): the
processor gathers the stores (bytes, halves, words, floats, quantized pairs) into 32-byte lines and writes each full
line to the **CPU's FIFO** in memory, at the processor interface's write pointer (`0xCC003014`: the address in bits
5-28, the wrap bit `0x20000000`; the FIFO's base and end at `0xCC00300C` and `0xCC003010`), which moves on by 32 and
back to the base past the end. `GXFlush` writes 32 zero bytes (no-ops) to push out the last line. In GX's immediate
mode the graphics processor's FIFO is the same one (**linked**: the command processor's control register,
`0xCC000002`, has its read enable `0x1` and its link `0x10`) and the GP reads each line as it comes. A display list is
built with the CPU's FIFO pointed at the list's buffer, unlinked (`GXBeginDisplayList`), its length the write
pointer's progress (`GXEndDisplayList`); the FIFO then calls it by address and size.

## In the translation
In the code, GX's writes are stores through a register `lis` set to the pipe's upper half (`0xCC01`, the store's
displacement `-0x8000`), or one copied from it (`mr`, `addi`): XenonRecomp's `write_gather_pipe` option
([xenonrecomp.md](../../tools/toolchain/xenonrecomp.md#the-750cl-wii)) translates every store through such a register
as `PPC_MM_STORE_*` (`PPC_MM_STORE_PAIRED` for `psq_st`), and the host's
[`consoles/wii/gather_pipe.h`](https://github.com/arkeyan-forge/runtime-wii/blob/main/gather_pipe.h), included before the translation, sends those whose
address is the pipe's to `wii::gx::GatherWrite` and the others to memory. The registers are found over the whole
function, not along its paths, so a register that also points elsewhere only adds a check. SuperChargers Racing
(2026-11-25): 4,644 such stores and 29 quantized ones; of the engine's 3,706 stores at displacement `-0x8000`, all but
4 go through such a register, and those 4 are ordinary memory (`addis` from a pointer). Its game module has none: it
draws through the engine's GX.
A pointer handed to a function cannot be followed: the engine's software skinning redirects the pipe to a vertex
buffer (`GXRedirectWriteGatherPipe`, which returns `0xCC008000`) and streams each vertex through small helpers that get
that address as an argument (`psq_st` at `0(r3)`). Racing hooks those four helpers (`games/racing/racing/hooks.cpp`: a
position and a normal, stored or copied) and sends their stores to the pipe when the address is the pipe's; without
them the skinned buffer stays zero and every character and vehicle is drawn at the origin.

## On the host (`consoles/wii/gx_fifo.{h,cpp}`)
- **The pipe**: `GatherWrite` fills a 32-byte line, byte by byte in the CPU's order; a full line goes to the CPU's
  FIFO at the write pointer, which moves on (or wraps, the wrap bit set). Linked, a copy of the line goes to the GP
  queue. The GP's read and write pointers (`0xCC000038`, `0xCC000034`) still track acceptance by the host, with
  distance 0; queue back-pressure replaces watermarks. The pointer wraps only on reaching the
  end's line: `GXRedirectWriteGatherPipe` points the FIFO at a buffer of its own (often in MEM2) with a 64 MB end
  below it, and the lines must go on there, not back to the base (low memory).
- **The pipe's address register** (WPAR, SPR 921, which the translation does not read or write): `PPCMfwpar` reads
  it empty (each line is gone at its 32nd byte), so the SDK's wait for the pipe to drain ends; `PPCMtwpar`
  (redirecting, restoring) empties the line begun, the zero padding the SDK writes to push the last line out. Both
  are hooks (`games/*/<id>/addresses.h`), `wii::gx::GatherReset` the second's.
- **The command processor** (`wii::gx::CommandProcessor`, one: `wii::gx::Processor()`): the FIFO's bytes in any pieces
  (a command cut by a line's end waits for the rest), each command run whole: `0x08` CP registers (the vertex
  descriptor `0x50`/`0x60`, the vertex formats `0x70`-`0x97`, the arrays' bases `0xA0`-`0xAF` and strides `0xB0`-`0xBF`),
  `0x10` the transform unit's memory and registers (`0x0000`-`0x1057`), `0x20`-`0x38` the indexed loads (XF words
  from arrays 12-15), `0x40` a display list (run from memory, not from a list), `0x61` BP registers (with `0xFE`, the
  next write's mask), `0x80`-`0xBF` draws (the primitive in bits 3-5, the vertex format in 0-2, a 16-bit count, then the
  vertices). Each draw's vertex size comes from the descriptor and its format: per attribute, nothing, direct (its
  components' count and format), or an 8- or 16-bit index (an NBT normal by three when the format says so).
  `onDraw`, `onCopy` (BP `0x52`, an EFB copy) and `onBp` hand them on. An opcode not known stops the stream until
  `Reset` (none in SuperChargers Racing's boot).
- **The counters**: `[vi] frame buffer N` logs the lines, commands, draws, vertices, lists and copies since the last
  frame buffer (frames 1-3, 60, 600).

## Vertices
[`consoles/wii/gx_vertex.h`](https://github.com/arkeyan-forge/runtime-wii/blob/main/gx_vertex.h) exposes `Vertex` and `DecodeVertices`: a draw's raw
bytes become positions, normal/binormal/tangent vectors, two RGBA byte colours, eight texture coordinates and their
matrix indices, without allocation or a GPU. The descriptor (CP `0x50`/`0x60`) selects absent, direct, 8-bit indexed
or 16-bit indexed attributes; the draw's VAT slot selects CP `0x70`/`0x80`/`0x90` plus its format. Sizes agree with
`CommandProcessor::VertexSize`. Absent components are zero, including z for xy positions and t for s-only texture
coordinates. Absent matrix indices use CP `0x30` (position, then textures 0-3 in six-bit fields) and `0x40`
(textures 4-7); present indices retain the vertex's byte.

Position and texture components are big-endian u8, s8, u16, s16 divided by `2^shift`, or f32 unchanged. The position's
shift is VAT A bits 4-8; texture 0's is A bits 25-29; textures 1-3 use B bits 4-8, 13-17, 22-26; textures 4-7 use C
bits 0-4, 9-13, 18-22, 27-31. Normals use s8/64, s16/16384 or f32; NBT contains nine components in normal, binormal,
tangent order. Colours decode RGB565, RGB888 and RGB888x as opaque (x ignored), and RGBA4444, RGBA6666 and RGBA8888
with alpha. Packed channels expand by bit replication; RGBA6666 takes R, G, B, A as six bits each, high first.

An indexed attribute reads array 0 (position), 1 (normal), 2-3 (colours), or 4-11 (textures), at physical base
CP `0xA0 + array` plus index times stride CP `0xB0 + array`. The cached address is `0x80000000 | (physical & 0x1FFFFFFF)`;
the entire attribute must pass `InMemory` before it is read. Failure returns false and may leave partial output.
NBT uses one index to nine consecutive components, or, with VAT A bit 31 set, three indices to three components each.

`TriangleListSize` gives the output index count and `TriangleList` writes indices offset by `first`. Both quad
opcodes produce `(0,1,2), (0,2,3)` for each four vertices. Triangles retain their order. Strip triangle i uses
`(i,i+1,i+2)` when even and `(i+1,i,i+2)` when odd, preserving winding. Fans use `(0,i,i+1)` for i starting at 1.
Incomplete quads or triangles are omitted; strips and fans below three vertices, lines, line strips and points
produce no indices. Lines and points will use a separate drawing path.

`ArkeyanGxVertexTest` (in `ctest`) uses synthetic vertices: every numeric and colour format, xy positions, normal
and NBT encodings, all eight texture shifts, explicit and default matrices, both index widths in mapped MEM1 and
MEM2, and rejected out-of-memory attributes. Each decode case checks its byte size against `VertexSize`; primitive
tests check the lists, their winding, offsets and short counts. No game data or renderer is needed.

## Software renderer
The first renderer draws on the CPU, for correctness before speed (`consoles/wii/gx_raster.{h,cpp}`, `gx_efb.{h,cpp}`,
`video.{h,cpp}`). The command processor hands it each draw (`onDraw`) and each BP write (`onBp`: the TEV's colour and
konst registers share BP `0xE0`-`0xE7`, bit 23 choosing the bank).

- **The EFB** (`wii::gx::Efb`): 640 x 528 colours (RGBA8) and 24-bit depths, as the console's embedded frame buffer.
- **A draw**: its vertices decoded ([Vertices](#vertices)), transformed by the position matrix (XF `pmi * 4`), the
  projection (XF `0x1020`-`0x1026`) and the viewport (`0x101A`-`0x101F`, its 342 offset), the colour channels (XF
  `0x1009`-`0x1011`: material, ambient and per-vertex lighting) and the texture coordinates
  (XF `0x103F`, `0x1040`); each triangle culled (BP `0x00` bits 14-15), clipped to the scissor (BP `0x20`, `0x21`) and
  rasterised; per pixel the TEV stages (BP `0xC0`/`0xC1`, their order `0x28`, konst selections `0xF6`), the alpha test
  (`0xF3`), the depth test and update (`0x40`) and the blend (`0x41`). Textures (BP `0x80`, `0x88`, `0x94`, `+0xA0` for
  maps 4-7) are sampled nearest or bilinear ([gx_textures.md](gx_textures.md)). Each map retains its decoded RGBA
  and encoded bytes across draws; address, format, dimensions and an exact byte comparison invalidate the cache on
  changes, including writes at the same address. Indexed C4/C8/C14X2 decode uses IA8/RGB565/RGB5A3 palettes;
  the cache also compares TLUT address, format and exact palette bytes. BP `0x64`/`0x65` loads snapshot palette
  memory into 32 KiB of TLUT storage; source rewrites take effect only on reload. Sampler state is refreshed independently.
- **The EFB copy** (BP `0x52` with its "to the XFB" bit, `0x4000`): the source (`0x49`, `0x4A`) converted to YUYV
  (BT.601, video range) at the destination (`0x4B`, in 32-byte units; the stride `0x4D`), scaled in height by `0x4E`
  (256 / scale) when bit `0x400` is set, then the EFB cleared to `0x4F`-`0x51` when bit `0x800` is.
- **The texture copy** (BP `0x52` without `0x4000`): `CopyToTexture` writes the source rectangle to guest memory
  in GX tiles ([gx_textures.md](gx_textures.md)). The format code is `((bp52 >> 4) & 7) | (((bp52 >> 3) & 1) << 3)`;
  `0x4D` is the byte stride between tile rows, in 32-byte units. Colour copies support I4, I8, IA4, IA8, RGB565,
  RGB5A3, RGBA8, R4, RA4, RA8, A8, R8, G8, B8, RG8 and GB8. Bit `0x8000` selects BT.601 video-range intensity
  for the I/IA formats; without it R/RA retain the red channel. RGBA8 has separate AR and GB planes; RG8 and GB8
  put G/R and B/G bytes into IA8 tiles. With BP `0x43`'s pixel format Z24 (`3`), copies read depth: Z4, Z8 (high),
  Z8M, Z8L, Z16 (high), Z16L and Z24X8. Z16 bytes are reversed; Z24X8 decodes as high/middle/low depth bytes in
  RGB with alpha `255` ([GX documentation, §8.9](https://pokeacer.xyz/wii/pdf/GX.pdf#page=95)).
  Bit `0x200` halves both dimensions with a 2×2 box average before conversion (integer truncation, independently
  per colour channel or over the 24-bit depth). The source rectangle is clipped to the EFB first. Odd dimensions
  round up when halved, repeating the last source pixel at an incomplete box; unused texels in edge tiles are zero.
  Copies allocate no buffers and validate the entire written span before writing: an invalid format, source origin,
  insufficient tile stride or destination outside MEM1/MEM2 is refused without writing or clearing. Successful copies
  then clear the source rectangle when bit `0x800` is set, using the same clear registers as display copies.
  Textures are decoded again on the next draw, so copied pixels replace any previous decode at that address.
- **The window** (`wii::video`): `VISetNextFrameBuffer`'s frame buffer, its size the last display copy's to it,
  converted back to RGBA and shown through the host's GPU layer (Metal on the Mac). The console's SYSCONF says 16:9
  (`IPL.AR`), so the game draws anamorphic 640-wide frames: they are shown 16:9 wide (`gpu::Settings::displayAspect`,
  `presentrect::ShownWidth`) in a 1280 x 720 window (4:3 and 1280 x 960 with the setting off); `video::Pump` reads the window's
  events and remote 1's buttons ([remotes.md](remotes.md)) on the main thread. `ARKEYAN_WII_FRAMES=<folder>` writes frames
  1-3 and every 60th there as PPM pictures, for the tests (they hold the game's pictures: keep them in `private/`).

The position matrix and projection retain each vertex's clip-space `(x, y, z, w)` before the perspective divide.
Perspective triangles are clipped with Sutherland-Hodgman against GX's near plane (`z + w >= 0`) and a positive-w
guard (`w > 1e-6`); colours and texture coordinates are interpolated linearly in clip space at intersections.
Fixed arrays hold the polygon without allocating per triangle. The polygon is divided by w, mapped to the viewport,
culled and drawn as a triangle fan, with perspective-correct colour and texture interpolation. Orthographic
projections (`w = 1`) keep their existing path without near clipping. The triangle and cull counters count input
triangles, including those split into a fan; a triangle removed by clipping produces no pixels.

TEV inputs, konst values, destinations, bias, scale and clamp bounds are prepared once per draw. Direct copies and
unbiased modulation use shorter integer paths. Chains of 1-3 modulations sharing raster and texture inputs run
directly, preserving each byte truncation, with independent colour and alpha resets. Stages sharing a texture map
and coordinate reuse the same sample; each raster colour channel is interpolated once per pixel. Repeat sampling of power-of-two textures uses a mask.
The alpha test caches its 256 possible outcomes when BP state changes, and source-alpha blending has a direct
integer path. Coverage, depth and perspective interpolation retain their floating-point expression order to
preserve rounding.

Swap-table selectors in each stage's alpha environment remap texture and raster inputs during preparation, including
replicated alpha inputs. Fast modulation chains require the resulting channel mappings to match, so swaps cannot
bypass them. Comparison stages support R8/GR16/BGR24 packed comparisons (R is the low byte) and per-component RGB8,
with greater-than/equality variants and signed D plus conditional C; alpha compares its own inputs. Packed inputs
are read before any destination component is replaced. All sixteen blend logic operations respect colour/alpha
write masks; enabled blending takes precedence.

After triangle setup and texture decode, a persistent pool takes disjoint horizontal bands from a shared cursor,
with up to four times as many bands as workers, preserving triangle order within each band. It waits for every
band and sums private worker counters. The default is hardware concurrency minus one,
clamped to 1-8 including the caller; `ARKEYAN_WII_RASTER_THREADS` overrides it, with 1 selecting serial rendering. Draws below
4096 pixels of summed scissored bounding boxes, or with fewer rows than threads, stay on the caller. Scratch
buffers retain capacity. Tests compare complete colour/depth arrays and counters at 1 and 4 threads, including
overlapping blended triangles, changing and invalid textures, and clipped fans.

`ArkeyanGxRasterTest --bench` runs outside `ctest`: two synthetic frames with 9,600 lit, textured, blended,
depth-tested triangles each, mixing small and large triangles with two or three TEV stages and nearest or bilinear
sampling. It reports the mean of three warmed frames at one thread and at hardware concurrency clamped to 2-8;
clearing, vertex processing, draw setup and rasterisation are timed. It compares complete colour/depth arrays
between thread counts. `--bench --record <file>` saves those arrays, and `--bench --verify <file>` compares them
byte for byte with a previous build. The benchmark uses anonymous memory without shared guest mappings.
`--bench-textures` measures 256 small draws of 24 triangles reusing a 512 x 512 texture, with the same thread and
reference-file options, to isolate repeated texture decoding. These small draws stay on the caller; the thread
count reports the configured pool size.
`ArkeyanGxRasterTest --standalone` and `ArkeyanGxEfbTest --standalone` run the full synthetic suites in the same
memory mode when shared guest mappings are unavailable. Raster regressions include 128 deterministic TEV states
across 1-16 stages and cache reuse, texel rewrites, format/size/address changes and invalid-to-valid transitions.
Short modulation chains are compared against equivalent general TEV draws, including independent RGB/alpha resets,
nearest and bilinear sampling, and orthographic and perspective interpolation. Separate exact-buffer cases cover
all comparison modes, aliased compare inputs/destinations, signed intermediate results, all four swap tables through
copy and multiply paths, shared texture samples, all logic operations and masks, and every indexed texture and TLUT
format with palette reloads, binding changes and truncated palettes. The deterministic arithmetic regression keeps
its original expected hash by expressing the former unsupported comparison placeholders as explicit D-only stages
and selecting identity swaps; comparison and swap behavior is checked independently.

Measured on arm64, Release (`-O3`), without concurrent compilation: one warm-up frame and the mean of three
measured frames per case. Values are ms/frame at **1 / 8 threads**. The optimized version produces the same colour/depth buffers, byte for byte.

| Version | 2 stages, nearest | 3 stages, bilinear |
|---|---:|---:|
| Original | 7997.7 / 1677.2 | 12265.7 / 2287.9 |
| Prepared TEV, fast paths, texture cache, dynamic bands | 2084.0 / 440.5 | 2500.1 / 545.9 |

For `--bench-textures`, at one thread, the two-stage case changes from 710.9 to 20.3 ms/frame and the three-stage
case from 785.7 to 63.3 ms/frame. This measures repeated texture reuse rather than a game frame. Cache storage is
bounded by eight map slots, each retaining decoded RGBA and the encoded bytes; changing content still decodes.

Lighting uses up to two channels (XF `0x1009`), with independent RGB and alpha controls at `0x100E`-`0x1011`.
Each selects register or vertex material and ambient sources, an eight-light mask, diffuse none/signed/clamped,
and attenuation disabled/spot/specular. Ambient registers are at `0x100A`-`0x100B`, material at `0x100C`-`0x100D`.
The normal matrix starts at `0x0400 + positionMatrix * 3`, using the same row index as the position matrix;
its transformed normal is normalized in view space. Disabled lighting and channels beyond the configured count
retain the selected material colour.

Light records start at XF `0x0600 + 0x10 * index`: RGBA at word 3, angular A coefficients at 4-6, K coefficients
at 7-9, view-space position at 10-12 and direction or specular half-angle at 13-15. Diffuse lighting uses the
normalized vertex-to-light vector; a distant position approximates a directional light. Spot attenuation uses
the nonnegative dot product with the stored direction in the A polynomial, divided by the K polynomial in distance.
Specular attenuation uses nonnegative `N.H` in both polynomials when `N.L > 0`, otherwise zero as their argument.
Negative numerators clamp to zero; nonpositive denominators contribute zero. Ambient and light contributions
are summed, clamped to 0-255 and multiplied by material / 255 before interpolation. These equations follow the
[public transform-unit lighting description](https://patents.google.com/patent/US6639595B1/en#description).
This floating-point path does not reproduce the transform unit's reduced internal precision or byte rounding.

GX's clip-space depth from `-w` to `0` maps to the viewport's depth range. Both transformed vertex depths and the
interpolated pixel depth are clamped to `0..0xFFFFFF`, the latter before comparison and writing to the EFB. This
keeps far-plane roundoff from rejecting pixels against a buffer cleared to `0xFFFFFF` with a less-or-equal test.

`ArkeyanGxRasterTest` (in `ctest`) feeds synthetic GX commands and vertices in mapped memory to the software
rasteriser. It checks identity position matrices with perspective and orthographic projection, the viewport's 342
offset and depth mapping, flat and interpolated vertex colours, exact triangle and additive quad coverage, both
windings under every cull mode, inclusive scissor bounds, depth comparison and disabled depth updates, alpha
rejection, source-alpha blending, all four TEV konst colours through BP's shared register banks, and raster counters.
Clipping cases cover a vertex behind or on the eye plane, a triangle wholly behind the eye or outside the near
plane, the positive-w guard, both windings and every cull mode after clipping, and colour and texture interpolation
across new vertices. A far-plane triangle checks every pixel for holes with less-or-equal comparison, with depth
updates both enabled and disabled.

Lighting cases cover facing and perpendicular directional lights, all eight light-mask bits, additive saturation,
signed versus clamped diffuse, spot cutoff and distance attenuation, specular highlights, vertex/register material
and ambient sources, indexed normal-matrix rotation and normalization, channel count and independent alpha lighting
on both channels. Triangle cases also exercise direct normals and default versus per-vertex matrix indices.
`ArkeyanGxRasterTest --transform-only` runs the transform and lighting equations without mapping guest memory;
the full test additionally checks rasterized triangles and their serial/parallel agreement.

## GPU renderer

`ARKEYAN_WII_RENDERER=cpu|gpu` selects the renderer. With no selection, a working host GPU selects `gpu`;
backend or GX setup failure selects `cpu`. The CPU path remains the reference. Unknown selection values select CPU.
`consoles/wii/gx_gpu.{h,cpp}` connects the command processor to `runtime/gpu/gx.{h,cpp}` over the existing GPU worker.
Neither path starts a shader compiler at runtime: Metal, SPIR-V and DXIL entry points are built and embedded by CMake.

`Rasterizer::Prepare` shares vertex decoding, position transforms, lighting, texgen, near clipping, winding rejection
and scissor preparation between both paths. The GPU receives triangles with homogeneous positions reconstructed from
screen x/y, clamped depth and reciprocal w, two colours and eight texture coordinates. Attribute interpolation retains
perspective correction. Colour and depth targets are 640 x 528 RGBA8 and D32_FLOAT; GX depths are normalized from
24-bit values. Target creation and screen-to-clip conversion keep the dimensions explicit for a later resolution scale.

One integer TEV shader consumes a snapshot of all BP state and both shared-address register banks per draw. It supports
16 stages, signed registers, add/subtract, bias/scale/clamp, all colour and alpha inputs, konst fractions/components,
swap tables, stage texture/coordinate/raster orders, packed R8/GR16/BGR24 and per-component comparison modes.
Alpha rejection uses both comparisons and AND/OR/XOR/XNOR. Depth tests/writes, colour/alpha write masks and blend factors
including reverse subtraction use pipelines cached by state. Plume has no portable logic-operation state: those draws
read back colour/depth, run the reference rasteriser and restore both targets before subsequent GPU work.
A pipeline that cannot be created uses the same reference fallback, and its state is not asked for again: each attempt
holds the game thread while the driver tries. The pipeline layout allows an input layout, without which D3D12 refuses
every GX pipeline (Vulkan and Metal have no such flag).
The shader writes TEV registers through constant indices only: on Apple Silicon, Metal lost a store through a computed
index once the alpha test could discard, so the test saw alpha 0 while the output kept the right value.

Textures use the existing GX decoders. A bounded cache keys address, size, format and TLUT binding; each use hashes the
encoded bytes and relevant palette entries. Memory rewrites re-decode and upload in command order. BP TLUT loads snapshot
palette bytes into compact TMEM storage in the command processor, so changing the source memory affects sampling only
after another TLUT load. Nearest and bilinear sampling implement the CPU path's wrap/clamp/mirror rules explicitly.

`CopyToTexture` supplies the existing CPU reference and memory fallback, with the colour/depth formats, intensity,
clipping, half-size truncation and padding described above. The GPU colour-copy shader follows those same rules.
`SampledCopyOf`, next to the encoder, describes only directly sampleable copies; it does not encode pixels.
For tightly packed colour formats 0–6, a GPU copy pass produces the quantized decoded texture, which the texture cache
reuses when its encoded memory hash still matches. Component copies, depth copies and padded tile-row strides take the
memory decode/upload fallback. Clear-after-copy affects both GPU attachments and the original source rectangle.
Before clearing, the renderer waits for the GPU snapshot to finish reading the source EFB. This adds a completion wait
to clear-after copies; the stored texture must retain the source background and alpha as well as its drawn pixels.

XFB copies also create GPU snapshots with the existing nearest vertical scale, BT.601 YUYV conversion, pairwise chroma
and conversion back to RGBA. Presentation uses the snapshot directly while its memory hash matches. CPU writes to the
XFB select the ordinary memory upload path. Four snapshots retain distinct display-copy destinations; frame dumps use
the memory path.

**Memory visibility fallback:** translated guest loads access mapped memory directly; there is no read notification
that could trigger a deferred materialization. Every copy therefore synchronously reads back the EFB colour (depth only
for depth copies), writes the guest destination with the reference encoder and only then completes. GPU copies remain
available for subsequent sampling/presentation. This preserves direct guest reads, aliases, overlapping copies and CPU
rewrites, but retains a copy-time stall. Readback only on a guest read needs a read-watch/accessor mechanism first.

GP queue ownership and back-pressure are unchanged. Observing a token or returning from `DrawDone` means that the GP has
read every vertex and texture before it and written every copy to memory: all the guest can see. Neither waits for the
GPU to finish drawing: a race sets about 30 tokens a frame, and waiting at each took 10 to 14 ms of it.
`ARKEYAN_WII_GP_THREAD=0` uses the same ordering on the caller.

`ArkeyanGxGpuTest`, registered with `arkeyan_add_tests`, starts an offscreen backend without a window or game data. Synthetic
GP streams render through CPU and GPU, comparing full colour/depth buffers with a two-unit tolerance. Cases include
flat/Gouraud colour, textures and rewrites, palettes and reloads, 16 TEV stages, comparison modes, alpha logic, overlapping
depth, blending/subtraction, logic fallback, write masks, swap tables, texture-copy formats/box filter/clear and XFB
scaling/presentation. The first cases also check that no draw fell back to the reference (a refused pipeline would
otherwise match it). No GPU is a reported CTest skip (exit 77), as in the container checks: run it on a PC with a GPU
after a renderer change. If guest mapping fails, direct-vertex cases still run
and memory-dependent cases print a skip message. `ArkeyanGxEfbTest` checks texture-copy bytes, decoded formats, stride,
box filtering, depth, clear and rejected destinations.
The GPU, raster and EFB tests accept `--standalone` for anonymous synthetic memory without mirrored windows.
CTest registers separate raster and EFB synthetic cases; the original tests continue to exercise the real guest mapping.
The copy-clear regression first refuses an eight-unit RGBA8 stride without touching memory or clearing, then succeeds
with sixteen units: a 32-pixel row contains eight 64-byte tiles, requiring 512 bytes.
The CPU raster test also checks the RGBA8 tile planes and samples a 32-pixel copy after clearing its source, retaining
the background's nonzero RGB and low alpha exactly; the GPU test checks the source separately before copying it.

**Not yet**: indirect texture stages, mipmaps/LOD, fog, copy gamma/conversion/filter precision, GPU component/depth or
padded-stride texture copies, deferred readback on guest memory reads and a user-selectable resolution scale.

## GP thread and synchronization
`consoles/wii/gx_thread.{h,cpp}` owns a persistent host worker and a ring of 65,536 entries (3.5 MiB on a 64-bit host).
Each entry contains a complete 32-byte gathered line or a callback marker with a context and a value. Admission
copies the entry under one mutex; a full ring waits on a condition variable. The worker removes an entry, releases
the mutex, and executes it before taking the next. One additional entry can be executing outside the ring. There
is no allocation per submission after startup and no queue lock for individual bytes. Command decoding and the
rasterizer retain their existing reusable buffers.

The CPU still writes FIFO memory and advances PI/CP transport registers. Display-list construction therefore
remains synchronous, including unlinked and redirected FIFOs; the GP counts those lines but does not execute them.
The queue owns the linked command bytes, so a wrapped FIFO cannot overwrite pending commands. Display lists,
indexed attributes and textures are read from guest memory when executed, as on the console: their storage must
remain valid until a draw-done or draw-sync confirms completion.

By default the worker runs `CommandProcessor::Feed`, draw/BP/copy callbacks, EFB work and presentation in FIFO order.
`ARKEYAN_WII_GP_THREAD=0`, read once before the first submission, executes the same entries synchronously on the CPU
thread. Callback installation in `video::Start` happens before guest execution. `Processor()` and its register and
counter references belong to the GP after startup; a CPU inspector must first call `DrawDone()` and submit no new
work while inspecting them.

Synchronization points:

- `GXDrawDone` and `GXWaitDrawDone` reach `gx::DrawDone` through `os::Skip`'s existing function-name dispatch.
  They pad and submit a partial gathered line, then wait for the accepted sequence at the fence. This also waits
  for a draw currently executing outside the ring. The worker publishes completion only after all callbacks return.
- `GXSetDrawSync`'s hook reaches `os::DrawSyncReached`, which submits a token marker after flushing the gathered
  prefix. The GP writes the big-endian token at PE `0xCC00100E` when it executes that marker; subsequent work may
  still be pending. The existing guest `GXReadDrawSync` reads that register. Interrupt delivery is not implemented.
- `VISetNextFrameBuffer` submits a marker after flushing the prefix. The marker reads and resets frame counters,
  looks up the XFB copy dimensions and calls `video::Show`, after all preceding copies. EFB state, BP registers,
  rasterizer state, the remembered XFB copies and conversion/presentation buffers are consequently GP-owned.
- WPAR's `GatherReset` still discards only the partial gather line; it does not cancel already accepted work.
  PI/CP registers stay CPU-owned, including their reads used to construct and restore display lists.
- The window loop closes queue admission, wakes blocked producers, drains accepted work and joins the GP before
  returning. `GpQueue` destruction does the same. New submissions after closure are rejected; the process-lifetime
  queue and processor storage stay alive for the remaining guest host threads until process exit.

The runtime audit found no other production `Processor()`, `BpRegisters()`, EFB or XFB-copy consumers outside
`gx_fifo.cpp`, `os.cpp` and `video.cpp`. Window events and remote input stay on the main thread and do not inspect
GP state. Guest RAM and MMIO retain the existing direct translated accesses; unsynchronized guest reads/writes
concurrent with the GP are not made safe by the queue and must follow the console's synchronization protocol.

`ArkeyanGxThreadTest` uses synthetic commands to compare full colour/depth buffers, XFB bytes, command counters and
raster counters with direct feeding, in both queue modes. Gated callbacks check draw-done waits (including partial
gather lines), token ordering, presentation after a copy, copied queue data, bounded back-pressure, shutdown and
destruction with work pending. Queue, fence and EFB comparisons run before guest-memory mapping;
`ArkeyanGxQueueTest` registers this subset independently (`ArkeyanGxThreadTest --queue-only`), without guest RAM
or MMIO. Full XFB and gather/token integration checks require mapped guest memory. `ArkeyanGxFifoTest` and
`ArkeyanGxFifoDirectTest` run the FIFO regressions with the GP thread enabled and disabled.
`ArkeyanGxEfbTest` copies synthetic EFB patterns to every supported colour and depth format and decodes them with
`gx_texture`, comparing exact eight-bit components and allowing only the destination format's quantization error.
It covers source offsets, multiple and partial tiles, padded tile-row strides, half-size copies, EFB clipping,
known intensity values, copying before clearing, and refused writes at both memory limits. `ArkeyanGxRasterTest`
also copies two different pictures to the same texture address through BP triggers and checks successive draws
sample the new pixels. Copy filtering, gamma correction and hardware-specific EFB precision are not emulated.

**Not yet**: draw-done and token interrupts, an unlinked GP FIFO (one FIFO filled while the GP reads another).

## How far it boots [V] (2026-11-25)
SuperChargers Racing, its boot to the main loop: the first frame buffer after 115 lines (1,011 commands, a draw of 4
vertices, 2 copies); each frame of the loop 22 lines, 90 commands, 3 draws of 4 vertices and one copy; no opcode not
known, no display list yet.

## How to test it
`ArkeyanGxFifoTest` (in `ctest`): the pipe's lines in an unlinked FIFO, the write pointer's wrap, a byte and a word
sharing a line, a redirected buffer past the end, the line emptied by WPAR's write; linked, CP and XF loads, a draw's vertices, a masked BP write, an EFB copy, the GP's pointers; a
display list called whole and one cut in a draw; an indexed load; vertex sizes from the descriptor and formats; a
command cut between two pieces; an opcode not known. `ArkeyanXenonRecompTest`: the stores `write_gather_pipe` marks
(`stw`, `sth`, `stb` through `mr`, `stfs`, `psq_st` through `addi`) and one it leaves.
