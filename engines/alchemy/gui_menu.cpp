#include "gui_menu.h"
#include <algorithm>
#include <cmath>

namespace guimenu
{
    namespace
    {
        constexpr uint32_t MaxDepth = 16, MaxEntries = 256;
        constexpr float Canvas[2] = { 1280, 720 };
        // A placeable's `_state` (SuperChargers' layout): the transform's x axis at +0, its y axis at +0x10 (the
        // rotation and scale of the placeable and all above it), the placeable's top left at +0x30, its size at +0x4C,
        // in canvas pixels.
        constexpr uint32_t StateAxisX = 0, StateAxisY = 0x10, StateOrigin = 0x30, StateSize = 0x4C;
    }

    Reader::Field Reader::CachedField(
        std::unordered_map<uint32_t, Field>& cache, uint32_t meta, std::string_view name) const
    {
        auto it = cache.find(meta);
        if (it == cache.end())
            it = cache.emplace(meta, classmeta::FieldOf(m_memory, meta, name)).first;
        return it->second;
    }

    std::vector<uint32_t> Reader::ContextVtables(uint32_t begin, uint32_t end) const
    {
        return classmeta::Vtables(m_memory, begin, end, "igGuiContext");
    }

    uint32_t Reader::Count(uint32_t list, uint32_t& data)
    {
        data = 0;
        const uint32_t meta = classmeta::MetaOf(m_memory, list);
        if (meta == 0)
            return 0;
        const Field count = CachedField(m_counts, meta, "_count"), dataField = CachedField(m_datas, meta, "_data");
        if (!count.found || !dataField.found)
            return 0;
        // The data is a memory reference: its size, then the pointer.
        const uint32_t n = m_memory.Word(list + count.offset);
        data = m_memory.Word(list + dataField.offset + 4);
        return n <= MaxEntries && data != 0 ? n : 0;
    }

    uint32_t Reader::Projects(uint32_t context)
    {
        const uint32_t meta = classmeta::MetaOf(m_memory, context);
        if (classmeta::NameOf(m_memory, meta) != "igGuiContext")
            return 0;
        const Field projects = CachedField(m_projects, meta, "_projects");
        uint32_t data = 0;
        return projects.found ? Count(m_memory.Word(context + projects.offset), data) : 0;
    }

    const Reader::PlaceableLayout* Reader::Placeable(uint32_t placeable)
    {
        const uint32_t meta = classmeta::MetaOf(m_memory, placeable);
        if (meta == 0)
            return nullptr;
        auto it = m_placeables.find(meta);
        if (it == m_placeables.end())
        {
            const auto field = [&](std::string_view name) { return classmeta::FieldOf(m_memory, meta, name); };
            it = m_placeables
                     .emplace(meta, PlaceableLayout{ field("_parent"), field("_children"), field("_alpha"),
                                        field("_finalHidden"), field("_behavior"), field("_state") })
                     .first;
        }
        const PlaceableLayout& layout = it->second;
        const bool complete = layout.parent.found && layout.children.found && layout.alpha.found &&
                              layout.finalHidden.found && layout.finalHidden.shift < 32 && layout.behavior.found &&
                              layout.state.found;
        return complete ? &layout : nullptr;
    }

    bool Reader::Shown(uint32_t placeable)
    {
        float alpha = 1;
        for (uint32_t depth = 0; placeable != 0 && depth < MaxDepth; ++depth)
        {
            const PlaceableLayout* layout = Placeable(placeable);
            if (layout == nullptr || classmeta::Bit(m_memory, placeable, layout->finalHidden))
                return false;
            alpha *= classmeta::Float(m_memory, placeable + layout->alpha.offset);
            placeable = m_memory.Word(placeable + layout->parent.offset);
        }
        return placeable == 0 && alpha > 0.01f;
    }

    bool Reader::HasBehavior(uint32_t placeable)
    {
        const PlaceableLayout* layout = Placeable(placeable);
        return layout != nullptr &&
               classmeta::MetaOf(m_memory, m_memory.Word(placeable + layout->behavior.offset)) != 0;
    }

    bool Reader::Box(uint32_t placeable, alchemymenu::Item& item)
    {
        const PlaceableLayout* layout = Placeable(placeable);
        const uint32_t state = layout != nullptr ? m_memory.Word(placeable + layout->state.offset) : 0;
        if (state == 0 || (state & 3) != 0)
            return false;
        const auto at = [&](uint32_t offset) { return classmeta::Float(m_memory, state + offset); };
        const float ax = at(StateAxisX), ay = at(StateAxisX + 4), bx = at(StateAxisY), by = at(StateAxisY + 4);
        const float x = at(StateOrigin), y = at(StateOrigin + 4), width = at(StateSize), height = at(StateSize + 4);
        const float xs[] = { x, x + width * ax, x + height * bx, x + width * ax + height * bx };
        const float ys[] = { y, y + width * ay, y + height * by, y + width * ay + height * by };
        const auto [left, right] = std::minmax_element(std::begin(xs), std::end(xs));
        const auto [top, bottom] = std::minmax_element(std::begin(ys), std::end(ys));
        item.id = placeable;
        item.left = *left;
        item.top = *top;
        item.width = *right - *left;
        item.height = *bottom - *top;
        return std::isfinite(item.width) && std::isfinite(item.height) && item.width > 0 && item.height > 0;
    }

    bool Reader::Read(uint32_t context, Menu& menu)
    {
        const uint32_t meta = classmeta::MetaOf(m_memory, context);
        if (classmeta::NameOf(m_memory, meta) != "igGuiContext")
            return false;
        const Field projectsField = CachedField(m_projects, meta, "_projects");
        uint32_t projects = 0;
        const uint32_t count = projectsField.found ? Count(m_memory.Word(context + projectsField.offset), projects) : 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t project = m_memory.Word(projects + 4 * i);
            const Field focusField = CachedField(m_focuses, classmeta::MetaOf(m_memory, project), "_focusPlaceable");
            const uint32_t focus = focusField.found ? m_memory.Word(project + focusField.offset) : 0;
            if (focus == 0 || !Shown(focus))
                continue;
            // The menu: the focused placeable and its siblings of the same kind.
            const PlaceableLayout* layout = Placeable(focus);
            const uint32_t parent = m_memory.Word(focus + layout->parent.offset);
            const PlaceableLayout* parentLayout = parent != 0 ? Placeable(parent) : nullptr;
            uint32_t data = 0;
            const uint32_t siblings =
                parentLayout != nullptr ? Count(m_memory.Word(parent + parentLayout->children.offset), data) : 0;
            size_t boxes = 0;
            bool scrolls = false;
            for (uint32_t j = 0; j < siblings && boxes < MaxItems; ++j)
            {
                const uint32_t sibling = m_memory.Word(data + 4 * j);
                alchemymenu::Item& item = menu.items[boxes];
                if ((sibling != focus && !HasBehavior(sibling)) || !Shown(sibling) || !Box(sibling, item))
                    continue;
                // An item mostly off the canvas: a carousel (the pause menu), whose items follow the focus.
                const float shownWidth = std::min(item.left + item.width, Canvas[0]) - std::max(item.left, 0.0f);
                const float shownHeight = std::min(item.top + item.height, Canvas[1]) - std::max(item.top, 0.0f);
                scrolls = scrolls || shownWidth < item.width / 2 || shownHeight < item.height / 2;
                if (shownWidth > 0 && shownHeight > 0)
                    boxes++;
            }
            if (siblings == 0 && Box(focus, menu.items[0]))
                boxes = 1;
            menu.project = project;
            menu.page.handle = parent != 0 ? parent : focus;
            menu.page.focused = focus;
            menu.page.scrolls = scrolls;
            menu.page.turns = false;
            menu.page.items = std::span<const alchemymenu::Item>(menu.items.data(), boxes);
            return true;
        }
        return false;
    }
}
