#pragma once

#include "host/figures/figure_data.h"
#include "host/portal_identity.h"
#include "netplay/protocol.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The Skylanders "Portal of Power". Every portal model speaks the same command protocol: reports of at most
// 32 bytes whose first byte is a command letter (R reset, A activate, S status, Q query block, W write block,
// C colour...). The Xbox 360's 2-byte report header is added and removed by the XAM layer (kernel/portal.cpp).
// See docs/runtime/host/portal.md.

constexpr size_t PortalReportSize = 32;

// Picks the portal (ARKEYAN_PORTAL=auto|real|hid|usb|emulated|none|fake-real, default auto: a real portal plugged in at launch,
// otherwise the emulated one; real waits for a real portal to be plugged in) and installs the figure hotkeys. The
// emulated portal starts as the last session left it (portal.txt in the save folder; empty the first time), or with
// the figures listed in ARKEYAN_PORTAL_PLACE instead. Call after SDL_Init.
void PortalInit();

// [portal] keep_real_copies (off by default): a mixed portal keeps a synced copy of each real toy in the collection
// (docs/runtime/host/portal.md "Copies of real toys"). Call before PortalInit.
void PortalSetKeepRealCopies(bool on);
// A real toy whose toy and copy both changed since the last sync: not shown to the game until PortalChooseReal.
struct PortalRealChoice
{
    std::string path; // the copy
    FigureData toy;   // the toy as read
};
std::vector<PortalRealChoice> PortalRealChoices();
// Keeps the toy's progress (`keepToy`) or the copy's; the other side is backed up first. Then the game gets the toy.
void PortalChooseReal(const std::string& path, bool keepToy);
// How many blocks did not reach a real toy since the start (each kept in its copy; the next placement updates the toy).
uint64_t PortalRealWriteFailures();
// Whether this run keeps the copies (the setting on and a mixed portal): the Toy Box asks and warns for them.
bool PortalKeepsRealCopies();

// False when no portal is attached; the title then asks the player to connect one.
bool PortalIsConnected();
// At exit: deactivates a real portal, which a computer keeps powered (an active wireless portal drains its battery).
void PortalShutdown();

// Sends one command. Returns false if the portal went away.
bool PortalWrite(const uint8_t* command, size_t size);

// One sound block of the Traptanium speaker, without the Xbox 360's `0B 17` header (host/portal_speaker.h): to a real
// portal with a speaker, else to the computer's audio. `M` (on, off) comes through PortalWrite like any command.
void PortalSpeakerSound(const uint8_t* block, size_t size);
// The same speaker on a console whose portal takes 16-bit samples at 8 kHz, not coded blocks (host/local_portal.cpp).
void PortalSpeakerSamples(const int16_t* samples, size_t count);
// The "Portal sound" switch ([<game>.audio] portal_sound, the F3 menu): off, the speaker's blocks go nowhere.
void PortalSetSound(bool on);
// Whether this game's own console portal has a speaker (the menus offer the switch only then).
bool PortalGameHasSpeaker();

// Copies the next report from the portal and returns its size, 0 if none is pending. Never blocks.
size_t PortalRead(uint8_t* report, size_t capacity);

// Emulated portal only: puts the figure dump at `path` on the portal (written back when the title saves
// progress to it). Returns the slot, or -1.
int PortalPlaceFigure(const std::string& path);
// The same in `slot` if it is free, else in the first free slot. For swaps, use PortalReplaceFigures.
int PortalPlaceFigureAt(const std::string& path, int slot);
struct PortalFigureChange
{
    int slot;
    std::string path; // empty: take this slot off
};
// Loads and locks all replacements before changing exact slots together. False leaves the portal as it was.
// Both halves of a swapper and both players of a swap belong in the same call.
bool PortalReplaceFigures(const std::vector<PortalFigureChange>& changes);
void PortalRemoveFigure(int slot);
// Swaps the hotkey figure for the folder's next dump (F7, [input] pad_toybox_add).
void PortalPlaceNextFigure();
// Takes every figure off (F8, the Toy Box's "Clear portal", [input] pad_toybox_clear).
void PortalRemoveAllFigures();
// The keys (SDL scancodes) that place the folder's next figure and clear the portal: F7 and F8 until set ([input]
// key_toybox_add, key_toybox_clear).
void PortalSetHotkeys(int addScancode, int clearScancode);

// Emulated portal only (false / empty otherwise).
constexpr int PortalSlotCount = 16;
// The Toy Box can put figures on the portal: the emulated portal, or the virtual seats of a mixed one.
bool PortalIsEmulated();
// A real portal is plugged in and the Toy Box's virtual seats share the game's portal with its toys (MixedPortal,
// docs/runtime/host/portal.md "Mixed portal"); ARKEYAN_PORTAL_VIRTUAL=0 keeps the real portal alone.
bool PortalIsMixed();
// The game's slot holds a toy of the real portal (mixed portal): not the Toy Box's to change.
bool PortalSlotIsReal(int slot);
// Path of the dump in `slot`, empty if the slot is free.
std::string PortalSlotFigure(int slot);
// The game's folder of portal.txt and toybox.link (ARKEYAN_SAVE_DIR, else the player profile's folder for the game; empty:
// the current folder). The launcher computes the same (its SessionFile).
std::string PortalSessionFolder();

bool PortalSeatWritable(int player);
int PortalOnlineSlot(int seat, int half = 0);
std::array<uint8_t, PortalSlotCount> PortalOnlinePlayers();
bool PortalPrepareOnline(bool host, const netplay::PortalEvent& event);
bool PortalApplyOnline(const netplay::FrameEvents& events);
void PortalFinishOnline();
// The guest's own figures at a hash checkpoint: taken when its hash is posted, kept once both games matched there.
void PortalCheckpoint(bool agreed);
// The session ended and this game goes on alone; after a desync the guest's figures go back to the last agreed
// checkpoint and the game's later writes stay in memory.
void PortalPeerLeft(bool desync);

// What the title saw of each slot, from the traffic (any portal, real or emulated): the status reports' presence and
// the blocks it read or wrote since the toy arrived. The Toy Box uses it to tell when the title took a figure, and to
// show a real portal's toys.
struct PortalSlotSeen
{
    bool present = false;
    uint64_t arrived = 0;   // SDL_GetTicksNS() of the status report that showed it (0: unknown)
    uint64_t lastRead = 0;  // of the last block read from it, 0 if none yet
    uint64_t headRead = 0;  // of the last read of block 0, where the title starts reading a toy; 0 if none yet
    uint64_t blocks = 0;    // bit n: block n of `data` is known
    FigureData data{};
};
PortalSlotSeen PortalSeen(int slot);

// The colour of the portal's light as the title last set it with `C r g b` (any portal, real or emulated). Giants
// fades it through the colours of the wheel; it is the only light command seen so far (docs/runtime/host/portal.md).
struct PortalLightState
{
    bool set = false;       // the title has sent at least one colour
    uint8_t r = 0, g = 0, b = 0;
    uint64_t changed = 0;   // SDL_GetTicksNS() of the last colour command
    uint64_t commands = 0;  // how many colour commands since the start
};
PortalLightState PortalLight();
// How many times the title reset the portal (`R`, any portal): it does when it loads (Giants in bursts); the Toy Box's
// figures start over then (host/toybox/in_play.h).
uint64_t PortalResets();

// The real portal the game reads, for the F3 menu's Portal page: what its own reader knows, nothing opened or asked.
struct PortalRealState
{
    bool real = false;      // there is one to read: plugged in when the game started, or waited for
    bool connected = false; // plugged in now
    bool answered = false;  // it gave its id
    const char* model = nullptr; // from that id; null: unknown
    PortalVerdict verdict = PortalVerdict::Unknown; // what this game does with that model
    bool operator==(const PortalRealState&) const = default;
};
PortalRealState PortalReal();

PortalProblem PortalSystemProblem();

// True if the colour is not black.
inline bool PortalLightOn(const PortalLightState& light) { return light.set && (light.r | light.g | light.b) != 0; }

// --portal-probe: looks for real portals on every transport (HID, USB), opens and queries each one, prints one JSON
// object per line on stdout, then {"done":true,"count":N}. Returns the exit code (0). Contract: docs/runtime/host/portal_probe.md.
int PortalProbeMain();
// --portal-toys: the toys on a real portal while no game runs, for the launcher: JSON lines on stdout as toys are put on,
// lifted and written, commands on stdin (`write <slot> <hex>`, `quit`). Contract: docs/runtime/host/portal_toys.md.
int PortalToysMain();
// `text` as a JSON string, quotes included (the --portal-probe and --portal-toys lines).
std::string PortalJsonString(const std::string& text);

// ARKEYAN_PORTAL_LOG=1 traces portal traffic and the title's own portal log.
bool PortalLogEnabled();
