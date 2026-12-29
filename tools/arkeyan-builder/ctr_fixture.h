#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

inline std::string MakeCtrCode()
{
    std::string code(0x1000, '\0');
    code.replace(0, 4, "TEST");
    return code;
}

inline std::string MakeCtrDump(const char* product = "CTR-P-TEST", bool encrypted = false)
{
    std::vector<uint8_t> image(0x6000);
    auto put = [&](size_t at, uint32_t value) {
        for (size_t i = 0; i < 4; ++i)
            image[at + i] = uint8_t(value >> (8 * i));
    };
    auto text = [&](size_t at, const char* value) { memcpy(image.data() + at, value, strlen(value)); };
    text(0x100, "NCSD");
    put(0x120, 0x20);
    put(0x124, 16);
    const size_t n = 0x4000;
    text(n + 0x100, "NCCH");
    text(n + 0x150, product);
    put(n + 0x180, 0x400);
    image[n + 0x18D] = 2;
    image[n + 0x18F] = encrypted ? 0 : 4;
    put(n + 0x210, 0x100000);
    put(n + 0x214, 1);
    put(n + 0x218, 4);
    put(n + 0x1A0, 5);
    put(n + 0x1A4, 9);
    text(n + 0xA00, ".code");
    put(n + 0xA0C, 0x1000);
    text(n + 0xC00, "TEST");
    return { reinterpret_cast<const char*>(image.data()), image.size() };
}
