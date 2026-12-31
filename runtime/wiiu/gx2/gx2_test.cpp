#include "wiiu/gx2/commands.h"
#include "wiiu/gx2/flip_queue.h"
#include "wiiu/gx2/same_picture.h"
#include "wiiu/gx2/vertex_format.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace wiiu::gx2;

static int g_failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                            \
            g_failures++;                                                                                              \
        }                                                                                                              \
    while (false)

static void Lists()
{
    alignas(32) uint32_t list[64], copy[64];
    memset(list, 0xAA, sizeof(list));
    Recorder recorder;
    recorder.Begin(reinterpret_cast<uint8_t*>(list), 128);
    const uint32_t draw[] = { Header(Op::Draw, Primitive::Quads, 3), 4, 8, 1 };
    const uint32_t blend[] = { Header(Op::BlendControl, 2, 1), 77 };
    CHECK(recorder.Active() && recorder.Write(draw, 4) && recorder.Write(blend, 2));
    const uint32_t bytes = recorder.End();
    CHECK(bytes == 32 && !recorder.Active());

    // Copied into a second list, it reads the same.
    recorder.Begin(reinterpret_cast<uint8_t*>(copy), sizeof(copy));
    CHECK(recorder.Write(list, bytes / 4) && recorder.Write(blend, 2));
    const uint32_t copied = recorder.End();
    CHECK(copied == 64);
    uint32_t draws = 0, blends = 0;
    CHECK(ForEachCommand(reinterpret_cast<uint8_t*>(copy), copied, [&](uint32_t header, const uint32_t* words) {
        if (OpOf(header) == Op::Draw)
            draws += ExtraOf(header) == Primitive::Quads && WordsOf(header) == 3 && words[1] == 8;
        else
            blends += OpOf(header) == Op::BlendControl && ExtraOf(header) == 2 && words[0] == 77;
    }));
    CHECK(draws == 1 && blends == 2);

    // Full: nothing past the capacity, and no command cut in two.
    memset(copy, 0xAA, sizeof(copy));
    recorder.Begin(reinterpret_cast<uint8_t*>(copy), 32);
    CHECK(recorder.Write(draw, 4) && recorder.Write(draw, 4) && !recorder.Write(blend, 2));
    CHECK(recorder.End() == 32 && copy[8] == 0xAAAAAAAA);
    // Words that are no list of ours, or a torn one.
    const auto none = [](uint32_t, const uint32_t*) {};
    const uint32_t foreign[] = { 0xC0016900, 1, 2, 3 };
    CHECK(!ForEachCommand(reinterpret_cast<const uint8_t*>(foreign), 16, none));
    CHECK(!ForEachCommand(reinterpret_cast<const uint8_t*>(draw), 12, none));
}

static void HardwareLists()
{
    // Depth from 0 to w over the range 0.25 to 0.75, then the clip control with its "0 to w" bit.
    const uint8_t list[] = { 0xC0, 2, 0x69, 0, 0, 0, 1, 0x13, 0x3F, 0, 0, 0, 0x3E, 0x80, 0, 0, 0xC0, 1, 0x69, 0, 0, 0,
        2, 4, 1, 8, 0, 0 };
    uint32_t seen = 0;
    CHECK(ForEachRegister(list, sizeof(list), [&](uint32_t number, uint32_t value) {
        seen += number == hardware::DepthScale && value == 0x3F000000;
        seen += number == hardware::DepthOffset && value == 0x3E800000;
        seen += number == hardware::ClipControl && hardware::ClipBits(value) == (1 | 2 | 4);
    }));
    CHECK(seen == 3);
    CHECK(hardware::ClipBits(0) == (1 | 2) && hardware::ClipBits(1 << 22) == 2 && hardware::ClipBits(1 << 26) == 1);
    // Torn, empty, or a list of ours.
    const auto none = [](uint32_t, uint32_t) {};
    CHECK(!ForEachRegister(list, 12, none) && !ForEachRegister(list, 0, none));
    const uint32_t ours[] = { Header(Op::BlendControl, 2, 1), 77 };
    CHECK(!ForEachRegister(reinterpret_cast<const uint8_t*>(ours), sizeof(ours), none));
}

static void Packing()
{
    const BlendControl blend{ 4, 20, 4, 1, 1, 18, 3 };
    const BlendControl b = BlendControl::Unpack(blend.Pack());
    CHECK(memcmp(&b, &blend, sizeof(b)) == 0);
    const DepthStencil depth{ 1, 0, 6, 1, 1, 7, 1, 2, 3, 4, 5, 6, 7 };
    const DepthStencil d = DepthStencil::Unpack(depth.Pack());
    CHECK(memcmp(&d, &depth, sizeof(d)) == 0);
    const PolygonControl polygon{ 1, 0, 1, 1, 2, 1, 1, 0, 1 };
    const PolygonControl p = PolygonControl::Unpack(polygon.Pack());
    CHECK(memcmp(&p, &polygon, sizeof(p)) == 0);

    Interner<uint64_t> numbers;
    CHECK(numbers.Add(5) == 1 && numbers.Add(9) == 2 && numbers.Add(5) == 1 && numbers.Get(2) == 9);
    for (uint64_t i = 100; i < 1100; i++)
        numbers.Add(i);
    CHECK(numbers.Count() == 1002 && numbers.Get(numbers.Add(777)) == 777);
}

static void Primitives()
{
    std::vector<uint32_t> out;
    ExpandIndices(Primitive::Quads, { 0, 1, 2, 3, 4, 5, 6, 7 }, out);
    CHECK((out == std::vector<uint32_t>{ 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 }));
    ExpandIndices(Primitive::TriangleFan, { 5, 6, 7, 8 }, out);
    CHECK((out == std::vector<uint32_t>{ 5, 6, 7, 5, 7, 8 }));
    ExpandIndices(Primitive::QuadStrip, { 10, 11, 12, 13, 14, 15 }, out);
    CHECK((out == std::vector<uint32_t>{ 10, 11, 13, 10, 13, 12, 12, 13, 15, 12, 15, 14 }));
    CHECK(NeedsExpansion(Primitive::Quads) && !NeedsExpansion(Primitive::TriangleStrip));

    const uint8_t memory[] = { 0x01, 0x02, 0x00, 0x03 };
    std::vector<uint32_t> indices;
    ReadIndices(4, memory, 2, indices);
    CHECK((indices == std::vector<uint32_t>{ 0x102, 3 }));
    ReadIndices(0, memory, 2, indices);
    CHECK((indices == std::vector<uint32_t>{ 0x201, 0x300 }));
    ReadIndices(9, memory, 1, indices);
    CHECK((indices == std::vector<uint32_t>{ 0x01020003 }));
}

static float HostFloat(const uint8_t* at)
{
    float value;
    memcpy(&value, at, 4);
    return value;
}

static void Vertices()
{
    constexpr uint32_t Xyzw = 0x00010203;
    // Two vertices of 20 bytes: position (three floats), colour (four bytes), bone indices (four bytes).
    const uint8_t source[40] = { 0x3F, 0x80, 0, 0, 0x40, 0, 0, 0, 0xC0, 0x40, 0, 0, 255, 0, 51, 102, 1, 2, 3, 200, //
        0x41, 0x20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 9, 8, 7, 6 };
    const std::vector<Attribute> attributes{ { 0, 0, 0, 0x811, 0, 0, 0x00010205, 3 },
        { 1, 0, 12, 0x00A, 0, 0, Xyzw, 3 }, { 2, 0, 16, 0x10A, 0, 0, Xyzw, 3 }, { 16, 15, 0, 0x813, 1, 1, Xyzw, 3 } };
    const std::vector<StreamLayout> layouts = BuildLayouts(attributes);
    CHECK(layouts.size() == 2);
    if (layouts.size() != 2)
        return;
    const StreamLayout& stream = layouts[0];
    CHECK(!stream.perInstance && stream.buffer == 0 && stream.attributes.size() == 3);
    CHECK(layouts[1].perInstance && layouts[1].buffer == 15 && layouts[1].attributes[0].source.location == 16);
    std::vector<uint8_t> host(size_t(stream.hostStride) * 2);
    ConvertVertices(stream, source, sizeof(source), 20, 2, host.data());
    const uint8_t* second = host.data() + stream.hostStride;
    const uint32_t position = stream.attributes[0].hostOffset;
    CHECK(HostFloat(host.data() + position) == 1.0f && HostFloat(host.data() + position + 8) == -3.0f);
    CHECK(HostFloat(second + position) == 10.0f);
    // Integers by value, whatever the host format.
    CHECK(IsInteger(0x10A) && IsInteger(0x30A) && !IsInteger(0x00A) && !IsInteger(0x90A) && !IsInteger(0x811));
    float bones[4], colour[4];
    ReadAttribute(attributes[2], source + 16, bones);
    CHECK(bones[0] == 1.0f && bones[3] == 200.0f);
    ReadAttribute(attributes[1], source + 12, colour);
    CHECK(colour[0] == 1.0f && colour[1] == 0.0f && std::abs(colour[2] - 0.2f) < 1e-6f);
    // Cut short after the second vertex's position, the rest reads zeros, not past the buffer.
    ConvertVertices(stream, source, 32, 20, 2, host.data());
    CHECK(HostFloat(second + position) == 10.0f && HostFloat(second + stream.attributes[1].hostOffset) == 0.0f);
}

static void Flips()
{
    // A game that swaps as soon as at most one swap waits, a millisecond of work a frame.
    constexpr uint64_t Second = 62156250;
    const auto run = [](FlipQueue& flips, uint64_t& now) {
        const uint32_t before = flips.Swaps();
        const uint64_t end = now + 10 * Second;
        while (now < end)
        {
            flips.Update(now);
            if (flips.Flips() + 1 < flips.Swaps())
                now += flips.UntilNextBlank(now);
            else
            {
                flips.Swap(now);
                now += Second / 1000;
            }
        }
        return flips.Swaps() - before;
    };
    const auto isNear = [](uint32_t value, uint32_t expected) {
        return value + 3 >= expected && value <= expected + 3;
    };
    FlipQueue flips(Second);
    uint64_t now = 12345678901234ull;
    for (uint64_t blank : { 1ull, 59ull, 60ull, 123456789ull })
        CHECK(flips.Blank(flips.BlankTime(blank)) == blank && flips.Blank(flips.BlankTime(blank) - 1) == blank - 1);
    flips.SetInterval(2);
    CHECK(isNear(run(flips, now), 300));
    flips.SetFrameRate(60);
    CHECK(isNear(run(flips, now), 600));
    flips.SetFrameRate(120);
    CHECK(isNear(run(flips, now), 1200));
    flips.SetFrameRate(0);
    CHECK(isNear(run(flips, now), 300));
}

static void ScreensAlike()
{
    std::vector<uint32_t> pixels(SamePicture::Pixels);
    const auto fill = [&](uint32_t tv, uint32_t pad) {
        for (size_t i = 0; i < pixels.size(); i++)
            pixels[i] = i % (size_t(SamePicture::Width) * 2) < SamePicture::Width ? tv : pad;
    };
    SamePicture picture;
    CHECK(picture.Same());
    fill(0xFF404040, 0xFF484848); // one picture at two sizes
    for (int i = 0; i < 100; i++)
        picture.Read(pixels);
    CHECK(picture.Same());
    fill(0xFF404040, 0xFFC0A080); // a page of the GamePad's own, once it lasted
    for (int i = 0; i < 7; i++)
        picture.Read(pixels);
    CHECK(picture.Same());
    picture.Read(pixels);
    CHECK(!picture.Same());
    fill(0xFF000000, 0x00000000); // the alpha is nobody's
    for (int i = 0; i < 8; i++)
        picture.Read(pixels);
    CHECK(picture.Same());
    fill(0, ~0u);
    pixels.pop_back(); // not such a pair
    for (int i = 0; i < 20; i++)
        picture.Read(pixels);
    CHECK(picture.Same());
}

int main()
{
    ScreensAlike();
    Lists();
    HardwareLists();
    Packing();
    Primitives();
    Vertices();
    Flips();
    if (g_failures == 0)
        puts("GX2: ok");
    return g_failures != 0;
}
