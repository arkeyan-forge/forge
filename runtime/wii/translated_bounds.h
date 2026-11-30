#pragma once

// Public runtime headers carry policies only. The player's translation supplies these accessors through the Wii
// forced include; no bounds or layout record are compiled into the kit's runtime objects.
#include <cstdint>

#ifndef PPC_IMAGE_BASE
namespace wii::translation
{
    uint64_t ImageBase();
    uint64_t ImageSize();
    uint64_t CodeBase();
    uint64_t CodeSize();
}

#define PPC_IMAGE_BASE (::wii::translation::ImageBase())
#define PPC_IMAGE_SIZE (::wii::translation::ImageSize())
#define PPC_CODE_BASE (::wii::translation::CodeBase())
#define PPC_CODE_SIZE (::wii::translation::CodeSize())
#endif
