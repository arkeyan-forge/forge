# A Wii U title's .wua archive

> **Purpose:** how is a `.wua` laid out, and how does the port read one? · **Status:** current (2026-12-25) · **Tags:** [V]

A `.wua` is one file that holds decrypted titles, each in a folder named `<title ID>_v<version>` with its `code/`, `content/` and `meta/`. The game and
its update may be in one archive or in two. `runtime/disc/wua.h` reads it in place: nothing is unpacked on the disk. Every number is big-endian.

## Layout
All the files' bytes are joined in one stream, cut in blocks of 64 KiB. Each block is compressed alone with zstd, or stored as it is when zstd
does not make it smaller (its packed size is then 64 KiB). The stream is padded to a whole block.

The last 144 bytes of the file are the footer:

| Offset | Size | What |
|---|---|---|
| 0 | 6 × 16 | offset and size of each section: blocks, block records, names, tree, then two unused here |
| 96 | 32 | SHA-256 (not checked) |
| 128 | 8 | the file's whole size: an archive cut short is refused |
| 136 | 4 | version, `61BF3A01` |
| 140 | 4 | magic, `169F52D6` |

- **Block records**, 40 bytes for 16 blocks: where the first one starts (8 bytes), then each packed size less one (2 bytes each).
- **Names**: a length, then the text. The length is one byte, or two when its top bit is set (the second holds the bits from 7 up).
- **Tree**, 16 bytes per node, the root first; a folder's children follow each other, after it:

| Offset | A file | A folder |
|---|---|---|
| 0 | `80000000` + its name's offset | its name's offset (`7FFFFFFF` for the root) |
| 4 | offset in the stream, low 32 bits | its first child's node |
| 8 | size, low 32 bits | how many children |
| 12 | size, high 16 bits, then offset, high 16 bits | 0 |

## Reading
- `WuaArchive::Read` keeps the last 16 blocks unpacked. Any thread may call it; one reads at a time.
- Every offset and count is checked before use: `ArkeyanWiiuTitleTest` flips each byte of an archive's tables.
- `WiiUTitle` (`runtime/disc/wiiu_title.h`) takes an archive wherever it takes a folder, for the game, its update or both. A game's archive that also
  holds its update always plays with it.
- Arkeyan-Builder copies the executable and the shader archives it hands to other programs to `<work>/wua/`.
