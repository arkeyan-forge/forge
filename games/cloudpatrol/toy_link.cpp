// A toy unlocks its Skylander or magic item through the publisher's server: the game sends the toy's web code, then
// reads back the content its account has (C# ToyLinkManager). The server is gone. These answers stand for it, from the
// code alone (portal_controller.h makes it from the toy), and the game's own checks then match the toy to what the
// player chose. Everything else stays offline: the game is online only while a toy is on the portal, for the link.
#include "jni.h"
#include "guest.h"
#include "portal_controller.h"
#include <algorithm>
#include <map>
#include <string>
#include <mutex>
#include <vector>

namespace
{
    using android::Arguments;
    using android::portalcontroller::ToyKind;

    // The library's own results and states (C# Bedrock.brResult, brTaskStatus, brUserConnectionStatus).
    constexpr uint32_t Success = 0, FeatureDisabled = 4, InternalError = 6;
    constexpr uint32_t TaskSucceeded = 3, TaskFailed = 4;
    constexpr uint32_t LoggedInAnonymouslyOnline = 3;
    // Our tasks' handles, far from the library's own.
    constexpr int16_t FirstTask = 0x7A00;

    struct Task
    {
        bool ok;
        ToyKind toy;
    };
    std::mutex g_mutex;
    std::map<int16_t, Task> g_tasks;
    int16_t g_nextTask = FirstTask;
    std::vector<ToyKind> g_linked; // the account's content: the toys linked in this run
    std::map<std::string, ArmFunc*> g_original;

    void Original(const char* name, ArmContext& ctx, uint8_t* base)
    {
        const auto original = g_original.find(name);
        if (original != g_original.end() && original->second != nullptr)
            original->second(ctx, base);
        else
            ctx.r[0] = InternalError;
    }
    bool Online() { return android::portalcontroller::ToyOnPortal(); }

    int16_t NewTask(uint32_t code, bool link)
    {
        const auto toy = android::portalcontroller::FromWebCode(code != 0 ? android::Host<const char>(code) : "");
        std::lock_guard lock(g_mutex);
        if (toy && link && std::none_of(g_linked.begin(), g_linked.end(), [&](const ToyKind& known) {
                return known.type == toy->type && known.variant == toy->variant;
            }))
            g_linked.push_back(*toy);
        const int16_t task = g_nextTask++;
        g_tasks[task] = { toy.has_value(), toy.value_or(ToyKind{}) };
        android::Log("toy link: %s code %s", link ? "unlock" : "query", toy ? "known" : "unknown");
        return task;
    }
    const Task* Find(int16_t task)
    {
        const auto found = g_tasks.find(task);
        return found != g_tasks.end() ? &found->second : nullptr;
    }
}

// brDisplayUserInterfaceUnity(screen): the account's web pages (log in, help, privacy) are gone, and the game stops
// until one closes. Refused, it carries on at once (C# ActivateWatcher.ShowActivateUI).
ARM_FUNC(CloudPatrolDisplayInterface)
{
    (void)base;
    ctx.r[0] = FeatureDisabled;
}
ARM_FUNC(CloudPatrolConnectionStatus)
{
    if (Online())
        ctx.r[0] = LoggedInAnonymouslyOnline;
    else
        Original("brGetUserConnectionStatus", ctx, base);
}
ARM_FUNC(CloudPatrolReconnect)
{
    if (Online())
        ctx.r[0] = Success;
    else
        Original("brReconnect", ctx, base);
}
// brUnlockContent(tier, code) and brQueryContentFromLicense(tier, code): a task, settled at once.
ARM_FUNC(CloudPatrolUnlockContent)
{
    (void)base;
    ctx.r[0] = uint32_t(uint16_t(NewTask(ctx.r[1], true)));
}
ARM_FUNC(CloudPatrolQueryLicense)
{
    (void)base;
    ctx.r[0] = uint32_t(uint16_t(NewTask(ctx.r[1], false)));
}
// brReadContentKeyFromLicenseQuery(task, brContentUnlockInfo*): {contentKey, subType}, the toy's type and variant.
ARM_FUNC(CloudPatrolReadLicense)
{
    std::lock_guard lock(g_mutex);
    const Task* task = Find(int16_t(ctx.r[0]));
    if (task == nullptr)
        return Original("brReadContentKeyFromLicenseQuery", ctx, base);
    if (task->ok && ctx.r[1] != 0)
    {
        android::Host<uint32_t>(ctx.r[1])[0] = task->toy.type;
        android::Host<uint32_t>(ctx.r[1])[1] = task->toy.variant;
    }
    ctx.r[0] = task->ok ? Success : InternalError;
}
ARM_FUNC(CloudPatrolStartTask)
{
    std::lock_guard lock(g_mutex);
    if (Find(int16_t(ctx.r[0])) == nullptr)
        return Original("brStartTask", ctx, base);
    ctx.r[0] = Success;
}
// brEndTask(int16* task)
ARM_FUNC(CloudPatrolEndTask)
{
    std::lock_guard lock(g_mutex);
    const int16_t task = ctx.r[0] != 0 ? *android::Host<int16_t>(ctx.r[0]) : int16_t(-1);
    if (Find(task) == nullptr)
        return Original("brEndTask", ctx, base);
    g_tasks.erase(task);
    *android::Host<int16_t>(ctx.r[0]) = -1;
    ctx.r[0] = Success;
}
// brGetTaskStatus(task, int* status), brGetTaskErrorCode(task, int* code)
ARM_FUNC(CloudPatrolTaskStatus)
{
    std::lock_guard lock(g_mutex);
    const Task* task = Find(int16_t(ctx.r[0]));
    if (task == nullptr)
        return Original("brGetTaskStatus", ctx, base);
    if (ctx.r[1] != 0)
        *android::Host<uint32_t>(ctx.r[1]) = task->ok ? TaskSucceeded : TaskFailed;
    ctx.r[0] = Success;
}
ARM_FUNC(CloudPatrolTaskError)
{
    std::lock_guard lock(g_mutex);
    const Task* task = Find(int16_t(ctx.r[0]));
    if (task == nullptr)
        return Original("brGetTaskErrorCode", ctx, base);
    if (ctx.r[1] != 0)
        *android::Host<uint32_t>(ctx.r[1]) = task->ok ? 0 : 1;
    ctx.r[0] = Success;
}
// brListUnlockedContent(tier, brContentUnlockInfo* entries, count): the C# marks the unused ones (contentKey -1).
ARM_FUNC(CloudPatrolListContent)
{
    (void)base;
    std::lock_guard lock(g_mutex);
    const uint32_t count = std::min<uint32_t>(ctx.r[2], uint32_t(g_linked.size()));
    for (uint32_t i = 0; i < count && ctx.r[1] != 0; i++)
    {
        android::Host<uint32_t>(ctx.r[1])[i * 2] = g_linked[i].type;
        android::Host<uint32_t>(ctx.r[1])[i * 2 + 1] = g_linked[i].variant;
    }
    ctx.r[0] = Success;
}

namespace android::game
{
    // Once the libraries are loaded, before the C# starts.
    void AnswerToyLinks()
    {
        const struct
        {
            const char* name;
            ArmFunc* function;
        } answers[] = {
            { "brDisplayUserInterfaceUnity", CloudPatrolDisplayInterface },
            { "brGetUserConnectionStatus", CloudPatrolConnectionStatus },
            { "brReconnect", CloudPatrolReconnect },
            { "brUnlockContent", CloudPatrolUnlockContent },
            { "brQueryContentFromLicense", CloudPatrolQueryLicense },
            { "brReadContentKeyFromLicenseQuery", CloudPatrolReadLicense },
            { "brStartTask", CloudPatrolStartTask },
            { "brEndTask", CloudPatrolEndTask },
            { "brGetTaskStatus", CloudPatrolTaskStatus },
            { "brGetTaskErrorCode", CloudPatrolTaskError },
            { "brListUnlockedContent", CloudPatrolListContent },
        };
        for (const auto& answer : answers)
        {
            const uint32_t address = Export("libbedrock.so", answer.name);
            if (address == 0)
            {
                Log("toy link: libbedrock.so has no %s", answer.name);
                continue;
            }
            g_original[answer.name] = ReplaceFunction(address, answer.function);
        }
        // Unity's Application.internetReachability: 2, the local network, while a toy is there.
        jni::Answer("com/unity3d/player/UnityPlayer.getInternetReachability()I",
            [](uint32_t, VarArgs&) -> uint64_t { return Online() ? 2 : 0; });
    }
}
