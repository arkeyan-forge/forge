#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rso_link
{
    struct ExportTable
    {
        uint32_t address;
        uint32_t count;
    };

    struct Result
    {
        std::vector<uint8_t> elf;
        std::string hashHeader;
        std::string error;
    };

    Result Link(std::span<const uint8_t> elf, std::span<const uint8_t> rso, uint32_t module, uint32_t bss,
        std::optional<ExportTable> exports = std::nullopt);
}
