#pragma once
#include <algorithm>
#include <cstdint>

namespace gpu
{
    // How long the draws of one frame may wait, in all, for pipelines built in the background. Past it a draw whose
    // pipeline is not built yet is skipped: a burst of new effects shows a few frames late instead of freezing.
    class PipelineWaitBudget
    {
    public:
        explicit PipelineWaitBudget(uint64_t perFrameNs) : m_perFrame(perFrameNs), m_left(perFrameNs) {}
        uint64_t Left() const { return m_left; }
        void Spend(uint64_t ns) { m_left -= std::min(m_left, ns); }
        void NewFrame() { m_left = m_perFrame; }

    private:
        uint64_t m_perFrame, m_left;
    };
}
