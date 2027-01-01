# Credits

NexoVR is made by LPZ and is free software under GPL-3.0-or-later (credit and name rules: `NOTICE.md`). It stands on the work of:

| Project | What we use | License |
|---|---|---|
| Ghost VR | PS VR1 games (`vr1/ghost/`), TV capture payload (`captura/`), and how to place a module inside a game | GPL-3.0-or-later |
| PS5VR | Test app, engine and build tools (`engine/`, `nativo/`, `src/app_vr.c`) | GPL-3.0 |
| HearBridge-PS5 (X-F1REBALL-X) | How to talk to a USB device from a payload; two sound helpers in `engine/` | GPL-3.0 |
| Othervisor (bps2414) | How to use the PS5 video encoder inside a game (`modulo/chip.c`), the image distance in the headset data, the "turn on your PS VR2" screen, and the coordinate systems and play area answers of the tracker (`src/fantasma.c`), and putting back functions that some copies of a game skip (`residente/saltos.h`) | GPL-3.0-or-later |
| ps5-encoder (jpsantosbembe) | Order of the calls and structures of the PS5 video encoder (`modulo/chip.c`) | public domain |
| VIVR | Reference for PS VR2 behavior | GPL-3.0 |
| elfldr (John Törnblom), via Ghost VR | `residente/pt.c`, `residente/pt.h` | GPL-3.0 |
| ps5-payload-sdk (John Törnblom) | Building the payloads | see the project |
| minih264 (lieff) | Software video encoder (`externos/minih264/`), with a fix of ours in the deblocking filter | CC0 |
| OpenXR loader (Khronos) and Android NDK glue | Quest app | Apache-2.0 |

## Community fixes (1.0.3)

Corrections sent by players, under GPL-3.0-or-later, merged into 1.0.3:

| From | What | Where |
|---|---|---|
| emanuelskiller (issue #12) | Controller regression of 1.0.2, "sound but no image" games (layers/clock/screen), ~200 ms Wi-Fi stalls, and keeping 4K steadier | `modulo/`, `src/` |
| rousseauxy (PRs #13–#16) | PS VR1: lighter crash handling, bare-hand tracking for the DualSense; Quest app: steadier controllers, "Close game" from the menu | `vr1/`, `src/cabeca*`, `app_quest/` |
| neiove (issue #17) | PS VR1 eboot loaded outside 0x400000 (Danganronpa VR) | `vr1/ghost/ps4/payload/main.c` |
| SwitchPr0 (fork NexoVR-14.42) | PS VR1 on firmware 14.42 (pager table offset) | `vr1/ghost/ps4/payload/selfpager.c` |

PlayStation, PS5 and PS VR2 are trademarks of Sony Interactive Entertainment. Meta Quest is a trademark of Meta.
NexoVR is not affiliated with either.
