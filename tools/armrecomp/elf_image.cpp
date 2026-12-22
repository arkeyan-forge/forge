#include "elf_image.h"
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
        // Takes the Thumb functions out of the code: a call to them finds no function. What lies between two of them
        // stays, since it may be ARM code.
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

    bool Image::IsCode(uint32_t address) const
    {
        if ((address & 3) != 0 ||
            std::none_of(code.begin(), code.end(), [&](const Range& range) { return range.Holds(address); }))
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
        struct Symbol
        {
            uint32_t name, value, size;
            uint8_t info, other;
            uint16_t section;
        };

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
