#pragma once

#include <algorithm>
#include <cstdint>

// [<game>] cheats' Alchemy rules (docs/runtime/host/cheats.md): which calls a cheat changes, without game data.
namespace alchemy
{
    // "Invincible": the game's own god mode, which keeps the whole heroes' team from a hit, for a player's Skylander or
    // vehicle only. A hero's minions are in that team, and the game kills the oldest to make room for the next: kept
    // alive, they fill the hero's memory until the game stops.
    inline bool GodMode(bool invincible, bool hasPlayer, bool playerVehicle)
    {
        return invincible && (hasPlayer || playerVehicle);
    }

    // The player stat change every gain and every purchase goes through (GAME_HOOK_PlayerStatChange): `stat` the stat's
    // index, `mode` 0 adds `amount`, 1 sets it (a figure's gold loaded), 2 and 3 clamp. "Infinite gold" zeroes a
    // negative add to the gold stat (a purchase), then sets the gold stat to the game's cap after any change of it.
    constexpr uint32_t StatAdd = 0;
    constexpr uint32_t StatSet = 1;

    inline bool KeepGold(uint32_t stat, uint32_t mode, double amount, uint32_t goldStat)
    {
        return stat == goldStat && mode == StatAdd && amount < 0;
    }

    inline bool FillGold(uint32_t stat, uint32_t goldStat) { return stat == goldStat; }

    // The XP and gold multiplier: a gain (a positive add) of the XP or the gold stat, times its factor (XP 0: the
    // XP lock).
    inline double Multiplied(uint32_t stat, uint32_t mode, double amount, uint32_t xpStat, uint32_t goldStat,
        uint32_t xpFactor, uint32_t goldFactor)
    {
        if ((stat != xpStat && stat != goldStat) || mode != StatAdd || amount <= 0)
            return amount;
        return amount * (stat == xpStat ? xpFactor : goldFactor);
    }

    // Revive: the portal's Load step sends a Skylander put back to "Dead" when Swap Force's character is neither kept
    // alive nor has health left, or when SuperChargers' and Imaginators' health fraction is within 5e-7 of 0.
    inline bool OutOfHealth(bool alive, int32_t health) { return !alive && health <= 0; }
    inline bool OutOfHealth(float fraction) { return fraction <= 5e-7f && fraction >= -5e-7f; }
    // The XP and gold multiplier where the disc's scripts award them (Giants, Trap Team), seen from the script variables
    // they read and write. Gold: the award macro binds its "amount" to the gain, then adds it to the player's "loot
    // collected" tally before it adds it to the figure's saved gold: at that tally write the gain is known, and the macro
    // goes on with the multiplied "amount". XP: the award macro multiplies its "amount" by the Skylander's "exp value"
    // (1.0): the write of "amount" after a read of "exp value" is that product.
    class ScriptAwards
    {
    public:
        enum class Name
        {
            Other,
            Amount,
            LootCollected,
            ExpValue,
        };

        // What a write changes: the value to write, and for the gold tally the award's "amount" record and its new
        // value (record 0: none).
        struct Write
        {
            int32_t value = 0;
            uint32_t amountRecord = 0;
            int32_t amount = 0;
        };

        void Read(Name name)
        {
            if (name == Name::ExpValue)
                m_expRead = true;
        }

        Write Written(Name name, uint32_t record, int32_t old, int32_t value, uint32_t xpFactor, uint32_t goldFactor)
        {
            Write write{ value };
            const bool expRead = m_expRead;
            m_expRead = false;
            m_sinceAmount++;
            if (name == Name::Amount)
            {
                if (expRead && value > 0)
                    write.value = Times(value, xpFactor);
                m_amountRecord = record;
                m_amount = write.value;
                m_sinceAmount = 0;
            }
            else if (name == Name::LootCollected && m_sinceAmount <= MaxWritesToTally && m_amount > 0 &&
                     int64_t(value) - old == m_amount)
            {
                write.amount = Times(m_amount, goldFactor);
                write.amountRecord = m_amountRecord;
                write.value = int32_t(std::min<int64_t>(int64_t(old) + write.amount, INT32_MAX));
                m_amountRecord = 0;
                m_amount = 0;
            }
            return write;
        }

    private:
        // Giants rounds "amount" through a macro of its own between the two writes; Trap Team writes the tally next.
        static constexpr uint32_t MaxWritesToTally = 64;

        static int32_t Times(int32_t value, uint32_t factor)
        {
            return int32_t(std::min<int64_t>(int64_t(value) * factor, INT32_MAX));
        }

        bool m_expRead = false;
        uint32_t m_amountRecord = 0, m_sinceAmount = MaxWritesToTally + 1;
        int32_t m_amount = 0;
    };

    // A script wrote `record` (`old` its value before): the multiplier's step (engines/alchemy/cheats.cpp).
    void ScriptValueWritten(uint32_t record, uint32_t old);
}
