// Zip archives made in memory, for the tests: stored or deflated entries, and the damage a reader must refuse.
#pragma once

#include <cstdint>
#include <miniz.h>
#include <string>
#include <vector>

inline void Put16(std::string& out, uint32_t v)
{
    out += char(v & 255);
    out += char(v >> 8 & 255);
}
inline void Put32(std::string& out, uint32_t v)
{
    Put16(out, v & 0xFFFF);
    Put16(out, v >> 16);
}

struct Item
{
    std::string name, data;
    bool deflate = false;
    bool badCrc = false;
    uint32_t madeBy = 0, attributes = 0;
};

inline std::string MakeZip(const std::vector<Item>& items)
{
    std::string body, directory;
    for (const Item& item : items)
    {
        std::string packed = item.data;
        if (item.deflate)
        {
            size_t size = 0;
            void* heap = tdefl_compress_mem_to_heap(item.data.data(), item.data.size(), &size, 128);
            packed.assign(static_cast<char*>(heap), size);
            mz_free(heap);
        }
        uint32_t crc = uint32_t(
            mz_crc32(mz_crc32(0, nullptr, 0), reinterpret_cast<const uint8_t*>(item.data.data()), item.data.size()));
        if (item.badCrc)
            crc ^= 1;
        uint32_t method = item.deflate ? 8 : 0, offset = uint32_t(body.size());
        Put32(body, 0x04034b50);
        Put16(body, 20);
        Put16(body, 0);
        Put16(body, method);
        Put32(body, 0);
        Put32(body, crc);
        Put32(body, uint32_t(packed.size()));
        Put32(body, uint32_t(item.data.size()));
        Put16(body, uint32_t(item.name.size()));
        Put16(body, 0);
        body += item.name + packed;
        Put32(directory, 0x02014b50);
        Put16(directory, 20 | item.madeBy << 8);
        Put16(directory, 20);
        Put16(directory, 0);
        Put16(directory, method);
        Put32(directory, 0);
        Put32(directory, crc);
        Put32(directory, uint32_t(packed.size()));
        Put32(directory, uint32_t(item.data.size()));
        Put16(directory, uint32_t(item.name.size()));
        Put16(directory, 0);
        Put16(directory, 0);
        Put16(directory, 0);
        Put16(directory, 0);
        Put32(directory, item.attributes);
        Put32(directory, offset);
        directory += item.name;
    }
    std::string end;
    Put32(end, 0x06054b50);
    Put16(end, 0);
    Put16(end, 0);
    Put16(end, uint32_t(items.size()));
    Put16(end, uint32_t(items.size()));
    Put32(end, uint32_t(directory.size()));
    Put32(end, uint32_t(body.size()));
    Put16(end, 0);
    return body + directory + end;
}
