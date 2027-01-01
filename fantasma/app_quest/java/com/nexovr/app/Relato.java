/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Manda um relato escrito pela pessoa. So sai do aparelho quando ela aperta Enviar. */
package com.nexovr.app;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

public final class Relato {
    private static final int MAIOR = 590 * 1024;

    private Relato() {}

    /** o codigo do relato ("4K7Q"), ou "" se nao deu */
    public static String enviar(String url, String arquivo) {
        HttpURLConnection c = null;
        try {
            byte[] b = Files.readAllBytes(Paths.get(arquivo));
            int n = Math.min(b.length, MAIOR);
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setConnectTimeout(10000);
            c.setReadTimeout(30000);
            c.setRequestMethod("POST");
            c.setRequestProperty("User-Agent", "NexoVR");
            c.setRequestProperty("Content-Type", "text/plain; charset=utf-8");
            c.setDoOutput(true);
            c.setFixedLengthStreamingMode(n);
            try (OutputStream o = c.getOutputStream()) { o.write(b, 0, n); }
            /* o Google responde com outro endereco, onde esta a resposta: seguir na mao, sem reenviar o relato */
            int r = c.getResponseCode();
            if (r == 302 || r == 303) {
                URL para = new URL(c.getURL(), c.getHeaderField("Location"));
                c.disconnect();
                if (!para.getProtocol().equals("https")) return "";
                c = (HttpURLConnection) para.openConnection();
                c.setConnectTimeout(10000);
                c.setReadTimeout(30000);
                r = c.getResponseCode();
            }
            if (r != 200) return "";
            ByteArrayOutputStream m = new ByteArrayOutputStream();
            try (InputStream i = c.getInputStream()) {
                byte[] p = new byte[64];
                for (int k; m.size() < 256 && (k = i.read(p)) > 0; ) m.write(p, 0, k);
            }
            String t = new String(m.toByteArray(), StandardCharsets.UTF_8).trim();
            return t.matches("OK [2-9A-Z]{4}") ? t.substring(3) : "";
        } catch (Exception e) {
            return "";
        } finally {
            if (c != null) c.disconnect();
        }
    }
}
