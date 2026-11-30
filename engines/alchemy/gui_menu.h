#pragma once

// The pointer's view of the Gui menus (SuperChargers on; docs/runtime/xbox360/input.md, "Gui menus"), the Juice menus'
// successor: the page on screen, its items' boxes on the 1280x720 canvas and the focused one. Every screen is a project
// (igGuiProject) of the Gui context (igGuiContext), highest priority first; a project is a tree of placeables
// (igGuiPlaceable). A menu is the first project whose focus (player 1's `_focusPlaceable`) is set and shown; its items
// are the focused placeable's siblings that have a behaviour (the game's class that makes a placeable a button: a
// difficulty card, each pause menu option its own); an item mostly off the canvas makes the page a carousel (the pause
// menu scrolls its options to the focus). Where a placeable sits on the canvas, after its anchors, animations and the
// 1920x1080 art's scaling, is in its `_state` (not in the metadata): a 2D transform and the placeable's size in canvas
// pixels. Fields are found by name (class_meta.h), so no game address is needed. Plain C++ over a Memory:
// ArkeyanGuiMenuTest runs it on a fake one.
#include "class_meta.h"
#include "menu_pointer.h"
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace guimenu
{
    using Memory = classmeta::Memory;

    constexpr size_t MaxItems = 32;

    // The page on screen.
    struct Menu
    {
        uint32_t project = 0; // the igGuiProject
        alchemymenu::Page page;
        std::array<alchemymenu::Item, MaxItems> items;
    };

    class Reader
    {
    public:
        explicit Reader(const Memory& memory) : m_memory(memory) {}

        // The vtables of igGuiContext in the image's words [begin, end); empty until the game has registered its classes.
        std::vector<uint32_t> ContextVtables(uint32_t begin, uint32_t end) const;
        // The projects `context` holds: 0 for a context the game does not use, or an object that is not a context.
        uint32_t Projects(uint32_t context);
        // The menu on screen in `context`, false when none.
        bool Read(uint32_t context, Menu& menu);

    private:
        using Field = classmeta::Field;
        struct PlaceableLayout
        {
            Field parent, children, alpha, finalHidden, behavior, state;
        };

        // The field of that name in the object's class, looked up once per class.
        Field CachedField(std::unordered_map<uint32_t, Field>& cache, uint32_t meta, std::string_view name) const;
        // An igObjectList (or table): how many, and where its entries are.
        uint32_t Count(uint32_t list, uint32_t& data);
        const PlaceableLayout* Placeable(uint32_t placeable);
        // No placeable from this one up is hidden by the engine or transparent.
        bool Shown(uint32_t placeable);
        // The placeable has a behaviour: a button of the menu, not a picture.
        bool HasBehavior(uint32_t placeable);
        // The placeable's box on the canvas, false when it has no placement yet.
        bool Box(uint32_t placeable, alchemymenu::Item& item);

        const Memory& m_memory;
        std::unordered_map<uint32_t, PlaceableLayout> m_placeables;
        std::unordered_map<uint32_t, Field> m_counts, m_datas, m_projects, m_focuses;
    };
}

// The game's side (gui_pointer.cpp): a game with Gui menus calls Start once at startup and gives MenuOpen to its adapter
// (game::Adapter::MenuOpen).
namespace guimenu
{
    // Reads the menus on a thread of its own and drives the focus from the pointer (alchemymenu::Driver).
    void Start();
    // A page is on screen (kept a moment across a change of page).
    bool MenuOpen();
}
