#include "rso_link.h"
#include <algorithm>
#include <array>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace rso_link
{
    namespace
    {
        using Bytes = std::span<const uint8_t>;
        using Header = std::array<uint32_t, 10>;

        [[noreturn]] void Fail(const std::string& message) { throw std::runtime_error(message); }

        std::string Hex(uint64_t value, bool upper = false, int width = 0)
        {
            std::ostringstream out;
            if (upper)
                out << std::uppercase;
            out << std::hex << std::setfill('0') << std::setw(width) << value;
            return out.str();
        }

        void CheckRange(Bytes bytes, uint64_t at, uint64_t size)
        {
            if (at > bytes.size() || size > bytes.size() - at)
                Fail("truncated ELF or RSO");
        }

        uint32_t Read(Bytes bytes, uint64_t at, size_t size = 4)
        {
            CheckRange(bytes, at, size);
            uint32_t value = 0;
            for (size_t i = 0; i < size; ++i)
                value = (value << 8) | bytes[size_t(at) + i];
            return value;
        }

        void Write(std::vector<uint8_t>& bytes, uint64_t at, uint32_t value, size_t size = 4)
        {
            CheckRange(bytes, at, size);
            for (size_t i = 0; i < size; ++i)
                bytes[size_t(at) + i] = uint8_t(value >> (8 * (size - i - 1)));
        }

        void Append(std::vector<uint8_t>& bytes, uint32_t value, size_t size = 4)
        {
            const size_t at = bytes.size();
            bytes.resize(at + size);
            Write(bytes, at, value, size);
        }

        std::string String(Bytes bytes, uint64_t at)
        {
            CheckRange(bytes, at, 0);
            const auto begin = bytes.begin() + size_t(at);
            const auto end = std::find(begin, bytes.end(), 0);
            if (end == bytes.end())
                Fail("unterminated ELF or RSO string");
            return { begin, end };
        }

        uint32_t Address(uint64_t value)
        {
            if (value > std::numeric_limits<uint32_t>::max())
                Fail("ELF or RSO address overflow");
            return uint32_t(value);
        }

        struct Elf
        {
            Bytes data;
            std::vector<Header> headers;
            std::map<std::string, uint32_t> symbols;

            explicit Elf(Bytes bytes) : data(bytes)
            {
                if (bytes.size() < 6 || Read(bytes, 0) != 0x7F454C46 || bytes[4] != 1 || bytes[5] != 2)
                    Fail("not a 32-bit big-endian ELF");
                const uint32_t shoff = Read(bytes, 0x20);
                const uint32_t count = Read(bytes, 0x30, 2);
                CheckRange(bytes, shoff, uint64_t(count) * 40);
                for (uint32_t i = 0; i < count; ++i)
                {
                    Header header{};
                    for (size_t j = 0; j < header.size(); ++j)
                        header[j] = Read(bytes, uint64_t(shoff) + 40 * i + 4 * j);
                    headers.push_back(header);
                }
                for (const auto& header : headers)
                {
                    if (header[1] != 2)
                        continue;
                    if (header[6] >= headers.size())
                        Fail("invalid ELF symbol string table");
                    const uint32_t names = headers[header[6]][4];
                    CheckRange(bytes, header[4], header[5]);
                    for (uint32_t i = 0; i < header[5] / 16; ++i)
                    {
                        const uint64_t at = uint64_t(header[4]) + 16 * i;
                        const uint32_t name = Read(bytes, at);
                        const uint32_t info = Read(bytes, at + 12, 1);
                        if (name && Read(bytes, at + 14, 2) && (info & 15) <= 2)
                            symbols.try_emplace(String(bytes, uint64_t(names) + name), Read(bytes, at + 4));
                    }
                }
            }

            uint64_t Offset(uint64_t address, size_t size) const
            {
                for (const auto& header : headers)
                {
                    if (header[1] == 1 && header[3] && header[3] <= address &&
                        address + size <= uint64_t(header[3]) + header[5] && address < uint64_t(header[3]) + header[5])
                        return uint64_t(header[4]) + address - header[3];
                }
                Fail("0x" + Hex(address) + " is in no section");
            }

            std::map<std::string, uint32_t> Exports(ExportTable table) const
            {
                std::map<std::string, uint32_t> exports;
                for (uint32_t i = 0; i < table.count; ++i)
                {
                    const uint64_t at = uint64_t(table.address) + 12ull * i;
                    const uint32_t name = Read(data, Offset(at + 4, 4));
                    exports[String(data, Offset(name, 1))] = Read(data, Offset(at + 8, 4));
                }
                return exports;
            }
        };

        struct Section
        {
            uint32_t offset;
            uint32_t size;
        };

        struct Relocation
        {
            uint32_t offset;
            uint32_t info;
            uint32_t addend;
        };

        struct Export
        {
            uint32_t value;
            uint32_t section;
        };

        struct Rso
        {
            Bytes data;
            std::vector<Section> sections;
            std::vector<Relocation> internal;
            std::vector<Relocation> external;
            std::vector<Export> exports;
            std::vector<std::string> imports;
            std::array<uint32_t, 3> entrySections;
            std::array<uint32_t, 3> entries;
            size_t code = 0;

            explicit Rso(Bytes bytes) : data(bytes)
            {
                CheckRange(bytes, 0, 0x58);
                const uint32_t count = Read(bytes, 8);
                const uint32_t info = Read(bytes, 12);
                CheckRange(bytes, info, uint64_t(count) * 8);
                bool hasCode = false;
                for (uint32_t i = 0; i < count; ++i)
                {
                    const Section section{ Read(bytes, uint64_t(info) + 8 * i),
                        Read(bytes, uint64_t(info) + 8 * i + 4) };
                    sections.push_back(section);
                    if (section.offset && section.size)
                    {
                        CheckRange(bytes, section.offset & ~1u, section.size);
                        if (!hasCode || section.size > sections[code].size)
                            code = i;
                        hasCode = true;
                    }
                }
                if (!hasCode)
                    Fail("RSO has no loaded section");
                for (size_t i = 0; i < entries.size(); ++i)
                {
                    entrySections[i] = Read(bytes, 0x20 + i, 1);
                    entries[i] = Read(bytes, 0x24 + 4 * i);
                    if (entrySections[i] >= sections.size())
                        Fail("invalid RSO entry section");
                }
                internal = Relocations(Read(bytes, 0x30), Read(bytes, 0x34));
                external = Relocations(Read(bytes, 0x38), Read(bytes, 0x3C));
                const uint32_t exportAt = Read(bytes, 0x40), exportSize = Read(bytes, 0x44);
                CheckRange(bytes, exportAt, exportSize);
                for (uint32_t i = 0; i < exportSize / 16; ++i)
                {
                    const uint64_t at = uint64_t(exportAt) + 16 * i;
                    String(bytes, uint64_t(Read(bytes, 0x48)) + Read(bytes, at));
                    const Export symbol{ Read(bytes, at + 4), Read(bytes, at + 8) };
                    if (symbol.section >= sections.size())
                        Fail("invalid RSO export section");
                    exports.push_back(symbol);
                }
                const uint32_t importAt = Read(bytes, 0x4C), importSize = Read(bytes, 0x50);
                CheckRange(bytes, importAt, importSize);
                for (uint32_t i = 0; i < importSize / 12; ++i)
                    imports.push_back(
                        String(bytes, uint64_t(Read(bytes, 0x54)) + Read(bytes, uint64_t(importAt) + 12 * i)));
            }

            std::vector<Relocation> Relocations(uint32_t at, uint32_t size) const
            {
                CheckRange(data, at, size);
                std::vector<Relocation> relocations;
                for (uint32_t i = 0; i < size / 12; ++i)
                {
                    const uint64_t offset = uint64_t(at) + 12 * i;
                    relocations.push_back({ Read(data, offset), Read(data, offset + 4), Read(data, offset + 8) });
                }
                return relocations;
            }
        };

        void Apply(std::vector<uint8_t>& image, uint32_t kind, uint32_t place, uint32_t at, uint64_t value)
        {
            const uint32_t word = uint64_t(place) + 4 <= image.size() ? Read(image, place) : 0;
            switch (kind)
            {
            case 0:
            case 109: break;
            case 1: Write(image, place, uint32_t(value)); break;
            case 2: Write(image, place, (word & 0xFC000003) | (uint32_t(value) & 0x03FFFFFC)); break;
            case 3:
            case 4: Write(image, place, uint32_t(value) & 0xFFFF, 2); break;
            case 5: Write(image, place, uint32_t(value >> 16) & 0xFFFF, 2); break;
            case 6: Write(image, place, uint32_t((value >> 16) + ((value >> 15) & 1)) & 0xFFFF, 2); break;
            case 7: Write(image, place, (word & 0xFFFF0003) | (uint32_t(value) & 0xFFFC)); break;
            case 10:
            case 11:
            {
                const int64_t distance = int64_t(value) - at;
                const int64_t limit = int64_t(1) << (kind == 10 ? 25 : 15);
                if (distance < -limit || distance >= limit)
                    Fail("a branch at 0x" + Hex(at) + " to 0x" + Hex(value) + " is out of reach");
                const uint32_t mask = kind == 10 ? 0x03FFFFFC : 0xFFFC;
                Write(image, place, (word & ~mask) | (uint32_t(distance) & mask));
                break;
            }
            default: Fail("relocation type " + std::to_string(kind) + " at 0x" + Hex(at) + " not known");
            }
        }

        class Functions
        {
        public:
            Functions(const Rso& rso, Bytes image, const std::vector<uint32_t>& bases, uint32_t module)
                : m_image(image),
                  m_module(module),
                  m_start(bases[rso.code]),
                  m_end(Address(uint64_t(m_start) + rso.sections[rso.code].size))
            {
                for (size_t i = 0; i < rso.entries.size(); ++i)
                    m_starts.insert(Address(uint64_t(bases[rso.entrySections[i]]) + rso.entries[i]));
                for (const auto& symbol : rso.exports)
                    m_starts.insert(Address(uint64_t(bases[symbol.section]) + symbol.value));
                std::vector<std::pair<uint32_t, int64_t>> branches;
                for (uint64_t address = m_start; address < m_end; address += 4)
                {
                    const uint32_t word = Word(address);
                    if (word >> 26 == 18 && (word & 3) == 1)
                    {
                        const int64_t target = int64_t(address) + Displacement(word, 0x03FFFFFC, 0x02000000);
                        if (InCode(target))
                            m_starts.insert(uint32_t(target));
                    }
                    if (word >> 26 == 18 && (word & 3) == 0)
                        branches.emplace_back(
                            uint32_t(address), int64_t(address) + Displacement(word, 0x03FFFFFC, 0x02000000));
                    else if (word >> 26 == 16 && (word & 3) == 0)
                        branches.emplace_back(uint32_t(address), int64_t(address) + Displacement(word, 0xFFFC, 0x8000));
                }
                std::map<uint32_t, std::pair<uint32_t, uint32_t>> held;
                std::set<std::pair<uint32_t, uint32_t>> tables;
                for (const auto& relocation : rso.internal)
                {
                    const uint32_t kind = relocation.info & 0xFF;
                    const uint64_t value = uint64_t(bases[relocation.info >> 8]) + relocation.addend;
                    if ((kind == 1 || kind == 4) && InCode(int64_t(value)))
                        held[Address(uint64_t(module) + relocation.offset)] = { kind, uint32_t(value) };
                    if (kind == 4 && !InCode(int64_t(value)))
                    {
                        const int64_t loaded = int64_t(module) + relocation.offset - 2;
                        const uint32_t count = InCode(loaded) ? JumpTableLoad(uint32_t(loaded)) : 0;
                        if (count)
                            tables.emplace(Address(value), count);
                    }
                }
                std::set<uint32_t> labels;
                for (const auto& [table, count] : tables)
                {
                    for (uint64_t at = table; at < uint64_t(table) + 4ull * count; at += 4)
                    {
                        const auto found = at <= UINT32_MAX ? held.find(uint32_t(at)) : held.end();
                        if (found != held.end() && found->second.first == 1)
                            labels.insert(found->second.second);
                    }
                }
                for (const auto& [at, entry] : held)
                {
                    if (!labels.contains(entry.second))
                        m_starts.insert(entry.second);
                }
                while (true)
                {
                    const std::vector<uint32_t> ordered(m_starts.begin(), m_starts.end());
                    std::set<uint32_t> found;
                    for (const auto& [source, target] : branches)
                    {
                        if (InCode(target) && !m_starts.contains(uint32_t(target)) &&
                            std::upper_bound(ordered.begin(), ordered.end(), source) !=
                                std::upper_bound(ordered.begin(), ordered.end(), target) &&
                            Ends(Word(uint64_t(target - 4))))
                            found.insert(uint32_t(target));
                    }
                    if (found.empty())
                        break;
                    m_starts.insert(found.begin(), found.end());
                }
            }

            const std::set<uint32_t>& Starts() const { return m_starts; }
            uint32_t End() const { return m_end; }

        private:
            static int64_t Displacement(uint32_t word, uint32_t mask, uint32_t sign)
            {
                return int64_t((word & mask) ^ sign) - sign;
            }
            bool InCode(int64_t address) const { return address >= m_start && address < m_end && address % 4 == 0; }
            uint32_t Word(uint64_t address) const
            {
                if (address < m_module)
                    Fail("code address precedes RSO");
                return Read(m_image, address - m_module);
            }
            static bool Ends(uint32_t word)
            {
                return word == 0 || word == 0x4E800020 || word == 0x4E800420 || (word >> 26 == 18 && (word & 3) == 0);
            }
            uint32_t JumpTableLoad(uint32_t address) const
            {
                const uint32_t instruction = Word(address);
                if (instruction >> 26 != 14)
                    return 0;
                const uint32_t table = (instruction >> 21) & 31;
                for (uint64_t at = uint64_t(address) + 4; at < std::min(uint64_t(address) + 4 * 24, uint64_t(m_end));
                    at += 4)
                {
                    const uint32_t word = Word(at);
                    if (word >> 26 == 31 && ((word >> 1) & 0x3FF) == 23 && ((word >> 16) & 31) == table)
                    {
                        const uint32_t loaded = (word >> 21) & 31;
                        if (Word(at + 4) != ((31u << 26) | (loaded << 21) | (9 << 16) | (467 << 1)) ||
                            Word(at + 8) != 0x4E800420)
                            return 0;
                        const int64_t limit = std::max(int64_t(address) - 4 * 24, int64_t(0));
                        for (int64_t back = int64_t(at) - 4; back >= limit; back -= 4)
                        {
                            const uint32_t compare = Word(uint64_t(back));
                            if (compare >> 26 == 10 && !((compare >> 21) & 1))
                                return (compare & 0xFFFF) + 1;
                        }
                        return 0;
                    }
                    if (word == 0x4E800020)
                        return 0;
                }
                return 0;
            }

            Bytes m_image;
            uint32_t m_module;
            uint32_t m_start;
            uint32_t m_end;
            std::set<uint32_t> m_starts;
        };

        Result Combine(
            const Elf& elf, const Rso& rso, Bytes image, const std::vector<uint32_t>& bases, const Functions& functions)
        {
            Result result;
            result.elf.assign(elf.data.begin(), elf.data.end());
            auto& out = result.elf;
            auto headers = elf.headers;
            uint32_t hash = 0x811C9DC5;
            uint64_t linkedSize = 0;
            for (size_t i = 0; i < rso.sections.size(); ++i)
            {
                const auto& section = rso.sections[i];
                if (!section.offset || !section.size)
                    continue;
                while (out.size() % 32)
                    out.push_back(0);
                const uint32_t place = Address(out.size());
                const auto bytes = image.subspan(section.offset & ~1u, section.size);
                out.insert(out.end(), bytes.begin(), bytes.end());
                headers.push_back({ 0, 1, i == rso.code ? 6u : 3u, bases[i], place, section.size, 0, 0, 32, 0 });
                for (const uint8_t byte : bytes)
                    hash = (hash ^ byte) * 0x01000193u;
                linkedSize += bytes.size();
            }
            while (out.size() % 4)
                out.push_back(0);
            const uint32_t place = Address(out.size());
            out.resize(out.size() + 16);
            const auto& starts = functions.Starts();
            for (auto it = starts.begin(); it != starts.end(); ++it)
            {
                const auto next = std::next(it);
                const uint32_t end = next == starts.end() ? functions.End() : *next;
                if (end < *it)
                    Fail("RSO function extends past code section");
                Append(out, 0);
                Append(out, *it);
                Append(out, end - *it);
                Append(out, 0x12, 1);
                Append(out, 0, 1);
                Append(out, 1, 2);
            }
            headers.push_back({ 0, 2, 0, 0, place, Address(16ull * (starts.size() + 1)), 0, 1, 4, 16 });
            const uint32_t shoff = Address(out.size());
            for (const auto& header : headers)
                for (const uint32_t value : header)
                    Append(out, value);
            if (headers.size() > UINT16_MAX)
                Fail("too many ELF sections");
            Write(out, 0x20, shoff);
            Write(out, 0x30, uint32_t(headers.size()), 2);
            result.hashHeader =
                "// Generated by tools/rso_link.py: the module's linked sections, as the host checks them.\n"
                "#pragma once\n#define GAME_MODULE_LINK_HASH 0x" +
                Hex(hash, true, 8) + "u\n#define GAME_MODULE_LINK_SIZE 0x" + Hex(linkedSize, true) + "u\n";
            return result;
        }
    }

    Result Link(Bytes elfBytes, Bytes rsoBytes, uint32_t module, uint32_t bss, std::optional<ExportTable> exports)
    {
        try
        {
            const Elf elf(elfBytes);
            const Rso rso(rsoBytes);
            const auto symbols = exports ? elf.Exports(*exports) : elf.symbols;
            std::vector<uint8_t> image(rsoBytes.begin(), rsoBytes.end());
            std::vector<uint32_t> bases;
            bases.reserve(rso.sections.size());
            for (const auto& section : rso.sections)
                bases.push_back(section.offset ? Address(uint64_t(module) + (section.offset & ~1u))
                                : section.size ? bss
                                               : 0);
            for (const auto& relocation : rso.internal)
            {
                if (relocation.info >> 8 >= bases.size())
                    Fail("invalid RSO relocation section");
                Apply(image, relocation.info & 0xFF, relocation.offset, Address(uint64_t(module) + relocation.offset),
                    uint64_t(bases[relocation.info >> 8]) + relocation.addend);
            }
            const uint64_t unresolved = uint64_t(bases[rso.entrySections[2]]) + rso.entries[2];
            for (const auto& relocation : rso.external)
            {
                if (relocation.info >> 8 >= rso.imports.size())
                    Fail("invalid RSO import index");
                const auto symbol = symbols.find(rso.imports[relocation.info >> 8]);
                Apply(image, relocation.info & 0xFF, relocation.offset, Address(uint64_t(module) + relocation.offset),
                    (symbol == symbols.end() ? unresolved : symbol->second) + relocation.addend);
            }
            const Functions functions(rso, image, bases, module);
            return Combine(elf, rso, image, bases, functions);
        }
        catch (const std::exception& error)
        {
            return { {}, {}, error.what() };
        }
    }
}
