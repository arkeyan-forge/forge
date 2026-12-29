// ArkeyanPortalControllerTest: the portal library a Unity game imports (portal_controller.h) over the emulated portal,
// and the toys' web codes. Run with no arguments; exit code 0 = pass.
#include "portal_controller.h"
#include "host/portal_backend.h"
#include <cstdio>

namespace
{
    int g_failures;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    using android::portalcontroller::Controller;
    using android::portalcontroller::Presence;

    // Updates as frames do, each a retry later, until `done` holds; false when it never does.
    template <typename Done>
    bool Frames(Controller& controller, PortalToys::Clock::time_point& now, Done done)
    {
        for (int frame = 0; frame < 400; frame++)
        {
            controller.Update(now);
            now += PortalToys::Retry;
            if (done())
                return true;
        }
        return false;
    }
}

int main()
{
    using namespace android::portalcontroller;

    // Codes: the type, the variant and the serial's low bits come back; anything else is refused.
    const std::string code = WebCode(430, 0x1C03, 0xDEADBEEF);
    CHECK(code.size() == 10 && code.find_first_of("ILOU") == std::string::npos);
    const auto kind = FromWebCode(code.substr(0, 5) + "-" + code.substr(5) + std::string(1, '\0'));
    CHECK(kind && kind->type == 430 && kind->variant == 0x1C03);
    CHECK(WebCode(430, 0x1C03, 0xDEADBEEF) == code && WebCode(430, 0x1C03, 0xDEADBEEE) != code);
    CHECK(!FromWebCode("") && !FromWebCode(code.substr(1)) && !FromWebCode(code + "0") && !FromWebCode("ABCDE-FGHIL"));

    EmulatedPortal portal;
    Controller controller(portal);
    PortalToys::Clock::time_point now{};
    CHECK(Frames(controller, now, [&] { return controller.Connected(); }));
    for (int tag = 0; tag < Controller::Tags; tag++)
        CHECK(controller.TagPresence(tag) == Presence::NotPresent && controller.Toy(tag) == nullptr);
    CHECK(controller.TagPresence(-1) == Presence::NotPresent &&
          controller.TagPresence(Controller::Tags) == Presence::NotPresent);

    // Put on: reported once read whole, as just arrived for one update, then present.
    const FigureData eruptor = CreateBlankFigure(9, 0x1801);
    const int slot = portal.Place(eruptor, {});
    CHECK(slot >= 0 && slot < Controller::Tags);
    CHECK(Frames(controller, now, [&] { return controller.TagPresence(slot) != Presence::NotPresent; }));
    CHECK(controller.TagPresence(slot) == Presence::JustArrived && controller.AnyToy());
    CHECK(controller.Toy(slot) != nullptr && *controller.Toy(slot) == eruptor);
    controller.Update(now);
    CHECK(controller.TagPresence(slot) == Presence::Present);
    controller.Update(now);
    CHECK(controller.TagPresence(slot) == Presence::Present);

    // Lifted: just departed for one update, then gone.
    portal.Remove(slot);
    CHECK(Frames(controller, now, [&] { return controller.TagPresence(slot) != Presence::Present; }));
    CHECK(controller.TagPresence(slot) == Presence::JustDeparted && controller.Toy(slot) == nullptr &&
          !controller.AnyToy());
    controller.Update(now);
    CHECK(controller.TagPresence(slot) == Presence::NotPresent);

    // The portal's light: kept as set, sent only when it changes.
    controller.SetColor(10, 20, 30);
    uint8_t red = 0, green = 0, blue = 0;
    controller.Color(red, green, blue);
    CHECK(red == 10 && green == 20 && blue == 30);

    printf(g_failures == 0 ? "ArkeyanPortalControllerTest: all passed\n" : "ArkeyanPortalControllerTest: %d failed\n",
        g_failures);
    return g_failures == 0 ? 0 : 1;
}
