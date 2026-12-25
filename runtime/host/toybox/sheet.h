#pragma once

// The figure sheet's actions, the shape of Arkeyan Launcher's: Put on the portal, Edit, Favourite, the wheel, More,
// Details; the rest behind More, everything that changes the figure in Edit (docs/runtime/host/toybox_ux.md, "Figure page"). Plain
// C++, so a test can drive it (ArkeyanToyboxSheetTest).
#include <vector>

namespace toybox::sheet
{
    enum class Action
    {
        PutOn, // opens the portal's places (Places)
        Unlock,
        Edit,
        SwapHalves, // a swapper or a half on its own
        Favourite,
        Wheel, // on the wheel: takes it off; off: picks its place
        More,
        Details,
        // More
        Rename, // a creation crystal's name in the lists (its Edit is the creation)
        Move, // its place on the shelf (the Custom sort): picked up, carried with the arrows
        Duplicate,
        BackUp,
        Restore,
        Reset,
        Delete,
    };

    struct Facts
    {
        bool emulated = true; // the virtual portal plays (a real one: the player puts the toy on)
        bool busy = false; // another program holds it
        bool keepsProgress = true; // a character: Reset has something to reset
        bool wheelPossible = true;
        bool creation = false; // an Imaginators creation crystal
        bool swapHalf = false; // a swapper's top or bottom
    };

    inline std::vector<Action> Main(const Facts& facts)
    {
        std::vector<Action> actions;
        if (facts.emulated)
            actions.push_back(Action::PutOn);
        if (facts.busy)
            actions.push_back(Action::Unlock);
        actions.push_back(Action::Edit);
        if (facts.swapHalf)
            actions.push_back(Action::SwapHalves);
        actions.push_back(Action::Favourite);
        if (facts.wheelPossible)
            actions.push_back(Action::Wheel);
        actions.insert(actions.end(), { Action::More, Action::Details });
        return actions;
    }

    inline std::vector<Action> More(const Facts& facts)
    {
        std::vector<Action> actions;
        if (facts.creation)
            actions.push_back(Action::Rename);
        actions.insert(actions.end(), { Action::Move, Action::Duplicate, Action::BackUp, Action::Restore });
        if (facts.keepsProgress)
            actions.push_back(Action::Reset);
        actions.push_back(Action::Delete);
        return actions;
    }

    // Put on the portal's lines: each place that takes the figure, the one it sits on checked (and listed even if it
    // would refuse it now), then Take it off (seat -1) when it sits on one.
    struct Place
    {
        int seat = -1;
        bool here = false;
        bool operator==(const Place&) const = default;
    };

    inline std::vector<Place> Places(const std::vector<bool>& takes, int current)
    {
        std::vector<Place> places;
        for (int i = 0; i < int(takes.size()); i++)
            if (takes[size_t(i)] || i == current)
                places.push_back({ i, i == current });
        if (current >= 0)
            places.push_back({ -1, false });
        return places;
    }
}
