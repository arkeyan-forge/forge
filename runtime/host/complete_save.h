#pragma once

// The 100% save (docs/runtime/host/cheats.md, "Complete this save"): a one-shot action the player asks for in the F3
// menu; the game's own code completes the save slot in play (engines/<engine>/complete_save.cpp), then saves it as it
// always does. Unlike the cheats it changes the save for good, so that slot earns no achievement any more: the slot's
// folder holds MarkFile, which follows the slot from save to save and goes when a new game starts in it. Header only, so
// the kernel, the engines, the F3 menu and the test share one state without another source file.
#include "host/recomp_achievements.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>

namespace completesave
{
    // In a completed slot's folder, beside the game's own files.
    inline constexpr const char* MarkFile = "arkeyan_completed.txt";

    // What the engine is doing while the game opens a slot's folder: nothing (another file: global data, options), loading
    // the slot, saving it, or saving a new game into it (its mark goes).
    enum class Scope
    {
        None,
        Load,
        Save,
        SaveNewGame,
    };

    namespace detail
    {
        inline std::atomic<bool> g_requested{ false };
        inline std::atomic<bool> g_unmarked{ false }; // completed, not saved yet: no achievement until the save
        inline std::mutex g_lock;
        inline std::filesystem::path g_inPlay; // the slot folder loaded or saved last
        inline thread_local Scope t_scope = Scope::None;
    }

    // The F3 menu asks (or ARKEYAN_COMPLETE_SAVE in a test run); the engine takes the request when it can act on it.
    inline void Request() { detail::g_requested.store(true); }
    inline bool Requested() { return detail::g_requested.load(); }
    inline bool TakeRequest() { return detail::g_requested.exchange(false); }

    // The engine completed the slot in memory: the slot's next save carries the mark.
    inline void Completed()
    {
        detail::g_unmarked.store(true);
        recompachievements::Casual("complete_save");
    }

    // The engine completed the slot in play in memory, and the game writes it only at its next save: until then the
    // slot's folder holds PendingFile, so that the engine completes the slot again at its next load (the window may
    // close first). The slot's next save drops it.
    inline constexpr const char* PendingFile = "arkeyan_complete_pending.txt";
    inline bool Pending(const std::filesystem::path& folder)
    {
        std::error_code error;
        return !folder.empty() && std::filesystem::exists(folder / PendingFile, error);
    }
    inline void MarkPending()
    {
        std::lock_guard lock(detail::g_lock);
        if (!detail::g_inPlay.empty())
            std::ofstream(detail::g_inPlay / PendingFile) << "Completed by the F3 menu's \"Complete this save\" and "
                                                             "not saved yet: completed again at its next load.\n";
    }
    inline bool PendingInPlay()
    {
        std::lock_guard lock(detail::g_lock);
        return Pending(detail::g_inPlay);
    }

    // The engine's slot load or save, around the game's own call (the kernel reads it on the same thread).
    struct SlotScope
    {
        explicit SlotScope(Scope scope) { detail::t_scope = scope; }
        ~SlotScope() { detail::t_scope = Scope::None; }
        SlotScope(const SlotScope&) = delete;
        SlotScope& operator=(const SlotScope&) = delete;
    };

    inline bool Marked(const std::filesystem::path& folder)
    {
        std::error_code error;
        return !folder.empty() && std::filesystem::exists(folder / MarkFile, error);
    }

    // The kernel opened a content folder. `replaced`: the game replaces the whole slot (its old files set aside), and
    // `wasMarked` says whether the old one had the mark. Writes the mark into the new folder when it should follow.
    inline void Opened(const std::filesystem::path& folder, bool replaced, bool wasMarked)
    {
        const Scope scope = detail::t_scope;
        if (scope == Scope::None)
            return;
        std::lock_guard lock(detail::g_lock);
        detail::g_inPlay = folder;
        if (scope != Scope::Load)
        {
            std::error_code error;
            std::filesystem::remove(folder / PendingFile, error);
        }
        if (!replaced || scope == Scope::Load)
            return;
        const bool completed = scope == Scope::Save && detail::g_unmarked.exchange(false);
        if (completed || (wasMarked && scope == Scope::Save))
            std::ofstream(folder / MarkFile) << "This save was completed by the F3 menu's \"Complete this save\": "
                                                "it earns no achievement.\n";
    }

    // No achievement is kept: the slot in play is a completed one, or one completed and not saved yet.
    inline bool AchievementsOff()
    {
        if (detail::g_unmarked.load())
            return true;
        std::lock_guard lock(detail::g_lock);
        return Marked(detail::g_inPlay) || Pending(detail::g_inPlay);
    }
}
