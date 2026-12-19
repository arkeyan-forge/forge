// The publisher's online library (accounts, shop, cloud saves, news), answered as it answers without a network. Its
// servers are gone. Most functions return a result: 0 for success, 1 for an error.
#include "guest.h"

#define OFFLINE(name) ANDROID_IMPORT(name, []() { return 1; })
#define ACCEPTED(name) ANDROID_IMPORT(name, []() { return 0; })

// Starting and stopping work; nothing comes of them.
ACCEPTED(brStartup)
ACCEPTED(brUpdate)
ACCEPTED(brShutdown)
ACCEPTED(brCreateWrapper)
ACCEPTED(brDestroyWrapper)
ACCEPTED(brRegisterEventCallback)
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
OFFLINE(brDisplayUserInterface)
OFFLINE(brStartTask)
OFFLINE(brEndTask)
OFFLINE(brGetTaskStatus)
OFFLINE(brGetTaskErrorCode)
OFFLINE(brGetCrossPromotionUrl)
OFFLINE(brActivateSharedContentUsage)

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
