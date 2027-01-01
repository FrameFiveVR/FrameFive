/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: when to show the next picture of the game. Based on NexoVR by LPZ.
 * A game does not hand its pictures over evenly. Synapse (measured): two within 20 ms, then nothing for 31 ms. Each was made for
 * its own moment, 1/60 s after the one before, so shown the instant it comes in, the world jerks although 57 a second arrive.
 * Here each gets its own 1/60 s; one that comes early waits its turn. When there is nothing early, nothing waits. */
#pragma once

typedef struct { double vez, conta_de; int menor, sobra; } ritmo_t;

/* agora and batida (one refresh of the display) and passo (1/60 or 1/90 s) in ms; fila = pictures waiting. 1 = show the next one now. */
static inline int ritmo_agora(ritmo_t *r, double agora, double batida, double passo, int fila)
{
    if (!fila) return 0;
    if (fila < 3 && agora + batida * 0.5 < r->vez && r->vez - agora < 100) return 0;
    if (agora - r->vez > batida || r->vez - agora > 100) r->vez = agora;      /* late: the count starts again from here */
    /* always one left over for a whole second: that is only delay, so go a little faster until it is gone */
    if (fila - 1 < r->menor) r->menor = fila - 1;
    if (agora - r->conta_de > 1000) {
        r->sobra = r->conta_de > 0 && r->menor > 0;
        r->menor = 9;
        r->conta_de = agora;
    }
    r->vez += r->sobra ? passo * 0.9 : passo;
    return 1;
}
