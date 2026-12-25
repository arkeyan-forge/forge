// y2r:u: the program hands over its planes, the output buffer and the format, then starts a conversion; the host
// converts the whole frame at once, so it is never busy and the end event is signalled at the start.
#include "y2r.h"
#include "ipc.h"
#include "services.h"
#include <algorithm>
#include <cstdlib>

namespace ctr
{
    void Y2rStandard(Y2rSetup& setup, uint32_t index)
    {
        // Y, V->R, V->G, U->G, U->B, and the offsets that take Y from 16 (video range) and U, V from 128.
        static constexpr int32_t Standards[4][8] = {
            { 256, 359, 183, 88, 454, -45952, 34688, -58112 },
            { 256, 403, 120, 48, 475, -51584, 21504, -60800 },
            { 298, 409, 208, 100, 516, -57120, 34656, -70816 },
            { 298, 459, 136, 55, 541, -63520, 19680, -74016 },
        };
        std::copy_n(Standards[index & 3], 8, setup.coefficients);
    }

    void Y2rConvert(const Y2rSetup& setup, uint8_t* base)
    {
        const uint32_t width = setup.width, lines = setup.lines;
        const unsigned bytes = setup.output == 0 ? 4 : setup.output == 1 ? 3 : 2;
        const int32_t* c = setup.coefficients;
        auto read = [base](const Y2rBuffer& buffer, uint32_t i) { return int32_t(base[buffer.At(i)]); };
        for (uint32_t y = 0; y < lines; y++)
            for (uint32_t x = 0; x < width; x++)
            {
                int32_t luma, u, v;
                if (setup.input == 4)
                {
                    const uint32_t pair = (y * width + (x & ~1u)) * 2;
                    luma = read(setup.yuyv, pair + (x & 1) * 2);
                    u = read(setup.yuyv, pair + 1);
                    v = read(setup.yuyv, pair + 3);
                }
                else
                {
                    const uint32_t chroma = (setup.input == 1 ? y / 2 : y) * (width / 2) + x / 2;
                    luma = read(setup.y, y * width + x);
                    u = read(setup.u, chroma);
                    v = read(setup.v, chroma);
                }
                auto clamp = [](int32_t value) { return uint32_t(std::clamp((value + 128) >> 8, 0, 255)); };
                const uint32_t r = clamp(c[0] * luma + c[1] * v + c[5]);
                const uint32_t g = clamp(c[0] * luma - c[2] * v - c[3] * u + c[6]);
                const uint32_t b = clamp(c[0] * luma + c[4] * u + c[7]);
                uint32_t pixel = y * width + x;
                if (setup.alignment == 1) // 8x8 tiles, each in Z order
                {
                    pixel = (y / 8 * (width / 8) + x / 8) * 64;
                    for (unsigned bit = 0; bit < 3; bit++)
                        pixel |= (x >> bit & 1) << (bit * 2) | (y >> bit & 1) << (bit * 2 + 1);
                }
                uint32_t value = setup.output == 0   ? setup.alpha | b << 8 | g << 16 | r << 24
                                 : setup.output == 1 ? b | g << 8 | r << 16
                                 : setup.output == 2
                                     ? (r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (setup.alpha >> 7)
                                     : (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3);
                for (unsigned i = 0; i < bytes; i++, value >>= 8)
                    base[setup.out.At(pixel * bytes + i)] = uint8_t(value);
            }
    }

    namespace
    {
        class Converter : public StubService
        {
        public:
            explicit Converter(Kernel& kernel) : StubService("y2r:u"), m_end(kernel.NewEvent(ResetType::OneShot))
            {
                Y2rStandard(m_setup, 0);
            }

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                // The unit and the gap are halfwords: Racing leaves junk in the gap's top half.
                auto buffer = [&ipc] {
                    return Y2rBuffer{ ipc.Word(1), ipc.Word(2), ipc.Word(3) & 0xFFFF, ipc.Word(4) & 0xFFFF };
                };
                switch (ipc.Command())
                {
                case 0x0001: // SetInputFormat
                    m_setup.input = ipc.Word(1);
                    break;
                case 0x0003: // SetOutputFormat
                    m_setup.output = ipc.Word(1);
                    break;
                case 0x0007: // SetBlockAlignment
                    m_setup.alignment = ipc.Word(1);
                    break;
                case 0x000D: // SetTransferEndInterrupt
                    m_interrupt = ipc.Word(1) != 0;
                    break;
                case 0x000F: // GetTransferEndEvent
                    ipc.Reply(Success, {}, { Ipc::CopyHandles(1), kernel.Add(m_end) });
                    return;
                case 0x0010: // SetSendingY(address, size, unit, gap, process)
                    m_setup.y = buffer();
                    break;
                case 0x0011: m_setup.u = buffer(); break;
                case 0x0012: m_setup.v = buffer(); break;
                case 0x0013: m_setup.yuyv = buffer(); break;
                case 0x0018: // SetReceiving(address, size, unit, gap, process)
                    m_setup.out = buffer();
                    break;
                case 0x001A: // SetInputLineWidth
                    m_setup.width = ipc.Word(1);
                    break;
                case 0x001C: // SetInputLines
                    m_setup.lines = ipc.Word(1);
                    break;
                case 0x0020: // SetStandardCoefficient
                    Y2rStandard(m_setup, ipc.Word(1));
                    break;
                case 0x0022: // SetAlpha
                    m_setup.alpha = ipc.Word(1);
                    break;
                case 0x0026: // StartConversion
                    Kernel::Log("y2r: %ux%u, input %u, output %u, alignment %u, to %08X (%u bytes, unit %u, gap %u)",
                        m_setup.width, m_setup.lines, m_setup.input, m_setup.output, m_setup.alignment,
                        m_setup.out.address, m_setup.out.size, m_setup.out.unit, m_setup.out.gap);
                    // Racing sends a 16x2 frame from addresses 0 and 0xF0 once: nothing the program mapped, skipped.
                    if ((m_setup.input == 4 ? m_setup.yuyv.address >= CodeBase
                                            : m_setup.y.address >= CodeBase && m_setup.u.address >= CodeBase &&
                                                  m_setup.v.address >= CodeBase) &&
                        m_setup.out.address >= CodeBase && (m_setup.input <= 1 || m_setup.input == 4))
                        Y2rConvert(m_setup, ipc.Base());
                    if (m_interrupt)
                        kernel.Signal(*m_end);
                    break;
                case 0x0005: // SetRotation: none used yet
                case 0x0027: // StopConversion
                case 0x0028: // IsBusyConversion: never
                case 0x002B: // DriverInitialize
                case 0x002C: // DriverFinalize
                    break;
                default: Unknown(ipc); return;
                }
                ipc.Reply(Success,
                    ipc.Command() == 0x0028 ? std::initializer_list<uint32_t>{ 0 } : std::initializer_list<uint32_t>{});
            }

        private:
            Y2rSetup m_setup;
            std::shared_ptr<Event> m_end;
            bool m_interrupt = false;
        };
    }

    std::shared_ptr<Service> MakeY2r(Kernel& kernel, Host&, const std::string& name)
    {
        return name == "y2r:u" ? std::make_shared<Converter>(kernel) : nullptr;
    }
}
