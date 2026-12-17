// One pad SDL lists twice (host/pad_twin.h): a PS4 pad's MFi and HIDAPI GUIDs are twins; two HIDAPI pads, another
// vendor or product, a short GUID are not. ./ArkeyanPadTwinTest
#include "host/pad_twin.h"
#include <cstdio>

namespace
{
    int g_checks = 0, g_failures = 0;
    void Check(bool ok, int line)
    {
        g_checks++;
        if (!ok)
        {
            fprintf(stderr, "FAIL line %d\n", line);
            g_failures++;
        }
    }
#define CHECK(x) Check((x), __LINE__)
}

int main()
{
    // A PS4 pad over Bluetooth, as SDL's MFi and HIDAPI drivers list it.
    const std::string mfi = "05001ea34c050000cc0900008f046d04", hidapi = "05008fe54c050000cc09000000016800";
    CHECK(padtwin::IsMfi(mfi) && padtwin::IsHidapi(hidapi));
    CHECK(padtwin::Twins(mfi, hidapi) && padtwin::Twins(hidapi, mfi));
    CHECK(!padtwin::Twins(hidapi, hidapi)); // two identical pads, both HIDAPI's: two pads
    CHECK(!padtwin::Twins(mfi, "05008fe54c050000cd09000000016800"));    // another product
    CHECK(!padtwin::Twins(mfi, "05008fe57e050000cc09000000016800"));    // another vendor
    CHECK(!padtwin::Twins(mfi, "03008fe54c050000cc09000000016800"));    // USB, not Bluetooth
    CHECK(!padtwin::Twins(mfi, "05008fe54c050000cc090000000168"));      // not a GUID
    CHECK(!padtwin::Twins("050067007e0500000620000001006801", hidapi)); // a Joy-Con
    fprintf(stderr, "pad twins: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
