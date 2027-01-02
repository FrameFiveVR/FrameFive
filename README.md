![FrameFive](docs/banner.png)

# FrameFive 1.0.0 (beta)

Play the PS VR2 games on your own PS5 with a Steam Frame, over Wi-Fi. No PS VR2 and no PC in between.

**A native app, made for the Steam Frame.** FrameFive runs directly on SteamOS. It is not an Android or Quest app, so there is no Android layer in between.

Made by **FrameFiveVR**. The code it builds on is credited under [License and credits](#license-and-credits).

> **This is a beta. Use it at your own risk.**
> It runs on a PS5 that can start homebrew. A game or the console can crash. Back up your saves first, and keep the PS5 off PSN.
> FrameFive is not a product of Valve, Sony or Meta. Report problems here.

*Nederlands: zie [LEESMIJ.md](fantasma/app_frame/pacote/LEESMIJ.md).*

## What you need

- A Steam Frame in developer mode.
- A PS5 that can already load payloads (ELF files). FrameFive does not jailbreak anything. **Tested on firmware 9.60 only.**
- Your own PS VR2 games, installed on the PS5.
- Good Wi-Fi: the PS5 preferably on a network cable, the Frame on 5 or 6 GHz.

FrameFive contains no games and no Sony files. Please don't ask for games here.

## Install

### On the Steam Frame: with FrameDrop (easiest)

You need a Windows PC with [FrameDrop](https://framedropvr.com/), on the same Wi-Fi as the Frame.

1. On the Frame, turn on **Settings > System > Enable Developer Mode**.
2. Pair once: on the Frame choose **Settings > Developer > Pair new host**, click **Pair** in FrameDrop and approve it on the Frame.
3. Click **[Install with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fraw.githubusercontent.com%2FFrameFiveVR%2FFrameFive%2Fmain%2Finstall%2Fframefive.json)** and confirm.

   Or by hand: download `FrameFive-1.0.0.zip` from Releases, unpack it and drop the `FrameFive` folder into FrameDrop.
4. If FrameDrop asks what to start, choose `framefive`.
5. FrameFive is now in your Steam library on the Frame. The cover art appears after you start FrameFive once and restart the Frame.

To update, install the new version the same way.

### On the Steam Frame: open the firewall (once)

In desktop mode on the Frame, open Konsole and run:

    sudo firewall-cmd --permanent --add-port=47360/tcp --add-port=47360/udp --add-port=47361/tcp --add-port=47362/tcp
    sudo firewall-cmd --reload

To undo it: the same with `--remove-port`.

### On the PS5

Download `FrameFive-1.0.0.elf` from Releases. You load it before playing, see below.

The ELF has its own number and only gets a new one when something changes on the PS5. A new version of the app usually works with the ELF you already have. If not, FrameFive says so.

## Play

1. Close every game on the PS5, and every menu or message on the TV. Wait 1 minute.
2. Load `FrameFive-1.0.0.elf` with your own payload loader. The TV says "FrameFive 1.0.0 ready".
3. Start FrameFive on the Frame. It finds the PS5 by itself and shows your VR games. Pick one.

Load the ELF again after the PS5 was off or restarted. After rest mode that is normally not needed.

| Steam Frame | PlayStation |
|---|---|
| Right A, B | Cross, Circle |
| Right X, Y | Square, Triangle |
| D-pad down, up | Square, Triangle |
| D-pad left | Create |
| Menu (right) | Options; hold 1 second to recenter |
| Triggers | L2, R2 |
| Grips or bumpers | L1, R1 |
| Stick clicks | L3, R3 |
| View (left) | FrameFive menu; hold 1 second to recenter |

Do you aim too high or too low? Settings, Controllers, **Aim angle**. It starts at 30 degrees, as we tested it; every hand is different.

## Games

Tried on one PS5 (firmware 9.60) and one Steam Frame, mostly in short sessions. Everything was tested over Wi-Fi, on purpose: I like to play without a cable.

| Game | How it runs |
|---|---|
| Synapse | Playable; 40 to 55 pictures a second, differs per start |
| Another Fisherman's Tale | Good |
| Red Matter | Good, about 74 pictures a second. Played for 35 minutes, now and then a short hitch |
| Red Matter 2 | Good |
| The 7th Guest VR | Good |
| Moss | Good, now and then a hitch |
| Moss: Book II | Good, about 55 pictures a second; short test |
| Horizon Call of the Mountain | Steady, 60 pictures a second, sharpest in the middle. Choose the option with eye tracking in the game itself: you then choose in its menus by turning your head. The headset's real eye tracking is a test: Settings, Advanced, **Eye tracking**, then restart FrameFive. The picture is then sharpest where you look, but the headset can think more often that you took it off, and show black for half a second |
| Hubris | Reasonable, about 55 pictures a second; short test |
| The Walking Dead: Saints & Sinners | Good, with all sounds; now and then a hitch |
| After the Fall | The start of the game runs well, 60 pictures a second. After that it asks for an online connection and goes no further without one |

Did you try another one? Open an issue and say how it went.

Many games? The three small squares at the top right of the library change the size: large, medium or small. That works for the covers and for the list.

## Known problems

- **Close every menu and message on the TV before you start a game.** With a PS5 menu open, a game can stay black or you can miss your hands. FrameFive works around this, but maybe not in every game. Did it happen? Close the menu, switch on the normal PS5 controller and start the game again.
- Made for Wi-Fi only.
- The PS5 also plays the sound on the TV. Mute the TV or the soundbar; the headset keeps its sound.
- Short hitches when Wi-Fi drops something. Settings, Wi-Fi, **Spare the Wi-Fi** makes the pictures smaller. Off is the sharpest; try Light first.
- **The picture goes fully black for half a second?** The Steam Frame then thinks you took it off. On the Frame, go to VR Settings, Startup / Shutdown, **Presence Sensor** and choose high sensitivity. Update the Frame first if that choice is not there.
- After hours of play the PS5 can become slower. Restart it.
- Sound but no picture: the Frame's video decoder can get stuck. FrameFive keeps trying and says so; a restart of the Frame helps.
- PS VR1 games have not been tested.
- The app does not update itself.

## Report a problem

1. In FrameFive: Settings, Report, **Make a log file**. Best while the PS5 is still connected, right after it went wrong.
2. The app puts everything in one file: `FrameFive-logs/report-(date).txt` in your home folder on the Frame.
3. Open an [issue](../../issues) here, write what happened and drag that file into it.

How to get the file off the Frame:

- **On the Frame itself:** switch to Desktop Mode, open this page in the browser, and pick the file from the folder `FrameFive-logs` in your home folder.
- **From a Windows PC:** turn on Developer Mode on the Frame. Connect with [WinSCP](https://winscp.net/) over SFTP: host `frame` (or the Frame's IP address), user `steamos`, and the password you set on the Frame. Open `FrameFive-logs` and drag the newest `report-...txt` to your PC.

Nothing is sent by itself. The file holds the logs of the app and the PS5: your games and technical details, without your network addresses. Issues are public.

This is a hobby project, so answers can take a while.

A game that runs well is worth a report too: then it goes in the list for everyone.

## Want to help?

You are welcome. You don't have to be a programmer:

- **Test games** and say how they run, above all on another PS5 firmware than 9.60.
- **Improve the code:** open a pull request, or an issue first if it is something big.
- **Work together:** do you make something for the Steam Frame or PS VR2 yourself? Open an issue, and let's see what we can share.

Everyone who helps is named here, if they want that.

## What FrameFive adds

- An OpenXR app for SteamOS on ARM64: video decoder, sound, controllers and refresh rate for the Steam Frame.
- Works with the hardware video encoder on firmware 9.60.
- All sounds in The Walking Dead: Saints & Sinners, by taking less memory from that game.
- Games that send their first pictures very early no longer stay black (The 7th Guest VR).
- After rest mode nothing is sent to the ELF loader by itself.
- Pictures go out in small pieces, with room for the next ones, so that lost Wi-Fi packets hurt less.
- English and Dutch.

## For developers: build it yourself

You don't need this to play; the downloads under Releases are ready to use.

- The app: `fantasma/app_frame/construir.sh arm64` (Ubuntu 24.04, `gcc-aarch64-linux-gnu`; set `OXR_SDK` and `NEXO_ELF`).
- The package: `fantasma/app_frame/empacotar.sh <folder>`.
- The PS5 program: `fantasma/construir_residente.sh`, with the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk).

The PS5 program also carries the PS VR1 part from the official NexoVR 1.0.3 release, unchanged; its source is in `fantasma/vr1`.

## Disclaimer

- FrameFive is a free hobby project, made in spare time. It is not a commercial product and there is no promise of support or updates.
- It is meant for playing **games you own**, on **your own** PS5 and Steam Frame. We do not support piracy. FrameFive contains no games, no Sony files and no keys, and does not help you get them. Issues that ask for games, or link to them, are closed.
- FrameFive does not jailbreak a console and gives no help with that. Modified consoles can lose their warranty or be banned from online services. What is allowed differs per country; check that yourself.
- Use it at your own risk. It comes without any warranty. The makers are not liable for damage, lost data or bans, as far as the law allows.
- VR can cause nausea or dizziness. Stop if you feel unwell, and keep the space around you clear.
- Not affiliated with, or approved by, Sony, Valve, Meta or LPZ. PlayStation, PS5, PS VR2, Steam and Steam Frame are trademarks of their owners.

## License and credits

FrameFive is made by FrameFiveVR. It is a changed version for the Steam Frame, **Based on NexoVR by LPZ** (https://github.com/Lilpez/NexoVR).

Built with the help of Claude.

Do you use the FrameFive parts in your own project? You are welcome to. Keep the copyright lines and write "Based on FrameFive by FrameFiveVR" in your README or credits. See `NOTICE.md`.

GPL-3.0-or-later, with the additional terms in [NOTICE.md](NOTICE.md). Other people's work is listed in [CREDITS.md](CREDITS.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
