#pragma once

// The portal the Wii game reaches through IOS's USB HID (wii/hid.h, docs/runtime/wii/ios.md): the emulated one, with
// the figures of SKY_PORTAL_PLACE on it.
class PortalBackend;

namespace wii::portal
{
    // Makes the portal and hands it to /dev/usb/hid. Call before the game's first IOS call.
    void Start();
}
