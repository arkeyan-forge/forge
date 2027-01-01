#pragma once

#include "host/figures/figure_data.h"
#include "host/portal.h"
#include "host/portal_identity.h"
#include "host/portal_slots.h"
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// One way of reaching a portal. Reports are bare protocol (command letter first, no Xbox 360 header).
class PortalBackend
{
public:
    virtual ~PortalBackend() = default;
    virtual const char* Name() const = 0;
    // Real portals reconnect here after being unplugged.
    virtual bool IsConnected() = 0;
    // Whether the device is still open, without trying to reopen it: false once it failed or went away.
    virtual bool IsOpen() { return IsConnected(); }
    virtual bool Write(const uint8_t* command, size_t size) = 0;
    virtual size_t Read(uint8_t* report, size_t capacity) = 0;
    // The Traptanium speaker (host/portal_speaker.h): whether this portal can be sent the sound blocks, and one block (the
    // Xbox 360's ADPCM, without its `0B 17` header), sent in the device's own format. Without it the computer plays them.
    virtual bool TakesSound() { return false; }
    virtual bool WriteSound(const uint8_t*, size_t) { return false; }
};

// Real portals. Both rescan for the device while it is unplugged; null when the host API is unavailable.
// Wii, Wii U, PS3, PS4 and PC portals: USB HID (1430:0150), through SDL's hidapi.
std::unique_ptr<PortalBackend> CreateHidPortal();
// Xbox 360 and Xbox One portals: vendor-specific USB, through libusb loaded at run time (Linux), IOKit (macOS), WinUSB
// and Windows' Xbox driver (Windows).
std::unique_ptr<PortalBackend> CreateUsbPortal();
namespace portal_usb
{
    struct Api;
}
// Tests: the USB backend over the given calls (a fake device, host/portal_usb_backend_test.cpp).
std::unique_ptr<PortalBackend> CreateUsbPortalWith(const portal_usb::Api& usb);

// --portal-probe (docs/runtime/host/portal_probe.md): each real portal found by a transport, after trying to open it and query it.
struct PortalProbe
{
    const char* kind;       // "hid" or "usb"
    uint16_t vendor, product;
    std::string name;       // the device's product string, or what the model is
    bool opened = false;
    std::string status{};   // "ok" (it answered), or "error: ..."
    // HID: what the device is, each write method tried with the answers to 'R' and 'S', and the one that worked.
    std::string details{}, write{};
    // The portal's answer to 'R' (portal_identity.h): its id as "01 28", the model's name, and what the game makes of
    // it ("works", "warns", "rejected", "unknown"); empty when it did not answer.
    std::string id{}, model{}, verdict{}, verdictReason{};
    std::vector<std::pair<std::string, std::string>> methods{};
};
// Fills the probe's id, model and verdict from the portal's answer to 'R' (`report` starts at the letter).
void NameProbe(PortalProbe& probe, const uint8_t* report, size_t size);
// Each adds the portals it finds to `portals`; returns why the transport itself is unavailable, empty if it is not.
std::string ProbeHidPortals(std::vector<PortalProbe>& portals);
std::string ProbeUsbPortals(std::vector<PortalProbe>& portals);
// Lines for the Test result about what the system has that may be a portal (Windows: host/windows_devices.h).
std::vector<std::string> ProbeNotes();
// Linux: the last open of a portal was refused (no udev rule), for PortalSystemProblem.
inline std::atomic<bool> g_portalNotPermitted{ false };

bool LoadFigure(const std::string& path, FigureData& data);
// Rewrites the first 1 KB of the dump (a temporary renamed over it); never creates a file.
bool SaveFigure(const std::string& path, const FigureData& data);
// Creates (or replaces) a dump that is a copy of the figure: an online session's copies, never a player's dump.
bool WriteNewFigure(const std::string& path, const FigureData& data);

class EmulatedPortal final : public PortalBackend, public PortalSlots
{
public:
    const char* Name() const override { return "emulated"; }
    bool IsConnected() override { return true; }
    // The model that 'R' names (the Xbox 360 Spyro's Adventure portal until told otherwise).
    void SetModel(const PortalModel& model) { m_model = model; }
    const PortalModel& Model() const { return m_model; }
    bool Write(const uint8_t* command, size_t size) override;
    size_t Read(uint8_t* report, size_t capacity) override;
    // The least time between two unprompted status reports of an active portal (a real one sends them at its own pace;
    // 0, the default, answers every read). A title that reads until nothing is left never ends on an endless stream.
    void SetStatusInterval(std::chrono::milliseconds interval)
    {
        std::lock_guard lock(m_mutex);
        m_statusInterval = interval;
    }

    // Where the status interval's time comes from: the host's steady clock by default; online play gives the game's
    // virtual time, so the reports a poll gets do not depend on how fast this computer runs.
    void SetClock(std::function<std::chrono::nanoseconds()> clock)
    {
        std::lock_guard lock(m_mutex);
        m_clock = std::move(clock);
    }

    bool IsActive();
    // As PortalSlots', after writing any figure a failed save left in memory.
    void Remove(int slot);
    bool Replace(const std::vector<Replacement>& replacements);
    // The last `C r g b` the title sent, and how many it sent (Giants fades the portal's light all the time).
    struct Light
    {
        uint8_t r = 0, g = 0, b = 0;
    };
    Light LightColor()
    {
        std::lock_guard lock(m_mutex);
        return m_light;
    }
    uint64_t LightCommands()
    {
        std::lock_guard lock(m_mutex);
        return m_lightCommands;
    }

private:
    using Report = std::array<uint8_t, PortalReportSize>;

    Report StatusReport();
    void SaveUnsaved();

    PortalModel m_model = EmulatedPortalModel("ssa");
    std::deque<Report> m_responses;
    bool m_active = false;
    std::chrono::milliseconds m_statusInterval{ 0 };
    std::function<std::chrono::nanoseconds()> m_clock;
    std::optional<std::chrono::nanoseconds> m_lastStatus;
    uint8_t m_statusCounter = 0;
    Light m_light;
    uint64_t m_lightCommands = 0;
    bool m_unknownSeen[256] = {};
};

// The copies of real toys a mixed portal keeps ([portal] keep_real_copies, docs/runtime/host/portal.md "Copies of real
// toys"): the collection's side, called under the mixed portal's lock.
class RealCopies
{
public:
    virtual ~RealCopies() = default;
    struct Plan
    {
        enum class Kind
        {
            Toy,  // no copy: the game reads and writes the toy itself
            Play, // the game plays `image`
            Wait  // the player chooses first: not shown to the game, asked again
        } kind = Kind::Toy;
        FigureData image{};
        uint64_t write = 0; // bit n: block n of `image` to send to the toy
    };
    // Blocks 0 and 1 of a toy just put on (who it is): its copy has not changed since the last sync (or there is none),
    // so the game can play the toy at once while the rest is read.
    virtual bool Unchanged(const FigureData& head) = 0;
    // The toy, read whole; asked again every 250 ms while the answer is Wait.
    virtual Plan Placed(const FigureData& toy) = 0;
    // The game wrote a block: `image` is the whole copy now.
    virtual void Saved(const FigureData& image) = 0;
    // A block sent to the toy: read back the same (`confirmed`), or not after a few tries.
    virtual void ToyWrote(const FigureData& image, int block, bool confirmed) = 0;
    // The toy left the portal.
    virtual void Lifted(const FigureData& image) = 0;
};

// A real portal and the Toy Box's virtual seats as one portal for the game (docs/runtime/host/portal.md, "Mixed portal"): player
// 1 on a real figure and player 2 on a virtual one, or the reverse. The real portal's toys keep their slot when it is free
// and move to a free one when a virtual figure has it; virtual figures sit in the slots the real portal leaves free. The
// status reports the game reads are the real portal's with the virtual slots added; a block read or written goes to the
// portal that holds the slot. Everything else (reset, activate, lights, the speaker) is the real portal's.
// A real portal forgets its toys on a reset and numbers them anew, each reported as arriving again (issue #20), while a
// title resets the portal in bursts when it loads (Giants): a toy the game had read would come back as a new one after each
// reset, and the game would ask for a Skylander forever. So a reset holds the game's real toys in their slots, present and
// unchanged; each toy the real portal then reports is identified by its tag serial (block 0, asked here and never shown to
// the game) and goes back to the game's slot that had it, or arrives as a new toy; a held slot nobody comes back to
// within the hold time (3 s) is reported gone. Blocks asked of a held slot meanwhile get no answer (the title asks again).
// With copies (SetCopies), a toy put on is read whole before the game is told it arrived, then the game reads and writes
// its copy; each block written goes to the toy after, one at a time, and is read back.
class MixedPortal final : public PortalBackend
{
public:
    // `virtualPart` is never activated: it only answers the blocks of its slots and gives its status bits.
    // `holdTime`: how long a reset holds the game's real toys (shorter in the tests).
    MixedPortal(std::unique_ptr<PortalBackend> real, EmulatedPortal& virtualPart,
        std::chrono::milliseconds holdTime = HoldTime);
    const char* Name() const override { return "mixed"; }
    bool IsConnected() override { return m_real->IsConnected(); }
    bool IsOpen() override { return m_real->IsOpen(); }
    bool Write(const uint8_t* command, size_t size) override;
    size_t Read(uint8_t* report, size_t capacity) override;
    bool TakesSound() override { return m_real->TakesSound(); }
    bool WriteSound(const uint8_t* block, size_t size) override { return m_real->WriteSound(block, size); }
    // The game's slot holds a toy of the real portal.
    bool IsRealSlot(int slot);
    // The real portal's slot behind the game's, -1 for none (tests).
    int RealSlotOf(int slot);

    // The game's slot is held after a reset, waiting for its toy to come back (tests).
    bool IsHeld(int slot);
    // Keeps a copy of each real toy through `copies` (null: none, the toys are read and written directly). Set before use.
    void SetCopies(RealCopies* copies)
    {
        std::lock_guard lock(m_mutex);
        m_copies = copies;
    }
    static constexpr std::chrono::milliseconds HoldTime{ 3000 };

private:
    using Report = std::array<uint8_t, PortalReportSize>;
    using Clock = std::chrono::steady_clock;
    static constexpr int Slots = EmulatedPortal::SlotCount;
    void MergeStatus(uint8_t* report); // under m_mutex, as the rest below
    void Map(int real, int game);
    int FreeGameSlot(int wanted, uint32_t virtualBits);
    void HoldRealToys();
    bool Identify(const uint8_t* report, size_t size); // a block 0 answer asked by Identify's query: taken, not shown
    bool AnswerCopy(int slot, const uint8_t* command, size_t size);
    void StartReading(int real, Clock::time_point now);
    void Placed(int real, Clock::time_point now);
    void PlayWhileReading(int real, Clock::time_point now);
    void ReadInPlay(int real); // the toy played directly is read whole: the game plays its copy from now on
    void UseCopy(int game, const FigureData& toy, const RealCopies::Plan& plan);
    void Pump(Clock::time_point now);
    bool TakeToyAnswer(const uint8_t* report, size_t size, Clock::time_point now); // ours: taken, not shown
    void EndOperation(bool done);
    void Release(int game); // the game's slot's toy is gone
    std::unique_ptr<PortalBackend> m_real;
    EmulatedPortal& m_virtual;
    std::mutex m_mutex;
    int m_gameSlot[Slots]; // per real slot: the game's slot, -1
    int m_realSlot[Slots]; // per game slot: the real slot, -1
    std::deque<Report> m_answers; // the virtual slots' answers, read first
    // Per game slot: the tag serial the game read from its real toy (block 0), and whether it is held after a reset.
    struct Toy
    {
        bool known = false, held = false, arrived = false; // arrived: report its arrival in the next status
        uint8_t serial[4] = {};
        bool copy = false; // the game plays `image`, the toy's copy
        bool unread = false; // held while it was played and read (Reading::InPlay): read again once it is back
        FigureData image{};
    };
    Toy m_toys[Slots];
    std::chrono::milliseconds m_holdTime;
    Clock::time_point m_holdUntil{};
    // Per real slot: a toy present and not mapped yet, being identified (when its block 0 was last asked; 0: not asked).
    bool m_identifying[Slots] = {};
    Clock::time_point m_asked[Slots] = {};

    // The copies: per real slot, a toy being read whole (or waiting for the player's choice) before the game sees it.
    RealCopies* m_copies = nullptr;
    enum class Reading
    {
        None,
        Reading,
        Waiting,
        Stuck, // read, but no slot of the game was free: left alone until it is lifted
        InPlay // its copy unchanged: played directly, the copy filled from the game's reads and ours
    };
    struct ReadState
    {
        Reading state = Reading::None;
        int block = 0;
        int unanswered = 0, refused = 0;
        FigureData image{};
        Clock::time_point started{};
        Clock::time_point asked{};
        std::chrono::milliseconds longestReply{};
        uint64_t have = 0, stale = 0; // InPlay: the blocks read, and those the game wrote after we asked for them
        int ours = 0; // InPlay: blocks read by us once the game had left it alone
        Clock::time_point gameUsed{}; // InPlay: the game's last command to it
    };
    ReadState m_reading[Slots];
    // One block command of the mixed portal's own at a time, so that a failure answer (which names no slot) is known.
    struct Operation
    {
        enum class Kind
        {
            None,
            Read, // a block of a toy being read whole (`real`)
            Write, // a block of a copy to its toy (`game`), then
            Check // read back
        } kind = Kind::None;
        int real = -1, game = -1, block = 0, tries = 0, refused = 0; // refused: tries answered with a failure
        bool sent = false, refusedThisTry = false;
        uint8_t data[FigureBlockSize] = {}; // Write and Check: the block sent
        Clock::time_point asked{};
    };
    Operation m_operation;
    // When the block command waiting for the real portal's answer was sent, ours (m_operation, Identify's query) and the
    // game's; the game's commands that came while ours waited, sent after it.
    Clock::time_point m_oursAsked{}, m_gameAsked{};
    std::vector<std::vector<uint8_t>> m_held;
    static bool Waiting(Clock::time_point asked, Clock::time_point now); // sent, not answered, not given up yet
    bool Asked(Clock::time_point now)
    {
        return Waiting(m_oursAsked, now) || Waiting(m_gameAsked, now) || !m_held.empty();
    }
    bool WriteReal(const uint8_t* command, size_t size); // the game's Q, W or C
    struct ToyWrite
    {
        int game, block;
    };
    std::deque<ToyWrite> m_writes; // waiting for m_operation
};

// Tests (ARKEYAN_PORTAL=fake-real): a "real" portal that is an emulated one holding the dumps of ARKEYAN_PORTAL_FAKE_REAL (comma
// separated), with a real portal's pace, run behind AsyncPortal as a HID portal is. It stands for the hardware in the mixed
// portal's checks (ArkeyanPortalTest, tools/regress/toybox_window.sh); the dumps are never written. `model`: the portal it
// says it is.
std::unique_ptr<PortalBackend> CreateFakeRealPortal(
    const std::string& dumps, const PortalModel& model = EmulatedPortalModel("ssa"));
