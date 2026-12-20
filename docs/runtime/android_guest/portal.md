# The portal and the Toy Box in an Android game

> **Purpose:** how does a phone game read figures here, from a real portal or the Toy Box? · **Status:** current (2026-12-20) · **Tags:** [Android]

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
Xbox 360 or Xbox One one, else the emulated portal. Its variables: [ios.md](../wii/ios.md).

## The Toy Box
`window.cpp` gives every event to the Toy Box first, then the controllers through `ToyboxFilterGamepad`. F6 or Tab opens
it, View + Y on a controller; F7 and F8 put the next figure on and take all off. While it is open the game gets no input
and stands still (`host/pause.h`): `eglSwapBuffers` does not return, `clock_gettime`'s monotonic time stops and the
sound is silent. There is no F3 menu, so the rail shows the Toy Box alone. With a real portal its seats are read-only.

The computer's sound never goes to a portal's speaker (`host/audio_device.h`).

## Checks
`ArkeyanWiiPortalSessionTest` (the choice of the portal, the emulated one's session) and `ArkeyanWiiToyboxTest` (the Toy
Box on an event pump). In a game: `ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE=<figure>` and `ARKEYAN_TOYBOX_SCRIPT`.
