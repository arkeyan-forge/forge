#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

// What the publisher's servers kept, kept here: the saves and the shop's purchases. bedrock.cpp gives them to the game.
namespace offline
{
    struct Save
    {
        std::string data, metadata;
    };
    // One file holds both, replaced as a whole: a save stopped halfway leaves the last one.
    bool WriteSave(const std::filesystem::path& file, const Save& save);
    std::optional<Save> ReadSave(const std::filesystem::path& file);

    // The library's record of a product, copied to the game (_brIAPCatalogEntry).
    struct Product
    {
        enum Status : uint32_t
        {
            Available = 3,
            Purchased = 9, // its receipt checked: the game gives the item
        };
        uint32_t category;
        uint32_t status;
        uint64_t currencyAmount;
        uint32_t unknown;
        char id[64];
        char name[128];
        char description[256];
        char price[96];
        char currencyCode[32];
        char currencyName[36];
    };
    static_assert(sizeof(Product) == 632 && offsetof(Product, id) == 0x14 && offsetof(Product, name) == 0x54);
    static_assert(offsetof(Product, price) == 0x1D4 && offsetof(Product, currencyCode) == 0x234);
    static_assert(offsetof(Product, currencyName) == 596);
    Product MakeProduct(const std::string& id, Product::Status status);

    // The purchases the game has not given yet, first in, first out.
    class Purchases
    {
    public:
        using Time = std::chrono::steady_clock::time_point;
        void Request(const std::string& id, Time now) { m_waiting.emplace_back(id, now + std::chrono::seconds(1)); }
        // How many the game can take. A store needs a moment, and the game's "purchasing" window opens during it.
        uint32_t Ready(Time now) const;
        const std::string& First() const { return m_waiting.front().first; } // only when one is ready
        void Clear()
        {
            if (!m_waiting.empty())
                m_waiting.pop_front();
        }

    private:
        std::deque<std::pair<std::string, Time>> m_waiting;
    };
    extern Purchases purchases;
}
