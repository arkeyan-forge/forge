#pragma once

// The portal library a Unity game imports by name, PortalController: the C# calls its pc* functions (the portal) and
// pt* functions (each tag on it). The game's package does not hold it; the host makes it over the portal it reaches.
// docs/runtime/android_guest/portal.md.
#include "host/portal_toys.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

class PortalBackend;

namespace android::portalcontroller
{
    // What the C# reads of one tag (its enum PortalTagPresence).
    enum class Presence : int32_t
    {
        NotPresent = 0,
        Present = 1,
        JustDeparted = 2,
        JustArrived = 3
    };

    // The library's state over a portal, on the game's thread. A toy is reported once read whole: JustArrived for one
    // Update, then Present; JustDeparted for one Update after it is lifted.
    class Controller
    {
    public:
        static constexpr int Tags = 16;
        explicit Controller(PortalBackend& portal) : m_toys(portal) {}

        // pcUpdate: reads what the portal sent, then moves the tags on.
        void Update(PortalToys::Clock::time_point now);
        bool Connected() const { return m_toys.StatusSeen(); }
        Presence TagPresence(int tag) const;
        // The toy on `tag`, read whole; null for none.
        const FigureData* Toy(int tag) const;
        void SetColor(uint8_t red, uint8_t green, uint8_t blue);
        void Color(uint8_t& red, uint8_t& green, uint8_t& blue) const;
        bool AnyToy() const;

        bool enabled = false, connect = false, antenna = false, verbose = false;

    private:
        struct Tag
        {
            Presence presence = Presence::NotPresent;
            FigureData data{};
        };
        PortalToys m_toys;
        std::array<Tag, Tags> m_tags{};
        uint8_t m_color[3]{};
    };

    // A toy's web code, the 10 characters printed with it: here its type, variant and serial number put in letters
    // and digits, so that whoever gets the code back can tell the toy from it alone.
    std::string WebCode(uint16_t toyType, uint16_t variant, uint32_t serial);
    struct ToyKind
    {
        uint16_t type, variant;
    };
    // The toy of a code WebCode made, with or without the "-" the game puts in the middle.
    std::optional<ToyKind> FromWebCode(std::string_view code);

    // The library for the run, over `portal` (null: none, and dlopen finds no such library). Before the game starts.
    void Attach(PortalBackend* portal);
    // A toy is on the portal, read whole: for a game's own answers while one is there.
    bool ToyOnPortal();
}
