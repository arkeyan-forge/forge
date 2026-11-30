// Miscellaneous XAM services.
#include "kernel/objects.h"
#include "kernel/xam_notify.h"
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

namespace
{
    // A notification listener is a waitable handle, signaled while notifications are pending (Wwise's init waits on
    // one). The runtime sends only what its own UI calls do (XamShowSigninUI); the queue is guarded by g_kernelLock.
    struct NotificationListener : KernelObject
    {
        uint64_t mask;
        xnotify::Queue queue;

        explicit NotificationListener(uint64_t mask) : mask(mask) {}
        bool IsSignaled(uint32_t) const override { return !queue.Empty(); }
    };

    // Every listener made, for Broadcast; guarded by g_kernelLock. A closed one is dropped at the next broadcast.
    std::vector<std::weak_ptr<NotificationListener>>& Listeners()
    {
        static std::vector<std::weak_ptr<NotificationListener>> listeners;
        return listeners;
    }
}

void xnotify::Broadcast(uint32_t id, uint32_t param)
{
    std::lock_guard lock(g_kernelLock);
    auto& listeners = Listeners();
    std::erase_if(listeners, [](const std::weak_ptr<NotificationListener>& weak) { return weak.expired(); });
    for (const auto& weak : listeners)
        if (auto listener = weak.lock(); listener && Listens(listener->mask, id))
        {
            listener->queue.Push(id, param);
            listener->WakeSleepers();
        }
}

PPC_FUNC(__imp__XamNotifyCreateListener)
{
    const uint64_t mask = ctx.r3.u64;
    auto listener = std::make_shared<NotificationListener>(mask);
    {
        std::lock_guard lock(g_kernelLock);
        Listeners().push_back(listener);
    }
    fprintf(stderr, "[notify] listener for areas 0x%llX\n", static_cast<unsigned long long>(mask));
    ctx.r3.u64 = CreateHandle(listener);
}

// XNotifyGetNext(listener, id to look for or 0, id out, param out): FALSE when nothing (of that id) is pending.
PPC_FUNC(__imp__XNotifyGetNext)
{
    const uint32_t handle = ctx.r3.u32, filter = ctx.r4.u32, idOut = ctx.r5.u32, paramOut = ctx.r6.u32;
    auto listener = LookupHandleAs<NotificationListener>(handle);
    xnotify::Notification next;
    bool found = false;
    if (listener)
    {
        std::lock_guard lock(g_kernelLock);
        found = listener->queue.Next(filter, next);
    }
    if (found)
    {
        if (idOut != 0)
            g_memory.Write<uint32_t>(idOut, next.id);
        if (paramOut != 0)
            g_memory.Write<uint32_t>(paramOut, next.param);
    }
    ctx.r3.u64 = found ? 1 : 0;
}

// XNotifyPositionUI(position): where system notifications pop up. None are drawn, so the position is not kept.
PPC_FUNC(__imp__XNotifyPositionUI) {}
