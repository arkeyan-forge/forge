#pragma once
#include <cstdint>
#include <string>

// Panels the host draws over the game for local players its HUD has no room for (Players 3 and 4 of a two-player
// game): Player 3's at the top left, Player 4's at the top right, each in that player's colour.
namespace playerpanels
{
    enum class State : uint8_t
    {
        Hidden,
        Join,    // a free controller may join: "Press A to join"
        Waiting, // joined, asked for a figure
        Playing, // its Skylander's name and health
    };
    struct Panel
    {
        State state = State::Hidden;
        std::string name;
        uint32_t health = 0, maxHealth = 0;
        bool operator==(const Panel&) const = default;
    };
    constexpr int Count = 2; // Players 3 and 4

    // Any thread; index 0 is Player 3. A panel equal to the one shown changes nothing.
    void Set(int index, const Panel& panel);
    Panel Get(int index);
    bool Shown(); // any panel not hidden
    // 0xRRGGBB: the rings' green for Player 3, yellow for Player 4.
    constexpr uint32_t Colour(int index) { return index == 0 ? 0x3CC828u : 0xFFD200u; }
    // The health bar's filled share, 0 to 1.
    constexpr float HealthShare(const Panel& p)
    {
        return p.maxHealth == 0 ? 0.0f : p.health >= p.maxHealth ? 1.0f : float(p.health) / float(p.maxHealth);
    }
}
