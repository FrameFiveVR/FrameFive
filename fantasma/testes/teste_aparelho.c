/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Regras por aparelho: o Quest 1 novo, e Quest 2/3 exatamente como antes. */
#include "../app_quest/src/aparelho.h"
#include <stdio.h>
static int ruim;
static void ver(int ok, const char *o) { printf("%s: %s\n", ok ? "certo" : "ERRADO", o); ruim |= !ok; }
/* as contas da versao aprovada (principal.c em 67c3885), N_OLHO = 4 */
static int melhor0(int f) { return f ? 0 : 1; }
static int degrau0(int f, int res, int nivel)
{
    if (res == 4 && f) return 0;
    if (res >= 1 && res <= 3) return 4 - res;
    if (nivel >= 1 && nivel <= 4) return nivel - 1 < melhor0(f) ? melhor0(f) : nivel - 1;
    return f ? 0 : 2;
}
int main(void)
{
    ver(ap_tipo("Quest", "monterey") == AP_FRACO && ap_tipo("Quest 2", "hollywood") == AP_COMUM && ap_tipo("Quest Pro", "seacliff") == AP_COMUM &&
        ap_tipo("Quest 3", "eureka") == AP_FORTE && ap_tipo("Quest 3S", "panther") == AP_FORTE && ap_tipo("", "") == AP_COMUM, "cada modelo no seu lugar");
    int igual = 1;
    for (int t = 0; t <= 2; t += 2) {
        for (int res = -1; res <= 7; res++) {
            int r0 = res < 0 || res > (t ? 4 : 3) ? 0 : res;
            if (r0 == 3) r0 = 2;
            igual &= ap_res(t, res) == r0;
            for (int n = 0; n <= 4; n++) igual &= ap_degrau(t, r0, n) == degrau0(t == 2, r0, n);
        }
        igual &= ap_melhor(t) == melhor0(t == 2) && ap_pior(t) == 3;
        for (double q = 0; q < 130; q += 0.5)
            for (int s = 0; s < 2; s++) igual &= ap_hz(t, q, s) == (q > 78 ? 90.0f : (q > 30 && q < 66) ? 120.0f : 0.0f);
        for (int k = 5000; k <= 150000; k += 5000) igual &= ap_kbps(t, 0, k) == k && ap_kbps(t, 1, k) == k;
    }
    ver(igual, "Quest 2, Pro, 3 e 3S: igual a versao aprovada em todas as combinacoes");
    int dentro = 1;
    for (int res = 0; res <= 7; res++)
        for (int n = 0; n <= 6; n++) { const int d = ap_degrau(AP_FRACO, ap_res(AP_FRACO, res), n); dentro &= d >= ap_melhor(AP_FRACO) && d <= ap_pior(AP_FRACO); }
    ver(dentro, "Quest 1: sempre entre 1440x1584 e 2016x2218");
    ver(OLHO[ap_degrau(AP_FRACO, 0, 0)][0] == 1728 && OLHO[ap_degrau(AP_FRACO, 5, 0)][0] == 1440 && OLHO[ap_degrau(AP_FRACO, 6, 0)][0] == 1728, "Quest 1: comeca em 1728x1901");
    ver(ap_hz(AP_FRACO, 90, 1) == 72 && ap_hz(AP_FRACO, 60, 1) == 60 && ap_hz(AP_FRACO, 60, 0) == 72 && ap_hz(AP_FRACO, 5, 1) == 0, "Quest 1: 72 Hz, ou 60 se a tela aceitar");
    ver(ap_kbps(AP_FRACO, 0, 100000) == 50000 && ap_kbps(AP_FRACO, 1, 150000) == 70000 && ap_kbps(AP_FRACO, 0, 30000) == 30000, "Quest 1: 50 Mbps no Wi-Fi, 70 no cabo");
    return ruim;
}
