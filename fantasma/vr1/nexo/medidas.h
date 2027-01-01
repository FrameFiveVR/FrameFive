/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A imagem que vai ao Quest nos jogos de PS VR1: o tamanho STREAM de modulo/espelho.c, ja provado no app. */
#pragma once
#define NX_LARG   2688
#define NX_ALT    1536
#define NX_FAIXA_DE(alt) (((alt) * 5 + 50) / 100)
#define NX_FAIXA  NX_FAIXA_DE(NX_ALT)
#define NX_MAX    ((size_t)3840 * 2160 * 3 / 2)   /* a maior imagem do chip de video (chip.c) */
#define NX_OLHO_L (NX_LARG / 2)
#define NX_OLHO_A (NX_ALT - NX_FAIXA)
