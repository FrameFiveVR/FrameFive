# NexoVR

Play native PS VR2 games on a Meta Quest, from a PS5 that can run homebrew. No PS VR2 headset needed.

Two pieces, and they find each other on the network (or over a USB cable between the Quest and the PS5):

- **NexoVR for Quest** (`app_quest/`): the app you put on. Library, settings, image, sound and controllers.
- **NexoVR for PS5** (`residente/`, `modulo/`, `captura/`): the payload (`NexoVR-PS5.elf`) that answers the game in place of the headset.

## Using it

1. Install `NexoVR.apk` on the Quest and open it.
2. Send `NexoVR-PS5.elf` to the console's payload loader.
3. Pick a game in the library. Tap the left menu button for the menu; hold it for one second to recenter.

Tested on a Quest 2 with a PS5 on firmware 13.60. Other Quest models and firmware versions have not been tested yet.
The original Quest gets its own lighter settings (`app_quest/src/aparelho.h`), worked out from its specs, not from a real one.
PS VR1 (PS4) games are experimental: some may not open or may close by themselves. Their part comes inside `NexoVR-PS5.elf`
(built from `vr1/`, on top of Ghost VR) and only starts when one of these games is opened from the NexoVR library; an empty file `/data/nexovr/sem_vr1` on the console turns it off.

## Building

`bash app_quest/construir.sh`, `bash construir_residente.sh`, `bash construir_captura.sh`. Tests: `testes/rodar*.sh` (Ubuntu/WSL).

## License

NexoVR is made by LPZ. GPL-3.0-or-later (`LICENSE`): you can use and change it, keeping the credit and giving your version
another name (`NOTICE.md`). Thanks to the projects in `CREDITS.md`. No game files or Sony libraries are included.
