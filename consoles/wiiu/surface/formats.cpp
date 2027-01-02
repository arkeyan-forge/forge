#include "wiiu/surface/formats.h"
#include "wiiu/surface/surface.h"
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace wiiu::surface
{
    namespace
    {
        using gpu::Format;

        // SQ_DATA_FORMAT, named from the lowest bits up as GX2 does.
        enum Layout : uint32_t
        {
            R8 = 1,
            R4G4 = 2,
            R16 = 5,
            R16F = 6,
            R8G8 = 7,
            R5G6B5 = 8,
            R5G5B5A1 = 10,
            R4G4B4A4 = 11,
            A1B5G5R5 = 12,
            R32 = 13,
            R32F = 14,
            R16G16 = 15,
            R16G16F = 16,
            D24S8 = 17,
            R11G11B10F = 22,
            R10G10B10A2 = 25,
            R8G8B8A8 = 26,
            A2B10G10R10 = 27,
            D32FS8 = 28,
            R32G32 = 29,
            R32G32F = 30,
            R16G16B16A16 = 31,
            R16G16B16A16F = 32,
            R32G32B32A32 = 34,
            R32G32B32A32F = 35,
            BC1 = 49,
            BC2 = 50,
            BC3 = 51,
            BC4 = 52,
            BC5 = 53,
        };

        uint16_t Load16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
        // The packed 16-bit texels are the GPU's own words, not the processor's.
        uint16_t LoadPacked(const uint8_t* p) { return uint16_t(p[1] << 8 | p[0]); }
        uint32_t Load32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

        // An unsigned float of 5 exponent bits and `mantissa` bits, as a half.
        uint16_t HalfOf(uint32_t bits, uint32_t mantissa) { return uint16_t(bits << (10 - mantissa)); }

        const std::array<uint16_t, 256>& LinearOfSrgb()
        {
            static const std::array<uint16_t, 256> table = [] {
                std::array<uint16_t, 256> out{};
                for (uint32_t i = 0; i < 256; i++)
                {
                    const double value = i / 255.0;
                    const double linear = value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
                    out[i] = uint16_t(std::lround(linear * 65535));
                }
                return out;
            }();
            return table;
        }

        template <uint32_t Size, typename Fn>
        void Each(const uint8_t* guest, uint32_t count, Fn&& convert)
        {
            for (uint32_t i = 0; i < count; i++)
                convert(guest + size_t(i) * Size, i);
        }

        uint32_t Unorm8(uint32_t value, uint32_t bits)
        {
            const uint32_t most = (1u << bits) - 1;
            return ((value & most) * 255 + most / 2) / most;
        }
        uint16_t Unorm16(uint32_t value, uint32_t bits)
        {
            const uint32_t most = (1u << bits) - 1;
            return uint16_t(((value & most) * 65535 + most / 2) / most);
        }
    }

    HostFormat FormatOf(uint32_t format, bool target)
    {
        const uint32_t type = format & TypeMask;
        const bool snorm = type == TypeSnorm, srgb = type == TypeSrgb;
        switch (format & 0x3F)
        {
        case R8: return { snorm ? Format::R8_SNORM : Format::R8_UNORM };
        case R16: return { snorm ? Format::R16_SNORM : Format::R16_UNORM };
        case R16F: return { Format::R16_FLOAT };
        case R8G8: return { snorm ? Format::R8G8_SNORM : Format::R8G8_UNORM };
        case R4G4:
        case R5G6B5:
        case R5G5B5A1:
        case R4G4B4A4:
        case A1B5G5R5: return { Format::R8G8B8A8_UNORM };
        case R32F: return { Format::R32_FLOAT };
        case R16G16: return { snorm ? Format::R16G16_SNORM : Format::R16G16_UNORM };
        case R16G16F: return { Format::R16G16_FLOAT };
        case D24S8: return { target ? Format::D32_FLOAT_S8_UINT : Format::R32_FLOAT };
        case D32FS8: return { target ? Format::D32_FLOAT_S8_UINT : Format::R32_FLOAT };
        case R11G11B10F: return { Format::R16G16B16A16_FLOAT };
        case R10G10B10A2:
        case A2B10G10R10: return { Format::R16G16B16A16_UNORM };
        case R8G8B8A8:
            if (srgb && !target)
                return { Format::R16G16B16A16_UNORM }; // decoded by ConvertRow
            return { snorm ? Format::R8G8B8A8_SNORM : Format::R8G8B8A8_UNORM, srgb };
        case R32G32F: return { Format::R32G32_FLOAT };
        case R16G16B16A16: return { snorm ? Format::R16G16B16A16_SNORM : Format::R16G16B16A16_UNORM };
        case R16G16B16A16F: return { Format::R16G16B16A16_FLOAT };
        case R32G32B32A32F: return { Format::R32G32B32A32_FLOAT };
        case BC1: return { srgb ? Format::BC1_UNORM_SRGB : Format::BC1_UNORM };
        case BC2: return { srgb ? Format::BC2_UNORM_SRGB : Format::BC2_UNORM };
        case BC3: return { srgb ? Format::BC3_UNORM_SRGB : Format::BC3_UNORM };
        case BC4: return { snorm ? Format::BC4_SNORM : Format::BC4_UNORM };
        case BC5: return { snorm ? Format::BC5_SNORM : Format::BC5_UNORM };
        default: return {};
        }
    }

    void ConvertRow(uint32_t format, const uint8_t* guest, uint8_t* host, uint32_t count)
    {
        auto words8 = reinterpret_cast<uint32_t*>(host);
        auto words16 = reinterpret_cast<uint16_t*>(host);
        auto rgba8 = [words8](uint32_t i, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
            words8[i] = r | g << 8 | b << 16 | a << 24;
        };
        auto rgba16 = [words16](uint32_t i, uint16_t r, uint16_t g, uint16_t b, uint16_t a) {
            uint16_t* texel = words16 + size_t(i) * 4;
            texel[0] = r, texel[1] = g, texel[2] = b, texel[3] = a;
        };
        switch (format & 0x3F)
        {
        case R4G4:
            Each<1>(guest, count,
                [&](const uint8_t* p, uint32_t i) { rgba8(i, Unorm8(*p, 4), Unorm8(uint32_t(*p) >> 4, 4), 0, 255); });
            break;
        case R5G6B5:
            Each<2>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = LoadPacked(p);
                rgba8(i, Unorm8(v, 5), Unorm8(v >> 5, 6), Unorm8(v >> 11, 5), 255);
            });
            break;
        case R5G5B5A1:
            Each<2>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = LoadPacked(p);
                rgba8(i, Unorm8(v, 5), Unorm8(v >> 5, 5), Unorm8(v >> 10, 5), v >> 15 ? 255 : 0);
            });
            break;
        case A1B5G5R5:
            Each<2>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = LoadPacked(p);
                rgba8(i, Unorm8(v >> 11, 5), Unorm8(v >> 6, 5), Unorm8(v >> 1, 5), v & 1 ? 255 : 0);
            });
            break;
        case R4G4B4A4:
            Each<2>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = LoadPacked(p);
                rgba8(i, Unorm8(v, 4), Unorm8(v >> 4, 4), Unorm8(v >> 8, 4), Unorm8(v >> 12, 4));
            });
            break;
        case R10G10B10A2:
            Each<4>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = Load32(p);
                rgba16(i, Unorm16(v, 10), Unorm16(v >> 10, 10), Unorm16(v >> 20, 10), Unorm16(v >> 30, 2));
            });
            break;
        case A2B10G10R10:
            Each<4>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = Load32(p);
                rgba16(i, Unorm16(v >> 22, 10), Unorm16(v >> 12, 10), Unorm16(v >> 2, 10), Unorm16(v, 2));
            });
            break;
        case R11G11B10F:
            Each<4>(guest, count, [&](const uint8_t* p, uint32_t i) {
                const uint32_t v = Load32(p);
                rgba16(i, HalfOf(v & 0x7FF, 6), HalfOf(v >> 11 & 0x7FF, 6), HalfOf(v >> 22, 5), 0x3C00);
            });
            break;
        case D24S8:
            Each<4>(guest, count, [&](const uint8_t* p, uint32_t i) {
                words8[i] = std::bit_cast<uint32_t>(float(Load32(p) & 0xFFFFFF) / 16777215.0f);
            });
            break;
        case D32FS8: Each<8>(guest, count, [&](const uint8_t* p, uint32_t i) { words8[i] = Load32(p); }); break;
        case R8G8B8A8:
            if ((format & TypeMask) != TypeSrgb)
                memcpy(host, guest, size_t(count) * 4);
            else
                Each<4>(guest, count, [&, &linear = LinearOfSrgb()](const uint8_t* p, uint32_t i) {
                    rgba16(i, linear[p[0]], linear[p[1]], linear[p[2]], uint16_t(p[3] * 257));
                });
            break;
        case R16:
        case R16F:
        case R16G16:
        case R16G16F:
        case R16G16B16A16:
        case R16G16B16A16F:
            Each<2>(guest, count * (ElementBytes(format) / 2),
                [&](const uint8_t* p, uint32_t i) { words16[i] = Load16(p); });
            break;
        case R32F:
        case R32G32F:
        case R32G32B32A32F:
            Each<4>(guest, count * (ElementBytes(format) / 4),
                [&](const uint8_t* p, uint32_t i) { words8[i] = Load32(p); });
            break;
        default: // bytes: R8, R8G8, the block formats
            memcpy(host, guest, size_t(count) * ElementBytes(format));
            break;
        }
    }

    plume::RenderComponentMapping Swizzle(uint32_t compMap)
    {
        if (compMap == 0x00010203)
            return {};
        auto component = [compMap](uint32_t shift) {
            constexpr plume::RenderSwizzle Table[8] = { plume::RenderSwizzle::R, plume::RenderSwizzle::G,
                plume::RenderSwizzle::B, plume::RenderSwizzle::A, plume::RenderSwizzle::ZERO, plume::RenderSwizzle::ONE,
                plume::RenderSwizzle::ZERO, plume::RenderSwizzle::ZERO };
            return Table[compMap >> shift & 7];
        };
        return { component(24), component(16), component(8), component(0) };
    }
}
