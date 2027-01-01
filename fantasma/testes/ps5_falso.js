// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
// Faz o papel do PS5 para a ponte, no PC: o app (UDP) e a gravacao (TCP 9768),
// com o video de video_falso.py. Uso, em terminais separados:
//   python testes/video_falso.py && node testes/ps5_falso.js
//   FAN_TESTE=1 FAN_PORTA=8445 node quest/ponte.js 127.0.0.1     e abrir http://127.0.0.1:8445
'use strict';
const fs = require('fs'), net = require('net'), udp = require('dgram').createSocket('udp4');
const v = fs.readFileSync(__dirname + '/../build/falso.h264'), aus = [];
let ini = -1;
for (let i = 0; i + 4 < v.length; i++) if (!v[i] && !v[i + 1] && !v[i + 2] && v[i + 3] === 1 && (v[i + 4] & 31) === 9) { if (ini >= 0) aus.push(v.subarray(ini, i)); ini = i; }
aus.push(v.subarray(ini));
const temTipo = (b, t) => { for (let i = 0; i + 3 < b.length; i++) if (!b[i] && !b[i + 1] && b[i + 2] === 1 && (b[i + 3] & 31) === t) return true; return false; };
console.log('quadros', aus.length, 'completos', aus.filter(a => temTipo(a, 5)).length);
let cli = null, chave = false, seq = 0, sess = 0, n = 0;
const msg = (tipo, ch, d, t) => { const c = Buffer.alloc(40); c.writeUInt32LE(0x31435647, 0); c[4] = tipo; c[5] = ch; c.writeUInt16LE(1280, 6); c.writeUInt32LE(d.length, 8); c.writeUInt16LE(720, 12); c.writeBigUInt64LE(t, 16); return Buffer.concat([c, d]); };
const manda = b => udp.send(b, 47360, '127.0.0.1');
setInterval(() => { const b = Buffer.alloc(16); b.write('FANH'); manda(b); }, 1000);
udp.on('message', m => {
  if (m.toString('latin1', 0, 4) !== 'FAN1') return;
  seq = m.readUInt32LE(4); sess = m.readUInt32LE(8);
  const b = Buffer.alloc(16); b.write('FANR'); b.writeUInt32LE(seq, 4); b.writeUInt32LE(sess, 8); manda(b);
});
let t0 = performance.now();
setInterval(() => {
  while (performance.now() - t0 > 16.667) {
    t0 += 16.667;
    const c = n % 256, y = 20 * Math.PI / 180 * Math.sin(2 * Math.PI * c / 256), b = Buffer.alloc(64);
    b.write('FANQ'); b.writeUInt32LE(n, 4); b.writeUInt32LE(seq, 8);
    [0, 1.6, 0, 0, Math.sin(y / 2), 0, Math.cos(y / 2), 1.84 * 1.15, .95 * 1.15, 1.33 * 1.15, 1.33 * 1.15].forEach((x, i) => b.writeFloatLE(x, 16 + 4 * i));
    manda(b);
    const a = aus[c], k = temTipo(a, 5);
    if (cli) { if (k) chave = true; if (chave) cli.write(msg(3, k ? 1 : 0, a, process.hrtime.bigint())); }
    n++;
  }
}, 2);
net.createServer(s => {
  s.once('data', h => { console.log('pedido', [...Array(8)].map((_, i) => h.readUInt32LE(4 * i)).join(' ')); s.write(msg(1, 0, aus[0].subarray(0, 60), 0n)); cli = s; chave = false; });
  s.on('close', () => { if (cli === s) cli = null; console.log('saiu'); }); s.on('error', () => {});
}).listen(9768, '127.0.0.1');
