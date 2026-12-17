#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace netplay
{
    // One online cost, frame by frame (ARKEYAN_NETPLAY_COST, the `[netplay] cost:` line): the last Frames samples in
    // a buffer made once, so the frame path never allocates.
    struct CostSeries
    {
        static constexpr size_t Frames = 1 << 16; // 18 minutes at 60 FPS
        std::vector<float> samples = std::vector<float>(Frames);
        size_t count = 0;
        float max = 0;

        void Add(float value)
        {
            samples[count++ % Frames] = value;
            max = std::max(max, value);
        }

        // The nearest-rank percentile of the kept samples (`fraction` 0.5 for the median); 0 without any.
        float Percentile(double fraction) const
        {
            const size_t kept = std::min(count, Frames);
            if (!kept)
                return 0;
            std::vector<float> sorted(samples.begin(), samples.begin() + ptrdiff_t(kept));
            const size_t rank = std::clamp<size_t>(size_t(std::ceil(fraction * double(kept))), 1, kept);
            std::nth_element(sorted.begin(), sorted.begin() + ptrdiff_t(rank - 1), sorted.end());
            return sorted[rank - 1];
        }
    };
}
