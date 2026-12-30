#include "host/shared_collection.h"
#include "host/toybox.h"
#include "host/toybox_host.h"
#include "netplay/session_runtime.h"
#include <atomic>
#include <cstdio>

namespace
{
    std::atomic<bool> g_enabled{ false };
}

namespace sharedcollection
{
    void SetEnabled(bool enabled) { g_enabled = enabled; }

    bool Enabled() { return g_enabled && !netplay::Online(); }

    std::vector<collection::Figure> Figures()
    {
        std::vector<collection::Figure> figures;
        if (!Enabled())
            return figures;
        collection::Filter filter;
        filter.game = ToyboxGameId();
        for (collection::Figure& figure : collection::List(filter))
            if (Played(figure))
                figures.push_back(std::move(figure));
        return figures;
    }

    void Report(int added)
    {
        fprintf(stderr, "[collection] shared collection: %d figure(s) added to this save\n", added);
        if (added > 0)
            ToyboxNotice(NoticeText(added, false).c_str(), NoticeText(added, true).c_str());
    }
}
