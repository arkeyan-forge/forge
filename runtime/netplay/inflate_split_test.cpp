// The input each inflate call takes, the same on every computer (#347). SSA inflates its levels and screens 16 KB of
// output at a time and keeps next_in and avail_in, so that amount is game state: macOS's zlib took another amount than
// Windows' miniz and an online session went apart while loading the frontend. inflate.cpp now uses miniz everywhere;
// tools/ci/run.sh runs this on arm64 macOS and on x86-64 Linux and Windows: the amounts below are the same on all three.
// ./ArkeyanInflateSplitTest
#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.c>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

int main()
{
    // 256 KB of words drawn from a small list: compressible like the game's packages, with long and short matches.
    static const char* const words[] = { "level", "texture ", "Spyro", "portal", "\x01\x02\x03", "mission.str ", "0000",
        "camera", "\xff\xfe", "ui ", "a", "global" };
    std::vector<uint8_t> data;
    uint32_t seed = 347;
    while (data.size() < 256 * 1024)
    {
        seed = seed * 1103515245u + 12345u;
        const char* word = words[(seed >> 16) % (sizeof(words) / sizeof(words[0]))];
        data.insert(data.end(), word, word + strlen(word));
    }
    data.resize(256 * 1024);

    mz_ulong packedSize = mz_compressBound(mz_ulong(data.size()));
    std::vector<uint8_t> packed(packedSize);
    if (mz_compress2(packed.data(), &packedSize, data.data(), mz_ulong(data.size()), 6) != MZ_OK)
    {
        fprintf(stderr, "FAIL compress\n");
        return 1;
    }

    mz_stream stream{};
    mz_inflateInit(&stream);
    stream.next_in = packed.data();
    stream.avail_in = unsigned(packedSize);
    std::vector<uint8_t> out;
    std::vector<unsigned> taken;
    int result = MZ_OK;
    while (result == MZ_OK && taken.size() < 64)
    {
        uint8_t chunk[16384];
        stream.next_out = chunk;
        stream.avail_out = sizeof(chunk);
        const unsigned before = stream.avail_in;
        result = mz_inflate(&stream, MZ_NO_FLUSH);
        taken.push_back(before - stream.avail_in);
        out.insert(out.end(), chunk, chunk + (sizeof(chunk) - stream.avail_out));
    }
    mz_inflateEnd(&stream);

    printf("packed %lu bytes, taken per call:", static_cast<unsigned long>(packedSize));
    for (unsigned n : taken)
        printf(" %u", n);
    printf("\n");

    int failures = 0;
    auto check = [&](bool condition, const char* what) {
        if (!condition)
        {
            fprintf(stderr, "FAIL %s\n", what);
            ++failures;
        }
    };
    check(result == MZ_STREAM_END && out == data, "the stream inflates back to the data");
    static const std::vector<unsigned> expected = { 5551, 0, 5160, 0, 5180, 0, 5252, 0, 5215, 0, 5207, 0, 5249, 0, 5192,
        0 };
    check(packedSize == 42006, "the same packed size on every computer");
    check(taken == expected, "each inflate call takes the same input on every computer");
    printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
