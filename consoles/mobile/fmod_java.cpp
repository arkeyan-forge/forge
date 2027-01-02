// FMOD's Java output, org.fmod.FMODAudioDevice: its thread asks FMOD for each block of samples, as the class's own
// AudioTrack thread does, and the sound device plays them. A game whose Java starts that class (Unity's player does)
// starts this instead.
#include "fmod_java.h"
#include "guest.h"
#include "jni.h"
#include "opensl.h"
#include "platform/platform.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace
{
    using namespace android;

    // FMODAudioDevice.fmodGetInfo's questions.
    constexpr uint32_t SampleRate = 0, BlockLength = 1, BlockCount = 2;

    std::mutex g_mutex;
    std::condition_variable g_taken;
    std::deque<uint8_t> g_samples; // 16-bit stereo, waiting for the device
    size_t g_kept; // how much the thread keeps ahead: FMOD's blocks, as its AudioTrack would hold

    uint32_t Native(const char* method) { return jni::Native(std::string("org/fmod/FMODAudioDevice.") + method); }

    void Run()
    {
        Current().name = "FMODAudioDevice";
        const uint32_t initialise = Native("fmodInitJni()I"), info = Native("fmodGetInfo(I)I"),
                       process = Native("fmodProcess(Ljava/nio/ByteBuffer;)I");
        if (initialise == 0 || info == 0 || process == 0)
        {
            Log("FMOD's Java output is not in the game");
            return;
        }
        const uint32_t environment = jni::Environment(), device = jni::NewObject("org/fmod/FMODAudioDevice");
        Call(initialise, { environment, device });
        // FMOD answers once its output is open.
        int rate = 0, length = 0, count = 0;
        while (rate <= 0 || length <= 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            rate = int(Call(info, { environment, device, SampleRate }));
            length = int(Call(info, { environment, device, BlockLength }));
            count = int(Call(info, { environment, device, BlockCount }));
        }
        const uint32_t size = uint32_t(length) * 4;
        const uint32_t block = AllocateZeroed(size), buffer = jni::NewBuffer(block, size);
        g_kept = std::max(size_t(size) * size_t(std::max(count, 2)), size_t(rate) * 4 / 10); // and 100 ms at least
        opensl::StartSound(rate, 2, fmodjava::Take);
        while (true)
        {
            {
                std::unique_lock lock(g_mutex);
                g_taken.wait(lock, [] { return g_samples.size() < g_kept; });
            }
            if (Call(process, { environment, device, buffer }) != 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5)); // FMOD's output is closed for now
                continue;
            }
            const uint8_t* samples = Host<uint8_t>(block);
            std::lock_guard lock(g_mutex);
            g_samples.insert(g_samples.end(), samples, samples + size);
        }
    }
}

namespace android::fmodjava
{
    void Start()
    {
        // The host's stack holds the translated code's frames.
        PlatformStartThread(16 << 20, Run);
    }

    size_t Take(uint8_t* to, size_t size)
    {
        std::lock_guard lock(g_mutex);
        const size_t count = std::min(size, g_samples.size());
        std::copy_n(g_samples.begin(), count, to);
        g_samples.erase(g_samples.begin(), g_samples.begin() + ptrdiff_t(count));
        g_taken.notify_one();
        return count;
    }
}
