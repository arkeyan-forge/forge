// The library's functions, as the game's code calls them (portal_controller.h).
#include "guest.h"
#include "portal_controller.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace android::portalcontroller
{
    namespace
    {
        std::unique_ptr<Controller> g_controller;
        std::atomic<bool> g_toyOnPortal;

        Controller& The() { return *g_controller; }
        uint16_t Word16(const FigureData& data, size_t at) { return uint16_t(data[at] | data[at + 1] << 8); }
        constexpr size_t TypeAt = FigureBlockSize, VariantAt = FigureBlockSize + 0x0C;

        // Bools cross as 32-bit words (Mono's default marshalling).
        void SetEnabled(int32_t on) { The().enabled = on != 0; }
        int32_t GetEnabled() { return The().enabled; }
        void SetConnect(int32_t on) { The().connect = on != 0; }
        int32_t GetConnect() { return The().connect; }
        void SetAntenna(int32_t on) { The().antenna = on != 0; }
        int32_t GetAntenna() { return The().antenna; }
        void SetVerbose(int32_t on) { The().verbose = on != 0; }
        int32_t GetVerbose() { return The().verbose; }
        void SetColor(uint32_t red, uint32_t green, uint32_t blue)
        {
            The().SetColor(uint8_t(red), uint8_t(green), uint8_t(blue));
        }
        void GetColor(uint8_t* red, uint8_t* green, uint8_t* blue) { The().Color(*red, *green, *blue); }
        int32_t GetConnected() { return The().Connected(); }
        int32_t GetAntennaState() { return The().antenna && The().Connected(); }
        float BatteryRemaining() { return 1.0f; }
        int32_t BatteryStatus() { return 0; } // green: a wired portal
        void Update(float)
        {
            The().Update(PortalToys::Clock::now());
            g_toyOnPortal = The().AnyToy();
        }
        void Nothing() {}
        void NothingFor(int32_t) {}
        int32_t TagCount() { return Controller::Tags; }
        int32_t GetPresence(int32_t tag) { return int32_t(The().TagPresence(tag)); }
        // A toy is read whole before it is reported: every read is done at once, nothing is ever written.
        int32_t Done(int32_t tag) { return The().Toy(tag) != nullptr; }
        int32_t NotBusy(int32_t) { return 0; }
        int32_t NoError(int32_t) { return 0; }
        uint32_t Serial(int32_t tag)
        {
            const FigureData* toy = The().Toy(tag);
            return toy != nullptr ? uint32_t((*toy)[0] | (*toy)[1] << 8 | (*toy)[2] << 16 | uint32_t((*toy)[3]) << 24)
                                  : 0;
        }
        uint32_t ToyType(int32_t tag)
        {
            const FigureData* toy = The().Toy(tag);
            return toy != nullptr ? Word16(*toy, TypeAt) : 0;
        }
        uint32_t Variant(int32_t tag)
        {
            const FigureData* toy = The().Toy(tag);
            return toy != nullptr ? Word16(*toy, VariantAt) : 0;
        }
        // The C# gives a byte array: Mono passes a pointer to its elements.
        void GetWebCode(uint8_t* buffer, uint32_t size, int32_t tag)
        {
            const FigureData* toy = The().Toy(tag);
            if (buffer == nullptr || size == 0)
                return;
            memset(buffer, 0, size);
            if (toy != nullptr)
            {
                const std::string code = WebCode(Word16(*toy, TypeAt), Word16(*toy, VariantAt), Serial(tag));
                memcpy(buffer, code.data(), std::min<size_t>(code.size(), size - 1));
            }
        }
        // What the game would write to a toy (experience, money, its type): it writes nothing, and nothing is kept.
        void Ignore(uint32_t, int32_t) {}
        int32_t Zero(int32_t) { return 0; }

        uint32_t Symbol(const char* name)
        {
            static const std::map<std::string, ArmFunc*, std::less<>> functions = {
                { "pcSet_Enabled", Entry<SetEnabled> },
                { "pcGet_Enabled", Entry<GetEnabled> },
                { "pcSet_Connect", Entry<SetConnect> },
                { "pcGet_Connect", Entry<GetConnect> },
                { "pcSet_AntennaEnabled", Entry<SetAntenna> },
                { "pcGet_AntennaEnabled", Entry<GetAntenna> },
                { "pcSet_Verbose", Entry<SetVerbose> },
                { "pcGet_Verbose", Entry<GetVerbose> },
                { "pcSet_Color", Entry<SetColor> },
                { "pcGet_Color", Entry<GetColor> },
                { "pcGet_Connected", Entry<GetConnected> },
                { "pcGet_ConnectionState", Entry<GetConnected> },
                { "pcGet_AntennaState", Entry<GetAntennaState> },
                { "pcGet_BatteryRemaining", Entry<BatteryRemaining> },
                { "pcGet_BatteryStatus", Entry<BatteryStatus> },
                { "pcUpdate", Entry<Update> },
                { "pcTickle", Entry<Nothing> },
                { "pcGet_PortalTagCount", Entry<TagCount> },
                { "ptGet_Presence", Entry<GetPresence> },
                { "ptGet_DoneReading", Entry<Done> },
                { "ptGet_DoneWriting", Entry<Done> },
                { "ptGet_Error", Entry<NoError> },
                { "ptReadTagData", Entry<NothingFor> },
                { "ptReadMagicMoment", Entry<NothingFor> },
                { "ptReadData", Entry<NothingFor> },
                { "ptWrite", Entry<NothingFor> },
                { "ptReset", Entry<NothingFor> },
                { "ptFormat", Entry<NothingFor> },
                { "ptCorrupt", Entry<NothingFor> },
                { "ptGet_ReadingTagData", Entry<NotBusy> },
                { "ptGet_ReadingMagicMoment", Entry<NotBusy> },
                { "ptGet_ReadingData", Entry<NotBusy> },
                { "ptGet_SerialNumber", Entry<Serial> },
                { "ptGet_ToyType", Entry<ToyType> },
                { "ptGet_SubType", Entry<Variant> },
                { "ptGet_WebCode", Entry<GetWebCode> },
                { "ptSet_ToyType", Entry<Ignore> },
                { "ptSet_SubType", Entry<Ignore> },
                { "ptGet_Experience", Entry<Zero> },
                { "ptSet_Experience", Entry<Ignore> },
                { "ptGet_Money", Entry<Zero> },
                { "ptSet_Money", Entry<Ignore> },
            };
            static std::mutex mutex;
            static std::map<std::string, uint32_t, std::less<>> made;
            const auto function = functions.find(std::string_view(name));
            if (function == functions.end())
                return 0;
            std::lock_guard lock(mutex);
            uint32_t& address = made[function->first];
            if (address == 0)
                address = AddFunction(function->second);
            return address;
        }
    }

    void Attach(PortalBackend* portal)
    {
        if (portal == nullptr)
            return;
        g_controller = std::make_unique<Controller>(*portal);
        AddHostLibrary("PortalController", Symbol);
    }

    bool ToyOnPortal() { return g_toyOnPortal; }
}
