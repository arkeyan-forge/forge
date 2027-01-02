#include "offline.h"

#include "host/collection/save_backup.h"

#include <algorithm>
#include <cstring>

namespace offline
{
    namespace
    {
        // The file: this, the metadata, the data.
        struct Header
        {
            char magic[4];
            uint32_t metadataSize;
        };
        constexpr char Magic[4] = { 'B', 'G', 'S', '1' };

        template <size_t N>
        void SetText(char (&field)[N], const std::string& text)
        {
            text.copy(field, N - 1); // the record starts zeroed
        }
    }

    Purchases purchases;
    uint32_t Purchases::Ready(Time now) const
    {
        return uint32_t(std::ranges::count_if(m_waiting, [&](const auto& purchase) { return purchase.second <= now; }));
    }

    bool WriteSave(const std::filesystem::path& file, const Save& save)
    {
        // A file that does not read may still be repaired: it is put aside, not written over.
        std::error_code error;
        if (std::filesystem::exists(file, error) && !ReadSave(file))
        {
            auto aside = file;
            aside += ".bad";
            if (!savebackup::CopyFileAtomic(file, aside))
                return false;
        }
        Header header{ {}, uint32_t(save.metadata.size()) };
        memcpy(header.magic, Magic, sizeof(Magic));
        std::string bytes(reinterpret_cast<const char*>(&header), sizeof(header));
        bytes += save.metadata;
        bytes += save.data;
        return savebackup::WriteFileAtomic(file, bytes.data(), bytes.size());
    }

    std::optional<Save> ReadSave(const std::filesystem::path& file)
    {
        const std::string bytes = savebackup::ReadFile(file);
        Header header;
        if (bytes.size() < sizeof(header))
            return {};
        memcpy(&header, bytes.data(), sizeof(header));
        if (memcmp(header.magic, Magic, sizeof(Magic)) != 0 || header.metadataSize > bytes.size() - sizeof(header))
            return {};
        return Save{ bytes.substr(sizeof(header) + header.metadataSize),
            bytes.substr(sizeof(header), header.metadataSize) };
    }

    Product MakeProduct(const std::string& id, Product::Status status)
    {
        Product product{};
        product.status = status;
        SetText(product.id, id);
        SetText(product.name, id);
        SetText(product.price, "Free");
        SetText(product.currencyCode, "USD");
        return product;
    }
}
