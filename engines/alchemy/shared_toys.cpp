// The shared collection (host/shared_collection.h) for the games whose save keeps one collectible tracker per toy
// [SwapForce] [SuperChargers] [Imaginators]: once the game has its collection from a slot's save (Swap Force at the
// slot's load end and each zone, the others at each zone a slot enters), each shared toy marks its tracker collected, as the save's own bit
// would (toy_trackers.h picks the tracker the game would). The trackers, their
// toy and variant are found by their reflection names (class_meta.h). Toys the game does not know have no tracker and
// are left.
#include "class_meta.h"
#include "game.h"
#include "game_hooks.h"
#include "host/shared_collection.h"
#include "memory.h"
#include "shared_toys.h"
#include "toy_trackers.h"
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>
#include <cstdio>
#include <string_view>
#include <vector>

#if defined(GAME_SHARED_TOYS)
namespace
{
    class ToyMemory final : public classmeta::Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            return Ok(address, 4) && (address & 3) == 0 ? g_memory.Read<uint32_t>(address) : 0;
        }
        std::string_view Text(uint32_t address) const override
        {
            if (!Ok(address, MaxText))
                return {};
            const char* chars = static_cast<const char*>(g_memory.Translate(address));
            const size_t length = strnlen(chars, MaxText);
            return length < MaxText ? std::string_view(chars, length) : std::string_view();
        }
        uint8_t Byte(uint32_t address) const { return Ok(address, 1) ? g_memory.Read<uint8_t>(address) : 0; }

    private:
        static constexpr uint32_t MaxText = 128;
        static bool Ok(uint32_t address, uint32_t size)
        {
            return address >= 0x10000 && uint64_t(address) + size <= 0x100000000ull;
        }
    };

    struct Found
    {
        uint32_t address, collected;
        alchemy::Tracker tracker;
    };

    uint32_t FieldWord(const ToyMemory& m, uint32_t object, std::string_view name, bool* found = nullptr)
    {
        const classmeta::Field field = classmeta::FieldOf(m, classmeta::MetaOf(m, object), name);
        if (found != nullptr)
            *found = field.found;
        return field.found ? m.Word(object + field.offset) : 0;
    }

#if defined(GAME_SHARED_COMBINATIONS)
    // Every pair of a shared top and a shared bottom: played, in the played and the recent masks (igBitMask: _data a
    // size and a pointer, _bitCount), as the portal marks a pair it sees [V]. How many were new.
    int ShareCombinations(const ToyMemory& m, uint32_t system, const std::vector<collection::Figure>& figures)
    {
        int added = 0;
        for (const std::string_view name : { "_playedCombinationsBitMask", "_recentPlayedCombinations" })
        {
            const uint32_t mask = FieldWord(m, system, name);
            const classmeta::Field data = classmeta::FieldOf(m, classmeta::MetaOf(m, mask), "_data");
            const uint32_t bits = FieldWord(m, mask, "_bitCount");
            const uint32_t words = data.found ? m.Word(mask + data.offset + 4) : 0;
            if (words == 0 || bits < 256 || m.Word(mask + data.offset) < 32)
                continue;
            for (const collection::Figure& top : figures)
                for (const collection::Figure& bottom : figures)
                {
                    const int bit = alchemy::CombinationBit(top.type, bottom.type);
                    if (bit < 0)
                        continue;
                    const uint32_t word = words + 4 * uint32_t(bit / 32), flag = 1u << (bit % 32);
                    const uint32_t value = g_memory.Read<uint32_t>(word);
                    if ((value & flag) != 0)
                        continue;
                    g_memory.Write<uint32_t>(word, value | flag);
                    if (name == "_playedCombinationsBitMask")
                        ++added;
                }
        }
        return added;
    }
#endif

    // Every toy tracker of the collectible system: those with a toy (_toyData, a handle to the toy's data, whose
    // _toyId is the toy type) and a variant (_variantIdentifier, null for any).
    std::vector<Found> ToyTrackers(const ToyMemory& m, uint32_t system)
    {
        std::vector<Found> found;
        const uint32_t byType = FieldWord(m, system, "_collectiblesByType");
        if (byType == 0)
            return found;
        for (uint32_t type = 0; type < game::CollectibleTypes; ++type)
        {
            const uint32_t count = m.Word(byType + 12 * type), list = m.Word(byType + 12 * type + 8);
            for (uint32_t i = 0; i < count && i < 4096 && list != 0; ++i)
            {
                const uint32_t tracker = m.Word(list + 4 * i);
                const uint32_t meta = classmeta::MetaOf(m, tracker);
                const classmeta::Field toyData = classmeta::FieldOf(m, meta, "_toyData");
                const classmeta::Field variant = classmeta::FieldOf(m, meta, "_variantIdentifier");
                const classmeta::Field collected = classmeta::FieldOf(m, meta, "_collected");
                if (!toyData.found || !variant.found || !collected.found)
                    continue;
                // A handle still to be resolved (its flags 0x01800000) is skipped: loaded toys have theirs resolved.
                const uint32_t handle = m.Word(tracker + toyData.offset);
                if (handle == 0 || (m.Word(handle) & 0x01800000) != 0)
                    continue;
                bool hasId = false;
                const uint32_t toyId = FieldWord(m, m.Word(handle + 0x14), "_toyId", &hasId);
                if (!hasId)
                    continue;
                Found entry{ tracker, tracker + collected.offset, {} };
                entry.tracker.toyType = toyId;
                const uint32_t id = m.Word(tracker + variant.offset);
                entry.tracker.anyVariant = id == 0;
                if (id != 0)
                {
                    const uint32_t idMeta = classmeta::MetaOf(m, id);
                    const auto at = [&](std::string_view name) {
                        const classmeta::Field field = classmeta::FieldOf(m, idMeta, name);
                        return field.found ? id + field.offset : 0;
                    };
                    entry.tracker.variant.deco = int32_t(m.Word(at("_decoId")));
                    entry.tracker.variant.year = int32_t(m.Word(at("_yearCode")));
                    entry.tracker.variant.flags[0] = m.Byte(at("_lightCoreFlag"));
                    entry.tracker.variant.flags[1] = m.Byte(at("_fullAltDecoFlag"));
                    entry.tracker.variant.flags[2] = m.Byte(at("_wowPowFlag"));
                }
                found.push_back(entry);
            }
        }
        return found;
    }
}

#if defined(GAME_FUNC_Tracker_SetCollected)
PPC_EXTERN_FUNC(GAME_FUNC_Tracker_SetCollected);
#endif

int alchemy::ShareToys(PPCContext& ctx, uint8_t* base, uint32_t system)
{
    if (!sharedcollection::Enabled() || system == 0)
        return 0;
    const ToyMemory m;
    const std::vector<Found> trackers = ToyTrackers(m, system);
    std::vector<alchemy::Tracker> plain;
    plain.reserve(trackers.size());
    for (const Found& found : trackers)
        plain.push_back(found.tracker);

    int marked = 0;
    const PPCRegister r3 = ctx.r3, r4 = ctx.r4, r5 = ctx.r5, r6 = ctx.r6;
    const std::vector<collection::Figure> figures = sharedcollection::Figures();
    for (const collection::Figure& figure : figures)
    {
        const int index = alchemy::PickTracker(plain, figure.type, figure.variant, game::SharedToysPlainYear);
        if (index < 0 || m.Byte(trackers[size_t(index)].collected) != 0)
            continue;
#if defined(GAME_FUNC_Tracker_SetCollected)
        ctx.r3.u64 = trackers[size_t(index)].address;
        ctx.r4.u64 = 1;
        ctx.r5.u64 = game::SetCollectedPlayer; // as the save's load passes
        ctx.r6.u64 = game::SetCollectedNotify;
        GAME_FUNC_Tracker_SetCollected(ctx, base);
#else
        g_memory.Write<uint8_t>(trackers[size_t(index)].collected, 1);
#endif
        ++marked;
    }
    int combinations = 0;
#if defined(GAME_SHARED_COMBINATIONS)
    combinations = ShareCombinations(m, system, figures);
#endif
#if defined(GAME_SHARED_TOYS_SAVE_OPTIONS)
    if (marked + combinations > 0)
    {
        ctx.r3.u64 = game::SaveStorage;
        ctx.r4.u64 = 1;
        PPC_CALL_INDIRECT_FUNC(PPC_LOAD_U32(PPC_LOAD_U32(game::SaveStorage) + game::SaveOptionsSlot));
    }
#endif
    ctx.r3 = r3;
    ctx.r4 = r4;
    ctx.r5 = r5;
    ctx.r6 = r6;
    if (combinations > 0)
        fprintf(stderr, "[collection] shared collection: %d combination(s) added to this save\n", combinations);
    sharedcollection::Report(marked);
    return marked;
}

#endif
