# Credits

FrameFive is made by FrameFiveVR and is a changed version of NexoVR. NexoVR is made by LPZ and is free software under GPL-3.0-or-later (credit and name rules: `NOTICE.md`). It stands on the work of:

| Project | What we use | License |
|---|---|---|
| Ghost VR | PS VR1 games (`vr1/ghost/`), TV capture payload (`captura/`), and how to place a module inside a game | GPL-3.0-or-later |
| PS5VR | Test app, engine and build tools (`engine/`, `nativo/`, `src/app_vr.c`) | GPL-3.0 |
| HearBridge-PS5 (X-F1REBALL-X) | How to talk to a USB device from a payload; two sound helpers in `engine/` | GPL-3.0 |
| Othervisor (bps2414) | How to use the PS5 video encoder inside a game (`modulo/chip.c`), the image distance in the headset data, the "turn on your PS VR2" screen, and the coordinate systems and play area answers of the tracker (`src/fantasma.c`), and the size and use of the TV mirror memory (`modulo/oferta.h`) | GPL-3.0-or-later |
| ps5-encoder (jpsantosbembe) | Order of the calls and structures of the PS5 video encoder (`modulo/chip.c`) | public domain |
| VIVR | Reference for PS VR2 behavior | GPL-3.0 |
| elfldr (John Törnblom), via Ghost VR | `residente/pt.c`, `residente/pt.h` | GPL-3.0 |
| ps5-payload-sdk (John Törnblom) | Building the payloads | see the project |
| minih264 (lieff) | Software video encoder (`externos/minih264/`), with a fix of ours in the deblocking filter | CC0 |
| OpenXR loader (Khronos) and Android NDK glue | Quest app | Apache-2.0 |

PlayStation, PS5 and PS VR2 are trademarks of Sony Interactive Entertainment. Meta Quest is a trademark of Meta.
NexoVR is not affiliated with either.

The way the display rate is set (SteamVR's vrcmd, preferredRefreshRate) was learned from Moonlight XR for the Steam Frame (GPL-3.0).
Parts of the Steam Frame support follow OpenLink (AleStoCactus/openlink-steamframe, GPL-3.0).
