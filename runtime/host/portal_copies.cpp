#include "host/portal_copies.h"
#include "host/collection/collection.h"
#include "host/collection/datadir.h"
#include "host/portal_online_toys.h"
#include <algorithm>
#include <bit>
#include <cstdio>

namespace
{
    RealCopies::Plan Wait()
    {
        RealCopies::Plan plan;
        plan.kind = RealCopies::Plan::Kind::Wait;
        return plan;
    }
}

bool CollectionCopies::Unchanged(const FigureData& head)
{
    std::lock_guard lock(m_mutex);
    const bool waiting = std::any_of(
        m_choices.begin(), m_choices.end(), [&](const Choice& choice) { return ToyKey(choice.toy) == ToyKey(head); });
    return !waiting && collection::RealCopyUnchanged(head);
}

RealCopies::Plan CollectionCopies::Placed(const FigureData& toy)
{
    std::lock_guard lock(m_mutex);
    std::string error;
    collection::RealCopy copy;
    auto waiting = std::find_if(
        m_choices.begin(), m_choices.end(), [&](const Choice& choice) { return ToyKey(choice.toy) == ToyKey(toy); });
    if (waiting != m_choices.end())
    {
        if (!waiting->chosen)
            return Wait();
        copy = collection::ChooseRealCopy(waiting->path, toy, waiting->keepToy, &error);
        fprintf(stderr, "[portal] real toy copy: %s, the player kept the %s\n", waiting->path.c_str(),
            waiting->keepToy ? "toy's progress" : "copy's progress");
        m_choices.erase(waiting);
    }
    else
    {
        copy = collection::SyncRealCopy(toy, &error);
        if (copy.side == collection::RealSide::Both)
        {
            fprintf(stderr, "[portal] real toy copy: %s and its toy both changed, waiting for the player\n",
                copy.path.c_str());
            m_choices.push_back({ copy.path, toy });
            return Wait();
        }
    }
    if (copy.path.empty() || !collection::Lock(copy.path, m_game))
    {
        fprintf(stderr, "[portal] real toy copy: none (%s), the toy is played directly\n",
            error.empty() ? "in use" : error.c_str());
        return {};
    }
    collection::Touch(copy.path, m_game);
    m_onPortal[ToyKey(toy)] = copy.path;
    std::vector<std::string> inPlay;
    inPlay.reserve(m_onPortal.size());
    for (const auto& [key, path] : m_onPortal)
        inPlay.push_back(path);
    if (const std::string other = collection::PairRealHalves(copy.path, inPlay); !other.empty())
        fprintf(stderr, "[portal] real toy copy: %s and %s are one swapper\n", copy.path.c_str(), other.c_str());
    static constexpr const char* Sides[] = { "made", "in sync", "updated from the toy", "ahead of the toy",
        "both changed" };
    fprintf(stderr, "[portal] real toy copy: %s, %s (%d block(s) to write to the toy)\n", copy.path.c_str(),
        Sides[int(copy.side)], int(std::popcount(copy.write)));
    Plan plan;
    plan.kind = Plan::Kind::Play;
    plan.image = copy.image;
    plan.write = copy.write;
    return plan;
}

void CollectionCopies::Saved(const FigureData& image)
{
    const std::string path = PathOf(image);
    if (!path.empty() && !collection::WriteRealCopy(path, image))
        fprintf(stderr, "[portal] cannot save the real toy copy %s\n", path.c_str());
}

void CollectionCopies::ToyWrote(const FigureData& image, int block, bool confirmed)
{
    if (!confirmed)
        m_failures++;
    if (const std::string path = PathOf(image); !path.empty())
        collection::RealCopyWritten(path, image, block, confirmed);
}

void CollectionCopies::Lifted(const FigureData& image)
{
    std::lock_guard lock(m_mutex);
    if (auto found = m_onPortal.find(ToyKey(image)); found != m_onPortal.end())
    {
        collection::Unlock(found->second);
        m_onPortal.erase(found);
    }
}

void CollectionCopies::UnlockAll()
{
    std::lock_guard lock(m_mutex);
    for (const auto& [key, path] : m_onPortal)
        collection::Unlock(path);
}

std::vector<PortalRealChoice> CollectionCopies::Choices()
{
    std::lock_guard lock(m_mutex);
    std::vector<PortalRealChoice> choices;
    for (const Choice& choice : m_choices)
    {
        if (!choice.chosen)
            choices.push_back({ choice.path, choice.toy });
    }
    return choices;
}

void CollectionCopies::Choose(const std::string& path, bool keepToy)
{
    std::lock_guard lock(m_mutex);
    for (Choice& choice : m_choices)
    {
        if (choice.path == path)
        {
            choice.chosen = true;
            choice.keepToy = keepToy;
        }
    }
}

bool CollectionCopies::LockForSlot(const std::string& path)
{
    std::lock_guard lock(m_mutex);
    for (const auto& [key, held] : m_onPortal)
    {
        if (datadir::FromText(held) == datadir::FromText(path)) // either separator on Windows
            return false;
    }
    return collection::Lock(path, m_game);
}

std::string CollectionCopies::PathOf(const FigureData& image)
{
    std::lock_guard lock(m_mutex);
    auto found = m_onPortal.find(ToyKey(image));
    return found != m_onPortal.end() ? found->second : std::string();
}
