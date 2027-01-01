// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
// A ponte: entrega a pagina ao navegador do Quest, leva a cabeca ao PS5 e traz
// o video da TV.
//   node ponte.js <IP do PS5>
// Com o Quest: HTTPS/WSS na 8443 (o navegador so libera VR assim).
// Com o app do PS5: porta 47360 do PC, UDP ou TCP, numa ligacao que o PS5 abre
// (um app de PS5 nao pode escutar). Com a gravacao (fantasma-captura.elf): a
// ponte liga na 9768 do PS5 enquanto alguem assiste (captura/gv_capture_proto.h).
'use strict';
const https = require('https'), http = require('http'), dgram = require('dgram'), crypto = require('crypto');
const fs = require('fs'), path = require('path'), os = require('os'), net = require('net');
const { execFileSync } = require('child_process');

const PS5 = process.argv[2], PORTA = Number(process.env.FAN_PORTA || 8443), PORTA_PS5 = 47360, PORTA_VIDEO = 9768;
const TESTE = !!process.env.FAN_TESTE;       // http puro em 127.0.0.1, para testar a pagina no PC
const TAM = 80;
if (!PS5 || !net.isIPv4(PS5)) { console.error('uso: node ponte.js <IP do PS5>'); process.exit(1); }
const hora = () => new Date().toTimeString().slice(0, 8);
/* Tudo o que a ponte diz tambem vai para build/ponte.log, para quem cuida do codigo ler sem olhar a janela. */
const ARQ_LOG = path.join(__dirname, '../build/ponte.log');
const diz = (...a) => {
  const linha = [hora(), ...a].map(x => typeof x === 'string' ? x : require('util').inspect(x)).join(' ');
  console.log(linha);
  try { fs.appendFileSync(ARQ_LOG, linha + '\n'); } catch { }
};

/* -- certificado ------------------------------------------------------------ */
const dir = path.join(__dirname, '..', 'build', 'ponte');
const ips = Object.values(os.networkInterfaces()).flat().filter(a => a.family === 'IPv4').map(a => a.address).sort();
// um certificado por conjunto de enderecos: o navegador compara o endereco com o certificado
const id = crypto.createHash('sha1').update(ips.join()).digest('hex').slice(0, 8);
const chave = path.join(dir, `chave-${id}.pem`), cert = path.join(dir, `cert-${id}.pem`);
if (!fs.existsSync(cert)) {          // certificado so desta maquina, nunca vai para o projeto publico
  fs.mkdirSync(dir, { recursive: true });
  const exe = ['C:/Program Files/Git/mingw64/bin/openssl.exe', 'openssl'].find(e => e === 'openssl' || fs.existsSync(e));
  execFileSync(exe, ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '365', '-sha256', '-subj', '/CN=fantasma',
    '-addext', 'subjectAltName=DNS:localhost,' + ips.map(i => 'IP:' + i).join(), '-addext', 'extendedKeyUsage=serverAuth',
    '-keyout', chave, '-out', cert], { stdio: 'ignore' });
}

/* -- pagina ----------------------------------------------------------------- */
function pagina(q, r) {
  diz('pagina pedida:', q.socket.remoteAddress, q.method, q.url);
  if (q.method !== 'GET' || (q.url !== '/' && q.url !== '/index.html')) { r.writeHead(404); return r.end(); }
  r.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
  r.end(fs.readFileSync(path.join(__dirname, 'index.html')));
}
const srv = https.createServer({ key: fs.readFileSync(chave), cert: fs.readFileSync(cert) }, pagina);
srv.on('tlsClientError', (e, t) => diz('certificado recusado ou conexao cortada:', t.remoteAddress, e.code || e.message));
const desvio = http.createServer((q, r) => {   // quem digita sem "https://"
  const h = String(q.headers.host || '').split(':')[0];
  if (!ips.includes(h) && h !== 'localhost') { r.writeHead(404); return r.end(); }
  diz('http -> https:', q.socket.remoteAddress);
  r.writeHead(302, { Location: `https://${h}:${PORTA}/`, 'Cache-Control': 'no-store' }); r.end();
});

/* -- websocket: mensagens inteiras, sem fragmentos ---------------------------- */
function quadro(op, dados) {
  const n = dados.length, c = Buffer.alloc(n < 126 ? 2 : n < 65536 ? 4 : 10);
  c[0] = 0x80 | op;
  if (n < 126) c[1] = n;
  else if (n < 65536) { c[1] = 126; c.writeUInt16BE(n, 2); }
  else { c[1] = 127; c.writeBigUInt64BE(BigInt(n), 2); }
  return Buffer.concat([c, dados]);
}
function websocket(q, s, aoReceber, aoFechar) {
  const k = q.headers['sec-websocket-key'], e = q.socket.encrypted ? 'https://' : 'http://';
  if (!k || q.headers.origin !== e + q.headers.host) { s.destroy(); return false; }   // so a propria pagina
  s.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' +
    crypto.createHash('sha1').update(k + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64') + '\r\n\r\n');
  s.setNoDelay(true);
  let b = Buffer.alloc(0), fim = false;
  s.on('data', d => {
    b = Buffer.concat([b, d]);
    while (b.length >= 6) {
      let len = b[1] & 127, i = 2;
      if (!(b[1] & 128) || len === 127) return s.destroy();
      if (len === 126) { if (b.length < 8) break; len = b.readUInt16BE(2); i = 4; }
      if (b.length < i + 4 + len) break;
      const op = b[0] & 15, m = Buffer.from(b.subarray(i + 4, i + 4 + len));
      for (let j = 0; j < len; j++) m[j] ^= b[i + (j & 3)];
      b = b.subarray(i + 4 + len);
      if (op === 8) return s.end();
      if (op === 9) s.write(quadro(10, m)); else aoReceber(op, m);
    }
  });
  const f = () => { if (!fim) { fim = true; aoFechar(); } };
  s.on('close', f); s.on('error', f);
  return true;
}

/* -- cabeca: Quest <-> app do PS5 --------------------------------------------- */
const udp = dgram.createSocket('udp4');
let quest = null, n = 0, ecos = 0, ps5udp = null, ps5tcp = null, caminho = '';
const oi = Buffer.alloc(TAM); oi.write('FANO', 'latin1');
const TAMANHOS = { FANH: 16, FANR: 16, FANQ: 64 };
function doPS5(m, responder, nome) {
  const t = m.toString('latin1', 0, 4);
  if (TAMANHOS[t] !== m.length) return;
  if (caminho !== nome) diz('PS5 ligado por', caminho = nome);
  if (t === 'FANH') return responder(oi);
  if (t === 'FANR') ecos++;
  if (quest && quest.writableLength < 4096) quest.write(quadro(2, Buffer.from(m)));
}
/* build/curva.txt (0, 1 ou 2, ver src/cabeca.h): troca a curva da imagem com o jogo aberto */
let curva = 0;
function ajustar(m) {
  let c = 0;
  try { c = Number(fs.readFileSync(path.join(__dirname, '../build/curva.txt'), 'utf8').trim()) || 0; } catch { }
  if (c < 0 || c > 2) c = 0;
  if (c !== curva) diz('curva da imagem:', curva = c);
  m.writeFloatLE(c, 44);
}
function paraPS5(m) {
  if (ps5tcp) { if (ps5tcp.writableLength < 1600) ps5tcp.write(m); }   // atrasado: pula, a proxima e mais nova
  else if (ps5udp) udp.send(m, ps5udp.port, ps5udp.address);
}
udp.on('error', e => diz('rede:', e.message));
udp.on('message', (m, de) => {
  if (de.address !== PS5) return;
  ps5udp = de;
  doPS5(m, r => udp.send(r, de.port, de.address), 'UDP');
});
if (process.env.FAN_SO_TCP) udp.close(); else udp.bind(PORTA_PS5);
net.createServer(s => {
  if (s.remoteAddress !== PS5) return s.destroy();
  s.setNoDelay(true);
  if (ps5tcp) ps5tcp.destroy();
  ps5tcp = s;
  let b = Buffer.alloc(0);
  s.on('data', d => {
    b = Buffer.concat([b, d]);
    while (b.length >= 4) {
      const t = TAMANHOS[b.toString('latin1', 0, 4)];
      if (!t) return s.destroy();
      if (b.length < t) break;
      doPS5(b.subarray(0, t), r => s.write(r), 'TCP');
      b = b.subarray(t);
    }
  });
  const fim = () => { if (ps5tcp === s) { ps5tcp = null; caminho = ''; diz('PS5 saiu'); } };
  s.on('close', fim); s.on('error', fim);
}).on('error', e => diz('porta do PS5:', e.message)).listen(PORTA_PS5, '0.0.0.0');

function ligarCabeca(q, s) {
  if (!websocket(q, s, (op, m) => {
    if (op === 2 && m.length === TAM) { if (m[3] === 0x31) n++; if (m[3] === 0x56) ajustar(m); paraPS5(m); }   // "FAN1" a cabeca, "FANC" um controle
    if (op === 1) diz('Quest:', m.toString('utf8').slice(0, 2000).replace(/[^\x20-\x7e\u00a0-\u00ff]/g, '?'));
  }, () => { if (quest === s) { quest = null; diz('Quest saiu'); } })) return;
  if (quest) quest.destroy();
  quest = s;
  diz('Quest ligado:', s.remoteAddress);
}

/* -- video: gravacao do PS5 -> Quest ------------------------------------------- */
// Para a pagina: 16 bytes (tipo u8, chave u8, largura u16, altura u16, 0 u16,
// captura em ns u64) e depois o conteudo. Tipos: 1 pronto, 2 erro, 3 imagem.
let video = null;

/* -- fonte alternativa: o MODULO do jogo codifica e disca pra ca (porta 47361) --
   FAN_FONTE=modulo usa o encoder por software do modulo no lugar da captura da TV.
   O modulo fala o mesmo protocolo da captura (cabecalho de 40 bytes). */
const FONTE = process.env.FAN_FONTE || 'captura', PORTA_VIDEO_MOD = Number(process.env.FAN_PORTA_MODULO || 47361);
let modBitrate = 40000;
const enviarBitrate = () => {
  if (!modConn) return;
  const b = Buffer.alloc(5); b[0] = 0x42; b.writeUInt32LE(modBitrate, 1); modConn.write(b);
};
let modConn = null, modReady = null, modSink = null;   // modSink = { mandar } da pagina atual
let amostraFrames = process.env.FAN_FRAMES ? 0 : 120;
const amostraVideo = process.env.FAN_FRAMES || '';
if (FONTE === 'modulo') net.createServer(s => {
  s.on('error', () => {});
  s.setNoDelay(true);
  if (modConn && modConn !== s) modConn.destroy();
  modConn = s;
  diz('video-modulo: PS5 conectou', s.remoteAddress);
  const h = Buffer.alloc(32); h.writeUInt32LE(0x31435647, 0); h.writeUInt32LE(1, 4); s.write(h); enviarBitrate();   // ajuste inicial e qualidade
  let partes = [], tem = 0, cab = null;
  const tirar = k => { let b = partes.length === 1 ? partes[0] : Buffer.concat(partes, tem); partes = [b.subarray(k)]; tem -= k; return b.subarray(0, k); };
  s.on('data', d => {
    partes.push(d); tem += d.length;
    for (;;) {
      if (!cab) {
        if (tem < 40) return;
        const b = tirar(40);
        if (b.readUInt32LE(0) !== 0x31435647 || b.readUInt32LE(8) > 16 << 20) { diz('video-modulo: fluxo estranho'); return s.destroy(); }
        cab = { tipo: b[4], chave: b[5] & 1, w: b.readUInt16LE(6), n: b.readUInt32LE(8), h: b.readUInt16LE(12), t: b.readBigUInt64LE(16) };
      }
      if (tem < cab.n) return;
      const m = tirar(cab.n), k = cab; cab = null;
      if (k.tipo === 5) diz('modulo:', m.toString('utf8'));
      else if (k.tipo === 9) { const arq = path.join(__dirname, '..', 'provas', 'tela_crua_' + Date.now() + '.bin'); fs.writeFileSync(arq, m); diz('modulo: quadro cru salvo', m.length, 'bytes ->', arq); }
      else if (k.tipo === 1) {
        if (!modReady) {
          const nals = []; for (let i = 0; i + 4 < m.length && nals.length < 12; i++) if (!m[i] && !m[i+1] && m[i+2] === 1) nals.push((m[i+3] & 31) + '@' + (i + 3)); diz('modulo tipo1', k.w + 'x' + k.h, k.n, 'bytes; NALs tipo@pos:', nals.join(' '));
          if (process.env.FAN_DUMP && modConn) { const c0 = modConn; const iv = setInterval(() => { if (modConn !== c0) return clearInterval(iv); modConn.write('D'); }, 8000); }   // um quadro cru a cada 8 s
        }
        modReady = { w: k.w, h: k.h, b: Buffer.from(m) }; if (modSink) modSink.mandar(1, m, 0, k.w, k.h);
      }
      else if (k.tipo === 3) { if (!modConn._logou3) { modConn._logou3 = 1; diz('modulo tipo3', k.n, 'bytes, chave', k.chave, 'inicio', m.subarray(0, 20).toString('hex')); } if (amostraFrames < 120) { fs.appendFileSync(amostraVideo, m); if (++amostraFrames === 120) diz('amostra: 120 quadros salvos'); } if (modSink) modSink.mandar(3, m, k.chave, k.w, k.h, k.t); }
    }
  });
  s.on('close', () => { if (modConn === s) { modConn = null; modReady = null; } diz('video-modulo: caiu'); });
}).on('error', e => diz('porta video-modulo:', e.message)).listen(PORTA_VIDEO_MOD, '0.0.0.0');
function ligarVideo(q, s) {
  const u = new URL(q.url, 'http://x').searchParams;
  const res = { 3: 3, 4: 4, 5: 5, 6: 6 }[u.get('res')] || 5, mbps = Math.min(150, Math.max(5, Number(u.get('mbps')) || 40));
  const hevc = u.get('hevc') === '1' ? 1 : 0;
  const audio = u.get('audio') === '0' ? 0 : 1;   /* som do jogo ligado por padrao; &audio=0 desliga */
  if (video) video.destroy();
  let ps = null, fechado = false, espera = null, esperarChave = false;
  const est = { quadros: 0, bytes: 0, pulados: 0 };
  const mandar = (tipo, dados, ch = 0, w = 0, h = 0, t = 0n) => {
    const c = Buffer.alloc(16);
    c[0] = tipo; c[1] = ch; c.writeUInt16LE(w, 2); c.writeUInt16LE(h, 4); c.writeBigUInt64LE(t, 8);
    s.write(quadro(2, Buffer.concat([c, dados])));
  };
  const rel = setInterval(() => {
    if (est.quadros || est.pulados) diz(`video: ${(est.quadros / 5).toFixed(1)} por s, ${(est.bytes * 8 / 5e6).toFixed(1)} Mbps, pulados ${est.pulados}`);
    est.quadros = est.bytes = est.pulados = 0;
  }, 5000);
  if (!websocket(q, s, (op, m) => { if (op === 1 && m.toString() === 'K') { if (FONTE === 'modulo' && modConn) modConn.write('K'); else if (ps) ps.write('K'); } }, () => {
    fechado = true; clearInterval(rel); clearTimeout(espera);
    if (video === s) video = null;
    if (modSink && modSink.s === s) modSink = null;
    if (ps) { ps.end('S'); ps.destroySoon(); }
    diz('video: o Quest saiu');
  })) return clearInterval(rel);
  video = s;
  if (FONTE === 'modulo') {   // fonte = encoder por software do modulo (sem a captura da TV)
    diz(`video: pedido (fonte modulo), ${hevc ? 'HEVC' : 'H.264'}`);
    modSink = { mandar, s };
    modBitrate = mbps * 1000; enviarBitrate();
    if (modReady) mandar(1, modReady.b, 0, modReady.w, modReady.h);
    if (modConn) modConn.write('K');   // pede keyframe pra configurar logo
    if (!audio) return;
  }
  diz(`video: pedido, tamanho ${res}, ${mbps} Mbps, ${hevc ? 'HEVC' : 'H.264'}${audio ? ', com som' : ', mudo'}`);
  (function ligar() {
    const c = net.connect(Number(process.env.FAN_PORTA_VIDEO || PORTA_VIDEO), PS5);
    ps = c;
    c.setNoDelay(true);
    let ultimoPCM = Date.now(), pacotesPCM = 0, picoPCM = 0;
    const vigiaAudio = FONTE === 'modulo' && audio ? setInterval(() => {
      if (Date.now() - ultimoPCM > 5000) {
        diz('audio: sem amostras por 5 segundos; reabrindo captura');
        c.end('S'); c.destroySoon();
      }
    }, 1000) : null;
    c.once('close', () => clearInterval(vigiaAudio));
    let partes = [], tem = 0, cab = null, avisou = false;
    const tirar = k => { let b = partes.length === 1 ? partes[0] : Buffer.concat(partes, tem); partes = [b.subarray(k)]; tem -= k; return b.subarray(0, k); };
    c.on('connect', () => {
      const h = Buffer.alloc(32);
      [0x31435647, 1, FONTE === 'modulo' ? 0 : res, 60, hevc, mbps * 1000, audio, 0].forEach((v, i) => h.writeUInt32LE(v, 4 * i));   // campo 5: HEVC (1)/H.264 (0); campo 6: som (1)/mudo (0)
      c.write(h);
    });
    c.on('data', d => {
      partes.push(d); tem += d.length;
      for (;;) {
        if (!cab) {
          if (tem < 40) return;
          const b = tirar(40);
          cab = { tipo: b[4], chave: b[5] & 1, w: b.readUInt16LE(6), n: b.readUInt32LE(8), h: b.readUInt16LE(12), t: b.readBigUInt64LE(16) };
          if (b.readUInt32LE(0) !== 0x31435647 || cab.n > 16 << 20) { diz('video: mensagem estranha'); return c.destroy(); }
        }
        if (tem < cab.n) return;
        const m = tirar(cab.n), k = cab;
        cab = null;
        if (FONTE === 'modulo' && k.tipo !== 4 && k.tipo !== 5) {
          if (k.tipo === 2) diz('audio: ERRO', m.toString('utf8'));
          continue;
        }
        if (k.tipo === 5) diz('gravacao:', m.toString('utf8'));
        else if (k.tipo === 1) { diz(`video: gravando ${k.w}x${k.h}; ajustes ${m.toString('hex')}`); mandar(1, m, 0, k.w, k.h); }
        else if (k.tipo === 2) { avisou = true; diz('video: ERRO', m.toString('utf8')); mandar(2, m); }
        else if (k.tipo === 3) {
          // Wi-Fi atrasado: joga fora ate a proxima imagem completa, em vez de acumular atraso
          if (s.writableLength > 600000 && !esperarChave) { esperarChave = true; c.write('K'); }
          if (esperarChave && (!k.chave || s.writableLength > 300000)) { est.pulados++; continue; }
          esperarChave = false;
          est.quadros++; est.bytes += k.n;
          mandar(3, m, k.chave, k.w, k.h, k.t);
        }
        else if (k.tipo === 4) {
          ultimoPCM = Date.now();
          for (let j = 0; j + 4 <= m.length; j += 4) picoPCM = Math.max(picoPCM, Math.abs(m.readFloatLE(j)));
          if (++pacotesPCM % 250 === 0) { diz('audio: PCM encaminhado, pico', picoPCM.toFixed(4)); picoPCM = 0; }
          mandar(4, m, 0, 0, 0, k.t);
        }   // som do jogo (PCM float estereo 48k) -> Quest
      }
    });
    c.on('error', e => { if (!avisou) { avisou = true; diz('video: sem gravacao no PS5:', e.code); if (!fechado && FONTE !== 'modulo') mandar(2, Buffer.from('gravação desligada')); } });
    c.on('close', () => { if (!fechado && ps === c) espera = setTimeout(ligar, 2000); });
  })();
}

/* -- portas --------------------------------------------------------------------- */
const entrar = (q, s) => {
  const c = q.url.split('?')[0];
  if (c === '/cabeca') ligarCabeca(q, s); else if (c === '/video') ligarVideo(q, s); else s.destroy();
};
srv.on('upgrade', entrar);
const claro = http.createServer(pagina);
claro.on('upgrade', entrar);
const porta = net.createServer(s => {
  s.on('error', () => {});
  s.setTimeout(10000, () => s.destroy());
  s.once('data', d => {              // 0x16 = comeco de TLS
    s.setTimeout(0); s.pause(); s.unshift(d);
    (d[0] === 0x16 ? srv : TESTE ? claro : desvio).emit('connection', s);
    process.nextTick(() => s.resume());
  });
});
setInterval(() => { if (n || ecos) diz(`cabeca: ${(n / 5).toFixed(0)} por s, respostas do PS5: ${(ecos / 5).toFixed(0)} por s`); n = ecos = 0; }, 5000);
porta.on('error', e => { console.error('nao abriu:', e.message); process.exit(1); });
desvio.on('error', () => {});        // a porta 80 e so comodidade
if (!TESTE) desvio.listen(80, '0.0.0.0');
porta.listen(PORTA, TESTE ? '127.0.0.1' : '0.0.0.0', () => {
  diz('PS5:', PS5);
  for (const [nome, l] of Object.entries(os.networkInterfaces()))
    for (const a of l) if (a.family === 'IPv4' && !a.internal) diz(`Quest: https://${a.address}:${PORTA}   (${nome})`);
});
