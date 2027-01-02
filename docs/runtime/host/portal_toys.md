# `--portal-toys`: a real portal's toys while no game runs

> **Purpose:** what does `--portal-toys` say and take (the JSON contract for the launcher's Collection page)? · **Status:** current (2026-12-14) · **Tags:** none

For Arkeyan Launcher's Collection page: with no game running, it shows the toys put on a real portal and saves the
player's edits to them. The runtime opens the real portal (HID first, then USB, as `ARKEYAN_PORTAL=real` does; it waits
for one to be plugged in), resets and activates it, reads each toy put on whole, and writes what the launcher sends. It
needs no disc image, opens no window and writes no log file. It runs until it reads `quit` or its input ends: the launcher
stops it before it starts a game or the portal test, so the portal is never opened twice.

Code: `PortalToysMain()` in `consoles/xbox360/host/portal.cpp`; the protocol side, `PortalToys` in `host/portal_toys.{h,cpp}`
(tested by `ArkeyanPortalToysTest` against the emulated portal). An online session reads its real portal with the same
class ([netplay.md](netplay.md), "A real portal").

## Output (stdout, one JSON object per line; the log goes to stderr)
| Line | When |
|---|---|
| `{"portal":"<transport>"}` | first, once the portal is opened (`hid`, `usb`, `fake-real`) |
| `{"error":"no portal transport"}` | instead, then exit 1: neither HID nor USB is available here |
| `{"connected":true}` / `false` | the portal was plugged in or out (toys on it are reported lifted) |
| `{"status":true}` / `false` | the portal sent its first status report since it was reset (it answers; an empty portal reports too), or it went away |
| `{"placed":<slot>,"data":"<2048 hex digits>"}` | a toy was put on and read whole: its 1 KB image |
| `{"unreadable":<slot>}` | a toy is on, but a block never answered (4 tries, 250 ms apart): left alone until lifted |
| `{"lifted":<slot>}` | a placed or unreadable toy left (a toy replaced between two status reports: `lifted`, then `placed`) |
| `{"wrote":<slot>,"ok":<bool>,"data":"<hex>"}` | a write ended; `data` is the toy as now known (each block confirmed by reading it back) |
| `{"error":"unknown command: ..."}` | a line it did not understand |

## Input (stdin, one command per line)
- `write <slot> <2048 hex digits>`: the toy becomes this image. Only the blocks that differ are sent, never block 0 (the
  serial) nor a sector trailer; each is read back. `ok` is false when one was refused, never confirmed, or the toy was lifted
  meanwhile (then `wrote` comes before `lifted`). A write to a slot without a toy read whole, or while another write to it
  runs, answers `{"wrote":<slot>,"ok":false}` at once.
- `quit`: deactivates the portal (`A 00`, waiting up to 250 ms for it to go out), closes it and exits 0. The end of
  the input does the same.

Copies of real toys ([portal.md](portal.md), "Copies of real toys") are the launcher's side here: it syncs the image it gets
with `collection::SyncRealCopy` and reports each written block with `collection::RealCopyWritten`.

`ARKEYAN_PORTAL=fake-real` with `ARKEYAN_PORTAL_FAKE_REAL=<dumps>` serves the tests' fake real portal instead
([portal.md](portal.md)); its dumps are never written.
