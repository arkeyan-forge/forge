// Signals between the game's own threads, as a garbage collector stops the others: it sends each one a signal and
// waits until its handler answers. Nothing else sends one. A handler runs on its thread as that thread returns from an
// import; a thread waiting in one (Blocking) has it run at once by another host thread that stands for it.
#include "guest.h"
#include "platform/platform.h"
#include <bit>
#include <cstring>

using namespace android;

namespace
{
    constexpr int InvalidArgument = 22, NoThread = 3, Interrupted = 4;
    constexpr uint32_t SigInfo = 4, NoDefer = 0x40000000, ResetHandler = 0x80000000;
    constexpr int Signals = 64;

    // bionic's struct sigaction for ARM.
    struct Action
    {
        uint32_t handler, mask, flags, restorer;
    };
    std::mutex g_actionsMutex;
    Action g_actions[Signals + 1];

    thread_local bool t_standingIn; // this host thread runs another thread's handlers
    thread_local int t_blocking; // Blocking's depth

    uint64_t Bit(int signal) { return uint64_t(1) << (signal - 1); }

    // Under the thread's signalMutex: the lowest signal it takes now, or 0.
    int Ready(const Thread& thread)
    {
        const uint64_t ready = thread.pending & ~thread.mask;
        return ready != 0 ? std::countr_zero(ready) + 1 : 0;
    }
    void Take(Thread& thread, int signal)
    {
        thread.pending &= ~Bit(signal);
        if (thread.pending == 0)
            g_signalThreads--;
    }

    // On the thread's guest stack, below where it stopped: a frame with what the kernel gives a handler, the
    // registers included, where a collector finds them.
    void Run(Thread& thread, int signal)
    {
        Action action;
        {
            std::lock_guard lock(g_actionsMutex);
            action = g_actions[signal];
            if ((action.flags & ResetHandler) != 0)
                g_actions[signal] = {};
        }
        if (action.handler <= 1) // SIG_DFL, SIG_IGN: the game sends none it does not handle
            return;
        ArmContext& ctx = thread.ctx;
        const ArmContext saved = ctx;
        const uint32_t frame = (ctx.r[13] - 1024) & ~7u, info = frame, context = frame + 128;
        memset(Host<uint8_t>(frame), 0, 1024);
        arm::Store<uint32_t>(g_base, info, uint32_t(signal));
        for (uint32_t i = 0; i < 15; i++) // ucontext_t: uc_mcontext's arm_r0 is at 32
            arm::Store<uint32_t>(g_base, context + 32 + i * 4, ctx.r[i]);
        ctx.r[13] = frame;
        uint64_t mask;
        {
            std::lock_guard lock(thread.signalMutex);
            mask = thread.mask;
            thread.mask |= action.mask | ((action.flags & NoDefer) != 0 ? 0 : Bit(signal));
        }
        if ((action.flags & SigInfo) != 0)
            Call(action.handler, { uint32_t(signal), info, context });
        else
            Call(action.handler, { uint32_t(signal) });
        {
            std::lock_guard lock(thread.signalMutex);
            thread.mask = mask;
        }
        ctx = saved;
    }

    // Under the thread's signalMutex, the thread waiting in Blocking.
    void StandIn(Thread& thread)
    {
        thread.waiting = Thread::Waiting::StoodFor;
        Thread* target = &thread;
        PlatformStartThread(16 << 20, [target] {
            t_standingIn = true;
            StandFor(target);
            while (true)
            {
                TakeSignals();
                std::lock_guard lock(target->signalMutex);
                if (Ready(*target) == 0)
                {
                    target->waiting = Thread::Waiting::Blocked;
                    target->signalChanged.notify_all();
                    return;
                }
            }
        });
    }

    int Send(uint32_t id, int signal)
    {
        Thread* thread = FindThread(id);
        if (thread == nullptr)
            return NoThread;
        if (signal == 0)
            return 0;
        if (signal < 1 || signal > Signals)
            return InvalidArgument;
        std::lock_guard lock(thread->signalMutex);
        if (thread->pending == 0)
            g_signalThreads++;
        thread->pending |= Bit(signal);
        thread->signalChanged.notify_all();
        if (thread->waiting == Thread::Waiting::Blocked && Ready(*thread) != 0)
            StandIn(*thread);
        return 0;
    }

    // sigprocmask's and pthread_sigmask's: bionic's sigset_t holds signals 1 to 32.
    void Mask(int how, const uint32_t* set, uint32_t* old)
    {
        Thread& thread = Current();
        std::lock_guard lock(thread.signalMutex);
        if (old != nullptr)
            *old = uint32_t(thread.mask);
        if (set == nullptr)
            return;
        if (how == 0) // SIG_BLOCK
            thread.mask |= *set;
        else if (how == 1) // SIG_UNBLOCK
            thread.mask &= ~uint64_t(*set);
        else
            thread.mask = (thread.mask & ~uint64_t(0xFFFFFFFF)) | *set;
        if (Ready(thread) != 0)
            thread.signalChanged.notify_all(); // taken as the import returns
    }
}

namespace android
{
    void TakeSignals()
    {
        Thread& thread = Current();
        while (true)
        {
            int signal;
            {
                std::lock_guard lock(thread.signalMutex);
                signal = Ready(thread);
                if (signal == 0)
                    return;
                Take(thread, signal);
            }
            Run(thread, signal);
        }
    }

    Blocking::Blocking() : m_outer(!t_standingIn && t_blocking++ == 0)
    {
        if (!m_outer)
            return;
        Thread& thread = Current();
        std::lock_guard lock(thread.signalMutex);
        thread.waiting = Thread::Waiting::Blocked;
        if (Ready(thread) != 0)
            StandIn(thread);
    }

    Blocking::~Blocking()
    {
        if (t_standingIn)
            return;
        t_blocking--;
        if (!m_outer)
            return;
        Thread& thread = Current();
        std::unique_lock lock(thread.signalMutex);
        thread.signalChanged.wait(lock, [&] { return thread.waiting != Thread::Waiting::StoodFor; });
        thread.waiting = Thread::Waiting::No;
    }
}

ANDROID_IMPORT(sigaction, [](int signal, const Action* action, Action* old) {
    if (signal < 1 || signal > Signals)
    {
        SetErrno(InvalidArgument);
        return -1;
    }
    std::lock_guard lock(g_actionsMutex);
    if (old != nullptr)
        *old = g_actions[signal];
    if (action != nullptr)
        g_actions[signal] = *action;
    return 0;
})
ANDROID_IMPORT(sigprocmask, [](int how, const uint32_t* set, uint32_t* old) {
    Mask(how, set, old);
    return 0;
})
ANDROID_IMPORT(pthread_sigmask, [](int how, const uint32_t* set, uint32_t* old) {
    Mask(how, set, old);
    return 0;
})
ANDROID_IMPORT(pthread_kill, [](uint32_t thread, int signal) { return Send(thread, signal); })
ANDROID_IMPORT(tkill, [](uint32_t thread, int signal) {
    const int error = Send(thread, signal);
    if (error == 0)
        return 0;
    SetErrno(error);
    return -1;
})
// Waits with the mask it is given until a signal comes, runs its handler, then puts the mask back.
ANDROID_IMPORT(sigsuspend, [](const uint32_t* set) {
    Thread& thread = Current();
    uint64_t mask;
    int signal;
    {
        std::unique_lock lock(thread.signalMutex);
        mask = thread.mask;
        thread.mask = (mask & ~uint64_t(0xFFFFFFFF)) | *set;
        const Thread::Waiting waiting = thread.waiting;
        if (!t_standingIn)
            thread.waiting = Thread::Waiting::Suspended;
        thread.signalChanged.wait(lock, [&] { return Ready(thread) != 0; });
        signal = Ready(thread);
        Take(thread, signal);
        if (!t_standingIn)
            thread.waiting = waiting;
    }
    Run(thread, signal);
    {
        std::lock_guard lock(thread.signalMutex);
        thread.mask = mask;
    }
    SetErrno(Interrupted);
    return -1;
})
