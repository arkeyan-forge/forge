// The console's settings (UC, MCP), the program's place on the screen and its end (proc_ui), the account (nn_act), the
// microphone (none) and what needs a connection or friends (nn_ac, nn_fp: always offline).
#include "host/log_problem.h"
#include "host/profiles.h"
#include "wiiu/guest.h"
#include "wiiu/system/system.h"
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace
{
    using wiiu::Arg;

    // nn::Result: negative is a failure.
    constexpr uint32_t Success = 0, Failure = 0x80000000;
    constexpr uint32_t NoConnection = 1; // an error code, for the console's own messages only

    // --- Settings ----------------------------------------------------------------------------------------------------

    constexpr uint32_t ItemSize = 0x54, ItemType = 0x44, ItemError = 0x48, ItemBytes = 0x4C, ItemData = 0x50;
    constexpr uint32_t KeyNotFound = uint32_t(-0x200009);

    // The country of the settings: the language's in Europe.
    uint32_t Country()
    {
        if (wiiu::system::Region() == 1)
            return 1; // Japan
        if (wiiu::system::Region() == 2)
            return 49; // United States
        switch (wiiu::system::ConsoleLanguage())
        {
        case 2: return 77; // France
        case 3: return 78; // Germany
        case 4: return 83; // Italy
        case 5: return 105; // Spain
        case 8: return 94; // Netherlands
        case 9: return 98; // Portugal
        default: return 110; // United Kingdom
        }
    }

    bool ReadSetting(std::string_view name, uint32_t& value)
    {
        if (name == "cafe.language")
            value = wiiu::system::ConsoleLanguage();
        else if (name == "cafe.cntry_reg")
            value = Country();
        else if (name == "parent.enable" || name.ends_with(".eshop_purchase"))
            value = 0; // no parental control
        else
            return false;
        return true;
    }

    // --- Account -----------------------------------------------------------------------------------------------------

    constexpr uint32_t Slot = 1;
    constexpr size_t MiiNameLength = 10;

    uint64_t AccountId() { return profiles::Current()[0].xuid; }
}

WIIU_EXPORT(UCOpen) { wiiu::Return(ctx, 1); }
WIIU_EXPORT(UCClose) { wiiu::Return(ctx, 0); }

WIIU_EXPORT(UCReadSysConfig)
{
    uint32_t result = 0;
    for (uint32_t i = 0; i < Arg(ctx, base, 1); i++)
    {
        const uint32_t item = Arg(ctx, base, 2) + i * ItemSize, data = g_memory.Read<uint32_t>(item + ItemData);
        const char* name = static_cast<const char*>(g_memory.Translate(item));
        uint32_t value = 0, error = 0;
        if (!ReadSetting(name, value))
        {
            fprintf(stderr, "[wiiu] the console setting %s is not answered\n", name);
            error = result = KeyNotFound;
        }
        else if (g_memory.Read<uint32_t>(item + ItemType) == 1)
            g_memory.Write<uint8_t>(data, uint8_t(value));
        else if (g_memory.Read<uint32_t>(item + ItemBytes) == 4)
            g_memory.Write<uint32_t>(data, value);
        else
            fprintf(stderr, "[wiiu] the console setting %s is asked in %u bytes\n", name,
                g_memory.Read<uint32_t>(item + ItemBytes));
        g_memory.Write<uint32_t>(item + ItemError, error);
    }
    wiiu::Return(ctx, result);
}

WIIU_EXPORT(MCP_Open) { wiiu::Return(ctx, 1); }
WIIU_EXPORT(MCP_Close) { wiiu::Return(ctx, 0); }

WIIU_EXPORT(MCP_GetSysProdSettings)
{
    const uint32_t settings = Arg(ctx, base, 1);
    memset(g_memory.Translate(settings), 0, 0x46);
    g_memory.Write<uint32_t>(settings, wiiu::system::Region());
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(IMDisableDim) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(IMEnableDim) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(IMIsDimEnabled)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), 1); // the console's own setting
    wiiu::Return(ctx, 0);
}
WIIU_EXPORT(OSGetConsoleType) { wiiu::Return(ctx, 0x03000050); } // one sold in shops, not a development kit
WIIU_EXPORT(_SYSGetSystemApplicationTitleId) { wiiu::Return64(ctx, 0); } // the Mii editor's: not there

// --- The program's place on the screen: always in front, until the window closes -------------------------------------
WIIU_EXPORT(ProcUIInit) {}
WIIU_EXPORT(ProcUIShutdown) {}
WIIU_EXPORT(ProcUIDrawDoneRelease) {}
// The callbacks are for a program that leaves the screen and comes back, or for the HOME button: never here.
WIIU_EXPORT(ProcUIRegisterCallback) {}
WIIU_EXPORT(ProcUIRegisterCallbackCore) {}
WIIU_EXPORT(ProcUIRegisterBackgroundCallback) {}
// The console closes the game to open its settings. A game asks again each frame until then and does nothing else (its
// screen for a damaged save), so it ends here too.
WIIU_EXPORT(SYSLaunchSettings)
{
    if (!wiiu::system::Exiting())
        LogError(
            "wiiu", "the game asks for the console's settings, as for a damaged save: there are none, it is closed");
    wiiu::system::RequestExit();
    wiiu::Return(ctx, 0);
}
// The console's other screens (the HOME menu): there are none to switch to.
WIIU_EXPORT(OSSendAppSwitchRequest) { wiiu::Return(ctx, 0); }

WIIU_EXPORT(ProcUIProcessMessages)
{
    constexpr uint32_t InForeground = 0, Exiting = 3;
    wiiu::Return(ctx, wiiu::system::Exiting() ? Exiting : InForeground);
}

// --- The account: one local user, never a network account ------------------------------------------------------------
WIIU_EXPORT(Initialize__Q2_2nn3actFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(Finalize__Q2_2nn3actFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(GetSlotNo__Q2_2nn3actFv) { wiiu::Return(ctx, Slot); }
WIIU_EXPORT(IsNetworkAccount__Q2_2nn3actFv) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(GetPrincipalId__Q2_2nn3actFv) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(GetErrorCode__Q2_2nn3actFRCQ2_2nn6Result) { wiiu::Return(ctx, NoConnection); }
WIIU_EXPORT(AcquireEcServiceToken__Q2_2nn3actFPc) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(AcquireIndependentServiceToken__Q2_2nn3actFPcPCc) { wiiu::Return(ctx, Failure); }
// No Mii: the game shows its own picture.
WIIU_EXPORT(GetMii__Q2_2nn3actFP12FFLStoreData) { wiiu::Return(ctx, Failure); }

WIIU_EXPORT(GetParentalControlSlotNoEx__Q2_2nn3actFPUcUc)
{
    g_memory.Write<uint8_t>(Arg(ctx, base, 0), Slot);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(GetAccountId__Q2_2nn3actFPc)
{
    g_memory.Write<uint8_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(GetMiiName__Q2_2nn3actFPw)
{
    const std::string& utf8 = profiles::Current()[0].name;
    std::u16string name = std::filesystem::path(std::u8string(utf8.begin(), utf8.end())).u16string();
    name.resize(std::min(name.size(), MiiNameLength));
    const uint32_t out = Arg(ctx, base, 0);
    for (uint32_t i = 0; i <= name.size(); i++) // the end of the text too
        g_memory.Write<uint16_t>(out + i * 2, name[i]);
    wiiu::Return(ctx, Success);
}

// The console's ID (its last 8 bytes) in the figures' owner and the player's vault: the profile's, so it never changes.
WIIU_EXPORT(GetUuidEx__Q2_2nn3actFP7ACTUuidUc)
{
    g_memory.Write<uint64_t>(Arg(ctx, base, 0), AccountId());
    g_memory.Write<uint64_t>(Arg(ctx, base, 0) + 8, AccountId());
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(GetTransferableIdEx__Q2_2nn3actFPULUiUc)
{
    g_memory.Write<uint64_t>(Arg(ctx, base, 0), AccountId());
    wiiu::Return(ctx, Success);
}

// --- The connection: there is none -----------------------------------------------------------------------------------
WIIU_EXPORT(ACInitialize) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(ACFinalize) {}
WIIU_EXPORT(ACConnect) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(ACConnectAsync) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(ACIsFailure) { wiiu::Return(ctx, g_memory.Read<uint32_t>(Arg(ctx, base, 0)) >> 31); }

WIIU_EXPORT(ACGetAssignedAddress)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Failure);
}

WIIU_EXPORT(ACGetStatus)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), ~0u); // 0: connected
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(ACGetConnectStatus)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), ~0u); // 0: connected
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(ACIsApplicationConnected)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(Initialize__Q2_2nn2acFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(Finalize__Q2_2nn2acFv) {}
WIIU_EXPORT(Connect__Q2_2nn2acFv) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(Close__Q2_2nn2acFv) { wiiu::Return(ctx, Success); }

WIIU_EXPORT(GetAssignedAddress__Q2_2nn2acFPUl)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Failure);
}

WIIU_EXPORT(GetAssignedGateway__Q2_2nn2acFPUl)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Failure);
}

WIIU_EXPORT(GetConnectResult__Q2_2nn2acFPQ2_2nn6Result)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), Failure);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(GetLastErrorCode__Q2_2nn2acFPUi)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 0), NoConnection);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(IsApplicationConnected__Q2_2nn2acFPb)
{
    g_memory.Write<uint8_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Success);
}

// --- Friends: logged out ---------------------------------------------------------------------------------------------
WIIU_EXPORT(Initialize__Q2_2nn2fpFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(Finalize__Q2_2nn2fpFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(IsInitialized__Q2_2nn2fpFv) { wiiu::Return(ctx, 1); }
WIIU_EXPORT(GetMyPrincipalId__Q2_2nn2fpFv) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(HasLoggedIn__Q2_2nn2fpFv) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(LoginAsync__Q2_2nn2fpFPFQ2_2nn6ResultPv_vPv) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(Logout__Q2_2nn2fpFv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(SetNotificationHandler__Q2_2nn2fpFUiPFQ3_2nn2fp16NotificationTypeUiPv_vPv) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(ResultToErrorCode__Q2_2nn2fpFQ2_2nn6Result) { wiiu::Return(ctx, NoConnection); }
WIIU_EXPORT(AddRecentPlayRecord__Q2_2nn2fpFPCQ3_2nn2fp16RecentPlayRecordUi) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(GetMyScreenName__Q2_2nn2fpFPw)
{
    g_memory.Write<uint16_t>(Arg(ctx, base, 0), 0);
    wiiu::Return(ctx, Failure);
}
WIIU_EXPORT(GetFriendAccountId__Q2_2nn2fpFPA17_cPCUiUi) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(GetFriendMii__Q2_2nn2fpFP12FFLStoreDataPCUiUi) { wiiu::Return(ctx, Failure); }
WIIU_EXPORT(GetFriendPresence__Q2_2nn2fpFPQ3_2nn2fp14FriendPresencePCUiUi) { wiiu::Return(ctx, Failure); }

WIIU_EXPORT(GetFriendList__Q2_2nn2fpFPUiT1UiT3) // (IDs, how many, from, at most)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 1), 0);
    wiiu::Return(ctx, Success);
}

// --- The GamePad's microphone: it opens and hears nothing -------------------------------------------------------------
// It cannot be absent: the sound library lists it whatever these answer, and leaves a block behind each time a recording
// fails to start. A game tries again every frame for its voice chat, which filled its sound memory in minutes.
WIIU_EXPORT(MICInit) // (which, 0, buffer, error)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 3), Success);
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(MICUninit) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(MICOpen) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(MICClose) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(MICSetState) { wiiu::Return(ctx, Success); }
WIIU_EXPORT(MICSetDataConsumed) { wiiu::Return(ctx, Success); }

WIIU_EXPORT(MICGetState) // (microphone, which, value)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 2), 0);
    wiiu::Return(ctx, Success);
}

WIIU_EXPORT(MICGetStatus) // (microphone, {flags, samples there, the first one's place})
{
    // The library waits for the first sample. It reads that one, and the next never comes.
    const uint32_t status = Arg(ctx, base, 1);
    g_memory.Write<uint32_t>(status, 4); // samples to read
    g_memory.Write<uint32_t>(status + 4, 1);
    g_memory.Write<uint32_t>(status + 8, 0);
    wiiu::Return(ctx, Success);
}
