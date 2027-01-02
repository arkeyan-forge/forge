// Checks the in-game interface's pure logic (host/toybox/look.h, nav.h): the toast's slide and fade, with and without
// reduced motion, the game's accent and the greys' contrast, the F3 menu's panel, the rail, the Settings list's scroll,
// the Achievements grid, Controls' pages, the Toy Box's focus moves and its seats' rows. usage:
// ArkeyanToyboxLookTest
#include "host/toybox/look.h"
#include "host/toybox/nav.h"
#include "host/toybox/seat_rows.h"
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    using namespace toybox::look;
    constexpr uint64_t Ms = 1'000'000;
}

int main()
{
    // The safe area is 5 % of each side of the 1280x720 canvas.
    CHECK(SafeLeft == 64 && SafeRight == 1216 && SafeTop == 36 && SafeBottom() == 684);

    // The canvas takes the window's shape at 1280 wide, from 16:9 to 5:4; wider or taller windows letterbox it.
    CHECK(CanvasHeightFor(1280, 720) == 720 && CanvasHeightFor(2560, 1440) == 720);
    CHECK(CanvasHeightFor(1280, 960) == 960 && CanvasHeightFor(640, 480) == 960); // 4:3, a Wii game's window
    CHECK(CanvasHeightFor(1440, 900) == 800 && CanvasHeightFor(3024, 1964) == 831); // 16:10, a laptop
    CHECK(CanvasHeightFor(5120, 1440) == 720 && CanvasHeightFor(1000, 1000) == 1024 && CanvasHeightFor(0, 0) == 720);
    {
        float x = 0, y = 0;
        CHECK(WindowToCanvas(640, 480, 1280, 960, 960, x, y) && x == 640 && y == 480); // fills a 4:3 window
        CHECK(WindowToCanvas(1280, 960, 2560, 1920, 960, x, y) && x == 640 && y == 480);
        CHECK(WindowToCanvas(640, 120, 1280, 960, 720, x, y) && x == 640 && y == 0); // a 16:9 canvas in it: bars
        CHECK(!WindowToCanvas(640, 100, 1280, 960, 720, x, y) && !WindowToCanvas(1, 1, 0, 0, 720, x, y));
    }
    SetCanvasHeight(960);
    CHECK(CanvasHeight() == 960 && SafeBottom() == 924 && FooterTop() == 896);
    CHECK(OverlayScale(1280, 960) == 1 && OverlayScale(2560, 1920) == 2);
    SetCanvasHeight(4000);
    CHECK(CanvasHeight() == MaxCanvasHeight);
    SetCanvasHeight(720);

    // The overlay's drawing scale: the canvas letterboxed in the window's pixels, 1 to 3, and its size at that scale.
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    CHECK(OverlayScale(1280, 720) == 1);
    CHECK(OverlayScale(800, 600) == 1);
    CHECK(near(OverlayScale(1920, 1080), 1.5f));
    CHECK(OverlayScale(2560, 1440) == 2);
    CHECK(near(OverlayScale(2682, 1514), 2682 / 1280.0f)); // a Retina window: the width letterboxes
    CHECK(near(OverlayScale(3024, 1964), 3024 / 1280.0f)); // a Retina laptop, full screen
    CHECK(OverlayScale(3840, 2160) == 3);
    CHECK(OverlayScale(7680, 4320) == 3);
    CHECK(OverlayScale(5120, 1440) == 2); // ultrawide: the height letterboxes
    CHECK(OverlayScale(0, 0) == 1);
    CHECK(Scaled(CanvasWidth, OverlayScale(2682, 1514)) == 2682);
    CHECK(Scaled(CanvasHeight(), OverlayScale(2682, 1514)) == 1509);
    CHECK(Scaled(CanvasWidth, OverlayScale(3024, 1964)) == 3024 &&
          Scaled(CanvasHeight(), OverlayScale(3024, 1964)) == 1701);

    // The toast, shown at 1 s for 4 s: slides in over ToastIn, rests, fades out over ToastOut.
    const uint64_t since = 1000 * Ms, until = since + 4000 * Ms;
    Motion m = ToastMotion(since, since, until, false);
    CHECK(m.alpha == 0 && m.offset == ToastRise && m.moving);
    float lastAlpha = -1, lastOffset = ToastRise + 1;
    for (uint64_t t = since; t < since + ToastIn; t += 10 * Ms)
    {
        m = ToastMotion(t, since, until, false);
        CHECK(m.moving && m.alpha > lastAlpha && m.offset < lastOffset && m.alpha >= 0 && m.alpha <= 1);
        lastAlpha = m.alpha;
        lastOffset = m.offset;
    }
    m = ToastMotion(since + ToastIn, since, until, false);
    CHECK(m.alpha == 1 && m.offset == 0 && !m.moving); // at rest: no redraw
    m = ToastMotion(until - 1, since, until, false);
    CHECK(m.alpha == 1 && m.offset == 0 && !m.moving);
    // Eased out: more than half way after a third of the slide.
    CHECK(ToastMotion(since + ToastIn / 3, since, until, false).alpha > 0.5f);
    lastAlpha = 2;
    for (uint64_t t = until; t < until + ToastOut; t += 10 * Ms)
    {
        m = ToastMotion(t, since, until, false);
        CHECK(m.moving && m.alpha < lastAlpha && m.alpha >= 0);
        lastAlpha = m.alpha;
    }
    m = ToastMotion(until + ToastOut, since, until, false);
    CHECK(m.alpha == 0 && !m.moving);
    CHECK(!ToastGone(until + ToastOut - 1, until, false) && ToastGone(until + ToastOut, until, false));
    // A clock read before `since` (another thread's message) counts as its start.
    CHECK(ToastMotion(since - 5 * Ms, since, until, false).alpha == 0);

    // Reduced motion: a shorter fade, never a slide.
    for (uint64_t t = since; t <= until + ToastFade; t += 5 * Ms)
        CHECK(ToastMotion(t, since, until, true).offset == 0);
    CHECK(ToastMotion(since + ToastFade, since, until, true).alpha == 1);
    CHECK(ToastMotion(since + ToastFade / 2, since, until, true).moving);
    CHECK(ToastGone(until + ToastFade, until, true) && !ToastGone(until + ToastFade - 1, until, true));

    // The accent: each game's glow (Arkeyan Launcher's StyleOf) reads at 4.5:1 or more on the rail and the cards, lightened
    // only as much as needed (Spyro's Adventure's blue as it is, Trap Team's red toward white), never darkened.
    CHECK(std::fabs(Contrast(0x000000, 0xFFFFFF) - 21) < 0.01 &&
          Contrast(0x26262C, 0x6BBAFF) == Contrast(0x6BBAFF, 0x26262C));
    CHECK(Mix(0x000000, 0xFFFFFF, 0.5f) == 0x808080 && Mix(0x123456, 0xFFFFFF, 0) == 0x123456);
    for (uint32_t glow : { 0x6BBAFFu, 0xFFB43Au, 0xBFE04Au, 0xDE0018u, 0xF07008u, 0x58A8D8u })
    {
        uint32_t accent = ReadableAccent(glow);
        CHECK(Contrast(accent, Colour::Surface) >= 4.5);
        for (int shift : { 16, 8, 0 })
            CHECK((accent >> shift & 0xFF) >= (glow >> shift & 0xFF));
        if (Contrast(glow, Colour::Surface) >= 4.5)
            CHECK(accent == glow);
        // On the page grey and the focused rows' grey it still reads as a control's part (3:1).
        CHECK(Contrast(accent, Colour::Page) >= 4.5 && Contrast(accent, Colour::Raised2) >= 3);
    }
    CHECK(ReadableAccent(0x6BBAFF) == 0x6BBAFF && ReadableAccent(0xDE0018) != 0xDE0018);
    // The text greys read on every surface they sit on.
    for (uint32_t surface : { Colour::Page, Colour::Surface, Colour::Raised2 })
        CHECK(Contrast(Colour::Text, surface) >= 7 && Contrast(Colour::TextSoft, surface) >= 4.5 &&
              Contrast(Colour::TextDim, surface) >= 4.5);

    // The F3 menu's side panel: its rows top to bottom without overlap, all above its hints, Report and Quit after the
    // separator, inside the canvas at every window size (the overlay is letterboxed).
    {
        MainLayout l = Main();
        CHECK(MainLeft + MainWidth == CanvasWidth && MainLeft > CanvasWidth / 2);
        for (int row = 0; row < MainRows; row++)
        {
            CHECK(l.rowTop[row] >= MainPad + MainHeader && l.rowHeight[row] >= 44);
            if (row > 0)
                CHECK(l.rowTop[row] >= l.rowTop[row - 1] + l.rowHeight[row - 1] + MainRowGap);
        }
        CHECK(l.rowTop[MainSmallFrom] >= l.rowTop[MainSmallFrom - 1] + l.rowHeight[MainSmallFrom - 1] + MainSeparator);
        CHECK(l.rowTop[MainRows - 1] + l.rowHeight[MainRows - 1] + 8 <= l.footerTop);
        CHECK(l.footerTop + MainFooterHeight <= CanvasHeight());
    }

    for (bool online : { false, true })
    {
        const auto layout = Main(online, !online);
        const int count = MainRows + (online ? 0 : 1);
        CHECK(layout.rowTop[count - 1] + layout.rowHeight[count - 1] + 8 <= layout.footerTop);
        if (online)
            CHECK(layout.rowTop[0] >= MainPad + MainHeader + 72);
        for (int row = 1; row < count; ++row)
            CHECK(layout.rowTop[row] >= layout.rowTop[row - 1] + layout.rowHeight[row - 1] + 4);
    }

    // At every canvas height the F3 menu's rows stay above its hints and the hints and page footer at the bottom.
    for (float height : { 720.0f, 800.0f, 960.0f, 1024.0f })
    {
        SetCanvasHeight(height);
        const MainLayout l = Main();
        CHECK(l.rowTop[MainRows - 1] + l.rowHeight[MainRows - 1] + 8 <= l.footerTop);
        CHECK(l.footerTop + MainFooterHeight + 22 == CanvasHeight() && FooterTop() + FooterHeight == CanvasHeight());
    }
    SetCanvasHeight(720);

    // The rail: its seven pages and Report a problem under the game's name, above the profile at the bottom.
    CHECK(RailRowTop(0) >= RailPadTop + RailTitleHeight);
    CHECK(RailRowTop(int(Page::Count) - 1) + RailRowHeight + 16 <= CanvasHeight() - 64);
    CHECK(RailReportTop() + RailRowHeight + 16 <= CanvasHeight() - 64);
    CHECK(PageLeft > RailWidth && PageRight < CanvasWidth && FooterTop() + FooterHeight == CanvasHeight());
    // LB / RB: Achievements, Settings, Extras, Controls, Portal, round the end; the Toy Box (LB / RB are its seats) and
    // Performance (over the game) are not pages of that cycle.
    CHECK(PageStep(Page::Achievements, 1) == Page::Settings && PageStep(Page::Settings, 1) == Page::Extras);
    CHECK(PageStep(Page::Extras, 1) == Page::Controls && PageStep(Page::Controls, -1) == Page::Extras);
    CHECK(PageStep(Page::Controls, 1) == Page::Portal && PageStep(Page::Portal, -1) == Page::Controls);
    CHECK(PageStep(Page::Portal, 1) == Page::Achievements && PageStep(Page::Achievements, -1) == Page::Portal);
    CHECK(PageStep(Page::ToyBox, 1) == Page::Settings);
    CHECK(PageStep(Page::Portal, 1, true) == Page::Online && PageStep(Page::Online, 1, true) == Page::Achievements);

    // Settings: the list scrolls only as far as the focused row needs, never past its ends.
    CHECK(ListScroll(0, 50, 900, 500, 0) == 0); // the first row: no scroll
    CHECK(ListScroll(600, 650, 900, 500, 0) == 150); // a row below the fold: just enough
    CHECK(ListScroll(100, 150, 900, 500, 150) == 100); // back up: its top (or its heading's) at the top
    CHECK(ListScroll(850, 900, 900, 500, 0) == 400); // the last row: the end at the bottom
    CHECK(ListScroll(200, 250, 300, 500, 80) == 0); // a short list never scrolls
    // The wheel scrolls the shelf by whole steps without moving the focus, never past its ends.
    CHECK(WheelScroll(0, 150, 900, 500) == 150);
    CHECK(WheelScroll(300, 150, 900, 500) == 400); // the end at the bottom
    CHECK(WheelScroll(100, -150, 900, 500) == 0);
    CHECK(WheelScroll(0, 150, 300, 500) == 0); // a short list never scrolls
    CHECK(WheelScroll(380.0f, 0.0f, 900.0f, 600.0f) == 300.0f); // kept, within the ends once the list shrinks
    CHECK(WheelScroll(2, 1, 5, 3) == 2); // a grid by whole rows
    // ...and the room it has holds the rows under the title.
    CHECK(SettingsListTop + 6 * (SettingsRowHeight + SettingsRowGap) < FooterTop());
    CHECK(PageRight - PageLeft - SettingsDetailWidth - SettingsDetailGap >= 560);

    // Achievements: the grid keeps the focused row in view, as few rows moved as possible.
    CHECK(GridFirstRow(0, 0, 2, 10) == 0 && GridFirstRow(1, 0, 2, 10) == 0 && GridFirstRow(2, 0, 2, 10) == 1);
    CHECK(GridFirstRow(5, 1, 2, 10) == 4 && GridFirstRow(3, 4, 2, 10) == 3 && GridFirstRow(9, 0, 2, 10) == 8);
    CHECK(GridFirstRow(0, 5, 3, 2) == 0); // fewer rows than fit
    CHECK(AchievementGridTop + AchievementCardHeight < FooterTop());

    // Controls keeps a readable row height for dense bindings, and every selected row appears on a reachable page.
    for (bool notice : { false, true })
        for (int rows = 1; rows <= 40; rows++)
            for (int selected = 0; selected < rows; selected++)
            {
                CommandsLayout l = Commands(rows, selected, notice);
                CHECK(l.first <= selected && selected < l.first + l.count);
                CHECK(l.count > 0 && l.count <= l.capacity && l.rowHeight >= 32);
                CHECK(l.firstRow + l.count * CommandsPitch <= FooterTop() - (notice ? 64 : 12) + 0.01f);
                if (l.first + l.count < rows)
                    CHECK(Commands(rows, l.first + l.capacity, notice).first == l.first + l.capacity);
                if (l.first > 0)
                    CHECK(Commands(rows, l.first - l.capacity, notice).first == l.first - l.capacity);
            }

    // ...its device columns end at the page's edge, and the mouse's on/off cell lines up with the Keyboard column's keys.
    for (int columns = 1; columns <= 4; columns++)
    {
        CHECK(std::fabs(CommandsCellLeft(columns, columns - 1) + CommandsCellWidth - PageRight) < 0.01f);
        CHECK(std::fabs(CommandsToggleLeft(columns) - CommandsCellLeft(columns, 0)) < 0.01f);
    }

    // The Toy Box's focus (nav.h). A grid of 7 columns: 17 cards, so rows of 7, 7 and 3.
    using namespace toybox::nav;
    std::vector<Place> cells;
    cells.reserve(17);
    for (int i = 0; i < 17; i++)
        cells.push_back({ i / 7, i % 7 });
    // Left and Right stay in the row: no wrap onto the row before or after; a row's end leaves the grid.
    CHECK(GridMove(cells, 0, 0, Move::Left) == -1);
    CHECK(GridMove(cells, 6, 6, Move::Right) == -1);
    CHECK(GridMove(cells, 7, 0, Move::Left) == -1);
    CHECK(GridMove(cells, 3, 3, Move::Right) == 4);
    // Up and Down keep the column.
    CHECK(GridMove(cells, 5, 5, Move::Down) == 12);
    CHECK(GridMove(cells, 12, 5, Move::Up) == 5);
    // The short last row takes the nearest card, and the kept column comes back on the way up.
    CHECK(GridMove(cells, 12, 5, Move::Down) == 16);
    CHECK(GridMove(cells, 16, 5, Move::Up) == 12);
    // Up from the first row and Down from the last leave the grid (the bar above; nothing below).
    CHECK(GridMove(cells, 2, 2, Move::Up) == -1);
    CHECK(GridMove(cells, 15, 1, Move::Down) == -1);
    CHECK(GridMove({}, 0, 0, Move::Down) == -1);
    // A grid with a fold row (one cell, a whole row) between two shelves: Down from column 4 lands on it, then back.
    std::vector<Place> folded = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 }, { 0, 4 }, { 1, 0 }, { 2, 0 }, { 2, 1 } };
    CHECK(GridMove(folded, 4, 4, Move::Down) == 5);
    CHECK(GridMove(folded, 5, 4, Move::Down) == 7);
    CHECK(GridMove(folded, 5, 4, Move::Up) == 4);

    // A row is entered where it was left; the first time, on the thing nearest under the focus.
    // Trap Team's seats row: five seats, then Add a figure and Manage stacked at the end (one span each).
    std::vector<Span> seatsRow = { { 32, 230 }, { 242, 440 }, { 452, 650 }, { 662, 860 }, { 872, 1070 }, { 1140, 1248 },
        { 1140, 1248 } };
    std::vector<Span> bar = { { 728, 1088 }, { 1098, 1248 } };
    std::vector<Span> columns;
    columns.reserve(7);
    for (int c = 0; c < 7; c++)
        columns.push_back({ 32 + c * 176.0f, 32 + c * 176.0f + 164 });
    CHECK(Nearest(bar, 140) == 0); // Player 1 above: the search field, nearest
    CHECK(Nearest(bar, 1180) == 1); // Manage above: Filters, under it
    CHECK(Nearest(columns, bar[1].Centre()) == 6); // Filters: the last column under it
    CHECK(Nearest(columns, bar[0].Centre()) == 5); // the search field: the card under its middle
    CHECK(Nearest(seatsRow, columns[0].Centre()) == 0); // from the first card up: Player 1
    CHECK(Nearest(seatsRow, columns[2].Centre()) == 2);
    CHECK(Nearest(seatsRow, 238) == 1); // in a gap: the nearer edge
    CHECK(Land(3, 7, seatsRow, 1180) == 3); // remembered: where it was left
    CHECK(Land(-1, 2, bar, 1180) == 1); // never visited: under the focus
    CHECK(Land(9, 7, seatsRow, 40) == 0); // the remembered place is gone: under the focus
    CHECK(Land(-1, 2, {}, 500) == 0 && Land(0, 0, bar, 500) == -1); // nothing drawn yet: the first; an empty row: none
    CHECK(Nearest({}, 10) == -1);

    // LB / RB: the seat before or after, never round the end (no jump from Player 1 to the last seat).
    const std::vector<bool> all(5, true);
    CHECK(
        SeatStep(0, -1, all) == 0 && SeatStep(4, 1, all) == 4 && SeatStep(2, 1, all) == 3 && SeatStep(2, -1, all) == 1);
    // Four players, Player 2 opened it: the others' seats are passed over, both ways; none further, it stays.
    const std::vector<bool> second = { false, true, false, false, true };
    CHECK(SeatStep(1, 1, second) == 4 && SeatStep(4, -1, second) == 1);
    CHECK(SeatStep(1, -1, second) == 1 && SeatStep(4, 1, second) == 4);
    const std::vector<bool> alone = { false, false, true, false };
    CHECK(SeatStep(2, 1, alone) == 2 && SeatStep(2, -1, alone) == 2);

    // The seats' rows. The page's 976 px less a 140 px button column; a 46 px picture leaves a seat's text 82 px less.
    {
        auto textRoom = [](float width) { return width - 82; };
        constexpr float Room = 976 - 140, Gap = 14, Max = 260, Label = 70; // the widest label, about "ADVENTURE"
        // Imaginators: p1, p2, item, adventure, trap, vehicle1, vehicle2. On one row a seat keeps 23 px of text: two
        // rows, the players' seats first, every label whole.
        const std::vector<bool> imaginators = { true, true, false, false, false, true, true };
        toybox::seat_rows::Layout two = toybox::seat_rows::Fit(imaginators, Room, Gap, Max, Label, textRoom);
        CHECK(two.rows.size() == 2);
        CHECK((two.rows[0] == std::vector<int>{ 0, 1, 5, 6 }) && (two.rows[1] == std::vector<int>{ 2, 3, 4 }));
        CHECK(textRoom(two.seatWidth) >= Label);
        // Spyro's Adventure: four seats fit on one row, in the game's order.
        const std::vector<bool> ssa = { true, true, false, false };
        toybox::seat_rows::Layout one = toybox::seat_rows::Fit(ssa, Room, Gap, Max, Label, textRoom);
        CHECK(one.rows.size() == 1 && (one.rows[0] == std::vector<int>{ 0, 1, 2, 3 }));
        CHECK(textRoom(one.seatWidth) >= Label && one.seatWidth <= Max);
        // SuperChargers: p1, vehicle1, p2, vehicle2, item, trap; with a French label too wide for one row.
        const std::vector<bool> superchargers = { true, true, true, true, false, false };
        toybox::seat_rows::Layout sc = toybox::seat_rows::Fit(superchargers, Room, Gap, Max, 100, textRoom);
        CHECK(sc.rows.size() == 2 && (sc.rows[0] == std::vector<int>{ 0, 1, 2, 3 }));
        // Only shared seats or only players' seats: one row, even cut.
        CHECK(toybox::seat_rows::Rows({ true, true }, true).size() == 1);

        // Pad moves on Imaginators' two rows, the spans as drawn (by seat index).
        const std::vector<Span> spans = { { 268, 463 }, { 477, 672 }, { 268, 463 }, { 477, 672 }, { 686, 881 },
            { 686, 881 }, { 895, 1090 } };
        using toybox::seat_rows::Move;
        CHECK(Move(two.rows, spans, 1, toybox::nav::Move::Right) == 5); // Player 2, then Vehicle 1
        CHECK(Move(two.rows, spans, 6, toybox::nav::Move::Right) == -1); // the first row's end: the buttons
        CHECK(Move(two.rows, spans, 4, toybox::nav::Move::Right) == 4); // the second row's end: stays
        CHECK(Move(two.rows, spans, 2, toybox::nav::Move::Left) == -1); // a row's start: the rail
        CHECK(Move(two.rows, spans, 5, toybox::nav::Move::Down) == 4); // Vehicle 1: Trap under it
        CHECK(Move(two.rows, spans, 6, toybox::nav::Move::Down) == 4); // Vehicle 2: nothing under, the nearest
        CHECK(Move(two.rows, spans, 3, toybox::nav::Move::Up) == 1); // Adventure: Player 2 above
        CHECK(Move(two.rows, spans, 0, toybox::nav::Move::Up) == -1); // the first row: leaves
        CHECK(Move(two.rows, spans, 3, toybox::nav::Move::Down) == -1); // the last row: on to the shelf
        CHECK(Move(one.rows, spans, 1, toybox::nav::Move::Down) == -1); // one row: as before

        // Player 2 opened it: Player 1's seat and Vehicle 1 are locked, the moves pass over them.
        const std::vector<bool> mayTwo = { false, true, true, true, true, false, true };
        CHECK(Move(two.rows, spans, 1, toybox::nav::Move::Right, mayTwo) == 6); // over Vehicle 1
        CHECK(Move(two.rows, spans, 6, toybox::nav::Move::Left, mayTwo) == 1);
        CHECK(Move(two.rows, spans, 1, toybox::nav::Move::Left, mayTwo) == -1); // only Player 1 before: the rail
        CHECK(Move(two.rows, spans, 2, toybox::nav::Move::Up, mayTwo) == 1); // Player 1 above: the nearest allowed
        const std::vector<bool> first = { true, false, false, false, false, false, false };
        CHECK(Move(two.rows, spans, 0, toybox::nav::Move::Right, first) == -1); // all locked but one: the buttons
        CHECK(Move(two.rows, spans, 0, toybox::nav::Move::Down, first) == -1); // and the shelf
        const std::vector<bool> item = { false, false, true, false, false, false, false };
        CHECK(Move(two.rows, spans, 2, toybox::nav::Move::Right, item) == 2); // the mayTwo row's end: stays
        CHECK(Move(two.rows, spans, 2, toybox::nav::Move::Up, item) == -1);
    }

    printf(g_failures == 0 ? "PASS\n" : "FAIL\n");
    return g_failures == 0 ? 0 : 1;
}
