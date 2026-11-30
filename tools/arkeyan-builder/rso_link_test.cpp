#include "rso_link.h"
#include "process.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace
{
    int g_checks = 0;
    int g_failures = 0;
    constexpr uint32_t Game = 0x80010000;
    constexpr uint32_t Module = 0x81800000;
    constexpr uint32_t Bss = 0x81810000;
    constexpr uint32_t Table = Game + 0x100;
    constexpr uint32_t Internal = 0xC4;
    constexpr uint32_t External = 0x100;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    using Bytes = std::vector<uint8_t>;
    using Header = std::array<uint32_t, 10>;

    uint32_t Read(const Bytes& bytes, size_t at, size_t size = 4)
    {
        uint32_t value = 0;
        for (size_t i = 0; i < size; ++i)
            value = (value << 8) | bytes.at(at + i);
        return value;
    }

    void Put(Bytes& bytes, size_t at, uint32_t value, size_t size = 4)
    {
        for (size_t i = 0; i < size; ++i)
            bytes.at(at + i) = uint8_t(value >> (8 * (size - i - 1)));
    }

    void Append(Bytes& bytes, uint32_t value, size_t size = 4)
    {
        const size_t at = bytes.size();
        bytes.resize(at + size);
        Put(bytes, at, value, size);
    }

    void Text(Bytes& bytes, const std::string& text)
    {
        bytes.insert(bytes.end(), text.begin(), text.end());
        bytes.push_back(0);
    }

    struct Fixture
    {
        Bytes elf;
        Bytes rso;
        size_t symbol;
    };

    Fixture Synthetic()
    {
        Fixture fixture;
        auto& rso = fixture.rso;
        rso.resize(0x60);
        const std::array code{ 0x48000001u, 0x4E800020u, 0x48000001u, 0x48000028u, 0x28040000u, 0x3C600000u,
            0x38630000u, 0x7C63202Eu, 0x7C6903A6u, 0x4E800420u, 0x4E800020u, 0u, 0u, 0x4E800020u };
        for (const uint32_t word : code)
            Append(rso, word);
        rso.resize(0xA4);
        const uint32_t info = uint32_t(rso.size());
        for (const uint32_t value : { 0u, 0u, 0x60u, 0x38u, 0x98u, 12u, 0u, 0x20u })
            Append(rso, value);
        const std::array<std::array<uint32_t, 3>, 5> internal{ { { 0x60, 1 << 8 | 10, 8 }, { 0x76, 2 << 8 | 6, 0 },
            { 0x7A, 2 << 8 | 4, 0 }, { 0x98, 1 << 8 | 1, 0x28 }, { 0x9C, 1 << 8 | 1, 0x10 } } };
        CHECK(rso.size() == Internal);
        for (const auto& relocation : internal)
            for (const uint32_t value : relocation)
                Append(rso, value);
        CHECK(rso.size() == External);
        for (const uint32_t value : { 0x68u, 10u, 0u, 0u, 0u, 0u })
            Append(rso, value);
        const uint32_t names = uint32_t(rso.size());
        Text(rso, "game_function");
        const std::array fields{ 0u, 0u, 4u, info, 0u, 0u, 1u, 0x20u };
        for (size_t i = 0; i < fields.size(); ++i)
            Put(rso, 4 * i, fields[i]);
        Put(rso, 0x20, 0x01010103);
        const std::array more{ 0u, 0u, 0u, Internal, 60u, External, 12u, 0u, 0u, 0u, External + 12, 12u, names };
        for (size_t i = 0; i < more.size(); ++i)
            Put(rso, 0x24 + 4 * i, more[i]);

        auto& elf = fixture.elf;
        elf.resize(52);
        Put(elf, 0, 0x7F454C46);
        Put(elf, 4, 0x010201, 3);
        Append(elf, 0x4E800020);
        const uint32_t dataOff = uint32_t(elf.size());
        for (const uint32_t value : { 1u, Table + 12, Game + 0x40 })
            Append(elf, value);
        Text(elf, "game_function");
        elf.resize(elf.size() + 2);
        const uint32_t symOff = uint32_t(elf.size());
        elf.resize(elf.size() + 16);
        fixture.symbol = elf.size();
        Append(elf, 1);
        Append(elf, Game);
        Append(elf, 4);
        Append(elf, 0x12, 1);
        Append(elf, 0, 1);
        Append(elf, 1, 2);
        const uint32_t strOff = uint32_t(elf.size());
        elf.push_back(0);
        Text(elf, "game_function");
        const uint32_t shoff = uint32_t(elf.size());
        const std::array<Header, 5> headers{ { {}, { 0, 1, 6, Game, 52, 4, 0, 0, 4, 0 },
            { 0, 2, 0, 0, symOff, 32, 4, 1, 4, 16 }, { 0, 1, 2, Table, dataOff, 28, 0, 0, 4, 0 },
            { 0, 3, 0, 0, strOff, 15, 0, 0, 1, 0 } } };
        for (const auto& header : headers)
            for (const uint32_t value : header)
                Append(elf, value);
        Put(elf, 16, 2, 2);
        Put(elf, 18, 20, 2);
        Put(elf, 20, 1);
        Put(elf, 24, Game);
        Put(elf, 32, shoff);
        Put(elf, 40, 52, 2);
        Put(elf, 46, 40, 2);
        Put(elf, 48, uint32_t(headers.size()), 2);
        Put(elf, 50, 4, 2);
        return fixture;
    }

    size_t Section(const Bytes& elf, size_t index) { return Read(elf, 0x20) + 40 * index; }

    uint32_t LinkedWord(const Bytes& elf, uint32_t address, size_t size = 4)
    {
        for (size_t i = 0; i < Read(elf, 0x30, 2); ++i)
        {
            const size_t header = Section(elf, i);
            const uint32_t start = Read(elf, header + 12), length = Read(elf, header + 20);
            if (Read(elf, header + 4) == 1 && start <= address && uint64_t(address) + size <= uint64_t(start) + length)
                return Read(elf, Read(elf, header + 16) + address - start, size);
        }
        throw std::runtime_error("no linked section");
    }

    void TestSynthetic(const Fixture& fixture)
    {
        const auto linked = rso_link::Link(fixture.elf, fixture.rso, Module, Bss);
        CHECK(linked.error.empty());
        if (!linked.error.empty())
            return;
        const auto& elf = linked.elf;
        CHECK(Read(elf, 0x30, 2) == 8);
        CHECK(Read(elf, Section(elf, 5) + 12) == Module + 0x60);
        CHECK(Read(elf, Section(elf, 5) + 8) == 6);
        CHECK(Read(elf, Section(elf, 6) + 8) == 3);
        CHECK(Read(elf, Section(elf, 7) + 4) == 2);
        CHECK(LinkedWord(elf, Module + 0x60) == 0x48000009);
        CHECK(LinkedWord(elf, Module + 0x68) == (0x48000001 | ((Game - (Module + 0x68)) & 0x03FFFFFC)));
        CHECK((LinkedWord(elf, Module + 0x74) & 0xFFFF) == 0x8180);
        CHECK((LinkedWord(elf, Module + 0x78) & 0xFFFF) == 0x98);
        CHECK(LinkedWord(elf, Module + 0x98) == Module + 0x88);
        CHECK(LinkedWord(elf, Module + 0x9C) == Module + 0x70);
        const size_t symbols = Read(elf, Section(elf, 7) + 16);
        CHECK(Read(elf, Section(elf, 7) + 20) == 80);
        const std::array starts{ Module + 0x60, Module + 0x68, Module + 0x70, Module + 0x94, Module + 0x98 };
        for (size_t i = 0; i + 1 < starts.size(); ++i)
        {
            CHECK(Read(elf, symbols + 16 * (i + 1) + 4) == starts[i]);
            CHECK(Read(elf, symbols + 16 * (i + 1) + 8) == starts[i + 1] - starts[i]);
            CHECK(Read(elf, symbols + 16 * (i + 1) + 12) == 0x12000001);
        }
        uint32_t hash = 0x811C9DC5;
        for (uint32_t at = 0x60; at < 0xA4; ++at)
            hash = (hash ^ LinkedWord(elf, Module + at, 1)) * 0x01000193u;
        char expected[80];
        snprintf(expected, sizeof(expected), "#define GAME_MODULE_LINK_HASH 0x%08Xu\n", hash);
        CHECK(linked.hashHeader.find(expected) != std::string::npos);
        CHECK(linked.hashHeader.ends_with("#define GAME_MODULE_LINK_SIZE 0x44u\n"));
        CHECK(((0x811C9DC5u ^ uint32_t('a')) * 0x01000193u) == 0xE40C292C);
        const auto exported = rso_link::Link(fixture.elf, fixture.rso, Module, Bss, rso_link::ExportTable{ Table, 1 });
        CHECK(exported.error.empty());
        if (exported.error.empty())
            CHECK(LinkedWord(exported.elf, Module + 0x68) ==
                  (0x48000001 | ((Game + 0x40 - (Module + 0x68)) & 0x03FFFFFC)));
    }

    void TestRelocations(const Fixture& fixture)
    {
        const std::array<std::pair<uint32_t, uint32_t>, 10> cases{ { { 0, 0xFFFFFFFF }, { 109, 0xFFFFFFFF },
            { 1, Game + 0x8001 }, { 2, 0xFC018003 }, { 3, 0x8001FFFF }, { 4, 0x8001FFFF }, { 5, 0x8001FFFF },
            { 6, 0x8002FFFF }, { 7, 0xFFFF8003 },
            { 10, 0xFC000003 | ((Game + 0x8001 - (Module + 0xA0)) & 0x03FFFFFC) } } };
        for (const auto& [kind, expected] : cases)
        {
            auto rso = fixture.rso;
            Put(rso, 0xA0, 0xFFFFFFFF);
            Put(rso, External, 0xA0);
            Put(rso, External + 4, kind);
            Put(rso, External + 8, 0x8001);
            const auto result = rso_link::Link(fixture.elf, rso, Module, Bss);
            CHECK(result.error.empty());
            if (result.error.empty())
                CHECK(LinkedWord(result.elf, Module + 0xA0) == expected);
        }
        for (const uint32_t kind : { 10u, 11u })
        {
            const int64_t limit = int64_t(1) << (kind == 10 ? 25 : 15);
            for (const int64_t distance : { -limit - 4, -limit, limit - 4, limit })
            {
                auto modified = fixture;
                Put(modified.rso, External, 0xA0);
                Put(modified.rso, External + 4, kind);
                Put(modified.elf, modified.symbol + 4, uint32_t(int64_t(Module + 0xA0) + distance));
                const auto result = rso_link::Link(modified.elf, modified.rso, Module, Bss);
                const bool reachable = distance >= -limit && distance < limit;
                CHECK(result.error.empty() == reachable);
                if (reachable && result.error.empty())
                    CHECK(LinkedWord(result.elf, Module + 0xA0) ==
                          (uint32_t(distance) & (kind == 10 ? 0x03FFFFFC : 0xFFFC)));
                else
                    CHECK(result.error.find(" is out of reach") != std::string::npos);
            }
        }
        auto rso = fixture.rso;
        Put(rso, Internal + 4, 3 << 8 | 1);
        const auto bss = rso_link::Link(fixture.elf, rso, Module, Bss);
        CHECK(bss.error.empty());
        if (bss.error.empty())
            CHECK(LinkedWord(bss.elf, Module + 0x60) == Bss + 8);
        const auto missing = rso_link::Link(fixture.elf, fixture.rso, Module, Bss, rso_link::ExportTable{ Table, 0 });
        CHECK(missing.error.empty());
        if (missing.error.empty())
            CHECK(LinkedWord(missing.elf, Module + 0x68) == 0x4BFFFFF9);
        rso = fixture.rso;
        Put(rso, External + 4, 42);
        const auto unknown = rso_link::Link(fixture.elf, rso, Module, Bss);
        CHECK(unknown.error == "relocation type 42 at 0x81800068 not known");
        CHECK(unknown.elf.empty() && unknown.hashHeader.empty());
        CHECK(rso_link::Link({}, fixture.rso, Module, Bss).error == "not a 32-bit big-endian ELF");
        CHECK(!rso_link::Link(fixture.elf, {}, Module, Bss).error.empty());
        rso = fixture.rso;
        Put(rso, Internal + 4, 0xFFFFFF01);
        CHECK(!rso_link::Link(fixture.elf, rso, Module, Bss).error.empty());
        rso = fixture.rso;
        Put(rso, External, uint32_t(rso.size()));
        CHECK(!rso_link::Link(fixture.elf, rso, Module, Bss).error.empty());
        CHECK(rso_link::Link(fixture.elf, fixture.rso, Module, Bss, rso_link::ExportTable{ 0x1234, 1 }).error ==
              "0x1238 is in no section");
    }

    bool HasFunction(const rso_link::Result& result, uint32_t address)
    {
        if (!result.error.empty())
            return false;
        const auto& elf = result.elf;
        const size_t header = Section(elf, Read(elf, 0x30, 2) - 1);
        const size_t symbols = Read(elf, header + 16);
        for (size_t i = 1; i < Read(elf, header + 20) / 16; ++i)
            if (Read(elf, symbols + 16 * i + 4) == address)
                return true;
        return false;
    }

    void TestFunctions(const Fixture& fixture)
    {
        auto rso = fixture.rso;
        Put(rso, 0x6C, 0x41820028);
        CHECK(HasFunction(rso_link::Link(fixture.elf, rso, Module, Bss), Module + 0x94));
        Put(rso, 0x6C, 0x48000020);
        Put(rso, 0x94, 0x4BFFFFF4);
        const auto split = rso_link::Link(fixture.elf, rso, Module, Bss);
        CHECK(HasFunction(split, Module + 0x8C));
        CHECK(HasFunction(split, Module + 0x88));
        rso = fixture.rso;
        Put(rso, 0x40, uint32_t(rso.size()));
        Put(rso, 0x44, 16);
        for (const uint32_t value : { 0u, 0x28u, 1u, 0u })
            Append(rso, value);
        Put(rso, 0x48, uint32_t(rso.size()));
        Text(rso, "module_function");
        CHECK(HasFunction(rso_link::Link(fixture.elf, rso, Module, Bss), Module + 0x88));
        rso = fixture.rso;
        Put(rso, Internal + 24 + 4, 1 << 8 | 4);
        Put(rso, Internal + 24 + 8, 0x20);
        CHECK(HasFunction(rso_link::Link(fixture.elf, rso, Module, Bss), Module + 0x80));
        rso = fixture.rso;
        const size_t sections = Read(rso, 0x0C);
        Put(rso, sections + 8, 0x61);
        const auto flagged = rso_link::Link(fixture.elf, rso, Module, Bss);
        const auto original = rso_link::Link(fixture.elf, fixture.rso, Module, Bss);
        CHECK(flagged.error.empty());
        CHECK(flagged.elf == original.elf && flagged.hashHeader == original.hashHeader);
    }

    void WriteFile(const fs::path& path, std::span<const uint8_t> bytes)
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        out.close();
        if (!out)
            throw std::runtime_error("cannot write synthetic fixture");
    }

    Bytes ReadFile(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            throw std::runtime_error("cannot read synthetic result");
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    void TestPython(const Fixture& fixture, const fs::path& source, const fs::path& scratch)
    {
        RunOptions options;
        options.cwd = scratch;
        options.log = scratch / "python.log";
        options.timeoutSeconds = 30;
        const int available = Run({ "python3", "-I", "-c", "pass" }, options);
        if (available == -1)
        {
            printf("SKIP Python parity: python3 is not on PATH\n");
            return;
        }
        CHECK(available == 0);
        if (available != 0)
            return;
        WriteFile(scratch / "synthetic.elf", fixture.elf);
        WriteFile(scratch / "synthetic.rso", fixture.rso);
        for (const bool exports : { false, true })
        {
            auto args = std::vector<std::string>{ "python3", "-I", Slashes(source / "tools/rso_link.py"),
                "synthetic.elf", "synthetic.rso", "0x81800000", "0x81810000", "python.elf", "--hash", "python.h" };
            if (exports)
                args.insert(args.end(), { "--exports", "0x80010100", "1" });
            const int status = Run(args, options);
            CHECK(status == 0);
            if (status != 0)
                continue;
            const auto result = rso_link::Link(fixture.elf, fixture.rso, Module, Bss,
                exports ? std::optional(rso_link::ExportTable{ Table, 1 }) : std::nullopt);
            CHECK(result.error.empty());
            CHECK(result.elf == ReadFile(scratch / "python.elf"));
            const auto header = ReadFile(scratch / "python.h");
            CHECK(result.hashHeader == std::string(header.begin(), header.end()));
        }
    }
}

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    try
    {
        const fs::path scratch = fs::absolute(PathFromUtf8(argv[2]));
        fs::create_directories(scratch);
        const auto fixture = Synthetic();
        TestSynthetic(fixture);
        TestRelocations(fixture);
        TestFunctions(fixture);
        TestPython(fixture, fs::absolute(PathFromUtf8(argv[1])), scratch);
    }
    catch (const std::exception& error)
    {
        fprintf(stderr, "FAIL: %s\n", error.what());
        ++g_failures;
    }
    printf("rso link: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
