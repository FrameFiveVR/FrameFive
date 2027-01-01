/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
/* Included before every source file of the app (gcc -include). */
#pragma once
#define NEXO_FRAME 1
/* The program's name, in one place. Test versions: FrameFive. The first public one: MARCA=FrameFive ./construir.sh */
#ifndef MARCA
#define MARCA "FrameFive"
#define MARCA_MIN "framefive"         /* for file and folder names */
#endif
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
const char *frame_pasta(void);        /* where settings and logs are kept */
const char *frame_programa(void);     /* the folder the program is in */
const char *frame_lingua(void);       /* "nl", "en", "pt" */
void frame_hz(int hz, int esperar, const char *por);   /* the display's rate for this app, through SteamVR; esperar = until it is set */
static inline int frame_hz_escolhido(int v) { return v == 0 ? 72 : v == 1 ? 90 : 120; }   /* the setting; "follows the game" starts at 120 */
void frame_sair(void);                /* ends the program; SteamOS goes back to its own menu */
int frame_bateria(void);              /* 0..100, +1000 while charging, -1 unknown */
