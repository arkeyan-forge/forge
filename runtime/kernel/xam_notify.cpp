#include "kernel/xam_notify.h"

namespace xnotify
{
    void Queue::Push(uint32_t id, uint32_t param)
    {
        if (m_items.size() >= QueueLimit)
            m_items.pop_front();
        m_items.push_back({ id, param });
    }

    bool Queue::Next(uint32_t filter, Notification& out)
    {
        for (auto it = m_items.begin(); it != m_items.end(); ++it)
            if (filter == 0 || it->id == filter)
            {
                out = *it;
                m_items.erase(it);
                return true;
            }
        return false;
    }

    uint32_t SigninUsers(uint32_t panes, uint32_t signedIn, uint32_t connected, uint32_t users)
    {
        uint32_t left = panes == 0 ? 1 : panes, added = 0;
        for (uint32_t user = 0; user < users && user < 32 && left > 0; user++)
        {
            const uint32_t bit = 1u << user;
            if ((connected & bit) != 0 && (signedIn & bit) == 0)
            {
                added |= bit;
                left--;
            }
        }
        return added;
    }

    std::vector<Notification> SigninUiNotifications(uint32_t newlySignedIn, uint32_t signedInAfter)
    {
        std::vector<Notification> sent{ { SystemUi, 1 } };
        if (newlySignedIn != 0)
            sent.push_back({ SigninChanged, signedInAfter });
        sent.push_back({ SystemUi, 0 });
        return sent;
    }
}
