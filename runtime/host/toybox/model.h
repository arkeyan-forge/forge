#pragma once

// The Toy Box's state and logic (docs/runtime/host/toybox_ux.md): the seats of the portal along the top, your figures
// for the chosen seat as one grid (the shelf: each figure once, favourites and recent first), the Figure page (three
// main actions, the rest behind More), Edit stats, Add a figure, names, Manage, the quick swap wheel. No drawing here: draw.cpp
// shows a Model and calls its actions, toybox.cpp feeds it the input. Everything runs on the host's main thread.
#include "host/collection/collection.h"
#include "host/collection/icons.h"
#include "host/collection/search.h"
#include "host/collection/upgrades.h"
#include "host/toybox.h"
#include "host/toybox_host.h"
#include "host/portal.h"
#include "host/toybox_link.h"
#include "host/toybox/creation_rows.h"
#include "host/toybox/grid.h"
#include "host/toybox/look.h"
#include "host/toybox/nav.h"
#include "host/toybox/owner.h"
#include "host/toybox/put_on.h"
#include "host/toybox/real_copy.h"
#include "host/toybox/seat_rows.h"
#include "host/toybox/stats_rows.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <utility>

namespace toybox
{
    // Everything the player can do with a pad, the keyboard or the mouse, as the design's verbs (section 8).
    enum class Command
    {
        None,
        Up,
        Down,
        Left,
        Right,
        Accept,
        Back,
        Options,
        View,
        PreviousSection,
        NextSection,
        Delete,
        Start,
        NextRow, // Tab: Home's next row (seats, search and filters, the grid), round the end
        PreviousRow // Shift+Tab
    };

    enum class Screen
    {
        Home,      // the seats along the top, your figures for the chosen seat below
        Figure,    // screen 7
        Pin,       // screen 7's "Pin to the wheel" place picker
        Backups,   // Figure → Restore a backup
        Swap, // Figure or Add → Swap halves: the carousel over a swapper's halves (docs/runtime/host/toybox_ux.md)
        Stats, // Edit: every row the figure has, its upgrades inline (stats_rows.h)
        Pick, // Edit → Hat or Villain: the choices in a grid, each with its picture
        Creation, // Imaginators: a creation crystal's editor (name, class, element, level, parts, colours)
        Add, // screen 8
        Name, // screen 9
        Manage, // screen 10
        Wheel, // screen 4, over the game
        WheelList, // screen 5, over the game
        Menu, // the F3 menu: a side panel over the game (docs/runtime/host/gamemenu.md)
        // The full screens beside the rail (look::Page), opened from the F3 menu or the rail.
        Settings, // the settings a player changes in play, in groups
        Achievements, // the title's achievements and the player's unlocks
        Commands, // Controls: the keyboard, pad and mouse bindings
    };

    // A place on the portal (catalogue seats) and what is on it.
    struct SeatState
    {
        collection::Seat seat;
        int slot = -1; // the emulated portal's hardware slot it uses
        std::string path; // the dump on it; empty: free
        std::string previous; // what was there before the last change (Undo)
        uint64_t placedAt = 0; // SDL_GetTicksNS() of the last change, 0: none
        bool waiting = false; // the title has not read it since
        bool late = false; // ...for more than 20 s
        // A real portal: what the title read from the toy.
        bool physical = false;
        uint16_t physicalType = 0, physicalVariant = 0;
        bool physicalKnown = false; // block 1 was read
        std::string physicalSerial; // block 0 was read: its serial, 8 hex digits
        int physicalLevel = 0;
        uint32_t physicalGold = 0;
        // A swapper (Swap Force) takes two hardware slots: `path` / `slot` hold its top, these its bottom. Empty / -1 for
        // any other figure. (Appended last: SwapPlayers fills a seat by position.)
        std::string path2;
        int slot2 = -1;
        int retakes = 0; // put on again since the last change, the game not reading it (host/toybox/retake.h)
        // A real swapper's bottom, read from `slot2` (its top in `slot`, `physicalType`): the game plays both as one.
        uint16_t physicalType2 = 0, physicalVariant2 = 0;
        // A mixed portal: a real swapper half the game plays with this seat's lone virtual half of the other kind (one
        // Skylander, the game pairs the halves on the portal); -1 none.
        int realHalfSlot = -1;
        uint16_t realHalfType = 0, realHalfVariant = 0;
    };

    // A modal question over the current screen.
    struct Dialog
    {
        std::string title, text;
        std::vector<std::string> buttons;
        int focused = 0;
        bool hold = false; // the first button needs A held for a second (reset, delete)
        std::function<void(int)> done; // the button chosen; -1 for B
    };

    // Add a figure: one card per character, its versions in the side panel.
    struct Version
    {
        uint16_t type = 0, variant = 0;
        std::string name, edition; // edition: a same-tag edition (created as the plain toy, the edition recorded)
        collection::VariantKind kind = collection::VariantKind::Base;
        int owned = 0;
        std::string game; // the short name of the game it came with ("Giants")
    };

    struct NameEntry
    {
        enum class Purpose
        {
            NewFigure,
            Rename,
            Nickname,
            Search,
            ToyName,
            Number, // Edit: a number, the keyboard on its digits
            RoomCode // F3 > Online: the friend's room code
        } purpose = Purpose::Rename;
        std::string text, title;
        size_t cursor = 0; // byte offset
        size_t limit = 40; // characters
        std::vector<std::string> suggestions;
        int focus = 0; // 0..suggestions-1: suggestions; then the keys
        int keyRow = 0, keyColumn = 0;
        bool onKeys = false;
        bool shift = true;
        bool symbols = false;
        std::function<void(bool, const std::string&)> done;
    };

    // Swap halves: the pair it opened on, the halves picked (nothing is written before Confirm: collection::ApplySwap).
    struct SwapState
    {
        std::string top, bottom; // empty: none (from Add, or a half on its own)
        collection::SwapHalf pick[2]; // the top, the bottom
        int row = 0; // 0 the top's row, 1 the bottom's, 2 Confirm
        bool choosing = false; // the focus is in the side panel's exact choices for `row`
        int choice = 0;
        bool fromAdd = false; // Confirm names it and offers a seat, as Add's Create
    };

    // One line of Swap halves' side panel: one of the player's halves, else a new one in a version.
    struct SwapChoice
    {
        collection::SwapHalf half;
        std::string refusal; // why it can't be taken; empty: it can
    };

    struct ManageState
    {
        int section = 0; // Trash, Backups, Import, Export, Unknown, Tidy
        bool inPanel = false;
        int item = 0;
        std::vector<collection::TrashEntry> trash;
        std::vector<int> withBackups; // figures with at least one backup
        std::vector<int> unknown; // figures the catalogue does not know
        std::vector<std::string> starters;
        std::string importFolder, exportFolder;
    };

    struct WheelState
    {
        int seat = 0; // index in Model::seats
        int page = 0; // 0 to collection::WheelPages - 1
        bool paged = false; // a page past the first holds a figure: the page dots and their hint show
        std::vector<collection::WheelPlace> places; // 8, of `page`
        std::vector<int> figures; // per place: index in Model::figures, -1 empty
        int aimed = -1; // -1: the centre (cancel)
        uint64_t pinHoldStart = 0;
    };

    struct StatsState
    {
        int figure = -1;
        FigureData tag{};
        figures::FigureStats stats;
        bool dirty = false;
        int row = 0; // the focused row (in Model::StatsRows)
        float scroll = 0; // the list's scroll, in pixels
        // A swapper's bottom (index in Model::figures, -1: none): it keeps its own upgrades, edited here too.
        int bottom = -1;
        figures::FigureStats bottomStats;
        bool bottomDirty = false;
        collection::UpgradeTable table, bottomTable; // the upgrades of the figure (a swapper's top) and its bottom
        // Left / Right held on a number: the repeats so far, stats_rows::Faster.
        int repeats = 0;
        uint64_t steppedAt = 0;
        int stepped = 0; // +1 / -1
        enum class Picking
        {
            Hat,
            Villain
        } picking = Picking::Hat; // what the Pick grid chooses
        int pick = 0, pickTop = 0; // the Pick grid's focused choice (in Model::PickItems), its first row shown
        bool Changed() const { return dirty || bottomDirty; }
    };

    // The creation editor: rows 0 name, 1 class, 2 element, 3 level, then the creation's parameters
    // (figures::CrystalParams), then Cancel and Save.
    struct CreationState
    {
        int figure = -1;
        figures::CrystalStats crystal;
        uint16_t type = 0; // the crystal's toy type (its element): changes only on a crystal made here
        bool virtualCrystal = false; // no factory signature: made here
        bool dirty = false;
        bool made = false; // the file has a creation: a blank one is written only on Save
        bool advanced = false; // class, element and parts shown
        int row = 0;
        float scroll = 0; // the list's offset, kept so the focused row shows
        std::vector<creation_rows::Item> Rows() const
        {
            return creation_rows::Rows(
                made, advanced, figures::CrystalUpgradeGroups[3].firstBit, int(figures::CrystalParamCount));
        }
    };

    // One line of the F3 menu's panel or of the Settings page.
    struct MenuRow
    {
        enum class Kind
        {
            Slider,
            Toggle,
            Choice,
            Action
        } kind = Kind::Action;
        std::string label, value; // value: "70 %", "On", "60", "Auto"; empty for an action
        int percent = 0; // Slider: 0-100
        bool nextStart = false; // applies at the next start (the row says so)
        std::string section; // the header of its group (Game, Video, Audio, Debug, Help), drawn above its first row
        // Settings: the group heading above the row when it is the first of its group, what it does (one line), its cost
        // to the graphics card (0-5 steps; -1: none worth saying), and for a choice its place among its values.
        std::string heading, help;
        int cost = -1;
        int option = 0, options = 0;
        std::string unavailable; // why it cannot change now (the row greyed, this said under its help); empty: it can
    };

    // One line of the F3 menu's Commands page: an action with a cell per column (Model::CommandHeaders: the keyboard's
    // key, the pad's button, the mouse's button), the mouse's switch (`value`: On / Off), or one of the page's own actions
    // (no cells, no value).
    struct CommandLine
    {
        struct Cell
        {
            std::string text;
            bool editable = false; // a stick direction's pad cell is not, nor a Toy Box key's pad and mouse cells
            bool conflict = false; // a key another row has too (commands::SlotConflict): drawn red
        };
        std::string label;
        std::vector<Cell> cells;
        std::string value;
    };

    class Model
    {
    public:
        // --- Data ------------------------------------------------------------------------------------------------------
        std::string game = ToyboxGameId(); // the game this runtime runs ("ssa", "giants")
        int LevelCap() const { return figures::LevelCap(game); } // the level cap of that game: 10 or 15
        std::string UpgradeLanguage() const; // the upgrades' texts: the running game's language
        // The hats of that game for the hat picker (0 first: none), empty when the catalogue lists none (Spyro's
        // Adventure: the number is edited); a hat's name ("Hat 7" when not listed).
        std::vector<uint16_t> Hats() const;
        static constexpr int PickColumns = 6; // the Pick grid
        // A choice of the Pick grid: a hat or a trap's villain, its name and picture.
        struct PickItem
        {
            uint16_t id = 0;
            std::string name, picture;
        };
        std::vector<PickItem> PickItems() const;
        std::string HatName(uint16_t hat) const;
        const collection::Game* gameInfo = nullptr;
        bool realPortal = false; // read-only seats from the traffic
        int localPlayers = 2; // players on this computer (game::Adapter::LocalPlayers): Players 3 and 4 get seats
        // The game's player (0 to 3) of a portal slot's figure (game::Adapter::PlayerOfSlot), -1: nobody yet.
        int (*playerOfSlot)(int slot) = nullptr;
        bool swapInTurn = false; // game::Adapter::swapInTurn
        bool arriving = false; // the game brings a figure in (game::FigureArriving), set every frame
        int askedSeat = -1; // the seat the game's prompt asks for, -1: none; set every frame
        const Owner* owner = nullptr; // who drives it (toybox.cpp); nullptr: anyone
        int ownSeat = -1; // the opener's Skylander seat: a figure put there closes it (puton::Closes), -1: none
        // A real portal with virtual seats: its toys' seats read-only, the others as on the emulated one.
        bool mixed = false;
        // That portal keeps a copy of each real toy ([portal] keep_real_copies): no manual copy, the questions, the notice.
        bool keepRealCopies = false;
        // A real toy waits for the player's "which one to keep" while the Toy Box is closed: toybox.cpp opens it.
        bool RealChoiceWaiting() const { return m_realWaiting; }
        std::vector<collection::Figure> figures; // every dump but the untouched starters
        std::vector<SeatState> seats;
        std::string search;
        bool foreignOpen = false; // "Not for this game" unfolded
        // The shelf's filters and sort (docs/runtime/host/toybox_ux.md "Search, filters and sort"); -1 or empty: all.
        int filterElement = -1; // a collection::Element
        std::string filterGame; // a game that reads the toy ("giants": Works in)
        int filterCategory = -1; // a collection::Category
        collection::Sort sort = collection::DefaultSort; // Init reads the saved one (collection::GetSort)
        bool filtersOpen = false; // the Sort and filter panel is open over the shelf
        int filterRow = 0; // its focused row (PanelRow)
        int shownCount = 0; // the cards the shelf shows (BuildList)
        std::string moving; // the card the sheet's Move carries (pad, keyboard); empty: none

        // --- Navigation ------------------------------------------------------------------------------------------------
        Screen screen = Screen::Home;
        bool open = false;
        int seat = 0; // the chosen seat (lit gold)
        // Home's rows, top to bottom; each remembers its place: `column`, `barColumn`, `list.cursor`.
        enum class Row
        {
            Seats, // the seats, then Add a figure and Manage
            Banner, // the starter pack's button, while it is offered (ShowsStarter)
            Bar, // the search field, Sort and filter
            Grid // your figures for the chosen seat
        };
        Row homeRow = Row::Grid;
        int column = 0; // the top row's place: the seats, then Add a figure, Manage
        int barColumn = -1; // 0 the search field, 1 Sort and filter; -1: not visited yet (nav::Land)
        bool gridKnown =
            true; // the grid kept its place (false: rebuilt for another seat while the focus was elsewhere)
        static constexpr int BarCount = 2;
        // Where the drawing put each row's things (x extents), so that Up and Down keep the column: the seats row's
        // places, the bar's two, the grid's columns.
        std::vector<nav::Span> seatSpans, starterSpans, barSpans, gridSpans;
        // The seats as drawn, row by row (seat_rows::Rows); empty before the first frame: one row.
        std::vector<std::vector<int>> seatRows;
        // The game's starter pack (collection::OffersStarterPack), worked out by Reload: not per frame.
        bool starterOffered = false;
        std::string starterNames; // "Wash Buckler, Blast Zone, Ninja Stealth Elf"; empty: the game has no pack
        Grid list; // your figures for the focused seat (Home, WheelList)
        int figure = -1; // the Figure page's figure
        int figureAction = 0;
        bool figureMore = false; // the Figure page shows its other actions (More)
        bool figureSeats = false; // ...or Put on the portal's places (sheet::Places)
        bool figureDetails = false; // ...and the technical details (Details)
        std::optional<uint8_t>
            trapPick; // a trap's Villain row: the choice before A puts it in (0: none; unset: as held)
        int pinPlace = 0, pinPage = 0;
        int backup = 0;
        std::vector<std::string> backups;
        StatsState stats;
        SwapState swap;
        CreationState creation;
        Grid add; // Add a figure: characters
        std::vector<const collection::Toy*> addToys; // per cell (Cell::figure indexes it)
        bool addVersions = false;
        int addVersion = 0;
        int addSeat = -1; // opened from that seat's +: the figure made goes onto it (-1: none)
        bool addFromList = false; // opened from the list's own card: its chosen seat is offered first
        bool addFits = false; // only the toys addSeat takes, then "Show all figures" (the grid's last cell, a Fold)
        std::vector<Version> versions;
        NameEntry name;
        ManageState manage;
        WheelState wheel;
        std::vector<Dialog> dialogs;
        uint64_t holdStart = 0; // A held on a hold button (dialog), since
        float holdProgress = 0;

        // --- The F3 menu: the side panel, then the full screens beside the rail -------------------------------------------
        // The panel's rows (look::MainRows): Volume, Resume, Toy Box, Achievements, Settings, Performance, Report a problem,
        // Quit to the launcher.
        enum MainRow
        {
            MainVolume,
            MainResume,
            MainToyBox,
            MainAchievements,
            MainSettings,
            MainPerformance,
            MainReport,
            MainQuit,
            MainPlayOnline
        };
        int menuRow = MainResume;
        std::vector<MenuRow> MainRows() const;
        void OpenMenu();
        void FocusMenuRow(int row, int step); // the mouse: focus the row, then step -1 / +1 (a value) or 0 (do it)
        void SetVolumeAt(int percent); // the mouse on the volume's track
        // The Settings page: the rows shown (a game without a known FXAA pass has no edge smoothing row, one without a
        // speaker no portal sound), the focused one, the list's scroll (pixels, kept by the drawing).
        std::vector<MenuRow> SettingsRows() const;
        std::vector<MenuRow>
        MenuRows() const; // every setting, by menu.cpp's own order (SettingsRows picks and groups them)
        int SettingsRowTotal() const;
        int settingsRow = 0;
        float settingsScroll = 0;
        // The row the list last scrolled to: the wheel's scroll stays until the focus moves (-1: follow it now).
        int settingsFollowed = -1;
        // Whose rows the list shows: Settings', Extras' (tweaks, cheats), Portal's or Online's.
        look::Page listPage = look::Page::Settings;
        void FocusSettingsRow(int row, int step); // the mouse: focus it, then step -1 / +1 or 0 (do it)
        // A page beside the rail (from the F3 menu, the rail or LB / RB). `fromMenu`: B comes back to the panel.
        void OpenPage(look::Page page);
        void FollowPortal(); // the Portal page: redrawn when the portal or its setup changes
        void FollowRoom(); // the Online page: the room as the launcher says it, and its notices
        void OpenRoomCode(); // Join a room: the keyboard for the friend's code
        look::Page CurrentPage() const; // the page shown (the Toy Box for its own screens)
        bool fromMenu = false; // the full screen was opened from the F3 menu: B goes back to it
        void Leave(); // B on a page beside the rail: back to the F3 menu when it opened it, else close
        // The rail's pad focus: Left from a page's leftmost element. Up / Down walk its rows (a look::Page), A opens
        // one, Right or B give the focus back to the page, which kept its own.
        bool railFocus = false;
        int railRow = 0;
        int RailPages() const;
        int RailRows() const; // the pages, then Report a problem with the F3 menu
        void FocusRail();
        // "Report a problem" (F3 panel, the rail): save the report, copy the game log, open GitHub or the Discord.
        void OpenReport(int focused = 0);
        // The toys on the portal for a report, by the catalogue's names: never a name the player gave.
        std::string ToysForReport() const;
        // The Achievements page: the title's list (ToyboxAchievements, read when the menu or the page opens), its tab
        // (0 all, 1 unlocked, 2 locked), the focused card among the tab's and the first grid row shown.
        std::vector<ToyboxAchievementRow> achievementRows;
        int achievementTab = 0, achievementCursor = 0, achievementFirstRow = 0;
        int achievementFollowed = -1; // as settingsFollowed
        // The wheel (down > 0) on Settings or Achievements: the list scrolls, the focus stays.
        void ScrollPage(float rows);
        std::vector<int> AchievementsShown() const; // indexes of achievementRows in the tab
        int AchievementsUnlocked() const;
        void FocusAchievement(int index); // the mouse: an index of AchievementsShown
        void SetAchievementTab(int tab);
        // The menu's Commands page (menu.cpp): a row per action of the game (game::Adapter::inputRows), a column per device.
        enum class Waiting
        {
            None,
            Key,
            PadButton,
            MouseButton
        };
        int commandRow = 0, commandColumn = 0;
        Waiting waiting = Waiting::None; // a key or pad cell waits for the next key or button
        bool settle =
            false; // a binding was just taken: the pad does nothing on the page until every button is released
        std::vector<std::string> CommandHeaders() const;
        std::vector<CommandLine> CommandLines() const;
        void FocusCommand(int row, int cell); // the mouse: focus that cell (-1: the row) and do it
        void TakeKey(int scancode); // the key the page waits for (an SDL_Scancode; 0: Escape, cancels)
        void TakePadButton(int button); // the pad button it waits for (toybox::pad::Held's numbers)
        bool WaitsForSecondButton() const; // a shortcut has its first button
        bool CanRemoveShortcut() const; // the focused line is a shortcut the player may leave without a button
        void TakeMouse(int button); // the mouse button or wheel tick it waits for (a mouse::Button; None: not one)

        // --- Messages --------------------------------------------------------------------------------------------------
        uint32_t lightRgb = 0; // the portal's light as the game last set it, in 4 steps per channel (0xRRGGBB); 0 = off
        std::string fps; // the FPS counter's text ("30 FPS"), empty: off; set by toybox.cpp, drawn in the corner
        // The game asks for a figure ("Put a Skylander for Player 1", from the prompt), empty: it does not; set by
        // toybox.cpp while the prompt lasts, shown at the top centre over the game.
        std::string prompt;
        // The game's message for a player it has no art for (ToyboxSetCaption): white lines ('\n' between), then a yellow
        // one, big at the centre over the game while the Toy Box is closed; both empty: none.
        std::string caption, captionAccent;
        std::string
            toast; // shown 5 s (6 s for long ones), in the Toy Box and over the game; slides in, fades out (look.h)
        uint64_t toastSince = 0, toastUntil = 0; // shown from, until; then its fade out
        // What the toast is: a notice (bottom right), an achievement (top right: its caption, picture and points) or a
        // figure just put on a seat (bottom left: its picture, its seat and level).
        enum class ToastKind
        {
            Notice,
            Achievement,
            Figure
        } toastKind = ToastKind::Notice;
        std::string toastCaption; // an achievement's line over its name ("ACHIEVEMENT"); empty: a notice
        uint32_t toastPoints = 0; // an achievement's
        std::string toastFigure; // a figure toast's dump
        int toastSeat = -1; // ...and its seat
        collection::Image toastPicture; // an achievement's picture; empty: none
        uint32_t toastSerial = 0; // a new number with each picture (draw.cpp keeps the last one scaled)
        void Notice(const std::string& text, uint64_t seconds) { Toast(text, seconds); } // ToyboxNotice (host/toybox.h)
        // ToyboxAchievement (host/toybox.h): the achievement's name, its points, its picture (may be empty); 6 s.
        void Achievement(const std::string& title, uint32_t points, collection::Image picture);
        int tidied = 0; // figures this start's tidy moved (the one-time message)

        // --- Calls from toybox.cpp -----------------------------------------------------------------------------------
        void Init(bool real);
        void Open(Screen screen = Screen::Home, int seatIndex = 0);
        void Close();
        void Run(Command command);
        void Hold(bool held, uint64_t now); // A (Enter, the mouse) held: hold buttons
        void Type(const std::string& utf8); // text from a keyboard
        void Backspace();
        // Once per frame while anything is shown: the portal's state, waiting seats, timeouts. True if it changed.
        bool Tick(uint64_t now);
        bool Dirty() const { return m_dirty; }
        void Clean() { m_dirty = false; }
        void Touch() { m_dirty = true; }
        // A dragged card dropped on a seat: put on, as a double click on it puts it on the chosen seat.
        void DropCard(int seatIndex, const std::string& path);
        // A card put just before the card of `before` (empty: last) in the Custom sort, by a drop or Move.
        void MoveCard(const std::string& path, const std::string& before);
        // A seat's figure dropped on another seat (moved there, or "Swap players?"), or on the shelf (`to` -1: taken off).
        void DropSeat(int from, int to);

        // Wheel (toybox.cpp aims it from the stick, the arrows or 1-8).
        void OpenWheel(int seatIndex);
        // Takes a seat's figure off the portal (the take-off shortcut too); a real portal's seats stay.
        void TakeOff(int seatIndex);
        void AimWheel(int place); // -1: the centre
        bool WheelPossible(
            const collection::Figure& f) const; // a player seat of this game reads it: it can be on the wheel
        void ConfirmWheel(); // swaps to the aimed figure (or cancels) and closes
        void WheelSeat(int step); // LB/RB: the next seat with a wheel
        void WheelPage(int step); // LT/RT: the seat's next page
        void WheelList(); // Y: the full list for that seat
        void PinFromWheel(uint64_t now, bool held); // X held on a place

        // --- The launcher's Toy Box window (host/toybox_remote.h): the same actions as the seats here -----------------
        // Each returns "" when done, else why not (toyboxlink::refusal). A card already on the other player's seat swaps
        // the players, as the wheel does.
        std::string RemotePut(int seatIndex, const std::string& path);
        std::string RemoteOff(int seatIndex);
        std::string RemoteSwap();
        std::string RemoteClear();
        std::vector<toyboxlink::Seat> RemoteSeats() const; // the seats as the window shows them
        // --- Actions the drawing's mouse areas call ----------------------------------------------------------------
        void FocusSeat(int index);
        void FocusColumnRow(int row);
        // An empty seat of the virtual portal: its + opens Add a figure for it (AddForSeat).
        bool OpenSeat(int index) const
        {
            const SeatState& s = seats[size_t(index)];
            return !realPortal && !s.physical && s.path.empty();
        }
        // Add a figure for that seat: the figure made there goes straight onto it.
        void AddForSeat(int index);
        void SeatOptions(int seatIndex); // a seat's right click
        void FocusBar(int index); // the search field (0) or Filters (1), without opening them
        void FocusCell(int cell, bool scroll = true); // the pointer passing over a card does not scroll
        void ActivateCell(int cell); // double click: put on
        void OptionsCell(int cell); // right click: Figure page
        bool ScrollList(int rows); // the wheel: the view moves, the focus stays; false when it did not move
        void FocusAction(int index);
        void FocusAddCell(int cell);
        void HoverAddCell(int cell); // focus only (a click on the focused card opens its versions)
        void FocusVersion(int index);
        void SwapFromAdd(const Version& version); // Add's Swap halves
        // Swap halves, for the drawing and the mouse: the half a pick stands for (one of the player's, else a new one),
        // whether a side changes, the side panel's lines, the warning over Confirm.
        collection::Figure SwapFigure(const collection::SwapHalf& half) const;
        bool SwapChanged(int side) const;
        std::vector<SwapChoice> SwapChoices(int side) const;
        std::string SwapWarning() const;
        bool SwapRefused() const; // a half picked can't be taken
        void SpinSwap(int side, int step);
        void PickSwap(int side, int choice);
        void OriginalBottom(); // the bottom of the top's character: the player's free copy, else a new one
        void ConfirmSwap();
        void FocusKey(int keyRow, int keyColumn);
        void FocusSuggestion(int index);
        void FocusManage(int section, int item, bool panel);
        void FocusStatsRow(int row);
        void OpenCreation(int index);
        void FocusCreationRow(int row); // mouse: a click focuses a row, a second one acts on it
        void FocusPick(int index); // a click: focus it; again: take it
        void FocusDialogButton(int index);

        // --- What the drawing asks ----------------------------------------------------------------------------------
        int SeatOf(const std::string& path) const; // -1 if not on a seat
        bool SeatWritable(int index) const;
        std::vector<bool> WritableSeats() const; // SeatWritable, by seat index
        int OwnSeat(int player) const; // the Skylander seat of the game's player (0 to 3) ("p1", "p2"), -1: none
        int
        OpenerSeat() const; // the Skylander seat of who opened it, -1: it opened by itself, or the launcher's window
        bool Swapping(int index) const; // the seat's figure waits for its turn (SwapPlayers)
        const collection::Figure* SeatFigure(int index) const; // null if empty or physical
        bool Accepts(const SeatState& s, const collection::Figure& f) const;
        // Why the seat would not take the card (PutOn's refusal, its toast aside); None: it would.
        puton::Refusal Refuses(int seatIndex, const std::string& path) const;
        std::string SeatLabel(int index) const; // "Player 1", "Magic item"
        std::string SeatTag(int index) const; // "P1", "Item"
        // A swapper is one card: its name (FigureName), level line (LevelLine) and busy state cover both halves, and
        // `figures` lists its top (a lone half is its own card).
        collection::Card CardFor(const collection::Figure& f) const;
        bool CardBusy(const collection::Figure& f) const;
        // Out of health (the game asked for the seat again while its figure was on it, or said the Skylander died): the
        // dumps that cannot play until the next level. The card and the seat show a red cross; they can still be picked.
        bool OutOfHealth(const collection::Figure& f) const { return outOfHealth.count(f.path) != 0; }
        bool MarkOutOfHealth(
            int seatIndex, bool certain); // true when a figure was marked; `certain`: the game said it died
        void ClearOutOfHealth();
        std::set<std::string> outOfHealth;
        std::string FigureName(const collection::Figure& f) const;
        std::vector<std::string> FigureActions() const; // the Figure page's lines
        std::vector<stats_rows::Item> StatsRows() const; // the Edit screen's rows, for its figure
        int64_t StatNumber(stats_rows::Row row) const; // a number row's value (Level, Gold...)
        // A trap's Villain row (host/toybox/trap_villain.h): the villains of its element, the one the row shows (chosen
        // or held; 0: none), and a villain picked with the mouse on the page's strip (put in at once).
        std::vector<const collection::Villain*> TrapVillainsOf(const collection::Figure& f) const;
        uint8_t TrapPick() const;
        // A villain's picture: the running game's, else the one of the game whose table it comes from (Trap Team's disc).
        std::string VillainPicture(const collection::Villain& villain, bool captured = true) const;
        void PickTrapVillain(uint8_t id);
        std::vector<std::string> ColumnRows() const; // the top row's places after the seats
        // The name of a toy on the Add a figure screen: a swapper's top is the swapper ("Boom Jet", not "Boom Jet (top)").
        static std::string AddName(const collection::Toy& toy);
        bool OwnsAnything() const { return !figures.empty(); }
        // The banner above the figures; an empty collection offers the pack among its choices instead.
        bool ShowsStarter() const { return starterOffered && OwnsAnything(); }
        int EmptyChoices() const { return starterNames.empty() ? 2 : 3; } // Add, Import, the starter pack
        void FocusStarter();
        void CreateStarter();
        // The Sort and filter panel: Sort by, then under "Show only" Element, Works in and Type, then Clear all. Left
        // and Right change a row's value (a filter's first is "All"), Accept changes it to the next.
        enum PanelRow
        {
            SortRow,
            ElementRow,
            WorksInRow,
            TypeRow,
            FilterRows // Clear all
        };
        std::string SortButtonLabel(collection::Sort shown, int filters) const; // "Sort: Element (2)"
        std::string FilterRowLabel(int row) const;
        std::string FilterValueLabel(int row) const; // the value now, "All elements"...
        void CycleFilter(int row, int step);
        void ClearSearch();
        void OpenFilters();
        void CloseFilters();
        // What is on, as the small tags above the shelf; each has an x (RemoveTag). The search is the field's own text.
        struct Tag
        {
            std::string text;
            int row; // the Filters row it belongs to
        };
        std::vector<Tag> Tags() const;
        void RemoveTag(int index);
        bool FiltersActive() const; // a search or a filter: the sort is neither
        void ClearFilters(); // all of them; the sort stays
        int OwnedCount(uint16_t type, uint16_t variant, const std::string& edition) const;
        std::string SectionLabel(const ListSection& section) const;
        std::string GameName() const;
        // The level a card shows: "Level 6", "Level 10 (15)" (collection::LevelText), or who holds the figure.
        std::string LevelLine(const collection::Figure& f) const;
        static constexpr int ListColumns = 6, AddColumns = 4, WheelPlaces = 8;
        static const std::vector<std::vector<std::string>>& Keys(bool french, bool symbols, bool shift);

    private:
        void Reload(); // figures from the collection
        void RefreshSeats(uint64_t now);
        struct RealToy // what the title read of a real toy
        {
            bool known = false;
            uint16_t type = 0, variant = 0;
            int level = 0;
            uint32_t gold = 0;
            std::string serial;
        };
        RealToy ReadRealToy(int slot) const;
        void SeatRealToys(); // the real portal's toys on the seats (a real portal, a mixed one)
        bool PlayersSettled() const; // Players 1 and 2 have in the game what their seats show, nothing included
        void FollowPlayers(); // each figure on the seat of the player who plays it in the game (playerOfSlot)
        int m_slotPlayer[PortalSlotCount] = {}; // its last answers: the player (1 to 4), 0: nobody
        void BuildList();
        // `forSeat`: the seat the figure made goes onto (addSeat); `fits`: only the toys it takes.
        void BuildAdd(collection::Element element = collection::Element::Count, int forSeat = -1, bool fits = false);
        void BuildVersions();
        void FixGrid(Grid& grid, int visibleRows);
        bool MoveGrid(Grid& grid, Command command); // false when the move would leave the grid
        void HomeStep(int step, bool wrap); // Up / Down (Tab) between Home's rows
        void JumpSection(Grid& grid, int step);
        void Toast(const std::string& text, uint64_t seconds = 5);
        void Ask(Dialog dialog);

        void RunRail(Command command);
        void RunHome(Command command);
        void RunList(Command command, bool wheelList);
        void RunBar(Command command);
        void OpenSearch();
        void RunFilters(Command command);
        void RunFigure(Command command);
        void RunPin(Command command);
        void OpenSwap(const std::string& top, const std::string& bottom, collection::SwapHalf topPick,
            collection::SwapHalf bottomPick, bool fromAdd);
        void RunSwap(Command command);
        collection::SwapHalf SwapDefault(int side, uint16_t type) const;
        std::string SwapRefusal(const collection::Figure& half) const;
        void RunBackups(Command command);
        void RunStats(Command command);
        void RunCreation(Command command);
        void SaveCreation(bool asked); // asked: the Save row, which also writes a blank crystal's first creation
        void RunPick(Command command);
        void OpenPick(StatsState::Picking picking);
        void OpenNumber(const std::string& typed = {}); // the focused number row: the keyboard in digits
        void SetStatNumber(stats_rows::Row row, int64_t value);
        void AcceptVillain();
        void OpenRename(int index, Screen back);
        void OpenSwapFor(const collection::Figure& f);
        void RunAdd(Command command);
        void RunName(Command command);
        void RunManage(Command command);
        void RunDialog(Command command);
        void RunMenu(Command command);
        void RunSettings(Command command);
        void RunAchievements(Command command);
        void RunCommands(Command command);
        void MainStep(int row, int step);
        void MenuStep(int row, int step);
        void OpenCommands();

        // Portal.
        bool PutOn(int seatIndex, const std::string& path, bool fromWheel = false);
        bool SwapPlayers();
        void ClearPortal();
        // Reuses the slots being replaced (available), excluding the slots already planned for another half.
        int FreeSlot(int seatIndex, int half, uint32_t available, uint32_t planned) const;
        // Prepares all cards, then replaces their slots together. Failure keeps every seat and figure intact.
        bool ReplaceCards(const std::vector<std::pair<int, std::string>>& cards);
        // Lifts the seat's unread figure and places it again (host/toybox/retake.h).
        void Retake(int seatIndex, uint64_t now);
        // A swap held while the game brings a figure in (host/toybox/arrival.h): one per seat, the last pick.
        struct Held
        {
            int seat;
            std::string path;
            bool fromWheel;
            uint64_t since;
            bool swap = false; // SwapPlayers': until the game's players are as the seats (PlayersSettled)
        };
        std::vector<Held> m_held;
        bool m_releasing = false; // PutOn from ReleaseHeld: not held again
        uint64_t Unsettled(uint64_t now) const; // since the newest figure the game has not taken, UINT64_MAX: none
        void ReleaseHeld(uint64_t now);
        void RemoveFromPortal(int seatIndex); // the seat's figures off the portal (not the seat's other state)

        // Figures.
        void OpenFigure(int index);
        void DoFigureAction(int action);
        void OpenStats(int index);
        // Into the Figure page's trap, lifted off the emulated portal around the write.
        // 0 empties the trap; `asked`: the villains it does not show may go too.
        void PutVillain(uint8_t id, bool evolved, bool asked = false);
        // A racing trophy's villain `bit` captured or set free, lifted off the emulated portal around the write.
        void PutCaptured(int bit);
        void SaveStats();
        void OpenName(NameEntry entry);
        void CreateFrom(const Version& version);
        std::vector<std::string> PlayerNames(const std::string& base) const; // "Player 2's <base>": the opener's
        void NameCreated(const std::string& path, const std::string& base, int owned); // then the seat it goes onto
        void SaveCopy(int seatIndex); // real portal: keep a dump of the toy
        void FollowRealCopies();
        void AskRealSwapper(const PortalRealChoice& top, const PortalRealChoice& bottom);
        std::string RealCopyLines(const PortalRealChoice& choice, const collection::Figure& copy, bool& toyFirst) const;
        void AskRealCopy(const PortalRealChoice& choice);
        void OpenManage();
        void RefreshManage();
        void ManageAction();
        int FindFigure(const std::string& path) const;
        void Refocus(const std::string& path); // the list's cursor on that figure after a reload

        bool m_dirty = true;
        std::string m_refusal; // why the last PutOn did not put the card on (toyboxlink::refusal)
        // A command of the launcher's window is running: with the Toy Box closed, its list is not read again (Open reads
        // it), so a change from the window costs the game no reading of the whole collection.
        bool m_remote = false;
        struct Remote
        {
            Model& model;
            explicit Remote(Model& m) : model(m) { model.m_remote = true; }
            ~Remote() { model.m_remote = false; }
        };
        bool ListShown() const { return open || !m_remote; }
        uint32_t m_realLogged[PortalSlotCount] = {}; // per slot: the real toy's type + 1 once logged as read (0: none)
        bool m_holdArmed = false;
        uint64_t m_lastScan = 0;
        realcopy::Questions m_realQuestions;
        realcopy::Failures m_realFailures;
        bool m_realWaiting = false;
        std::string m_realPath, m_realText; // the "which one to keep" asked last: its copy, its dialog's text
        bool RealQuestionShown() const;
    };

    Model& Get();
    bool French();
    // English or French by the game's text language (ARKEYAN_LANGUAGE, [ssa] language). format_arg: a printf given
    // L(...) checks both texts against its arguments.
    __attribute__((format_arg(1), format_arg(2))) inline const char* L(const char* english, const char* french)
    {
        return French() ? french : english;
    }
    std::string ElementLabel(collection::Element element);
    std::string CategoryLabel(collection::Category category);
    std::string VariantLabel(collection::VariantKind kind);
}
