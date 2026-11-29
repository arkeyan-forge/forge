#include "wii/gx_efb.h"
#include "wii/memory_map.h"
#include <algorithm>

namespace wii::gx
{
    namespace
    {
        uint8_t Clamp8(int32_t value) { return uint8_t(std::clamp(value, 0, 255)); }

        // BT.601, video range (Y 16-235, chroma 16-240), in 8.8 fixed point.
        void ToYuv(uint32_t rgba, int32_t& y, int32_t& u, int32_t& v)
        {
            const int32_t r = int32_t(rgba & 0xFF), g = int32_t((rgba >> 8) & 0xFF), b = int32_t((rgba >> 16) & 0xFF);
            y = 16 + ((66 * r + 129 * g + 25 * b + 128) >> 8);
            u = 128 + ((-38 * r - 74 * g + 112 * b + 128) >> 8);
            v = 128 + ((112 * r - 94 * g - 18 * b + 128) >> 8);
        }

        void ClearAfterCopy(Efb& efb, const uint32_t bp[256], uint32_t width, uint32_t height)
        {
            if ((bp[0x52] & copy::ClearAfter) == 0)
                return;
            const uint32_t a = (bp[0x4F] >> 8) & 0xFF, r = bp[0x4F] & 0xFF, g = (bp[0x50] >> 8) & 0xFF,
                           b = bp[0x50] & 0xFF;
            efb.Clear(
                r | g << 8 | b << 16 | a << 24, bp[0x51], bp[0x49] & 0x3FF, (bp[0x49] >> 10) & 0x3FF, width, height);
        }

        struct CopyTile
        {
            uint32_t width, height, bytes;
        };

        CopyTile TextureCopyTile(uint32_t format, bool depth)
        {
            if (depth && format != 0 && format != 1 && format != 3 && format != 6 && format != 8 && format != 9 &&
                format != 10 && format != 11 && format != 12)
                return {};
            switch (format)
            {
            case 0: return { 8, 8, 32 };
            case 1:
            case 2:
            case 7:
            case 8:
            case 9:
            case 10: return { 8, 4, 32 };
            case 3:
            case 4:
            case 5:
            case 11:
            case 12: return { 4, 4, 32 };
            case 6: return { 4, 4, 64 };
            default: return {};
            }
        }

        void StoreCopyTexel(
            uint8_t* out, uint32_t pixel, uint32_t format, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
        {
            uint32_t word = 0;
            switch (format)
            {
            case 0: out[pixel / 2] |= uint8_t((r >> 4) << (pixel % 2 == 0 ? 4 : 0)); return;
            case 1:
            case 8: out[pixel] = uint8_t(r); return;
            case 2: out[pixel] = uint8_t((a & 0xF0) | (r >> 4)); return;
            case 3: word = a << 8 | r; break;
            case 4: word = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3); break;
            case 5:
                word = a >= 224 ? 0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3)
                                : (a >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4);
                break;
            case 6:
                out[2 * pixel] = uint8_t(a);
                out[2 * pixel + 1] = uint8_t(r);
                out[32 + 2 * pixel] = uint8_t(g);
                out[33 + 2 * pixel] = uint8_t(b);
                return;
            case 7: out[pixel] = uint8_t(a); return;
            case 9: out[pixel] = uint8_t(g); return;
            case 10: out[pixel] = uint8_t(b); return;
            case 11: word = g << 8 | r; break;
            case 12: word = b << 8 | g; break;
            default: return;
            }
            out[2 * pixel] = uint8_t(word >> 8);
            out[2 * pixel + 1] = uint8_t(word);
        }
    } // namespace

    void Efb::Clear(uint32_t rgba, uint32_t z, uint32_t left, uint32_t top, uint32_t width, uint32_t height)
    {
        const uint32_t right = std::min(left + width, EfbWidth), bottom = std::min(top + height, EfbHeight);
        for (uint32_t y = top; y < bottom; y++)
            for (uint32_t x = left; x < right; x++)
            {
                colour[y * EfbWidth + x] = rgba;
                depth[y * EfbWidth + x] = z & 0xFFFFFF;
            }
    }

    XfbCopy DisplayCopyOf(const uint32_t bp[256])
    {
        XfbCopy copy;
        copy.address = (bp[0x4B] & 0xFFFFFF) << 5;
        copy.width = (bp[0x4A] & 0x3FF) + 1;
        const uint32_t height = ((bp[0x4A] >> 10) & 0x3FF) + 1;
        const uint32_t scale = bp[0x4E] & 0x1FF;
        // The SDK's own count [GXSetDispCopyYScale]: (height - 1) * 256 / scale + 1 lines.
        copy.height = (bp[0x52] & copy::ScaleY) != 0 && scale != 0 ? ((height - 1) << 8) / scale + 1 : height;
        copy.stride = (bp[0x4D] & 0x3FF) * 32;
        return copy;
    }

    bool CopyToXfb(Efb& efb, uint8_t* base, const uint32_t bp[256], XfbCopy& done)
    {
        done = DisplayCopyOf(bp);
        const uint32_t left = bp[0x49] & 0x3FF, top = (bp[0x49] >> 10) & 0x3FF;
        const uint32_t sourceHeight = ((bp[0x4A] >> 10) & 0x3FF) + 1;
        const uint32_t destination = 0x80000000u | (done.address & 0x1FFFFFFFu);
        if (done.width < 2 || done.stride < done.width * 2 || !InMemory(destination, done.stride * done.height))
            return false;
        for (uint32_t row = 0; row < done.height; row++)
        {
            // Each output line from the source line it falls on (no filter yet).
            const uint32_t y = std::min(top + row * sourceHeight / done.height, EfbHeight - 1);
            uint8_t* out = base + destination + row * done.stride;
            for (uint32_t x = 0; x + 1 < done.width; x += 2)
            {
                const uint32_t sx = std::min(left + x, EfbWidth - 2);
                int32_t y0, u0, v0, y1, u1, v1;
                ToYuv(efb.colour[y * EfbWidth + sx], y0, u0, v0);
                ToYuv(efb.colour[y * EfbWidth + sx + 1], y1, u1, v1);
                out[2 * x] = Clamp8(y0);
                out[2 * x + 1] = Clamp8((u0 + u1 + 1) / 2);
                out[2 * x + 2] = Clamp8(y1);
                out[2 * x + 3] = Clamp8((v0 + v1 + 1) / 2);
            }
        }
        ClearAfterCopy(efb, bp, done.width, sourceHeight);
        return true;
    }

    bool CopyToTexture(Efb& efb, uint8_t* base, const uint32_t bp[256])
    {
        const uint32_t format = ((bp[0x52] >> 4) & 7) | (((bp[0x52] >> 3) & 1) << 3);
        const bool depth = (bp[0x43] & 7) == 3;
        const CopyTile tile = TextureCopyTile(format, depth);
        const uint32_t left = bp[0x49] & 0x3FF, top = (bp[0x49] >> 10) & 0x3FF;
        if (base == nullptr || tile.bytes == 0 || left >= EfbWidth || top >= EfbHeight)
            return false;
        const uint32_t sourceWidth = std::min((bp[0x4A] & 0x3FF) + 1, EfbWidth - left);
        const uint32_t sourceHeight = std::min(((bp[0x4A] >> 10) & 0x3FF) + 1, EfbHeight - top);
        const uint32_t step = (bp[0x52] & copy::HalfSize) != 0 ? 2 : 1;
        const uint32_t width = (sourceWidth + step - 1) / step, height = (sourceHeight + step - 1) / step;
        const uint32_t columns = (width + tile.width - 1) / tile.width, rows = (height + tile.height - 1) / tile.height;
        const uint32_t rowBytes = columns * tile.bytes, stride = (bp[0x4D] & 0x3FF) * 32;
        const uint32_t destination = 0x80000000u | (((bp[0x4B] & 0xFFFFFF) << 5) & 0x1FFFFFFF);
        if (stride < rowBytes || !InMemory(destination, (rows - 1) * stride + rowBytes))
            return false;

        for (uint32_t row = 0; row < rows; ++row)
            for (uint32_t column = 0; column < columns; ++column)
            {
                uint8_t* out = base + destination + row * stride + column * tile.bytes;
                std::fill_n(out, tile.bytes, uint8_t(0));
                for (uint32_t y = 0; y < tile.height && row * tile.height + y < height; ++y)
                    for (uint32_t x = 0; x < tile.width && column * tile.width + x < width; ++x)
                    {
                        const uint32_t sx = (column * tile.width + x) * step, sy = (row * tile.height + y) * step;
                        uint32_t r = 0, g = 0, b = 0, a = 0, z = 0;
                        for (uint32_t dy = 0; dy < step; ++dy)
                            for (uint32_t dx = 0; dx < step; ++dx)
                            {
                                const uint32_t at = (top + std::min(sy + dy, sourceHeight - 1)) * EfbWidth + left +
                                                    std::min(sx + dx, sourceWidth - 1);
                                if (depth)
                                    z += efb.depth[at] & 0xFFFFFF;
                                else
                                {
                                    const uint32_t colour = efb.colour[at];
                                    r += colour & 0xFF;
                                    g += (colour >> 8) & 0xFF;
                                    b += (colour >> 16) & 0xFF;
                                    a += colour >> 24;
                                }
                            }
                        const uint32_t samples = step * step;
                        r /= samples;
                        g /= samples;
                        b /= samples;
                        a /= samples;
                        if (depth)
                        {
                            z /= samples;
                            r = z >> 16;
                            g = (z >> 8) & 0xFF;
                            b = z & 0xFF;
                            // Z16's bytes are reversed in memory, unlike a big-endian depth word.
                            a = format == 3 ? g : 255;
                        }
                        else if (format <= 3 && (bp[0x52] & copy::Intensity) != 0)
                            r = uint32_t(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
                        StoreCopyTexel(out, y * tile.width + x, format, r, g, b, a);
                    }
            }
        ClearAfterCopy(efb, bp, sourceWidth, sourceHeight);
        return true;
    }

    SampledCopy SampledCopyOf(const uint32_t bp[256])
    {
        const uint32_t format = ((bp[0x52] >> 4) & 7) | (((bp[0x52] >> 3) & 1) << 3);
        const uint32_t left = bp[0x49] & 1023, top = (bp[0x49] >> 10) & 1023;
        if ((bp[0x52] & copy::ToXfb) != 0 || (bp[0x43] & 7) == 3 || format > 6 || left >= EfbWidth || top >= EfbHeight)
            return {};
        const uint32_t step = (bp[0x52] & copy::HalfSize) != 0 ? 2 : 1;
        const uint32_t width = (std::min((bp[0x4A] & 1023) + 1, EfbWidth - left) + step - 1) / step;
        const uint32_t height = (std::min(((bp[0x4A] >> 10) & 1023) + 1, EfbHeight - top) + step - 1) / step;
        const CopyTile tile = TextureCopyTile(format, false);
        const uint32_t rowBytes = ((width + tile.width - 1) / tile.width) * tile.bytes;
        const uint32_t size = rowBytes * ((height + tile.height - 1) / tile.height);
        const uint32_t address = ((bp[0x4B] & 0xFFFFFF) << 5) & 0x1FFFFFFF;
        if ((bp[0x4D] & 1023) * 32 != rowBytes || !InMemory(address | 0x80000000u, size))
            return {};
        return { address, width, height, format, size };
    }

    void XfbToRgba(const uint8_t* yuyv, uint32_t width, uint32_t height, uint32_t stride, uint8_t* rgba)
    {
        for (uint32_t row = 0; row < height; row++)
        {
            const uint8_t* in = yuyv + row * stride;
            uint8_t* out = rgba + size_t(row) * width * 4;
            for (uint32_t x = 0; x + 1 < width; x += 2)
            {
                const int32_t d = int32_t(in[2 * x + 1]) - 128, e = int32_t(in[2 * x + 3]) - 128;
                for (uint32_t i = 0; i < 2; i++)
                {
                    const int32_t c = 298 * (int32_t(in[2 * x + 2 * i]) - 16);
                    uint8_t* pixel = out + 4 * (x + i);
                    pixel[0] = Clamp8((c + 409 * e + 128) >> 8);
                    pixel[1] = Clamp8((c - 100 * d - 208 * e + 128) >> 8);
                    pixel[2] = Clamp8((c + 516 * d + 128) >> 8);
                    pixel[3] = 255;
                }
            }
        }
    }
}
