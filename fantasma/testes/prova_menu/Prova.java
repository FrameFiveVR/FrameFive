/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Roda dentro do Quest pelo app_process, sem abrir o app: desenha as telas do menu e grava em arquivo. */
public class Prova {
    static native void telas(String pasta);
    public static void main(String[] a) throws Exception {
        try { Class.forName("android.graphics.Typeface").getMethod("loadPreinstalledSystemFontMap").invoke(null); } catch (Throwable t) { System.out.println("fontes: " + t); }
        System.load(a[0] + "/libprova.so");
        telas(a[0]);
        System.exit(0);
    }
}
