// See portal_controller.h.
#include "portal_controller.h"
#include <cstring>

namespace android::portalcontroller
{
    void Controller::Update(PortalToys::Clock::time_point now)
    {
        for (Tag& tag : m_tags)
        {
            if (tag.presence == Presence::JustArrived)
                tag.presence = Presence::Present;
            else if (tag.presence == Presence::JustDeparted)
                tag.presence = Presence::NotPresent;
        }
        m_toys.Pump(now);
        for (const PortalToys::Event& event : m_toys.Take())
        {
            if (event.slot < 0 || event.slot >= Tags)
                continue;
            Tag& tag = m_tags[size_t(event.slot)];
            if (event.kind == PortalToys::Event::Kind::Placed)
            {
                tag.presence = Presence::JustArrived;
                tag.data = event.data;
            }
            else if (event.kind == PortalToys::Event::Kind::Lifted && tag.presence != Presence::NotPresent)
                tag.presence = Presence::JustDeparted;
        }
    }

    Presence Controller::TagPresence(int tag) const
    {
        return tag >= 0 && tag < Tags ? m_tags[size_t(tag)].presence : Presence::NotPresent;
    }

    const FigureData* Controller::Toy(int tag) const
    {
        const Presence presence = TagPresence(tag);
        return presence == Presence::Present || presence == Presence::JustArrived ? &m_tags[size_t(tag)].data : nullptr;
    }

    bool Controller::AnyToy() const
    {
        for (int tag = 0; tag < Tags; tag++)
            if (Toy(tag) != nullptr)
                return true;
        return false;
    }

    void Controller::SetColor(uint8_t red, uint8_t green, uint8_t blue)
    {
        if (red == m_color[0] && green == m_color[1] && blue == m_color[2])
            return; // the game pulses it every frame: only changes reach the portal
        m_color[0] = red, m_color[1] = green, m_color[2] = blue;
        const uint8_t command[] = { 'C', red, green, blue };
        m_toys.Send(command, sizeof(command));
    }

    void Controller::Color(uint8_t& red, uint8_t& green, uint8_t& blue) const
    {
        red = m_color[0], green = m_color[1], blue = m_color[2];
    }

    namespace
    {
        // Crockford's base 32: no I, L, O or U, which read as other letters.
        constexpr char Digits[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
        constexpr int CodeLength = 10; // 50 bits: the type's 12, the variant's 16, the serial's low 22
    }

    std::string WebCode(uint16_t toyType, uint16_t variant, uint32_t serial)
    {
        uint64_t value = uint64_t(toyType & 0xFFF) << 38 | uint64_t(variant) << 22 | (serial & 0x3FFFFF);
        std::string code(CodeLength, '0');
        for (int i = CodeLength - 1; i >= 0; i--, value >>= 5)
            code[size_t(i)] = Digits[value & 31];
        return code;
    }

    std::optional<ToyKind> FromWebCode(std::string_view code)
    {
        uint64_t value = 0;
        int digits = 0;
        for (const char c : code)
        {
            if (c == '-')
                continue;
            if (c == '\0')
                break; // the C# reads the whole buffer, its terminator too
            const char* at = strchr(Digits, c);
            if (at == nullptr || c == '\0' || ++digits > CodeLength)
                return std::nullopt;
            value = value << 5 | uint64_t(at - Digits);
        }
        if (digits != CodeLength)
            return std::nullopt;
        return ToyKind{ uint16_t(value >> 38), uint16_t(value >> 22) };
    }
}
