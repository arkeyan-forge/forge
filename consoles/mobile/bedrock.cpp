// The publisher's online library (accounts, shop, cloud saves, news), answered as it answers without a network. Its
// servers are gone. Most functions return a result: 0 for success, 1 for an error.
#include "files.h"
#include "guest.h"
#include "offline.h"

#include <chrono>
#include <cstddef>
#include <cstring>
#include <utility>

#define OFFLINE(name) ANDROID_IMPORT(name, []() { return 1; })
#define ACCEPTED(name) ANDROID_IMPORT(name, []() { return 0; })

// Starting and stopping work; nothing comes of them.
ACCEPTED(brStartup)
ACCEPTED(brShutdown)
ACCEPTED(brCreateWrapper)
ACCEPTED(brDestroyWrapper)
ACCEPTED(brSetLogLevel)
ACCEPTED(brGetDefaultInitSettings)

// The log of what the player does.
ACCEPTED(brAnalyticsSetCustomUserInformation)
ACCEPTED(brAnalyticsLogEvent)
ACCEPTED(brAnalyticsLogVirtualPurchase)
ACCEPTED(brAnalyticsLogRealPurchase)
ACCEPTED(brAnalyticsLogRealPurchaseAsFloat)
ACCEPTED(brAnalyticsLogVirtualCurrencyAwarded)
ACCEPTED(brAnalyticsLogActivateEvent)
ACCEPTED(brAnalyticsLogDemonwareEvent)

// Accounts and tasks
OFFLINE(brReconnect)
OFFLINE(brLogOn)
OFFLINE(brDeviceAnonymousLogOn)
OFFLINE(brCheckSharedCredentials)
OFFLINE(brPreloadUserInterface)
OFFLINE(brGetCrossPromotionUrl)
OFFLINE(brActivateSharedContentUsage)
OFFLINE(brGetAnalyticsUserId)
OFFLINE(brGetFirstLogOnRewardEarned)
OFFLINE(brGetMakeGoodReward)
OFFLINE(brClearMakeGoodReward)
OFFLINE(brGetEmergencyMessage)

// The player's sign-in: without an account, the servers out of reach. The game follows it by events, sent from
// brUpdate, and waits at "Connecting..." until the last one.
namespace
{
    enum ConnectionStatus : uint32_t // BR_LOGGED_OUT and so on
    {
        LoggedOut = 0,
        LoggingInAnonymously = 1,
        LoggedInAnonymouslyOffline = 5,
    };
    constexpr uint32_t ConnectionStatusChanged = 22; // the event's number
    constexpr uint32_t ContentDownloaded = 5;
    constexpr uint32_t CatalogueReceived = 14;
    constexpr uint32_t PageCancelled = 3; // BR_UI_CLOSE_CANCEL
    // Used by the game's main thread only.
    uint32_t g_status = LoggedOut, g_eventCallback, g_pageClosed;
    bool g_catalogueAsked;
    int g_downloads; // over, with nothing new, and not said yet
}
ANDROID_IMPORT(brRegisterEventCallback, [](uint32_t callback) {
    g_eventCallback = callback;
    return 0;
})
ANDROID_IMPORT(brUpdate, []() {
    if (g_status != LoggedInAnonymouslyOffline && g_eventCallback != 0)
    {
        g_status = g_status == LoggedOut ? LoggingInAnonymously : LoggedInAnonymouslyOffline;
        if (g_status == LoggedInAnonymouslyOffline)
            g_downloads++; // the library looked for new content by itself then
        android::Call(g_eventCallback, { ConnectionStatusChanged, 0 });
    }
    if (g_eventCallback != 0 && std::exchange(g_catalogueAsked, false))
        android::Call(g_eventCallback, { CatalogueReceived, 0 });
    if (g_eventCallback != 0 && g_downloads > 0)
    {
        g_downloads--;
        android::Call(g_eventCallback, { ContentDownloaded, 0 });
    }
    if (const uint32_t closed = std::exchange(g_pageClosed, 0))
        android::Call(closed, { PageCancelled });
    return 0;
})
// A page of the online service (account, friends): closed at the next update, as if the player had cancelled it. The
// game darkens its screen and waits for that.
ACCEPTED(brGetDefaultUiSettings)
ANDROID_IMPORT(brDisplayUserInterface, [](uint32_t, const uint32_t* settings) {
    constexpr int ClosedCallback = 5;
    g_pageClosed = settings[ClosedCallback];
    return 0;
})
ANDROID_IMPORT(brGetUserConnectionStatus, []() { return g_status; })
ANDROID_IMPORT(brGetDefaultOnlineId, []() -> uint64_t { return 1; })
ANDROID_IMPORT(brGetDeviceAnonymousOnlineId, []() -> uint64_t { return 1; })

// The settings the servers could change: the game keeps its own value.
OFFLINE(brGetRemoteVariableAsInt)
OFFLINE(brGetRemoteVariableAsFloat)
OFFLINE(brGetRemoteVariableAsString)
OFFLINE(brGetUserCacheVariableAsInt)
OFFLINE(brGetUserCacheVariableAsFloat)
OFFLINE(brGetUserCacheVariableAsString)
OFFLINE(brSetUserCacheVariableAsInt)
OFFLINE(brSetUserCacheVariableAsFloat)
OFFLINE(brSetUserCacheVariableAsString)

// Downloaded content
OFFLINE(brContentActivateBackgroundDownloadedContent)
OFFLINE(brContentGetManifestItemsForId)
OFFLINE(brContentMarkActiveManifestForDeleteOnActivate)
OFFLINE(brContentUnmarkActiveManifestForDeleteOnActivate)
OFFLINE(brContentGetDownloadStatus)
OFFLINE(brContentGetFailedManifestName)
OFFLINE(brContentClearFailedManifestName)
OFFLINE(brContentRetryFailedContent)
OFFLINE(brReadContentKeyFromLicenseQuery)
OFFLINE(brGetDefaultContentManifestItemFilter)
OFFLINE(brContentGetCachedUserResourceData)
ACCEPTED(brContentIsNewBackgroundDownloadedContentAvailable)

// Friends and Facebook
OFFLINE(brEnableFacebook)
OFFLINE(brFacebookRequestReadPermissions)
OFFLINE(brFacebookRequestPublishPermissions)
OFFLINE(brFacebookPostToWall)
OFFLINE(brFacebookPostAction)
OFFLINE(brFacebookAppBecameActive)
OFFLINE(brFacebookInitAppRequest)
OFFLINE(brFacebookMakeAppRequest)
OFFLINE(brGetFriendsList)
OFFLINE(brGetNumIncomingFriendInvitesFromTask)
OFFLINE(brGetPlayerPublicProfilesResultsFromTask)
OFFLINE(brGooglePlayAuthenticate)

// Tasks: the game asks for work, then follows its number. The work kept here is over before the number is given.
namespace
{
    enum Task : int16_t
    {
        NoTask = -1,
        Done = 1,
        Failed = 2,
    };
}
ACCEPTED(brStartTask)
ANDROID_IMPORT(brEndTask, [](int16_t* task) {
    *task = NoTask;
    return 0;
})
ANDROID_IMPORT(brGetTaskStatus, [](int16_t task, uint32_t* status) {
    constexpr uint32_t Success = 3, Fail = 4;
    if (task != Done && task != Failed)
        return 1;
    *status = task == Done ? Success : Fail;
    return 0;
})
ANDROID_IMPORT(brGetTaskErrorCode, [](int16_t, uint32_t* code) {
    *code = 0; // the game's "other error"
    return 0;
})
ANDROID_IMPORT(brGetApplicationInstalled, []() { return 0; }) // the publisher's other games
ANDROID_IMPORT(brIsTaskComplete, [](int16_t) { return 1; })
ANDROID_IMPORT(brContentStartBackgroundDownload, []() {
    g_downloads++;
    return Done;
})
ANDROID_IMPORT(brGetServerTime, [](uint32_t, uint32_t* time) {
    *time = uint32_t(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
    return Done;
})
ANDROID_IMPORT(brGetMailboxMessages, [](uint32_t, uint32_t, uint32_t* count) {
    *count = 0;
    return Done;
})

// The saves: the game has no other place for them.
namespace
{
    std::filesystem::path SaveFile(const char* name)
    {
        return android::HostPath((std::string("/saves/") + name).c_str());
    }

    bool Push(const char* name, const char* data, uint32_t size, const char* metadata, uint32_t metadataSize)
    {
        const bool written =
            offline::WriteSave(SaveFile(name), { std::string(data, size), std::string(metadata, metadataSize) });
        if (!written)
            android::Log("the save %s could not be written", name);
        return written;
    }

    struct FileInfo // _brCloudStorageFileInfo
    {
        uint32_t unknown[2];
        uint32_t size[2]; // on the server, on the device; so are the pairs below
        uint32_t metadataSize[2];
        uint32_t time[2];
        uint32_t conflict;
        char device[64];
        char metadata[2][120];
        uint32_t unknownEnd;
    };
    static_assert(sizeof(FileInfo) == 344 && offsetof(FileInfo, metadata) == 0x64);
}
ACCEPTED(brSetCloudStorageParameters)
ANDROID_IMPORT(brGetCloudStorageConnectionStatus, []() { return 1; }) // BR_CLOUDSTORAGE_CONNECTION_OFFLINE
ANDROID_IMPORT(brPushFileToCloudStorage,
    [](const char* name, const char* data, uint32_t size, const char* metadata, uint32_t metadataSize) {
        return Push(name, data, size, metadata, metadataSize) ? Done : Failed;
    })
ANDROID_IMPORT(brPushFileToCloudStorageImmediatelyLocalStorageOnly,
    [](const char* name, const char* data, uint32_t size, const char* metadata, uint32_t metadataSize) {
        return Push(name, data, size, metadata, metadataSize) ? 0 : 1;
    })
ANDROID_IMPORT(
    brPullFileFromCloudStorage, [](const char* name, char* data, uint32_t size, char* metadata, uint32_t metadataSize) {
        const auto save = offline::ReadSave(SaveFile(name));
        if (!save || save->data.size() > size)
            return Failed;
        save->data.copy(data, size);
        save->metadata.copy(metadata, metadataSize);
        return Done;
    })
ANDROID_IMPORT(brDeleteFileFromCloudStorage, [](const char* name) {
    std::error_code error;
    std::filesystem::remove(SaveFile(name), error);
    return error ? Failed : Done;
})
// The callers give a pointer to a record of their own, which the library replaced by its own: filled here.
ANDROID_IMPORT(brGetCloudStorageFileInformation, [](const char* name, const uint32_t* record) {
    const auto save = offline::ReadSave(SaveFile(name));
    if (!save)
        return 1;
    std::error_code error;
    const auto age =
        std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(SaveFile(name), error);
    const auto time = std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::seconds>(age);
    FileInfo info{};
    for (int side = 0; side < 2; side++)
    {
        info.size[side] = uint32_t(save->data.size());
        info.metadataSize[side] = uint32_t(save->metadata.copy(info.metadata[side], sizeof(info.metadata[side])));
        info.time[side] = uint32_t(std::chrono::system_clock::to_time_t(time));
    }
    memcpy(android::Host<FileInfo>(*record), &info, sizeof(info));
    return 0;
})

// The shop: every product is free, and given after a moment.
ACCEPTED(brSetInAppPurchasingReceiptVerificationBehavior)
ACCEPTED(brSetInAppPurchaseCatalogEntryVirtualCurrencyInfo)
ANDROID_IMPORT(brGetConnected, []() { return 1; }) // the shop stays shut without it
ANDROID_IMPORT(brGetInAppPurchasingAvailability, []() { return 3; })
ANDROID_IMPORT(brInitializeInAppPurchasingCatalog, []() {
    g_catalogueAsked = true;
    return 0;
})
ANDROID_IMPORT(brGetInAppPurchasingCatalogEntryData, [](const char* id, offline::Product* product) {
    *product = offline::MakeProduct(id, offline::Product::Available);
    return 0;
})
ANDROID_IMPORT(brRequestInAppPurchase, [](const char* id) {
    offline::purchases.Request(id, std::chrono::steady_clock::now());
    return Done;
})
ANDROID_IMPORT(brGetInAppPurchasingStoredCompletedPurchaseCount, [](uint32_t* count) {
    *count = offline::purchases.Ready(std::chrono::steady_clock::now());
    return 0;
})
ANDROID_IMPORT(brGetInAppPurchasingFirstCompletedStoredPurchase, [](offline::Product* product) {
    if (offline::purchases.Ready(std::chrono::steady_clock::now()) == 0)
        return 1;
    *product = offline::MakeProduct(offline::purchases.First(), offline::Product::Purchased);
    return 0;
})
ANDROID_IMPORT(brClearInAppPurchasingFirstCompletedStoredPurchase, []() {
    offline::purchases.Clear();
    return 0;
})
