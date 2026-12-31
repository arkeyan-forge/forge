// Unit test of the save backup library (save_backup.h): atomic writes, the backup rotation, restoring, the running
// game's marker. Every path is in a scratch folder of its own; the player's folders are never touched.
//   ArkeyanSavesTest          Exit code 0 = pass.
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "host/collection/write_faults.h"
#include <algorithm>
#include <cerrno>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#if defined(_WIN32)
#include <chrono>
#include <process.h>
#include <windows.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace savebackup;

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    fs::path g_scratch;

    void Write(const fs::path& path, const std::string& content)
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // No temporary is left in `folder`.
    bool NoTemp(const fs::path& folder)
    {
        return std::none_of(fs::directory_iterator(folder), fs::directory_iterator(),
            [](const fs::directory_entry& entry) { return entry.path().extension() == ".savetmp"; });
    }

    bool HasStamp(const std::vector<Entry>& entries, const std::string& stamp)
    {
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.stamp == stamp; });
    }

    void AtomicChecks()
    {
        const fs::path saves = g_scratch / "atomic" / "saves";
        fs::create_directories(saves);
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        Write(slot, "previous");

        // A write that is interrupted: the temporary holds half of it, the save is still the old one, byte for byte.
        const fs::path temp = CreateTemp(slot);
        CHECK(!temp.empty() && temp.extension() == ".savetmp" && temp.parent_path() == slot.parent_path());
        CHECK(CreateTemp(slot) != temp); // each writer its own
        Write(temp, "half");
        CHECK(Read(slot) == "previous");
        CHECK(Read(temp) == "half");

        // Its commit puts the new bytes in place and keeps the old ones beside it.
        Commit commit = CommitFile(temp, slot, saves);
        CHECK(commit.ok);
        CHECK(commit.backedUp && IsStamp(commit.backupStamp));
        CHECK(Read(slot) == "half");
        CHECK(!fs::exists(temp));
        CHECK(Read(BackupRoot(saves) / commit.backupStamp / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT") ==
              "previous");

        // Writing the same bytes again is not a new version: no backup, no rename.
        Write(temp, "half");
        commit = CommitFile(temp, slot, saves);
        CHECK(commit.ok && !commit.backedUp);
        CHECK(!fs::exists(temp));

        // A whole file written atomically.
        const fs::path other = saves / "00000002" / "Skylanders - Slot 2" / "SLOT.NFO";
        CHECK(WriteFileAtomic(other, "abc", 3));
        CHECK(Read(other) == "abc");
        CHECK(NoTemp(other.parent_path()));

        // No temporary is left behind by a failed read of the old version.
        CHECK(WriteFileAtomic(saves / "GLOBAL.DAT", "x", 1));
        CHECK(Read(saves / "GLOBAL.DAT") == "x");
        printf("Atomic: an interrupted write leaves the old save intact; a commit replaces it and keeps the old one\n");
    }

    // Two writers of one save at once (the game and a launcher): each write lands whole, never mixed with the other's.
    // An empty file is a file: its backup, and a copy of the saves that hold it, must not fail.
    void EmptyChecks()
    {
        const fs::path from = g_scratch / "empty" / "from.sav", to = g_scratch / "empty" / "to.sav";
        Write(from, "");
        Write(to, "older");
        CHECK(CopyFileAtomic(from, to) && fs::file_size(to) == 0);
    }

    void ConcurrentChecks()
    {
        const fs::path saves = g_scratch / "concurrent" / "saves";
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        const std::string a(256 * 1024, 'A'), b(256 * 1024, 'B');
        Write(slot, a);
        std::atomic<int> failed{ 0 }, running{ 2 };
        auto writer = [&](const std::string& bytes) {
            for (int i = 0; i < 100; i++)
                if (!WriteFileAtomic(slot, bytes.data(), bytes.size()))
                    failed++;
            running--;
        };
        std::thread one(writer, a), two(writer, b);
        // Windows: a file being read cannot be replaced (ReplaceChecks), and a reader holds the writers up: there only
        // the end is read.
        int reads = 0, mixed = 0;
#if !defined(_WIN32)
        while (running > 0)
        {
            const std::string now = Read(slot);
            reads++;
            if (now != a && now != b)
                mixed++;
        }
#endif
        one.join();
        two.join();
        CHECK(failed == 0 && mixed == 0);
        CHECK(Read(slot) == a || Read(slot) == b);
        printf("Concurrent: two writers of one save, %d reads, each one whole\n", reads);
    }

    void RotationChecks()
    {
        const fs::path saves = g_scratch / "rotation" / "saves";
        const fs::path global = saves / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        Write(global, "one version");

        // Three saves a day for ten days.
        for (int day = 1; day <= 10; day++)
            for (int hour = 10; hour <= 12; hour++)
            {
                char stamp[32];
                std::snprintf(stamp, sizeof(stamp), "202610%02d-%02d0000", day, hour);
                Backup backup = BackupFile(saves, global, stamp, false);
                CHECK(backup.ok && backup.copied);
            }
        CHECK(List(saves).size() == 30);

        // The last 10, plus the newest of each of the last 7 days: days 1 to 3 go entirely, and of days 4 to 6 only
        // their newest is kept (days 7 to 10 are inside the last 10).
        CHECK(Rotate(BackupRoot(saves)) == 17);
        std::vector<Entry> entries = List(saves);
        CHECK(entries.size() == 13);
        CHECK(!HasStamp(entries, "20261003-120000"));
        CHECK(!HasStamp(entries, "20261004-100000") && HasStamp(entries, "20261004-120000"));
        CHECK(!HasStamp(entries, "20261006-110000") && HasStamp(entries, "20261006-120000"));
        CHECK(!HasStamp(entries, "20261007-100000") && HasStamp(entries, "20261007-120000"));
        CHECK(HasStamp(entries, "20261008-110000"));
        CHECK(HasStamp(entries, "20261010-120000"));
        // Newest first, with its date, time and size.
        CHECK(entries.front().stamp == "20261010-120000");
        CHECK(entries.front().date == "2026-10-10" && entries.front().time == "12:00:00");
        CHECK(entries.front().bytes == std::string("one version").size() && entries.front().files == 1);

        // A second change in the same second gets a folder of its own: the first version is never overwritten.
        Write(global, "two version");
        Backup first = BackupFile(saves, global, "20261010-130000", false);
        Write(global, "three version");
        Backup second = BackupFile(saves, global, "20261010-130000", false);
        CHECK(first.ok && second.ok && first.stamp == "20261010-130000" && second.stamp == "20261010-130000-2");
        CHECK(Read(first.path) == "two version" && Read(second.path) == "three version");
        // The tenth change in one second: listed, restorable and rotated like the others.
        CHECK(IsStamp("20261001-100000-10") && IsStamp("20261001-100000-99"));
        CHECK(!IsStamp("20261001-100000-0") && !IsStamp("20261001-100000-01"));
        Write(BackupRoot(saves) / "20261001-100000-10" / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT", "ten");
        CHECK(HasStamp(List(saves), "20261001-100000-10"));
        CHECK(RestoreBackup(saves, "20261001-100000-10").ok && Read(global) == "ten");
        CHECK(!HasStamp(List(saves), "20261001-100000-10")); // the restore rotates last: older than a week

        // Fifteen changes in one second: "-10" and up are newer than "-9", for rotation and for the list.
        CHECK(NewerStamp("20261020-100000-10", "20261020-100000-9") &&
              NewerStamp("20261020-100000-2", "20261020-100000"));
        CHECK(NewerStamp("20261020-100001", "20261020-100000-99") && !NewerStamp("20261020-100000", "20261020-100000"));
        const fs::path burst = g_scratch / "rotation-burst" / "saves";
        const fs::path burstFile = burst / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        for (int i = 1; i <= 15; i++)
        {
            Write(burstFile, "version " + std::to_string(i));
            CHECK(BackupFile(burst, burstFile, "20261020-100000", false).copied);
        }
        CHECK(Rotate(BackupRoot(burst)) == 5);
        entries = List(burst);
        CHECK(entries.size() == 10 && entries.front().stamp == "20261020-100000-15");
        CHECK(entries.back().stamp == "20261020-100000-6" && !HasStamp(entries, "20261020-100000-5"));
        // A backup folder the system cannot look at (here its name is too long): told, never thrown in a game's thread.
        const Backup refused = BackupFile(burst, burstFile, std::string(40000, 'a'), false);
        CHECK(!refused.ok && !refused.error.empty());
        printf("Rotation: the last 10 plus the newest of each of the last 7 days, a second change in its own folder\n");
    }

    void RestoreChecks()
    {
        const fs::path saves = g_scratch / "restore" / "saves";
        const fs::path global = saves / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        Write(global, std::string("global\0binary", 13));
        Write(slot, "slot one");

        // The version the game keeps, then a newer save on top of it.
        Backup backup = BackupFile(saves, global, "20261025-120000", false);
        CHECK(backup.ok && backup.copied);
        CHECK(BackupFile(saves, slot, "20261025-120000", false).ok);
        Write(global, "global changed");
        Write(slot, "slot changed");
        Write(saves / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT", "a slot the backup does not have");

        Restore restored = RestoreBackup(saves, "20261025-120000");
        CHECK(restored.ok && restored.files == 2);
        CHECK(Read(global) == std::string("global\0binary", 13));
        CHECK(Read(slot) == "slot one");
        // The saves as they were before the restore are kept in a folder of their own.
        CHECK(IsStamp(restored.safetyStamp) && restored.safetyStamp != "20261025-120000");
        CHECK(Read(BackupRoot(saves) / restored.safetyStamp / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT") ==
              "global changed");
        CHECK(Read(BackupRoot(saves) / restored.safetyStamp / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT") ==
              "slot changed");
        // A restore does not delete a save the backup does not hold.
        CHECK(Read(saves / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT") == "a slot the backup does not have");

        // Nothing to restore, and a name that is not a backup.
        CHECK(!RestoreBackup(saves, "20260101-000000").ok);
        Restore bad = RestoreBackup(saves, "../saves");
        CHECK(!bad.ok && !bad.error.empty());
        printf("Restore: byte for byte, with the current saves kept first\n");
    }

#if !defined(_WIN32) // no permission takes reading away from the owner there
    void SafetyChecks()
    {
        if (geteuid() == 0)
            return; // root ignores permissions
        const fs::path saves = g_scratch / "safety" / "saves";
        const fs::path global = saves / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        Write(global, "global kept");
        Write(slot, "slot kept");
        CHECK(BackupFile(saves, global, "20261025-120000", false).ok);
        CHECK(BackupFile(saves, slot, "20261025-120000", false).ok);
        Write(global, "global changed");
        Write(slot, "slot changed");

        // A current save that cannot be kept first: the restore must overwrite nothing.
        fs::permissions(slot, fs::perms::none, fs::perm_options::replace);
        Restore refused = RestoreBackup(saves, "20261025-120000");
        fs::permissions(slot, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
        CHECK(!refused.ok && !refused.error.empty() && refused.files == 0);
        CHECK(Read(global) == "global changed" && Read(slot) == "slot changed");

        // Nor when a folder of saves cannot be listed.
        const fs::path folder = slot.parent_path();
        fs::permissions(folder, fs::perms::none, fs::perm_options::replace);
        refused = RestoreBackup(saves, "20261025-120000");
        fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace);
        CHECK(!refused.ok && !refused.error.empty() && refused.files == 0);
        CHECK(Read(global) == "global changed" && Read(slot) == "slot changed");

        // A folder a file can be renamed into but that cannot be opened to sync it: the save is in place, not failed.
        const fs::path temp = folder / "SLOT.DAT.new";
        Write(temp, "slot synced late");
        fs::permissions(folder, fs::perms::owner_write | fs::perms::owner_exec, fs::perm_options::replace);
        const Commit late = CommitFile(temp, slot, saves);
        const bool written = WriteFileAtomic(folder / "OTHER.DAT", "other", 5);
        fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace);
        CHECK(late.ok && late.backedUp && !late.error.empty() && written);
        CHECK(Read(slot) == "slot synced late" && !fs::exists(temp) && Read(folder / "OTHER.DAT") == "other");
        CHECK(Read(BackupRoot(saves) / late.backupStamp / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT") ==
              "slot changed");
        CHECK(!fs::exists(BackupRoot(saves) / "unsaved"));
        printf("Safety: a restore whose safety copy failed overwrites nothing\n");
        printf("Safety: a save renamed into a folder that cannot be synced is reported saved\n");
    }
#endif

#if !defined(_WIN32)
    // A full disk: the write and the copy say so, the old save stays whole and no temporary is left.
    void FullDiskChecks()
    {
        const fs::path saves = g_scratch / "full" / "saves";
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT", from = saves / "import.dat";
        Write(slot, "previous");
        Write(from, "imported");
        bool written = true, copied = true;
        CHECK(writefaults::WithFullDisk([&] {
            written = WriteFileAtomic(slot, "new", 3);
            copied = CopyFileAtomic(from, slot);
        }));
        CHECK(!written && !copied);
        CHECK(Read(slot) == "previous" && NoTemp(slot.parent_path()));
        CHECK(WriteFileAtomic(slot, "new", 3) && Read(slot) == "new");
        printf("Full disk: a save write or copy fails, the old save whole, no temporary left\n");
    }
#endif

    void FolderChecks()
    {
        const fs::path saves = g_scratch / "folder" / "saves";
        const fs::path package = saves / "00000001" / "Skylanders - Slot 1";
        Write(package / "SLOT.DAT", "slot v1");
        Write(package / "SLOT.NFO", "info");

        // The game replaces a package: the old files are kept first, once.
        Backup first = BackupFolder(saves, package);
        CHECK(first.ok && first.copied && IsStamp(first.stamp));
        CHECK(Read(BackupRoot(saves) / first.stamp / "00000001" / "Skylanders - Slot 1" / "SLOT.DAT") == "slot v1");
        // The same bytes again are not a new version; a changed file is, alone.
        CHECK(BackupFolder(saves, package).ok && List(saves).size() == 1);
        Write(package / "SLOT.DAT", "slot v2");
        Backup second = BackupFolder(saves, package);
        CHECK(second.ok && second.copied && List(saves).size() == 2);
        CHECK(!fs::exists(BackupRoot(saves) / second.stamp / "00000001" / "Skylanders - Slot 1" / "SLOT.NFO"));
        printf("Folder: a replaced package is kept once, unchanged files are not backed up again\n");
    }

    void ImportChecks()
    {
        const fs::path player = g_scratch / "import" / "player";
        const fs::path saves = player / "saves";
        const fs::path slot1 = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        const fs::path slot2 = saves / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT";
        Write(slot1, "slot one");
        Write(slot2, "slot two");
        Write(player / "achievements.txt", "unlocks before");
        Write(player / "playtime.txt", "time before");

        // An export: slot 1 changed, slot 3 new, slot 2 not there, unlocks but no play time.
        const fs::path source = g_scratch / "import" / "source";
        Write(source / "saves" / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT", "slot one imported");
        Write(source / "saves" / "00000002" / "Skylanders - Slot 3" / "SLOT.DAT", "slot three");
        Write(source / "achievements.txt", "unlocks imported");
        Write(source / "saves" / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT.savetmp", "a write in flight");

        // Refused while the game runs: nothing moves.
        SetGameRunning(true, saves);
        Restore refused = ImportSaves(saves, player, source);
        SetGameRunning(false, saves);
        CHECK(!refused.ok && refused.error.find("running") != std::string::npos);
        CHECK(Read(slot1) == "slot one" && fs::exists(slot2) && List(saves).empty());

        // The saves become exactly the source's.
        Restore imported = ImportSaves(saves, player, source);
        CHECK(imported.ok && imported.files == 3);
        CHECK(Read(slot1) == "slot one imported");
        CHECK(Read(saves / "00000002" / "Skylanders - Slot 3" / "SLOT.DAT") == "slot three");
        CHECK(!fs::exists(slot2) && !fs::exists(slot2.parent_path()));
        CHECK(NoTemp(slot1.parent_path()));
        CHECK(Read(player / "achievements.txt") == "unlocks imported");
        CHECK(!fs::exists(player / "playtime.txt"));
        CHECK(!fs::exists(saves / ProgressBackup) && !fs::exists(saves / "achievements.txt"));

        // What was there is one backup, the progress files in it apart.
        const fs::path safety = BackupRoot(saves) / imported.safetyStamp;
        CHECK(IsStamp(imported.safetyStamp));
        CHECK(Read(safety / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT") == "slot two");
        CHECK(Read(safety / ProgressBackup / "achievements.txt") == "unlocks before");
        CHECK(Read(safety / ProgressBackup / "playtime.txt") == "time before");

        // Restore without the progress folder leaves the progress files alone and never puts them among the saves.
        Restore savesOnly = RestoreBackup(saves, imported.safetyStamp);
        CHECK(savesOnly.ok && Read(slot2) == "slot two" && Read(slot1) == "slot one");
        CHECK(!fs::exists(saves / ProgressBackup) && Read(player / "achievements.txt") == "unlocks imported");
        // With it, they come back to their folder.
        Restore back = RestoreBackup(saves, imported.safetyStamp, player);
        CHECK(back.ok && Read(player / "achievements.txt") == "unlocks before");
        CHECK(Read(player / "playtime.txt") == "time before" && !fs::exists(saves / "achievements.txt"));

        // Into a game that has no saves yet: its folder is made.
        const fs::path fresh = g_scratch / "import" / "fresh" / "saves";
        Restore first = ImportSaves(fresh, fresh.parent_path(), source);
        CHECK(first.ok && Read(fresh / "00000002" / "Skylanders - Slot 3" / "SLOT.DAT") == "slot three");
        CHECK(Read(fresh.parent_path() / "achievements.txt") == "unlocks imported");

        // One folder for both (ARKEYAN_SAVE_DIR): the progress files are saves there, replaced like the others.
        const fs::path single = g_scratch / "import" / "single";
        Write(single / "achievements.txt", "unlocks single");
        Write(single / "playtime.txt", "time single");
        Restore same = ImportSaves(single, single, source);
        CHECK(
            same.ok && Read(single / "achievements.txt") == "unlocks imported" && !fs::exists(single / "playtime.txt"));
        CHECK(Read(BackupRoot(single) / same.safetyStamp / "playtime.txt") == "time single");
        CHECK(RestoreBackup(single, same.safetyStamp, single).ok && Read(single / "playtime.txt") == "time single");

        // Nothing to import.
        CHECK(!ImportSaves(saves, player, g_scratch / "import" / "missing").ok);
        printf("Import: the saves become the source's exactly, what was there kept as one backup, progress included\n");
    }

    bool HasTemporary(const fs::path& folder)
    {
        std::error_code error;
        for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            if (it->path().extension() == ".savetmp")
                return true;
        return false;
    }

    // A restore or an import is all or nothing: one that fails part way, or is cut off, leaves the saves as they were.
    void WholeChecks()
    {
        const fs::path saves = g_scratch / "whole" / "player" / "saves";
        const fs::path journal = BackupRoot(saves) / "restore.journal";
        const fs::path zero = saves / "00000002" / "Skylanders - Slot 0" / "SLOT.DAT";
        const fs::path one = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        const fs::path two = saves / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT";
        const fs::path three = saves / "00000002" / "Skylanders - Slot 3" / "SLOT.DAT";
        Write(one, "one kept");
        Write(two, "two kept");
        CHECK(BackupFile(saves, one, "20261025-120000", false).ok);
        CHECK(BackupFile(saves, two, "20261025-120000", false).ok);
        Write(BackupRoot(saves) / "20261025-120000" / "00000002" / "Skylanders - Slot 0" / "SLOT.DAT", "zero");
        Write(one, "one now");
        Write(three, "a slot the backup does not have");

        // The last file cannot be replaced (a folder has its name): the ones replaced before it are put back.
        fs::remove(two);
        Write(two / "inside", "two now");
        Restore failed = RestoreBackup(saves, "20261025-120000");
        CHECK(!failed.ok && failed.error.find("put back") != std::string::npos);
        CHECK(Read(one) == "one now" && Read(two / "inside") == "two now");
        CHECK(!fs::exists(zero.parent_path()) && !fs::exists(journal) && !HasTemporary(saves));
        // A save the backup does not hold stays, after a rolled-back restore and after a good one.
        CHECK(Read(three) == "a slot the backup does not have");
        fs::remove_all(two);
        Write(two, "two now");
        Restore restored = RestoreBackup(saves, "20261025-120000");
        CHECK(restored.ok && restored.files == 3);
        CHECK(Read(zero) == "zero" && Read(one) == "one kept" && Read(two) == "two kept");
        CHECK(Read(three) == "a slot the backup does not have");
        CHECK(!fs::exists(journal) && !HasTemporary(saves));

        // A restore cut off after its first replace: the game's next start puts the saves back first.
        const std::string cut = restored.safetyStamp + "\n=" + datadir::Text(fs::absolute(one)) + "\n+" +
                                datadir::Text(fs::absolute(zero)) + "\n";
        Write(journal, cut);
        Write(one.parent_path() / "SLOT.DAT.restore.savetmp", "staged");
        SetGameRunning(true, saves);
        SetGameRunning(false, saves);
        CHECK(Read(one) == "one now" && Read(two) == "two kept" && !fs::exists(zero.parent_path()));
        CHECK(!fs::exists(journal) && !HasTemporary(saves));
        Write(journal, cut);
        Write(zero, "zero");
        CHECK(RecoverRestore(saves) && !fs::exists(zero) && !fs::exists(journal));

        // An import the same: its copies, its removals and the progress files.
        const fs::path player = saves.parent_path(), source = g_scratch / "whole" / "source";
        Write(player / "achievements.txt", "unlocks before");
        Write(source / "saves" / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT", "one imported");
        Write(source / "saves" / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT", "two imported");
        Write(source / "achievements.txt", "unlocks imported");
        fs::remove(two);
        Write(two / "inside", "two now");
        Restore refused = ImportSaves(saves, player, source);
        CHECK(!refused.ok && refused.error.find("put back") != std::string::npos);
        CHECK(Read(one) == "one now" && Read(two / "inside") == "two now");
        CHECK(
            Read(three) == "a slot the backup does not have" && Read(player / "achievements.txt") == "unlocks before");
        CHECK(!fs::exists(journal) && !HasTemporary(saves));
        fs::remove_all(two);
        Write(two, "two now");
        Restore imported = ImportSaves(saves, player, source);
        CHECK(imported.ok && Read(one) == "one imported" && Read(two) == "two imported" && !fs::exists(three));
        CHECK(Read(player / "achievements.txt") == "unlocks imported");
        // Cut off after it removed slot 3 and replaced the unlocks.
        Write(journal, imported.safetyStamp + "\n=" + datadir::Text(fs::absolute(three)) +
                           "\n=" + datadir::Text(fs::absolute(player / "achievements.txt")) + "\n");
        CHECK(RecoverRestore(saves) && !fs::exists(journal));
        CHECK(
            Read(three) == "a slot the backup does not have" && Read(player / "achievements.txt") == "unlocks before");
        printf("Whole: a restore or an import that fails or is cut off leaves the saves as they were\n");
    }

#if defined(_WIN32)
    using writefaults::Hold;

    void ReplaceChecks()
    {
        const fs::path saves = g_scratch / "replace" / "saves";
        const fs::path slot = saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
        Write(slot, "previous");
        const fs::path temp = CreateTemp(slot);

        // Wine does not refuse the rename (sharing modes, tools/ci/job.sh): nothing to test there.
        const fs::path probe = g_scratch / "replace" / "probe";
        Write(probe, "a");
        const fs::path probeTemp = CreateTemp(probe);
        Write(probeTemp, "b");
        HANDLE held = Hold(probe);
        const bool enforced = !MoveFileExW(probeTemp.c_str(), probe.c_str(), MOVEFILE_REPLACE_EXISTING);
        CloseHandle(held);
        if (!enforced)
        {
            printf("Replace: skipped, this system lets a held file be replaced\n");
            return;
        }

        // The other program lets go after a moment: the commit waits for it.
        Write(temp, "new");
        held = Hold(slot);
        CHECK(held != INVALID_HANDLE_VALUE);
        std::thread release([held] {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            CloseHandle(held);
        });
        Commit commit = CommitFile(temp, slot, saves);
        release.join();
        CHECK(commit.ok);
        CHECK(Read(slot) == "new");

        // It never lets go: the old save stays, and the new one is kept where the next write cannot overwrite it.
        Write(temp, "newer");
        held = Hold(slot);
        commit = CommitFile(temp, slot, saves);
        CloseHandle(held);
        CHECK(!commit.ok);
        CHECK(Read(slot) == "new");
        CHECK(!fs::exists(temp));
        fs::path kept;
        std::error_code error;
        for (fs::recursive_directory_iterator it(BackupRoot(saves) / "unsaved", error), end; !error && it != end;
            it.increment(error))
            if (it->path().filename() == "SLOT.DAT")
                kept = it->path();
        CHECK(Read(kept) == "newer");
        CHECK(!kept.empty() && commit.error.find(kept.string()) != std::string::npos);

        // A read-only save refuses at once: waiting would only freeze every save for 5 s.
        Write(temp, "read-only");
        SetFileAttributesW(slot.c_str(), FILE_ATTRIBUTE_READONLY);
        const auto start = std::chrono::steady_clock::now();
        const bool replaced = CommitFile(temp, slot, saves).ok; // through CommitFile: windows.h renames ReplaceFile
        const auto waited = std::chrono::steady_clock::now() - start;
        SetFileAttributesW(slot.c_str(), FILE_ATTRIBUTE_NORMAL);
        CHECK(replaced || waited < std::chrono::seconds(1));
        CHECK(Read(slot) == (replaced ? "read-only" : "new"));
        printf("Replace: a save held open is replaced once it is let go, or kept aside; a read-only one refuses at "
               "once\n");
    }
#endif

    void RunningChecks()
    {
        const fs::path saves = g_scratch / "running" / "saves";
        const fs::path global = saves / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        Write(global, "kept");
        CHECK(BackupFile(saves, global, "20261025-120000", false).ok);

        // The game's start deletes the temporaries a crash left, not a write still in flight.
        const fs::path stale = CreateTemp(global), fresh = CreateTemp(global);
        fs::last_write_time(stale, fs::file_time_type::clock::now() - std::chrono::minutes(2));
        CHECK(!GameRunning(saves));
        SetGameRunning(true, saves);
        CHECK(!fs::exists(stale) && fs::exists(fresh));
        fs::remove(fresh);
        CHECK(fs::exists(LockFile(saves)));
        CHECK(GameRunning(saves));
        Restore refused = RestoreBackup(saves, "20261025-120000");
        CHECK(!refused.ok && refused.error.find("running") != std::string::npos);
        CHECK(fs::exists(LockFile(saves))); // a refused restore leaves everything alone
        SetGameRunning(false, saves);
        CHECK(!GameRunning(saves) && !fs::exists(LockFile(saves)));
        CHECK(RestoreBackup(saves, "20261025-120000").ok);

        // A marker left by a game that crashed (a process that is gone) is dropped, not obeyed for ever.
        Write(LockFile(saves), "999999999\n");
        CHECK(!GameRunning(saves));
        CHECK(!fs::exists(LockFile(saves)));

        // Another copy's marker stays when this one stops; an unreadable marker is obeyed only while it is new.
        Write(LockFile(saves), "1\n");
        SetGameRunning(false, saves);
        CHECK(fs::exists(LockFile(saves)));
        // The launcher clears the marker of the game it started, and only that one.
        ClearGameRunning(2, saves);
        CHECK(fs::exists(LockFile(saves)));
        ClearGameRunning(1, saves);
        CHECK(!fs::exists(LockFile(saves)));
        Write(LockFile(saves), "");
        CHECK(GameRunning(saves));
        fs::last_write_time(LockFile(saves), fs::file_time_type::clock::now() - std::chrono::minutes(1));
        CHECK(!GameRunning(saves) && !fs::exists(LockFile(saves)));

        // The saves' lock, with no marker (a game between its lock and its marker, or a restore in another launcher):
        // a second taker, a restore and an import are refused and change nothing. A handle of its own is another
        // holder, as another process's is.
        const fs::path source = g_scratch / "running" / "import";
        Write(source / "saves" / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT", "imported");
        const std::size_t backups = List(saves).size();
        {
            SavesLock game;
            CHECK(game.Acquire(saves));
            SavesLock second;
            CHECK(!second.Acquire(saves));
            Restore restore = RestoreBackup(saves, "20261025-120000");
            CHECK(!restore.ok && restore.error.find("running") != std::string::npos);
            Restore import = ImportSaves(saves, {}, source);
            CHECK(!import.ok && import.error.find("running") != std::string::npos);
            CHECK(Read(global) == "kept" && List(saves).size() == backups);
            game.Release();
            CHECK(second.Acquire(saves));
        }
        // Released with its holder, and by the restore and the import once done.
        CHECK(ImportSaves(saves, {}, source).ok && Read(global) == "imported");
        CHECK(RestoreBackup(saves, "20261025-120000").ok && Read(global) == "kept");
        SavesLock after;
        CHECK(after.Acquire(saves));
        // Only another holder refuses: a storage without locks (Android's shared storage answers ENOSYS) does not.
#if defined(_WIN32)
        CHECK(LockRefused(ERROR_LOCK_VIOLATION) && !LockRefused(ERROR_NOT_SUPPORTED));
#else
        CHECK(LockRefused(EWOULDBLOCK) && LockRefused(EAGAIN));
        CHECK(!LockRefused(ENOSYS) && !LockRefused(EOPNOTSUPP) && !LockRefused(ENOLCK) && !LockRefused(EINVAL));
#endif
        printf("Running: restore refused while the game's marker is alive, dropped once it is gone; the saves' lock\n");
    }
}

int main()
{
    g_scratch = fs::temp_directory_path() / ("ArkeyanSavesTest-" + std::to_string(getpid()));
    fs::remove_all(g_scratch);
    fs::create_directories(g_scratch);

    AtomicChecks();
    EmptyChecks();
    ConcurrentChecks();
    RotationChecks();
    RestoreChecks();
#if defined(_WIN32)
    ReplaceChecks();
#else
    SafetyChecks();
    FullDiskChecks();
#endif
    FolderChecks();
    ImportChecks();
    WholeChecks();
    RunningChecks();

    fs::remove_all(g_scratch);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
