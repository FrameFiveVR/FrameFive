// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
// Grava alguns segundos direto da gravacao do PS5 em build/prova.h264, sem o Quest.
//   node provar_captura.js <IP do PS5> [3|4|5|6 tamanho] [Mbps] [segundos]
'use strict';
const net = require('net'), fs = require('fs');
const [ip, res = 5, mbps = 40, seg = 8] = process.argv.slice(2);
const s = net.connect(9768, ip), out = [];
let b = Buffer.alloc(0), n = 0, ch = 0, bytes = 0, t0 = 0, t1 = 0, maior = 0, dim = '', idades = [];
s.setNoDelay(true);
s.on('connect', () => { const h = Buffer.alloc(32); [0x31435647, 1, +res, 60, 0, mbps * 1000, 0, 0].forEach((v, i) => h.writeUInt32LE(v, 4 * i)); s.write(h); });
s.on('data', d => {
  b = Buffer.concat([b, d]);
  while (b.length >= 40) {
    const k = b.readUInt32LE(8); if (b.length < 40 + k) return;
    const m = Buffer.from(b.subarray(40, 40 + k)), tipo = b[4];
    if (tipo === 5 || tipo === 2) console.log(tipo === 2 ? 'ERRO' : 'log', m.toString());
    if (tipo === 1) console.log('pronto', b.readUInt16LE(6) + 'x' + b.readUInt16LE(12), m.toString('hex'));
    if (tipo === 3) {
      const t = performance.now(); if (t1) maior = Math.max(maior, t - t1); t1 = t; if (!t0) t0 = t;
      dim = b.readUInt16LE(6) + 'x' + b.readUInt16LE(12); idades.push(Number(b.readBigUInt64LE(24) - b.readBigUInt64LE(16)) / 1e6);
      n++; ch += b[5] & 1; bytes += k; out.push(m);
    }
    b = b.subarray(40 + k);
  }
});
s.on('error', e => console.log('rede', e.message));
const fim = () => {
  const d = (t1 - t0) / 1000; idades.sort((a, c) => a - c);
  console.log(`${n} quadros ${dim}, ${((n - 1) / d).toFixed(1)} por s, ${(bytes * 8 / d / 1e6).toFixed(1)} Mbps, ${ch} completos, maior vao ${maior.toFixed(1)} ms; no PS5 da captura ao envio: meio ${idades[n >> 1]?.toFixed(1)} ms, pior ${idades[n - 1]?.toFixed(1)} ms`);
  fs.writeFileSync(__dirname + '/../build/prova.h264', Buffer.concat(out)); process.exit();
};
s.on('close', fim); setTimeout(() => { s.end('S'); setTimeout(fim, 1500); }, seg * 1000);
