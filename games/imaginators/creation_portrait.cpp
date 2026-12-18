#include "creation_portrait.h"
#include "host/collection/collection.h"
#include "host/portal.h"
#include <vector>

namespace imaginators
{
    bool SaveCreationPortrait(const collection::Image& image)
    {
        collection::Figure chosen;
        uint64_t newest = 0;
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            collection::Figure figure;
            const std::string path = PortalSlotFigure(slot);
            const PortalSlotSeen seen = PortalSeen(slot);
            bool usable = false;
            if (!path.empty())
                usable = collection::Read(path, figure) && figure.state == figures::AreaState::Valid;
            else if ((seen.blocks & 3) == 3)
            {
                // A real portal's toy has no dump: the blocks the game read give its type and serial, all the picture
                // needs.
                figure = collection::FigureOf(seen.data);
                usable = true;
            }
            if (usable && figure.toy != nullptr && figure.toy->category == collection::Category::CreationCrystal &&
                (chosen.toy == nullptr || seen.arrived > newest))
            {
                chosen = std::move(figure);
                newest = seen.arrived;
            }
        }
        return chosen.toy != nullptr && collection::SaveCreationPicture(chosen, image);
    }
}
