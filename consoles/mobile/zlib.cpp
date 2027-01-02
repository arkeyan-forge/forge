// The system's zlib, which an engine reads its compressed files with: miniz on the host. Each guest z_stream gets a
// host one, by the guest's address; its fields are copied in before each call and back after.
#include "guest.h"
#include <map>
#include <memory>
#include <mutex>

#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.c>

using namespace android;

namespace
{
    // zlib's z_stream on 32-bit ARM.
    struct GuestStream
    {
        uint32_t nextIn, availIn, totalIn, nextOut, availOut, totalOut, message, state, alloc, free, opaque, dataType,
            adler, reserved;
    };
    static_assert(sizeof(GuestStream) == 56);

    struct Stream
    {
        mz_stream host{};
        bool deflating = false;
        int windowBits = 15;
    };
    std::mutex g_mutex;
    std::map<uint32_t, std::unique_ptr<Stream>> g_streams;

    Stream* Find(uint32_t address)
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_streams.find(address);
        return it != g_streams.end() ? it->second.get() : nullptr;
    }
    Stream* Open(uint32_t address, bool deflating)
    {
        auto stream = std::make_unique<Stream>();
        stream->deflating = deflating;
        std::lock_guard lock(g_mutex);
        return (g_streams[address] = std::move(stream)).get();
    }
    void Close(uint32_t address)
    {
        std::lock_guard lock(g_mutex);
        g_streams.erase(address);
    }

    // Runs `step` on the host stream with the guest's buffers, then gives the guest what moved.
    template <typename Step>
    int Run(uint32_t address, Step step)
    {
        Stream* stream = Find(address);
        if (stream == nullptr)
            return MZ_STREAM_ERROR;
        GuestStream* guest = Host<GuestStream>(address);
        mz_stream& host = stream->host;
        host.next_in = guest->availIn != 0 ? Host<unsigned char>(guest->nextIn) : nullptr;
        host.avail_in = guest->availIn;
        host.next_out = guest->availOut != 0 ? Host<unsigned char>(guest->nextOut) : nullptr;
        host.avail_out = guest->availOut;
        const int result = step(host);
        const uint32_t read = guest->availIn - host.avail_in, written = guest->availOut - host.avail_out;
        guest->nextIn += read;
        guest->availIn = host.avail_in;
        guest->totalIn += read;
        guest->nextOut += written;
        guest->availOut = host.avail_out;
        guest->totalOut += written;
        guest->adler = uint32_t(host.adler);
        guest->dataType = uint32_t(host.data_type);
        guest->message = 0;
        return result;
    }
    int Start(uint32_t address, bool deflating, int windowBits, int level = 0, int memoryLevel = 8, int strategy = 0)
    {
        GuestStream* guest = Host<GuestStream>(address);
        Stream* stream = Open(address, deflating);
        stream->windowBits = windowBits;
        const int result = deflating
                               ? mz_deflateInit2(&stream->host, level, MZ_DEFLATED, windowBits, memoryLevel, strategy)
                               : mz_inflateInit2(&stream->host, windowBits);
        if (result != MZ_OK)
        {
            Close(address);
            return result;
        }
        guest->totalIn = guest->totalOut = 0;
        guest->message = 0;
        guest->state = 1; // open: the state itself is the host's
        return MZ_OK;
    }
    int End(uint32_t address)
    {
        Stream* stream = Find(address);
        if (stream == nullptr)
            return MZ_STREAM_ERROR;
        stream->deflating ? mz_deflateEnd(&stream->host) : mz_inflateEnd(&stream->host);
        Close(address);
        Host<GuestStream>(address)->state = 0;
        return MZ_OK;
    }
}

ANDROID_IMPORT(inflateInit_, [](uint32_t stream) { return Start(stream, false, 15); })
ANDROID_IMPORT(inflateInit2_, [](uint32_t stream, int windowBits) { return Start(stream, false, windowBits); })
ANDROID_IMPORT(inflate, [](uint32_t stream, int flush) {
    return Run(stream, [flush](mz_stream& host) { return mz_inflate(&host, flush); });
})
ANDROID_IMPORT(inflateReset, [](uint32_t stream) {
    const Stream* open = Find(stream);
    if (open == nullptr || open->deflating)
        return int(MZ_STREAM_ERROR);
    const int windowBits = open->windowBits;
    End(stream);
    return Start(stream, false, windowBits);
})
ANDROID_IMPORT(inflateEnd, [](uint32_t stream) { return End(stream); })
ANDROID_IMPORT(deflateInit2_, [](uint32_t stream, int level, int, int windowBits, int memoryLevel, int strategy) {
    return Start(stream, true, windowBits, level, memoryLevel, strategy);
})
ANDROID_IMPORT(deflate, [](uint32_t stream, int flush) {
    return Run(stream, [flush](mz_stream& host) { return mz_deflate(&host, flush); });
})
ANDROID_IMPORT(deflateReset, [](uint32_t stream) {
    Stream* open = Find(stream);
    if (open == nullptr || !open->deflating)
        return int(MZ_STREAM_ERROR);
    Host<GuestStream>(stream)->totalIn = Host<GuestStream>(stream)->totalOut = 0;
    return mz_deflateReset(&open->host);
})
ANDROID_IMPORT(deflateEnd, [](uint32_t stream) { return End(stream); })
ANDROID_IMPORT(crc32, [](uint32_t crc, const uint8_t* data, uint32_t size) {
    return data != nullptr ? uint32_t(mz_crc32(crc, data, size)) : 0u;
})
