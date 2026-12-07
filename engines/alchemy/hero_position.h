#pragma once

// The player's hero and where it is in the world, for scripted runs that steer it (ARKEYAN_HERO_POSITION,
// docs/porting/debugging.md; tools/regress/playthrough.py). Every actor of a level has a tfbActorInfo, whose fields
// class_meta.h finds by name: `_name`, `_activityState`, `_currentMatrix` (the position, then the angles). A Skylander's
// is named after its toy type, "<three digits>_<name>" ("014_..."), as are its weapons, its props, its unused copies
// and some of the level's own actors ("213_..."); only the one in play has activity state 0 (Giants' tutorial: 1 of
// 1311 actors). Plain C++ over a classmeta::Memory, which the tests fake.
#include "class_meta.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string_view>
#include <vector>

namespace heroposition
{
    inline constexpr std::string_view ActorClass = "tfbActorInfo";

    struct Fields
    {
        uint32_t name = 0, activity = 0, position = 0;
        bool found = false;
    };

    struct Position
    {
        float x = 0, y = 0, z = 0;
    };

    // The actor class's fields, read from the class metadata of one of its objects.
    inline Fields FieldsOf(const classmeta::Memory& memory, uint32_t actor)
    {
        const uint32_t meta = classmeta::MetaOf(memory, actor);
        const classmeta::Field name = classmeta::FieldOf(memory, meta, "_name");
        const classmeta::Field activity = classmeta::FieldOf(memory, meta, "_activityState");
        const classmeta::Field position = classmeta::FieldOf(memory, meta, "_currentMatrix");
        return { name.offset, activity.offset, position.offset, name.found && activity.found && position.found };
    }

    inline bool IsFigureName(std::string_view name)
    {
        return name.size() > 4 &&
               std::all_of(name.begin(), name.begin() + 3, [](char c) { return std::isdigit(uint8_t(c)); }) &&
               name[3] == '_';
    }

    // `object` is a hero: one of the actor class's `vtables`, a figure's name, in play.
    inline bool IsHero(
        const classmeta::Memory& memory, uint32_t object, const std::vector<uint32_t>& vtables, const Fields& fields)
    {
        return fields.found && std::find(vtables.begin(), vtables.end(), memory.Word(object)) != vtables.end() &&
               memory.Word(object + fields.activity) == 0 &&
               IsFigureName(memory.Text(memory.Word(object + fields.name) & ~1u));
    }

    inline Position Of(const classmeta::Memory& memory, uint32_t hero, const Fields& fields)
    {
        return { classmeta::Float(memory, hero + fields.position), classmeta::Float(memory, hero + fields.position + 4),
            classmeta::Float(memory, hero + fields.position + 8) };
    }
}
