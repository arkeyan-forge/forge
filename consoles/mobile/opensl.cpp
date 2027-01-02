// The functions and the tables of OpenSL ES 1.0.1 (the Khronos specification, "Interface" and "Object" chapters), the
// indexes being each method's place in its interface.
#include "opensl.h"
#include "guest.h"
#include "platform/platform.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <string>

using namespace android;

namespace
{
    enum Result : uint32_t
    {
        Success = 0,
        ParameterInvalid = 2,
        ResourceError = 4,
        BufferInsufficient = 7,
        ContentUnsupported = 9,
        FeatureUnsupported = 12,
    };
    constexpr uint32_t Playing = 3; // SL_PLAYSTATE_PLAYING

    struct Buffer
    {
        uint32_t address, size;
    };
    // shortcut: one player at a time, which is how FMOD plays; make it an object when a game opens two.
    struct Player
    {
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<Buffer> queue;
        size_t taken = 0; // bytes of the first buffer
        size_t capacity = 0;
        uint32_t played = 0, finished = 0; // buffers: all of them, and those the game was not told about yet
        uint32_t state = 0, callback = 0, context = 0;
        uint32_t calling = 0; // the thread inside the callback
        bool open = false;
    } g_player;

    uint32_t Nothing() { return Success; }

    // ---- The interfaces' names: each SL_IID_ is a variable that holds a pointer, compared as such.
    uint32_t InterfaceId(const std::string& name)
    {
        static std::mutex mutex;
        static std::map<std::string, uint32_t> variables;
        std::lock_guard lock(mutex);
        uint32_t& variable = variables[name];
        if (variable == 0)
        {
            variable = AllocateZeroed(4);
            *Host<uint32_t>(variable) = variable;
        }
        return variable;
    }
    bool Is(uint32_t id, const char* name) { return id == InterfaceId(name); }

    // ---- The buffer queue
    uint32_t Enqueue(uint32_t, uint32_t address, uint32_t size)
    {
        if (address == 0 || size == 0)
            return ParameterInvalid;
        std::lock_guard lock(g_player.mutex);
        if (g_player.queue.size() >= g_player.capacity)
            return BufferInsufficient;
        g_player.queue.push_back({ address, size });
        return Success;
    }
    uint32_t Clear(uint32_t)
    {
        std::lock_guard lock(g_player.mutex);
        g_player.queue.clear();
        g_player.taken = g_player.finished = 0;
        return Success;
    }
    uint32_t GetQueueState(uint32_t, uint32_t* state)
    {
        std::lock_guard lock(g_player.mutex);
        state[0] = uint32_t(g_player.queue.size());
        state[1] = g_player.played;
        return Success;
    }
    uint32_t RegisterCallback(uint32_t, uint32_t callback, uint32_t context)
    {
        std::lock_guard lock(g_player.mutex);
        g_player.callback = callback;
        g_player.context = context;
        return Success;
    }
    uint32_t Queue()
    {
        static const uint32_t queue = MakeTable(4, [](uint32_t* table) {
            table[0] = AddFunction(Entry<Enqueue>);
            table[1] = AddFunction(Entry<Clear>);
            table[2] = AddFunction(Entry<GetQueueState>);
            table[3] = AddFunction(Entry<RegisterCallback>);
        });
        return queue;
    }

    // Tells the game of each finished buffer, on a thread of its own: it mixes the next one there.
    void RunCallbacks()
    {
        std::unique_lock lock(g_player.mutex);
        while (true)
        {
            {
                lock.unlock(); // the thread may be stopped by a collector meanwhile
                Blocking blocking;
                lock.lock();
                g_player.changed.wait(lock, [] { return g_player.finished != 0; });
            }
            g_player.finished--;
            if (g_player.callback == 0)
                continue;
            g_player.calling = Current().id;
            const uint32_t callback = g_player.callback, context = g_player.context;
            lock.unlock();
            Call(callback, { Queue(), context });
            lock.lock();
            g_player.calling = 0;
            g_player.changed.notify_all();
        }
    }

    // ---- The play state
    uint32_t SetPlayState(uint32_t, uint32_t state)
    {
        std::lock_guard lock(g_player.mutex);
        g_player.state = state;
        return Success;
    }
    uint32_t GetPlayState(uint32_t, uint32_t* state)
    {
        std::lock_guard lock(g_player.mutex);
        *state = g_player.state;
        return Success;
    }
    uint32_t Play()
    {
        static const uint32_t play = MakeTable(12, [](uint32_t* table) {
            std::fill_n(table, 12, AddFunction(Entry<Nothing>));
            table[0] = AddFunction(Entry<SetPlayState>);
            table[1] = AddFunction(Entry<GetPlayState>);
        });
        return play;
    }
    uint32_t Configuration()
    {
        static const uint32_t configuration =
            MakeTable(2, [](uint32_t* table) { std::fill_n(table, 2, AddFunction(Entry<Nothing>)); });
        return configuration;
    }

    // ---- Objects
    template <auto GetInterface, auto Destroy>
    uint32_t Object()
    {
        static const uint32_t object = MakeTable(10, [](uint32_t* table) {
            std::fill_n(table, 10, AddFunction(Entry<Nothing>)); // Realize, Resume...
            table[3] = AddFunction(Entry<GetInterface>);
            table[6] = AddFunction(Entry<Destroy>);
        });
        return object;
    }
    uint32_t NoInterface(uint32_t, uint32_t, uint32_t* to)
    {
        *to = 0;
        return FeatureUnsupported;
    }

    uint32_t PlayerInterface(uint32_t, uint32_t id, uint32_t* to)
    {
        *to = Is(id, "SL_IID_PLAY")                                                       ? Play()
              : Is(id, "SL_IID_ANDROIDSIMPLEBUFFERQUEUE") || Is(id, "SL_IID_BUFFERQUEUE") ? Queue()
              : Is(id, "SL_IID_ANDROIDCONFIGURATION")                                     ? Configuration()
                                                                                          : 0;
        return *to != 0 ? Success : FeatureUnsupported;
    }
    void DestroyPlayer(uint32_t)
    {
        std::unique_lock lock(g_player.mutex);
        g_player.queue.clear();
        g_player.state = g_player.callback = g_player.finished = 0;
        // The game frees its buffers next.
        g_player.changed.wait(lock, [] { return g_player.calling == 0 || g_player.calling == Current().id; });
        g_player.open = false;
    }

    struct Pcm // SLDataFormat_PCM
    {
        uint32_t type, channels, milliHertz, bits, container, speakers, endianness;
    };
    uint32_t CreatePlayer(uint32_t, uint32_t* to, const uint32_t* source)
    {
        const uint32_t* locator = Host<uint32_t>(source[0]);
        const Pcm& format = *Host<Pcm>(source[1]);
        constexpr uint32_t PcmType = 2, LittleEndian = 2;
        *to = 0;
        if (format.type != PcmType || format.bits != 16 || format.endianness != LittleEndian ||
            (format.channels != 1 && format.channels != 2) || format.milliHertz < 1000)
        {
            Log("OpenSL ES: a format that is not played (%u, %u bits, %u channels)", format.type, format.bits,
                format.channels);
            return ContentUnsupported;
        }
        {
            std::lock_guard lock(g_player.mutex);
            if (g_player.open)
            {
                Log("OpenSL ES: a second player is not played");
                return ResourceError;
            }
            g_player.open = true;
            g_player.capacity = std::max(locator[1], 1u);
            g_player.taken = 0;
            g_player.played = 0;
        }
        static std::once_flag once;
        // The host's stack holds the translated code's frames, as pthread_create's does.
        std::call_once(once, [] { PlatformStartThread(16 << 20, RunCallbacks); });
        opensl::StartSound(int(format.milliHertz / 1000), int(format.channels));
        *to = Object<PlayerInterface, DestroyPlayer>();
        return Success;
    }

    uint32_t CreateOutputMix(uint32_t, uint32_t* to)
    {
        *to = Object<NoInterface, Nothing>();
        return Success;
    }
    uint32_t NoObject(uint32_t, uint32_t* to)
    {
        *to = 0;
        return FeatureUnsupported;
    }
    uint32_t Engine()
    {
        static const uint32_t engine = MakeTable(15, [](uint32_t* table) {
            std::fill_n(table, 15, AddFunction(Entry<NoObject>)); // the recorder, the 3D group...
            table[2] = AddFunction(Entry<CreatePlayer>);
            table[7] = AddFunction(Entry<CreateOutputMix>);
        });
        return engine;
    }
    uint32_t EngineInterface(uint32_t, uint32_t id, uint32_t* to)
    {
        *to = Is(id, "SL_IID_ENGINE") ? Engine() : 0;
        return *to != 0 ? Success : FeatureUnsupported;
    }
    uint32_t CreateEngine(uint32_t* to)
    {
        *to = Object<EngineInterface, Nothing>();
        return Success;
    }
}

namespace android::opensl
{
    uint32_t Symbol(const char* name)
    {
        const std::string text = name;
        if (text == "slCreateEngine")
        {
            static const uint32_t create = AddFunction(Entry<CreateEngine>);
            return create;
        }
        return text.starts_with("SL_IID_") ? InterfaceId(text) : 0;
    }

    size_t Take(uint8_t* to, size_t size)
    {
        std::lock_guard lock(g_player.mutex);
        size_t done = 0;
        while (done < size && g_player.state == Playing && !g_player.queue.empty())
        {
            const Buffer buffer = g_player.queue.front();
            const size_t part = std::min(size - done, buffer.size - g_player.taken);
            memcpy(to + done, Host<uint8_t>(buffer.address) + g_player.taken, part);
            done += part;
            g_player.taken += part;
            if (g_player.taken == buffer.size)
            {
                g_player.queue.pop_front();
                g_player.taken = 0;
                g_player.played++;
                g_player.finished++;
                g_player.changed.notify_all();
            }
        }
        return done;
    }
}
