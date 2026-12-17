#pragma once
#include <string>

// One pad SDL lists twice. On macOS a pad connected while the game runs can come through SDL's MFi driver (Apple's
// GameController framework, GUID driver byte 'm') and its HIDAPI driver ('h') both, when the MFi driver sees it first
// (SDL only skips the MFi device when HIDAPI already has the pad): the PS4 pad was then Players 2 and 3 at once (#599).
// No SDL: ArkeyanPadTwinTest.
namespace padtwin
{
    // A GUID as SDL_GUIDToString writes it (32 hex digits): its byte `i`.
    inline std::string Byte(const std::string& guid, int i)
    {
        return guid.size() == 32 ? guid.substr(size_t(i) * 2, 2) : std::string();
    }

    inline bool IsHidapi(const std::string& guid) { return Byte(guid, 14) == "68"; }
    inline bool IsMfi(const std::string& guid) { return Byte(guid, 14) == "6d"; }

    // The same pad through both drivers: one GUID HIDAPI's, the other MFi's, with the same bus, vendor and product.
    inline bool Twins(const std::string& a, const std::string& b)
    {
        if (a.size() != 32 || b.size() != 32 || !((IsHidapi(a) && IsMfi(b)) || (IsMfi(a) && IsHidapi(b))))
            return false;
        for (int i : { 0, 1, 4, 5, 8, 9 }) // bus, vendor, product
            if (Byte(a, i) != Byte(b, i))
                return false;
        return true;
    }
}
