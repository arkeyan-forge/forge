# The 3DS game's files

> **Purpose:** how does the forge read a 3DS game from the player's decrypted files, and what does it refuse? · **Status:** current (2026-12-24) · **Tags:** none

Code: [`disc/ctr.{h,cpp}`](https://github.com/arkeyan-forge/common/blob/main/disc/ctr.cpp). Test: `ArkeyanCtrTest`. Written from the formats' public
descriptions (3dbrew) and checked on the five games' decrypted Europe cartridge dumps: `.code` and the extended header
come out byte for byte as an independent extraction gave them, and the RomFS file counts match.

## What it takes
| File | Holds | The game is |
|---|---|---|
| `.3ds`, `.cci` (NCSD) | a cartridge: up to 8 partitions | partition 0 |
| `.cia` | an installable title: certificates, ticket, title metadata, contents | content 0 |
| `.cxi`, `.app` (NCCH) | one program content | the file |

**Decrypted only.** The forge holds no console key. An NCCH without the NoCrypto flag (byte 7 of the flags, bit 2), or
a CIA whose title metadata marks content 0 encrypted (its type's bit 0), is refused with a message that starts with
`encrypted`. Trap Team's CIA is encrypted at both levels; the five cartridge dumps decrypted by the usual tools have
NoCrypto set.

## Layouts (little-endian unless said)
- **NCSD**: `NCSD` at 0x100; the partition table at 0x120 (8 times offset and size, 4 bytes each, in media units); the
  media unit is 0x200 shifted left by the partition flags' byte 6 (0x188 + 6).
- **CIA**: the header (0x2020 bytes): certificate chain size at 0x08, ticket at 0x0C, title metadata at 0x10. Each
  section starts on a 64-byte boundary, the contents after the metadata. The metadata (big-endian) starts with its
  signature type, which gives its header's place (0x140 for RSA-2048, 0x240 for RSA-4096, 0x80 for ECDSA); the content
  count is at header + 0x9E, the content records (0x30 bytes: id, index, type, size, hash) after the header's 0xC4 bytes
  and 64 content info records of 0x24.
- **NCCH**: `NCCH` at 0x100; program id at 0x118, product code at 0x150, extended header size at 0x180, flags at 0x188
  (byte 5 bit 1: a program; byte 6: its media unit, 0x200 shifted left; byte 7 bit 2: NoCrypto); ExeFS offset and size
  at 0x1A0, RomFS at 0x1B0, in media units from the NCCH's start. The extended header follows the 0x200-byte header.
- **Extended header**: the title (8 bytes) at 0; byte 0x0D bit 0: `.code` is compressed; text, read-only data and data
  at 0x10, 0x20 and 0x30 (address, pages, bytes); stack size at 0x1C; BSS size at 0x3C; save data size at 0x1C0; the
  34 service names (8 bytes each) at 0x250; the 28 kernel descriptors at 0x370, the kernel release among them
  (`0xFC000000 | release`).
- **ExeFS**: 10 entries of 16 bytes (name, offset, size) from 0; the files from 0x200. `.code` is the program,
  `icon`, `banner` and `logo` the menu's.
- **`.code`'s compression**: a backward LZ. The last 8 bytes give the compressed part's size, counted from the end
  (low 24 bits), the footer's size (high 8 bits) and what decompression adds. Below the footer the stream is read
  backwards: a flag byte, then 8 tokens, the highest bit first; a set bit is a 2-byte copy (high byte first: length
  in the top 4 bits plus 3, distance in the low 12 plus 3, from above), a clear bit a literal. The output is written
  backwards from the larger buffer's end; what lies below the compressed part is stored as is. Decompressed, `.code`
  holds text, read-only data and data, each from a page boundary.
- **RomFS**: the IVFC hash tree (`IVFC`, 0x10000, the master hash's size at 8; level 3's size at 0x44 and block size,
  as a power of two, at 0x4C). Level 3, the file system, starts after the 0x60-byte header and the master hash, on its
  block size. Its 0x28-byte header gives the directory table, the file table and the file data. A directory entry:
  parent, next sibling, first child, first file, hash link, name size, name (UTF-16, 4-byte padded); a file entry:
  parent, next sibling, data offset and size (8 bytes each), hash link, name size, name. `0xFFFFFFFF` is none.

## Checks
Every offset and size is checked against the file before use. RomFS names that could leave their folder (`/`, `\`,
`:`, `.`, `..`, a NUL, broken UTF-16) and links that loop end the read as damaged. The test changes one byte at a time
across the headers and tables, and cuts the file short at 62 lengths: each is refused or read within bounds.

## Measures (2026-12-24, decrypted Europe cartridge dumps)
| Game | Product code | Kernel release | `.code` decompressed | RomFS files, folders |
|---|---|---|---|---|
| Spyro's Adventure | CTR-P-ASPP | 0x21D | 4,562,944 | 204, 6 |
| Giants | CTR-P-AG6P | 0x220 | 4,632,576 | 414, 6 |
| Swap Force | CTR-P-BSFP | 0x220 | 4,726,784 | 1,183, 9 |
| Trap Team | CTR-P-BS9P | 0x223 | 5,730,304 | 1,867, 11 |
| SuperChargers Racing | CTR-P-BL5P | 0x230 | 6,737,920 | 786, 3 |

Each opens in under 0.1 s. Folders do not count the root.

## Not done
Updates and DLC (their own CIAs), an installed title's folder, the electronic manual (content 1) and the hash checks
(the ExeFS's SHA-256 list, the IVFC tree).
