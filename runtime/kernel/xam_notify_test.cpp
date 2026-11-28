// System notifications and the sign-in UI (kernel/xam_notify.h): which listener gets which id, the queue XNotifyGetNext
// reads, the controllers the sign-in UI signs in and what it sends. No game data: ./ArkeyanXamNotifyTest
#include "kernel/xam_notify.h"
#include <cstdio>

using namespace xnotify;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    constexpr uint64_t AreaSystem = 0x1, AreaLive = 0x2, AreaXmp = 0x20;
}

int main()
{
    // The area is in the id's bits 25-29: system ids go to XNOTIFY_SYSTEM listeners only.
    EXPECT(Listens(AreaSystem, SystemUi) && Listens(AreaSystem, SigninChanged));
    EXPECT(!Listens(AreaXmp, SigninChanged) && !Listens(AreaLive, SystemUi));
    EXPECT(Listens(AreaLive, 0x02000001) && !Listens(AreaSystem, 0x02000001)); // XN_LIVE_CONNECTIONCHANGED
    EXPECT(Listens(AreaXmp, 0x0A000001) && Listens(AreaSystem | AreaXmp, 0x0A000001)); // XN_XMP_STATECHANGED
    EXPECT(!Listens(0, SystemUi) && Listens(~0ull, 0x3E000001));

    // The queue: oldest first; a filter takes the oldest of its id and leaves the others in order.
    Queue queue;
    Notification next;
    EXPECT(queue.Empty() && !queue.Next(0, next) && !queue.Next(SigninChanged, next));
    queue.Push(SystemUi, 1);
    queue.Push(SigninChanged, 3);
    queue.Push(SystemUi, 0);
    EXPECT(!queue.Next(0x0B, next) && queue.Size() == 3);
    EXPECT(queue.Next(SigninChanged, next) && next.id == SigninChanged && next.param == 3 && queue.Size() == 2);
    EXPECT(queue.Next(0, next) && next.id == SystemUi && next.param == 1);
    EXPECT(queue.Next(0, next) && next.id == SystemUi && next.param == 0);
    EXPECT(queue.Empty() && !queue.Next(0, next));

    // A listener nobody reads stops at QueueLimit, keeping the newest.
    for (uint32_t i = 0; i < QueueLimit + 10; i++)
        queue.Push(SystemUi, i);
    EXPECT(queue.Size() == QueueLimit);
    EXPECT(queue.Next(0, next) && next.param == 10);

    // Who signs in: a controller with nobody on it, the first `panes` of them. The bug's case: Player 1 signed in, the
    // second pad connected without a profile, one pane.
    EXPECT(SigninUsers(1, 0b01, 0b11, 2) == 0b10);
    EXPECT(SigninUsers(0, 0b01, 0b11, 2) == 0b10); // 0 panes counts as 1
    EXPECT(SigninUsers(1, 0b01, 0b01, 2) == 0); // no second pad: nobody to sign in
    EXPECT(SigninUsers(1, 0b11, 0b11, 2) == 0); // Player 2 already has the launcher's profile
    EXPECT(SigninUsers(1, 0b00, 0b11, 2) == 0b01); // the first pad first
    EXPECT(SigninUsers(2, 0b00, 0b11, 2) == 0b11);
    EXPECT(SigninUsers(4, 0b0001, 0b1111, 2) == 0b0010); // never past the users the runtime has
    EXPECT(SigninUsers(4, 0b0001, 0b1111, 4) == 0b1110);
    EXPECT(SigninUsers(1, 0, ~0u, 40) == 1);

    // What it sends: the UI opens, the users signed in now (one bit each), the UI closes; nothing signed in, no change.
    auto sent = SigninUiNotifications(0b10, 0b11);
    EXPECT(sent.size() == 3);
    EXPECT(sent.size() == 3 && sent[0].id == SystemUi && sent[0].param == 1);
    EXPECT(sent.size() == 3 && sent[1].id == SigninChanged && sent[1].param == 0b11);
    EXPECT(sent.size() == 3 && sent[2].id == SystemUi && sent[2].param == 0);
    sent = SigninUiNotifications(0, 0b01);
    EXPECT(sent.size() == 2 && sent[0].id == SystemUi && sent[0].param == 1 && sent[1].id == SystemUi &&
           sent[1].param == 0);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
