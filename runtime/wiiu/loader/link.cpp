#include "wiiu/loader/link.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <unordered_map>

namespace wiiu::loader
{
    namespace
    {
        constexpr uint32_t Blr = 0x4E800020, Bctr = 0x4E800420;
        constexpr uint32_t PageSize = 0x1000;

        enum : uint8_t // the System V ABI's PowerPC relocations a linked RPX still holds
        {
            RelocNone = 0,
            RelocAddress32 = 1,
            RelocLow16 = 4,
            RelocHigh16 = 5,
            RelocHighAdjusted16 = 6,
            RelocBranch24 = 10,
            RelocBranch14 = 11,
            RelocSmallData = 109, // an offset from r2 or r13
        };

        std::string Hex(uint32_t value)
        {
            char text[16];
            snprintf(text, sizeof(text), "0x%X", value);
            return text;
        }

        uint32_t BranchTarget(uint32_t address, uint32_t word) // of a relative b or bc, 0 for anything else
        {
            if ((word & 2) != 0)
                return 0;
            if (word >> 26 == 18)
                return address + (uint32_t(int32_t((word & 0x03FFFFFC) << 6) >> 6));
            if (word >> 26 == 16)
                return address + uint32_t(int32_t(int16_t(word & 0xFFFC)));
            return 0;
        }

        // The code's functions by address: the symbols', a zero size reaching to the next, then what lies between them
        // (assembly helpers with plain labels, each a function of its own).
        std::map<uint32_t, uint32_t> Functions(const Rpx& rpx, const Image& image)
        {
            std::map<uint32_t, uint32_t> functions;
            for (const Segment& segment : image.segments)
            {
                if (!segment.code)
                    continue;
                const uint32_t end = segment.address + segment.size;
                std::map<uint32_t, uint32_t> found;
                std::vector<uint32_t> labels;
                for (const Symbol& symbol : rpx.symbols)
                {
                    if (symbol.section >= rpx.sections.size() || symbol.value < segment.address ||
                        symbol.value >= end || (rpx.sections[symbol.section].flags & FlagCode) == 0 ||
                        rpx.sections[symbol.section].type != SectionProgbits)
                        continue;
                    if (symbol.type == SymbolFunction)
                    {
                        uint32_t& size = found[symbol.value];
                        size = std::max(size, symbol.size);
                    }
                    else if (symbol.type != SymbolSection && symbol.type != SymbolFile)
                        labels.push_back(symbol.value);
                }
                std::sort(labels.begin(), labels.end());
                labels.erase(std::unique(labels.begin(), labels.end()), labels.end());
                uint32_t covered = segment.address;
                // Helpers that save or restore registers run into the next label: up to the first jump that ends one.
                auto ends = [&segment](uint32_t at) {
                    const uint32_t word = Read32(segment.data.data() + (at - segment.address));
                    return word == Blr || word == Bctr || (word & 0xFC000001) == 0x48000000;
                };
                auto fill = [&](uint32_t from, uint32_t to) {
                    while (from < to)
                    {
                        const auto next = std::upper_bound(labels.begin(), labels.end(), from);
                        const uint32_t until = next != labels.end() ? std::min(*next, to) : to;
                        uint32_t last = until;
                        while (last < to && !ends(last - 4))
                            last += 4;
                        functions[from] = last - from;
                        from = until;
                    }
                };
                for (auto it = found.begin(); it != found.end(); ++it)
                {
                    const uint32_t next = std::next(it) != found.end() ? std::next(it)->first : end;
                    fill(covered, it->first);
                    const uint32_t size = it->second != 0 ? it->second : next - it->first;
                    functions[it->first] = size;
                    covered = std::max(covered, it->first + size);
                }
                fill(covered, end);
            }
            return functions;
        }

        // The entries in the middle of a function that another one branches to: functions too, to the end of theirs.
        void AddInnerEntries(const Segment& segment, std::map<uint32_t, uint32_t>& functions)
        {
            std::map<uint32_t, uint32_t> added;
            for (const auto& [start, size] : functions)
            {
                if (start < segment.address || start >= segment.address + segment.size)
                    continue;
                for (uint32_t at = start; at < start + size; at += 4)
                {
                    const uint32_t word = Read32(segment.data.data() + (at - segment.address));
                    const uint32_t target = BranchTarget(at, word);
                    if (target < segment.address || target >= segment.address + segment.size ||
                        ((word & 1) == 0 && target >= start && target < start + size))
                        continue;
                    const auto owner = std::prev(functions.upper_bound(target));
                    if (owner->first != target && target < owner->first + owner->second)
                        added[target] = owner->first + owner->second - target;
                }
            }
            functions.insert(added.begin(), added.end());
        }

        struct Switch
        {
            uint32_t at, table;
            std::vector<uint32_t> labels;
        };

        // The compiler's switch: `ctr = table + 4 * case; bctr` with the table right after it, made of branches (the
        // last case may be its code instead). The table's address is the only one relocated into a function's middle.
        std::vector<Switch> Switches(
            const Rpx& rpx, const Segment& segment, const std::map<uint32_t, uint32_t>& functions)
        {
            std::map<uint32_t, bool> tables;
            for (const Relocation& relocation : rpx.relocations)
                if (relocation.type == RelocLow16)
                {
                    const uint32_t target = rpx.symbols[relocation.symbol].value + uint32_t(relocation.addend);
                    if (target > segment.address && target < segment.address + segment.size && (target & 3) == 0 &&
                        functions.count(target) == 0)
                        tables[target] = true;
                }
            auto word = [&segment](uint32_t at) { return Read32(segment.data.data() + (at - segment.address)); };
            std::vector<Switch> switches;
            for (const auto& [table, unused] : tables)
            {
                const auto owner = std::prev(functions.upper_bound(table));
                const uint32_t end = owner->first + owner->second;
                if (table >= end || word(table - 4) != Bctr)
                    continue;
                Switch found{ table - 4, table, {} };
                uint32_t at = table;
                for (; at < end && word(at) >> 26 == 18 && (word(at) & 3) == 0; at += 4)
                {
                    const uint32_t target = BranchTarget(at, word(at));
                    found.labels.push_back(target >= owner->first && target < end ? target : at);
                }
                if (at < end)
                    found.labels.push_back(at);
                switches.push_back(std::move(found));
            }
            return switches;
        }

        bool Identifier(std::string_view name)
        {
            return !name.empty() && !(name[0] >= '0' && name[0] <= '9') &&
                   std::all_of(name.begin(), name.end(), [](char c) {
                       return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
                   });
        }

        // hooks.txt: each name, and whether every version of the game must have it; then, for an executable that lost its
        // names, a `[<fingerprint>]` line and what it lacks, `<name> <address>` a line.
        struct Hooks
        {
            std::map<std::string, bool> names;
            std::map<std::string, uint32_t> addresses; // this executable's
        };
        Hooks ParseHooks(std::string_view text, uint64_t fingerprint)
        {
            Hooks hooks;
            bool common = true, ours = false;
            while (!text.empty())
            {
                const size_t end = text.find('\n');
                std::string_view line = text.substr(0, end);
                text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
                line = line.substr(0, line.find('#'));
                const size_t first = line.find_first_not_of(" \t\r"), last = line.find_last_not_of(" \t\r");
                if (first == std::string_view::npos)
                    continue;
                line = line.substr(first, last - first + 1);
                if (line.front() == '[')
                {
                    common = false;
                    ours = std::strtoull(std::string(line.substr(1)).c_str(), nullptr, 16) == fingerprint;
                    continue;
                }
                if (!common)
                {
                    const size_t space = line.find(' ');
                    if (ours && space != std::string_view::npos)
                        hooks.addresses[std::string(line.substr(0, space))] =
                            uint32_t(std::strtoul(std::string(line.substr(space + 1)).c_str(), nullptr, 16));
                    continue;
                }
                const bool needed = line.front() != '?';
                hooks.names[std::string(line.substr(needed ? 0 : 1))] |= needed;
            }
            return hooks;
        }

        // The ELF XenonRecomp reads: one executable section over the whole code window, and the functions' symbols.
        std::vector<uint8_t> MakeElf(const Image& image, const std::map<uint32_t, uint32_t>& functions)
        {
            constexpr char Names[] = "\0.text\0.symtab\0.shstrtab";
            constexpr uint32_t Header = 52 + 32, Sections = 4;
            const uint32_t codeAt = 0x100, symbolsAt = codeAt + CodeWindowSize,
                           symbolsSize = uint32_t(functions.size()) * 16, namesAt = symbolsAt + symbolsSize,
                           tableAt = (namesAt + uint32_t(sizeof(Names)) + 3) & ~3u;
            static_assert(Header <= 0x100);
            std::vector<uint8_t> elf(tableAt + Sections * 40);
            uint8_t* out = elf.data();
            const uint8_t ident[] = { 0x7F, 'E', 'L', 'F', 1, 2, 1 };
            std::copy(std::begin(ident), std::end(ident), out);
            Write16(out + 16, 2);
            Write16(out + 18, 20);
            Write32(out + 20, 1);
            Write32(out + 24, image.entry);
            Write32(out + 28, 52);
            Write32(out + 32, tableAt);
            Write16(out + 40, 52);
            Write16(out + 42, 32);
            Write16(out + 44, 1);
            Write16(out + 46, 40);
            Write16(out + 48, Sections);
            Write16(out + 50, 3);
            const uint32_t segment[] = { 1, codeAt, CodeWindow, CodeWindow, CodeWindowSize, CodeWindowSize, 5, 32 };
            for (uint32_t i = 0; i < 8; i++)
                Write32(out + 52 + i * 4, segment[i]);
            for (const Segment& part : image.segments)
                if (part.code)
                    std::copy(part.data.begin(), part.data.end(), out + codeAt + (part.address - CodeWindow));
            uint8_t* symbol = out + symbolsAt;
            for (const auto& [address, size] : functions)
            {
                Write32(symbol + 4, address);
                Write32(symbol + 8, size);
                symbol[12] = 0x12;
                Write16(symbol + 14, 1);
                symbol += 16;
            }
            std::copy(std::begin(Names), std::end(Names), out + namesAt);
            const uint32_t sections[Sections][10] = {
                {},
                { 1, SectionProgbits, FlagAllocated | FlagCode, CodeWindow, codeAt, CodeWindowSize, 0, 0, 32, 0 },
                { 7, SectionSymbols, 0, 0, symbolsAt, symbolsSize, 3, 0, 4, 16 },
                { 15, SectionStrings, 0, 0, namesAt, uint32_t(sizeof(Names)), 0, 0, 1, 0 },
            };
            for (uint32_t i = 0; i < Sections; i++)
                for (uint32_t j = 0; j < 10; j++)
                    Write32(out + tableAt + i * 40 + j * 4, sections[i][j]);
            return elf;
        }
    } // namespace

    bool Link(const Rpx& rpx, Image& out, std::string& error)
    {
        out = {};
        out.entry = rpx.entry;
        out.stackSize = rpx.stackSize;
        out.smallData = rpx.smallData;
        out.smallData2 = rpx.smallData2;
        out.fingerprint = rpx.fingerprint;
        for (const Section& section : rpx.sections)
        {
            if ((section.flags & FlagAllocated) == 0 || section.size == 0 ||
                (section.type != SectionProgbits && section.type != SectionZeroed))
                continue;
            const bool code = (section.flags & FlagCode) != 0;
            const uint64_t end = uint64_t(section.address) + section.size;
            if (code ? section.address < CodeWindow || end > Thunks : section.address < 0x10000000 || end > 0x20000000)
            {
                error = section.name + " at " + Hex(section.address) + " does not fit the console's memory map";
                return false;
            }
            out.segments.push_back({ section.address, section.size, section.data, code });
            if (!code)
                out.dataEnd = std::max(out.dataEnd, uint32_t(end));
        }

        // The imports the code or the data refers to, in an order the file's own cannot change.
        auto importOf = [&rpx](const Symbol& symbol) -> const Section* {
            if (symbol.section == 0 || symbol.section >= rpx.sections.size())
                return nullptr;
            const Section& section = rpx.sections[symbol.section];
            return section.type == SectionImports ? &section : nullptr;
        };
        std::map<std::tuple<bool, std::string, std::string>, uint32_t> imports; // data, library, name
        std::unordered_map<uint32_t, decltype(imports)::iterator> bySymbol;
        for (const Relocation& relocation : rpx.relocations)
        {
            const Symbol& symbol = rpx.symbols[relocation.symbol];
            const Section* section = importOf(symbol);
            if (section == nullptr || bySymbol.count(relocation.symbol) != 0)
                continue;
            const bool data = (section->flags & FlagCode) == 0;
            const size_t library = section->name.find('_');
            bySymbol[relocation.symbol] =
                imports
                    .try_emplace(
                        { data, library != std::string::npos ? section->name.substr(library + 1) : section->name,
                            std::string(rpx.Name(symbol)) },
                        0)
                    .first;
        }
        uint32_t thunk = Thunks, storage = (out.dataEnd + PageSize - 1) & ~(PageSize - 1);
        for (auto& [key, address] : imports)
        {
            const auto& [data, library, name] = key;
            address = data ? storage : thunk;
            (data ? storage : thunk) += data ? DataImportSize : 4;
            out.imports.push_back({ library, name, address, data });
        }
        out.spareThunks = thunk;
        if (thunk + SpareThunks * 4 > CodeWindow + CodeWindowSize)
        {
            error = "too many imports";
            return false;
        }
        Segment thunks{ Thunks, thunk - Thunks, std::vector<uint8_t>(thunk - Thunks), true };
        for (size_t at = 0; at < thunks.data.size(); at += 4)
            Write32(thunks.data.data() + at, Blr);
        if (thunks.size != 0)
            out.segments.push_back(std::move(thunks));
        if (storage > out.dataEnd)
        {
            out.segments.push_back({ out.dataEnd, storage - out.dataEnd, {}, false });
            out.dataEnd = storage;
        }

        for (const Relocation& relocation : rpx.relocations)
        {
            if (relocation.type == RelocNone)
                continue;
            const Symbol& symbol = rpx.symbols[relocation.symbol];
            const auto import = bySymbol.find(relocation.symbol);
            // An undefined weak symbol is 0: the code tests its address before using it, and its calls are left alone.
            const bool undefined = symbol.section == 0;
            const uint32_t base = import != bySymbol.end() ? import->second->second : undefined ? 0 : symbol.value;
            const uint32_t value = base + uint32_t(relocation.addend);
            const uint32_t width = relocation.type >= RelocLow16 && relocation.type <= RelocHighAdjusted16 ? 2 : 4;
            uint8_t* at = nullptr;
            for (Segment& segment : out.segments)
                if (segment.data.size() >= width && relocation.address >= segment.address &&
                    relocation.address - segment.address <= segment.size - width)
                    at = segment.data.data() + (relocation.address - segment.address);
            if (at == nullptr)
            {
                error = "a relocation at " + Hex(relocation.address) + ", outside the image";
                return false;
            }
            switch (relocation.type)
            {
            case RelocAddress32: Write32(at, value); break;
            case RelocLow16: Write16(at, uint16_t(value)); break;
            case RelocHigh16: Write16(at, uint16_t(value >> 16)); break;
            case RelocHighAdjusted16: Write16(at, uint16_t((value + 0x8000) >> 16)); break;
            case RelocBranch24:
            {
                const uint32_t distance = value - relocation.address;
                if (undefined) // the call the code skips becomes a nop: nothing to translate
                    Write32(at, 0x60000000);
                else if (distance + 0x02000000 >= 0x04000000)
                {
                    error = "a branch at " + Hex(relocation.address) + " cannot reach " + Hex(value);
                    return false;
                }
                else
                    Write32(at, (Read32(at) & 0xFC000003) | (distance & 0x03FFFFFC));
                break;
            }
            case RelocSmallData: // the image keeps its addresses, and so its offsets; a library's data is out of reach
                if (import == bySymbol.end())
                    break;
                error = "a small-data relocation of an import at " + Hex(relocation.address);
                return false;
            case RelocBranch14: Write32(at, (Read32(at) & 0xFFFF0003) | ((value - relocation.address) & 0xFFFC)); break;
            default:
                error = "a relocation of type " + std::to_string(relocation.type) + " at " + Hex(relocation.address);
                return false;
            }
        }
        return true;
    }

    std::vector<FunctionName> FunctionNames(const Rpx& rpx)
    {
        std::vector<FunctionName> names;
        for (const Symbol& symbol : rpx.symbols)
            if (symbol.type == SymbolFunction && symbol.section != 0 && symbol.section < rpx.sections.size() &&
                rpx.sections[symbol.section].type == SectionProgbits)
                names.push_back({ symbol.value, symbol.size, rpx.Name(symbol) });
        // The compiler's own labels ("..gh.f...") share their function's address: a real name first.
        std::sort(names.begin(), names.end(), [](const FunctionName& a, const FunctionName& b) {
            const bool labelA = a.name.substr(0, 2) == "..", labelB = b.name.substr(0, 2) == "..";
            return std::tie(a.address, labelA, a.name) < std::tie(b.address, labelB, b.name);
        });
        names.erase(std::unique(names.begin(), names.end(),
                        [](const FunctionName& a, const FunctionName& b) { return a.address == b.address; }),
            names.end());
        return names;
    }

    bool Translate(const Rpx& rpx, const Image& image, std::string_view hooks, Translation& out, std::string& error)
    {
        out = {};
        std::map<uint32_t, uint32_t> functions = Functions(rpx, image);
        std::vector<Switch> switches;
        for (const Segment& segment : image.segments)
        {
            if (!segment.code || segment.address == Thunks)
                continue;
            AddInnerEntries(segment, functions);
            for (Switch& found : Switches(rpx, segment, functions))
                switches.push_back(std::move(found));
        }
        for (const Import& import : image.imports)
            if (!import.data)
                functions[import.address] = 4;
        out.elf = MakeElf(image, functions);

        std::string text =
            "# Written by the RPX link step.\n[main]\nfile_path = \"linked.elf\"\nout_directory_path = \".\"\n"
            "switch_table_file_path = \"switches.toml\"\npaired_singles = true\nskip_lr = false\n"
            "skip_msr = false\nespresso = true\n";
        text += "image_size = " + Hex(0x60000000 - CodeWindow) + " # the function table lands at 0x60000000\n";
        text += "invalid_instructions = [ { data = 0x00000000, size = 4 } ]\n";
        for (const FunctionName& function : FunctionNames(rpx))
            if (function.name == "setjmp" || function.name == "longjmp")
                text += std::string(function.name) + "_address = " + Hex(function.address) + "\n";
        const Hooks given = ParseHooks(hooks, image.fingerprint);
        for (const char* name : { "setjmp", "longjmp" })
            if (const auto it = given.addresses.find(name); it != given.addresses.end())
                text += std::string(name) + "_address = " + Hex(it->second) + "\n";
        out.files.emplace_back("recomp.toml", std::move(text));

        text = "# Written by the RPX link step.\n";
        for (const Switch& found : switches)
        {
            text += "[[switch]]\nbase = " + Hex(found.at) + "\nr = 0\ntable = " + Hex(found.table) + "\nlabels = [";
            for (uint32_t label : found.labels)
                text += Hex(label) + ", ";
            text += "]\n";
        }
        out.files.emplace_back("switches.toml", std::move(text));

        // The hooked names: a global symbol before a file's own; two addresses for one name cannot be told apart.
        struct Found
        {
            uint32_t address = 0;
            bool function = false, global = false, ambiguous = false;
        };
        const std::map<std::string, bool>& hookNames = given.names;
        std::map<std::string, Found, std::less<>> found;
        for (const auto& [name, needed] : hookNames)
        {
            if (Identifier(name))
                found.try_emplace(name);
            else
                out.messages.push_back("hooks: " + name + " cannot name a C++ function, skipped");
        }
        if (!found.empty())
            for (const Symbol& symbol : rpx.symbols)
            {
                if (symbol.section == 0 || symbol.section >= rpx.sections.size() || symbol.type == SymbolSection ||
                    symbol.type == SymbolFile || (rpx.sections[symbol.section].flags & FlagAllocated) == 0 ||
                    rpx.sections[symbol.section].type == SectionImports)
                    continue;
                const auto it = found.find(rpx.Name(symbol));
                if (it == found.end())
                    continue;
                Found& entry = it->second;
                const bool global = symbol.binding != BindingLocal;
                if (entry.address != 0 && entry.address != symbol.value && entry.global == global)
                    entry.ambiguous = true;
                if (entry.address == 0 || (global && !entry.global))
                    entry = { symbol.value, (rpx.sections[symbol.section].flags & FlagCode) != 0, global, false };
            }
        for (auto& [name, entry] : found)
            if (const auto it = given.addresses.find(name); it != given.addresses.end())
                for (const Segment& segment : image.segments)
                    if (it->second - segment.address < segment.size &&
                        (!segment.code || functions.count(it->second) != 0))
                        entry = { it->second, segment.code, true, false };

        text =
            "// Written by the RPX link step: the names of the console's libraries and of the game, bound to this\n"
            "// executable's addresses.\n#include \"ppc_config.h\"\n#include \"ppc_context.h\"\n"
            "#include <cstdint>\n\nextern \"C\" void wiiu_unimplemented_import(const char* name, PPCContext& ctx);\n\n";
        for (const Import& import : image.imports)
        {
            if (import.data)
                continue;
            const std::string address = Hex(import.address).substr(2);
            text += "extern \"C\" PPC_WEAK_FUNC(wiiu_export_" + import.name + ") { wiiu_unimplemented_import(\"" +
                    import.library + ":" + import.name + "\", ctx); }\n";
            text += "PPC_FUNC(sub_" + address + ") { wiiu_export_" + import.name + "(ctx, base); }\n";
        }
        text += "\n";
        std::string symbols;
        std::map<uint32_t, std::string> hooked;
        for (const auto& [name, entry] : found)
        {
            const bool replaceable = entry.address != 0 && entry.function && functions.count(entry.address) != 0;
            const std::string original = "extern \"C\" PPC_FUNC(wiiu_original_" + name + ")";
            if (entry.address == 0 || entry.ambiguous)
            {
                out.messages.push_back("hooks: " + name +
                                       (entry.ambiguous ? " names several places in this executable, skipped"
                                                        : " is not in this executable, skipped"));
                if (hookNames.at(name))
                    out.missing.push_back(name);
                text += original + " {}\n";
                continue;
            }
            symbols += "    { \"" + name + "\", " + Hex(entry.address) + ", nullptr },\n";
            if (!replaceable)
                continue;
            const std::string address = Hex(entry.address).substr(2);
            const auto [other, first] = hooked.emplace(entry.address, name);
            if (!first)
            {
                out.messages.push_back("hooks: " + name + " is the same function as " + other->second + ", skipped");
                text += original + " {}\n";
                continue;
            }
            // NOLINTBEGIN(performance-inefficient-string-concatenation)
            text += "extern \"C\" PPC_FUNC(__imp__sub_" + address + ");\n" + original + " { __imp__sub_" + address +
                    "(ctx, base); }\n";
            text += "extern \"C\" PPC_WEAK_FUNC(wiiu_hook_" + name + ") { __imp__sub_" + address + "(ctx, base); }\n";
            text += "PPC_FUNC(sub_" + address + ") { wiiu_hook_" + name + "(ctx, base); }\n";
            // NOLINTEND(performance-inefficient-string-concatenation)
        }
        text +=
            "\nnamespace wiiu::loader\n{\n    struct GlueEntry\n    {\n        const char* name;\n        uint32_t "
            "address;\n"
            "        PPCFunc* function;\n    };\n    extern const GlueEntry GlueExports[], GlueData[], GlueSymbols[];\n"
            "    extern const uint64_t GlueFingerprint;\n\n    // Each ends with a null name.\n"
            "    const GlueEntry GlueExports[] = {\n";
        for (const Import& import : image.imports)
            if (!import.data)
                text += "        { \"" + import.name + "\", " + Hex(import.address) + ", wiiu_export_" + import.name +
                        " },\n";
        text += "        {}\n    };\n    const GlueEntry GlueData[] = {\n";
        for (const Import& import : image.imports)
            if (import.data)
                text += "        { \"" + import.name + "\", " + Hex(import.address) + ", nullptr },\n";
        text += "        {}\n    };\n    const GlueEntry GlueSymbols[] = {\n" + symbols + "        {}\n    };\n";
        char fingerprint[32];
        snprintf(fingerprint, sizeof(fingerprint), "0x%016llXull", (unsigned long long)image.fingerprint);
        text += std::string("    const uint64_t GlueFingerprint = ") + fingerprint + ";\n}\n";
        out.files.emplace_back("ppc_wiiu_glue.cpp", std::move(text));

        size_t labels = 0;
        for (const Switch& one : switches)
            labels += one.labels.size();
        out.messages.push_back(std::to_string(functions.size()) + " functions, " + std::to_string(switches.size()) +
                               " switches (" + std::to_string(labels) + " labels), " +
                               std::to_string(image.imports.size()) + " imports, data to " + Hex(image.dataEnd));
        if (functions.size() < 2)
        {
            error = "no functions";
            return false;
        }
        return true;
    }
} // namespace wiiu::loader
