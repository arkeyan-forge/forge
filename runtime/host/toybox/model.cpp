#include "host/toybox/model.h"
#include "host/collection/json.h"
#include "host/collection/presence.h"
#include "host/collection/seat_slots.h"
#include "host/gamemenu.h"
#include "host/toybox/add_list.h"
#include "host/toybox/arrival.h"
#include "host/toybox/look.h"
#include "host/toybox/retake.h"
#include "host/toybox/sheet.h"
#include "host/toybox/stats_rows.h"
#include "host/toybox/swap_halves.h"
#include "host/toybox/trap_villain.h"
#include "host/toybox/version_game.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include "language.h"
#include "netplay/session_runtime.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <utility>
#include "host/env.h"

using namespace collection;

namespace toybox
{
    namespace
    {
        constexpr uint64_t Second = 1'000'000'000;
        constexpr uint64_t LateAfter = 20 * Second;   // "the game has not taken it yet"
        constexpr uint64_t HoldTime = Second;         // reset, delete: A held
        constexpr uint64_t PinHoldTime = 600'000'000; // wheel: X held on a place

        using sheet::Action;

        std::string FileName(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }

        // A racing trophy's villain rows: one per villain it can capture (Catalogue: racing_villains), none for a
        // damaged one. `index` of a Captured row: its villain's bit (figures::TrophyVillains).
        size_t CapturedRows(const Figure& f)
        {
            if (f.toy == nullptr || f.state == figures::AreaState::Damaged)
                return 0;
            return std::min<size_t>(f.toy->racingVillains.size(), figures::TrophyVillainCount);
        }

        bool PlayerSeat(const SeatState& s) { return collection::IsPlayerSeat(s.seat); }

        bool KeepsProgress(const Figure& f)
        {
            return f.toy == nullptr || f.toy->category <= Category::Mini ||
                   f.toy->category == Category::CreationCrystal;
        }

        std::string LockOwner(const LockInfo& lock)
        {
            if (lock.game == "launcher" || lock.game == "skylauncher")
                return "Arkeyan Launcher";
            const Game* game = Catalogue::Get().FindGame(lock.game);
            return game != nullptr ? game->name : lock.game;
        }

        size_t Utf8Length(const std::string& text)
        {
            size_t count = 0;
            for (char c : text)
                count += (uint8_t(c) & 0xC0) != 0x80 ? 1 : 0;
            return count;
        }

        std::string Lower(std::string text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(tolower(c)); });
            return text;
        }
    }

    Model& Get()
    {
        static Model model;
        return model;
    }

    bool French() { return TextLanguage() == "fr"; }

    std::string ElementLabel(Element element)
    {
        static const char* const English[] = { "Air", "Earth", "Fire", "Water", "Magic", "Tech", "Life", "Undead",
            "Light", "Dark", "None" };
        static const char* const France[] = { "Air", "Terre", "Feu", "Eau", "Magie", "Tech", "Vie", "Mort-vivant",
            "Lumière", "Ténèbres", "Aucun" };
        return element < Element::Count ? (French() ? France : English)[size_t(element)] : "";
    }

    std::string CategoryLabel(Category category)
    {
        static const char* const France[] = { "Skylanders", "Géants", "Swap Force (haut)", "Swap Force (bas)",
            "Maîtres des pièges", "SuperChargers", "Senseis", "Minis et acolytes", "Pièges", "Méchants", "Véhicules",
            "Cristaux de création", "Objets magiques", "Packs d'aventure", "Trophées" };
        static_assert(std::size(France) == size_t(Category::Count));
        if (category >= Category::Count)
            return "";
        if (category == Category::Mini && !French())
            return "Minis and sidekicks";
        return French() ? France[size_t(category)] : CategoryName(category);
    }

    std::string VariantLabel(VariantKind kind)
    {
        static const char* const France[] = { "Standard", "Légendaire", "Sombre", "Cristal", "Phosphorescent",
            "Métallisé", "Or", "Argent", "Chrome", "Floqué", "Séries", "LightCore", "Élite d'Eon", "Autre déco",
            "Événement", "Forme", "Autre" };
        static_assert(std::size(France) == size_t(VariantKind::Count));
        return kind < VariantKind::Count ? (French() ? France[size_t(kind)] : VariantKindName(kind)) : "";
    }

    // --- Setup ------------------------------------------------------------------------------------------------------------

    void Model::Init(bool real)
    {
        realPortal = real;
        mixed = !real && PortalIsMixed();
        keepRealCopies = !real && PortalKeepsRealCopies();
        gameInfo = Catalogue::Get().FindGame(game);
        seats.clear();
        if (gameInfo != nullptr)
        {
            for (const Seat& s : gameInfo->seats)
            {
                seats.emplace_back().seat = s;
                // Players 3 and 4, past the catalogue's two: seats like Player 2's, after it.
                for (int player = 3; s.player == 2 && s.id == "p2" && player <= localPlayers; player++)
                    seats.emplace_back().seat = Seat{ "p" + std::to_string(player), player, s.accepts };
            }
        }
        if (seats.empty())
            seats.emplace_back().seat = Seat{ "p1", 1, { Category::Core } };
        // Once after the update: the never-played figures older builds made on their own go to the trash.
        if (!real && !TidyDone())
            tidied = collection::Tidy();
        if (int purged = PurgeTrash(30))
            fprintf(stderr, "[toybox] %d figure(s) deleted more than 30 days ago removed from the trash\n", purged);
        sort = ParseSort(GetSort("game"));
        Reload();
        RefreshSeats(SDL_GetTicksNS());
    }

    void Model::Reload()
    {
        figures.clear();
        for (Figure& f : List())
        {
            if (!UntouchedStarter(f))
                figures.push_back(std::move(f));
        }
        // `mixed`: a real portal with the virtual seats beside it.
        starterOffered = OffersStarterPack(game, figures, realPortal || mixed);
        starterNames.clear();
        for (const std::string& packName : StarterPackNames(game))
            starterNames += (starterNames.empty() ? "" : ", ") + packName;
        if (homeRow == Row::Banner && !ShowsStarter())
            homeRow = Row::Grid;
    }

    void Model::FocusStarter()
    {
        if (!ShowsStarter())
            return;
        homeRow = Row::Banner;
        m_dirty = true;
    }

    void Model::CreateStarter()
    {
        const StarterPackResult result = CreateStarterPack(game, figures);
        Reload();
        BuildList();
        homeRow = Row::Grid;
        gridKnown = true;
        list.cursor = 0;
        FixGrid(list, 0);
        if (result.failed > 0)
            Toast(L("Couldn't create the starter pack", "Impossible de créer le pack de démarrage"));
        else if (result.made == 0)
            Toast(L("Already in My Skylanders", "Déjà dans Mes Skylanders"));
        else
            Toast(L("The starter pack is in My Skylanders", "Le pack de démarrage est dans Mes Skylanders"));
        m_dirty = true;
    }

    int Model::FindFigure(const std::string& path) const
    {
        for (size_t i = 0; i < figures.size(); i++)
        {
            if (figures[i].path == path)
                return int(i);
        }
        return -1;
    }

    void Model::Open(Screen to, int seatIndex)
    {
        Reload();
        RefreshSeats(SDL_GetTicksNS());
        open = true;
        fromMenu = false;
        railFocus = false;
        ownSeat = -1;
        seat = std::clamp(seatIndex < 0 ? OpenerSeat() : seatIndex, 0, int(seats.size()) - 1);
        if (!SeatWritable(seat))
            for (size_t index = 0; index < seats.size(); ++index)
                if (SeatWritable(int(index)))
                {
                    seat = int(index);
                    break;
                }
        screen = to;
        dialogs.clear();
        m_realQuestions.Reopened();
        search.clear();
        ClearFilters();
        homeRow = Row::Grid; // the list, or the empty state's three choices
        column = seat;
        barColumn = -1;
        gridKnown = true;
        figureMore = figureDetails = false;
        BuildList();
        // The first card that is not on the portal: favourites and recent lead each section, so "swap to the last one"
        // is A.
        list.cursor = 0;
        for (size_t i = 0; i < list.cells.size(); i++)
        {
            const Cell& cell = list.cells[i];
            if (cell.kind == Cell::Kind::Figure && SeatOf(figures[cell.figure].path) < 0)
            {
                list.cursor = int(i);
                break;
            }
        }
        FixGrid(list, 0);
        if (tidied > 0 && to == Screen::Home)
        {
            int moved = tidied;
            tidied = 0;
            char text[256];
            snprintf(text, sizeof(text),
                L("%d blank figures moved to the trash.", "%d figurines vierges mises à la corbeille."), moved);
            Ask({ L("After the update", "Après la mise à jour"), text, { "OK", L("Put them back", "Les remettre") }, 0,
                false, [this](int choice) {
                    if (choice != 1)
                        return;
                    int back = 0;
                    for (const TrashEntry& entry : Trash())
                    {
                        if (entry.reason == "tidy" && !Undelete(entry.id).empty())
                            back++;
                    }
                    Reload();
                    BuildList();
                    char done[96];
                    snprintf(done, sizeof(done), L("%d figures put back", "%d figurines remises"), back);
                    Toast(done);
                } });
        }
        fprintf(stderr, "[toybox] open (%d figures, %s)\n", int(figures.size()),
            realPortal ? "real portal" : "emulated portal");
        fprintf(stderr, "[toybox] %d cards (a swapper is one)\n", int(collection::Cards(figures).size()));
        m_dirty = true;
    }

    void Model::Close()
    {
        if ((screen == Screen::Stats || screen == Screen::Pick) && stats.Changed())
            SaveStats();
        if (screen == Screen::Creation && creation.dirty)
            SaveCreation(false);
        open = false;
        fromMenu = false;
        railFocus = false;
        moving.clear();
        screen = Screen::Home;
        // A "which one to keep" closed unanswered waits for the next opening, or the Toy Box would open again at once.
        if (RealQuestionShown())
            m_realQuestions.Closed(m_realPath);
        dialogs.clear();
        holdStart = 0;
        m_dirty = true;
        fprintf(stderr, "[toybox] closed\n");
    }

    void Model::Toast(const std::string& text, uint64_t seconds)
    {
        uint64_t now = SDL_GetTicksNS();
        // A message that replaces one still shown takes its place; otherwise it slides in.
        if (toast.empty() || now >= toastUntil || toastKind != ToastKind::Notice)
            toastSince = now;
        toast = text;
        toastKind = ToastKind::Notice;
        toastCaption.clear();
        toastFigure.clear();
        toastSeat = -1;
        toastPicture = {};
        toastUntil = now + seconds * Second;
        fprintf(stderr, "[toybox] %s\n", text.c_str());
        m_dirty = true;
    }

    void Model::Achievement(const std::string& title, uint32_t points, collection::Image picture)
    {
        Toast(title, 6);
        toastSince = toastUntil - 6 * Second; // always slides in: it is a new kind of card
        toastKind = ToastKind::Achievement;
        toastCaption = L("ACHIEVEMENT", "SUCCÈS");
        toastPoints = points;
        toastPicture = std::move(picture);
        toastSerial++;
        fprintf(stderr, "[toybox] achievement toast: %s, %u points, picture %dx%d\n", title.c_str(), points,
            toastPicture.width, toastPicture.height);
    }

    void Model::Ask(Dialog dialog)
    {
        dialogs.push_back(std::move(dialog));
        holdStart = 0;
        holdProgress = 0;
        m_holdArmed = false; // the press that opened it does not count
        m_dirty = true;
    }

    // --- Seats and the portal ----------------------------------------------------------------------------------------

    bool Model::Accepts(const SeatState& s, const Figure& f) const
    {
        if (f.toy == nullptr)
            return true; // unknown toys: any seat, the game decides
        return s.seat.Takes(*f.toy);
    }

    int Model::SeatOf(const std::string& path) const
    {
        for (size_t i = 0; i < seats.size(); i++)
        {
            if (!path.empty() && (seats[i].path == path || seats[i].path2 == path))
                return int(i);
        }
        return -1;
    }

    bool Model::SeatWritable(int index) const
    {
        if (index < 0 || index >= int(seats.size()))
            return false;
        const int player = seats[size_t(index)].seat.player;
        // The launcher's window is not one of the players: only the in-game Toy Box keeps to its driver's seats.
        return PortalSeatWritable(player) &&
               (!open || m_remote || m_releasing || owner == nullptr || owner->MayChange(player));
    }

    bool Model::Swapping(int index) const
    {
        return std::any_of(m_held.begin(), m_held.end(), [&](const Held& h) { return h.swap && h.seat == index; });
    }

    std::vector<bool> Model::WritableSeats() const
    {
        std::vector<bool> writable;
        for (size_t i = 0; i < seats.size(); i++)
            writable.push_back(SeatWritable(int(i)));
        return writable;
    }

    int Model::OwnSeat(int player) const
    {
        for (size_t i = 0; player >= 0 && i < seats.size(); i++)
            if (seats[i].seat.player == player + 1 && seats[i].seat.id.starts_with('p'))
                return int(i);
        return -1;
    }

    int Model::OpenerSeat() const
    {
        if (!open || m_remote || owner == nullptr || owner->player < 0)
            return -1;
        const int own = OwnSeat(owner->PlayerOf(owner->player));
        if (SeatWritable(own))
            return own;
        // Online, this computer's player may be another of the session's.
        for (size_t i = 0; i < seats.size(); i++)
            if (SeatWritable(int(i)) && seats[i].seat.id.starts_with('p'))
                return int(i);
        return -1;
    }

    const Figure* Model::SeatFigure(int index) const
    {
        if (index < 0 || index >= int(seats.size()) || seats[index].path.empty())
            return nullptr;
        int found = FindFigure(seats[index].path);
        return found >= 0 ? &figures[found] : nullptr;
    }

    std::string Model::SeatLabel(int index) const
    {
        const Seat& s = seats[index].seat;
        char text[64];
        if (s.id == "partner")
            return collection::SeatName(s, French());
        if (s.id.starts_with('p'))
            snprintf(text, sizeof(text), L("Player %d", "Joueur %d"), s.player);
        else if (s.id.rfind("vehicle", 0) == 0)
            snprintf(text, sizeof(text), L("Vehicle %d", "Véhicule %d"), s.player);
        else if (s.id == "item")
        {
            // Giants has one seat for a magic item or an adventure pack: both together are "too many toys" there.
            if (std::find(s.accepts.begin(), s.accepts.end(), Category::Adventure) != s.accepts.end())
                return L("Item or adventure", "Objet ou aventure");
            return L("Magic item", "Objet magique");
        }
        else if (s.id == "adventure")
            return L("Adventure", "Aventure");
        else if (s.id == "trap")
            return L("Trap", "Piège");
        else
            return s.id;
        return text;
    }

    std::string Model::SeatTag(int index) const
    {
        const Seat& s = seats[index].seat;
        if (s.id == "partner")
            return collection::SeatTag(s, French());
        if (s.id.starts_with('p'))
            return (French() ? "J" : "P") + std::to_string(s.player);
        if (s.id.rfind("vehicle", 0) == 0)
            return "V" + std::to_string(s.player);
        return SeatLabel(index);
    }

    Card Model::CardFor(const Figure& f) const
    {
        int index = FindFigure(f.path);
        return index >= 0 ? collection::CardOf(figures, size_t(index)) : Card{ &f, nullptr };
    }

    bool Model::CardBusy(const Figure& f) const { return CardFor(f).Busy(); }

    // The game asked for this seat while the figure it had taken was still on it (or said the Skylander died): that figure
    // is out of health and cannot play again before the next level. A figure placed a moment ago (`waiting`: the title has
    // not read it yet) is not the one the game gave up on.
    bool Model::MarkOutOfHealth(int seatIndex, bool certain)
    {
        if (seatIndex < 0 || seatIndex >= int(seats.size()) || seats[seatIndex].path.empty() ||
            seats[seatIndex].physical)
            return false;
        const SeatState& s = seats[seatIndex];
        if (s.waiting && !certain)
            return false;
        const Figure* f = SeatFigure(seatIndex);
        outOfHealth.insert(s.path);
        if (!s.path2.empty())
            outOfHealth.insert(s.path2);
        char text[160];
        snprintf(text, sizeof(text),
            L("%s is out of health: pick another one.", "%s n'a plus de vie : choisissez-en un autre."),
            f != nullptr ? FigureName(*f).c_str() : s.path.c_str());
        Toast(text, 5);
        Touch();
        return true;
    }

    void Model::ClearOutOfHealth()
    {
        if (outOfHealth.empty())
            return;
        outOfHealth.clear();
        Touch();
    }

    std::string Model::FigureName(const Figure& f) const
    {
        if (Card card = CardFor(f); card.Swapper())
            return CardName(card);
        if (f.toy == nullptr && f.label.empty())
        {
            char text[64];
            snprintf(text, sizeof(text), L("Unknown toy %u (variant %04X)", "Jouet inconnu %u (variante %04X)"), f.type,
                f.variant);
            return text;
        }
        if (std::string made = collection::CreationName(f); !made.empty())
            return made;
        std::string shown = collection::NameIn(f, game);
        std::string nickname = figures::NicknameUtf8(f.stats);
        if (f.label.empty() && !nickname.empty() && Lower(nickname) != Lower(shown))
            shown += " (" + nickname + ")";
        return shown;
    }

    std::string Model::LevelLine(const Figure& f) const
    {
        Card card = CardFor(f);
        for (const Figure* half : card.Halves())
        {
            if (half->lock.Busy())
                return std::string(L("in use by ", "utilisée par ")) + LockOwner(half->lock);
        }
        return CardLevelText(card, game, French());
    }

    std::string Model::GameName() const
    {
        std::string shortName = gameInfo != nullptr ? ShortGameName(*gameInfo) : game;
        if (French() && shortName == "Spyro's Adventure")
            return "Spyro's Adventure";
        return shortName;
    }

    Model::RealToy Model::ReadRealToy(int slot) const
    {
        const PortalSlotSeen seen = PortalSeen(slot);
        RealToy toy;
        if (!seen.present)
            return toy;
        toy.known = (seen.blocks & 2) != 0;
        toy.type = toy.known ? figures::ToyType(seen.data) : 0;
        toy.variant = toy.known ? figures::Variant(seen.data) : 0;
        figures::FigureStats st;
        const bool progress =
            (seen.blocks & 0x1FF00) == 0x1FF00 || (seen.blocks & (uint64_t(0x1FF) << 36)) == (uint64_t(0x1FF) << 36);
        if (progress && figures::ReadStats(seen.data, st) == figures::AreaState::Valid)
            toy.level = figures::LevelForExperience(figures::TotalExperience(st), LevelCap());
        toy.gold = toy.level > 0 ? st.gold : 0;
        char serial[9] = "";
        if ((seen.blocks & 1) != 0) // as collection::FigureOf words it: a creation's picture is kept by it
            snprintf(
                serial, sizeof(serial), "%02x%02x%02x%02x", seen.data[0], seen.data[1], seen.data[2], seen.data[3]);
        toy.serial = serial;
        return toy;
    }

    void Model::SeatRealToys()
    {
        // What the title read of each real toy (the traffic), on the first free seat it fits: every seat of a real portal; the
        // seats the virtual figures left free on a mixed one. A swapper's half goes on the seat of a lone other half: the
        // title plays the two tags as one Skylander.
        auto half = [](const Toy* toy) {
            return toy != nullptr && (toy->category == Category::SwapTop || toy->category == Category::SwapBottom);
        };
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            if (!PortalSeen(slot).present || (mixed && !PortalSlotIsReal(slot)))
            {
                m_realLogged[slot] = 0;
                continue;
            }
            const auto [known, type, variant, level, gold, serial] = ReadRealToy(slot);
            const Toy* toy = known ? Catalogue::Get().Find(type) : nullptr;
            // A lone virtual half of the other kind on a seat: the game plays the two as one, so the real half joins it.
            if (mixed && half(toy))
            {
                const auto joined = std::find_if(seats.begin(), seats.end(), [&](const SeatState& s) {
                    const int index = s.physical || s.path.empty() || !s.path2.empty() || s.realHalfSlot >= 0
                                          ? -1
                                          : FindFigure(s.path);
                    return index >= 0 && half(figures[size_t(index)].toy) &&
                           figures[size_t(index)].toy->category != toy->category;
                });
                if (joined != seats.end())
                {
                    joined->realHalfSlot = slot;
                    joined->realHalfType = type;
                    joined->realHalfVariant = variant;
                    continue;
                }
            }
            for (size_t i = 0; i < seats.size(); i++)
            {
                SeatState& s = seats[i];
                // shortcut: the first lone other half is the partner, right while each swapper's two tags come one after
                // the other (they are put on joined); pair by the title's own pairing if two swappers mix their halves.
                const Toy* other = half(toy) && s.physical && s.physicalKnown && s.slot2 < 0
                                       ? Catalogue::Get().Find(s.physicalType)
                                       : nullptr;
                if (half(other) && other->category != toy->category)
                {
                    s.slot2 = slot;
                    s.physicalType2 = type;
                    s.physicalVariant2 = variant;
                    if (toy->category == Category::SwapTop) // the top stands for the swapper: its name, its level
                    {
                        std::swap(s.slot, s.slot2);
                        std::swap(s.physicalType, s.physicalType2);
                        std::swap(s.physicalVariant, s.physicalVariant2);
                        s.physicalLevel = level;
                        s.physicalGold = gold;
                    }
                }
                else
                {
                    bool fits = toy == nullptr ? PlayerSeat(s) : s.seat.Takes(*toy);
                    if (s.physical || !fits || (mixed && !s.path.empty()))
                        continue;
                    s.physical = true;
                    s.slot = slot;
                    s.physicalKnown = known;
                    s.physicalType = type;
                    s.physicalVariant = variant;
                    s.physicalSerial = serial;
                    s.physicalLevel = level;
                    s.physicalGold = gold;
                }
                if (mixed && known && m_realLogged[slot] != uint32_t(type) + 1)
                {
                    m_realLogged[slot] = uint32_t(type) + 1;
                    fprintf(stderr, "[toybox] %s: the game read the real portal's %s (slot %d)\n",
                        SeatTag(int(i)).c_str(), toy != nullptr ? toy->name.c_str() : "toy", slot);
                }
                break;
            }
        }
    }

    bool Model::PlayersSettled() const
    {
        return std::all_of(seats.begin(), seats.end(), [&](const SeatState& s) {
            if (!PlayerSeat(s) || s.seat.player > 2)
                return true;
            if (!s.path.empty())
                return s.slot >= 0 && m_slotPlayer[s.slot] == s.seat.player;
            return std::find(std::begin(m_slotPlayer), std::end(m_slotPlayer), s.seat.player) == std::end(m_slotPlayer);
        });
    }

    void Model::FollowPlayers()
    {
        if (playerOfSlot == nullptr)
            return;
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            const int player = playerOfSlot(slot) + 1;
            if (player != m_slotPlayer[slot] && player > 0)
                fprintf(stderr, "[toybox] the figure on slot %d is Player %d's\n", slot, player);
            m_slotPlayer[slot] = player;
        }
        // Each exchange settles one player, so as many as there are seats are enough.
        size_t exchanges = 0;
        for (size_t i = 0; i < seats.size() && exchanges < seats.size();)
        {
            SeatState& s = seats[i];
            const int player =
                PlayerSeat(s) && s.slot >= 0 && (s.physical || !s.path.empty()) ? m_slotPlayer[s.slot] : 0;
            const auto own = std::find_if(seats.begin(), seats.end(),
                [&](const SeatState& seat) { return PlayerSeat(seat) && seat.seat.player == player; });
            if (own == seats.end() || &*own == &s)
            {
                i++;
                continue;
            }
            std::swap(s, *own);
            std::swap(s.seat, own->seat);
            exchanges++;
        }
    }

    void Model::RefreshSeats(uint64_t now)
    {
        if (netplay::Online())
        {
            for (size_t index = 0; index < seats.size(); ++index)
            {
                auto& target = seats[index];
                target.slot = PortalOnlineSlot(int(index));
                target.slot2 = PortalOnlineSlot(int(index), 1);
                const auto path = PortalSlotFigure(target.slot);
                const auto second = PortalSlotFigure(target.slot2);
                // A toy of the player's real portal: what the game read of it, as on a mixed portal.
                const bool real = PortalSlotIsReal(target.slot), real2 = PortalSlotIsReal(target.slot2);
                const bool physical = real || (real2 && path.empty());
                const RealToy toy = physical ? ReadRealToy(real ? target.slot : target.slot2) : RealToy{};
                const RealToy half = real2 ? ReadRealToy(target.slot2) : RealToy{};
                if (target.path != path || target.path2 != second || target.physical != physical ||
                    target.physicalKnown != toy.known || target.physicalType != toy.type)
                    m_dirty = true;
                target.path = path;
                target.path2 = second;
                target.physical = physical;
                target.physicalKnown = toy.known;
                target.physicalType = toy.type;
                target.physicalVariant = toy.variant;
                target.physicalSerial = toy.serial;
                target.physicalLevel = toy.level;
                target.physicalGold = toy.gold;
                target.realHalfSlot = !physical && half.known ? target.slot2 : -1;
                target.realHalfType = target.physicalType2 = half.type;
                target.realHalfVariant = target.physicalVariant2 = half.variant;
                if (physical && !(real && half.known)) // no bottom to show
                {
                    target.slot = real ? target.slot : target.slot2;
                    target.slot2 = -1;
                }
                target.waiting = false;
                for (const auto& shown : { path, second })
                    if (!shown.empty() && FindFigure(shown) < 0)
                    {
                        Figure shownFigure;
                        if (collection::Read(shown, shownFigure))
                            figures.push_back(std::move(shownFigure));
                    }
            }
            return;
        }
        mixed = !realPortal && PortalIsMixed(); // an online session continued alone becomes one
        if (realPortal)
        {
            for (SeatState& s : seats)
            {
                s.physical = false;
                s.slot = s.slot2 = -1;
            }
            SeatRealToys();
            FollowPlayers();
            return;
        }
        // A mixed portal: the real toys are seen again after the virtual figures have their seats.
        if (mixed)
        {
            for (SeatState& s : seats)
            {
                if (s.physical)
                    s.slot = -1;
                s.physical = false;
                s.realHalfSlot = -1;
            }
        }

        std::string inSlot[PortalSlotCount];
        for (int slot = 0; slot < PortalSlotCount; slot++)
            inSlot[slot] = PortalSlotFigure(slot);
        std::vector<bool> claimed(PortalSlotCount, false);
        for (SeatState& s : seats)
        {
            const std::string was = s.path;
            if (s.slot >= 0 && !inSlot[s.slot].empty() && (s.path == inSlot[s.slot] || s.path.empty()))
            {
                s.path = inSlot[s.slot];
                claimed[s.slot] = true;
            }
            else if (s.slot >= 0 && !inSlot[s.slot].empty())
            {
                // Something else took the slot (F7, F8): seen as placed by hand.
                s.path = inSlot[s.slot];
                s.placedAt = 0;
                s.waiting = false;
                claimed[s.slot] = true;
            }
            else
            {
                s.path.clear();
                s.waiting = false;
            }
            // A swapper's bottom stays with its seat while its slot still holds it and the top did not change.
            if (!s.path2.empty() && s.path == was && s.slot2 >= 0 && inSlot[s.slot2] == s.path2)
                claimed[s.slot2] = true;
            else
            {
                s.path2.clear();
                s.slot2 = -1;
            }
        }
        // Figures placed elsewhere (the last session, F7, ARKEYAN_PORTAL_PLACE): the first free seat they fit. A swapper's
        // two tags (linked in the collection) go to one seat; a bottom waits for its top's turn.
        auto slotOf = [&](const std::string& path) {
            for (int slot = 0; slot < PortalSlotCount; slot++)
            {
                if (!path.empty() && inSlot[slot] == path && !claimed[slot])
                    return slot;
            }
            return -1;
        };
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            if (inSlot[slot].empty() || claimed[slot])
                continue;
            int found = FindFigure(inSlot[slot]);
            Figure read;
            const Figure* f = found >= 0 ? &figures[found] : (collection::Read(inSlot[slot], read) ? &read : nullptr);
            if (f != nullptr && f->IsSwapBottom() && !f->partner.empty() && slotOf(PathOf(f->partner)) >= 0)
                continue;
            for (SeatState& s : seats)
            {
                if (s.path.empty() && (s.slot < 0 || inSlot[s.slot].empty()) && f != nullptr && Accepts(s, *f))
                {
                    s.slot = slot;
                    s.path = inSlot[slot];
                    s.placedAt = 0;
                    claimed[slot] = true;
                    s.slot2 = f->IsSwapTop() && !f->partner.empty() ? slotOf(PathOf(f->partner)) : -1;
                    s.path2 = s.slot2 >= 0 ? inSlot[s.slot2] : std::string();
                    if (s.slot2 >= 0)
                        claimed[s.slot2] = true;
                    break;
                }
            }
        }
        if (mixed)
            SeatRealToys();
        FollowPlayers();
        // Did the title read the new figures?
        std::vector<int> retakes;
        for (size_t i = 0; i < seats.size(); i++)
        {
            SeatState& s = seats[i];
            if (!s.waiting || s.slot < 0)
                continue;
            PortalSlotSeen seen = PortalSeen(s.slot);
            if (s.slot2 >= 0) // a swapper is taken when the title read both tags
                seen.headRead = std::min(seen.headRead, PortalSeen(s.slot2).headRead);
            if (retake::Taken(seen.headRead, s.placedAt))
            {
                s.waiting = false;
                s.late = false;
                const Figure* f = SeatFigure(int(i));
                fprintf(stderr, "[toybox] %s: the game took %s (slot %d, %.1f s after the change)\n",
                    SeatTag(int(i)).c_str(), f != nullptr ? FigureName(*f).c_str() : FileName(s.path).c_str(), s.slot,
                    double(seen.headRead - s.placedAt) / 1e9);
                m_dirty = true;
            }
            else if (!s.physical && !s.path.empty() && retake::Due(s.retakes, now - s.placedAt, int(i) == askedSeat) &&
                     (!arriving || now - s.placedAt > arrival::MaxWaitNs))
                retakes.push_back(int(i));
            else if (!s.late && now - s.placedAt > LateAfter)
            {
                s.late = true;
                const Figure* f = SeatFigure(int(i));
                char text[160];
                snprintf(text, sizeof(text), L("The game has not taken %s yet", "Le jeu n'a pas encore pris %s"),
                    f != nullptr ? FigureName(*f).c_str() : "?");
                Toast(text, 5);
                fprintf(stderr, "[toybox] %s: not read by the game after 20 s (slot %d)\n", SeatTag(int(i)).c_str(),
                    s.slot);
            }
        }
        for (int seatIndex : retakes)
            Retake(seatIndex, now);
        ReleaseHeld(now);
    }

    uint64_t Model::Unsettled(uint64_t now) const
    {
        uint64_t newest = UINT64_MAX;
        for (const SeatState& s : seats)
        {
            if (s.waiting && !s.physical && s.placedAt != 0)
                newest = std::min(newest, now - s.placedAt);
        }
        return newest;
    }

    void Model::ReleaseHeld(uint64_t now)
    {
        if (m_held.empty())
            return;
        // One at a time: the figure put on now holds the others until the game took it.
        Held held = m_held.front();
        const bool locked = held.swap ? !PlayersSettled() : arrival::Locked(arriving, Unsettled(now));
        if (!arrival::Release(locked, now - held.since))
            return;
        m_held.erase(m_held.begin());
        // The game gave the swap's first figure to the other player: this one goes to the seat left free.
        if (held.swap && !seats[held.seat].path.empty())
            for (size_t i = 0; i < seats.size(); i++)
                if (PlayerSeat(seats[i]) && seats[i].seat.player <= 2 && seats[i].path.empty())
                    held.seat = int(i);
        fprintf(stderr, "[toybox] %s: held %.1f s, put on now%s\n", SeatTag(held.seat).c_str(),
            double(now - held.since) / 1e9, arriving ? " (the game still brings a figure in)" : "");
        m_releasing = true;
        PutOn(held.seat, held.path, held.fromWheel);
        m_releasing = false;
    }

    void Model::Retake(int seatIndex, uint64_t now)
    {
        const std::string path = seats[seatIndex].path;
        const int tries = seats[seatIndex].retakes + 1;
        const bool done = ReplaceCards({ { seatIndex, path } });
        SeatState& s = seats[seatIndex];
        // Counted even when refused, so a portal that keeps refusing is not asked every frame.
        s.retakes = tries;
        if (!done)
            return;
        s.placedAt = now;
        s.waiting = true;
        s.late = false;
        const Figure* f = SeatFigure(seatIndex);
        fprintf(stderr, "[toybox] %s: the game has not taken %s: put on again (%d of %d)\n", SeatTag(seatIndex).c_str(),
            f != nullptr ? FigureName(*f).c_str() : FileName(path).c_str(), tries, retake::MaxTries);
    }

    int Model::FreeSlot(int seatIndex, int half, uint32_t available, uint32_t planned) const
    {
        if (netplay::Online())
            return SeatWritable(seatIndex) ? PortalOnlineSlot(seatIndex, half) : -1;
        auto used = [&](int slot) {
            if ((planned >> slot & 1) != 0 || PortalSlotIsReal(slot))
                return true;
            if ((available >> slot & 1) != 0)
                return false;
            if (!PortalSlotFigure(slot).empty())
                return true;
            for (size_t i = 0; i < seats.size(); i++)
            {
                if (int(i) != seatIndex && (seats[i].slot == slot || seats[i].slot2 == slot))
                    return true;
            }
            return false;
        };
        // Where the seat's figures sit: the slot it had, else the seat's own place (the launcher's too), so that the
        // title, which reads the players in slot order, finds player 1 below player 2 whichever was put on first.
        int preferred = gameInfo != nullptr ? collection::SeatSlot(*gameInfo, size_t(seatIndex), half) : -1;
        if (preferred < 0)
            preferred = seatIndex + half;
        int own = half == 0 ? seats[seatIndex].slot : seats[seatIndex].slot2;
        if (own >= 0 && !used(own))
            return own;
        if (preferred < PortalSlotCount && !used(preferred))
            return preferred;
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            if (!used(slot))
                return slot;
        }
        return -1;
    }

    void Model::RemoveFromPortal(int seatIndex)
    {
        SeatState& s = seats[seatIndex];
        if (netplay::Online())
        {
            std::vector<PortalFigureChange> changes;
            if (s.slot >= 0 && !s.path.empty())
                changes.push_back({ s.slot, {} });
            if (s.slot2 >= 0 && !s.path2.empty())
                changes.push_back({ s.slot2, {} });
            if (!changes.empty())
                PortalReplaceFigures(changes);
            s.path2.clear();
            s.slot2 = -1;
            return;
        }
        if (s.slot >= 0 && !s.path.empty())
            PortalRemoveFigure(s.slot);
        if (s.slot2 >= 0 && !s.path2.empty())
            PortalRemoveFigure(s.slot2);
        s.path2.clear();
        s.slot2 = -1;
    }

    bool Model::ReplaceCards(const std::vector<std::pair<int, std::string>>& cards)
    {
        for (const auto& card : cards)
            if (!SeatWritable(card.first))
            {
                fprintf(stderr, "[toybox] %s: not this player's seat\n", SeatTag(card.first).c_str());
                return false;
            }
        std::vector<PortalFigureChange> changes;
        uint32_t available = 0, planned = 0;
        auto change = [&](int slot, const std::string& path) {
            for (PortalFigureChange& entry : changes)
            {
                if (entry.slot == slot)
                {
                    entry.path = path;
                    return;
                }
            }
            changes.push_back({ slot, path });
        };
        for (const auto& [seatIndex, path] : cards)
        {
            const SeatState& s = seats[seatIndex];
            for (const auto& [slot, occupied] :
                { std::pair{ s.slot, !s.path.empty() }, std::pair{ s.slot2, !s.path2.empty() } })
            {
                if (slot >= 0 && occupied)
                {
                    available |= uint32_t(1) << slot;
                    change(slot, {});
                }
            }
        }
        std::vector<SeatState> next;
        for (const auto& [seatIndex, path] : cards)
        {
            SeatState s = seats[seatIndex];
            s.path.clear();
            s.path2.clear();
            s.slot = s.slot2 = -1;
            if (!path.empty())
            {
                int index = FindFigure(path);
                if (index < 0)
                {
                    fprintf(
                        stderr, "[toybox] %s: the figure is no longer in the collection\n", SeatTag(seatIndex).c_str());
                    return false;
                }
                Card card = collection::CardOf(figures, size_t(index));
                int halfIndex = 0;
                for (const Figure* half : card.Halves())
                {
                    int slot = FreeSlot(seatIndex, halfIndex, available, planned);
                    if (slot < 0)
                    {
                        fprintf(stderr, "[toybox] %s: no free portal slot%s\n", SeatTag(seatIndex).c_str(),
                            netplay::Online() ? " (online: this seat has no slot of its own)" : "");
                        return false;
                    }
                    planned |= uint32_t(1) << slot;
                    change(slot, half->path);
                    (halfIndex == 0 ? s.slot : s.slot2) = slot;
                    (halfIndex == 0 ? s.path : s.path2) = half->path;
                    halfIndex++;
                }
            }
            next.push_back(std::move(s));
        }
        if (!PortalReplaceFigures(changes))
            return false;
        for (size_t i = 0; i < cards.size(); i++)
        {
            const int seatIndex = cards[i].first;
            seats[seatIndex] = std::move(next[i]);
            const SeatState& s = seats[seatIndex];
            if (int index = FindFigure(cards[i].second); index >= 0 && s.slot >= 0)
                fprintf(stderr, "[toybox] %s: %s on slot %d%s\n", SeatTag(seatIndex).c_str(),
                    FigureName(figures[index]).c_str(), s.slot,
                    s.slot2 >= 0 ? (" and slot " + std::to_string(s.slot2) + " (bottom)").c_str() : "");
        }
        return true;
    }

    puton::Refusal Model::Refuses(int seatIndex, const std::string& path) const
    {
        int index = FindFigure(path);
        if (index < 0 || seatIndex < 0 || seatIndex >= int(seats.size()))
            return puton::Check(realPortal, false, false, {});
        const Card card = collection::CardOf(figures, size_t(index));
        const SeatState& target = seats[size_t(seatIndex)];
        puton::Half halves[2];
        size_t count = 0;
        for (const Figure* half : { card.first, card.second })
        {
            if (half != nullptr)
                halves[count++] = { half->lock.Busy(),
                    half->toy == nullptr || Catalogue::Get().Accepts(game, half->type), Accepts(target, *half) };
        }
        return puton::Check(realPortal, true, target.physical, std::span(halves, count));
    }

    bool Model::PutOn(int seatIndex, const std::string& path, bool fromWheel)
    {
        const int source = SeatOf(path);
        if (source >= 0 && !SeatWritable(source) && PortalSeatWritable(seats[size_t(source)].seat.player))
        {
            Toast(SeatLabel(source) + L(" is playing it", " la joue"));
            return false;
        }
        if (!SeatWritable(seatIndex) || (source >= 0 && !SeatWritable(source)))
        {
            Toast(L("This seat belongs to the other player", "Cette place appartient à l'autre joueur"));
            return false;
        }
        const puton::Refusal refusal = Refuses(seatIndex, path);
        if (refusal == puton::Refusal::RealPortal)
        {
            Toast(L("Real portal: use the virtual portal to play it",
                      "Portail réel : utilisez le portail virtuel pour la jouer"),
                5);
            m_refusal = toyboxlink::refusal::Real;
            return false;
        }
        if (refusal == puton::Refusal::Unknown)
        {
            m_refusal = toyboxlink::refusal::Unknown;
            return false;
        }
        // A swapper is one card, placed by its top: both halves go on the portal.
        const Card card = collection::CardOf(figures, size_t(FindFigure(path)));
        const Figure f = *card.first;
        const std::string cardPath = f.path;
        SeatState& target = seats[seatIndex];
        switch (refusal)
        {
        case puton::Refusal::RealFigure:
            Toast(L("A real figure is there: lift it off the portal first",
                "Une vraie figurine y est : retirez-la d'abord du portail"));
            m_refusal = toyboxlink::refusal::Real;
            return false;
        case puton::Refusal::Busy:
            for (const Figure* half : card.Halves())
            {
                if (half->lock.Busy())
                {
                    Toast(std::string(L("In use by ", "Utilisée par ")) + LockOwner(half->lock));
                    break;
                }
            }
            m_refusal = toyboxlink::refusal::Busy;
            return false;
        case puton::Refusal::CannotRead:
            Toast(GameName() + L(" cannot read ", " ne lit pas ") + FigureName(f));
            m_refusal = toyboxlink::refusal::CannotRead;
            return false;
        case puton::Refusal::WrongSeat:
            Toast(FigureName(f) + L(" doesn't go on ", " ne va pas en ") + SeatLabel(seatIndex));
            m_refusal = toyboxlink::refusal::CannotRead;
            return false;
        default: break;
        }
        int other = SeatOf(cardPath);
        // Put on its own seat again: lifted and placed once more. The way out when the game read a figure and dropped
        // it (Giants after a quick swap: read in full, then "Loading" for good).
        const bool again = other == seatIndex;
        if (again)
            other = -1;
        // A held pick for this seat gives way to this one; putting the seat's own figure on again is never held.
        std::erase_if(m_held, [&](const Held& h) { return h.seat == seatIndex; });
        if (!again && !m_releasing)
        {
            const uint64_t now = SDL_GetTicksNS();
            if (arrival::Locked(arriving, Unsettled(now)))
            {
                m_held.push_back({ seatIndex, cardPath, fromWheel, now });
                Toast(SeatTag(seatIndex) + L(" next: ", " ensuite : ") + FigureName(f) +
                      L(" (once the game is ready)", " (dès que le jeu est prêt)"));
                toastKind = ToastKind::Figure;
                toastFigure = f.path;
                toastSeat = seatIndex;
                fprintf(stderr, "[toybox] %s: %s held: %s\n", SeatTag(seatIndex).c_str(), FigureName(f).c_str(),
                    arriving ? "the game brings a figure in" : "the last figure is not taken yet");
                m_dirty = true;
                if (puton::Closes(open, seatIndex, ownSeat))
                    Close();
                return true;
            }
        }
        if (other >= 0)
        {
            if (PlayerSeat(seats[other]) && PlayerSeat(target) && !target.path.empty())
            {
                if (fromWheel)
                {
                    return SwapPlayers();
                }
                std::string question = FigureName(f) + L(" plays as ", " joue en ") + SeatLabel(other) + ".";
                Ask({ L("Swap players?", "Échanger les joueurs ?"), question,
                    { L("Swap ", "Échanger ") + SeatTag(other) + L(" and ", " et ") + SeatTag(seatIndex),
                        L("Cancel", "Annuler") },
                    0, false, [this](int choice) {
                        if (choice == 0)
                            SwapPlayers();
                    } });
                return false;
            }
        }

        std::string before = target.path;
        std::vector<std::pair<int, std::string>> cards{ { seatIndex, cardPath } };
        if (other >= 0)
            cards.push_back({ other, {} });
        if (!ReplaceCards(cards))
        {
            // Online, a refused change is rarely a full portal: the game log says why.
            Toast(netplay::Online()
                      ? L("Couldn't put this figure on the online portal: see the game log",
                            "Impossible de poser cette figurine sur le portail en ligne : voir le journal du jeu")
                      : L("The portal is full", "Le portail est plein"));
            m_refusal = toyboxlink::refusal::Full;
            return false;
        }
        if (other >= 0)
            seats[other].waiting = false;
        uint64_t now = SDL_GetTicksNS();
        if (!again)
            target.previous = before;
        target.placedAt = now;
        target.retakes = 0;
        target.waiting = true;
        target.late = false;

        int was = FindFigure(before);
        std::string text =
            SeatTag(seatIndex) + ": " + (was >= 0 && !again ? FigureName(figures[was]) + " → " : "") + FigureName(f);
        Toast(text);
        toastKind = ToastKind::Figure; // its card: the figure's picture, its seat and level
        toastFigure = f.path;
        toastSeat = seatIndex;
        fprintf(stderr, "[toybox] %s: %s on slot %d%s\n", SeatTag(seatIndex).c_str(), FigureName(f).c_str(),
            target.slot, target.slot2 >= 0 ? (" and slot " + std::to_string(target.slot2) + " (bottom)").c_str() : "");
        std::string keep = list.cells.empty() || list.cells[list.cursor].kind != Cell::Kind::Figure
                               ? cardPath
                               : figures[list.cells[list.cursor].figure].path;
        if (ListShown())
        {
            Reload();
            BuildList();
            Refocus(keep);
        }
        if (puton::Closes(open, seatIndex, ownSeat))
            Close();
        return true;
    }

    void Model::DropCard(int seatIndex, const std::string& path) { PutOn(seatIndex, path); }

    void Model::MoveCard(const std::string& path, const std::string& before)
    {
        if (!MoveBefore(FileName(path), before.empty() ? std::string() : FileName(before), game))
            return;
        Reload();
        BuildList();
        Refocus(path);
    }

    void Model::DropSeat(int from, int to)
    {
        if (from < 0 || from >= int(seats.size()) || from == to)
            return;
        if (to < 0)
            TakeOff(from);
        else
            PutOn(to, seats[size_t(from)].path);
    }

    void Model::TakeOff(int seatIndex)
    {
        if (!SeatWritable(seatIndex))
            return;
        SeatState& s = seats[seatIndex];
        if (realPortal || s.path.empty())
            return;
        const Figure* f = SeatFigure(seatIndex);
        std::string shown = f != nullptr ? FigureName(*f) : FileName(s.path);
        RemoveFromPortal(seatIndex);
        s.previous = s.path;
        s.path.clear();
        s.waiting = false;
        Toast(SeatTag(seatIndex) + ": " + shown + L(" taken off", " retiré"));
        if (ListShown())
        {
            Reload();
            BuildList();
        }
    }

    bool Model::SwapPlayers()
    {
        if (netplay::Online())
            return false;
        int a = -1, b = -1;
        for (size_t i = 0; i < seats.size(); i++)
        {
            if (PlayerSeat(seats[i]) && seats[i].seat.player == 1)
                a = int(i);
            if (PlayerSeat(seats[i]) && seats[i].seat.player == 2)
                b = int(i);
        }
        if (a < 0 || b < 0 || realPortal)
            return false;
        if (!SeatWritable(a) || !SeatWritable(b))
        {
            Toast(L("This seat belongs to the other player", "Cette place appartient à l'autre joueur"));
            return false;
        }
        if (seats[a].physical || seats[b].physical)
        {
            Toast(L(
                "A real figure plays: change it on the portal", "Une vraie figurine joue : changez-la sur le portail"));
            m_refusal = toyboxlink::refusal::Real;
            return false;
        }
        if (Swapping(a) || Swapping(b))
            return false;
        std::string pa = seats[a].path, pb = seats[b].path;
        // Two at once could go to either player: both off, then Player 1's, then Player 2's once the game has it.
        const bool inTurn = swapInTurn && !pa.empty() && !pb.empty();
        if (!ReplaceCards({ { a, inTurn ? std::string() : pb }, { b, inTurn ? std::string() : pa } }))
        {
            Toast(L("The figures could not be swapped", "Les figurines n'ont pas pu être échangées"));
            m_refusal = toyboxlink::refusal::Full;
            return false;
        }
        uint64_t now = SDL_GetTicksNS();
        seats[a].previous = pa;
        seats[b].previous = pb;
        for (int seatIndex : { a, b })
        {
            seats[seatIndex].placedAt = now;
            seats[seatIndex].retakes = 0;
            seats[seatIndex].waiting = !seats[seatIndex].path.empty();
            seats[seatIndex].late = false;
        }
        if (inTurn)
        {
            m_held.push_back({ a, pb, false, now, true });
            m_held.push_back({ b, pa, false, now, true });
            if (open)
                Close(); // the open Toy Box pauses the game, which would not see them leave
        }
        Toast(L("Players swapped: ", "Joueurs échangés : ") + SeatTag(a) + L(" and ", " et ") + SeatTag(b));
        if (ListShown())
        {
            Reload();
            BuildList();
        }
        return true;
    }

    void Model::ClearPortal()
    {
        PortalRemoveAllFigures();
        for (SeatState& s : seats)
        {
            if (!PortalSeatWritable(s.seat.player))
                continue;
            s.path.clear();
            s.path2.clear();
            s.slot2 = -1;
            s.waiting = false;
        }
        Toast(L("Portal cleared", "Portail vidé"));
        if (ListShown())
        {
            Reload();
            BuildList();
        }
    }

    std::string Model::RemotePut(int seatIndex, const std::string& path)
    {
        if (seatIndex < 0 || seatIndex >= int(seats.size()) || path.empty())
            return toyboxlink::refusal::Unknown;
        if (!PortalIsEmulated())
            return toyboxlink::refusal::NoPortal;
        if (!SeatWritable(seatIndex) || realPortal || seats[seatIndex].physical)
            return toyboxlink::refusal::Real;
        std::string wanted = path;
        if (FindFigure(wanted) < 0)
            Reload(); // made in the launcher since the game started
        if (FindFigure(wanted) < 0)
        {
            // The same file under another spelling (a link, a case-insensitive folder).
            for (const Figure& f : figures)
            {
                std::error_code error;
                if (std::filesystem::equivalent(f.path, path, error) && !error)
                {
                    wanted = f.path;
                    break;
                }
            }
        }
        m_refusal.clear();
        Remote remote(*this);
        if (PutOn(seatIndex, wanted, true))
            return {};
        return m_refusal.empty() ? std::string(toyboxlink::refusal::Full) : m_refusal;
    }

    std::string Model::RemoteOff(int seatIndex)
    {
        if (seatIndex < 0 || seatIndex >= int(seats.size()))
            return toyboxlink::refusal::Unknown;
        if (!SeatWritable(seatIndex) || realPortal || seats[seatIndex].physical)
            return toyboxlink::refusal::Real;
        Remote remote(*this);
        TakeOff(seatIndex);
        return {};
    }

    std::string Model::RemoteSwap()
    {
        if (!PortalIsEmulated())
            return toyboxlink::refusal::NoPortal;
        for (const SeatState& s : seats)
        {
            if (PlayerSeat(s) && (realPortal || s.physical))
                return toyboxlink::refusal::Real;
        }
        Remote remote(*this);
        return SwapPlayers() ? std::string() : std::string(toyboxlink::refusal::Full);
    }

    std::string Model::RemoteClear()
    {
        if (!PortalIsEmulated() || realPortal)
            return toyboxlink::refusal::NoPortal;
        Remote remote(*this);
        ClearPortal();
        return {};
    }

    std::vector<toyboxlink::Seat> Model::RemoteSeats() const
    {
        std::vector<toyboxlink::Seat> shown(seats.size());
        for (size_t i = 0; i < seats.size(); i++)
        {
            const SeatState& s = seats[i];
            toyboxlink::Seat& out = shown[i];
            if (!SeatWritable(int(i)))
            {
                out.kind = toyboxlink::Seat::Kind::Real;
                if (const Figure* shownFigure = SeatFigure(int(i)))
                {
                    out.type = shownFigure->type;
                    out.variant = shownFigure->variant;
                    out.known = true;
                    out.serial = shownFigure->serial;
                }
            }
            else if (s.physical)
            {
                out.kind = toyboxlink::Seat::Kind::Real;
                out.type = s.physicalType;
                out.variant = s.physicalVariant;
                out.known = s.physicalKnown;
                out.serial = s.physicalSerial;
            }
            else if (!s.path.empty())
            {
                out.kind = toyboxlink::Seat::Kind::Virtual;
                out.path = s.path;
                out.path2 = s.path2;
                out.taken = !s.waiting;
                if (s.realHalfSlot >= 0)
                {
                    out.realHalfType = s.realHalfType;
                    out.realHalfVariant = s.realHalfVariant;
                }
            }
        }
        return shown;
    }

    void Model::SeatOptions(int seatIndex)
    {
        if (!SeatWritable(seatIndex))
        {
            Toast(L("This seat belongs to the other player", "Cette place appartient à l'autre joueur"));
            return;
        }
        SeatState& s = seats[seatIndex];
        std::vector<std::string> buttons;
        std::vector<int> ids; // 0 take off, 1 swap, 2 details, 3 undo, 4 clear, 5 save copy, 6 manage
        if (realPortal || s.physical)
        {
            if (s.physical && !keepRealCopies) // with the setting on, every real toy has its copy already
            {
                buttons.push_back(L("Save a copy to My Skylanders", "Garder une copie dans Mes Skylanders"));
                ids.push_back(5);
            }
        }
        else
        {
            if (!s.path.empty())
            {
                buttons.push_back(L("Take off", "Retirer"));
                ids.push_back(0);
            }
            if (PlayerSeat(s))
            {
                buttons.push_back(L("Swap players (P1 and P2)", "Échanger les joueurs (J1 et J2)"));
                ids.push_back(1);
            }
            if (!s.path.empty() && FindFigure(s.path) >= 0)
            {
                buttons.push_back(L("Figure details", "Fiche de la figurine"));
                ids.push_back(2);
            }
            if (s.late && FindFigure(s.previous) >= 0)
            {
                buttons.push_back(L("Undo", "Annuler le changement"));
                ids.push_back(3);
            }
            buttons.push_back(L("Clear the portal", "Vider le portail"));
            ids.push_back(4);
        }
        buttons.push_back(L("Manage the collection", "Gérer la collection"));
        ids.push_back(6);
        const std::string text =
            realcopy::EditHint(s.physical, keepRealCopies)
                ? L("To change this toy's stats, close the game and edit it in the launcher's Collection.",
                      "Pour modifier les stats de ce jouet, fermez le jeu et modifiez-le dans la Collection du "
                      "launcher.")
                : "";
        Ask({ SeatLabel(seatIndex), text, buttons, 0, false, [this, ids, seatIndex](int choice) {
                 if (choice < 0)
                     return;
                 switch (ids[choice])
                 {
                 case 0: TakeOff(seatIndex); break;
                 case 1: SwapPlayers(); break;
                 case 2: OpenFigure(FindFigure(seats[seatIndex].path)); break;
                 case 3: PutOn(seatIndex, seats[seatIndex].previous); break;
                 case 4:
                     Ask({ L("Clear the portal", "Vider le portail"),
                         L("Take every figure off the portal?", "Retirer toutes les figurines du portail ?"),
                         { L("Clear", "Vider"), L("Cancel", "Annuler") }, 1, false, [this](int c) {
                             if (c == 0)
                                 ClearPortal();
                         } });
                     break;
                 case 5: SaveCopy(seatIndex); break;
                 case 6: OpenManage(); break;
                 default: break;
                 }
             } });
    }

    namespace
    {
        // The toy as the game read it: what it read, the other blocks blank, the trailers keyed for its serial.
        FigureData SeenTag(const PortalSlotSeen& seen)
        {
            FigureData tag = figures::CreateFigure(figures::ToyType(seen.data), figures::Variant(seen.data));
            for (size_t block = 0; block < FigureBlockCount; block++)
            {
                if (block % 4 != 3 && (seen.blocks >> block & 1) != 0)
                    memcpy(tag.data() + block * FigureBlockSize, seen.data.data() + block * FigureBlockSize,
                        FigureBlockSize);
            }
            figures::WriteSectorKeys(tag);
            return tag;
        }

        // Read enough to show and edit: blocks 0-1 and a whole progress area (SaveCopy's mask).
        bool SeenEnough(uint64_t blocks)
        {
            constexpr uint64_t AreaA = uint64_t(0x1FF) << 8, AreaB = uint64_t(0x1FF) << 36;
            return (blocks & 3) == 3 && ((blocks & AreaA) == AreaA || (blocks & AreaB) == AreaB);
        }
    }

    void Model::SaveCopy(int seatIndex)
    {
        // The title reads blocks 0-1 (serial, toy, variant), both progress areas (8-16, 36-44) and the sector
        // trailers, not the blocks later games use [V: mask 88889FF88889FF8B on placement]. The copy keeps what was
        // read; the other blocks stay blank and the trailers get the keys of the toy's serial.
        std::vector<PortalSlotSeen> tags; // a real swapper: its top, then its bottom, saved as one card
        for (int slot : { seats[seatIndex].slot, seats[seatIndex].slot2 })
        {
            if (slot < 0)
                continue;
            PortalSlotSeen seen = PortalSeen(slot);
            fprintf(stderr, "[toybox] real portal copy: blocks read %016llX\n", (unsigned long long)seen.blocks);
            if (!SeenEnough(seen.blocks))
            {
                Toast(L("Not read by the game yet", "Pas encore lu par le jeu"), 5);
                return;
            }
            tags.push_back(seen);
        }
        std::string path, error;
        bool already = true;
        for (const PortalSlotSeen& seen : tags)
        {
            std::string copy = ImportTag(SeenTag(seen), &error);
            if (copy.empty())
            {
                Toast(L("Could not save a copy: ", "Copie impossible : ") + error, 5);
                return;
            }
            already = already && FindFigure(copy) >= 0;
            if (path.empty())
                path = copy;
            else
                Pair(path, copy);
        }
        if (already)
            Toast(L("Already in My Skylanders: ", "Déjà dans Mes Skylanders : ") + FileName(path), 5);
        else
        {
            Toast(L("Copy saved in My Skylanders: ", "Copie gardée dans Mes Skylanders : ") + FileName(path), 5);
            Reload();
            BuildList();
        }
    }

    void Model::FollowRealCopies()
    {
        m_realWaiting = false;
        if (m_realFailures.New(PortalRealWriteFailures()))
            Toast(keepRealCopies
                      ? L("Saved in My Skylanders. The toy is updated the next time it is placed.",
                            "Gardé dans Mes Skylanders. Le jouet sera mis à jour la prochaine fois qu'il sera posé.")
                      : L("The toy was not fully saved. Put it back on the portal before the session ends.",
                            "Le jouet n'est pas sauvegardé en entier. Reposez-le avant la fin de la session."),
                6);
        if (!keepRealCopies)
            return;
        const std::vector<PortalRealChoice> choices = PortalRealChoices();
        std::vector<std::string> paths;
        paths.reserve(choices.size());
        for (const PortalRealChoice& choice : choices)
            paths.push_back(choice.path);
        const std::string next = m_realQuestions.Next(paths, RealQuestionShown());
        if (next.empty())
            return;
        if (!open)
        {
            m_realWaiting = true;
            return;
        }
        const PortalRealChoice* asked = nullptr;
        for (const PortalRealChoice& choice : choices)
            if (choice.path == next)
                asked = &choice;
        if (asked == nullptr)
            return;
        // A swapper's other half waiting too: one question for both.
        Figure half, other;
        if (collection::Read(asked->path, half) && (half.IsSwapTop() || half.IsSwapBottom()))
            for (const PortalRealChoice& choice : choices)
                if (&choice != asked && collection::Read(choice.path, other) &&
                    (half.IsSwapTop() ? other.IsSwapBottom() : other.IsSwapTop()))
                {
                    half.IsSwapTop() ? AskRealSwapper(*asked, choice) : AskRealSwapper(choice, *asked);
                    return;
                }
        AskRealCopy(*asked);
    }

    bool Model::RealQuestionShown() const
    {
        return open && !m_realText.empty() && std::any_of(dialogs.begin(), dialogs.end(), [this](const Dialog& dialog) {
            return dialog.text == m_realText;
        });
    }

    // "Toy: ..." and "Here: ..." for the which-one-to-keep question; `toyFirst`: the toy was placed last.
    std::string Model::RealCopyLines(const PortalRealChoice& choice, const Figure& copy, bool& toyFirst) const
    {
        const Figure toy = collection::FigureOf(choice.toy);
        const uint64_t toyPlaced = realcopy::PlacedStamp(toy.state, toy.stats);
        const uint64_t copyPlaced = realcopy::PlacedStamp(copy.state, copy.stats);
        const uint32_t differs = toy.state == figures::AreaState::Valid && copy.state == figures::AreaState::Valid
                                     ? realcopy::Differences(toy.stats, copy.stats)
                                     : 0;
        const bool sameCount = realcopy::UpgradeCount(toy.stats) == realcopy::UpgradeCount(copy.stats);
        auto side = [&](const Figure& f, uint64_t placed) {
            std::string line = collection::LevelText(f, game, French());
            auto append = [&](const std::string& part) { line += (line.empty() ? "" : " · ") + part; };
            if (collection::HasProgress(f) && f.state == figures::AreaState::Valid)
                append(collection::Thousands(f.stats.gold, French()) + L(" gold", " or"));
            if ((differs & realcopy::Upgrades) != 0)
                append(std::to_string(realcopy::UpgradeCount(f.stats)) + L(" upgrades", " améliorations") +
                       (sameCount ? L(" (not the same)", " (pas les mêmes)") : ""));
            if ((differs & realcopy::HeroPoints) != 0)
                append(std::to_string(f.stats.heroPoints) + L(" hero points", " points de héros"));
            if ((differs & realcopy::Challenges) != 0)
                append(std::to_string(std::popcount(f.stats.heroicChallenges)) +
                       L(" heroic challenges", " défis héroïques"));
            if ((differs & realcopy::Hat) != 0)
            {
                const uint16_t hat = figures::HatFor(f.stats, game);
                append(hat == 0 ? std::string(L("no hat", "sans chapeau")) : HatName(hat));
            }
            if ((differs & realcopy::Nickname) != 0)
            {
                const std::string nickname = figures::NicknameUtf8(f.stats);
                append(nickname.empty() ? std::string(L("no nickname", "sans surnom")) : "\"" + nickname + "\"");
            }
            if ((differs & realcopy::PlayTime) != 0)
            {
                const uint32_t minutes = f.stats.playSeconds / 60;
                append(std::string(L("played ", "joué ")) +
                       (minutes >= 60 ? std::to_string(minutes / 60) + " h " : std::string()) +
                       std::to_string(minutes % 60) + " min");
            }
            char date[24] = "";
            if (placed != 0)
                snprintf(date, sizeof(date), "%04u-%02u-%02u %02u:%02u", unsigned(f.stats.lastPlaced.year),
                    unsigned(f.stats.lastPlaced.month), unsigned(f.stats.lastPlaced.day),
                    unsigned(f.stats.lastPlaced.hour), unsigned(f.stats.lastPlaced.minute));
            append(placed != 0 ? std::string(L("placed ", "posé le ")) + date : std::string(L("no date", "sans date")));
            return line;
        };
        toyFirst = realcopy::ToyFirst(toyPlaced, copyPlaced);
        return std::string(L("Toy: ", "Jouet : ")) + side(toy, toyPlaced) + "\n" + L("Here: ", "Ici : ") +
               side(copy, copyPlaced);
    }

    void Model::AskRealSwapper(const PortalRealChoice& top, const PortalRealChoice& bottom)
    {
        Figure topCopy, bottomCopy;
        if (!collection::Read(top.path, topCopy) || !collection::Read(bottom.path, bottomCopy))
        {
            AskRealCopy(top); // one half unreadable: asked (or settled) on its own
            return;
        }
        bool topToyFirst = true, bottomToyFirst = true;
        const std::string topLines = RealCopyLines(top, topCopy, topToyFirst);
        const std::string bottomLines = RealCopyLines(bottom, bottomCopy, bottomToyFirst);
        const std::string called = collection::SwapperName(FigureName(topCopy), FigureName(bottomCopy));
        // One question for the swapper, a choice for each half: both from the toy, both from here, or one of each.
        Dialog dialog{ called,
            std::string(L("Both halves were played on the toy and here. Which progress do you keep? The other one is "
                          "backed up.",
                "Les deux moitiés ont été jouées sur le jouet et ici. Quelle progression garder ? L'autre est "
                "sauvegardée.")) +
                "\n" + L("Top. ", "Haut. ") + topLines + "\n" + L("Bottom. ", "Bas. ") + bottomLines,
            { L("Keep the toy's", "Garder celle du jouet"), L("Keep this one", "Garder celle d'ici"),
                L("Top from the toy, bottom from here", "Haut du jouet, bas d'ici"),
                L("Top from here, bottom from the toy", "Haut d'ici, bas du jouet") },
            topToyFirst && bottomToyFirst     ? 0
            : !topToyFirst && !bottomToyFirst ? 1
            : topToyFirst                     ? 2
                                              : 3,
            false, [this, topPath = top.path, bottomPath = bottom.path, called](int button) {
                if (button < 0)
                {
                    m_realQuestions.Closed(topPath);
                    m_realQuestions.Closed(bottomPath);
                    Toast(called + L(" waits until you choose", " attend votre choix"), 5);
                    return;
                }
                PortalChooseReal(topPath, button == 0 || button == 2);
                PortalChooseReal(bottomPath, button == 0 || button == 3);
                m_realQuestions.Answered();
                Toast(
                    L("Your choice is kept, the toys are updated", "Votre choix est gardé, les jouets sont mis à jour"),
                    5);
            } };
        fprintf(stderr, "[toybox] which one to keep: swapper %s + %s\n", top.path.c_str(), bottom.path.c_str());
        m_realPath = top.path;
        m_realText = dialog.text;
        Ask(std::move(dialog));
    }

    void Model::AskRealCopy(const PortalRealChoice& choice)
    {
        const std::string path = choice.path;
        Figure copy;
        if (!collection::Read(path, copy))
        {
            // The copy is gone or unreadable: the toy is all there is.
            fprintf(stderr, "[toybox] real toy copy %s unreadable: the toy's progress is kept\n", path.c_str());
            PortalChooseReal(path, true);
            m_realQuestions.Answered();
            return;
        }
        bool toyFirst = true;
        const std::string lines = RealCopyLines(choice, copy, toyFirst);
        Dialog dialog{ FigureName(copy),
            std::string(L("It was played on the toy and here. Which progress do you keep? The other one is backed up.",
                "Elle a été jouée sur le jouet et ici. Quelle progression garder ? L'autre est sauvegardée.")) +
                "\n" + lines,
            { L("Keep the toy's", "Garder celle du jouet"), L("Keep this one", "Garder celle d'ici") },
            toyFirst ? 0 : 1, false, [this, path, called = FigureName(copy)](int button) {
                if (button < 0)
                {
                    m_realQuestions.Closed(path);
                    Toast(called + L(" waits until you choose", " attend votre choix"), 5);
                    return;
                }
                PortalChooseReal(path, button == 0);
                m_realQuestions.Answered();
                Toast(button == 0 ? L("The toy's progress is kept", "La progression du jouet est gardée")
                                  : L("This progress is kept, the toy is updated",
                                        "Cette progression est gardée, le jouet est mis à jour"),
                    5);
            } };
        fprintf(stderr, "[toybox] which one to keep: %s (the %s focused)\n", path.c_str(),
            dialog.focused == 0 ? "toy" : "copy");
        m_realPath = path;
        m_realText = dialog.text;
        Ask(std::move(dialog));
    }

    bool Model::Tick(uint64_t now)
    {
        if (now - m_lastScan > 250'000'000)
        {
            m_lastScan = now;
            std::vector<std::string> before;
            before.reserve(seats.size());
            for (const SeatState& s : seats)
                before.push_back(s.path + (s.waiting ? "*" : "") + (s.physical ? std::to_string(s.physicalType) : ""));
            RefreshSeats(now);
            FollowRealCopies();
            FollowPortal();
            FollowRoom();
            std::optional<presence::Toy> playerOne;
            for (size_t i = 0; i < seats.size(); i++)
            {
                const SeatState& s = seats[i];
                if (s.seat.id != "p1")
                    continue;
                if (s.physical)
                {
                    if (s.physicalKnown)
                        playerOne = presence::Toy{ s.physicalType, s.physicalVariant, s.physicalLevel };
                }
                else if (const Figure* f = SeatFigure(int(i)); f != nullptr)
                {
                    const int level = f->state == figures::AreaState::Valid ? std::min(f->level, LevelCap()) : 0;
                    playerOne = presence::Toy{ f->type, f->variant, level };
                }
                break;
            }
            presence::SetPlayerOne(playerOne);
            for (size_t i = 0; i < seats.size(); i++)
            {
                if (before[i] != seats[i].path + (seats[i].waiting ? "*" : "") +
                                     (seats[i].physical ? std::to_string(seats[i].physicalType) : ""))
                    m_dirty = true;
            }
        }
        // The game fades the portal's light all the time: only a visible step redraws.
        PortalLightState light = PortalLight();
        auto step = [](uint8_t v) { return uint32_t(std::min(255, (v + 32) / 64 * 64)); };
        uint32_t rgb = PortalLightOn(light) ? step(light.r) << 16 | step(light.g) << 8 | step(light.b) : 0;
        if (rgb != lightRgb)
        {
            lightRgb = rgb;
            m_dirty = true;
        }
        if (!toast.empty())
        {
            bool reduced = gamemenu::Current().reduceMotion;
            if (look::ToastGone(now, toastUntil, reduced))
            {
                toast.clear();
                toastKind = ToastKind::Notice;
                toastCaption.clear();
                toastFigure.clear();
                toastPicture = {};
                m_dirty = true;
            }
            else if (!open && look::ToastMotion(now, toastSince, toastUntil, reduced).moving)
                m_dirty = true; // sliding or fading over the game: one more frame (in the Toy Box it does not move)
        }
        if (holdStart != 0 && !dialogs.empty() && dialogs.back().hold)
        {
            holdProgress = std::min(float(now - holdStart) / float(HoldTime), 1.0f);
            m_dirty = true;
            if (now - holdStart >= HoldTime)
            {
                holdStart = 0;
                holdProgress = 0;
                Dialog dialog = std::move(dialogs.back());
                dialogs.pop_back();
                if (dialog.done)
                    dialog.done(0);
            }
        }
        return m_dirty;
    }

    void Model::Hold(bool held, uint64_t now)
    {
        if (dialogs.empty() || !dialogs.back().hold || dialogs.back().focused != 0)
        {
            holdStart = 0;
            return;
        }
        if (!held)
            m_holdArmed = true;
        if (held && holdStart == 0 && m_holdArmed)
            holdStart = now;
        else if (!held && holdStart != 0)
        {
            holdStart = 0;
            holdProgress = 0;
            m_dirty = true;
        }
    }

    // --- My Skylanders -------------------------------------------------------------------------------------------------

    void Model::BuildList()
    {
        const SeatState& s = seats[std::clamp(seat, 0, int(seats.size()) - 1)];
        // A search or a filter narrows the shelf: no "+ Add a figure" card among the results.
        const bool narrowed = !search.empty() || filterElement >= 0 || !filterGame.empty() || filterCategory >= 0;
        std::vector<Figure> shown;
        std::vector<int> map;
        // A swapper is one card: a half that passes brings the other half along.
        auto passes = [&](const Figure& f) {
            const Toy* toy = f.toy;
            return (filterElement < 0 || (toy != nullptr && int(toy->element) == filterElement)) &&
                   (filterCategory < 0 || (toy != nullptr && int(toy->category) == filterCategory)) &&
                   (filterGame.empty() || (toy != nullptr && Catalogue::Get().Accepts(filterGame, f.type)));
        };
        for (size_t i = 0; i < figures.size(); i++)
        {
            const Figure& f = figures[i];
            // A toy this game cannot read is not on its shelf (Arkeyan Launcher keeps the whole collection).
            if (!Accepts(s, f) || (f.toy != nullptr && !Catalogue::Get().Accepts(game, f.type)))
                continue;
            int other = f.partner.empty() ? -1 : FindFigure(PathOf(f.partner));
            if (!passes(f) && (other < 0 || !passes(figures[other])))
                continue;
            if (!search.empty() && !SearchMatches(search, collection::CardOf(figures, i), game))
                continue;
            shown.push_back(f);
            map.push_back(int(i));
        }
        // The shelf, as in Arkeyan Launcher: every figure once, in the player's sort and its sections, the running game's
        // first.
        std::vector<Section> sections = Shelf(shown, sort, game);
        shownCount = 0;
        for (const Section& section : sections)
            shownCount += int(section.items.size());
        if (FiltersActive() || sort != DefaultSort)
            fprintf(stderr, "[toybox] shelf: %d found for \"%s\" (element %d, game %s, type %d, sort %s)\n", shownCount,
                search.c_str(), filterElement, filterGame.c_str(), filterCategory, SortId(sort));

        std::string keep = !list.cells.empty() && list.cursor < int(list.cells.size()) &&
                                   list.cells[list.cursor].kind == Cell::Kind::Figure
                               ? figures.size() > size_t(list.cells[list.cursor].figure)
                                     ? figures[list.cells[list.cursor].figure].path
                                     : ""
                               : "";
        int oldCursor = list.cursor;

        Grid grid;
        auto addSection = [&](ListSection section, const std::vector<int>& items, bool addCard) {
            int index = int(grid.sections.size());
            section.firstRow = grid.rows;
            section.count = int(items.size());
            grid.sections.push_back(section);
            int column = 0;
            auto push = [&](Cell cell) {
                if (column == ListColumns)
                {
                    column = 0;
                    grid.rows++;
                }
                cell.section = index;
                cell.row = grid.rows;
                cell.column = column++;
                grid.cells.push_back(cell);
            };
            if (section.kind == Section::Kind::Foreign)
            {
                push({ Cell::Kind::Fold });
                column = ListColumns; // the fold is a whole row: its figures start below it
            }
            if (!section.folded)
            {
                for (int item : items)
                    push({ Cell::Kind::Figure, item });
            }
            if (addCard)
                push({ Cell::Kind::Add, -1, 0, 0, 0, Element::Count });
            grid.rows++;
        };
        // The + card follows the last known figure, before the unknown toys.
        const size_t known = size_t(std::count_if(sections.begin(), sections.end(), [](const Section& section) {
            return section.kind != Section::Kind::Unknown && section.kind != Section::Kind::Foreign;
        }));
        const bool addCard = !narrowed && !realPortal;
        // Nothing for this seat yet: the + card first ("Not owned yet" is one line, drawn beside it).
        if (known == 0 && addCard)
            addSection({ Section::Kind::Shelf, 0, {}, 0, false, false, false }, {}, true);
        for (size_t sectionIndex = 0; sectionIndex < sections.size(); sectionIndex++)
        {
            const Section& section = sections[sectionIndex];
            std::vector<int> items;
            items.reserve(section.items.size());
            for (size_t i : section.items)
                items.push_back(map[i]);
            ListSection header{ section.kind, section.value, section.game };
            header.titled = section.kind != Section::Kind::Shelf;
            if (section.kind == Section::Kind::Foreign)
            {
                header.foreign = true;
                header.folded = !foreignOpen;
            }
            addSection(header, items, addCard && sectionIndex + 1 == known);
        }
        grid.rowHeight = 166;
        grid.headerHeight = 40;
        grid.visibleHeight = 420;
        list = std::move(grid);
        list.cursor = 0;
        if (!keep.empty())
            Refocus(keep);
        else
            list.cursor = std::clamp(oldCursor, 0, std::max(int(list.cells.size()) - 1, 0));
        FixGrid(list, 0);
        m_dirty = true;
    }

    void Model::Refocus(const std::string& path)
    {
        // Each figure has one card.
        int found = -1;
        for (size_t i = 0; i < list.cells.size() && found < 0; i++)
        {
            const Cell& cell = list.cells[i];
            if (cell.kind == Cell::Kind::Figure && figures[cell.figure].path == path)
                found = int(i);
        }
        if (found >= 0)
        {
            list.cursor = found;
            FixGrid(list, 0);
            return;
        }
        list.cursor = std::clamp(list.cursor, 0, std::max(int(list.cells.size()) - 1, 0));
        FixGrid(list, 0);
    }

    void Model::FixGrid(Grid& grid, int) { grid.Fix(); }

    bool Model::MoveGrid(Grid& grid, Command command)
    {
        if (grid.cells.empty())
            return false;
        nav::Move move = command == Command::Up     ? nav::Move::Up
                         : command == Command::Down ? nav::Move::Down
                         : command == Command::Left ? nav::Move::Left
                                                    : nav::Move::Right;
        std::vector<nav::Place> places;
        places.reserve(grid.cells.size());
        for (const Cell& cell : grid.cells)
            places.push_back({ cell.row, cell.column });
        if (grid.keptAt != grid.cursor)
            grid.keep = grid.cells[size_t(grid.cursor)].column;
        int next = nav::GridMove(places, grid.cursor, grid.keep, move);
        if (next < 0)
            return false;
        grid.cursor = next;
        grid.keptAt = move == nav::Move::Up || move == nav::Move::Down ? next : -1;
        FixGrid(grid, 0);
        m_dirty = true;
        return true;
    }

    void Model::JumpSection(Grid& grid, int step)
    {
        if (grid.cells.empty())
            return;
        grid.ShowSection(std::clamp(grid.cells[grid.cursor].section + step, 0, int(grid.sections.size()) - 1));
        m_dirty = true;
    }

    std::string Model::SectionLabel(const ListSection& section) const
    {
        char text[96];
        switch (section.kind)
        {
        case Section::Kind::Shelf: return L("Your figures", "Vos figurines");
        case Section::Kind::Element:
            // The only character without an element is Kaos (Imaginators' Kaos element).
            return Element(section.value) == Element::None ? std::string("Kaos") : ElementLabel(Element(section.value));
        case Section::Kind::Category:
            return Category(section.value) == Category::Mini ? std::string("Minis")
                                                             : CategoryLabel(Category(section.value));
        case Section::Kind::Game:
        {
            const Game* g = Catalogue::Get().FindGame(section.game);
            return g != nullptr ? g->name : section.game;
        }
        case Section::Kind::Series:
            return VariantKind(section.value) == VariantKind::Base ? L("Series 1 and standard", "Série 1 et standard")
                                                                   : VariantLabel(VariantKind(section.value));
        case Section::Kind::Level: snprintf(text, sizeof(text), L("Level %d", "Niveau %d"), section.value); return text;
        case Section::Kind::Letter: return std::string(1, char(section.value));
        case Section::Kind::Unknown: return L("Unknown toys", "Jouets inconnus");
        case Section::Kind::Foreign:
            snprintf(text, sizeof(text), L("Not for this game (%d)", "Pas pour ce jeu (%d)"), section.count);
            return text;
        }
        return {};
    }

    // --- Commands ---------------------------------------------------------------------------------------------------------

    void Model::Run(Command command)
    {
        if (command == Command::None)
            return;
        m_dirty = true;
        if (!dialogs.empty())
        {
            RunDialog(command);
            return;
        }
        if (railFocus && ((screen == Screen::Home && !filtersOpen) || screen == Screen::Settings ||
                             screen == Screen::Achievements || screen == Screen::Commands))
        {
            RunRail(command);
            return;
        }
        railFocus = false; // the page beside the rail is gone (a screen opened by the game or the mouse)
        switch (screen)
        {
        case Screen::Home: RunHome(command); break;
        case Screen::WheelList: RunList(command, true); break;
        case Screen::Figure: RunFigure(command); break;
        case Screen::Pin: RunPin(command); break;
        case Screen::Swap: RunSwap(command); break;
        case Screen::Backups: RunBackups(command); break;
        case Screen::Stats: RunStats(command); break;
        case Screen::Creation: RunCreation(command); break;
        case Screen::Pick: RunPick(command); break;
        case Screen::Add: RunAdd(command); break;
        case Screen::Name: RunName(command); break;
        case Screen::Manage: RunManage(command); break;
        case Screen::Menu: RunMenu(command); break;
        case Screen::Settings: RunSettings(command); break;
        case Screen::Achievements: RunAchievements(command); break;
        case Screen::Commands: RunCommands(command); break;
        case Screen::Wheel:
            if (command == Command::Back)
            {
                AimWheel(-1);
                ConfirmWheel();
            }
            else if (command == Command::Accept)
                ConfirmWheel();
            else if (command == Command::View)
                WheelList();
            else if (command == Command::PreviousSection || command == Command::NextSection)
                WheelSeat(command == Command::NextSection ? 1 : -1);
            break;
        }
    }

    void Model::RunDialog(Command command)
    {
        Dialog& dialog = dialogs.back();
        int count = int(dialog.buttons.size());
        switch (command)
        {
        case Command::Up:
        case Command::Left:
            dialog.focused = (dialog.focused + count - 1) % std::max(count, 1);
            holdStart = 0;
            break;
        case Command::Down:
        case Command::Right:
            dialog.focused = (dialog.focused + 1) % std::max(count, 1);
            holdStart = 0;
            break;
        case Command::Accept:
        case Command::Back:
        {
            if (command == Command::Accept && dialog.hold && dialog.focused == 0)
                return; // held: Hold() and Tick() finish it
            int choice = command == Command::Back ? -1 : dialog.focused;
            Dialog done = std::move(dialog);
            dialogs.pop_back();
            if (done.done)
                done.done(choice);
            break;
        }
        default: break;
        }
    }

    std::vector<std::string> Model::ColumnRows() const
    {
        if (realPortal)
            return { L("Manage", "Gérer") };
        return { L("Add", "Ajouter"), L("Manage", "Gérer") };
    }

    void Model::FocusSeat(int index)
    {
        if (index < 0 || index >= int(seats.size()))
            return;
        bool changed = index != seat;
        seat = index;
        column = index;
        if (changed)
        {
            BuildList();
            list.cursor = 0;
            // Rebuilt under the player's eyes (LB/RB in the grid) it starts at its first card; rebuilt while the focus is
            // on the seats or the bar, the focus comes down onto the card nearest under it (HomeStep).
            gridKnown = homeRow == Row::Grid;
            FixGrid(list, 0);
        }
        m_dirty = true;
    }

    void Model::FocusColumnRow(int row)
    {
        homeRow = Row::Seats;
        column = row;
        if (row < int(seats.size()))
            FocusSeat(row);
        m_dirty = true;
    }

    void Model::FocusBar(int index)
    {
        if (!OwnsAnything() || index < 0 || index >= BarCount)
            return;
        homeRow = Row::Bar;
        barColumn = index;
        m_dirty = true;
    }

    void Model::HomeStep(int step, bool wrap)
    {
        // Where the focus is now, across the screen: the row it lands on takes its remembered place, else the one nearest
        // under this (docs/runtime/host/toybox_ux.md, "Navigation").
        auto centre = [](const std::vector<nav::Span>& spans, int index) {
            return index >= 0 && index < int(spans.size()) ? spans[size_t(index)].Centre() : 0.0f;
        };
        float x = homeRow == Row::Seats    ? centre(seatSpans, column)
                  : homeRow == Row::Banner ? centre(starterSpans, 0)
                  : homeRow == Row::Bar
                      ? centre(barSpans, barColumn)
                      : (list.cells.empty() ? 0.0f : centre(gridSpans, list.cells[list.cursor].column));
        constexpr int Rows = int(Row::Grid) + 1;
        int counts[Rows] = { int(seats.size() + ColumnRows().size()), ShowsStarter() ? 1 : 0,
            OwnsAnything() ? BarCount : 0, OwnsAnything() ? int(list.cells.size()) : 0 };
        int row = int(homeRow);
        for (int tries = 0; tries < Rows; tries++)
        {
            row += step;
            if (row < 0 || row >= Rows)
            {
                if (!wrap)
                    return;
                row = (row + Rows) % Rows;
            }
            if (counts[row] > 0)
                break;
        }
        if (row == int(homeRow) || counts[row] == 0)
            return;
        homeRow = Row(row);
        if (homeRow == Row::Seats)
            column = nav::Land(column, counts[0], seatSpans, x);
        else if (homeRow == Row::Bar)
            barColumn = nav::Land(barColumn, BarCount, barSpans, x);
        else if (homeRow == Row::Grid && !gridKnown)
        {
            // The first row's card nearest under the focus.
            int wanted = nav::Nearest(gridSpans, x);
            for (size_t i = 0; i < list.cells.size(); i++)
            {
                if (list.cells[i].row == list.cells.front().row && (wanted < 0 || list.cells[i].column <= wanted))
                    list.cursor = int(i);
            }
            gridKnown = true;
            FixGrid(list, 0);
        }
        m_dirty = true;
    }

    void Model::RunHome(Command command)
    {
        int columnCount = int(seats.size() + ColumnRows().size());
        if (!moving.empty())
        {
            // Move: the arrows carry the card through the grid, A puts it before the card there (last on any other
            // cell), B leaves it where it was.
            const Cell* cell = list.cells.empty() ? nullptr : &list.cells[size_t(list.cursor)];
            if (command == Command::Up || command == Command::Down || command == Command::Left ||
                command == Command::Right)
                MoveGrid(list, command);
            else if (command == Command::Accept)
                MoveCard(std::exchange(moving, {}),
                    cell != nullptr && cell->kind == Cell::Kind::Figure ? figures[cell->figure].path : std::string());
            else if (command == Command::Back)
                Refocus(std::exchange(moving, {}));
            m_dirty = true;
            return;
        }
        if (filtersOpen)
        {
            RunFilters(command);
            return;
        }
        if (command == Command::View)
        {
            if (OwnsAnything())
                OpenSearch();
            return;
        }
        if (command == Command::Start)
        {
            if (OwnsAnything())
                OpenFilters();
            return;
        }
        if (command == Command::NextRow || command == Command::PreviousRow)
        {
            if (OwnsAnything())
                HomeStep(command == Command::NextRow ? 1 : -1, true);
            else
                homeRow = homeRow == Row::Seats ? Row::Grid : Row::Seats;
            return;
        }
        if (homeRow == Row::Grid && OwnsAnything())
        {
            RunList(command, false);
            return;
        }
        if (homeRow == Row::Banner && OwnsAnything())
        {
            switch (command)
            {
            case Command::Up: HomeStep(-1, false); break;
            case Command::Down: HomeStep(1, false); break;
            case Command::PreviousSection:
            case Command::NextSection:
                FocusSeat(nav::SeatStep(seat, command == Command::NextSection ? 1 : -1, WritableSeats()));
                break;
            case Command::Left: FocusRail(); break;
            case Command::Accept: CreateStarter(); break;
            case Command::Back: Leave(); break;
            default: break;
            }
            m_dirty = true;
            return;
        }
        if (homeRow == Row::Bar && OwnsAnything())
        {
            RunBar(command);
            return;
        }
        if (homeRow != Row::Seats && !OwnsAnything())
        {
            // The empty state's three choices (list.cursor indexes them); up from the first goes to the seats.
            switch (command)
            {
            case Command::Up:
                if (list.cursor == 0)
                    homeRow = Row::Seats;
                list.cursor = std::max(list.cursor - 1, 0);
                return;
            case Command::Down: list.cursor = std::min(list.cursor + 1, EmptyChoices() - 1); return;
            case Command::Left: FocusRail(); return;
            case Command::Back: Leave(); return;
            case Command::Accept:
                if (list.cursor == 0)
                {
                    BuildAdd();
                    screen = Screen::Add;
                }
                else if (list.cursor == 1)
                {
                    OpenManage();
                    manage.section = 2;
                    manage.inPanel = true;
                }
                else
                    CreateStarter();
                return;
            default: return;
            }
        }
        // The top rows: the seats (one row or two, as drawn), then Add a figure and Manage (one above the other at the
        // first row's end). Down from the last seats row goes to the bar.
        int buttons = int(ColumnRows().size());
        bool onButtons = column >= int(seats.size());
        std::vector<std::vector<int>> rows = seatRows;
        if (rows.empty())
            rows = seat_rows::Rows(std::vector<bool>(seats.size(), true), false);
        const std::vector<bool> writable = WritableSeats();
        auto seatMove = [&](nav::Move move) { return seat_rows::Move(rows, seatSpans, column, move, writable); };
        switch (command)
        {
        case Command::Left:
        {
            int next = onButtons ? -1 : seatMove(nav::Move::Left);
            for (size_t i = 0; onButtons && i < rows.front().size(); i++)
                if (writable[size_t(rows.front()[i])])
                    next = rows.front()[i]; // the row's last seat
            if (next >= 0)
                FocusColumnRow(next);
            else
                FocusRail();
            break;
        }
        case Command::Right:
            if (!onButtons)
            {
                int next = seatMove(nav::Move::Right);
                FocusColumnRow(next < 0 ? int(seats.size()) : next);
            }
            break;
        case Command::PreviousSection:
        case Command::NextSection:
        {
            const int next = nav::SeatStep(
                std::min(column, int(seats.size()) - 1), command == Command::NextSection ? 1 : -1, writable);
            if (writable[size_t(next)])
                FocusColumnRow(next);
            break;
        }
        case Command::Up:
            if (onButtons && column > int(seats.size()))
                column--;
            else if (!onButtons && seatMove(nav::Move::Up) >= 0)
                FocusColumnRow(seatMove(nav::Move::Up));
            break;
        case Command::Down:
            if (onButtons && column < columnCount - 1 && buttons > 1)
                column++;
            else if (!onButtons && seatMove(nav::Move::Down) >= 0)
                FocusColumnRow(seatMove(nav::Move::Down));
            else if (OwnsAnything())
                HomeStep(1, false);
            else
            {
                homeRow = Row::Grid;
                list.cursor = 0;
            }
            break;
        case Command::Accept:
            if (column < int(seats.size()))
            {
                // A: choose for this seat, in the grid.
                if (OwnsAnything() && !gridKnown)
                    HomeStep(int(Row::Grid), false);
                homeRow = Row::Grid;
                if (!OwnsAnything())
                    list.cursor = 0;
            }
            else if (column == columnCount - 1)
                OpenManage();
            else
            {
                BuildAdd();
                screen = Screen::Add;
            }
            break;
        case Command::Options:
            // X: an empty seat's Add a figure, else the seat's options.
            if (column < int(seats.size()) && OpenSeat(column))
                AddForSeat(column);
            else if (column < int(seats.size()))
                SeatOptions(column);
            break;
        case Command::Delete:
            if (column < int(seats.size()))
                TakeOff(column);
            break;
        case Command::Back: Leave(); break;
        default: break;
        }
    }

    // The bar: the search field (A: the on-screen keyboard; a keyboard types into it from anywhere) and Sort and filter.
    void Model::RunBar(Command command)
    {
        barColumn = std::clamp(barColumn, 0, BarCount - 1);
        switch (command)
        {
        case Command::Left:
            if (barColumn == 0)
                FocusRail();
            barColumn = 0;
            break;
        case Command::Right: barColumn = BarCount - 1; break;
        case Command::Up: HomeStep(-1, false); break;
        case Command::Down: HomeStep(1, false); break;
        case Command::PreviousSection:
        case Command::NextSection:
            FocusSeat(nav::SeatStep(seat, command == Command::NextSection ? 1 : -1, WritableSeats()));
            break;
        case Command::Accept:
            if (barColumn == 0)
                OpenSearch();
            else
                OpenFilters();
            break;
        case Command::Delete:
            if (barColumn == 0 && !search.empty())
                ClearSearch();
            break;
        case Command::Back:
            if (!search.empty())
                ClearSearch();
            else
                Leave();
            break;
        default: break;
        }
        m_dirty = true;
    }

    void Model::RunList(Command command, bool wheelList)
    {
        Grid& grid = list;
        const Cell* cell = grid.cells.empty() ? nullptr : &grid.cells[grid.cursor];
        switch (command)
        {
        case Command::Up:
            // From the first row, up to the bar.
            if (!MoveGrid(grid, command) && !wheelList)
                HomeStep(-1, false);
            break;
        case Command::Left:
            // From the first column, into the rail.
            if (!MoveGrid(grid, command) && !wheelList)
                FocusRail();
            break;
        case Command::Down:
        case Command::Right: MoveGrid(grid, command); break;
        case Command::PreviousSection:
        case Command::NextSection:
            // LB / RB: the seat before or after, still in the grid (the wheel's list keeps its seat).
            if (wheelList)
                JumpSection(grid, command == Command::NextSection ? 1 : -1);
            else
                FocusSeat(nav::SeatStep(seat, command == Command::NextSection ? 1 : -1, WritableSeats()));
            break;
        case Command::Accept:
            if (cell == nullptr)
                break;
            if (cell->kind == Cell::Kind::Fold)
            {
                foreignOpen = !foreignOpen;
                BuildList();
                for (size_t i = 0; i < list.cells.size(); i++)
                {
                    if (list.cells[i].kind == Cell::Kind::Fold)
                        list.cursor = int(i);
                }
                FixGrid(list, 0);
                break;
            }
            if (cell->kind == Cell::Kind::Add)
            {
                BuildAdd(cell->element);
                addFromList = true;
                screen = Screen::Add;
                break;
            }
            if (grid.sections[cell->section].foreign)
            {
                Toast(GameName() + L(" cannot read ", " ne lit pas ") + FigureName(figures[cell->figure]));
                break;
            }
            if (PutOn(wheelList ? wheel.seat : seat, figures[cell->figure].path, wheelList) && wheelList)
                Close();
            break;
        case Command::Options:
            if (!wheelList && cell != nullptr && cell->kind == Cell::Kind::Figure)
                OpenFigure(cell->figure);
            break;
        case Command::Delete:
            // Delete on a figure that sits on a seat takes it off (the seat column's Delete does the same).
            if (!wheelList && cell != nullptr && cell->kind == Cell::Kind::Figure &&
                SeatOf(figures[cell->figure].path) >= 0)
            {
                std::string path = figures[cell->figure].path;
                TakeOff(SeatOf(path));
                Refocus(path);
            }
            break;
        case Command::Back:
            if (!search.empty() && !wheelList)
            {
                search.clear();
                BuildList();
            }
            else if (wheelList)
                Close();
            else
                Leave();
            break;
        default: break;
        }
    }

    void Model::FocusCell(int index, bool scroll)
    {
        if (index < 0 || index >= int(list.cells.size()))
            return;
        if (screen == Screen::Home)
            homeRow = Row::Grid;
        list.cursor = index;
        gridKnown = true;
        if (scroll)
            FixGrid(list, 0);
        m_dirty = true;
    }

    void Model::ActivateCell(int index)
    {
        FocusCell(index);
        Run(Command::Accept);
    }

    void Model::OptionsCell(int index)
    {
        FocusCell(index);
        Run(Command::Options);
    }

    bool Model::ScrollList(int rows)
    {
        if (!(screen == Screen::Add ? add : list).ScrollRows(rows))
            return false;
        m_dirty = true;
        return true;
    }

    void Model::Type(const std::string& utf8)
    {
        if (!dialogs.empty())
            return;
        if (screen == Screen::Name)
        {
            for (size_t i = 0; i < utf8.size();)
            {
                size_t length = 1;
                uint8_t lead = uint8_t(utf8[i]);
                length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                std::string character = utf8.substr(i, length);
                i += length;
                if (Utf8Length(name.text) >= name.limit)
                    break;
                name.text.insert(name.cursor, character);
                name.cursor += character.size();
            }
            m_dirty = true;
            return;
        }
        if (screen == Screen::Stats && utf8.size() == 1 && utf8[0] >= '0' && utf8[0] <= '9')
        {
            OpenNumber(utf8);
            return;
        }
        if (screen == Screen::Home && OwnsAnything() && !utf8.empty() && !(utf8 == " " && search.empty()))
        {
            filtersOpen = false;
            search += utf8;
            homeRow = Row::Grid;
            gridKnown = true;
            BuildList();
            list.cursor = 0;
            FixGrid(list, 0);
        }
    }

    void Model::Backspace()
    {
        if (screen == Screen::Name)
        {
            if (name.cursor == 0)
                return;
            size_t at = name.cursor - 1;
            while (at > 0 && (uint8_t(name.text[at]) & 0xC0) == 0x80)
                at--;
            name.text.erase(at, name.cursor - at);
            name.cursor = at;
            m_dirty = true;
            return;
        }
        if (screen == Screen::Home && !search.empty())
        {
            size_t at = search.size() - 1;
            while (at > 0 && (uint8_t(search[at]) & 0xC0) == 0x80)
                at--;
            search.erase(at);
            BuildList();
        }
    }

    // --- Filters and sort (the Sort and filter panel and the tags above the shelf) ---------------------------------------

    namespace
    {
        // The elements in the order the games' menus show them.
        constexpr Element MenuElements[] = { Element::Magic, Element::Earth, Element::Water, Element::Air,
            Element::Fire, Element::Life, Element::Undead, Element::Tech, Element::Light, Element::Dark };

        std::string ShortGame(const std::string& id)
        {
            const Game* found = Catalogue::Get().FindGame(id);
            std::string name = found != nullptr ? found->name : id;
            return name.rfind("Skylanders: ", 0) == 0 ? name.substr(12) : name;
        }
    }

    std::string Model::FilterRowLabel(int row) const
    {
        switch (row)
        {
        case SortRow: return L("Sort by", "Trier par");
        case ElementRow: return L("Element", "Élément");
        case WorksInRow: return L("Works in", "Fonctionne dans");
        case TypeRow: return L("Type", "Type");
        default: return L("Clear all", "Tout effacer");
        }
    }

    std::string Model::FilterValueLabel(int row) const
    {
        switch (row)
        {
        case SortRow: return SortLabel(sort, French());
        case ElementRow:
            return filterElement < 0 ? L("All elements", "Tous les éléments") : ElementLabel(Element(filterElement));
        case WorksInRow: return filterGame.empty() ? L("All games", "Tous les jeux") : ShortGame(filterGame);
        case TypeRow:
            return filterCategory < 0 ? L("All types", "Tous les types") : CategoryLabel(Category(filterCategory));
        default: return {};
        }
    }

    std::string Model::SortButtonLabel(Sort shown, int filters) const
    {
        std::string label = L("Sort: ", "Tri : ") + SortLabel(shown, French());
        return filters > 0 ? label + " (" + std::to_string(filters) + ")" : label;
    }

    void Model::CycleFilter(int row, int step)
    {
        // The values of a row, "All" first; the types are the ones the player has.
        std::vector<int> values;
        int current = 0;
        if (row == ElementRow)
        {
            values.push_back(-1);
            for (Element element : MenuElements)
                values.push_back(int(element));
            current = filterElement;
        }
        else if (row == WorksInRow)
        {
            values.push_back(-1);
            for (const Game& g : Catalogue::Get().Games())
                values.push_back(int(&g - Catalogue::Get().Games().data()));
            current = -1;
            for (size_t i = 0; i < Catalogue::Get().Games().size(); i++)
                if (Catalogue::Get().Games()[i].id == filterGame)
                    current = int(i);
        }
        else if (row == TypeRow)
        {
            values.push_back(-1);
            for (int category = 0; category < int(Category::Count); category++)
                if (category == filterCategory || std::any_of(figures.begin(), figures.end(), [&](const Figure& f) {
                        return f.toy != nullptr && int(f.toy->category) == category;
                    }))
                    values.push_back(category);
            current = filterCategory;
        }
        else if (row == SortRow)
        {
            for (int i = 0; i < int(Sort::Count); i++)
                values.push_back(i);
            current = int(sort);
        }
        else
            return;
        size_t at = size_t(std::find(values.begin(), values.end(), current) - values.begin());
        if (at == values.size())
            at = 0;
        int next = values[(at + (step < 0 ? values.size() - 1 : 1)) % values.size()];
        if (row == ElementRow)
            filterElement = next;
        else if (row == WorksInRow)
            filterGame = next < 0 ? std::string() : Catalogue::Get().Games()[size_t(next)].id;
        else if (row == TypeRow)
            filterCategory = next;
        else
        {
            sort = Sort(next);
            if (!SetSort("game", SortId(sort)))
                fprintf(stderr, "[toybox] the sort could not be saved\n");
        }
        BuildList();
        list.cursor = 0;
        FixGrid(list, 0);
        m_dirty = true;
    }

    bool Model::FiltersActive() const
    {
        return !search.empty() || filterElement >= 0 || !filterGame.empty() || filterCategory >= 0;
    }

    std::vector<Model::Tag> Model::Tags() const
    {
        std::vector<Tag> tags;
        if (filterElement >= 0)
            tags.push_back({ FilterValueLabel(ElementRow), ElementRow });
        if (!filterGame.empty())
            tags.push_back({ FilterRowLabel(WorksInRow) + " " + FilterValueLabel(WorksInRow), WorksInRow });
        if (filterCategory >= 0)
            tags.push_back({ FilterValueLabel(TypeRow), TypeRow });
        return tags;
    }

    void Model::RemoveTag(int index)
    {
        std::vector<Tag> tags = Tags();
        if (index < 0 || index >= int(tags.size()))
            return;
        switch (tags[size_t(index)].row)
        {
        case ElementRow: filterElement = -1; break;
        case WorksInRow: filterGame.clear(); break;
        case TypeRow: filterCategory = -1; break;
        default: break;
        }
        BuildList();
        list.cursor = 0;
        FixGrid(list, 0);
        m_dirty = true;
    }

    void Model::ClearFilters()
    {
        bool changed = FiltersActive();
        search.clear();
        filterElement = -1;
        filterGame.clear();
        filterCategory = -1;
        filtersOpen = false;
        filterRow = SortRow;
        if (changed && screen == Screen::Home)
        {
            BuildList();
            list.cursor = 0;
            FixGrid(list, 0);
        }
        m_dirty = true;
    }

    void Model::ClearSearch()
    {
        search.clear();
        BuildList();
        list.cursor = 0;
        FixGrid(list, 0);
        m_dirty = true;
    }

    void Model::OpenFilters()
    {
        filtersOpen = true;
        m_dirty = true;
    }

    void Model::CloseFilters()
    {
        filtersOpen = false;
        m_dirty = true;
    }

    void Model::RunFilters(Command command)
    {
        switch (command)
        {
        case Command::Up: filterRow = (filterRow + FilterRows) % (FilterRows + 1); break;
        case Command::Down: filterRow = (filterRow + 1) % (FilterRows + 1); break;
        case Command::Left: CycleFilter(filterRow, -1); break;
        case Command::Right: CycleFilter(filterRow, 1); break;
        case Command::Accept:
            if (filterRow == FilterRows)
            {
                ClearFilters();
                filtersOpen = true; // stays open: the player sees it empty
                filterRow = FilterRows; // on Clear all: a second press changes nothing
            }
            else
                CycleFilter(filterRow, 1);
            break;
        case Command::View:
            CloseFilters();
            OpenSearch();
            break;
        case Command::Back:
        case Command::Start: CloseFilters(); break;
        default: break;
        }
        m_dirty = true;
    }

    // --- Search (Y): our keyboard, or a physical one typing straight into the grid ---------------------------------------

    void Model::OpenSearch()
    {
        NameEntry entry;
        entry.purpose = NameEntry::Purpose::Search;
        entry.title = L("SEARCH", "RECHERCHE");
        entry.text = search;
        entry.done = [this](bool keep, const std::string& text) {
            if (keep)
                search = text;
            screen = Screen::Home; // the focus stays where Y or A was pressed
            BuildList();
            list.cursor = 0;
            gridKnown = true;
            FixGrid(list, 0);
        };
        OpenName(entry);
    }

    // --- Figure page -----------------------------------------------------------------------------------------------------

    namespace
    {
        // The sheet's lines (sheet.h): the main actions or More's.
        std::vector<Action> ActionsFor(const Model& model, const Figure& f)
        {
            const sheet::Facts facts{ !model.realPortal, f.lock.Busy(), KeepsProgress(f), model.WheelPossible(f),
                f.toy != nullptr && f.toy->category == Category::CreationCrystal, f.IsSwapTop() || f.IsSwapBottom() };
            return model.figureMore ? sheet::More(facts) : sheet::Main(facts);
        }

        // Put on the portal's lines: the places that take it, the one it is on.
        std::vector<sheet::Place> PlacesFor(const Model& model, const Figure& f)
        {
            std::vector<bool> takes;
            for (int i = 0; i < int(model.seats.size()); i++)
                takes.push_back(model.Refuses(i, f.path) == puton::Refusal::None);
            return sheet::Places(takes, model.SeatOf(f.path));
        }
    }

    void Model::OpenFigure(int index)
    {
        if (index < 0 || index >= int(figures.size()))
            return;
        figure = index;
        figureAction = 0;
        figureMore = figureSeats = false;
        trapPick.reset();
        screen = Screen::Figure;
        m_dirty = true;
    }

    std::vector<std::string> Model::FigureActions() const
    {
        std::vector<std::string> lines;
        if (figure < 0 || figure >= int(figures.size()))
            return lines;
        const Figure& f = figures[figure];
        if (figureSeats)
        {
            for (const sheet::Place& place : PlacesFor(*this, f))
            {
                const Figure* on = place.seat >= 0 ? SeatFigure(place.seat) : nullptr;
                lines.push_back(place.seat < 0 ? std::string(L("Take it off", "La retirer"))
                                : place.here   ? SeatLabel(place.seat) + "\t" + L("on it now", "posée ici")
                                : on != nullptr && on->path != f.path
                                    ? SeatLabel(place.seat) + "\t" + L("replaces ", "remplace ") + FigureName(*on)
                                    : SeatLabel(place.seat));
            }
            return lines;
        }
        std::string busy =
            f.lock.Busy() ? std::string(L("in use by ", "utilisée par ")) + LockOwner(f.lock) : std::string();
        for (Action a : ActionsFor(*this, f))
        {
            switch (a)
            {
            case Action::PutOn:
            {
                const int on = SeatOf(f.path);
                lines.push_back(std::string(L("Put on the portal", "Poser sur le portail")) + "\t" +
                                (on >= 0 ? L("on ", "en ") + SeatLabel(on) : L("choose a place", "choisir une place")));
                break;
            }
            case Action::Unlock:
                lines.push_back(std::string(L("It is not in use any more", "Elle n'est plus utilisée")) + "\t" + busy);
                break;
            case Action::Edit:
            {
                const bool crystal = f.toy != nullptr && f.toy->category == Category::CreationCrystal;
                lines.push_back(
                    std::string(L("Edit", "Modifier")) + "\t" +
                    (!busy.empty()         ? busy
                        : crystal          ? L("name, level, gold, upgrades; class and parts in Advanced",
                                                 "nom, niveau, or, améliorations ; classe et pièces dans Avancé")
                        : KeepsProgress(f) ? L("level, gold, hat, upgrades", "niveau, or, chapeau, améliorations")
                        : collection::EditsVehicle(f)
                            ? L("name, gearbits, shield, weapon", "nom, gearbits, bouclier, arme")
                        : figures::IsVehicleType(f.type)
                            ? L("the name in the lists; drive it once in the game to edit it",
                                  "le nom dans les listes ; conduisez-le une fois dans le jeu pour le modifier")
                        : !TrapVillainsOf(f).empty() ? L("name, villain", "nom, méchant")
                        : CapturedRows(f) > 0        ? L("name, captured villains", "nom, méchants capturés")
                                                     : L("the name in the lists", "le nom dans les listes")));
                break;
            }
            case Action::SwapHalves:
                lines.push_back(
                    std::string(L("Swap halves", "Changer les moitiés")) + "\t" +
                    (!busy.empty()            ? busy
                        : SeatOf(f.path) >= 0 ? L("take it off the seat first", "retirez-la d'abord de sa place")
                                              : L("mix the top and the bottom", "mélanger le haut et le bas")));
                break;
            case Action::Favourite:
                lines.push_back(f.favourite ? std::string(L("Favourite", "Favori")) + "\t" +
                                                  L("on: shown first", "oui : en premier")
                                            : std::string(L("Add to favourites", "Ajouter aux favoris")));
                break;
            case Action::More:
                lines.push_back(std::string(L("More…", "Plus…")) + "\t" + L("other actions", "autres actions"));
                break;
            case Action::Details:
                lines.push_back(figureDetails ? L("Hide the details", "Masquer les détails") : L("Details", "Détails"));
                break;
            case Action::Wheel:
                lines.push_back(collection::OnWheel(game, f.file)
                                    ? std::string(L("On the wheel", "Sur la roue")) + "\t" +
                                          L("on: A takes it off", "oui : A la retire")
                                    : std::string(L("Add to the wheel…", "Ajouter à la roue…")) + "\t" +
                                          L("choose its place", "choisir sa place"));
                break;
            case Action::Rename:
                lines.push_back(std::string(L("Rename", "Renommer")) + "\t" +
                                (busy.empty() ? L("the name in the lists", "le nom dans les listes") : busy));
                break;
            case Action::Move:
                lines.push_back(std::string(L("Move", "Déplacer")) + "\t" +
                                L("its place on the shelf (Custom sort)", "sa place dans la liste (tri Perso)"));
                break;
            case Action::Duplicate: lines.push_back(L("Duplicate", "Dupliquer")); break;
            case Action::BackUp: lines.push_back(L("Back up now", "Sauvegarder maintenant")); break;
            case Action::Restore:
                lines.push_back(std::string(L("Restore a backup…", "Restaurer une sauvegarde…")) + "\t" + busy);
                break;
            case Action::Reset:
                lines.push_back(std::string(L("Reset to new", "Remettre à neuf")) + "\t" +
                                (busy.empty() ? L("hold A", "maintenir A") : busy));
                break;
            case Action::Delete:
                lines.push_back(std::string(L("Delete", "Supprimer")) + "\t" +
                                (busy.empty() ? L("to the trash", "à la corbeille") : busy));
                break;
            }
        }
        return lines;
    }

    void Model::FocusAction(int index)
    {
        figureAction = std::max(index, 0);
        m_dirty = true;
    }

    std::vector<const collection::Villain*> Model::TrapVillainsOf(const Figure& f) const
    {
        // Trap Team's table in Trap Team; in a later game that reads traps, the catalogue's table (the one game with one).
        const Catalogue& catalogue = Catalogue::Get();
        if (const collection::Game* running = catalogue.FindGame(game);
            running != nullptr && !running->villains.empty())
            return TrapVillains(running, f);
        if (!catalogue.Accepts(game, f.type))
            return {};
        for (const collection::Game& g : catalogue.Games())
            if (!g.villains.empty())
                return TrapVillains(&g, f);
        return {};
    }

    std::string Model::VillainPicture(const collection::Villain& villain, bool captured) const
    {
        if (std::string path = collection::VillainPicturePath(game, villain, captured); !path.empty())
            return path;
        for (const collection::Game& g : Catalogue::Get().Games())
            if (!g.villains.empty())
                if (std::string path = collection::VillainPicturePath(g.id, villain, captured); !path.empty())
                    return path;
        return {};
    }

    uint8_t Model::TrapPick() const
    {
        const bool shown = figure >= 0 && figure < int(figures.size());
        return trapPick.value_or(shown ? uint8_t(figures[figure].stats.villain) : 0);
    }

    void Model::PickTrapVillain(uint8_t id)
    {
        trapPick = id;
        if (id != figures[figure].stats.villain)
            AcceptVillain();
        m_dirty = true;
    }

    // Puts the chosen villain in; none empties the trap.
    void Model::AcceptVillain()
    {
        const Figure& f = figures[figure];
        figures::TrapStats held;
        FigureData tag;
        bool evolved = LoadFigure(f.path, tag) && figures::ReadTrapStats(tag, held) == figures::AreaState::Valid &&
                       KeptEvolved(held, TrapPick());
        PutVillain(TrapPick(), evolved);
    }

    // The trap's villain written (collection::SetTrapVillain). On the emulated portal the trap is lifted and put back
    // around the write, so that the game reads the new villain (it keeps what it read when the trap arrived). A real
    // portal's trap cannot be: the player takes it off first, as Arkeyan Launcher's Edit asks.
    void Model::PutVillain(uint8_t id, bool evolved, bool asked)
    {
        std::string path = figures[figure].path;
        for (const SeatState& s : seats)
        {
            if (s.physical && s.physicalKnown && s.physicalType == figures[figure].type)
            {
                trapPick.reset();
                Toast(L("Take the trap off the portal first", "Retirez d'abord le piège du portail"), 5);
                return;
            }
        }
        if (id == 0 && !asked && HoldsHiddenVillains(path))
        {
            Ask({ L("Empty the trap", "Vider le piège"),
                FigureName(figures[figure]) +
                    L(" also holds villains not shown here. They will go too.",
                        " contient aussi des méchants non affichés ici. Ils partiront aussi."),
                { L("Hold A to empty", "Maintenez A pour vider"), L("Cancel", "Annuler") }, 0, true,
                [this, path](int c) {
                    trapPick.reset();
                    if (c == 0 && figure >= 0 && FindFigure(path) == figure)
                        PutVillain(0, false, true);
                } });
            return;
        }
        std::string villainName;
        for (const collection::Villain* villain : TrapVillainsOf(figures[figure]))
            if (VillainId(*villain) == id)
                villainName = villain->name;
        int s = SeatOf(path);
        int slot = s >= 0 ? seats[s].slot : -1;
        if (slot >= 0)
            PortalRemoveFigure(slot);
        std::string error;
        bool done = SetTrapVillain(path, id, evolved, &error);
        if (slot >= 0)
            PortalPlaceFigureAt(path, slot);
        fprintf(stderr, "[toybox] trap %s: villain %u%s%s\n", figures[figure].file.c_str(), unsigned(id),
            evolved ? " evolved" : "", done ? (slot >= 0 ? ", lifted and put back" : "") : " not written");
        trapPick.reset();
        Reload();
        figure = stats.figure = FindFigure(path);
        if (figure < 0)
            screen = Screen::Home; // emptied, it is an untouched starter again: the shelf does not list those
        BuildList();
        Toast(!done     ? L("Could not save: ", "Échec de l'enregistrement : ") + error
              : id == 0 ? L("The trap is empty", "Le piège est vide")
              : evolved ? villainName + L(" is in the trap, evolved", " est dans le piège, évolué")
                        : villainName + L(" is in the trap", " est dans le piège"));
    }

    // A racing trophy's villain captured, or set free (collection::SetTrophyVillains). On the emulated portal the trophy is
    // lifted and put back around the write, so that the game reads it again; a real portal's trophy is taken off first.
    void Model::PutCaptured(int bit)
    {
        const Figure& f = figures[figure];
        std::string path = f.path;
        for (const SeatState& s : seats)
        {
            if (s.physical && s.physicalKnown && s.physicalType == f.type)
            {
                Toast(L("Take the trophy off the portal first", "Retirez d'abord le trophée du portail"), 5);
                return;
            }
        }
        const Toy* villain = Catalogue::Get().Find(f.toy->racingVillains[size_t(bit)]);
        std::string villainName = villain != nullptr ? villain->name : std::string();
        const uint8_t captured = uint8_t(figures::TrophyVillains(f.stats) ^ (1u << bit));
        const bool on = (captured >> bit & 1) != 0;
        int s = SeatOf(path);
        int slot = s >= 0 ? seats[s].slot : -1;
        if (slot >= 0)
            PortalRemoveFigure(slot);
        std::string error;
        bool done = SetTrophyVillains(path, captured, &error);
        if (slot >= 0)
            PortalPlaceFigureAt(path, slot);
        fprintf(stderr, "[toybox] trophy %s: villains %X%s\n", f.file.c_str(), unsigned(captured),
            done ? (slot >= 0 ? ", lifted and put back" : "") : " not written");
        Reload();
        figure = stats.figure = FindFigure(path);
        BuildList();
        Toast(!done ? L("Could not save: ", "Échec de l'enregistrement : ") + error
              : on  ? villainName + L(" is captured", " est capturé")
                    : villainName + L(" is free", " est libre"));
    }

    void Model::RunFigure(Command command)
    {
        int count = int(FigureActions().size());
        switch (command)
        {
        case Command::Up: figureAction = (figureAction + count - 1) % count; break;
        case Command::Down: figureAction = (figureAction + 1) % count; break;
        case Command::Accept: DoFigureAction(figureAction); break;
        case Command::PreviousSection:
        case Command::NextSection:
        {
            // The previous / next figure of the list, each once.
            std::vector<int> order;
            for (const Cell& cell : list.cells)
            {
                if (cell.kind == Cell::Kind::Figure &&
                    std::find(order.begin(), order.end(), cell.figure) == order.end())
                    order.push_back(cell.figure);
            }
            auto at = std::find(order.begin(), order.end(), figure);
            if (order.empty())
                break;
            int index = at == order.end() ? 0 : int(at - order.begin());
            index = (index + (command == Command::NextSection ? 1 : int(order.size()) - 1)) % int(order.size());
            figure = order[index];
            trapPick.reset();
            figureAction = std::min(figureAction, int(FigureActions().size()) - 1);
            break;
        }
        case Command::Back:
            if (figureMore || figureSeats)
            {
                // Out of More or the places: back on its line.
                const Action line = figureMore ? Action::More : Action::PutOn;
                figureMore = figureSeats = false;
                std::vector<Action> main = ActionsFor(*this, figures[figure]);
                figureAction = int(std::find(main.begin(), main.end(), line) - main.begin());
                break;
            }
            screen = Screen::Home;
            Refocus(figures[figure].path);
            break;
        default: break;
        }
    }

    void Model::DoFigureAction(int index)
    {
        Figure f = figures[figure];
        std::string path = f.path;
        if (figureSeats)
        {
            std::vector<sheet::Place> places = PlacesFor(*this, f);
            if (index < 0 || index >= int(places.size()))
                return;
            const sheet::Place place = places[size_t(index)];
            if (place.here)
            {
                RunFigure(Command::Back);
                return;
            }
            if (place.seat < 0)
                TakeOff(SeatOf(path));
            else if (PutOn(place.seat, path))
                seat = place.seat;
            else
                return; // PutOn said why
            figureSeats = false;
            screen = Screen::Home;
            Refocus(path);
            return;
        }
        std::vector<Action> actions = ActionsFor(*this, f);
        if (index < 0 || index >= int(actions.size()))
            return;
        Action action = actions[index];
        bool writes = action == Action::Edit || action == Action::SwapHalves || action == Action::Rename ||
                      action == Action::Restore || action == Action::Reset || action == Action::Delete;
        if (writes && netplay::Online())
        {
            Toast(L(
                "Figure editing is unavailable during an online session", "La modification est indisponible en ligne"));
            return;
        }
        if (writes && CardBusy(f))
        {
            for (const Figure* half : CardFor(f).Halves())
            {
                if (half->lock.Busy())
                {
                    Toast(std::string(L("In use by ", "Utilisée par ")) + LockOwner(half->lock));
                    return;
                }
            }
        }
        std::vector<std::string> halves;
        switch (action)
        {
        case Action::More:
            figureMore = true;
            figureAction = 0;
            break;
        case Action::Details: figureDetails = !figureDetails; break;
        case Action::PutOn:
        {
            figureSeats = true;
            std::vector<sheet::Place> places = PlacesFor(*this, f);
            auto here = std::find_if(places.begin(), places.end(), [](const sheet::Place& p) { return p.here; });
            figureAction = here == places.end() ? 0 : int(here - places.begin());
            break;
        }
        case Action::Unlock:
            Ask({ L("It is not in use any more", "Elle n'est plus utilisée"),
                std::string(L("Only if ", "Seulement si ")) + LockOwner(f.lock) + L(" has quit.", " est fermé."),
                { L("Free it", "La libérer"), L("Cancel", "Annuler") }, 1, false, [this, path](int c) {
                    if (c != 0)
                        return;
                    BreakLock(path);
                    Reload();
                    BuildList();
                    figure = FindFigure(path);
                    Toast(L("Free again", "Libérée"));
                } });
            break;
        case Action::Edit:
            if (f.toy != nullptr && f.toy->category == Category::CreationCrystal)
                OpenCreation(figure);
            else
                OpenStats(figure);
            break;
        case Action::SwapHalves: OpenSwapFor(f); break;
        case Action::Favourite:
            SetFavourite(path, !f.favourite);
            Reload();
            figure = FindFigure(path);
            BuildList();
            break;
        case Action::Rename: OpenRename(figure, Screen::Figure); break;
        case Action::Move:
            if (sort != Sort::Custom)
            {
                sort = Sort::Custom;
                if (!SetSort("game", SortId(sort)))
                    fprintf(stderr, "[toybox] the sort could not be saved\n");
            }
            figureMore = false;
            moving = path;
            screen = Screen::Home;
            homeRow = Row::Grid;
            BuildList();
            Refocus(path);
            Toast(L("Arrows: carry it  ·  A: put it here  ·  B: cancel",
                "Flèches : la déplacer  ·  A : la poser ici  ·  B : annuler"));
            break;
        case Action::Wheel:
            if (!collection::OnWheel(game, f.file))
            {
                pinPlace = 0;
                pinPage = 0;
                screen = Screen::Pin;
            }
            else if (collection::SetOnWheel(game, f.file, false))
                Toast(FigureName(f) + L(" is off the wheel", " n'est plus sur la roue"));
            break;
        case Action::Duplicate:
        {
            std::string error;
            std::string copy = collection::Duplicate(path, &error);
            if (copy.empty())
            {
                Toast(L("Could not duplicate: ", "Copie impossible : ") + error);
                break;
            }
            Reload();
            BuildList();
            figure = FindFigure(copy);
            Toast(L("Copy made: ", "Copie faite : ") + FileName(copy));
            break;
        }
        case Action::BackUp:
            Toast(
                Backup(path).empty() ? L("Could not back up", "Sauvegarde impossible") : L("Backed up", "Sauvegardée"));
            PruneBackups(path);
            break;
        case Action::Restore:
            backups = Backups(path);
            backup = 0;
            if (backups.empty())
                Toast(L("No backup yet", "Pas encore de sauvegarde"));
            else
                screen = Screen::Backups;
            break;
        case Action::Reset:
            Ask({ L("Reset to new", "Remettre à neuf"),
                FigureName(f) +
                    (f.toy != nullptr && f.toy->category == Category::CreationCrystal
                            ? L(" loses its creation, name, level, gold and upgrades: you create it again in the game.",
                                  " perd sa création, son nom, son niveau, son or et ses améliorations : vous la "
                                  "recréez dans le jeu.")
                            : L(" loses its level, gold and upgrades.",
                                  " perd son niveau, son or et ses améliorations.")),
                { L("Hold A to reset", "Maintenez A pour remettre à neuf"), L("Cancel", "Annuler") }, 0, true,
                [this, path](int c) {
                    if (c != 0)
                        return;
                    int s = SeatOf(path);
                    int slot = s >= 0 ? seats[s].slot : -1;
                    if (slot >= 0)
                        PortalRemoveFigure(slot);
                    std::string error;
                    bool done = ResetToNew(path, &error);
                    if (slot >= 0)
                        PortalPlaceFigureAt(path, slot);
                    Reload();
                    figure = FindFigure(path);
                    BuildList();
                    Toast(done ? L("Figure reset to new", "Figurine remise à neuf")
                               : L("Could not reset: ", "Remise à neuf impossible : ") + error);
                } });
            break;
        case Action::Delete:
            for (const Figure* half : CardFor(f).Halves())
                halves.push_back(half->path);
            Ask({ L("Delete", "Supprimer"),
                FigureName(f) + (halves.size() > 1 ? L(" goes to the trash, both halves.",
                                                         " part à la corbeille, les deux moitiés.")
                                                   : L(" goes to the trash.", " part à la corbeille.")),
                { L("Hold A to delete", "Maintenez A pour supprimer"), L("Cancel", "Annuler") }, 0, true,
                [this, path, halves](int c) {
                    if (c != 0)
                        return;
                    int s = SeatOf(path);
                    if (s >= 0)
                    {
                        RemoveFromPortal(s);
                        seats[s].path.clear();
                    }
                    // A swapper is one card: both halves go to the trash.
                    std::string error;
                    bool done = true;
                    for (const std::string& half : halves)
                        done = collection::Delete(half, "deleted", &error) && done;
                    Reload();
                    BuildList();
                    screen = Screen::Home;
                    figure = -1;
                    Toast(done ? L("Moved to the trash", "Mise à la corbeille")
                               : L("Could not delete: ", "Suppression impossible : ") + error);
                } });
            break;
        }
    }

    // --- Pin to the wheel, backups ----------------------------------------------------------------------------------------

    // Swap halves (docs/runtime/host/toybox_ux.md, "Swappers"), the same rules as Arkeyan Launcher's: nothing is written
    // before Confirm (collection::ApplySwap).
    void Model::OpenSwap(
        const std::string& top, const std::string& bottom, SwapHalf topPick, SwapHalf bottomPick, bool fromAdd)
    {
        swap = { top, bottom, { std::move(topPick), std::move(bottomPick) }, 0, false, 0, fromAdd };
        // A half on its own opens with its matching half picked.
        for (int side = 0; side < 2; side++)
            if (swap.pick[side].path.empty() && swap.pick[side].type == 0)
                swap.pick[side] = SwapDefault(side, MatchingHalf(SwapFigure(swap.pick[1 - side]).type));
        swap.row = top.empty() ? 0 : 1; // a swapper's page was "Change the bottom": its row first
        screen = Screen::Swap;
        m_dirty = true;
    }

    Figure Model::SwapFigure(const SwapHalf& half) const
    {
        if (int index = FindFigure(half.path); index >= 0)
            return figures[size_t(index)];
        Figure made;
        made.type = half.type;
        made.variant = half.variant;
        made.toy = Catalogue::Get().Find(half.type);
        made.variantInfo = Catalogue::Get().Describe(made.toy, half.variant);
        return made;
    }

    bool Model::SwapChanged(int side) const
    {
        return swap.pick[side].path.empty() || swap.pick[side].path != (side == 0 ? swap.top : swap.bottom);
    }

    std::string Model::SwapRefusal(const Figure& half) const
    {
        const Card card = CardFor(half);
        bool seated = false;
        for (const Figure* f : card.Halves())
            seated = seated || SeatOf(f->path) >= 0;
        switch (swaphalves::Check(card.Busy(), seated, UntouchedStarter(half)))
        {
        case swaphalves::Refusal::InUse:
            for (const Figure* f : card.Halves())
                if (f->lock.Busy())
                    return std::string(L("In use by ", "Utilisée par ")) + LockOwner(f->lock);
            return {};
        case swaphalves::Refusal::OnSeat: return L("On a seat", "Sur une place");
        case swaphalves::Refusal::Starter: return L("Untouched starter", "Figurine de départ intacte");
        case swaphalves::Refusal::None: break;
        }
        return {};
    }

    // From the Figure page: the half it opened on, else a copy of the player's on its own and free, else a new one. From
    // Add: a new one.
    SwapHalf Model::SwapDefault(int side, uint16_t type) const
    {
        if (!swap.fromAdd)
        {
            if (int origin = FindFigure(side == 0 ? swap.top : swap.bottom);
                origin >= 0 && figures[size_t(origin)].type == type)
                return { figures[size_t(origin)].path };
            for (const Figure& half : figures)
                if (half.type == type && !CardFor(half).Swapper() && SwapRefusal(half).empty())
                    return { half.path };
        }
        return { {}, type, 0 };
    }

    std::vector<SwapChoice> Model::SwapChoices(int side) const
    {
        std::vector<SwapChoice> choices;
        const uint16_t type = SwapFigure(swap.pick[side]).type;
        const Toy* toy = Catalogue::Get().Find(type);
        if (toy == nullptr)
            return choices;
        for (const Figure& half : figures)
            if (half.type == type)
                choices.push_back({ { half.path }, SwapRefusal(half) });
        // A new one: the standard version, then each one this game tells apart (Add a figure's versions; a same-tag edition
        // is the standard toy).
        choices.push_back({ { {}, type, 0 }, {} });
        for (const Variant* v : Catalogue::Get().VersionsFor(game, *toy))
            if (!v->sameTag)
                choices.push_back({ { {}, type, v->id }, {} });
        return choices;
    }

    bool Model::SwapRefused() const
    {
        for (int side = 0; side < 2; side++)
            if (int index = FindFigure(swap.pick[side].path);
                index >= 0 && SwapChanged(side) && !SwapRefusal(figures[size_t(index)]).empty())
                return true;
        return false;
    }

    // A swapper a half is taken from without getting one back keeps its other half on its own: said before Confirm.
    std::string Model::SwapWarning() const
    {
        const bool both = SwapChanged(0) && SwapChanged(1);
        std::string warning;
        for (int side = 0; side < 2; side++)
        {
            const int index = FindFigure(swap.pick[side].path);
            if (index < 0 || !SwapChanged(side))
                continue;
            const Figure& taken = figures[size_t(index)];
            const Card card = CardFor(taken);
            const Figure* other = !card.Swapper() ? nullptr : card.first == &taken ? card.second : card.first;
            const std::string& kept = side == 0 ? swap.bottom : swap.top;
            if (other != nullptr && (both ? other->path != swap.pick[1 - side].path : kept.empty()))
                warning += (warning.empty() ? "" : "\n") + FigureName(taken) +
                           L(" keeps its other half on its own.", " garde son autre moitié, seule.");
        }
        return warning;
    }

    void Model::SpinSwap(int side, int step)
    {
        swap.pick[side] = SwapDefault(side, swaphalves::Spin(side, SwapFigure(swap.pick[side]).type, step));
        swap.row = side;
        swap.choosing = false;
        m_dirty = true;
    }

    void Model::OriginalBottom()
    {
        const uint16_t top = SwapFigure(swap.pick[0]).type;
        if (!swaphalves::OffersOriginalBottom(top, SwapFigure(swap.pick[1]).type))
            return;
        swap.pick[1] = SwapDefault(1, MatchingHalf(top));
        swap.row = 1;
        swap.choosing = false;
        m_dirty = true;
    }

    void Model::PickSwap(int side, int choice)
    {
        const std::vector<SwapChoice> choices = SwapChoices(side);
        if (choice < 0 || choice >= int(choices.size()))
            return;
        swap.row = side;
        swap.choice = choice;
        if (!choices[size_t(choice)].refusal.empty())
        {
            Toast(choices[size_t(choice)].refusal, 3);
            return;
        }
        swap.pick[side] = choices[size_t(choice)].half;
        swap.choosing = false;
        m_dirty = true;
    }

    void Model::RunSwap(Command command)
    {
        if (swap.choosing)
        {
            const int count = int(SwapChoices(swap.row).size());
            switch (command)
            {
            case Command::Up: swap.choice = (swap.choice + count - 1) % std::max(count, 1); break;
            case Command::Down: swap.choice = (swap.choice + 1) % std::max(count, 1); break;
            case Command::Accept: PickSwap(swap.row, swap.choice); break;
            case Command::Back:
            case Command::Left: swap.choosing = false; break;
            default: break;
            }
            m_dirty = true;
            return;
        }
        switch (command)
        {
        case Command::Up: swap.row = std::max(0, swap.row - 1); break;
        case Command::Down: swap.row = std::min(2, swap.row + 1); break;
        case Command::Left:
        case Command::Right:
            if (swap.row < 2)
                SpinSwap(swap.row, command == Command::Right ? 1 : -1);
            break;
        case Command::Accept:
            if (swap.row == 2)
            {
                ConfirmSwap();
                break;
            }
            {
                // The exact choices, on the one picked now.
                const std::vector<SwapChoice> choices = SwapChoices(swap.row);
                const SwapHalf& pick = swap.pick[swap.row];
                swap.choice = 0;
                for (size_t i = 0; i < choices.size(); i++)
                    if (choices[i].half.path == pick.path &&
                        (!pick.path.empty() || choices[i].half.variant == pick.variant))
                        swap.choice = int(i);
                swap.choosing = !choices.empty();
            }
            break;
        case Command::Start: ConfirmSwap(); break;
        case Command::Options: OriginalBottom(); break;
        case Command::Back:
            if (swap.fromAdd)
                screen = Screen::Add;
            else
            {
                screen = Screen::Figure;
                BuildList();
            }
            break;
        default: break;
        }
        m_dirty = true;
    }

    void Model::ConfirmSwap()
    {
        if (!SwapChanged(0) && !SwapChanged(1))
            return;
        if (SwapRefused())
        {
            Toast(L("A half picked can't be taken", "Une moitié choisie ne peut pas être prise"), 3);
            return;
        }
        if (netplay::Online())
        {
            Toast(L(
                "Figure editing is unavailable during an online session", "La modification est indisponible en ligne"));
            return;
        }
        const bool made = SwapChanged(0) && SwapChanged(1);
        std::string error;
        const std::string top = ApplySwap(swap.top, swap.bottom, swap.pick[0], swap.pick[1], &error);
        if (top.empty())
        {
            Toast(L("Could not change: ", "Changement impossible : ") + error, 4);
            return;
        }
        Reload();
        const int index = FindFigure(top);
        if (swap.fromAdd && index >= 0)
        {
            NameCreated(top, FigureName(figures[size_t(index)]), 0);
            return;
        }
        BuildList();
        figure = index;
        screen = index >= 0 ? Screen::Figure : Screen::Home;
        if (index >= 0)
            Toast(made ? FigureName(figures[size_t(index)]) + L(" is in My Skylanders", " est dans Mes Skylanders")
                       : L("Halves changed", "Moitiés changées"),
                4);
    }

    void Model::RunPin(Command command)
    {
        switch (command)
        {
        case Command::Left:
        case Command::Up: pinPlace = (pinPlace + WheelPlaces - 1) % WheelPlaces; break;
        case Command::Right:
        case Command::Down: pinPlace = (pinPlace + 1) % WheelPlaces; break;
        case Command::PreviousSection: pinPage = (pinPage + collection::WheelPages - 1) % collection::WheelPages; break;
        case Command::NextSection: pinPage = (pinPage + 1) % collection::WheelPages; break;
        case Command::Accept:
        {
            int playerSeat = PlayerSeat(seats[seat]) ? seat : 0;
            std::vector<WheelPlace> places = GetWheel(game, seats[playerSeat].seat.id, pinPage);
            std::string file = figures[figure].file;
            for (WheelPlace& place : places)
            {
                if (place.file == file)
                    place = {};
            }
            places[pinPlace] = { file, true };
            SetWheel(game, seats[playerSeat].seat.id, places, pinPage);
            char text[128];
            snprintf(text, sizeof(text),
                L("Pinned to place %d, page %d of %s's wheel", "Épinglée à la place %d, page %d de la roue du %s"),
                pinPlace + 1, pinPage + 1, SeatLabel(playerSeat).c_str());
            Toast(text);
            screen = Screen::Figure;
            break;
        }
        case Command::Back: screen = Screen::Figure; break;
        default: break;
        }
    }

    void Model::RunBackups(Command command)
    {
        int count = int(backups.size());
        switch (command)
        {
        case Command::Up: backup = std::max(backup - 1, 0); break;
        case Command::Down: backup = std::min(backup + 1, count - 1); break;
        case Command::Accept:
        {
            std::string path = figures[figure].path, chosen = backups[backup];
            Ask({ L("Restore a backup", "Restaurer une sauvegarde"), L("Put this copy back?", "Remettre cette copie ?"),
                { L("Restore", "Restaurer"), L("Cancel", "Annuler") }, 0, false, [this, path, chosen](int c) {
                    if (c != 0)
                        return;
                    int s = SeatOf(path);
                    int slot = s >= 0 ? seats[s].slot : -1;
                    if (slot >= 0)
                        PortalRemoveFigure(slot);
                    std::string error;
                    bool done = Restore(path, chosen, &error);
                    if (slot >= 0)
                        PortalPlaceFigureAt(path, slot);
                    Reload();
                    figure = FindFigure(path);
                    BuildList();
                    screen = figure >= 0 ? Screen::Figure : Screen::Home;
                    Toast(done ? L("Backup restored", "Sauvegarde restaurée")
                               : L("Could not restore: ", "Restauration impossible : ") + error);
                } });
            break;
        }
        case Command::Back: screen = manage.inPanel && manage.section == 1 ? Screen::Manage : Screen::Figure; break;
        default: break;
        }
    }

    // --- Edit stats (the old sheet) ---------------------------------------------------------------------------------------

    void Model::OpenStats(int index)
    {
        stats = {};
        stats.figure = figure = index;
        if (!LoadFigure(figures[index].path, stats.tag))
        {
            Toast(L("Cannot read the figure's file", "Fichier de la figurine illisible"));
            return;
        }
        figures::ReadStats(stats.tag, stats.stats);
        const Figure& f = figures[index];
        if (const Card card = CardFor(f); card.Swapper() && card.first == &f)
        {
            FigureData bottomTag;
            if (LoadFigure(card.second->path, bottomTag))
            {
                stats.bottom = FindFigure(card.second->path);
                figures::ReadStats(bottomTag, stats.bottomStats);
            }
        }
        if ((KeepsProgress(f) || collection::EditsVehicle(f)) && f.toy != nullptr)
            stats.table = collection::Upgrades(*f.toy, game, UpgradeLanguage(), f.variant);
        if (stats.bottom >= 0 && figures[stats.bottom].toy != nullptr)
            stats.bottomTable = collection::Upgrades(
                *figures[stats.bottom].toy, game, UpgradeLanguage(), figures[stats.bottom].variant);
        trapPick.reset();
        screen = Screen::Stats;
    }

    std::vector<stats_rows::Item> Model::StatsRows() const
    {
        if (stats.figure < 0 || stats.figure >= int(figures.size()))
            return stats_rows::Rows({});
        const Figure& f = figures[stats.figure];
        stats_rows::Shape shape;
        shape.progress = KeepsProgress(f);
        shape.heroic = figures::HasHeroicChallenges(game);
        shape.gearbits = collection::EditsVehicle(f);
        shape.trap = !TrapVillainsOf(f).empty();
        shape.captured = int(CapturedRows(f));
        // Group by group, as the launcher lists them.
        auto order = [](const collection::UpgradeTable& table) {
            std::vector<int> indexes;
            for (collection::UpgradePath path : collection::UpgradeGroups(table))
                for (size_t i = 0; i < table.upgrades.size(); i++)
                    if (table.upgrades[i].path == path)
                        indexes.push_back(int(i));
            return indexes;
        };
        shape.gauges = stats.table.vehicle && shape.gearbits;
        shape.mods = shape.gauges && stats.table.mods.size() == 12;
        if (!shape.gauges)
            shape.upgrades = order(stats.table);
        if (stats.bottom >= 0)
            shape.bottomUpgrades = order(stats.bottomTable);
        return stats_rows::Rows(shape);
    }

    std::vector<std::string> Model::PlayerNames(const std::string& base) const
    {
        const int own = OpenerSeat();
        std::vector<std::string> names;
        for (int player : own >= 0 ? std::vector<int>{ seats[size_t(own)].seat.player } : std::vector<int>{ 1, 2 })
        {
            const std::string number = std::to_string(player);
            names.push_back(French() ? base + " du Joueur " + number : "Player " + number + "'s " + base);
        }
        return names;
    }

    // Edit → the name in the lists (collection::SetLabel: the collection's, not the toy's).
    void Model::OpenRename(int index, Screen back)
    {
        const Figure& f = figures[index];
        NameEntry entry;
        entry.purpose = NameEntry::Purpose::Rename;
        entry.title = L("NAME IN THE LISTS", "NOM DANS LES LISTES");
        entry.text = f.label;
        std::string base = f.toy != nullptr ? Catalogue::Get().Describe(f.toy, f.variant).name : FigureName(f);
        entry.suggestions = { base, base + " 2" };
        for (const std::string& suggestion : PlayerNames(base))
            entry.suggestions.push_back(suggestion);
        std::string nickname = figures::NicknameUtf8(f.stats);
        if (!nickname.empty())
            entry.suggestions.insert(entry.suggestions.begin() + 1, nickname);
        const std::string path = f.path, bottomPath = stats.bottom >= 0 ? figures[stats.bottom].path : std::string();
        entry.done = [this, path, bottomPath, back](bool keep, const std::string& text) {
            screen = back;
            if (!keep)
                return;
            SetLabel(path, text);
            Reload();
            figure = stats.figure = FindFigure(path);
            stats.bottom = bottomPath.empty() ? -1 : FindFigure(bottomPath);
            BuildList();
            Toast(L("Renamed", "Renommée"));
        };
        OpenName(entry);
    }

    // Edit → Swap halves: #494's carousel. A card on a seat is taken off first: the portal never holds a pair that is no
    // longer one.
    void Model::OpenSwapFor(const Figure& f)
    {
        const Card card = CardFor(f);
        for (const Figure* half : card.Halves())
            if (SeatOf(half->path) >= 0)
            {
                Toast(L("Take it off the seat first", "Retirez-la d'abord de sa place"));
                return;
            }
        const Figure* top = card.first->IsSwapTop() ? card.first : nullptr;
        const Figure* bottom = card.Swapper() ? card.second : card.first->IsSwapBottom() ? card.first : nullptr;
        OpenSwap(top != nullptr ? top->path : std::string(), bottom != nullptr ? bottom->path : std::string(),
            { top != nullptr ? top->path : std::string() }, { bottom != nullptr ? bottom->path : std::string() },
            false);
    }

    // --- The creation editor (Imaginators' crystals) -------------------------------------------------------------------

    void Model::OpenCreation(int index)
    {
        creation = {};
        creation.figure = index;
        const Figure& f = figures[index];
        FigureData tag;
        if (!LoadFigure(f.path, tag))
        {
            Toast(L("Cannot read the figure's file", "Fichier de la figurine illisible"));
            return;
        }
        figures::ReadCrystalStats(tag, creation.crystal);
        creation.type = f.type;
        creation.virtualCrystal = !figures::HasFactorySignature(tag);
        creation.made = creation.crystal.hasRecipe;
        creation.advanced = !creation.made;
        if (!creation.made)
            figures::DefaultCreation(creation.crystal); // written only on Save
        screen = Screen::Creation;
        m_dirty = true;
    }

    void Model::FocusCreationRow(int row)
    {
        if (creation.row == row && row >= 0)
            RunCreation(Command::Accept);
        else
            creation.row = row;
        m_dirty = true;
    }

    void Model::RunCreation(Command command)
    {
        using creation_rows::Row;
        const std::vector<creation_rows::Item> rows = creation.Rows();
        const int count = int(rows.size());
        creation.row = std::clamp(creation.row, 0, count - 1);
        const creation_rows::Item item = rows[size_t(creation.row)];
        figures::CrystalStats& c = creation.crystal;
        const Toy* crystalToy = Catalogue::Get().Find(creation.type);
        const collection::Element element = crystalToy != nullptr ? crystalToy->element : collection::Element::Fire;
        auto toggleMastered = [&c, element](int kind) {
            const int chosen = collection::CrystalAttack(c, kind, element);
            collection::SetCrystalMastered(
                c, kind, chosen, (c.upgrades >> collection::CrystalMasteredBit(c.battleClass, kind, chosen) & 1) == 0);
        };
        int step = command == Command::Left || command == Command::PreviousSection ? -1
                   : command == Command::Right || command == Command::NextSection  ? 1
                                                                                   : 0;
        int by = command == Command::PreviousSection || command == Command::NextSection ? 10 : 1;
        switch (command)
        {
        case Command::Up: creation.row = (creation.row + count - 1) % count; return;
        case Command::Down: creation.row = (creation.row + 1) % count; return;
        case Command::Back:
            SaveCreation(false);
            screen = Screen::Figure;
            return;
        case Command::Accept:
            switch (item.row)
            {
            case Row::Name:
            {
                NameEntry entry;
                entry.purpose = NameEntry::Purpose::Nickname;
                entry.title = L("THE CREATION'S NAME", "NOM DE LA CRÉATION");
                entry.text = c.name;
                entry.limit = 31;
                entry.done = [this](bool keep, const std::string& text) {
                    screen = Screen::Creation;
                    if (!keep)
                        return;
                    // The game writes names in capitals, 8-bit.
                    std::string upper;
                    for (char ch : text)
                        upper += char(std::toupper(static_cast<unsigned char>(ch)));
                    creation.crystal.name = upper;
                    creation.dirty = true;
                };
                OpenName(entry);
                return;
            }
            case Row::Cancel:
                creation.dirty = false;
                screen = Screen::Figure;
                Toast(L("Changes dropped", "Changements annulés"));
                return;
            case Row::Save:
                if (!creation.dirty && creation.made)
                    Toast(L("Nothing to save", "Aucun changement à enregistrer"));
                SaveCreation(true);
                return;
            case Row::Tab:
                creation.advanced = !creation.advanced;
                creation.scroll = 0;
                return;
            case Row::AllUpgrades: c.upgrades = figures::CrystalUpgradeMask; break;
            case Row::NoUpgrades: c.upgrades &= 1u << 10; break; // the specialist unlock stays (SetCrystalMastered)
            case Row::Upgrade: c.upgrades ^= uint16_t(1u << item.index); break;
            case Row::Mastered: toggleMastered(item.index); break;
            default: return;
            }
            creation.dirty = true;
            m_dirty = true;
            return;
        default: break;
        }
        if (step == 0)
            return;
        switch (item.row)
        {
        case Row::Tab:
            creation.advanced = !creation.advanced;
            creation.scroll = 0;
            return;
        case Row::Upgrade: c.upgrades ^= uint16_t(1u << item.index); break;
        case Row::Mastered: toggleMastered(item.index); break;
        case Row::Attack:
        {
            const int attacks = std::min(figures::CrystalUpgradeGroups[size_t(item.index)].count, 4);
            collection::SetCrystalAttack(
                c, item.index, element, (collection::CrystalAttack(c, item.index, element) + step + attacks) % attacks);
            break;
        }
        case Row::Class: figures::SetCrystalClass(c, (c.battleClass - 1 + 10 + step) % 10 + 1); break;
        case Row::Element:
            if (!creation.virtualCrystal)
            {
                Toast(L("A real crystal keeps its element", "Un vrai cristal garde son élément"));
                return;
            }
            creation.type =
                uint16_t(figures::FirstCrystalType + (creation.type - figures::FirstCrystalType + 10 + step) % 10);
            break;
        case Row::Level:
        {
            int level = std::clamp(figures::CrystalLevel(c.experience) + step * by, 1, figures::MaxCrystalLevel);
            c.experience = figures::CrystalLevelExperience(level);
            break;
        }
        case Row::Experience:
            c.experience = uint32_t(std::clamp<int64_t>(
                int64_t(c.experience) + int64_t(step) * by * 1000, 0, int64_t(figures::MaxCrystalExperience)));
            break;
        case Row::Gold: c.gold = uint16_t(std::clamp(int(c.gold) + step * by * 100, 0, int(figures::MaxGold))); break;
        case Row::Param:
        {
            const int i = item.index;
            const figures::CrystalParam& p = figures::CrystalParams()[size_t(i)];
            const figures::CrystalParamRange r = figures::CrystalParamValues(size_t(i), c.battleClass);
            const int none = int((1u << p.bits) - 1), span = r.count + (r.none ? 1 : 0);
            int at = r.none && c.creation[size_t(i)] == none
                         ? r.count
                         : std::clamp(int(c.creation[size_t(i)]) - r.first, 0, r.count - 1);
            at = ((at + step * by) % span + span) % span;
            c.creation[size_t(i)] = uint16_t(at == r.count ? none : r.first + at);
            if (i == figures::CrystalParamIndex("Class"))
            {
                int chosen = std::clamp(int(c.creation[size_t(i)]), 1, 10);
                c.creation[size_t(i)] = uint16_t(c.battleClass); // SetCrystalClass reads the old class first
                figures::SetCrystalClass(c, chosen);
            }
            break;
        }
        default: return;
        }
        creation.dirty = true;
        m_dirty = true;
    }

    void Model::SaveCreation(bool asked)
    {
        // A blank crystal's first creation is written on Save only, never by leaving.
        if (creation.figure < 0 || !(creation.dirty || (asked && !creation.made)))
            return;
        std::string path = figures[creation.figure].path;
        int s = SeatOf(path);
        int slot = s >= 0 ? seats[s].slot : -1;
        if (slot >= 0)
            PortalRemoveFigure(slot);
        std::string error;
        bool saved = true;
        if (creation.virtualCrystal && creation.type != figures[creation.figure].type)
        {
            // A crystal made here changes element: the same file, a new tag of the other type with this creation.
            // The new element's first shape (the catalogue's), the old one's belonging to the old element.
            const Toy* toy = Catalogue::Get().Find(creation.type);
            uint16_t shape = toy != nullptr && !toy->variants.empty() ? toy->variants.front().id : 0;
            FigureData made = figures::CreateCrystal(creation.type, shape, creation.crystal);
            saved = collection::ReplaceDump(path, made, &error);
        }
        else
            saved = collection::WriteCrystal(path, creation.crystal, &error);
        if (slot >= 0)
            PortalPlaceFigureAt(path, slot);
        creation.dirty = false;
        creation.made = creation.made || saved;
        Toast(saved ? L("Saved", "Enregistrée") : L("Could not save: ", "Échec de l'enregistrement : ") + error);
        Reload();
        creation.figure = FindFigure(path);
        figure = creation.figure;
        BuildList();
    }

    void Model::FocusStatsRow(int row)
    {
        if (stats.row == row && row >= 0)
            RunStats(Command::Accept);
        else
            stats.row = row;
        m_dirty = true;
    }

    // --- Upgrades: the toy's upgrades by name (collection::Upgrades), one list per group ---------------------------------

    std::string Model::UpgradeLanguage() const
    {
        // The running game's texts in its own language (the disc's; English or the disc's first when it has not that one).
        std::string_view language = TextLanguage();
        return language.empty() ? std::string(French() ? "fr" : "en") : std::string(language);
    }

    void Model::SaveStats()
    {
        if (!stats.Changed() || stats.figure < 0)
            return;
        std::string path = figures[stats.figure].path;
        std::string bottomPath = stats.bottom >= 0 ? figures[stats.bottom].path : std::string();
        // A figure on the portal is lifted and put back so that the title reads the new values (it keeps what it read
        // when the figure arrived and writes it back later). A swapper's two halves come back together.
        int s = SeatOf(path);
        std::vector<PortalFigureChange> back;
        if (s >= 0 && stats.dirty && seats[s].path == path && seats[s].slot >= 0)
            back.push_back({ seats[s].slot, path });
        if (s >= 0 && stats.bottomDirty && !bottomPath.empty() && seats[s].path2 == bottomPath && seats[s].slot2 >= 0)
            back.push_back({ seats[s].slot2, bottomPath });
        for (const PortalFigureChange& change : back)
            PortalRemoveFigure(change.slot);
        std::string error;
        bool saved = !stats.dirty || WriteStats(path, stats.stats, &error);
        if (saved && stats.bottomDirty && !bottomPath.empty())
            saved = WriteStats(bottomPath, stats.bottomStats, &error);
        if (back.size() == 1)
            PortalPlaceFigureAt(back[0].path, back[0].slot);
        else if (back.size() == 2)
            PortalReplaceFigures(back);
        stats.dirty = stats.bottomDirty = false;
        Toast(saved ? L("Saved", "Enregistrée") : L("Could not save: ", "Échec de l'enregistrement : ") + error);
        Reload();
        stats.figure = FindFigure(path);
        stats.bottom = bottomPath.empty() ? -1 : FindFigure(bottomPath);
        figure = stats.figure;
        BuildList();
    }

    std::vector<uint16_t> Model::Hats() const
    {
        std::vector<uint16_t> hats;
        if (gameInfo == nullptr || gameInfo->hats.empty())
            return hats;
        hats.push_back(0);
        for (const auto& [number, hatName] : gameInfo->hats)
            if (number != 0)
                hats.push_back(number);
        return hats;
    }

    std::string Model::HatName(uint16_t hat) const
    {
        if (hat == 0)
            return L("No hat", "Aucun chapeau");
        if (gameInfo != nullptr)
            if (auto found = gameInfo->hats.find(hat); found != gameInfo->hats.end())
                return found->second;
        return (French() ? "Chapeau " : "Hat ") + std::to_string(hat);
    }

    int64_t Model::StatNumber(stats_rows::Row row) const
    {
        using stats_rows::Row;
        const figures::FigureStats& s = stats.stats;
        const int cap = LevelCap();
        switch (row)
        {
        case Row::Level: return figures::LevelForExperience(figures::ExperienceFor(s, cap), cap);
        case Row::Experience: return figures::ExperienceFor(s, cap);
        case Row::Gold: return s.gold;
        case Row::HeroPoints: return s.heroPoints;
        case Row::Heroic: return stats_rows::HeroicCount(s.heroicChallenges);
        case Row::Gearbits: return figures::Gearbits(s);
        default: return 0;
        }
    }

    void Model::SetStatNumber(stats_rows::Row row, int64_t value)
    {
        using stats_rows::Row;
        figures::FigureStats& s = stats.stats;
        // Experience as the running game counts it: Spyro's Adventure changes only its own part (up to level 10), so a
        // figure Giants took to level 15 keeps those levels (docs/runtime/host/figures.md, "Data rules").
        const int cap = LevelCap();
        const int64_t before = StatNumber(row);
        auto clamp = [value](int64_t low, int64_t high) { return std::clamp<int64_t>(value, low, high); };
        switch (row)
        {
        case Row::Level: figures::SetExperienceFor(s, cap, figures::LevelExperience[clamp(1, cap) - 1]); break;
        case Row::Experience:
            figures::SetExperienceFor(s, cap, uint32_t(clamp(0, figures::LevelExperience[cap - 1])));
            break;
        case Row::Gold: s.gold = uint16_t(clamp(0, figures::MaxGold)); break;
        case Row::HeroPoints: s.heroPoints = uint16_t(clamp(0, 0xFFFF)); break;
        case Row::Heroic: s.heroicChallenges = stats_rows::HeroicBits(int(clamp(0, 32))); break;
        case Row::Gearbits: figures::SetGearbits(s, uint32_t(clamp(0, figures::MaxGearbits))); break;
        default: return;
        }
        stats.dirty = stats.dirty || StatNumber(row) != before;
    }

    // A on a number, or a digit typed on it: the on-screen keyboard on its digits, the number in it.
    void Model::OpenNumber(const std::string& typed)
    {
        using stats_rows::Row;
        const std::vector<stats_rows::Item> rows = StatsRows();
        if (stats.row < 0 || stats.row >= int(rows.size()) || !stats_rows::Typed(rows[size_t(stats.row)].row))
            return;
        const Row row = rows[size_t(stats.row)].row;
        NameEntry entry;
        entry.purpose = NameEntry::Purpose::Number;
        entry.title = row == Row::Level        ? L("LEVEL", "NIVEAU")
                      : row == Row::Experience ? L("EXPERIENCE", "EXPÉRIENCE")
                      : row == Row::Gold       ? L("GOLD", "OR")
                      : row == Row::HeroPoints ? L("HERO POINTS", "POINTS DE HÉROS")
                      : row == Row::Gearbits   ? L("GEARBITS", "GEARBITS")
                                               : L("HEROIC CHALLENGES", "DÉFIS HÉROÏQUES");
        entry.text = typed.empty() ? std::to_string(StatNumber(row)) : typed;
        entry.limit = 7;
        entry.done = [this, row](bool keep, const std::string& text) {
            screen = Screen::Stats;
            std::string digits;
            for (char c : text)
                if (c >= '0' && c <= '9')
                    digits += c;
            if (keep && !digits.empty())
                SetStatNumber(row, std::stoll(digits));
        };
        OpenName(entry);
        name.symbols = true; // its first row is the digits
        name.shift = false;
    }

    void Model::RunStats(Command command)
    {
        using stats_rows::Row;
        const std::vector<stats_rows::Item> rows = StatsRows();
        const int count = int(rows.size());
        stats.row = std::clamp(stats.row, 0, count - 1);
        const stats_rows::Item item = rows[size_t(stats.row)];
        figures::FigureStats& s = stats.stats;
        int step = command == Command::Left || command == Command::PreviousSection ? -1
                   : command == Command::Right || command == Command::NextSection  ? 1
                                                                                   : 0;
        bool big = command == Command::PreviousSection || command == Command::NextSection;
        switch (command)
        {
        case Command::Up: stats.row = (stats.row + count - 1) % count; return;
        case Command::Down: stats.row = (stats.row + 1) % count; return;
        case Command::Back:
            SaveStats();
            screen = Screen::Figure;
            return;
        case Command::Accept:
            switch (item.row)
            {
            case Row::Label: OpenRename(stats.figure, Screen::Stats); return;
            case Row::Nickname:
            {
                NameEntry entry;
                entry.purpose = NameEntry::Purpose::Nickname;
                entry.title = L("NICKNAME IN THE GAME", "SURNOM DANS LE JEU");
                entry.text = figures::NicknameUtf8(s);
                entry.limit = 15;
                const Figure& f = figures[stats.figure];
                entry.suggestions = { f.toy != nullptr ? f.toy->name : FigureName(f) };
                if (!f.label.empty())
                    entry.suggestions.push_back(f.label);
                entry.done = [this](bool keep, const std::string& text) {
                    screen = Screen::Stats;
                    if (!keep)
                        return;
                    figures::SetNicknameUtf8(stats.stats, text);
                    stats.dirty = true;
                };
                OpenName(entry);
                return;
            }
            case Row::Hat: OpenPick(StatsState::Picking::Hat); return;
            case Row::Villain: OpenPick(StatsState::Picking::Villain); return;
            case Row::Evolved:
            {
                const Figure& f = figures[stats.figure];
                if (f.stats.villain == 0)
                    Toast(L("Choose a villain first", "Choisissez d'abord un méchant"));
                else
                    PutVillain(uint8_t(f.stats.villain), !f.stats.villainEvolved);
                return;
            }
            case Row::Captured: PutCaptured(item.index); return;
            case Row::AllUpgrades:
            case Row::NoUpgrades:
            {
                const bool bottom = item.index == 1;
                const collection::UpgradeTable& table = bottom ? stats.bottomTable : stats.table;
                figures::FigureStats& target = bottom ? stats.bottomStats : stats.stats;
                const uint16_t before = collection::EditorBits(table, target);
                const uint16_t bits = item.row == Row::AllUpgrades ? collection::AllUpgrades(table, before)
                                                                   : collection::NoUpgrades(table, before);
                collection::StoreEditorBits(table, bits, target);
                if (bits != before)
                    (bottom ? stats.bottomDirty : stats.dirty) = true;
                return;
            }
            case Row::Upgrade:
            case Row::BottomUpgrade:
            {
                const bool bottom = item.row == Row::BottomUpgrade;
                const collection::UpgradeTable& table = bottom ? stats.bottomTable : stats.table;
                figures::FigureStats& target = bottom ? stats.bottomStats : stats.stats;
                const uint16_t before = collection::EditorBits(table, target);
                const uint16_t bits = collection::ToggleUpgrade(table, before, table.upgrades[size_t(item.index)]);
                collection::StoreEditorBits(table, bits, target); // the Wow Pow and the other path go to the extra area
                if (bits != before)
                    (bottom ? stats.bottomDirty : stats.dirty) = true;
                return;
            }
            case Row::ModFitted:
            case Row::Gauge: return; // Left / right
            case Row::ModUnlocked:
            {
                const int kind = item.index / 4, mod = item.index % 4;
                const uint8_t owned = figures::VehicleModsOwned(s, kind);
                if (mod == figures::VehicleModFitted(s, kind))
                    Toast(L("The fitted mod stays unlocked", "Le mod équipé reste débloqué"));
                else
                {
                    figures::SetVehicleModsOwned(s, kind, uint8_t(owned ^ 1u << mod));
                    stats.dirty = true;
                }
                return;
            }
            case Row::Cancel:
                stats.dirty = stats.bottomDirty = false;
                screen = Screen::Figure;
                Toast(L("Changes dropped", "Changements annulés"));
                return;
            case Row::Save:
                if (!stats.Changed())
                    Toast(L("Nothing to save", "Aucun changement à enregistrer"));
                SaveStats();
                return;
            default: OpenNumber(); return;
            }
        default: break;
        }
        if (step == 0)
            return;
        // Held, the repeats come quicker than a player presses: the steps grow (stats_rows::Faster).
        const uint64_t now = SDL_GetTicksNS();
        stats.repeats = stats.stepped == step && now - stats.steppedAt < 250'000'000 ? stats.repeats + 1 : 0;
        stats.steppedAt = now;
        stats.stepped = step;
        const int faster = stats_rows::Faster(stats.repeats);
        switch (item.row)
        {
        case Row::Hat:
        {
            std::vector<uint16_t> hats = Hats();
            if (!hats.empty())
            {
                // The game's hats by name, in its order (0: none), given as the game gives one (figures.md, "Hats").
                auto at = std::find(hats.begin(), hats.end(), figures::HatFor(s, game));
                int index = at == hats.end() ? 0 : int(at - hats.begin());
                figures::SetHatFor(s, game, hats[std::clamp(index + step * (big ? 10 : 1), 0, int(hats.size()) - 1)]);
            }
            else // Spyro's Adventure: its own hat by number, in the first area
                s.ssaHat = uint16_t(std::clamp(int(s.ssaHat) + step * (big ? 10 : 1), 0, 0xFF));
            stats.dirty = true;
            break;
        }
        case Row::Level: SetStatNumber(Row::Level, StatNumber(Row::Level) + step); break;
        case Row::Experience:
        case Row::Gold:
        case Row::Gearbits: SetStatNumber(item.row, StatNumber(item.row) + step * (big ? 1000 : 100) * faster); break;
        case Row::HeroPoints:
            SetStatNumber(Row::HeroPoints, StatNumber(Row::HeroPoints) + step * (big ? 10 : 1) * faster);
            break;
        case Row::Heroic: SetStatNumber(Row::Heroic, StatNumber(Row::Heroic) + step * (big ? 8 : 1)); break;
        case Row::Villain: trapPick = StepVillain(TrapVillainsOf(figures[stats.figure]), TrapPick(), step); break;
        case Row::Evolved:
        case Row::Captured:
        case Row::ModUnlocked: RunStats(Command::Accept); break;
        case Row::Gauge:
        {
            const uint16_t bits = collection::EditorBits(stats.table, s);
            const int level = std::popcount(unsigned(bits >> (item.index * figures::VehicleUpgradeSteps) & 0x1F));
            collection::StoreEditorBits(stats.table,
                collection::VehicleLevelBits(
                    bits, item.index, std::clamp(level + step, 0, figures::VehicleUpgradeSteps)),
                s);
            stats.dirty = true;
            break;
        }
        case Row::ModFitted:
        {
            // The fitted mod is unlocked too: the game puts mod 0 back otherwise.
            const int mod = (figures::VehicleModFitted(s, item.index) + step + 4) % 4;
            figures::SetVehicleModFitted(s, item.index, mod);
            figures::SetVehicleModsOwned(s, item.index, uint8_t(figures::VehicleModsOwned(s, item.index) | 1u << mod));
            stats.dirty = true;
            break;
        }
        default: break;
        }
    }

    // --- Edit → Hat or Villain: the choices in a grid -------------------------------------------------------------------

    std::vector<Model::PickItem> Model::PickItems() const
    {
        std::vector<PickItem> items;
        if (stats.figure < 0 || stats.figure >= int(figures.size()))
            return items;
        if (stats.picking == StatsState::Picking::Hat)
            for (uint16_t hat : Hats())
                items.push_back({ hat, HatName(hat), collection::HatIconPath(hat) });
        else if (const std::vector<const collection::Villain*> villains = TrapVillainsOf(figures[stats.figure]);
            !villains.empty())
        {
            items.push_back({ 0, L("None", "Aucun"), {} });
            for (const collection::Villain* villain : villains)
                items.push_back({ VillainId(*villain), villain->name, VillainPicture(*villain) });
        }
        return items;
    }

    // Giants and later: the game's hats; a trap: none, then its element's villains. Spyro's Adventure's hats have no
    // names: its row only steps.
    void Model::OpenPick(StatsState::Picking picking)
    {
        stats.picking = picking;
        const std::vector<PickItem> items = PickItems();
        if (items.empty())
            return;
        const uint16_t current = picking == StatsState::Picking::Hat ? figures::HatFor(stats.stats, game) : TrapPick();
        auto at =
            std::find_if(items.begin(), items.end(), [current](const PickItem& item) { return item.id == current; });
        stats.pick = at == items.end() ? 0 : int(at - items.begin());
        stats.pickTop = std::max(0, stats.pick / PickColumns - 1);
        screen = Screen::Pick;
        m_dirty = true;
    }

    void Model::RunPick(Command command)
    {
        const std::vector<PickItem> items = PickItems();
        const int count = int(items.size());
        int& at = stats.pick;
        if (count == 0)
        {
            screen = Screen::Stats;
            return;
        }
        switch (command)
        {
        case Command::Left: at = std::max(at - 1, 0); break;
        case Command::Right: at = std::min(at + 1, count - 1); break;
        case Command::Up: at = at >= PickColumns ? at - PickColumns : at; break;
        case Command::Down: at = std::min(at + PickColumns, count - 1); break;
        case Command::Accept:
        {
            const uint16_t id = items[size_t(at)].id;
            screen = Screen::Stats;
            if (stats.picking == StatsState::Picking::Villain)
            {
                // Put in at once, as the sheet's strip does (the trap is written: PutVillain).
                trapPick = uint8_t(id);
                if (id != figures[stats.figure].stats.villain)
                    AcceptVillain();
            }
            else if (figures::HatFor(stats.stats, game) != id)
            {
                figures::SetHatFor(stats.stats, game, id);
                stats.dirty = true;
            }
            break;
        }
        case Command::Back: screen = Screen::Stats; break;
        default: break;
        }
        m_dirty = true;
    }

    void Model::FocusPick(int index)
    {
        if (stats.pick == index)
            RunPick(Command::Accept);
        else
            stats.pick = index;
        m_dirty = true;
    }

    // --- Add a figure --------------------------------------------------------------------------------------------------

    int Model::OwnedCount(uint16_t type, uint16_t variant, const std::string& edition) const
    {
        int count = 0;
        for (const Figure& f : figures)
            count += f.type == type && f.variant == variant && f.edition == edition ? 1 : 0;
        return count;
    }

    std::string Model::AddName(const Toy& toy)
    {
        std::string name = toy.name;
        if (toy.category == Category::SwapTop && name.size() > 6 && name.compare(name.size() - 6, 6, " (top)") == 0)
            name.erase(name.size() - 6);
        return name;
    }

    void Model::AddForSeat(int index)
    {
        if (index < 0 || index >= int(seats.size()) || !OpenSeat(index))
            return;
        FocusColumnRow(index);
        BuildAdd(Element::Count, index, true);
        screen = Screen::Add;
    }

    void Model::BuildAdd(Element element, int forSeat, bool fits)
    {
        addSeat = forSeat;
        addFromList = false;
        addFits = fits && forSeat >= 0 && forSeat < int(seats.size());
        std::vector<AddGroup> groups = AddGroups(game, addFits ? &seats[forSeat].seat : nullptr);
        // A seat none of the game's toys fit (a catalogue gap): every toy, rather than an empty list.
        if (addFits && std::all_of(groups.begin(), groups.end(), [](const AddGroup& g) { return g.toys.empty(); }))
        {
            addFits = false;
            groups = AddGroups(game, nullptr);
        }
        Grid grid = AddGrid(groups, AddColumns, addFits, addToys);
        int jump = -1;
        for (const ListSection& section : grid.sections)
        {
            bool wanted = element == Element::Count ? false
                          : element == Element::None
                              ? section.kind == Section::Kind::Category &&
                                    std::find(seats[seat].seat.accepts.begin(), seats[seat].seat.accepts.end(),
                                        Category(section.value)) != seats[seat].seat.accepts.end()
                              : section.kind == Section::Kind::Element && Element(section.value) == element;
            if (wanted)
            {
                jump = int(std::find_if(grid.cells.begin(), grid.cells.end(), [&](const Cell& cell) {
                    return cell.row == section.firstRow;
                }) - grid.cells.begin());
                break;
            }
        }
        grid.rowHeight = 72;
        grid.headerHeight = 40;
        grid.visibleHeight = 520;
        add = std::move(grid);
        add.cursor = std::max(jump, 0);
        FixGrid(add, 0);
        addVersions = false;
        addVersion = 0;
        BuildVersions();
        m_dirty = true;
    }

    void Model::BuildVersions()
    {
        versions.clear();
        if (add.cells.empty() || add.cells[add.cursor].kind != Cell::Kind::Figure)
            return;
        const Toy* toy = addToys[add.cells[add.cursor].figure];
        // The plain toy is one row, named as the toy is: made under the id it is sold with when the catalogue has one (its
        // "base" entry, which is never a second row of its own). Then only the versions this game tells apart: the others
        // play as the plain toy in it.
        uint16_t sold = StandardVariant(*toy);
        Version plain{ toy->type, sold, AddName(*toy), {}, toy->edition, 0, {} };
        plain.owned = OwnedCount(toy->type, 0, {}) + (sold != 0 ? OwnedCount(toy->type, sold, {}) : 0);
        plain.game = VersionGame(*toy, sold);
        versions.push_back(plain);
        for (const Variant* v : Catalogue::Get().VersionsFor(game, *toy))
        {
            Version version{ toy->type, uint16_t(v->sameTag ? sold : v->id), v->name,
                v->sameTag ? v->name : std::string(), v->kind, 0, {} };
            version.owned = OwnedCount(version.type, version.variant, version.edition);
            version.game = VersionGame(*toy, version.variant);
            versions.push_back(version);
        }
    }

    void Model::FocusAddCell(int index)
    {
        if (index < 0 || index >= int(add.cells.size()))
            return;
        if (add.cells[index].kind == Cell::Kind::Fold)
        {
            BuildAdd(Element::Count, addSeat, false);
            return;
        }
        if (add.cursor == index && !addVersions)
        {
            addVersions = true;
            addVersion = 0;
        }
        else
        {
            add.cursor = index;
            addVersions = false;
            BuildVersions();
        }
        FixGrid(add, 0);
        m_dirty = true;
    }

    void Model::HoverAddCell(int index)
    {
        if (index < 0 || index >= int(add.cells.size()) || (index == add.cursor && !addVersions))
            return;
        add.cursor = index;
        addVersions = false;
        BuildVersions();
        m_dirty = true;
    }

    void Model::FocusVersion(int index)
    {
        if (index < 0 || index >= int(versions.size()))
            return;
        if (addVersions && addVersion == index)
            CreateFrom(versions[index]);
        else
        {
            addVersions = true;
            addVersion = index;
        }
        m_dirty = true;
    }

    void Model::RunAdd(Command command)
    {
        if (addVersions)
        {
            int count = int(versions.size());
            switch (command)
            {
            case Command::Up: addVersion = (addVersion + count - 1) % count; break;
            case Command::Down: addVersion = (addVersion + 1) % count; break;
            case Command::Accept: CreateFrom(versions[addVersion]); break;
            case Command::Options: SwapFromAdd(versions[addVersion]); break;
            case Command::Back:
            case Command::Left: addVersions = false; break;
            default: break;
            }
            return;
        }
        switch (command)
        {
        case Command::Up:
        case Command::Down:
        case Command::Left:
        case Command::Right:
        {
            int before = add.cursor;
            MoveGrid(add, command);
            if (add.cursor != before)
                BuildVersions();
            else if (command == Command::Right && !versions.empty())
            {
                // Right at the end of a row: the versions beside the grid.
                addVersions = true;
                addVersion = 0;
            }
            break;
        }
        case Command::PreviousSection:
        case Command::NextSection:
            JumpSection(add, command == Command::NextSection ? 1 : -1);
            BuildVersions();
            break;
        case Command::Accept:
            if (!add.cells.empty() && add.cells[add.cursor].kind == Cell::Kind::Fold)
            {
                BuildAdd(Element::Count, addSeat, false); // Show all figures: the seat stays the target
                break;
            }
            addVersions = true;
            addVersion = 0;
            break;
        case Command::Back:
            addSeat = -1;
            addFits = false;
            screen = Screen::Home;
            BuildList();
            break;
        default: break;
        }
    }

    // Add's Swap halves: on the top and version chosen, both halves new.
    void Model::SwapFromAdd(const Version& version)
    {
        const Toy* top = Catalogue::Get().Find(version.type);
        const Toy* bottom = Catalogue::Get().Find(MatchingHalf(version.type));
        if (top == nullptr || bottom == nullptr || top->category != Category::SwapTop)
            return;
        uint16_t bottomVariant = 0;
        for (const Variant& candidate : bottom->variants)
            if (candidate.id == version.variant)
                bottomVariant = candidate.id;
        OpenSwap({}, {}, { {}, version.type, version.variant }, { {}, bottom->type, bottomVariant }, true);
    }

    void Model::CreateFrom(const Version& version)
    {
        // A swapper: both halves, linked (docs/runtime/host/collection.md).
        const Toy* made = Catalogue::Get().Find(version.type);
        std::string path = made != nullptr && made->category == Category::SwapTop && MatchingHalf(version.type) != 0
                               ? CreateSwapper(version.type, MatchingHalf(version.type), version.variant).top
                               : Create(version.type, version.variant);
        if (path.empty())
        {
            Toast(L("Could not create the figure", "Création impossible"));
            return;
        }
        if (!version.edition.empty())
            SetEdition(path, version.edition, version.kind);
        const Toy* toy = Catalogue::Get().Find(version.type);
        std::string base =
            version.edition.empty() ? Catalogue::Get().Describe(toy, version.variant).name : version.edition;
        if (made != nullptr && made->category == Category::SwapTop && base.size() > 6 &&
            base.compare(base.size() - 6, 6, " (top)") == 0)
            base.erase(base.size() - 6); // a swapper's name, not its top's
        NameCreated(path, base, OwnedCount(version.type, version.variant, version.edition));
    }

    // A figure just made from Add: its name, then the seat it goes onto.
    void Model::NameCreated(const std::string& path, const std::string& base, int owned)
    {
        NameEntry entry;
        entry.purpose = NameEntry::Purpose::NewFigure;
        entry.title = std::string(L("NAME THIS FIGURE", "NOMME CETTE FIGURINE"));
        entry.text = {};
        entry.suggestions = PlayerNames(base);
        entry.suggestions.insert(entry.suggestions.begin(), base);
        entry.suggestions.push_back(L("(no name)", "(sans nom)"));
        if (owned > 0)
            entry.suggestions.insert(entry.suggestions.begin() + 1, base + " " + std::to_string(owned + 1));
        entry.done = [this, path, base](bool keep, const std::string& text) {
            if (keep && !text.empty() && text != base && text != L("(no name)", "(sans nom)"))
                SetLabel(path, text);
            Reload();
            BuildList();
            screen = Screen::Add;
            BuildVersions();
            int index = FindFigure(path);
            if (index < 0)
                return;
            Toast(FigureName(figures[index]) + L(" is in My Skylanders", " est dans Mes Skylanders"));
            // Made from a seat's +: straight onto that seat when it takes it, and back to the seats.
            const int from = addSeat;
            addSeat = -1;
            if (from >= 0 && from < int(seats.size()) && OpenSeat(from) && Accepts(seats[from], figures[index]) &&
                Catalogue::Get().Accepts(game, figures[index].type))
            {
                seat = from;
                if (PutOn(from, path))
                {
                    screen = Screen::Home;
                    BuildList();
                    FocusColumnRow(from);
                }
                return;
            }
            // Offer the seat it fits: the opener's own (from the list, the one it is for), else the first that takes it.
            std::vector<bool> takes = WritableSeats();
            for (size_t i = 0; i < seats.size(); i++)
                takes[i] = takes[i] && Accepts(seats[i], figures[index]);
            const int own = addFromList ? -1 : OpenerSeat();
            const int target = puton::OfferedSeat(own >= 0 ? own : seat, takes);
            if (target < 0 || !Catalogue::Get().Accepts(game, figures[index].type))
                return;
            Ask({ FigureName(figures[index]), {},
                { L("Put it on ", "La poser en ") + SeatLabel(target) + L(" now", " maintenant"),
                    L("Not now", "Pas maintenant") },
                0, false, [this, path, target](int c) {
                    if (c != 0)
                        return;
                    seat = target;
                    if (PutOn(target, path))
                    {
                        screen = Screen::Home;
                        homeRow = Row::Grid;
                        BuildList();
                        Refocus(path);
                    }
                } });
        };
        OpenName(entry);
    }

    // --- Names: suggestions and the on-screen keyboard ------------------------------------------------------------------

    const std::vector<std::vector<std::string>>& Model::Keys(bool french, bool symbols, bool shift)
    {
        auto make = [](std::initializer_list<const char*> rows, bool upper) {
            std::vector<std::vector<std::string>> keys;
            for (const char* row : rows)
            {
                std::vector<std::string> line;
                for (const char* p = row; *p != '\0';)
                {
                    size_t length = uint8_t(*p) >= 0xE0 ? 3 : uint8_t(*p) >= 0xC0 ? 2 : 1;
                    std::string key(p, length);
                    p += length;
                    if (upper && length == 1)
                        key[0] = char(toupper(uint8_t(key[0])));
                    else if (upper && key == "é")
                        key = "É";
                    else if (upper && key == "è")
                        key = "È";
                    line.push_back(key);
                }
                keys.push_back(line);
            }
            // Octal escapes: "\x01de..." would read the 'd' and 'e' as hex digits.
            keys.push_back({ "\001shift", "\001symbols", "\001space", "\001delete", "\001done" });
            return keys;
        };
        static const auto EnglishLower = make({ "qwertyuiop", "asdfghjkl'", "zxcvbnm-.!" }, false);
        static const auto EnglishUpper = make({ "qwertyuiop", "asdfghjkl'", "zxcvbnm-.!" }, true);
        static const auto FrenchLower = make({ "azertyuiop", "qsdfghjklm", "wxcvbné\xC3\xA8'-" }, false);
        static const auto FrenchUpper = make({ "azertyuiop", "qsdfghjklm", "wxcvbné\xC3\xA8'-" }, true);
        static const auto Symbols = make({ "1234567890", "&@#()!?.,:", "àçùâêîôû_/" }, false);
        if (symbols)
            return Symbols;
        if (french)
            return shift ? FrenchUpper : FrenchLower;
        return shift ? EnglishUpper : EnglishLower;
    }

    void Model::OpenName(NameEntry entry)
    {
        name = std::move(entry);
        name.cursor = name.text.size();
        name.focus = 0;
        name.onKeys = name.suggestions.empty();
        name.keyRow = name.keyColumn = 0;
        name.shift = name.text.empty();
        name.symbols = false;
        screen = Screen::Name;
        m_dirty = true;
    }

    void Model::FocusKey(int keyRow, int keyColumn)
    {
        name.onKeys = true;
        name.keyRow = keyRow;
        name.keyColumn = keyColumn;
        RunName(Command::Accept);
        m_dirty = true;
    }

    void Model::FocusSuggestion(int index)
    {
        name.onKeys = false;
        name.focus = index;
        RunName(Command::Accept);
    }

    void Model::RunName(Command command)
    {
        const auto& keys = Keys(French(), name.symbols, name.shift);
        auto finish = [this](bool keep) {
            NameEntry entry = name;
            std::string text = entry.text;
            if (entry.done)
                entry.done(keep, text);
        };
        switch (command)
        {
        case Command::Up:
            if (name.onKeys && name.keyRow == 0 && !name.suggestions.empty())
                name.onKeys = false;
            else if (name.onKeys)
                name.keyRow--;
            return;
        case Command::Down:
            if (!name.onKeys)
                name.onKeys = true;
            else
                name.keyRow = std::min(name.keyRow + 1, int(keys.size()) - 1);
            name.keyColumn = std::min(name.keyColumn, int(keys[name.keyRow].size()) - 1);
            return;
        case Command::Left:
            if (name.onKeys)
                name.keyColumn = (name.keyColumn + int(keys[name.keyRow].size()) - 1) % int(keys[name.keyRow].size());
            else
                name.focus = (name.focus + int(name.suggestions.size()) - 1) % int(name.suggestions.size());
            return;
        case Command::Right:
            if (name.onKeys)
                name.keyColumn = (name.keyColumn + 1) % int(keys[name.keyRow].size());
            else
                name.focus = (name.focus + 1) % int(name.suggestions.size());
            return;
        case Command::PreviousSection:
            while (name.cursor > 0)
            {
                name.cursor--;
                if ((uint8_t(name.text[name.cursor]) & 0xC0) != 0x80)
                    break;
            }
            return;
        case Command::NextSection:
            while (name.cursor < name.text.size())
            {
                name.cursor++;
                if (name.cursor == name.text.size() || (uint8_t(name.text[name.cursor]) & 0xC0) != 0x80)
                    break;
            }
            return;
        case Command::Options: Backspace(); return;
        case Command::View:
        case Command::Start: finish(true); return;
        case Command::Back: finish(false); return;
        case Command::Accept:
            if (!name.onKeys)
            {
                std::string chosen = name.suggestions[name.focus];
                if (chosen == L("(no name)", "(sans nom)"))
                    chosen.clear();
                name.text = chosen;
                name.cursor = chosen.size();
                finish(true);
                return;
            }
            name.keyColumn = std::min(name.keyColumn, int(keys[name.keyRow].size()) - 1);
            {
                const std::string& key = keys[name.keyRow][name.keyColumn];
                if (key == "\x01"
                           "shift")
                    name.shift = !name.shift;
                else if (key == "\x01"
                                "symbols")
                    name.symbols = !name.symbols;
                else if (key == "\x01"
                                "space")
                    Type(" ");
                else if (key == "\x01"
                                "delete")
                    Backspace();
                else if (key == "\x01"
                                "done")
                    finish(true);
                else
                {
                    Type(key);
                    if (name.shift && !name.symbols)
                        name.shift = false;
                }
            }
            return;
        default: return;
        }
    }

    // --- Manage ----------------------------------------------------------------------------------------------------------

    void Model::OpenManage()
    {
        manage = {};
        RefreshManage();
        screen = Screen::Manage;
        m_dirty = true;
    }

    void Model::RefreshManage()
    {
        Reload();
        manage.trash = Trash();
        manage.withBackups.clear();
        manage.unknown.clear();
        for (size_t i = 0; i < figures.size(); i++)
        {
            if (!Backups(figures[i].path).empty())
                manage.withBackups.push_back(int(i));
            if (figures[i].toy == nullptr)
                manage.unknown.push_back(int(i));
        }
        manage.starters = UntouchedStarters();
        const char* import = arkeyanenv::Get("ARKEYAN_IMPORT_FOLDER");
        manage.importFolder = import != nullptr ? import : collection::Folder() + "/Import";
        manage.exportFolder = collection::Folder() + "/Export";
        m_dirty = true;
    }

    void Model::FocusManage(int section, int item, bool panel)
    {
        bool again = manage.section == section && manage.inPanel == panel && manage.item == item;
        manage.section = section;
        manage.inPanel = panel;
        manage.item = item;
        if (again && panel)
            ManageAction();
        m_dirty = true;
    }

    void Model::RunManage(Command command)
    {
        int items = 1;
        switch (manage.section)
        {
        case 0: items = std::max(int(manage.trash.size()), 1); break;
        case 1: items = std::max(int(manage.withBackups.size()), 1); break;
        case 4: items = std::max(int(manage.unknown.size()), 1); break;
        default: items = 1; break;
        }
        if (!manage.inPanel)
        {
            switch (command)
            {
            case Command::Up:
                manage.section = (manage.section + 5) % 6;
                manage.item = 0;
                break;
            case Command::Down:
                manage.section = (manage.section + 1) % 6;
                manage.item = 0;
                break;
            case Command::Right:
            case Command::Accept:
                manage.inPanel = true;
                manage.item = 0;
                break;
            case Command::Back:
                screen = Screen::Home;
                BuildList();
                break;
            default: break;
            }
            return;
        }
        switch (command)
        {
        case Command::Up: manage.item = std::max(manage.item - 1, 0); break;
        case Command::Down: manage.item = std::min(manage.item + 1, items - 1); break;
        case Command::Left:
        case Command::Back: manage.inPanel = false; break;
        case Command::Accept: ManageAction(); break;
        case Command::Options:
            if (manage.section == 0 && manage.item < int(manage.trash.size()))
            {
                TrashEntry entry = manage.trash[manage.item];
                Ask({ L("Delete for good", "Supprimer pour de bon"),
                    entry.file + L(" cannot be brought back after this.", " ne pourra plus être récupérée."),
                    { L("Hold A to delete for good", "Maintenez A pour supprimer"), L("Cancel", "Annuler") }, 0, true,
                    [this, entry](int c) {
                        if (c != 0)
                            return;
                        DeleteForGood(entry.id);
                        RefreshManage();
                        manage.item = std::min(manage.item, std::max(int(manage.trash.size()) - 1, 0));
                        Toast(L("Deleted for good", "Supprimée pour de bon"));
                    } });
            }
            break;
        default: break;
        }
    }

    void Model::ManageAction()
    {
        char text[256];
        switch (manage.section)
        {
        case 0: // trash: put back
            if (manage.item < int(manage.trash.size()))
            {
                std::string back = Undelete(manage.trash[manage.item].id);
                RefreshManage();
                manage.item = std::min(manage.item, std::max(int(manage.trash.size()) - 1, 0));
                Toast(back.empty() ? L("Could not put it back", "Impossible de la remettre")
                                   : L("Put back: ", "Remise : ") + FileName(back));
                BuildList();
            }
            break;
        case 1: // backups of a figure
            if (manage.item < int(manage.withBackups.size()))
            {
                figure = manage.withBackups[manage.item];
                backups = Backups(figures[figure].path);
                backup = 0;
                screen = Screen::Backups;
            }
            break;
        case 2: // import
        {
            SDL_CreateDirectory(manage.importFolder.c_str());
            ImportReport report = Import({ manage.importFolder });
            snprintf(text, sizeof(text),
                L("Import: %d added, %d already there, %d not figure files, %d unknown toys",
                    "Import : %d ajoutées, %d déjà là, %d fichiers non valides, %d jouets inconnus"),
                report.added, report.duplicates, report.invalid, int(report.unknown.size()));
            Toast(text, 5);
            RefreshManage();
            BuildList();
            break;
        }
        case 3: // export
        {
            time_t now = time(nullptr);
            char stamp[32];
            tm local{};
#ifdef _WIN32
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
            strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M", &local);
            std::vector<std::string> paths;
            paths.reserve(figures.size());
            for (const Figure& f : figures)
                paths.push_back(f.path);
            std::string folder = manage.exportFolder + "/" + stamp;
            SDL_CreateDirectory(manage.exportFolder.c_str());
            int copied = Export(paths, folder);
            snprintf(text, sizeof(text), L("%d figures copied to %s", "%d figurines copiées dans %s"), copied,
                folder.c_str());
            Toast(text, 6);
            break;
        }
        case 4: // name an unknown toy
            if (manage.item < int(manage.unknown.size()))
            {
                uint16_t type = figures[manage.unknown[manage.item]].type;
                NameEntry entry;
                entry.purpose = NameEntry::Purpose::ToyName;
                entry.title = L("NAME THIS TOY", "NOMME CE JOUET");
                entry.done = [this, type](bool keep, const std::string& text) {
                    screen = Screen::Manage;
                    if (!keep || text.empty())
                        return;
                    // The collection's catalogue.json: added to the built-in catalogue at the next start.
                    std::string path = collection::Folder() + "/catalogue.json";
                    Json root = Json::Object();
                    size_t size = 0;
                    if (char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size)))
                    {
                        std::string error;
                        Json parsed;
                        if (Json::Parse(std::string(data, size), parsed, error) && parsed.IsObject())
                            root = parsed;
                        SDL_free(data);
                    }
                    Json toys = Json::Array();
                    for (const Json& toy : root["toys"].Items())
                    {
                        if (toy["type"].AsInt(-1) != type)
                            toys.Push(toy);
                    }
                    Json toy = Json::Object();
                    toy.Set("type", int(type));
                    toy.Set("name", text);
                    toy.Set("category", "core");
                    toy.Set("game", game);
                    toys.Push(toy);
                    root.Set("format", 1);
                    root.Set("toys", toys);
                    std::string dump = root.Dump();
                    bool saved = SDL_SaveFile(path.c_str(), dump.data(), dump.size());
                    Toast(saved ? L("Named: shown at the next start", "Nommé : affiché au prochain lancement")
                                : L("Couldn't save the name", "Nom non enregistré"),
                        5);
                };
                OpenName(entry);
            }
            break;
        case 5: // tidy
        {
            int moved = collection::Tidy();
            snprintf(text, sizeof(text),
                L("%d blank figures moved to the trash", "%d figurines vierges mises à la corbeille"), moved);
            Toast(text);
            RefreshManage();
            BuildList();
            break;
        }
        default: break;
        }
    }

    // --- The quick swap wheel ------------------------------------------------------------------------------------------

    void Model::OpenWheel(int seatIndex)
    {
        Reload();
        RefreshSeats(SDL_GetTicksNS());
        wheel = {};
        wheel.seat = std::clamp(seatIndex, 0, int(seats.size()) - 1);
        if (!SeatWritable(wheel.seat))
            for (size_t index = 0; index < seats.size(); ++index)
                if (SeatWritable(int(index)))
                {
                    wheel.seat = int(index);
                    break;
                }
        const SeatState& s = seats[wheel.seat];
        wheel.page = GetWheelPage(game, s.seat.id);
        wheel.places = GetWheel(game, s.seat.id, wheel.page);
        wheel.places.resize(WheelPlaces);
        for (int page = 1; page < collection::WheelPages && !wheel.paged; page++)
        {
            for (const WheelPlace& place : GetWheel(game, s.seat.id, page))
                wheel.paged = wheel.paged || !place.file.empty();
        }
        // Places keep their figure; empty ones (and figures gone) on the first page fill from this game's recents for
        // the seat. The other pages hold only what the player pinned.
        bool changed = false;
        for (WheelPlace& place : wheel.places)
        {
            if (!place.file.empty() && FindFigure(collection::PathOf(place.file)) < 0)
            {
                place = {};
                changed = true;
            }
        }
        const std::vector<std::string> skipped = GetWheelSkipped(game, s.seat.id);
        for (const std::string& path : wheel.page == 0 ? Recent(game, 32) : std::vector<std::string>())
        {
            int index = FindFigure(path);
            if (index >= 0 && figures[index].IsSwapBottom() && !figures[index].partner.empty())
                index = FindFigure(PathOf(figures[index].partner)); // a swapper's card is its top
            if (index < 0 || !Accepts(s, figures[index]) || figures[index].path == s.path ||
                std::find(skipped.begin(), skipped.end(), figures[index].file) != skipped.end())
                continue;
            if (std::any_of(wheel.places.begin(), wheel.places.end(),
                    [&](const WheelPlace& p) { return p.file == figures[index].file; }))
                continue;
            auto empty = std::find_if(
                wheel.places.begin(), wheel.places.end(), [](const WheelPlace& p) { return p.file.empty(); });
            if (empty == wheel.places.end())
                break;
            empty->file = figures[index].file;
            changed = true;
        }
        if (changed)
            SetWheel(game, s.seat.id, wheel.places, wheel.page);
        for (const WheelPlace& place : wheel.places)
            wheel.figures.push_back(place.file.empty() ? -1 : FindFigure(collection::PathOf(place.file)));
        wheel.aimed = -1;
        screen = Screen::Wheel;
        open = true;
        dialogs.clear();
        fprintf(stderr, "[toybox] wheel for %s, page %d\n", SeatTag(wheel.seat).c_str(), wheel.page + 1);
        m_dirty = true;
    }

    bool Model::WheelPossible(const Figure& f) const
    {
        if (f.toy == nullptr || !Catalogue::Get().Accepts(game, f.type))
            return false;
        return std::any_of(
            seats.begin(), seats.end(), [&](const SeatState& s) { return PlayerSeat(s) && Accepts(s, f); });
    }

    void Model::AimWheel(int place)
    {
        if (place != wheel.aimed)
        {
            wheel.aimed = place;
            wheel.pinHoldStart = 0;
            m_dirty = true;
        }
    }

    void Model::ConfirmWheel()
    {
        int aimed = wheel.aimed;
        int index = aimed >= 0 && aimed < int(wheel.figures.size()) ? wheel.figures[aimed] : -1;
        std::string path = index >= 0 ? figures[index].path : std::string();
        Close();
        if (!path.empty())
            PutOn(wheel.seat, path, true);
    }

    void Model::WheelSeat(int step)
    {
        const int count = int(seats.size());
        int next = wheel.seat;
        do
            next = (next + step + count) % count;
        while (next != wheel.seat && !SeatWritable(next));
        OpenWheel(next);
    }

    void Model::WheelPage(int step)
    {
        const int pages = collection::WheelPages;
        SetWheelPage(game, seats[wheel.seat].seat.id, (wheel.page + step + pages) % pages);
        OpenWheel(wheel.seat);
    }

    void Model::WheelList()
    {
        seat = wheel.seat;
        search.clear();
        ClearFilters();
        BuildList();
        list.cursor = 0;
        FixGrid(list, 0);
        screen = Screen::WheelList;
        m_dirty = true;
    }

    void Model::PinFromWheel(uint64_t now, bool held)
    {
        if (!held || wheel.aimed < 0)
        {
            wheel.pinHoldStart = 0;
            return;
        }
        if (wheel.pinHoldStart == 0)
        {
            wheel.pinHoldStart = now;
            return;
        }
        if (now - wheel.pinHoldStart < PinHoldTime)
            return;
        wheel.pinHoldStart = 0;
        const SeatState& s = seats[wheel.seat];
        int current = FindFigure(s.path);
        if (current < 0)
            return;
        for (WheelPlace& place : wheel.places)
        {
            if (place.file == figures[current].file)
                place = {};
        }
        wheel.places[wheel.aimed] = { figures[current].file, true };
        SetWheel(game, s.seat.id, wheel.places, wheel.page);
        wheel.paged = wheel.paged || wheel.page > 0;
        for (size_t i = 0; i < wheel.places.size(); i++)
            wheel.figures[i] = wheel.places[i].file.empty() ? -1 : FindFigure(collection::PathOf(wheel.places[i].file));
        char text[96];
        snprintf(text, sizeof(text), L("%s pinned to place %d", "%s épinglé à la place %d"),
            FigureName(figures[current]).c_str(), wheel.aimed + 1);
        Toast(text);
    }

    void Model::FocusDialogButton(int index)
    {
        if (dialogs.empty())
            return;
        Dialog& dialog = dialogs.back();
        if (index < 0 || index >= int(dialog.buttons.size()))
            return;
        dialog.focused = index;
        if (!(dialog.hold && index == 0))
            RunDialog(Command::Accept);
        m_dirty = true;
    }
}
