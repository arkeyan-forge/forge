#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace rso_fixture
{
    constexpr uint32_t Game = 0x80010000;
    constexpr uint32_t Table = Game + 0x100;
    constexpr uint32_t Internal = 0xC4;
    constexpr uint32_t External = 0x100;

    using Bytes = std::vector<uint8_t>;
    using Header = std::array<uint32_t, 10>;

    inline uint32_t Read(const Bytes& bytes, size_t at, size_t size = 4)
    {
        uint32_t value = 0;
        for (size_t i = 0; i < size; ++i)
            value = (value << 8) | bytes.at(at + i);
        return value;
    }

    inline void Put(Bytes& bytes, size_t at, uint32_t value, size_t size = 4)
    {
        for (size_t i = 0; i < size; ++i)
            bytes.at(at + i) = uint8_t(value >> (8 * (size - i - 1)));
    }

    inline void Append(Bytes& bytes, uint32_t value, size_t size = 4)
    {
        const size_t at = bytes.size();
        bytes.resize(at + size);
        Put(bytes, at, value, size);
    }

    inline void Text(Bytes& bytes, const std::string& text)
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

    inline Fixture Synthetic()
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
        if (rso.size() != Internal)
            throw std::runtime_error("invalid synthetic internal relocation offset");
        for (const auto& relocation : internal)
            for (const uint32_t value : relocation)
                Append(rso, value);
        if (rso.size() != External)
            throw std::runtime_error("invalid synthetic external relocation offset");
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

}
