// An online peer's datagrams (netplay/protocol.h): any bytes, as received, then the same bytes sealed with the
// session's header and tag, so the payload parser behind the authentication is reached too.
#include "netplay/protocol.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    using namespace netplay;
    static const Key key = PasswordKey("fuzz");
    const std::span<const uint8_t> input(data, size);
    Packet packet;
    uint64_t dropped = 0, rejected = 0;
    DecodePacket(input, key, packet, dropped, &rejected);
    DecodeHello(input, key, packet, dropped, &rejected);
    Nonce joiner{};
    DecodeRefusal(input, joiner, dropped);

    // input[0]: the cipher; input[1]: the packet type; the rest: sequence, ack and payload.
    Datagram sealed{};
    const size_t total = 16 + (size < 2 ? 0 : size - 2) + 16;
    if (size < 2 || total < 48 || total > sealed.bytes.size())
        return 0;
    memcpy(sealed.bytes.data(), "SKYNET01", 8);
    sealed.bytes[8] = uint8_t(ProtocolVersion);
    sealed.bytes[9] = uint8_t(ProtocolVersion >> 8);
    sealed.bytes[10] = data[1];
    sealed.bytes[12] = uint8_t(total);
    sealed.bytes[13] = uint8_t(total >> 8);
    std::copy(data + 2, data + size, sealed.bytes.begin() + 16);
    const Key tag = Tag(std::span(sealed.bytes).first(total - 16), key);
    std::copy(tag.begin(), tag.end(), sealed.bytes.begin() + std::ptrdiff_t(total - 16));
    sealed.size = uint16_t(total);
    const Cipher cipher = Cipher(data[0] % 3);
    if (DecodePacket(sealed.View(), key, packet, dropped, &rejected, cipher))
    {
        // What the parser accepts, the encoder takes back (unused flag bits may differ, so the bytes are not compared).
        Datagram again{};
        if (!EncodePacket(packet, key, again, cipher))
            abort();
    }
    return 0;
}
