#pragma once

#include "netplay/session.h"
#include <utility>
#include <vector>

namespace netplay
{
    struct NetSim
    {
        uint32_t delayMs = 0, jitterMs = 0;
        double lossPercent = 0, duplicatePercent = 0;
        std::vector<std::pair<uint64_t, uint64_t>> cutsMs;
        // An uplink of rateKbps (each datagram counts 28 more bytes, its IPv4 and UDP headers) behind a router queue
        // of queueMs: what does not fit in the queue is dropped (0: no limit).
        uint32_t rateKbps = 0, queueMs = 500;
        // Every burstEveryMs from the opening, burstMs of burstPercent loss.
        uint64_t burstEveryMs = 0, burstMs = 0;
        double burstPercent = 0;
        uint64_t seed = 0;
    };

    bool ParseNetSim(std::string_view text, NetSim& sim, std::string& error);
    std::unique_ptr<Transport> SimulateNetwork(
        std::unique_ptr<Transport> inner, NetSim sim, std::function<uint64_t()> nowMs);
}
