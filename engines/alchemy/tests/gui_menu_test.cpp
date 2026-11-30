// The Gui menus as the pointer reads them (engines/alchemy/gui_menu.h), on a fake guest memory laid out as
// SuperChargers': the class metadata and getMeta, the context and its projects by priority, a project's focus, the
// focused placeable's siblings and their placement in `_state`, hidden and transparent placeables, pictures beside the
// buttons, the pause menu's carousel. No game data: ./ArkeyanGuiMenuTest
#include "gui_menu.h"
#include <bit>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace guimenu;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    bool Near(float a, float b) { return std::fabs(a - b) < 0.05f; }

    class FakeMemory final : public Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            const auto it = m_words.find(address);
            return it == m_words.end() ? 0 : it->second;
        }
        std::string_view Text(uint32_t address) const override
        {
            const auto it = m_texts.find(address);
            return it == m_texts.end() ? std::string_view() : std::string_view(it->second);
        }

        void Set(uint32_t address, uint32_t value) { m_words[address] = value; }
        void SetFloat(uint32_t address, float value) { Set(address, std::bit_cast<uint32_t>(value)); }
        uint32_t Alloc(uint32_t bytes)
        {
            const uint32_t address = m_next;
            m_next += (bytes + 15) & ~15u;
            return address;
        }
        uint32_t String(const std::string& text)
        {
            const uint32_t address = Alloc(uint32_t(text.size()) + 1);
            m_texts[address] = text;
            return address;
        }

        // A class: its metadata (name at +8, the field list's data at +0x14, its size in bytes just before), the
        // global holding it, getMeta in the code ("lis r11; lwz r3,lo(r11); blr") and a vtable whose first entry is it.
        struct FieldSpec
        {
            const char* name;
            uint32_t offset, shift;
        };
        uint32_t Class(const char* name, std::vector<FieldSpec> fields)
        {
            const uint32_t meta = Alloc(0x60);
            Set(meta + 8, String(name));
            const uint32_t data = Alloc(4 + 4 * uint32_t(fields.size())) + 4;
            Set(data - 4, 4 * uint32_t(fields.size()));
            Set(meta + 0x14, data);
            for (size_t i = 0; i < fields.size(); ++i)
            {
                const uint32_t field = Alloc(0x30);
                Set(field + 0x10, fields[i].offset << 16);
                Set(field + 0x1C, String(fields[i].name));
                Set(field + 0x28, fields[i].shift);
                Set(data + 4 * uint32_t(i), field);
            }
            const uint32_t global = 0x83120000 + 4 * m_classes;
            Set(global, meta);
            const uint32_t code = 0x82800000 + 16 * m_classes;
            const uint32_t high = (global + 0x8000) >> 16;
            const int16_t low = int16_t(global & 0xFFFF);
            Set(code, 0x3D600000 | high);                         // lis r11,high
            Set(code + 4, 0x806B0000 | uint16_t(low));            // lwz r3,low(r11)
            Set(code + 8, 0x4E800020);                            // blr
            const uint32_t vtable = 0x82070000 + 0x40 * m_classes; // in the image's data
            Set(vtable, code);
            m_classes++;
            return vtable;
        }
        uint32_t Object(uint32_t vtable, uint32_t bytes)
        {
            const uint32_t object = Alloc(bytes);
            Set(object, vtable);
            return object;
        }

    private:
        std::map<uint32_t, uint32_t> m_words;
        std::map<uint32_t, std::string> m_texts;
        uint32_t m_next = 0xA6000000;
        uint32_t m_classes = 0;
    };

    // SuperChargers' offsets (read from its metadata); the reader finds them by name.
    struct World
    {
        FakeMemory memory;
        uint32_t contextClass, projectListClass, projectClass, placeableClass, tableClass, optionClass, otherClass,
            quitClass;
        uint32_t context, projects;
        std::vector<uint32_t> projectList;

        World()
        {
            contextClass = memory.Class("igGuiContext", { { "_projects", 0x38, 0 } });
            projectListClass = memory.Class("igGuiProjectList", { { "_count", 8, 0 }, { "_data", 0x10, 0 } });
            projectClass = memory.Class("igGuiProject", { { "_rootPlaceable", 8, 0 }, { "_focusPlaceable", 0x38, 0 } });
            placeableClass = memory.Class("igGuiPlaceable",
                { { "_parent", 0x24, 0 }, { "_children", 0x28, 0 }, { "_alpha", 0xA0, 0 }, { "_hidden", 8, 8 },
                    { "_finalHidden", 8, 11 }, { "_behavior", 0xA4, 0 }, { "_state", 0xB0, 0 } });
            tableClass = memory.Class("igGuiPlaceableTable", { { "_count", 8, 0 }, { "_data", 0x10, 0 } });
            optionClass = memory.Class("CGuiBehaviorPauseMenuDifficultyOption", {});
            otherClass = memory.Class("CGuiBehaviorPauseMenuOptionOpenMenu", {});
            quitClass = memory.Class("CGuiBehaviorPauseMenuOptionQuit", {});
            context = memory.Object(contextClass, 0x220);
            projects = memory.Object(projectListClass, 0x18);
            memory.Set(context + 0x38, projects);
        }

        uint32_t Table(const std::vector<uint32_t>& entries)
        {
            const uint32_t table = memory.Object(tableClass, 0x18);
            const uint32_t data = memory.Alloc(4 * uint32_t(entries.size()) + 4);
            for (size_t i = 0; i < entries.size(); ++i)
                memory.Set(data + 4 * uint32_t(i), entries[i]);
            memory.Set(table + 8, uint32_t(entries.size()));
            memory.Set(table + 0x10, 4 * uint32_t(entries.size())); // the memory reference: its size, then the data
            memory.Set(table + 0x14, data);
            return table;
        }

        // A placeable under `parent`, placed on the canvas at x/y, `width` x `height`, scaled and turned by `degrees`.
        uint32_t Placeable(uint32_t parent, float x, float y, float width, float height, float scale = 1,
            float degrees = 0, uint32_t behaviorClass = 0)
        {
            const uint32_t p = memory.Object(placeableClass, 0x100);
            memory.Set(p + 0x24, parent);
            memory.SetFloat(p + 0xA0, 1);
            memory.Set(p + 8, 0x401); // other bits of the field: not hidden
            if (behaviorClass != 0)
                memory.Set(p + 0xA4, memory.Object(behaviorClass, 0x10));
            const uint32_t state = memory.Alloc(0xC0);
            const float radians = degrees * 3.14159265f / 180;
            memory.SetFloat(state + 0, scale * std::cos(radians));
            memory.SetFloat(state + 4, scale * std::sin(radians));
            memory.SetFloat(state + 0x10, -scale * std::sin(radians));
            memory.SetFloat(state + 0x14, scale * std::cos(radians));
            memory.SetFloat(state + 0x30, x);
            memory.SetFloat(state + 0x34, y);
            memory.SetFloat(state + 0x4C, width);
            memory.SetFloat(state + 0x50, height);
            memory.Set(p + 0xB0, state);
            return p;
        }
        void Children(uint32_t parent, const std::vector<uint32_t>& children)
        {
            memory.Set(parent + 0x28, Table(children));
        }
        uint32_t Project(uint32_t focus)
        {
            const uint32_t project = memory.Object(projectClass, 0x80);
            for (uint32_t player = 0; player < 8; ++player)
                memory.Set(project + 0x38 + 4 * player, focus);
            projectList.push_back(project);
            const uint32_t data = memory.Alloc(4 * uint32_t(projectList.size()) + 4);
            for (size_t i = 0; i < projectList.size(); ++i)
                memory.Set(data + 4 * uint32_t(i), projectList[i]);
            memory.Set(projects + 8, uint32_t(projectList.size()));
            memory.Set(projects + 0x14, data);
            return project;
        }

        // SuperChargers' difficulty: four cards of 400x266.7 in a row, scaled 0.9 and rocking, the second focused,
        // with a picture (no behaviour) beside them.
        struct Difficulty
        {
            uint32_t root, row, picture;
            std::vector<uint32_t> cards;
        };
        Difficulty MakeDifficulty()
        {
            Difficulty page;
            page.root = Placeable(0, 0, 0, 1280, 720);
            page.row = Placeable(page.root, 0, 80, 1280, 333.3f);
            const float xs[] = { 11.58f, 306.7f, 608.1f, 913.3f }, ys[] = { 157.4f, 166, 161.9f, 155.4f };
            const float degrees[] = { 0.745f, -1.59f, -0.9f, 1.55f };
            for (int i = 0; i < 4; ++i)
                page.cards.push_back(Placeable(page.row, xs[i], ys[i], 400, 266.7f, 0.9f, degrees[i], optionClass));
            page.picture = Placeable(page.row, 0, 640, 300, 40);
            std::vector<uint32_t> children = page.cards;
            children.push_back(page.picture);
            Children(page.row, children);
            Children(page.root, { page.row });
            return page;
        }
    };

    void FindsTheContext()
    {
        World world;
        Reader reader(world.memory);
        const std::vector<uint32_t> vtables = reader.ContextVtables(0x82000000, 0x83000000);
        EXPECT(vtables.size() == 1);
        EXPECT(!vtables.empty() && vtables[0] == world.contextClass);
        EXPECT(reader.Projects(world.context) == 0);
        world.Project(0);
        world.Project(0);
        EXPECT(reader.Projects(world.context) == 2);
        // Not a context: no projects.
        EXPECT(reader.Projects(world.projects) == 0);
        EXPECT(reader.Projects(0) == 0);

        FakeMemory empty;
        EXPECT(Reader(empty).ContextVtables(0x82000000, 0x83000000).empty());
    }

    void ReadsTheDifficulty()
    {
        World world;
        const World::Difficulty page = world.MakeDifficulty();
        world.Project(0); // the HUD: no focus
        const uint32_t project = world.Project(page.cards[1]);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.project == project);
        EXPECT(menu.page.handle == page.row);
        EXPECT(menu.page.focused == page.cards[1]);
        EXPECT(!menu.page.scrolls && !menu.page.turns);
        // A card rocking a few pixels past the edge does not make it one.
        world.memory.SetFloat(world.memory.Word(page.cards[3] + 0xB0) + 0x30, 925);
        EXPECT(reader.Read(world.context, menu) && !menu.page.scrolls);
        // The four cards; the picture is not a button. They all fit the canvas: not a carousel.
        EXPECT(menu.page.items.size() == 4);
        if (menu.page.items.size() == 4)
        {
            for (size_t i = 0; i < 4; ++i)
                EXPECT(menu.page.items[i].id == page.cards[i]);
            // The first card: 400x266.7 scaled 0.9 and turned 0.745 degrees about its top left at 11.58/157.4.
            const alchemymenu::Item& first = menu.page.items[0];
            const float c = 0.9f * std::cos(0.745f * 3.14159265f / 180),
                        s = 0.9f * std::sin(0.745f * 3.14159265f / 180);
            EXPECT(Near(first.left, 11.58f - 266.7f * s) && Near(first.top, 157.4f));
            EXPECT(Near(first.width, 400 * c + 266.7f * s) && Near(first.height, 400 * s + 266.7f * c));
            // A card turned the other way: its top right is the highest corner.
            const alchemymenu::Item& second = menu.page.items[1];
            EXPECT(Near(second.left, 306.7f) && second.top < 166 &&
                   Near(second.top, 166 - 400 * 0.9f * std::sin(1.59f * 3.14159265f / 180)));
            EXPECT(alchemymenu::Hit(menu.page.items, 480, 280) == page.cards[1]);
            EXPECT(alchemymenu::Hit(menu.page.items, 1100, 280) == page.cards[3]);
        }
    }

    void PauseCarousel()
    {
        // SuperChargers' pause menu: six options of 360x360 side by side, each its own kind of button, the focused one
        // in the middle; the row runs off both sides of the canvas.
        World world;
        const uint32_t root = world.Placeable(0, 0, 0, 1280, 720);
        const uint32_t row = world.Placeable(root, 0, 0, 1280, 720);
        std::vector<uint32_t> options;
        options.reserve(6);
        for (int i = 0; i < 6; ++i)
            options.push_back(world.Placeable(row, -260.0f + 360 * float(i), 113, 400, 400, 0.9f, 0,
                i == 0   ? world.quitClass
                : i == 1 ? world.otherClass
                         : world.optionClass));
        world.Children(row, options);
        world.Children(root, { row });
        world.Project(options[2]);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.page.scrolls);
        EXPECT(menu.page.focused == options[2]);
        // The last one is wholly off the canvas: not a target; the first shows its right part.
        EXPECT(menu.page.items.size() == 5);
        EXPECT(alchemymenu::Hit(menu.page.items, 50, 300) == options[0]);
        EXPECT(alchemymenu::Hit(menu.page.items, 640, 300) == options[2]);
        EXPECT(alchemymenu::Hit(menu.page.items, 1250, 300) == options[4]);
    }

    void HiddenAndTransparent()
    {
        // A card hidden by the engine and one at alpha 0 are not targets.
        World world;
        const World::Difficulty page = world.MakeDifficulty();
        world.memory.Set(page.cards[2] + 8, 0x401 | (1u << 11));
        world.memory.SetFloat(page.cards[3] + 0xA0, 0);
        world.Project(page.cards[0]);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.page.items.size() == 2);

        // `_hidden` alone (bit 8) is not what the engine shows: still a target.
        World shown;
        const World::Difficulty other = shown.MakeDifficulty();
        shown.memory.Set(other.cards[2] + 8, 0x401 | (1u << 8));
        shown.Project(other.cards[0]);
        Reader shownReader(shown.memory);
        EXPECT(shownReader.Read(shown.context, menu));
        EXPECT(menu.page.items.size() == 4);
    }

    void FirstShownFocusWins()
    {
        // The projects come by priority: a project whose focus sits under a hidden placeable, or one covered by
        // transparency, is not on screen; the next one with a focus is.
        World world;
        const World::Difficulty page = world.MakeDifficulty();
        const uint32_t hiddenRoot = world.Placeable(0, 0, 0, 1280, 720);
        world.memory.Set(hiddenRoot + 8, 1u << 11);
        const uint32_t hiddenButton = world.Placeable(hiddenRoot, 100, 100, 200, 50, 1, 0, world.otherClass);
        world.Children(hiddenRoot, { hiddenButton });
        world.Project(hiddenButton);
        const uint32_t faded = world.Placeable(0, 0, 0, 1280, 720);
        world.memory.SetFloat(faded + 0xA0, 0);
        const uint32_t fadedButton = world.Placeable(faded, 100, 100, 200, 50);
        world.Children(faded, { fadedButton });
        world.Project(fadedButton);
        const uint32_t project = world.Project(page.cards[3]);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.project == project && menu.page.focused == page.cards[3]);
    }

    void NoMenu()
    {
        // In play: projects, none with a focus.
        World world;
        world.MakeDifficulty();
        world.Project(0);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(!reader.Read(world.context, menu));
        EXPECT(!reader.Read(world.projects, menu)); // not a context
        EXPECT(!reader.Read(0, menu));
    }

    void LoneFocus()
    {
        // A focused placeable with no parent (a notice's only button) is the page's one item.
        World world;
        const uint32_t button = world.Placeable(0, 500, 400, 280, 60);
        world.Project(button);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.page.items.size() == 1 && menu.page.handle == button);
        EXPECT(
            menu.page.items.size() == 1 && Near(menu.page.items[0].left, 500) && Near(menu.page.items[0].width, 280));
    }

    void NotPlacedYet()
    {
        // A card with no state yet, or one off the canvas (sliding in), is not a target.
        World world;
        const World::Difficulty page = world.MakeDifficulty();
        world.memory.Set(page.cards[0] + 0xB0, 0);
        world.memory.SetFloat(world.memory.Word(page.cards[3] + 0xB0) + 0x30, 1400);
        world.Project(page.cards[1]);
        Reader reader(world.memory);
        Menu menu;
        EXPECT(reader.Read(world.context, menu));
        EXPECT(menu.page.items.size() == 2);
    }
}

int main()
{
    FindsTheContext();
    ReadsTheDifficulty();
    PauseCarousel();
    HiddenAndTransparent();
    FirstShownFocusWins();
    NoMenu();
    LoneFocus();
    NotPlacedYet();
    printf("%d of %d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
