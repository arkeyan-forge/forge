#include "host/player_panels.h"
#include <mutex>

namespace
{
    std::mutex g_lock;
    playerpanels::Panel g_panels[playerpanels::Count];
}

void playerpanels::Set(int index, const Panel& panel)
{
    if (index < 0 || index >= Count)
        return;
    std::lock_guard lock(g_lock);
    if (!(g_panels[index] == panel))
        g_panels[index] = panel;
}

playerpanels::Panel playerpanels::Get(int index)
{
    std::lock_guard lock(g_lock);
    return index >= 0 && index < Count ? g_panels[index] : Panel{};
}

bool playerpanels::Shown()
{
    std::lock_guard lock(g_lock);
    for (const Panel& p : g_panels)
        if (p.state != State::Hidden)
            return true;
    return false;
}
