#pragma once

// GX2 vertex attributes to host vertex data. The console fetches big-endian memory with a byte swap chosen per
// attribute; the host copy holds each attribute in a host format, one interleaved stream per attribute buffer.
// No guest memory and no GPU here (unit tested): the bytes come from gx2/draw.cpp.
#include <plume_render_interface_types.h>
#include <cstdint>
#include <vector>

namespace wiiu::gx2
{
    // GX2AttribStream, as GX2InitFetchShaderEx takes it (0x20 bytes in the guest).
    struct Attribute
    {
        uint32_t location, buffer, offset;
        uint32_t format; // GX2AttribFormat: the element type in bits 0-7, integer 0x100, signed 0x200, float 0x800
        uint32_t indexType; // 0: per vertex, else per instance
        uint32_t divisor;
        uint32_t select; // the four components' sources, x in the top byte: 0-3 x to w, 4 zero, 5 one
        uint32_t endian; // 0 none, 1 in 16-bit units, 2 in 32-bit units, 3 the format's own

        bool operator==(const Attribute&) const = default;
    };

    // The bytes one element of `format` takes in guest memory, 0 when the format is unknown.
    uint32_t AttributeBytes(uint32_t format);

    // Given to the shader as an integer (neither normalised nor scaled to a float).
    inline bool IsInteger(uint32_t format) { return (format & 0x900) == 0x100; }

    // How one attribute is copied: either its bytes swapped (`direct`), or read and written as four floats.
    struct ConvertedAttribute
    {
        Attribute source;
        plume::RenderFormat host;
        uint32_t hostOffset;
        uint32_t hostBytes;
        bool direct;
    };

    // The attributes read from one attribute buffer, converted into one host stream.
    struct StreamLayout
    {
        uint32_t buffer = 0;
        bool perInstance = false;
        uint32_t hostStride = 0;
        std::vector<ConvertedAttribute> attributes;
    };

    // Groups the attributes by buffer and rate. Attributes of an unknown format are left out.
    std::vector<StreamLayout> BuildLayouts(const std::vector<Attribute>& attributes);

    // Four floats of one element, as the console's fetch gives them to the shader (integers by value).
    void ReadAttribute(const Attribute& attribute, const uint8_t* element, float out[4]);

    // `count` vertices of `stride` bytes from `source` (the attribute buffer's memory at the first vertex; `bytes` of
    // it are readable: what lies past reads as zero) into count x hostStride bytes.
    void ConvertVertices(const StreamLayout& layout, const uint8_t* source, uint32_t bytes, uint32_t stride,
        uint32_t count, uint8_t* destination);

    // GX2PrimitiveMode
    namespace Primitive
    {
        enum : uint32_t
        {
            Points = 1,
            Lines = 2,
            LineStrip = 3,
            Triangles = 4,
            TriangleFan = 5,
            TriangleStrip = 6,
            Rects = 0x11,
            LineLoop = 0x12,
            Quads = 0x13,
            QuadStrip = 0x14,
        };
    }

    // The host topology a primitive is drawn with, and whether its vertices are listed again as triangles or lines.
    plume::RenderPrimitiveTopology Topology(uint32_t primitive);
    bool NeedsExpansion(uint32_t primitive);
    // `index(i)` gives the i-th vertex of the draw: the expanded list. Rects: the three corners as one triangle (the
    // fourth corner needs vertex data: ExpandRects).
    void ExpandIndices(uint32_t primitive, const std::vector<uint32_t>& indices, std::vector<uint32_t>& out);

    // GX2IndexType: bit 0 = 32-bit; 0 and 1 are little-endian, 4 and 9 big-endian.
    void ReadIndices(uint32_t type, const uint8_t* source, uint32_t count, std::vector<uint32_t>& out);
    inline bool Indices32(uint32_t type) { return type == 1 || type == 9; }
    inline bool IndicesBigEndian(uint32_t type) { return type >= 4; }
}
