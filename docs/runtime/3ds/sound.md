# The 3DS host's sound: a frame from shared DSP memory

> **Purpose:** how the host mixes a program's DSP sources into stereo samples · **Status:** current (2026-12-29) · **Tags:** none

Code: [`3ds/dsp_mixer.{h,cpp}`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/dsp_mixer.cpp), `ctr::dsp::Mixer`.
Test: [`ArkeyanCtrDspTest`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/dsp_mixer_test.cpp), synthetic memory and samples only.
The mixer runs on the CPU. Each call produces 160 stereo frames at 32728.498 Hz, using 24 persistent source states.

## Calling it

Construct `Mixer(uint8_t* dataRam, Memory memory)` once. `dataRam` points to the 0x40000 host bytes mapped at guest
`0x1FF40000`. `Memory` is `std::function<const uint8_t*(uint32_t physical, size_t size)>`: it maps a complete sample
buffer in physical FCRAM (`0x20000000`–`0x28000000`) or returns null. The mapping must remain valid until playback
finishes or the source buffer is replaced. The callback must not allocate or log on the frame thread.

Call `Frame(int16_t* out)` on that thread with room for 320 samples: left, right, repeated 160 times. Serialize calls
and shared memory updates. All state and scratch storage have fixed sizes; the mixer allocates and logs nothing
inside `Frame`.

`dsp::DSP` ([`dsp.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/dsp.cpp)) owns it: one thread, started at the program's first wake of
the firmware and kept for good (a sleep then a wake must not start a second), calls `Frame` every 160 samples (4.89 ms),
signals the program's interrupt event, and queues the samples on an SDL audio stream at 32728 Hz. Up to five frames
late it catches up, less than the reserve of six queued after a dry run; the frames missed beyond that are skipped. Past
128 ms queued, a frame is dropped rather than played late.

```sh
nice ninja -C build -j4 ArkeyanCtrDspTest
build/ArkeyanCtrDspTest
ctest --test-dir build -R '^ArkeyanCtrDspTest$' --output-on-failure
python3 -I tools/check_docs.py
```

## Shared regions

Addresses are DSP words, relative to `dataRam`; multiply by two to obtain a byte offset. Region 1 adds `0x10000`
words. Individual words are little endian. Addresses, sample counts and positions have their high word first:
`0x12345678` occupies bytes `34 12 78 56`. Dirty flags and floats are ordinary little-endian 32-bit values: a game
writes a gain of 1.0 as `00 00 80 3F`. Sample PCM16 data in FCRAM is ordinary little endian.

| Structure | Region 0 word address | Layout used |
|---|---|---|
| Frame counter | `0xBFFF` | one u16 |
| Source configurations | `0x9E92` | 24 × 192 bytes |
| Source statuses | `0x8680` | 24 × 12 bytes |
| ADPCM coefficients | `0xA792` | 24 × 16 signed words |
| DSP configuration | `0x9430` | flags and output controls below |
| DSP status | `0x8400` | 32 bytes, zero; no dropped frames scheduled here |
| Final samples | `0x8540` | 160 left int16, then 160 right int16 |
| Intermediate samples | `0x9492` | not read or written |

The newer region supplies the configurations; the other region receives the statuses and the planar final samples. The
counters are the program's alone: it writes the older region, then raises that region's counter past the other's (region
0 stays even, region 1 odd). A frame that comes before that finds the counters as they were, reads the same region again
(its flags are cleared, so the sources just play on) and leaves the half-written one alone. The mixer must not count for
the program: when it did, it read the region a late program was still writing and cleared flags whose fields came after.
Comparison handles u16 wrap provided the counters differ by less than 32768. Dirty flags are acknowledged in the input
region; the caller must publish each update only once. Unchanged fields persist in the mixer across regions. The
returned interleaved samples and the shared planar output contain the same values.

## Source configuration

Offsets below are bytes within one source, independent of host alignment or packing.

| Offset | Field | Dirty bit |
|---|---|---|
| 0 | u32 dirty flags | |
| 4 | 12 float gains: three mixes, four channels each | 25, 26, 27 (one per mix) |
| 52 | float rate; input samples per output sample | 18 |
| 56 | interpolation: 0 polyphase, 1 linear, 2 none | 17 |
| 74 | u16 bitmap selecting updated queue slots | 19 |
| 76 | four 20-byte queued buffers | 19 |
| 160 | u16 enabled | 16 |
| 162 | u16 synchronization count, echoed to status | 28 |
| 164 | u32 initial play position in sample frames | 21 |
| 172 | u32 embedded buffer physical address | 30 |
| 176 | u32 embedded buffer sample count | 30 |
| 180 | u16 format: channel bits 0–1, codec bits 2–3 | 0 or 30 |
| 182 | embedded ADPCM context, six bytes | 30 |
| 188 | u16 embedded context valid (bit 0), loop (bit 1) | 30; bit 20 updates looping alone |
| 190 | u16 embedded buffer id | 30 |

The names are `ctr::dsp::Dirty`. Spyro's Adventure's sound library sends, at start, enable (`0x00010000`) to every
source, then interpolation, rate, filters and the three gains (`0x0E460000`); a streamed source then gets
`0x5E670000` (enable, interpolation, rate, position, filters, gains, sync, embedded buffer, and its format with it,
without bit 0) and a sound effect `0x50290000`, then the queue alone (`0x00080000`). Bits 16–19, 21, 25–28 and 30 are
seen so; bits 0, 2, 20 and 29 are the remaining assignments of the same layout, not seen yet. Giants, Swap Force and
Trap Team start a sound with `0xD7029001x`: bit 4, taken as "drop what the last sound left queued", comes with the new
first buffer and queue.

Dirty bit 2 copies the source's coefficient table; bit 29 resets the cursor, queue, histories and fractional phase.
Format and coefficients are applied before a reset, embedded buffer and queue update; enable is applied last.
A disabled source retains its position. Replacing its embedded buffer alone does not enable it. A new queue slot
can restart an enabled source after an underrun. A seek rebuilds ADPCM history from the buffer's initial context;
PCM seeks directly. Rates are limited to 0–32, gains to ±16 and master volume to 0–16. Nonfinite floats become zero.

An address is a multiple of 4; its low bits are flags. Racing sets bit 0 on every ADPCM buffer and on no PCM one: read
as part of the address, it shifted each block by a byte, and the movies and voices were loud noise.

A queue entry holds address at +0, sample count at +4, ADPCM context at +8, context-valid byte at +14, loop byte at
+15, id at +16. The context is predictor/scale at +0, padding at +1, signed histories at +2 and +4. The embedded
buffer starts first, then pending queue slots in circular order from slot 0. Consuming a slot clears its internal
pending state; only its bitmap bit republishes it. Looping repeats the current buffer before considering the queue.
Invalid, empty, unsupported or unmapped buffers contribute silence and cannot become active.

Channel value 2 means stereo; 0, 1 and 3 mean mono. Codec 0 is signed PCM8 scaled by 256, 1 is PCM16, 2 is DSP-ADPCM.
PCM stereo samples are interleaved. ADPCM uses eight-byte blocks containing a predictor/scale header and 14 signed
nibbles, high nibble first; stereo alternates left and right blocks. For each channel, the signed nibble times the
scale plus the two coefficient-weighted histories is rounded in signed Q11 and saturated to int16. The context's
predictor/scale overrides the first block header when valid. Subsequent block headers supply it normally. Histories
persist across buffers unless the next buffer supplies a valid context; a loop with valid context restores it.

Interpolation none holds the current sample. Linear interpolates toward the next input frame, including across
queue and loop boundaries; polyphase currently uses the same linear path. Looking ahead does not advance source
status or histories. There is no extra firmware preprocessing delay.

## Mixing and output

Only the main mix reaches the output: its front and back left gains are added for the left input, front and back
right for the right input. Mono inputs feed both sides. The two auxiliary mixes feed effects that are not done.
Accumulation uses floating point and saturates to signed int16 after the master gain.

The DSP configuration starts with a little-endian dirty mask (`0xBF03BFC0` or `0xBF01BFC0` once, then `0x10000000`
at each check of the headphones). Bit 16 covers the master volume (float at +4), 1 by default. Every other bit leaves
it alone: the program writes only the fields it flags, in whichever region is its turn, so the volume of the region the
first configuration did not go to stays 0 for good. Read on any flag, it silenced the whole mix from one headphone check
to a later one: the silent music. The output is always stereo.

The 12-byte source status contains enabled at +0, a buffer-change byte at +1, sync count at +2, middle-endian sample
position at +4, the id of the buffer playing at +8 and that of the last buffer played at +10. At a transition it reports
the newly started buffer. When the last buffer ends with none queued, enabled is 0, the change byte 1, the id at +8 is 0
and the last one's is at +10: a library waits for that 0 to give the last buffers back. Left at the last id, they were
never freed. Multiple transitions inside one frame report only the last one. Looping does not signal a new buffer.

A status is written once for each configuration the program publishes; what changes meanwhile comes with the next one. A
late program may still be reading the last: rewritten under it, the left and the right source of a stereo sound told of
different buffers. SuperChargers Racing looks at the left one alone to use a buffer of both again, so it queued one the
right source still had: its list of buffers became a loop, or shorter than its count.

## References and limits

The public [DSP Memory Region](https://www.3dbrew.org/wiki/DSP_Memory_Region) description supplies the source,
queue, context and status offsets, planar output and frame parity;
[DSP Services](https://www.3dbrew.org/wiki/DSP_Services) describes the service boundary;
[BCSTM's DSP ADPCM context](https://www.3dbrew.org/wiki/BCSTM#DSP_ADPCM_Info) describes the predictor and histories.
These descriptions leave the dirty bit assignments, DSP output control layout and 32-bit word order incomplete:
the bits and word orders above were read from what Spyro's Adventure writes. No firmware or program data is needed
by the tests.

The games play their sounds with FMOD: each effect and voice is a source, a music stream two of them (left and right),
each looping one DSP-ADPCM ring of 33600 samples that FMOD's stream thread refills from the file half a second at a
time; FMOD's software mix goes to one more source, a stereo PCM16 ring of 4096 frames, silent in these games. The movie
player queues its own buffers on another source. Racing uses Wwise instead: its
music, movies and voices are pairs of mono sources, left and right, fed 896 samples at a time (PCM16 for the title's
music, DSP-ADPCM for the rest). Its title has music.

Measured 2026-12-29 (`SDL_AUDIO_DRIVER=disk`), the share of exactly silent samples while music plays, before and after
the master volume and counter fixes: Giants 50–57 % and about 1 %, Swap Force 54–66 % and 2–3 %, Trap Team 48–53 % and
0–4 %. Swap Force ran dry 79 times in 12 s before the sound thread caught up its late frames, 3 times in 38 s after.

Delay, reverb, simple and biquad filters, compressor, fade, surround processing, auxiliary return buffers and the
polyphase filter bank are not implemented. Intermediate buffers and debug structures are untouched. No validation
against hardware.
