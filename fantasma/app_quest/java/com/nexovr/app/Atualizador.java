/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A versao nova do app, direto da pagina do projeto no GitHub. So o que nao existe em C no Android: HTTPS e o instalador.
 * Quem garante que o arquivo e nosso e o proprio Android: ele so aceita por cima um app com a mesma assinatura. */
package com.nexovr.app;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.os.Build;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

public final class Atualizador {
    private static final String PAGINA = "https://github.com/Lilpez/NexoVR/releases";
    private static final String AVISO = "com.nexovr.app.INSTALACAO";
    private static final int CONFIRMAR = 200, FALHOU = 300, DESISTIU = 301;
    private static final long MAIOR = 64L << 20;
    private static volatile int passo;
    private static boolean ouvindo;

    private Atualizador() {}

    private static HttpURLConnection abrir(String url, boolean seguir) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setInstanceFollowRedirects(seguir);
        c.setConnectTimeout(10000);
        c.setReadTimeout(15000);
        c.setRequestProperty("User-Agent", "NexoVR");
        return c;
    }

    /** "1.0.2", ou "" se nao deu para saber. A pagina "latest" so aponta para a da versao: basta ler para onde. */
    public static String ultima() {
        HttpURLConnection c = null;
        try {
            c = abrir(PAGINA + "/latest", false);
            String para = c.getHeaderField("Location");
            int i = para == null ? -1 : para.indexOf("/tag/v");
            String v = i < 0 ? "" : para.substring(i + 6);
            return v.matches("[0-9]{1,3}\\.[0-9]{1,3}\\.[0-9]{1,3}") ? v : "";
        } catch (Exception e) {
            return "";
        } finally {
            if (c != null) c.disconnect();
        }
    }

    /** 0..100 baixando, 200 esperando a pessoa confirmar, 300 nao deu, 301 a pessoa desistiu */
    public static int andamento() { return passo; }

    public static void instalar(final Activity a, final String versao, final String arquivo) {
        passo = 0;
        new Thread(() -> {
            try {
                File f = new File(a.getCacheDir(), "nexovr.apk");
                baixar(PAGINA + "/download/v" + versao + "/" + arquivo, f);
                conferir(a, f);
                entregar(a.getApplicationContext(), f);
            } catch (Exception e) {
                Log.w("NexoVR", "atualizar: " + e);
                passo = FALHOU;
            }
        }).start();
    }

    private static void baixar(String url, File f) throws IOException {
        HttpURLConnection c = abrir(url, true);
        try {
            if (c.getResponseCode() != 200) throw new IOException("resposta " + c.getResponseCode());
            long total = c.getContentLengthLong(), foi = 0;
            byte[] b = new byte[65536];
            try (InputStream de = c.getInputStream(); OutputStream para = new FileOutputStream(f)) {
                for (int n; (n = de.read(b)) > 0; ) {
                    para.write(b, 0, n);
                    foi += n;
                    if (foi > MAIOR) throw new IOException("grande demais");
                    if (total > 0) passo = (int) Math.min(100, foi * 100 / total);
                }
            }
            if (total > 0 && foi != total) throw new IOException("veio pela metade");
        } finally {
            c.disconnect();
        }
    }

    private static void conferir(Context c, File f) throws Exception {
        PackageInfo novo = c.getPackageManager().getPackageArchiveInfo(f.getPath(), 0);
        PackageInfo este = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
        if (novo == null || !novo.packageName.equals(este.packageName)) throw new IOException("nao e o NexoVR");
        if (novo.getLongVersionCode() <= este.getLongVersionCode()) throw new IOException("nao e mais novo");
    }

    private static synchronized void ouvir(Context c) {
        if (ouvindo) return;
        ouvindo = true;
        c.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context x, Intent i) {
                int s = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
                if (s == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                    Intent tela = i.getParcelableExtra(Intent.EXTRA_INTENT);
                    try {
                        x.startActivity(tela.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                        passo = CONFIRMAR;
                    } catch (RuntimeException e) {
                        Log.w("NexoVR", "atualizar: sem a tela de instalar: " + e);
                        passo = FALHOU;
                    }
                } else if (s != PackageInstaller.STATUS_SUCCESS) {
                    Log.w("NexoVR", "atualizar: " + s + " " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
                    passo = s == PackageInstaller.STATUS_FAILURE_ABORTED ? DESISTIU : FALHOU;
                }
            }
        }, new IntentFilter(AVISO), AVISO_SO_NOSSO, null);
    }
    /* so quem tem a nossa assinatura (o sistema entrega pelo nosso PendingIntent, em nosso nome) */
    private static final String AVISO_SO_NOSSO = "com.nexovr.app.permission.INSTALACAO";

    private static void entregar(Context c, File f) throws IOException {
        ouvir(c);
        PackageInstaller pi = c.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        p.setAppPackageName(c.getPackageName());
        int id = pi.createSession(p);
        try (PackageInstaller.Session s = pi.openSession(id)) {
            try (InputStream de = new FileInputStream(f); OutputStream para = s.openWrite("nexovr", 0, f.length())) {
                byte[] b = new byte[65536];
                for (int n; (n = de.read(b)) > 0; ) para.write(b, 0, n);
                s.fsync(para);
            }
            int marcas = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
            s.commit(PendingIntent.getBroadcast(c, id, new Intent(AVISO).setPackage(c.getPackageName()), marcas).getIntentSender());
        }
    }
}
