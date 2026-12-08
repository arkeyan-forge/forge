#include "juice_menu.h"
#include <algorithm>

namespace juicemenu
{
    namespace
    {
        constexpr uint32_t MaxDepth = 16, MaxListItems = 256;
        // A list keeps each player's focus apart: _hasFocus is a byte per player, _focusItem an item per player.
        constexpr int MaxPlayers = 4;
        constexpr float Canvas[2] = { 1280, 720 };
    }

    uint32_t Reader::MetaOf(uint32_t object) const { return classmeta::MetaOf(m_memory, object); }

    Reader::Field Reader::FieldOf(uint32_t meta, std::string_view name) const
    {
        return classmeta::FieldOf(m_memory, meta, name);
    }

    float Reader::Float(uint32_t address) const { return classmeta::Float(m_memory, address); }

    const Reader::ListLayout* Reader::List(uint32_t meta)
    {
        if (meta == 0 || classmeta::NameOf(m_memory, meta) != "igJuiceList")
            return nullptr;
        auto it = m_lists.find(meta);
        if (it == m_lists.end())
            it = m_lists
                     .emplace(meta, ListLayout{ FieldOf(meta, "_items"), FieldOf(meta, "_visibleItems"),
                                        FieldOf(meta, "_focusItem"), FieldOf(meta, "_hasFocus"),
                                        FieldOf(meta, "_rootPlaceable"), FieldOf(meta, "_scrollPlaceable") })
                     .first;
        const ListLayout& layout = it->second;
        const bool complete = layout.items.found && layout.visibleItems.found && layout.focusItem.found &&
                              layout.hasFocus.found && layout.rootPlaceable.found && layout.scrollPlaceable.found;
        return complete ? &layout : nullptr;
    }

    const Reader::ArrayLayout* Reader::Array(uint32_t meta)
    {
        if (meta == 0)
            return nullptr;
        auto it = m_arrays.find(meta);
        if (it == m_arrays.end())
            it = m_arrays.emplace(meta, ArrayLayout{ FieldOf(meta, "_count"), FieldOf(meta, "_data") }).first;
        return it->second.count.found && it->second.data.found ? &it->second : nullptr;
    }

    const Reader::ItemLayout* Reader::Item(uint32_t meta)
    {
        if (meta == 0)
            return nullptr;
        auto it = m_items.find(meta);
        if (it == m_items.end())
            it = m_items
                     .emplace(meta, ItemLayout{ FieldOf(meta, "_placeable"), FieldOf(meta, "_min"),
                                        FieldOf(meta, "_max"), FieldOf(meta, "_visible") })
                     .first;
        const ItemLayout& layout = it->second;
        return layout.placeable.found && layout.min.found && layout.max.found && layout.visible.found ? &layout
                                                                                                      : nullptr;
    }

    const Reader::PlaceableLayout* Reader::Placeable(uint32_t meta)
    {
        if (meta == 0)
            return nullptr;
        auto it = m_placeables.find(meta);
        if (it == m_placeables.end())
            it = m_placeables
                     .emplace(meta, PlaceableLayout{ FieldOf(meta, "_parent"), FieldOf(meta, "_position"),
                                        FieldOf(meta, "_pivot"), FieldOf(meta, "_scale"), FieldOf(meta, "_extent"),
                                        FieldOf(meta, "_alpha"), FieldOf(meta, "_finalHidden") })
                     .first;
        const PlaceableLayout& layout = it->second;
        const bool complete = layout.parent.found && layout.position.found && layout.pivot.found &&
                              layout.scale.found && layout.extent.found && layout.alpha.found &&
                              layout.finalHidden.found && layout.finalHidden.shift < 32;
        return complete ? &layout : nullptr;
    }

    // An igObjectList: its count, and its data (a memory reference: its size, then the pointer).
    uint32_t Reader::Count(uint32_t array, uint32_t& data)
    {
        data = 0;
        const ArrayLayout* layout = Array(MetaOf(array));
        if (layout == nullptr)
            return 0;
        const uint32_t count = m_memory.Word(array + layout->count.offset);
        data = m_memory.Word(array + layout->data.offset + 4);
        return count <= MaxListItems && data != 0 ? count : 0;
    }

    // No placeable from this one up is hidden by the engine or transparent.
    bool Reader::Shown(uint32_t placeable)
    {
        float alpha = 1;
        for (uint32_t depth = 0; placeable != 0 && depth < MaxDepth; ++depth)
        {
            const PlaceableLayout* layout = Placeable(MetaOf(placeable));
            if (layout == nullptr)
                return false;
            const uint32_t bits = m_memory.Word(placeable + layout->finalHidden.offset);
            if ((bits >> layout->finalHidden.shift) & 1)
                return false;
            alpha *= Float(placeable + layout->alpha.offset);
            placeable = m_memory.Word(placeable + layout->parent.offset);
        }
        return placeable == 0 && alpha > 0.01f;
    }

    // Each placeable maps its own space to its parent's: its pivot (a fraction of its extent) sits at its position,
    // scaled about it.
    void Reader::ToCanvas(uint32_t placeable, float& x, float& y)
    {
        for (uint32_t depth = 0; placeable != 0 && depth < MaxDepth; ++depth)
        {
            const PlaceableLayout* layout = Placeable(MetaOf(placeable));
            if (layout == nullptr)
                return;
            const uint32_t position = placeable + layout->position.offset, pivot = placeable + layout->pivot.offset,
                           scale = placeable + layout->scale.offset, extent = placeable + layout->extent.offset;
            x = Float(position) + (x - Float(pivot) * Float(extent)) * Float(scale);
            y = Float(position + 4) + (y - Float(pivot + 4) * Float(extent + 4)) * Float(scale + 4);
            placeable = m_memory.Word(placeable + layout->parent.offset);
        }
    }

    bool Reader::Page(uint32_t list, Menu& menu)
    {
        const ListLayout* layout = List(MetaOf(list));
        if (layout == nullptr)
            return false;
        int player = 0;
        for (const uint32_t hasFocus = list + layout->hasFocus.offset; player < MaxPlayers; ++player)
            if (((m_memory.Word((hasFocus + player) & ~3u) >> (24 - 8 * ((hasFocus + player) & 3))) & 0xFF) != 0)
                break;
        if (player == MaxPlayers)
            return false;
        uint32_t data = 0, visibleData = 0;
        const uint32_t count = Count(m_memory.Word(list + layout->items.offset), data);
        if (count == 0 || !Shown(m_memory.Word(list + layout->rootPlaceable.offset)))
            return false;
        const uint32_t visible = Count(m_memory.Word(list + layout->visibleItems.offset), visibleData);
        const uint32_t scroll = m_memory.Word(list + layout->scrollPlaceable.offset);

        size_t boxes = 0;
        for (uint32_t i = 0; i < count && boxes < MaxItems; ++i)
        {
            const uint32_t item = m_memory.Word(data + 4 * i);
            const ItemLayout* itemLayout = Item(MetaOf(item));
            if (itemLayout == nullptr)
                continue;
            const uint32_t shown = item + itemLayout->visible.offset;
            if (((m_memory.Word(shown & ~3u) >> (24 - 8 * (shown & 3))) & 0xFF) == 0)
                continue;
            float left = Float(item + itemLayout->min.offset), top = Float(item + itemLayout->min.offset + 4);
            float right = Float(item + itemLayout->max.offset), bottom = Float(item + itemLayout->max.offset + 4);
            ToCanvas(scroll, left, top);
            ToCanvas(scroll, right, bottom);
            alchemymenu::Item& box = menu.items[boxes];
            box.id = item;
            box.left = std::min(left, right);
            box.top = std::min(top, bottom);
            box.width = std::max(left, right) - box.left;
            box.height = std::max(top, bottom) - box.top;
            // Items scrolled off the canvas are not targets.
            if (box.width > 0 && box.height > 0 && box.left + box.width > 0 && box.left < Canvas[0] &&
                box.top + box.height > 0 && box.top < Canvas[1])
                boxes++;
        }
        menu.list = list;
        menu.page.handle = list;
        menu.player = player;
        menu.page.focused = m_memory.Word(list + layout->focusItem.offset + 4 * uint32_t(player));
        menu.page.scrolls = visible < count;
        menu.page.items = std::span<const alchemymenu::Item>(menu.items.data(), boxes);
        return true;
    }

    std::vector<uint32_t> Reader::ListVtables(uint32_t begin, uint32_t end) const
    {
        return classmeta::Vtables(m_memory, begin, end, "igJuiceList");
    }

    bool Reader::Read(std::span<const uint32_t> lists, Menu& menu)
    {
        std::vector<uint32_t> shown;
        uint32_t newest = 0;
        for (const uint32_t list : lists)
        {
            Menu candidate;
            if (!Page(list, candidate))
                continue;
            shown.push_back(list);
            if (std::find(m_shown.begin(), m_shown.end(), list) == m_shown.end())
                newest = list;
        }
        m_shown = shown;
        if (newest != 0)
            m_current = newest;
        else if (std::find(shown.begin(), shown.end(), m_current) == shown.end())
            m_current = shown.empty() ? 0 : shown.front();
        return m_current != 0 && Page(m_current, menu);
    }
}
