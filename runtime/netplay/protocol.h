#pragma once

#include "netplay/inputs.h"
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace netplay
{
    inline constexpr uint16_t ProtocolVersion = 6;
    // 15 frames cover a round trip of about 470 ms at 60 FPS.
    inline constexpr uint32_t MaxInputDelay = 15;
    // Every Frames packet resends the frames the other side has not acknowledged yet. An acknowledgement takes a whole
    // round trip, so this caps the round trip a game keeps its pace over: 32 frames are about 530 ms at 60 FPS.
    inline constexpr uint32_t MaxFramesInFlight = 32;
    using Key = std::array<uint8_t, 16>;
    using Nonce = std::array<uint8_t, 16>;
    enum class PacketType : uint8_t
    {
        Hello = 1,
        Ping,
        Pong,
        Ready,
        Frames,
        End,
        Event,
        BlockList,
        BlockData,
        BlockRequest,
        RepairResult,
        Refused
    };
    enum class EndReason : uint8_t
    {
        None,
        Protocol,
        Game,
        Image,
        Runtime,
        Platform,
        Fps,
        Seats,
        Timeout,
        Desync,
        Quit,
        Transport,
        Invalid,
        Password
    };
    const char* ReasonText(EndReason reason);
    struct Hello
    {
        std::array<char, 64> game{}, image{};
        std::array<char, 32> runtime{}, platform{};
        uint32_t fps = 30;
        uint16_t protocol = ProtocolVersion;
        Nonce nonce{}, echo{};
        bool crossPlatform = false, host = false;
    };
    Hello MakeHello(std::string_view game, std::string_view image, std::string_view runtime, std::string_view platform,
        uint32_t fps, bool crossPlatform, bool host);
    EndReason CompareHello(const Hello& local, const Hello& remote);
    inline constexpr size_t MaxFrameEvents = 32;
    struct PortalEvent
    {
        uint64_t sequence = 0, frame = 0, figure = 0;
        uint8_t slot = 0;
        bool hasDump = false, last = false;
        std::array<uint8_t, 1024> dump{};
    };
    struct EventBatch
    {
        std::array<PortalEvent, MaxFrameEvents> events{};
        size_t count = 0;
    };
    struct FrameEvents
    {
        std::array<EventBatch, 2> players{};
    };
    inline bool SeatAllowed(bool host, uint8_t player) { return player <= 2 && (host ? player != 2 : player == 2); }
    struct FramePad
    {
        uint64_t frame = UINT64_MAX;
        Pad pad{};
        uint64_t events = 0;
    };
    enum class RepairStream : uint8_t
    {
        List = 1,
        Data
    };
    enum class RepairPhase : uint8_t
    {
        Verify = 1,
        Commit,
        Ack
    };
    inline constexpr uint32_t RepairChunkBytes = 1024;
    inline constexpr uint32_t MaxRepairBlocks = 64;
    inline constexpr uint32_t MaxBlockListBytes = 4 + (1u << 20) * 16;
    inline constexpr uint32_t MaxBlockDataBytes = 4 + MaxRepairBlocks * (8 + 65536);
    struct RepairChunk
    {
        uint32_t total = 0, index = 0;
        uint16_t size = 0;
        std::array<uint8_t, RepairChunkBytes> bytes{};
    };
    struct Packet
    {
        PacketType type = PacketType::Hello;
        uint64_t sequence = 0, ack = 0, value = 0, hashFrame = 0, hash = 0;
        uint64_t digest = 0; // Frames: the host-side state at the checkpoint (hashFrame), beside its memory hash
        Hello hello{};
        std::array<FramePad, MaxFramesInFlight> pads{};
        uint8_t count = 0;
        bool menuOpen = false;
        uint8_t pace = 0; // the sender's own pace check of its last three seconds, a SlowPc
        uint64_t eventAck = 0;
        PortalEvent event{};
        EndReason reason = EndReason::None;
        RepairChunk chunk{};
        RepairStream stream = RepairStream::List;
        RepairPhase phase = RepairPhase::Verify;
    };
    struct Datagram
    {
        std::array<uint8_t, 1200> bytes{};
        uint16_t size = 0;
        std::span<const uint8_t> View() const { return { bytes.data(), size }; }
    };
    Key Tag(std::span<const uint8_t> bytes, const Key& key);
    Key PasswordKey(std::string_view password);
    Key SessionKey(const Key& password, const Nonce& host, const Nonce& join);
    Key HelloKey(const Key& password, const Hello& hello);
    // Eight digits both games write in their logs, to put two players' logs side by side. Made from the two hellos'
    // random numbers alone, which travel in the clear: nothing of the room's code or password is in it.
    std::string LogMark(const Nonce& host, const Nonce& join);
    // What a hello says of its game, in one line for the log. The other player's bytes: no letter that a version or a
    // system does not have.
    std::string DescribeHello(const Hello& hello);
    bool DecodeHello(std::span<const uint8_t> bytes, const Key& password, Packet& packet, uint64_t& dropped,
        uint64_t* rejected = nullptr);
    // A session's packets after the hellos are encrypted (ChaCha20, a key per session from its key, the nonce from the
    // sender's side and the packet's sequence), then tagged: the tag covers the ciphertext and is checked first.
    enum class Cipher : uint8_t
    {
        None, // the hellos, and the protocol's tests of the plain layout
        FromHost,
        FromGuest,
    };
    bool EncodePacket(const Packet& packet, const Key& key, Datagram& bytes, Cipher cipher = Cipher::None);
    bool DecodePacket(std::span<const uint8_t> bytes, const Key& key, Packet& packet, uint64_t& dropped,
        uint64_t* rejected = nullptr, Cipher cipher = Cipher::None);
    // A host's answer to a hello whose tag fails (another password), so the joiner need not wait for the timeout. It is
    // tagged with the joiner's own nonce, never with anything from the password: it gives no guess to check offline,
    // and only someone who saw the hello can make one.
    bool EncodeRefusal(std::span<const uint8_t> hello, Datagram& bytes);
    bool DecodeRefusal(std::span<const uint8_t> bytes, const Nonce& joiner, uint64_t& dropped);
    uint32_t ChooseDelay(uint64_t roundTripMs, uint32_t fps);
}
