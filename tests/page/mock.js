// Fake robot for testing the control page: page + /api/x + /api/map on :8080, MJPEG stream on :8081 (like the ESP32 on :80/:81)
// The robot is simulated (mapsim.js): the page can switch it into Avoid mode and it drives around a virtual room.
// usage: node mock.js <path to app/index.html> <frames dir>
// test hooks: GET /sim?lift=0|1  /sim?nomap=0|1  /sim?mode=N  /sim?reset=1  /sim?score=1
'use strict';
const http = require('http'), fs = require('fs'), path = require('path');
const { Mapper, Robot, score } = require('./mapsim');
const PORT = +process.env.MOCK_PORT || 8080;             // the page here, the video on the next port
const PAGE = process.argv[2], FR = process.argv[3];
const frames = fs.readdirSync(FR).filter(f => f.endsWith('.jpg')).sort().map(f => fs.readFileSync(path.join(FR, f)));
let q = 0, nomap = false;
let rb = new Robot({ speedErr: 0.96, drift: 0.02, cone: 10 }), mp = new Mapper(256);
const T0 = Date.now();
const PARAMS = { 3: 15, 4: 40, 5: 20, 16: 60 };
let mapReqs = 0, mapBytes = 0;

// family + face AI (same contracts as kids_api_handler and face_glue.cpp / face_core.h on the ESP32)
const KIDS = { v: 1, kids: [{ id: 'k1', en: 'Sara', ar: '\u0633\u0627\u0631\u0629', img: 'k1.jpg' }, { id: 'k2', en: 'Omar', ar: '\u0639\u0645\u0631', img: 'k2.jpg' }], dancer: '', cheers: [] };
let dropKids = 0, lateKid = false;                       // /sim?dropkids=N loses the next N family list requests ; /sim?latekid=1 hides Sara from the list
let noface = false, faceBad = false, faceReqs = 0, facePeeks = 0, faceSt = 'off', faceSince = 0, faceLast = 0, faceSeq = 0, learned = false, nokids = false;
let k1 = 'name';                                         // /sim?k1=name|unk|gone : Sara recognised, seen as "?", or missed by the detector
function faceTick(t) {
  if (faceSt !== 'off' && t - faceLast > 3000) faceSt = 'off';
  if (faceSt === 'load' && t - faceSince > 800) { faceSt = 'learn'; faceSince = t; }
  if (faceSt === 'learn' && t - faceSince > 800) { faceSt = 'run'; learned = true; }
}
function faceJson(t) {
  const kids = learned && !nokids ? [['k1', 1], ['k2', faceBad ? 0 : 1]] : [];
  let faces = [];
  if (faceSt === 'run') {
    faceSeq++;
    const x = 120 + Math.round(80 * Math.sin(t / 700));
    faces = [[x, 110, x + 150, 290, 97, nokids || k1 === 'unk' ? '?' : 'k1', 71], [470, 150, 560, 260, 88, '?', 31], [300, 60, 330, 95, 62, '', 0]];
    if (k1 === 'gone') faces.shift();
  }
  return JSON.stringify({ v: 1, st: faceSt, w: 640, h: 480, seq: faceSeq, age: 90, ms: [38, 41, 252], faces, kids });
}

// app key (same formula as app_key.h / build.gradle) for a test password: requests with ?k=KEY are the app, the rest viewers
const KEY = require('crypto').createHash('sha256').update('NASSAR_CAR app key v1|mock-pass').digest('hex').slice(0, 32);
const fromApp = u => u.searchParams.get('k') === KEY;
// a line-by-line JS copy of Bridge::viewerAllowed (bridge_core.h)
function viewerAllowed(f) {
  const n = f.length, end = n - 1;
  if (n < 2 || f[0] !== '{' || f[end] !== '}') return false;
  let cmd = -1, nN = 0, d1 = false, i = 1;
  const dig = c => c >= '0' && c <= '9';
  while (i < end) {
    if (f[i] !== '"') return false;
    const k0 = ++i;
    while (i < end && f[i] !== '"') i++;
    if (i >= end) return false;
    const key = f.slice(k0, i);
    if (++i >= end || f[i] !== ':') return false;
    if (++i >= end) return false;
    if (f[i] === '"') {
      if (key !== 'H') return false;
      i++;
      while (i < end && f[i] !== '"') { if (!/[0-9A-Za-z]/.test(f[i])) return false; i++; }
      if (i >= end) return false;
      i++;
    } else {
      const neg = f[i] === '-'; if (neg) i++;
      let v = 0, digits = 0;
      while (i < end && dig(f[i]) && digits < 7) { v = v * 10 + (+f[i]); i++; digits++; }
      if (!digits) return false;
      if (key === 'N') { cmd = neg ? -v : v; nN++; } else if (key === 'D1') d1 = true; else return false;
    }
    if (i === end) break;
    if (f[i] !== ',') return false;
    i++;
  }
  if (nN !== 1 || (d1 && cmd !== 12)) return false;
  return cmd === 100 || cmd === 101 || cmd === 19 || cmd === 12;
}
const log = { app: [], viewer: [], denied: [], cam: { app: 0, viewer: 0 }, kidsDenied: 0, kidsPut: [], clearDenied: 0, viewerReqs: 0, appReqs: 0 };
const streams = new Set();                               // open videos: {app} ; two seats for browsers, the third is kept for the app (stream_core.h: Seats)
let streamBusy = 0, streamMax = 3;
let simD = null;                                         // /sim?d=… fixes the sonar distance in the status frames

// the robot runs in real time, 20 status frames a second, each fed to the map like the ESP32 bridge does
let last = rb.frame();
setInterval(() => { rb.tick(50); last = rb.frame(); mp.feed(last, rb.t); }, 50);   // simulated time: the robot moves exactly 50 ms per tick

http.createServer((req, res) => {
  const u = new URL(req.url, 'http://x');
  if (u.pathname === '/' || u.pathname === '/index.html') {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
    return res.end(fs.readFileSync(PAGE));
  }
  if (u.pathname === '/api/x') {
    let body = '';
    const app = fromApp(u);
    if (app) log.appReqs++; else log.viewerReqs++;
    req.on('data', c => { body += c; });
    req.on('end', () => {
      const out = [];
      const re = /\{[^{}]*\}/g;
      let m, flags = 0;
      while ((m = re.exec(body))) {
        if (!app && !viewerAllowed(m[0])) { flags |= 32; log.denied.push(m[0]); continue; }   // like api(viewer) in the bridge
        (app ? log.app : log.viewer).push(m[0]);
        let f; try { f = JSON.parse(m[0]); } catch (e) { continue; }
        if (f.N === 11) rb.setMode(f.D1 | 0);
        if (f.N === 100) rb.setMode(0);
        if (!f.H) continue;
        if (f.N === 12) out.push(JSON.stringify({ H: f.H, I: 'NASSAR_CAR', V: '2.2.0', W: 4, G: 1, U: 1, X: 0 }));
        else if (f.N === 16 && f.D2 === undefined && PARAMS[f.D1] !== undefined) out.push('{' + f.H + '_' + PARAMS[f.D1] + '}');
        else out.push('{' + f.H + '_ok}');
      }
      out.push(simD === null ? last : last.replace(/"d":-?\d+/, '"d":' + simD));
      q++;
      res.writeHead(200, { 'Content-Type': 'text/plain', 'Cache-Control': 'no-store' });
      res.end(JSON.stringify({ q: q, f: flags, a: 0, v: '1.4' }) + '\n' + out.join('\n') + '\n');
    });
    return;
  }
  if (u.pathname === '/api/map') {                       // same contract as map_handler + mapApi on the ESP32
    if (nomap) { res.writeHead(404); return res.end(); }
    const r = u.searchParams.get('r'), top = +(u.searchParams.get('top') || 0);
    if ((u.searchParams.has('clear') || u.searchParams.has('top')) && !fromApp(u)) { log.clearDenied++; res.writeHead(403); return res.end('view only'); }
    if (top > 0) mp.setTopSpeed(Math.min(top, 250));
    if (u.searchParams.get('clear') === '1') mp.clear();
    const since = r === null || +r < 0 ? 0xFFFFFFFF : (+r >>> 0);
    const b = mp.write(Mapper.maxBytes(256), since);
    mapReqs++; mapBytes += b.length;
    res.writeHead(200, { 'Content-Type': 'application/octet-stream', 'Cache-Control': 'no-store', 'Access-Control-Allow-Origin': '*' });
    return res.end(b);
  }
  if (u.pathname === '/api/face') {
    if (noface) { res.writeHead(404); return res.end(); }
    const t = Date.now();
    if (u.searchParams.get('peek') === '1') facePeeks++;
    else { faceReqs++; faceLast = t; if (faceSt === 'off') { faceSt = learned ? 'run' : 'load'; faceSince = t; } }
    faceTick(t);
    res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store', 'Access-Control-Allow-Origin': '*' });
    return res.end(faceJson(t));
  }
  if (u.pathname === '/api/cam') {                       // video quality: the app only
    if (!fromApp(u)) { log.cam.viewer++; res.writeHead(403); return res.end('view only'); }
    log.cam.app++; res.writeHead(200); return res.end('ok');
  }
  if (u.pathname === '/api/kids' && (req.method === 'POST' || u.searchParams.has('put') || u.searchParams.has('del')) && !fromApp(u)) {
    log.kidsDenied++; res.writeHead(403); return res.end('view only');
  }
  if (u.pathname === '/api/kids' && u.searchParams.has('put')) {   // the app saves a photo or the list: note what arrived (name, bytes, is it a JPEG)
    const parts = [];
    req.on('data', d => parts.push(d));
    req.on('end', () => {
      const b = Buffer.concat(parts);
      log.kidsPut.push([u.searchParams.get('put'), b.length, b[0] === 0xff && b[1] === 0xd8 ? 1 : 0]);
      res.writeHead(200, { 'Content-Type': 'text/plain' }); res.end('ok');
    });
    return;
  }
  if (dropKids > 0 && req.method === 'GET' && (u.pathname === '/api/kids' || u.pathname === '/kids/kids.json')) { dropKids--; return req.socket.destroy(); }
  if (u.pathname === '/api/kids' && req.method === 'GET') {
    res.writeHead(200, { 'Content-Type': 'application/json' });
    return res.end(JSON.stringify({ ok: 1, total: 1572864, used: 40000, files: [['kids.json', 200], ['k1.jpg', 20000], ['k2.jpg', 20000]] }));
  }
  if (u.pathname.startsWith('/kids/')) {
    const f = u.pathname.slice(6);
    if (f === 'kids.json') { res.writeHead(200, { 'Content-Type': 'application/json' }); return res.end(JSON.stringify(nokids ? { v: 1, kids: [] } : lateKid ? Object.assign({}, KIDS, { kids: KIDS.kids.slice(1) }) : KIDS)); }
    if (f === 'k1.jpg' || f === 'k2.jpg') { res.writeHead(200, { 'Content-Type': 'image/jpeg' }); return res.end(frames[f === 'k1.jpg' ? 1 : 2]); }
    res.writeHead(404); return res.end();
  }
  if (u.pathname === '/sim') {
    const p = u.searchParams;
    if (p.has('noface')) noface = p.get('noface') === '1';
    if (p.has('facebad')) faceBad = p.get('facebad') === '1';
    if (p.has('nokids')) nokids = p.get('nokids') === '1';
    if (p.has('facereset')) { faceReqs = facePeeks = 0; faceSt = 'off'; learned = false; k1 = 'name'; }
    if (p.has('k1')) k1 = p.get('k1');
    if (p.has('dropkids')) dropKids = +p.get('dropkids');
    if (p.has('latekid')) lateKid = p.get('latekid') === '1';
    if (p.has('turn')) rb.h += +p.get('turn');             // the car turns by so many degrees at once
    if (p.has('seats')) { streamMax = +p.get('seats') || 3; streamBusy = 0; }
    if (p.has('d')) simD = p.get('d') === '' ? null : +p.get('d');
    if (p.has('logreset')) { log.app = []; log.viewer = []; log.denied = []; log.cam = { app: 0, viewer: 0 }; log.kidsPut = []; log.kidsDenied = log.clearDenied = log.viewerReqs = log.appReqs = 0; }
    if (p.has('log')) { res.writeHead(200, { 'Content-Type': 'application/json' }); return res.end(JSON.stringify(Object.assign({ key: KEY, streamsApp: [...streams].filter(x => x.app).length, streams: streams.size, streamBusy }, log))); }
    faceTick(Date.now());
    if (p.has('lift')) rb.lift = p.get('lift') === '1';
    if (p.has('nomap')) nomap = p.get('nomap') === '1';
    if (p.has('mode')) rb.setMode(+p.get('mode'));
    if (p.has('reset')) { rb = new Robot({ speedErr: 0.96, drift: 0.02, cone: 10 }); mp = new Mapper(256); mapReqs = mapBytes = 0; }
    const s = score(mp, rb, 0);
    res.writeHead(200, { 'Content-Type': 'application/json' });
    return res.end(JSON.stringify({ faceReqs, facePeeks, faceSt, m: rb.m, st: rb.st, lift: rb.lift, rev: mp.rev, path: mp.pathN, active: mp.active, lost: mp.lost, mapReqs, mapBytes,
                                    coverage: s.coverage, precision: s.wallsNearTrue, posErr: s.posErr }));
  }
  if (u.pathname.startsWith('/api/')) { res.writeHead(200, { 'Content-Type': 'text/plain' }); return res.end('ok'); }
  res.writeHead(404); res.end();
}).listen(PORT, '127.0.0.1');

http.createServer((req, res) => {
  if (!req.url.startsWith('/stream')) { res.writeHead(404); return res.end(); }
  const me = { app: fromApp(new URL(req.url, 'http://x')) };
  const web = [...streams].filter(x => !x.app).length;
  if (streams.size >= streamMax || (!me.app && streamMax > 1 && web >= streamMax - 1)) {
    streamBusy++; res.writeHead(503, { 'Content-Type': 'text/plain', 'Access-Control-Allow-Origin': '*', Connection: 'close' }); return res.end('video is busy: too many viewers');
  }
  streams.add(me);
  const B = '123456789000000000000987654321';
  res.writeHead(200, { 'Content-Type': 'multipart/x-mixed-replace;boundary=' + B, 'Access-Control-Allow-Origin': '*', 'X-Framerate': '20' });
  let i = 0;
  const t = setInterval(() => {
    const jpg = frames[i++ % frames.length];
    res.write('\r\n--' + B + '\r\nContent-Type: image/jpeg\r\nContent-Length: ' + jpg.length + '\r\n\r\n');
    res.write(jpg);
  }, 50);
  const bye = () => { clearInterval(t); streams.delete(me); };
  req.on('close', bye); res.on('close', bye);
}).listen(PORT + 1, '127.0.0.1');

console.log('mock robot ready on :8080 (page, api, map) and :8081 (stream)');
