#include "creation_portrait.h"
#include "host/collection/collection.h"
#include "host/portal.h"
#include <vector>

namespace imaginators
{
    std::string SaveCreationPortrait(const collection::Image& image)
    {
        collection::Figure chosen;
        uint64_t newest = 0;
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            collection::Figure figure;
            const std::string path = PortalSlotFigure(slot);
            const uint64_t arrived = PortalSeen(slot).arrived;
            if (!path.empty() && collection::Read(path, figure) && figure.toy != nullptr &&
                figure.toy->category == collection::Category::CreationCrystal &&
                figure.state == figures::AreaState::Valid && (chosen.path.empty() || arrived > newest))
            {
                chosen = std::move(figure);
                newest = arrived;
            }
        }
        if (chosen.path.empty() || !collection::SaveCreationPicture(chosen, image))
            return {};
        return chosen.path;
    }
}
