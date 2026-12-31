// Checks what a game says when no graphics API starts, and when it shows a box (gpu/no_gpu.h). No GPU, no SDL.
// usage: ArkeyanNoGpuTest
#include "gpu/no_gpu.h"
#include <cstdio>

int main()
{
    int checks = 0, failures = 0;
    auto check = [&](bool ok, const char* what) {
        checks++;
        if (!ok)
        {
            fprintf(stderr, "FAIL %s\n", what);
            failures++;
        }
    };
    using namespace nogpu;

    check(Message(true, "DirectX 12 or Vulkan", { "Intel(R) HD Graphics 4600" }) ==
              "The game cannot start. It needs a graphics card with DirectX 12 or Vulkan.\n\n"
              "Graphics card: Intel(R) HD Graphics 4600\n\n"
              "If your card supports it, update its driver.",
        "one card, named");
    check(Message(true, "DirectX 12 or Vulkan", { "Card A", "Card B", "Card A" }) ==
              "The game cannot start. It needs a graphics card with DirectX 12 or Vulkan.\n\n"
              "Graphics card: Card A\nGraphics card: Card B\n\n"
              "If your card supports it, update its driver.",
        "two cards, one listed twice");
    check(Message(true, "Vulkan", {}) == "The game cannot start. It needs a graphics card with Vulkan.\n\n"
                                         "If your card supports it, update its driver.",
        "no known card: no empty line for it");
    check(Message(false, "Vulkan", { "Card A" }) == "The game cannot start: its window did not open.",
        "no window: not the card's fault");

    const std::string lost = LostMessage;
    check(lost.find("stopped answering") != std::string::npos && lost.find("Start the game again") != std::string::npos,
        "a card lost during the game: why it closes, and what to do");

    check(ShowsBox(nullptr) && ShowsBox("windows") && ShowsBox("x11"), "a player's run shows the box");
    check(!ShowsBox("offscreen") && !ShowsBox("dummy"), "a test run shows none");

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
