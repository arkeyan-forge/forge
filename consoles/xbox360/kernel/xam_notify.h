#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

// System notifications (XamNotifyCreateListener, XNotifyGetNext): the ids the runtime sends, the queue each listener
// keeps, and what the sign-in UI sends. The guest side is kernel/xam.cpp (docs/runtime/xbox360/xam.md, "Notifications").
namespace xnotify
{
    // XN_SYS_UI: the system UI opened (param 1) or closed (param 0).
    constexpr uint32_t SystemUi = 0x00000009;
    // XN_SYS_SIGNINCHANGED: a user signed in or out; param has one bit per user signed in now.
    constexpr uint32_t SigninChanged = 0x0000000A;

    // A listener nobody reads keeps at most this many; the oldest go first.
    constexpr size_t QueueLimit = 64;

    // Whether a listener made with `mask` (one bit per area: XNOTIFY_SYSTEM 1, XNOTIFY_LIVE 2, ...) gets `id`, whose
    // area is in bits 25 to 29 (XN_LIVE_CONNECTIONCHANGED 0x02000001 is area 1).
    constexpr bool Listens(uint64_t mask, uint32_t id) { return ((mask >> ((id >> 25) & 0x1F)) & 1) != 0; }

    struct Notification
    {
        uint32_t id = 0;
        uint32_t param = 0;
    };

    class Queue
    {
    public:
        void Push(uint32_t id, uint32_t param);
        // XNotifyGetNext: the oldest notification, or with `filter` not 0 the oldest of that id (the others stay);
        // false when there is none.
        bool Next(uint32_t filter, Notification& out);
        bool Empty() const { return m_items.empty(); }
        size_t Size() const { return m_items.size(); }

    private:
        std::deque<Notification> m_items;
    };

    // The users the sign-in UI signs in (one bit each, below `users`): of those with a controller and nobody signed in,
    // the first `panes` (0 counts as 1, the console's smallest guide).
    uint32_t SigninUsers(uint32_t panes, uint32_t signedIn, uint32_t connected, uint32_t users);

    // What the sign-in UI sends, in order: it opens, the users signed in now when it signed any in, it closes.
    std::vector<Notification> SigninUiNotifications(uint32_t newlySignedIn, uint32_t signedInAfter);

    // Sends a notification to every listener that gets it (kernel/xam.cpp). Any thread.
    void Broadcast(uint32_t id, uint32_t param);
}
