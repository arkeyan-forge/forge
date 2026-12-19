// The publisher's online library (accounts, shop, cloud saves, news), answered as it answers without a network. Its
// servers are gone. Most functions return a result: 0 for success, 1 for an error.
#include "guest.h"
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
OFFLINE(brStartTask)
OFFLINE(brEndTask)
OFFLINE(brGetTaskStatus)
OFFLINE(brGetTaskErrorCode)
OFFLINE(brGetCrossPromotionUrl)
OFFLINE(brActivateSharedContentUsage)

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
    constexpr uint32_t PageCancelled = 3; // BR_UI_CLOSE_CANCEL
    // Used by the game's main thread only.
    uint32_t g_status = LoggedOut, g_eventCallback, g_pageClosed;
}
ANDROID_IMPORT(brRegisterEventCallback, [](uint32_t callback) {
    g_eventCallback = callback;
    return 0;
})
ANDROID_IMPORT(brUpdate, []() {
    if (g_status != LoggedInAnonymouslyOffline && g_eventCallback != 0)
    {
        g_status = g_status == LoggedOut ? LoggingInAnonymously : LoggedInAnonymouslyOffline;
        android::Call(g_eventCallback, { ConnectionStatusChanged, 0 });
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

// The shop
OFFLINE(brSetInAppPurchasingReceiptVerificationBehavior)
OFFLINE(brInitializeInAppPurchasingCatalog)
OFFLINE(brGetInAppPurchasingCatalogEntryData)
OFFLINE(brSetInAppPurchaseCatalogEntryVirtualCurrencyInfo)
OFFLINE(brGetInAppPurchasingStoredCompletedPurchaseCount)
OFFLINE(brGetInAppPurchasingFirstCompletedStoredPurchase)
OFFLINE(brClearInAppPurchasingFirstCompletedStoredPurchase)
