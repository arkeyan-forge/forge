// Which player a user's pad plays in Spyro's Adventure (games/ssa/player_pads.h). No game data: ./ArkeyanSsaPlayerPadsTest
#include "player_pads.h"
#include <cstdio>

namespace
{
    int g_checks = 0, g_failures = 0;

    // The players of users 0 to 3.
    void Expect(const uint32_t (&users)[4], int joining, int joinRecord, const int (&players)[4])
    {
        for (int user = 0; user < 4; user++)
        {
            g_checks++;
            const int player = ssaplayers::PlayerOfRecords(users, uint32_t(user), joining, joinRecord);
            if (player == players[user])
                continue;
            fprintf(stderr, "FAIL records %u %u %u %u, joining %d from %d: user %d plays %d, not %d\n", users[0],
                users[1], users[2], users[3], joining, joinRecord, user, player, players[user]);
            g_failures++;
        }
    }
}

int main()
{
    Expect({ 0, 1, 2, 3 }, 0, 0, { 0, 1, 2, 3 });
    Expect({ 1, 0, 2, 3 }, 0, 0, { 1, 0, 2, 3 }); // the second pad pressed Start
    Expect({ 2, 1, 0, 3 }, 0, 0, { 2, 1, 0, 3 }); // the third one
    // Player 3 joins from record 2, then from record 3: Player 2's pad stays Player 2's.
    Expect({ 1, 2, 0, 3 }, 2, 2, { 1, 0, 2, 3 });
    Expect({ 0, 3, 2, 1 }, 2, 3, { 0, 1, 3, 2 });
    Expect({ 0, 3, 2, 1 }, 3, 3, { 0, 1, 2, 3 }); // Player 4
    Expect({ 9, 9, 9, 9 }, 0, 0, { 0, 1, 2, 3 }); // not a pad's record: the user's own number
    if (g_failures != 0)
    {
        fprintf(stderr, "ssa player pads: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ssa player pads: ok (%d checks)\n", g_checks);
    return 0;
}
