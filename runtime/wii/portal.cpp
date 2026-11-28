#include "wii/portal.h"
#include "host/env.h"
#include "host/portal_backend.h"
#include "wii/os.h"
#include "host/portal_identity.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

namespace wii::portal
{
    namespace
    {
        // A dump's path, or a name in the collection folder (as the Xbox host's SKY_PORTAL_PLACE takes them).
        std::string FigurePath(const std::string& entry)
        {
            if (std::filesystem::exists(entry))
                return entry;
            const char* folder = skyenv::Get("SKY_COLLECTION");
            return folder != nullptr ? (std::filesystem::path(folder) / entry).string() : entry;
        }
    } // namespace

    void Start()
    {
        static EmulatedPortal portal;
        // 'R' answers with the SuperChargers portal's id, the portal of this game's year.
        portal.SetModel(*FindPortalModel(reinterpret_cast<const uint8_t*>("\x02\x0A\x03\x02"), 4));
        portal.SetStatusInterval(std::chrono::milliseconds(20)); // a real portal's pace
        if (const char* list = skyenv::Get("SKY_PORTAL_PLACE"))
        {
            const std::string entries = list;
            for (size_t begin = 0; begin < entries.size();)
            {
                const size_t end = std::min(entries.find(',', begin), entries.size());
                const std::string path = FigurePath(entries.substr(begin, end - begin));
                FigureData figure;
                const int slot = end > begin && LoadFigure(path, figure) ? portal.Place(figure, path) : -1;
                fprintf(stderr, "[portal] %s: %s\n", path.c_str(), slot >= 0 ? "placed" : "not placed");
                begin = end + 1;
            }
        }
        SetHidPortal(&portal);
    }
}
