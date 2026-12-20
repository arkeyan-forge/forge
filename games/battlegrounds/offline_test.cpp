// The saves and the purchases kept in place of the publisher's servers.
#include "offline.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        if (ok)
            return;
        printf("FAIL: %s\n", what);
        g_failures++;
    }
}

int main(int argc, char** argv)
{
    const std::filesystem::path folder = argc > 1 ? argv[1] : "offline_test";
    std::filesystem::remove_all(folder);
    const auto file = folder / "save";

    Check(!offline::ReadSave(file), "no save at first");
    const offline::Save first{ std::string("a\0b", 3), "meta" }, second{ "longer data", "" };
    Check(offline::WriteSave(file, first), "a save is written, its folder made");
    auto read = offline::ReadSave(file);
    Check(read && read->data == first.data && read->metadata == first.metadata, "a save reads back");
    Check(offline::WriteSave(file, second), "a save replaces the last");
    read = offline::ReadSave(file);
    Check(read && read->data == second.data && read->metadata.empty(), "the second save reads back");

    std::ofstream(file, std::ios::binary) << "BGS1\xff\xff\xff\x7f";
    Check(!offline::ReadSave(file), "a metadata size past the end is refused");
    Check(offline::WriteSave(file, first) && std::filesystem::exists(folder / "save.bad"),
        "a file that does not read is put aside before a new save");

    const auto product = offline::MakeProduct(std::string(100, 'x'), offline::Product::Purchased);
    Check(strlen(product.id) == sizeof(product.id) - 1, "a long name is cut, and ends");
    Check(strcmp(product.price, "Free") == 0 && product.status == 9, "a product is free");

    // The game opens its "purchasing" window in the frame after the request, and that window waits for the answer: one
    // already there is taken before it, and the window never closes.
    const auto asked = std::chrono::steady_clock::time_point(std::chrono::hours(1));
    offline::Purchases shop;
    shop.Request("gems", asked);
    Check(shop.Ready(asked + std::chrono::milliseconds(100)) == 0, "a purchase takes a moment");
    Check(shop.Ready(asked + std::chrono::seconds(1)) == 1 && shop.First() == "gems", "then is there");
    shop.Request("gold", asked + std::chrono::seconds(5));
    Check(shop.Ready(asked + std::chrono::seconds(5)) == 1, "the next one has its own moment");
    shop.Clear();
    Check(shop.Ready(asked + std::chrono::seconds(5)) == 0, "given once");
    Check(shop.Ready(asked + std::chrono::seconds(6)) == 1 && shop.First() == "gold", "in order");
    shop.Clear();
    shop.Clear();
    Check(shop.Ready(asked + std::chrono::hours(1)) == 0, "and none is left");

    std::filesystem::remove_all(folder);
    printf("%d failure(s)\n", g_failures);
    return g_failures != 0;
}
