#include "wiiu/gx2/vertex_format.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

using plume::RenderFormat;
using plume::RenderPrimitiveTopology;

namespace wiiu::gx2
{
    namespace
    {
        // The element types (the GPU's FMT_ numbers renumbered by GX2AttribFormat): components, bits of each from the
        // least significant, and whether they are floats.
        struct Type
        {
            uint8_t components;
            uint8_t bits[4];
            bool isFloat;

            uint32_t Bytes() const { return (bits[0] + bits[1] + bits[2] + bits[3]) / 8u; }
        };
        constexpr Type Types[] = {
            { 1, { 8, 0, 0, 0 }, false },
            { 2, { 4, 4, 0, 0 }, false },
            { 1, { 16, 0, 0, 0 }, false },
            { 1, { 16, 0, 0, 0 }, true },
            { 2, { 8, 8, 0, 0 }, false },
            { 1, { 32, 0, 0, 0 }, false },
            { 1, { 32, 0, 0, 0 }, true },
            { 2, { 16, 16, 0, 0 }, false },
            { 2, { 16, 16, 0, 0 }, true },
            { 3, { 11, 11, 10, 0 }, true },
            { 4, { 8, 8, 8, 8 }, false },
            { 4, { 10, 10, 10, 2 }, false },
            { 2, { 32, 32, 0, 0 }, false },
            { 2, { 32, 32, 0, 0 }, true },
            { 4, { 16, 16, 16, 16 }, false },
            { 4, { 16, 16, 16, 16 }, true },
            { 3, { 32, 32, 32, 0 }, false },
            { 3, { 32, 32, 32, 0 }, true },
            { 4, { 32, 32, 32, 32 }, false },
            { 4, { 32, 32, 32, 32 }, true },
        };
        constexpr uint32_t Integer = 0x100, Signed = 0x200, Scaled = 0x800;

        const Type* TypeOf(uint32_t format)
        {
            const uint32_t type = format & 0xFF;
            return type < std::size(Types) ? &Types[type] : nullptr;
        }

        // The swap unit in bytes: 1 (none), 2 or 4.
        uint32_t SwapUnit(uint32_t endian, const Type& type)
        {
            switch (endian)
            {
            case 0: return 1;
            case 1: return 2;
            case 2: return 4;
            default:
                if (type.bits[0] == 32 || type.bits[0] == 10 || type.bits[0] == 11)
                    return 4;
                return type.bits[0] == 16 ? 2 : 1;
            }
        }

        void CopySwapped(uint8_t* out, const uint8_t* in, uint32_t bytes, uint32_t unit)
        {
            if (unit == 4)
                for (uint32_t i = 0; i + 4 <= bytes; i += 4)
                {
                    uint32_t word;
                    memcpy(&word, in + i, 4);
                    word = __builtin_bswap32(word);
                    memcpy(out + i, &word, 4);
                }
            else if (unit == 2)
                for (uint32_t i = 0; i + 2 <= bytes; i += 2)
                {
                    uint16_t half;
                    memcpy(&half, in + i, 2);
                    half = __builtin_bswap16(half);
                    memcpy(out + i, &half, 2);
                }
            else
                memcpy(out, in, bytes);
        }

        // An unsigned small float (5-bit exponent, bias 15) of `mantissa` bits: 11- and 10-bit components.
        float SmallFloat(uint32_t value, uint32_t mantissa)
        {
            const uint32_t exponent = value >> mantissa, fraction = value & ((1u << mantissa) - 1);
            const float scale = float(1u << mantissa);
            if (exponent == 0)
                return std::ldexp(float(fraction) / scale, -14);
            if (exponent == 31)
                return fraction != 0 ? NAN : INFINITY;
            return std::ldexp(1.0f + float(fraction) / scale, int(exponent) - 15);
        }

        float HalfFloat(uint32_t value)
        {
            const float magnitude = SmallFloat(value & 0x7FFF, 10);
            return value & 0x8000 ? -magnitude : magnitude;
        }

        // The host format that holds the swapped bytes as they are, UNKNOWN when there is none.
        RenderFormat DirectFormat(uint32_t format, const Type& type)
        {
            const uint32_t kind = format & (Integer | Signed | Scaled);
            if (type.isFloat)
            {
                switch (format & 0xFF)
                {
                case 0x06: return RenderFormat::R32_FLOAT;
                case 0x08: return RenderFormat::R16G16_FLOAT;
                case 0x0D: return RenderFormat::R32G32_FLOAT;
                case 0x0F: return RenderFormat::R16G16B16A16_FLOAT;
                case 0x11: return RenderFormat::R32G32B32_FLOAT;
                case 0x13: return RenderFormat::R32G32B32A32_FLOAT;
                default: return RenderFormat::UNKNOWN;
                }
            }
            if (kind != 0 && kind != Signed) // integers: the shaders take their inputs as floats, by value
                return RenderFormat::UNKNOWN;
            const bool isSigned = kind == Signed;
            switch (format & 0xFF)
            {
            case 0x07: return isSigned ? RenderFormat::R16G16_SNORM : RenderFormat::R16G16_UNORM;
            case 0x0A: return isSigned ? RenderFormat::R8G8B8A8_SNORM : RenderFormat::R8G8B8A8_UNORM;
            case 0x0E: return isSigned ? RenderFormat::R16G16B16A16_SNORM : RenderFormat::R16G16B16A16_UNORM;
            default: return RenderFormat::UNKNOWN;
            }
        }

        // What the host's input assembler gives for the components a format lacks: (0, 0, 0, 1).
        bool PlainSelect(uint32_t select, uint32_t components)
        {
            for (uint32_t i = 0; i < 4; i++)
                if (((select >> (24 - 8 * i)) & 0xFF) != (i < components ? i : i == 3 ? 5u : 4u))
                    return false;
            return true;
        }
    }

    uint32_t AttributeBytes(uint32_t format)
    {
        const Type* type = TypeOf(format);
        return type != nullptr ? type->Bytes() : 0;
    }

    void ReadAttribute(const Attribute& attribute, const uint8_t* element, float out[4])
    {
        float components[6] = { 0, 0, 0, 0, 0, 1 };
        if (const Type* type = TypeOf(attribute.format))
        {
            uint8_t bytes[16]{};
            CopySwapped(bytes, element, type->Bytes(), SwapUnit(attribute.endian, *type));
            uint32_t bit = 0;
            for (uint32_t i = 0; i < type->components; i++)
            {
                const uint32_t bits = type->bits[i];
                uint32_t word;
                memcpy(&word, bytes + bit / 32 * 4, 4);
                const uint32_t value = bits == 32 ? word : (word >> (bit % 32)) & ((1u << bits) - 1);
                bit += bits;
                if (type->isFloat)
                    components[i] = bits == 32   ? std::bit_cast<float>(value)
                                    : bits == 16 ? HalfFloat(value)
                                                 : SmallFloat(value, bits - 5);
                else
                {
                    const bool byValue = (attribute.format & (Integer | Scaled)) != 0;
                    if (attribute.format & Signed)
                    {
                        const int32_t number = int32_t(value << (32 - bits)) >> (32 - bits);
                        components[i] = byValue
                                            ? float(number)
                                            : std::max(float(double(number) / double((1ull << (bits - 1)) - 1)), -1.0f);
                    }
                    else
                        components[i] = byValue ? float(value) : float(double(value) / double((1ull << bits) - 1));
                }
            }
        }
        for (uint32_t i = 0; i < 4; i++)
            out[i] = components[std::min((attribute.select >> (24 - 8 * i)) & 0xFF, 5u)];
    }

    std::vector<StreamLayout> BuildLayouts(const std::vector<Attribute>& attributes)
    {
        std::vector<StreamLayout> layouts;
        for (const Attribute& attribute : attributes)
        {
            const Type* type = TypeOf(attribute.format);
            if (type == nullptr || attribute.location >= 32 || attribute.buffer >= 16)
                continue;
            const bool perInstance = attribute.indexType != 0;
            auto layout = std::find_if(layouts.begin(), layouts.end(), [&](const StreamLayout& each) {
                return each.buffer == attribute.buffer && each.perInstance == perInstance;
            });
            if (layout == layouts.end())
            {
                layouts.push_back({ attribute.buffer, perInstance, 0, {} });
                layout = layouts.end() - 1;
            }
            ConvertedAttribute converted{ attribute, DirectFormat(attribute.format, *type), layout->hostStride,
                type->Bytes(), true };
            if (converted.host == RenderFormat::UNKNOWN || !PlainSelect(attribute.select, type->components))
            {
                converted.host = RenderFormat::R32G32B32A32_FLOAT;
                converted.hostBytes = 16;
                converted.direct = false;
            }
            layout->hostStride += converted.hostBytes; // a multiple of 4: every host format above is
            layout->attributes.push_back(converted);
        }
        return layouts;
    }

    void ConvertVertices(const StreamLayout& layout, const uint8_t* source, uint32_t bytes, uint32_t stride,
        uint32_t count, uint8_t* destination)
    {
        for (const ConvertedAttribute& attribute : layout.attributes)
        {
            const Type& type = *TypeOf(attribute.source.format);
            const uint32_t size = type.Bytes(), unit = SwapUnit(attribute.source.endian, type);
            const uint32_t first = attribute.source.offset;
            uint8_t* out = destination + attribute.hostOffset;
            for (uint32_t i = 0; i < count; i++, out += layout.hostStride)
            {
                const uint64_t at = uint64_t(i) * stride + first;
                if (at + size > bytes)
                {
                    memset(out, 0, attribute.hostBytes);
                    continue;
                }
                if (attribute.direct)
                    CopySwapped(out, source + at, size, unit);
                else
                {
                    float value[4];
                    ReadAttribute(attribute.source, source + at, value);
                    memcpy(out, value, sizeof(value));
                }
            }
        }
    }

    RenderPrimitiveTopology Topology(uint32_t primitive)
    {
        switch (primitive)
        {
        case Primitive::Points: return RenderPrimitiveTopology::POINT_LIST;
        case Primitive::Lines:
        case Primitive::LineLoop: return RenderPrimitiveTopology::LINE_LIST;
        case Primitive::LineStrip: return RenderPrimitiveTopology::LINE_STRIP;
        case Primitive::TriangleStrip: return RenderPrimitiveTopology::TRIANGLE_STRIP;
        default: return RenderPrimitiveTopology::TRIANGLE_LIST;
        }
    }

    bool NeedsExpansion(uint32_t primitive)
    {
        return primitive == Primitive::TriangleFan || primitive == Primitive::LineLoop ||
               primitive == Primitive::Quads || primitive == Primitive::QuadStrip;
    }

    void ExpandIndices(uint32_t primitive, const std::vector<uint32_t>& indices, std::vector<uint32_t>& out)
    {
        out.clear();
        const size_t count = indices.size();
        const auto add = [&](std::initializer_list<size_t> corners) {
            for (size_t corner : corners)
                out.push_back(indices[corner]);
        };
        switch (primitive)
        {
        case Primitive::Quads:
            for (size_t i = 0; i + 4 <= count; i += 4)
                add({ i, i + 1, i + 2, i, i + 2, i + 3 });
            break;
        case Primitive::QuadStrip:
            for (size_t i = 0; i + 4 <= count; i += 2)
                add({ i, i + 1, i + 3, i, i + 3, i + 2 });
            break;
        case Primitive::TriangleFan:
            for (size_t i = 1; i + 2 <= count; i++)
                add({ 0, i, i + 1 });
            break;
        case Primitive::LineLoop:
            for (size_t i = 0; i < count; i++)
                add({ i, (i + 1) % count });
            break;
        default: out = indices; break;
        }
    }

    void ReadIndices(uint32_t type, const uint8_t* source, uint32_t count, std::vector<uint32_t>& out)
    {
        out.resize(count);
        const bool wide = Indices32(type), big = IndicesBigEndian(type);
        for (uint32_t i = 0; i < count; i++)
        {
            if (wide)
            {
                uint32_t value;
                memcpy(&value, source + size_t(i) * 4, 4);
                out[i] = big ? __builtin_bswap32(value) : value;
            }
            else
            {
                uint16_t value;
                memcpy(&value, source + size_t(i) * 2, 2);
                out[i] = big ? __builtin_bswap16(value) : value;
            }
        }
    }
}
