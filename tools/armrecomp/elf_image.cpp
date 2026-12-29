#include "elf_image.h"
#include "thumb_decode.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace armrecomp
{
    namespace
    {
        constexpr uint32_t Page = 0x1000;
        constexpr uint32_t ShtSymtab = 2, ShtRela = 4, ShtRel = 9, ShtDynsym = 11, ShtInitArray = 14,
                           ShtArmExidx = 0x70000001;
        constexpr uint32_t ShfAlloc = 2, ShfExecute = 4;
        constexpr uint32_t PtLoad = 1, PtDynamic = 2, PfWrite = 2;
        constexpr uint32_t DtPltGot = 3;
        constexpr uint32_t RArmAbs32 = 2, RArmGlobDat = 21, RArmJumpSlot = 22, RArmRelative = 23;

        [[noreturn]] void Fail(const std::string& what) { throw std::runtime_error(what); }

        struct File
        {
            std::span<const uint8_t> bytes;

            template <typename T>
            T Read(uint64_t at) const
            {
                if (at + sizeof(T) > bytes.size())
                    Fail("the library is cut short");
                T value;
                memcpy(&value, bytes.data() + at, sizeof(T));
                return value;
            }
            uint32_t U32(uint64_t at) const { return Read<uint32_t>(at); }
            uint16_t U16(uint64_t at) const { return Read<uint16_t>(at); }
            std::string Text(uint64_t at) const
            {
                std::string out;
                while (const char c = char(Read<uint8_t>(at++)))
                    out += c;
                return out;
            }
        };

        struct Section
        {
            uint32_t name, type, flags, address, offset, size, link, info, align, entry;
        };
    }

    namespace
    {
        // Whether the Thumb function decodes as ARMv6K Thumb (Thumb-1 and the BL/BLX pairs), which is translated.
        bool ThumbOne(const Image& image, uint32_t begin, uint32_t end)
        {
            auto half = [&](uint32_t at) { return uint16_t(image.Word(at & ~3u) >> (at & 2) * 8); };
            for (uint32_t at = begin; at + 2 <= end;)
            {
                if (const auto data = image.data.upper_bound(at);
                    data != image.data.begin() && std::prev(data)->second > at)
                {
                    at = std::prev(data)->second;
                    continue;
                }
                const ThumbInstruction instruction = DecodeThumb(half(at), at + 4 <= end ? half(at + 2) : 0, at);
                if (instruction.kind == ThumbInstruction::Invalid)
                    return false;
                at += instruction.size;
            }
            return true;
        }

        // Takes the other Thumb functions out of the code (Thumb-2): a call to them finds no function. What lies
        // between two of them stays, since it may be ARM code.
        void RemoveThumb(Image& image, const std::vector<Range>& thumb)
        {
            for (const Range& out : thumb)
            {
                std::vector<Range> left;
                for (const Range& range : image.code)
                {
                    if (range.begin < std::min(range.end, out.begin))
                        left.push_back({ range.begin, std::min(range.end, out.begin) });
                    if (std::max(range.begin, out.end) < range.end)
                        left.push_back({ std::max(range.begin, out.end), range.end });
                }
                image.code = std::move(left);
            }
            std::erase_if(image.functions, [&](const auto& function) { return !image.IsCode(function.first); });
            std::erase_if(image.pointers, [&](uint32_t pointer) { return !image.IsCode(pointer); });
        }
    }

    namespace
    {
        constexpr uint32_t ShtNobits = 8, ShfWrite = 1;
        constexpr uint32_t RArmNone = 0, RArmRel32 = 3, RArmCall = 28, RArmJump24 = 29, RArmV4bx = 40;

        struct Symbol
        {
            uint32_t name, value, size;
            uint8_t info, other;
            uint16_t section;
        };

        template <typename T>
        void Put(std::vector<uint8_t>& out, size_t at, const T& value)
        {
            if (out.size() < at + sizeof(T))
                out.resize(at + sizeof(T));
            memcpy(out.data() + at, &value, sizeof(T));
        }

        size_t Align(size_t value, uint32_t alignment)
        {
            return alignment > 1 ? (value + alignment - 1) / alignment * alignment : value;
        }

        // A relocatable object (an assembler's output) laid out as the shared library a linker would make of it, which
        // LoadElf then reads as any other: its sections in two segments (code and constants, then data), its symbols
        // where they landed, the global ones exported, its relocations applied, and each absolute word left to
        // R_ARM_RELATIVE. Only what Mono's ahead-of-time output holds: no undefined symbol, three relocation types.
        std::vector<uint8_t> LinkObject(const File& file)
        {
            std::vector<Section> sections(file.U16(48));
            for (size_t i = 0; i < sections.size(); i++)
                sections[i] = file.Read<Section>(file.U32(32) + i * uint64_t(sizeof(Section)));
            // Code first, then constants, then data, then zeroed data.
            auto rank = [](const Section& s) {
                return (s.flags & ShfExecute) != 0 ? 0 : (s.flags & ShfWrite) == 0 ? 1 : s.type != ShtNobits ? 2 : 3;
            };
            std::vector<uint32_t> placed;
            for (uint32_t i = 1; i < sections.size(); i++)
                if ((sections[i].flags & ShfAlloc) != 0)
                    placed.push_back(i);
            std::stable_sort(placed.begin(), placed.end(),
                [&](uint32_t a, uint32_t b) { return rank(sections[a]) < rank(sections[b]); });
            std::vector<uint32_t> address(sections.size()), index(sections.size());
            std::vector<uint8_t> out;
            size_t at = 0x100, readOnlyEnd = 0, fileEnd = 0;
            bool writable = false;
            for (size_t n = 0; n < placed.size(); n++)
            {
                Section& s = sections[placed[n]];
                if (!writable && rank(s) >= 2)
                {
                    readOnlyEnd = at;
                    at = Align(at, Page);
                    writable = true;
                }
                at = Align(at, s.align);
                address[placed[n]] = uint32_t(at);
                index[placed[n]] = uint32_t(n + 1);
                if (s.type != ShtNobits)
                {
                    if (uint64_t(s.offset) + s.size > file.bytes.size())
                        Fail("a section is cut short");
                    out.resize(std::max(out.size(), at + s.size));
                    std::copy_n(file.bytes.data() + s.offset, s.size, out.data() + at);
                    fileEnd = at + s.size;
                }
                at += s.size;
            }
            if (!writable)
                readOnlyEnd = fileEnd = at;
            const size_t end = at, dataStart = Align(readOnlyEnd, Page);

            // The symbols, where their sections landed.
            const Section* table = nullptr;
            for (const Section& s : sections)
                if (s.type == ShtSymtab)
                    table = &s;
            if (table == nullptr || table->link >= sections.size())
                Fail("the object has no symbols");
            std::vector<Symbol> symbols(table->size / sizeof(Symbol));
            std::vector<uint32_t> values(symbols.size());
            for (size_t i = 0; i < symbols.size(); i++)
            {
                Symbol& symbol = symbols[i] = file.Read<Symbol>(table->offset + i * uint64_t(sizeof(Symbol)));
                if (i == 0 || symbol.section == 0xFFF1)
                {
                    values[i] = symbol.value;
                    continue;
                }
                if (symbol.section == 0)
                    Fail("the object uses a symbol it does not define: " +
                         file.Text(uint64_t(sections[table->link].offset) + symbol.name));
                if (symbol.section >= sections.size() || index[symbol.section] == 0)
                {
                    symbol.section = 0xFFF1; // a symbol of a section that is not loaded (the debugging information)
                    continue;
                }
                values[i] = symbol.value = address[symbol.section] + symbol.value;
                symbol.section = uint16_t(index[symbol.section]);
            }

            std::vector<uint32_t> relative;
            for (const Section& s : sections)
            {
                if (s.type == ShtRela)
                    Fail("relocations with addends are not supported");
                if (s.type != ShtRel || s.info >= sections.size() || index[s.info] == 0)
                    continue;
                for (uint32_t r = 0; r + 8 <= s.size; r += 8)
                {
                    const uint32_t where = address[s.info] + file.U32(uint64_t(s.offset) + r);
                    const uint32_t info = file.U32(uint64_t(s.offset) + r + 4), type = info & 0xFF;
                    if ((info >> 8) >= symbols.size() || where + 4 > out.size())
                        Fail("a relocation outside the object");
                    const uint32_t target = values[info >> 8];
                    uint32_t word;
                    memcpy(&word, out.data() + where, 4);
                    if (type == RArmAbs32)
                    {
                        word += target;
                        relative.push_back(where);
                    }
                    else if (type == RArmRel32)
                        word += target - where;
                    else if (type == RArmCall || type == RArmJump24)
                    {
                        const int64_t offset = int64_t(int32_t(word << 8) >> 6) + int64_t(target) - where;
                        if ((target & 1) != 0 || offset < -(int64_t(1) << 25) || offset >= (int64_t(1) << 25))
                            Fail("a branch out of reach, or to Thumb code");
                        word = (word & 0xFF000000u) | ((uint32_t(offset) >> 2) & 0xFFFFFF);
                    }
                    else if (type != RArmNone && type != RArmV4bx)
                        Fail("unknown relocation type " + std::to_string(type) + " in the object");
                    memcpy(out.data() + where, &word, 4);
                }
            }

            // The tables after the loaded bytes: the symbols, their names, the exported ones, the relocations.
            const Section& names = sections[table->link];
            std::vector<Symbol> exported{ Symbol{} };
            for (size_t i = 1; i < symbols.size(); i++)
                if ((symbols[i].info >> 4) != 0 && symbols[i].section != 0xFFF1)
                    exported.push_back(symbols[i]);
            std::string sectionNames(1, '\0');
            auto name = [&](const std::string& text) {
                const auto offset = uint32_t(sectionNames.size());
                sectionNames += text + '\0';
                return offset;
            };
            std::vector<Section> headers{ Section{} };
            for (uint32_t i : placed)
            {
                Section s = sections[i];
                s.name = name(file.Text(uint64_t(sections[file.U16(50)].offset) + s.name));
                s.address = address[i];
                s.offset = s.type == ShtNobits ? uint32_t(fileEnd) : address[i];
                s.link = s.info = 0;
                headers.push_back(s);
            }
            const auto first = uint32_t(headers.size());
            size_t tail = Align(std::max(fileEnd, size_t(0x100)), 4);
            auto add = [&](const char* label, uint32_t type, const void* data, size_t size, uint32_t link,
                           uint32_t entry) {
                Put(out, tail, uint8_t(0));
                out.resize(tail + size);
                if (size != 0)
                    memcpy(out.data() + tail, data, size);
                headers.push_back({ name(label), type, 0, 0, uint32_t(tail), uint32_t(size), link, 0, 4, entry });
                tail = Align(tail + size, 4);
            };
            add(".symtab", ShtSymtab, symbols.data(), symbols.size() * sizeof(Symbol), first + 1, sizeof(Symbol));
            add(".strtab", 3, file.bytes.data() + names.offset, names.size, 0, 0);
            add(".dynsym", ShtDynsym, exported.data(), exported.size() * sizeof(Symbol), first + 1, sizeof(Symbol));
            std::vector<uint32_t> rel;
            for (uint32_t where : relative)
                rel.insert(rel.end(), { where, RArmRelative });
            add(".rel.dyn", ShtRel, rel.data(), rel.size() * 4, first + 2, 8);
            const uint32_t namesAt = name(".shstrtab");
            headers.push_back({ namesAt, 3, 0, 0, uint32_t(tail), 0, 0, 0, 1, 0 });
            headers.back().size = uint32_t(sectionNames.size());
            out.resize(tail + sectionNames.size());
            memcpy(out.data() + tail, sectionNames.data(), sectionNames.size());
            const size_t sectionsAt = Align(out.size(), 4);
            for (size_t i = 0; i < headers.size(); i++)
                Put(out, sectionsAt + i * sizeof(Section), headers[i]);

            // The header and the two segments.
            memcpy(out.data(), file.bytes.data(), 16);
            Put(out, 16, uint16_t(3));
            Put(out, 18, uint16_t(40));
            Put(out, 20, uint32_t(1));
            Put(out, 24, uint32_t(0));
            Put(out, 28, uint32_t(52));
            Put(out, 32, uint32_t(sectionsAt));
            Put(out, 36, file.U32(36));
            Put(out, 40, uint16_t(52));
            Put(out, 42, uint16_t(32));
            Put(out, 44, uint16_t(2));
            Put(out, 46, uint16_t(sizeof(Section)));
            Put(out, 48, uint16_t(headers.size()));
            Put(out, 50, uint16_t(headers.size() - 1));
            const uint32_t segments[2][8] = {
                { PtLoad, 0, 0, 0, uint32_t(readOnlyEnd), uint32_t(readOnlyEnd), 5, Page },
                { PtLoad, uint32_t(dataStart), uint32_t(dataStart), uint32_t(dataStart),
                    uint32_t(std::max(fileEnd, dataStart) - dataStart), uint32_t(std::max(end, dataStart) - dataStart),
                    6, Page },
            };
            Put(out, 52, segments);
            return out;
        }
    }

    bool Image::IsCode(uint32_t address) const
    {
        address &= ~1u; // a Thumb address, or a Thumb instruction's
        if (std::none_of(code.begin(), code.end(), [&](const Range& range) { return range.Holds(address); }))
            return false;
        const auto it = data.upper_bound(address);
        return it == data.begin() || std::prev(it)->second <= address;
    }

    bool Image::InsideSymbolOf(uint32_t address, uint32_t from) const
    {
        const auto it = sized.upper_bound(from);
        return it != sized.begin() && std::prev(it)->first < address && address < std::prev(it)->second &&
               from < std::prev(it)->second;
    }

    bool Image::Contains(uint32_t address, uint32_t size) const
    {
        return address >= base && uint64_t(address - base) + size <= bytes.size();
    }

    uint32_t Image::Word(uint32_t address) const
    {
        if (!Contains(address, 4))
            Fail("a read outside the image");
        uint32_t value;
        memcpy(&value, bytes.data() + (address - base), 4);
        return value;
    }

    const Import* Image::FindImport(uint32_t address) const
    {
        auto it = std::lower_bound(
            imports.begin(), imports.end(), address, [](const Import& i, uint32_t a) { return i.address < a; });
        return it != imports.end() && it->address == address ? &*it : nullptr;
    }

    uint32_t BaseAfter(const Image& image)
    {
        constexpr uint32_t Step = 0x10000;
        return (image.end + Step - 1) / Step * Step + Step;
    }

    Image LoadElf(std::span<const uint8_t> bytes, uint32_t base, std::span<const Image> before)
    {
        const File file{ bytes };
        if (bytes.size() < 52 || memcmp(bytes.data(),
                                     "\x7f"
                                     "ELF\x01\x01",
                                     6) != 0)
            Fail("not a 32-bit little-endian ELF file");
        if (file.U16(16) == 1 && file.U16(18) == 40)
        {
            const std::vector<uint8_t> linked = LinkObject(file);
            return LoadElf(linked, base, before);
        }
        if (file.U16(16) != 3 || file.U16(18) != 40)
            Fail("not an ARM shared library");
        if ((file.U32(36) & 0x400) != 0) // EF_ARM_ABI_FLOAT_HARD: s0-s15 would cross the calls
            Fail("a hard-float library is not supported");
        if (base % Page != 0)
            Fail("the base address is not page-aligned");

        Image image;
        image.base = base;

        // The segments.
        uint64_t size = 0;
        uint32_t dynamic = 0, dynamicSize = 0;
        bool writable = false;
        const uint32_t programs = file.U32(28);
        const uint32_t programCount = file.U16(44);
        for (uint32_t i = 0; i < programCount; i++)
        {
            const uint64_t at = programs + uint64_t(i) * 32;
            const uint32_t type = file.U32(at), address = file.U32(at + 8);
            if (type == PtDynamic)
            {
                dynamic = file.U32(at + 4);
                dynamicSize = file.U32(at + 16);
            }
            if (type != PtLoad)
                continue;
            size = std::max(size, uint64_t(address) + file.U32(at + 20));
            if (!writable && (file.U32(at + 24) & PfWrite) == 0)
                image.readOnlyEnd = base + address + file.U32(at + 16);
            else
                writable = true;
        }
        // Room below for the imported functions, above for the imported objects.
        if (size == 0 || base < 0x100000 || base + size > 0xF0000000u)
            Fail("the library does not fit at its address");
        image.bytes.resize(size_t(size));
        for (uint32_t i = 0; i < programCount; i++)
        {
            const uint64_t at = programs + uint64_t(i) * 32;
            if (file.U32(at) != PtLoad)
                continue;
            const uint64_t from = file.U32(at + 4);
            const uint32_t length = file.U32(at + 16);
            if (from + length > bytes.size() || uint64_t(file.U32(at + 8)) + length > size)
                Fail("a segment is cut short");
            std::copy_n(bytes.data() + from, length, image.bytes.data() + file.U32(at + 8));
        }
        for (uint32_t at = 0; at + 8 <= dynamicSize && file.U32(dynamic + at) != 0; at += 8)
            if (file.U32(dynamic + at) == DtPltGot)
                image.got = base + file.U32(dynamic + at + 4);

        // The sections.
        std::vector<Section> sections(file.U16(48));
        const uint32_t sectionsAt = file.U32(32);
        for (size_t i = 0; i < sections.size(); i++)
            sections[i] = file.Read<Section>(sectionsAt + i * uint64_t(sizeof(Section)));
        const uint32_t namesIndex = file.U16(50);
        if (namesIndex >= sections.size())
            Fail("no section names");
        const Section* symbols = nullptr;
        for (const Section& s : sections)
        {
            if ((s.flags & ShfExecute) != 0 && (s.flags & ShfAlloc) != 0)
            {
                const Range range{ base + s.address, base + s.address + s.size };
                if (!image.Contains(range.begin, s.size) || range.end > image.readOnlyEnd)
                    Fail("code outside the read-only segment");
                if (file.Text(uint64_t(sections[namesIndex].offset) + s.name) == ".plt")
                    image.plt = range;
                else
                    image.code.push_back(range);
                image.codeEnd = std::max(image.codeEnd, range.end);
            }
            if (s.type == ShtDynsym)
                symbols = &s;
        }
        if (image.code.empty() || symbols == nullptr || symbols->link >= sections.size())
            Fail("no code or no symbols");
        // The static symbols, when the library kept them: the assembler marks where data starts among the instructions
        // ("$d") and where instructions start again ("$a", "$t"). Tables a compiler put in the code stay out of it, but
        // not what a function's symbol spans: a compiler that writes its machine code as bytes has it marked as data.
        std::vector<uint32_t> starts;
        for (const Section& table : sections)
        {
            if (table.type != ShtSymtab || table.link >= sections.size())
                continue;
            struct Mark
            {
                uint32_t address, section;
                bool data;
                bool operator<(const Mark& other) const { return address < other.address; }
            };
            std::vector<Mark> marks;
            auto& sized = image.sized;
            std::map<uint32_t, uint32_t> named; // the other symbols in code: address -> its section's end
            std::vector<uint32_t> unsized; // functions without a size: up to the next symbol
            auto sectionEnd = [&](const Symbol& symbol) {
                return base + sections[symbol.section].address + sections[symbol.section].size;
            };
            for (uint32_t at = uint32_t(sizeof(Symbol)); at + sizeof(Symbol) <= table.size;
                at += uint32_t(sizeof(Symbol)))
            {
                const auto symbol = file.Read<Symbol>(uint64_t(table.offset) + at);
                if (symbol.section >= sections.size() || (sections[symbol.section].flags & ShfExecute) == 0)
                    continue;
                if ((symbol.info & 15) == 2 && symbol.size != 0)
                {
                    uint32_t& end = sized[base + (symbol.value & ~1u)];
                    end = std::max(end, base + (symbol.value & ~1u) + symbol.size);
                    if ((symbol.value & 1) == 0) // a start, even of a function nothing calls by name
                        starts.push_back(base + symbol.value);
                    named[base + (symbol.value & ~1u)] = sectionEnd(symbol);
                    continue;
                }
                const std::string name = file.Text(uint64_t(sections[table.link].offset) + symbol.name);
                if (name.size() >= 2 && name[0] == '$' && (name[1] == 'a' || name[1] == 'd' || name[1] == 't') &&
                    (name.size() == 2 || name[2] == '.'))
                    marks.push_back({ base + symbol.value, symbol.section, name[1] == 'd' });
                else
                {
                    named[base + (symbol.value & ~1u)] = sectionEnd(symbol);
                    if ((symbol.info & 15) == 2 && (symbol.value & 1) == 0)
                        unsized.push_back(base + symbol.value);
                }
            }
            // A function a compiler gave no size (a runtime's small stubs, written as bytes) spans up to the next
            // symbol, when it opens with an instruction that always runs: a label at a table's end ("plt_end") is
            // followed by data.
            for (const uint32_t start : unsized)
            {
                if (start < base || start - base + 4 > image.bytes.size() || (image.Word(start) >> 28) != 14)
                    continue;
                const auto next = named.upper_bound(start);
                const uint32_t end = next != named.end() ? std::min(next->first, named[start]) : named[start];
                uint32_t& known = sized[start];
                known = std::max(known, end);
                starts.push_back(start);
            }
            std::stable_sort(marks.begin(), marks.end());
            for (size_t i = 0; i < marks.size(); i++)
            {
                if (!marks[i].data)
                    continue;
                const Section& s = sections[marks[i].section];
                uint32_t end = base + s.address + s.size;
                if (i + 1 < marks.size() && marks[i + 1].section == marks[i].section)
                    end = std::min(end, marks[i + 1].address);
                // What no sized function covers.
                uint32_t at = marks[i].address;
                auto it = sized.upper_bound(at);
                if (it != sized.begin() && std::prev(it)->second > at)
                    at = std::prev(it)->second;
                for (; at < end; it++)
                {
                    const uint32_t stop = it == sized.end() ? end : std::min(end, it->first);
                    if (at < stop)
                        image.data[at] = stop;
                    if (it == sized.end())
                        break;
                    at = std::max(at, it->second);
                }
            }
        }

        for (const uint32_t start : starts)
            if (image.IsCode(start))
                image.functions.emplace(start, "");

        // The symbols: the exported functions are starts, the undefined ones imports.
        const uint32_t names = sections[symbols->link].offset;
        const uint32_t symbolCount = symbols->size / uint32_t(sizeof(Symbol));
        std::vector<uint32_t> addresses(symbolCount);
        struct Wanted
        {
            uint32_t symbol;
            Import import;
        };
        std::vector<Wanted> wanted;
        std::vector<Range> thumb;
        for (uint32_t i = 1; i < symbolCount; i++)
        {
            const auto symbol = file.Read<Symbol>(symbols->offset + i * uint64_t(sizeof(Symbol)));
            const uint32_t type = symbol.info & 15, binding = symbol.info >> 4;
            if (symbol.section == 0)
            {
                const std::string name = file.Text(uint64_t(names) + symbol.name);
                for (const Image& library : before)
                    if (auto it = library.exports.find(name); it != library.exports.end())
                    {
                        addresses[i] = it->second;
                        if (library.functions.contains(it->second))
                            image.linked.emplace(it->second, name);
                        break;
                    }
                if (addresses[i] == 0 && binding != 2) // a weak one nothing has stays 0, which the code tests
                    wanted.push_back({ i, { name, 0, type != 2 } });
                continue;
            }
            addresses[i] = symbol.section == 0xFFF1 ? symbol.value : base + symbol.value;
            const std::string name = file.Text(uint64_t(names) + symbol.name);
            image.exports.emplace(name, addresses[i]);
            if (type != 2)
                continue;
            if ((symbol.value & 1) != 0 && symbol.size != 0 &&
                ThumbOne(image, addresses[i] & ~1u, (addresses[i] & ~1u) + symbol.size))
            {
                image.functions.emplace(addresses[i], name); // odd: the translator reads it as Thumb
                continue;
            }
            if ((symbol.value & 1) != 0)
            {
                const uint32_t begin = addresses[i] & ~3u;
                const uint64_t end = begin + (uint64_t(addresses[i] & 2) + symbol.size + 3) / 4 * 4;
                thumb.push_back({ begin, uint32_t(std::min<uint64_t>(end, UINT32_MAX)) });
                continue;
            }
            if (image.IsCode(addresses[i]))
                image.functions.emplace(addresses[i], name);
        }

        // The jump slots are functions whatever their symbol's type says.
        for (const Section& s : sections)
            for (uint32_t at = 0; s.type == ShtRel && at + 8 <= s.size; at += 8)
                if (const uint32_t info = file.U32(uint64_t(s.offset) + at + 4); (info & 0xFF) == RArmJumpSlot)
                    for (Wanted& w : wanted)
                        if (w.symbol == info >> 8)
                            w.import.data = false;
        for (Wanted& w : wanted)
            for (const Image& library : before)
                for (const Import& import : library.imports)
                    if (w.import.address == 0 && import.name == w.import.name && (w.import.data || !import.data))
                        w.import = import;
        const auto functionCount = uint32_t(std::count_if(
            wanted.begin(), wanted.end(), [](const Wanted& w) { return !w.import.data && w.import.address == 0; }));
        image.codeBase = base - (functionCount * 4 + Page - 1) / Page * Page;
        if (!before.empty() && image.codeBase < before.back().end)
            Fail("no room below the library for its imported functions");
        uint32_t nextFunction = image.codeBase;
        uint32_t nextObject = (base + uint32_t(size) + Page - 1) / Page * Page;
        for (Wanted& w : wanted)
        {
            if (w.import.address == 0)
            {
                w.import.address = w.import.data ? nextObject : nextFunction;
                (w.import.data ? nextObject : nextFunction) += w.import.data ? ImportedObjectSize : 4;
            }
            addresses[w.symbol] = w.import.address;
            image.imports.push_back(w.import);
        }
        image.end = nextObject;
        std::sort(image.imports.begin(), image.imports.end(),
            [](const Import& a, const Import& b) { return a.address < b.address; });

        // The relocations.
        for (const Section& s : sections)
        {
            if (s.type == ShtRela)
                Fail("relocations with addends are not supported");
            if (s.type != ShtRel)
                continue;
            for (uint32_t at = 0; at + 8 <= s.size; at += 8)
            {
                const uint32_t where = base + file.U32(uint64_t(s.offset) + at);
                const uint32_t info = file.U32(uint64_t(s.offset) + at + 4);
                const uint32_t type = info & 0xFF, symbol = info >> 8;
                if (symbol >= symbolCount)
                    Fail("a relocation names no symbol");
                uint32_t value = image.Word(where);
                if (type == RArmRelative)
                    value += base;
                else if (type == RArmAbs32)
                    value += addresses[symbol];
                else if (type == RArmGlobDat || type == RArmJumpSlot)
                    value = addresses[symbol];
                else
                    Fail("unknown relocation type " + std::to_string(type));
                memcpy(image.bytes.data() + (where - base), &value, 4);
                if (image.IsCode(value))
                    image.pointers.insert(value);
            }
        }

        // Once relocated: the static initializers, and the functions the unwind table lists.
        for (const Section& s : sections)
        {
            if (s.type == ShtInitArray)
                for (uint32_t at = 0; at + 4 <= s.size; at += 4)
                    if (const uint32_t function = image.Word(base + s.address + at); function + 1 > 1)
                        image.initializers.push_back(function);
            if (s.type == ShtArmExidx)
                for (uint32_t at = 0; at + 8 <= s.size; at += 8)
                {
                    const uint32_t entry = base + s.address + at;
                    const uint32_t function = entry + uint32_t(int32_t(image.Word(entry) << 1) >> 1);
                    if (!image.IsCode(function))
                        continue;
                    // The table does not say which state a function is in. An ARM one does not open with a conditional
                    // instruction; a Thumb one reads so, or has a "push" in the low half of its first word.
                    const uint32_t first = image.Word(function);
                    if (first >> 28 == 14 || (first >> 28 == 15 && (first & 0xFE00) != 0xB400))
                        image.functions.emplace(function, "");
                }
        }
        RemoveThumb(image, thumb);
        return image;
    }
}
