#pragma once

// Just enough of Metal's shading language, and of XenosRecomp's shader_common.h, in C++ to run a translated shader's
// Metal version on the CPU (latte_test.cpp). A texture gives back the coordinates it is read at.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace metalcpu
{
    using uint = uint32_t;
    using ulong = uint64_t;
    using std::ceil;
    using std::exp2;
    using std::floor;
    using std::log2;
    using std::max;
    using std::min;
    using std::sqrt;
    using std::trunc;

    struct float2
    {
        float x = 0, y = 0;
        float2() = default;
        float2(float a, float b) : x(a), y(b) {}
    };
    inline float2 operator*(float2 a, float2 b) { return { a.x * b.x, a.y * b.y }; }
    inline float2 operator*(float2 a, float b) { return { a.x * b, a.y * b }; }
    inline float2 operator/(float2 a, float b) { return { a.x / b, a.y / b }; }
    inline float2 operator+(float2 a, float2 b) { return { a.x + b.x, a.y + b.y }; }

    struct float3
    {
        float x = 0, y = 0, z = 0;
        float3() = default;
        float3(float a, float b, float c) : x(a), y(b), z(c) {}
    };

    struct float4
    {
        union
        {
            struct
            {
                float x, y, z, w;
            };
            struct
            {
                float2 xy, zw;
            };
        };
        float4() : x(0), y(0), z(0), w(0) {}
        float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
        float4(float2 a, float2 b) : xy(a), zw(b) {}
        float4(const float4& other) { memcpy(static_cast<void*>(this), &other, sizeof(*this)); } // integers' bits too
        float4& operator=(const float4& other)
        {
            memmove(static_cast<void*>(this), &other, sizeof(*this));
            return *this;
        }
    };
    struct int2
    {
        int x = 0, y = 0;
        int2(int a, int b) : x(a), y(b) {}
    };
    struct int4
    {
        int x = 0, y = 0, z = 0, w = 0;
        int4() = default;
        int4(int a, int b, int c, int d) : x(a), y(b), z(c), w(d) {}
        explicit int4(const float4& from) : int4(int(from.x), int(from.y), int(from.z), int(from.w)) {}
    };

    template <typename To, typename From>
    To as_type(From from)
    {
        static_assert(sizeof(To) == sizeof(From));
        To to{};
        memcpy(static_cast<void*>(&to), &from, sizeof(to));
        return to;
    }

    template <typename T>
    T clamp(T value, T low, T high)
    {
        return min(max(value, low), high);
    }
    inline float saturate(float value) { return clamp(value, 0.0f, 1.0f); }
    inline float frac(float value) { return value - floor(value); }
    inline float rint(float value) { return std::nearbyint(value); }
    inline float sin(float value) { return std::sin(value); }
    inline float cos(float value) { return std::cos(value); }
    inline float abs(float value) { return std::fabs(value); }
    inline float3 abs(float3 value) { return { abs(value.x), abs(value.y), abs(value.z) }; }
    inline float dot(const float4& a, const float4& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
    inline float4 dfdx(const float4&) { return {}; }
    inline float4 dfdy(const float4&) { return {}; }

    inline bool g_discarded = false;
    inline void discard_fragment() { g_discarded = true; }

    struct bias
    {
        float value;
        explicit bias(float by) : value(by) {}
    };
    struct level
    {
        float value;
        explicit level(float at) : value(at) {}
    };
    struct Sampler
    {};
    struct Texture
    {
        float number = 0.0f;
        float4 sample(Sampler, float2 at, bias by) const { return { at.x, at.y, number, by.value }; }
        float4 sample(Sampler, float2 at, level of) const { return { at.x, at.y, number, of.value }; }
        // As if the texture were 10 texels wide and high.
        float4 sample(Sampler s, float2 at, level of, int2 by) const { return sample(s, Moved(at, by), of); }
        float4 sample(Sampler, float3 at, bias by) const { return { at.x, at.y, at.z, by.value }; }
        float4 sample(Sampler, float3 at, level of) const { return { at.x, at.y, at.z, of.value }; }
        struct Gathered
        {
            float4 zxyw;
        };
        Gathered gather(Sampler, float2 at) const { return { { number, at.x, at.y, 1.0f } }; }
        Gathered gather(Sampler s, float2 at, int2 by) const { return gather(s, Moved(at, by)); }
        static float2 Moved(float2 at, int2 by) { return at + float2(float(by.x) / 10, float(by.y) / 10); }
    };
    struct Texture2DDescriptorHeap
    {
        Texture tex;
    };
    using Texture3DDescriptorHeap = Texture2DDescriptorHeap;
    using TextureCubeDescriptorHeap = Texture2DDescriptorHeap;
    struct SamplerDescriptorHeap
    {
        Sampler samp;
    };

    struct PushConstants
    {
        ulong VertexShaderConstants, PixelShaderConstants, SharedConstants;
    };
    inline float4 snapToEdge(const float4& position, float2) { return position; }
    inline uint g_specConstants = 0;
    inline uint g_SpecConstants() { return g_specConstants; }
}

#define constant const
#define device const
#define SPEC_CONSTANT_ALPHA_TEST 2u
#define SHARED_CONSTANT(TYPE, OFFSET) (*(reinterpret_cast<device TYPE*>(g_PushConstants.SharedConstants + (OFFSET))))
#define g_Booleans SHARED_CONSTANT(uint, 256)
#define g_SwappedTexcoords SHARED_CONSTANT(uint, 260)
#define g_HalfPixelOffset SHARED_CONSTANT(float2, 264)
#define g_AlphaThreshold SHARED_CONSTANT(float, 272)
#define g_PositionScale SHARED_CONSTANT(float2, 280)
#define g_ResolutionScale SHARED_CONSTANT(float, 300)
#define g_MipBias SHARED_CONSTANT(float, 316)
#define g_EdgeSnap SHARED_CONSTANT(float2, 360)
#define __air__
