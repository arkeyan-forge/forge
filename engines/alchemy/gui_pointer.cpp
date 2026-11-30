// The pointer in the Gui menus (gui_menu.h; docs/runtime/xbox360/input.md, "Gui menus"): the reader on guest memory,
// the Gui context found by a scan of the physical heap, and the focus moved by d-pad presses on player 1's controller
// (host/input.h, PressButtons), as in the Juice menus (juice_pointer.cpp).
#include "gui_menu.h"
#include "host/input.h"
#include "host/mouse.h"
#include "memory.h"
#include "menu_pointer.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
    constexpr uint32_t ImageBegin = 0x82000000, ImageEnd = 0x83000000;

    class GuestMemory final : public guimenu::Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            return Ok(address, 4) && (address & 3) == 0 ? g_memory.Read<uint32_t>(address) : 0;
        }
        std::string_view Text(uint32_t address) const override
        {
            if (!Ok(address, 64))
                return {};
            const char* chars = static_cast<const char*>(g_memory.Translate(address));
            const size_t length = strnlen(chars, 64);
            return length < 64 ? std::string_view(chars, length) : std::string_view();
        }

    private:
        static bool Ok(uint32_t address, uint32_t size)
        {
            return address >= 0x10000 && uint64_t(address) + size <= 0xE0000000ull;
        }
    };

    // The game makes several Gui contexts in the physical heap and runs its screens in one: the one holding projects.
    uint32_t FindContext(guimenu::Reader& reader, const std::vector<uint32_t>& vtables)
    {
        std::vector<uint32_t> contexts;
        g_physicalHeap.ForEachAllocation([&](uint32_t base, uint32_t size) {
            const uint32_t begin = 0xA0000000u | base;
            for (uint32_t offset = 0; offset + 4 <= size; offset += 4)
            {
                const uint32_t word = g_memory.Read<uint32_t>(begin + offset);
                for (const uint32_t vtable : vtables)
                    if (word == vtable)
                        contexts.push_back(begin + offset);
            }
        });
        uint32_t best = 0, most = 0;
        for (const uint32_t context : contexts)
            if (const uint32_t projects = reader.Projects(context); projects > most)
            {
                best = context;
                most = projects;
            }
        return best;
    }

    int64_t Now()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    // A page counts as open for a moment after it goes, so the pointer does not blink between two pages.
    constexpr int64_t MenuGone = 300; // ms
    // The context is looked for again (~0.1 s) while it holds no project, then kept.
    constexpr int64_t ScanGap = 2000; // ms
    std::atomic<int64_t> g_menuSeen{ -MenuGone };

    void Watch()
    {
        GuestMemory memory;
        guimenu::Reader reader(memory);
        alchemymenu::Driver driver;
        static guimenu::Menu menu;
        std::vector<uint32_t> vtables;
        uint32_t context = 0;
        int64_t lastScan = -ScanGap;
        uint32_t shownPage = 0;
        size_t shownItems = 0;
        bool shownScrolls = false;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            if (g_memory.base == nullptr)
                continue;
            const int64_t now = Now();
            if ((context == 0 || reader.Projects(context) == 0) && now - lastScan >= ScanGap)
            {
                lastScan = now;
                if (vtables.empty())
                    vtables = reader.ContextVtables(ImageBegin, ImageEnd);
                const uint32_t found = vtables.empty() ? 0 : FindContext(reader, vtables);
                if (found != context && found != 0)
                    fprintf(stderr, "[menu] Gui context %08X (%lld ms)\n", found, static_cast<long long>(Now() - now));
                context = found;
            }
            const bool open = context != 0 && reader.Read(context, menu);
            if (open)
                g_menuSeen.store(now, std::memory_order_relaxed);
            const uint32_t page = open ? menu.page.handle : 0;
            // Logged again when the opening animation has brought the items onto the canvas.
            if (page != shownPage ||
                (open && (menu.page.items.size() != shownItems || menu.page.scrolls != shownScrolls)))
            {
                shownPage = page;
                shownItems = open ? menu.page.items.size() : 0;
                shownScrolls = open && menu.page.scrolls;
                fprintf(stderr, "[menu] page %08X: %zu items%s\n", page, shownItems,
                    open && menu.page.scrolls ? ", a carousel" : "");
                for (size_t i = 0; i < shownItems; ++i)
                {
                    const alchemymenu::Item& item = menu.page.items[i];
                    fprintf(stderr, "[menu]   item %08X at %.0f/%.0f, %.0fx%.0f\n", item.id, item.left, item.top,
                        item.width, item.height);
                }
            }
            const mouse::MenuPointer::Read read = mouse::Menu().Take();
            alchemymenu::Driver::Pointer pointer;
            pointer.active = read.active;
            pointer.inside = read.inside;
            pointer.x = read.x;
            pointer.y = read.y;
            pointer.clicks = read.clicks;
            if (const uint16_t buttons = driver.Step(pointer, open ? &menu.page : nullptr, now))
            {
                PressButtons(buttons);
                if (buttons == Button::A)
                    fprintf(stderr, "[menu] accept\n");
                else
                    fprintf(stderr, "[menu] focus: d-pad %04X from %08X\n", buttons, menu.page.focused);
            }
        }
    }
}

void guimenu::Start()
{
    static std::once_flag once;
    std::call_once(once, [] { std::thread(Watch).detach(); });
}

bool guimenu::MenuOpen() { return Now() - g_menuSeen.load(std::memory_order_relaxed) < MenuGone; }
