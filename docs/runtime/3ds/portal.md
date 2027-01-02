# The 3DS portal: the wireless Portal of Power on `ir:USER`

> **Purpose:** how does a 3DS game talk to its portal, and how does the host answer with its own? · **Status:** current (2026-12-29) · **Tags:** none

Code: [`3ds/ir.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/ir.cpp). Test: `ArkeyanCtrKernelTest` ("ir:USER"). The host's portal, the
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
The host's portal starts at launch, as in the other games (a real one, else the Toy Box's). `ir:USER` connects at once when
there is one.

| The program | The host |
|---|---|
| `AutoConnection`, `RequireConnection`, `WaitConnection` | connected (status 2) when there is a portal |
| `SendIrNop`, `SendIrNopLarge` | the colour dropped; the report written to the portal; a read of n blocks becomes n reads of one, joined into one answer |
| the dongle's version query | answered at once: version 1.27, the oldest the games take without a warning |
| `InitializeIrNopShared` | the reports go to the program's shared memory instead (Giants): its status byte at `0x08`; at `0x10` the first packet, the next one and the count; at `0x20` a table of (offset in the ring, size), one entry per packet; then the ring, which holds each packet as `0xA5`, the network id, the size (one byte, or two with `0x40` set), the report and a CRC-8 |
| `ReleaseReceivedData` | that many packets freed from the start, the waiting reports written in their place |
| `ReceiveIrNop`, `ReceiveIrNopLarge` | the oldest report waiting (at most 32 wait), the count left; of the status reports only the newest waits: the host's portal sends one at every poll, the program reads one packet a frame, and its requests time out when their answers queue behind; in shared memory one goes in only when the program has read every packet, which Trap Team does every few frames |
| the receive, send and status events | signalled when a report comes, a frame goes, the status changes |

The portal is read at each vertical blank and after each send. A game talks to its portal only while it wants a
figure: a link in use over an empty portal is the request that opens the Toy Box (`ctr::ReadPortalPrompt`). `ARKEYAN_3DS_TRACE=1` logs every frame both ways
(`ir: out`, `ir: in`).

## Measures
Spyro's Adventure (Europe, 2026-12-24): after the first dialogue of Towersight Fields the game opens `ir:USER`, asks
the portal's version (`R`), activates it (`A`) and reads the status (`S`) of the emulated portal; with Dark Spyro on
it, it reads the figure (two blocks at a time, then one), lights the portal and summons Dark Spyro into the level.

Giants (Europe, 2026-12-24) reads one toy at a time into its Portaltron's two crystals, so a scripted run swaps
figures (`place=`, `remove=` in [scripted runs](services.md#scripted-runs)): Drill Sergeant, then a new Jet-Vac
(`new:100`), each block read twice; the game then plays Jet-Vac. Dark Spyro is read but never summoned there (the
same in the first crystal): untried why.

SuperChargers Racing (Europe, 2026-12-25) opens `ir:USER` only from the driver roster's portal tab. It takes one toy
at a time ("Too many toys" with two), initialises a blank figure it accepts (Stormblade, Jet Stream: `W` after reading
every block) and says "Wrong toy" to a vehicle where it wants a driver. A vehicle placed before its prompt shows is
read but not taken: lift the driver and place the vehicle once the prompt is up.

## Not done
The light colour is not shown. A real portal is untried; its `S` reports come as fast as the portal sends them, where
the dongle may pace them.
