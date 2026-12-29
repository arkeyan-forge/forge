#include "ctr_image.h"
#include <cstring>
#include <map>
#include <string>
#include <stdexcept>

namespace armrecomp
{
    namespace
    {
        constexpr uint32_t Page = 0x1000;

        uint32_t Le32(std::span<const uint8_t> bytes, size_t at)
        {
            uint32_t value;
            memcpy(&value, bytes.data() + at, 4);
            return value;
        }
    }

    Image LoadCtr(std::span<const uint8_t> code, std::span<const uint8_t> extendedHeader)
    {
        if (extendedHeader.size() < 0x40)
            throw std::runtime_error("the extended header is cut short");
        struct Segment
        {
            uint32_t address, pages, size;
        } segments[3];
        for (int i = 0; i < 3; i++)
        {
            const size_t at = 0x10 + 0x10 * size_t(i); // text, read-only data, data
            segments[i] = { Le32(extendedHeader, at), Le32(extendedHeader, at + 4), Le32(extendedHeader, at + 8) };
        }
        const Segment &text = segments[0], &readOnly = segments[1], &data = segments[2];
        const uint32_t bss = Le32(extendedHeader, 0x3C);
        // In .code each segment starts on a page; in memory each follows the one before, BSS right after the data.
        uint64_t stored = 0;
        uint32_t address = text.address;
        for (const Segment& s : segments)
        {
            if (s.address != address || s.address % Page || uint64_t(s.size) > uint64_t(s.pages) * Page)
                throw std::runtime_error("the extended header's segments do not follow each other");
            address += s.pages * Page;
            stored += uint64_t(s.pages) * Page;
        }
        stored -= uint64_t(data.pages) * Page - data.size;
        if (code.size() < stored)
            throw std::runtime_error(".code is shorter than its segments");
        const uint64_t end = (uint64_t(data.address) + data.size + bss + Page - 1) / Page * Page;
        if (end > 0x10000000)
            throw std::runtime_error("the program is too large");

        Image image;
        image.base = text.address;
        image.bytes.assign(code.begin(), code.begin() + ptrdiff_t(stored));
        image.bytes.resize(end - image.base);
        image.readOnlyEnd = data.address;
        // The static constructors, which the ARM compiler's start-up code calls: a table at the text's end whose words
        // each hold a function's distance from the word itself (odd: a Thumb function), backwards.
        uint32_t codeEnd = text.address + text.size;
        std::map<uint32_t, std::string> constructors;
        for (uint32_t at = codeEnd - 4; codeEnd % 4 == 0 && text.size >= 4 && at >= text.address; at -= 4)
        {
            const uint32_t target = at + image.Word(at);
            if (target < text.address || target >= at || ((target & 1) == 0 && target % 4 != 0))
                break;
            constructors[target];
            codeEnd = at;
        }
        // A later compiler puts the table at the read-only data's end instead; four entries at least, so that the
        // last constants there are not taken for one.
        std::vector<uint32_t> late;
        for (uint32_t at = (readOnly.address + readOnly.size & ~3u) - 4; readOnly.size >= 4 && at >= readOnly.address;
            at -= 4)
        {
            const uint32_t target = at + image.Word(at);
            if (target < text.address || target >= codeEnd || ((target & 1) == 0 && target % 4 != 0))
                break;
            late.push_back(target);
        }
        if (late.size() >= 4)
            for (const uint32_t target : late)
                constructors[target];
        image.code = { { text.address, codeEnd } };
        image.codeBase = text.address;
        image.codeEnd = text.address + text.size;
        image.end = uint32_t(end);
        image.functions = std::move(constructors);
        image.functions[text.address] = "start";
        image.systemCalls = true;
        // got stays 0: a constant the code loads is then tried as an absolute address (FindPointers).
        for (uint32_t at = readOnly.address; at + 4 <= data.address + data.size; at += 4)
            if (const uint32_t word = image.Word(at); image.IsCode(word))
                image.guesses.insert(word);
        return image;
    }
}
