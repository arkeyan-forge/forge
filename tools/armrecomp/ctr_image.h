#pragma once

// A Nintendo 3DS program as its process sees it: the decompressed ExeFS .code laid out at the addresses its extended
// header gives (docs/runtime/3ds/containers.md). No symbols and no relocations: the entry is the text's start, and the
// words of the read-only data and data that hold an address in the text are guessed starts (vtables, callbacks).
#include "elf_image.h"

namespace armrecomp
{
    // Throws std::runtime_error, with what is wrong, for a .code shorter than its segments or an extended header that
    // does not hold them.
    Image LoadCtr(std::span<const uint8_t> code, std::span<const uint8_t> extendedHeader);
}
