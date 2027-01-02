# The portal and the Toy Box in an Android game

> **Purpose:** how does a phone game read figures here, from a real portal or the Toy Box? · **Status:** current (2026-12-24) · **Tags:** [Android]

## What the library has
The phones' libraries hold the whole portal code of the consoles: the driver (`tfbPortalDriver_V2`, which makes and
reads the portal's reports), the figures' data (`tfbSpyroTag`, `TagUpdater`) and the class the scripts use
(`PortalController`). Only the functions that give the driver a device are empty: `portalInitialize`, `portalUpdate`,
`portalGetDriver`, `portalGetTagUpdater`, `portalIsConnected`, and `PortalController::get_SupportedByDevice`, which says
no.

## What the host adds
A game's hooks replace these functions with the ones of `portal.cpp` (`android::portal`), and give it the addresses of
the library's own functions (`Library`). `Initialize` makes the driver and its 16 tags in the guest's memory. Each
frame, `Update` tells the driver whether the portal is there (`connected`: 0 for off, 2 for on and in range), exchanges
up to eight reports, and lets each tag advance. The sizes of the objects are the largest known ones: check them for a
new game against what its constructors write.

The device is `host/local_portal.h`'s, the Wii host's too: with `ARKEYAN_PORTAL=auto` (the default) a HID portal, an
Xbox 360 or Xbox One one, with the Toy Box's virtual seats beside its toys, else the emulated portal. Its variables:
[ios.md](../wii/ios.md).

## A Unity game: the `PortalController` library
A Unity game such as Cloud Patrol calls the portal from C# through a native library, `PortalController`, that its APK
does not ship. `portal_controller_library.cpp` serves it from the host: `android::AddHostLibrary` makes the guest's
`dlopen` find it under `libPortalController.so`, `PortalController.so` or `PortalController`, and its `dlsym` gives the
library's functions. `pcUpdate`, called once a frame, reads the portal (`portal_controller.cpp`, `Controller`): a figure
put on is `JustArrived` for one frame then `Present`, one taken off `JustDeparted` then `NotPresent`. A figure's web
code is ours, not the publisher's: its type, variant and serial in ten base-32 characters (`WebCode`, `FromWebCode`).

The game's toy link asks the publisher's servers whether a figure is the player's. The game's hooks answer in their
place (`games/cloud-patrol/cloudpatrol/toy_link.cpp`): with a figure on the portal the player is online, and the figure's web code
unlocks its Skylander. The account pages (`brDisplayUserInterfaceUnity`) are refused, so the game resumes at once.

## Play time
`main.cpp` records each run's play time (`host/collection/progress.h`), so the launcher's Home offers the game under
Continue, as for a console game.

## The Toy Box
`window.cpp` gives every event to the Toy Box first, then the controllers through `ToyboxFilterGamepad`. F6 or Tab opens
it, View + Y on a controller; F7 and F8 put the next figure on and take all off. While it is open the game gets no input
and stands still (`host/pause.h`): `eglSwapBuffers` does not return, `clock_gettime`'s monotonic time stops and the
sound is silent. There is no F3 menu, so the rail shows the Toy Box alone. With a real portal its seats are read-only.

The computer's sound never goes to a portal's speaker (`host/audio_device.h`).

## Checks
`ArkeyanPortalControllerTest` (the web code, a figure put on and taken off), `ArkeyanWiiPortalSessionTest` (the choice
of the portal, the emulated one's session) and `ArkeyanWiiToyboxTest` (the Toy Box on an event pump). In a game: `ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE=<figure>` and `ARKEYAN_TOYBOX_SCRIPT`.
