# The 3DS portal: the wireless Portal of Power on `ir:USER`

> **Purpose:** how does a 3DS game talk to its portal, and how does the host answer with its own? · **Status:** current (2026-12-24) · **Tags:** none

Code: [`3ds/ir.cpp`](../../../runtime/3ds/ir.cpp). Test: `ArkeyanCtrKernelTest` ("ir:USER"). The host's portal, the
same as the other games': [portal.md](../host/portal.md).

## On the console
The 3DS games' portal is wireless: an infrared dongle on the console's IR port passes the portal's reports to the
program through the `ir:USER` service. Each frame the program sends is 3 bytes of the portal's light colour, then a
report of the portal protocol (`R`, `A`, `S`, `Q`, `W`, `C`), or the dongle's version query (`0xFA`). Each packet it
receives is a report alone, its letter first. Two differences from the wired portal:

- a read (`Q`) may ask for several blocks at once: the high 4 bits of its second byte are the count, the low 4 the
  slot, and the answer holds the request's 3 bytes then 16 bytes per block;
- `Z` reports the link between the dongle and the portal.

## On the host
`ArkeyanCtrRuntime` starts the host's portal at launch (`localportal::Start`: a real one, else the emulated one with
the figures of `ARKEYAN_PORTAL_PLACE` and the collection, as `ARKEYAN_PORTAL` says). `ir:USER` connects at once when
there is one.

| The program | The host |
|---|---|
| `AutoConnection`, `RequireConnection`, `WaitConnection` | connected (status 2) when there is a portal |
| `SendIrNop`, `SendIrNopLarge` | the colour dropped; the report written to the portal; a read of n blocks becomes n reads of one, joined into one answer |
| the dongle's version query | answered at once: version 1.27, the oldest the games take without a warning |
| `ReceiveIrNop`, `ReceiveIrNopLarge` | the oldest report waiting (at most 32 wait), the count left; of the status reports only the newest waits: the host's portal sends one at every poll, the program reads one packet a frame, and its requests time out when their answers queue behind |
| the receive, send and status events | signalled when a report comes, a frame goes, the status changes |

The portal is read at each vertical blank and after each send. `ARKEYAN_3DS_TRACE=1` logs every frame both ways
(`ir: out`, `ir: in`).

## Measures
Spyro's Adventure (Europe, 2026-12-24): after the first dialogue of Towersight Fields the game opens `ir:USER`, asks
the portal's version (`R`), activates it (`A`) and reads the status (`S`) of the emulated portal; with Dark Spyro on
it, it reads the figure (two blocks at a time, then one), lights the portal and summons Dark Spyro into the level.

## Not done
The light colour is not shown. A real portal is untried; its `S` reports come as fast as the portal sends them, where
the dongle may pace them.
