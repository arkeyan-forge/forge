#pragma once

#include "host/portal_backend.h"
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// [portal] keep_real_copies: the collection's side of a mixed portal's copies (collection.h, "Copies of real toys").
// Called under the mixed portal's lock; the Toy Box's choices come from its own thread.
class CollectionCopies final : public RealCopies
{
public:
    explicit CollectionCopies(std::string game) : m_game(std::move(game)) {}
    bool Unchanged(const FigureData& head) override;
    Plan Placed(const FigureData& toy) override;
    void Saved(const FigureData& image) override;
    void ToyWrote(const FigureData& image, int block, bool confirmed) override;
    void Lifted(const FigureData& image) override;
    void UnlockAll();
    std::vector<PortalRealChoice> Choices();
    void Choose(const std::string& path, bool keepToy);
    uint64_t Failures() const { return m_failures; }
    // Under Placed's mutex, so a real toy and an emulated slot never both take the file: one writer each.
    bool LockForSlot(const std::string& path);

private:
    struct Choice
    {
        std::string path;
        FigureData toy;
        bool chosen = false, keepToy = false;
    };
    std::string PathOf(const FigureData& image);

    const std::string m_game; // whose name the locks carry
    std::mutex m_mutex;
    std::map<uint64_t, std::string> m_onPortal; // the copies in play, locked
    std::vector<Choice> m_choices;
    std::atomic<uint64_t> m_failures{ 0 };
};
