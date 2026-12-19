// يختبر العرض التجريبي المبني (demo/space) في متصفح حقيقي بلا واجهة: الشاشتان ، القيادة ، كل زر في «جرّب» ، السحب في الغرفة ،
// اللغتان ، والشاشات الضيقة. لا يتصل بالإنترنت ، ويفشل إن طلبت الصفحة أي عنوان خارجي.
//   python demo/build.py && node demo/test.js        (ONLY='phone' node demo/test.js لجزء واحد ؛ BROWSER=<path> لمتصفح آخر)
'use strict';
const http = require('http'), fs = require('fs'), path = require('path'), { spawn } = require('child_process');
const DIR = path.join(__dirname, 'space'), OUT = path.join(__dirname, 'out'), PORT = 8190, DBG = 9346;
const BROWSER = [process.env.BROWSER, 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Google/Chrome/Application/chrome.exe', '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser',
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'].find(p => p && fs.existsSync(p));
const TYPE = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.md': 'text/plain' };
const sleep = ms => new Promise(r => setTimeout(r, ms));
let pass = 0, fail = 0;
function check(ok, what, extra) { if (ok) pass++; else fail++; console.log((ok ? 'PASS ' : 'FAIL ') + what + (extra !== undefined ? '  [' + extra + ']' : '')); }

const server = http.createServer((req, res) => {
  const f = path.join(DIR, path.basename(req.url.split('?')[0]) || 'index.html');
  if (!fs.existsSync(f)) { res.writeHead(404); return res.end(); }
  res.writeHead(200, { 'Content-Type': TYPE[path.extname(f)] || 'application/octet-stream', 'Cache-Control': 'no-store' });
  res.end(fs.readFileSync(f));
});

(async function () {
  if (!BROWSER) throw new Error('No Edge/Chrome found: set BROWSER=<path>');
  fs.rmSync(OUT, { recursive: true, force: true }); fs.mkdirSync(OUT, { recursive: true });
  await new Promise(r => server.listen(PORT, '127.0.0.1', r));
  const prof = path.join(OUT, 'profile');
  const edge = spawn(BROWSER, ['--headless=new', '--remote-debugging-port=' + DBG, '--user-data-dir=' + prof, '--no-first-run', 'about:blank'], { stdio: 'ignore' });
  const gone = new Promise(r => edge.on('close', r));
  let ver = null;
  for (let i = 0; i < 150 && !ver; i++) { await sleep(200); try { ver = await (await fetch('http://127.0.0.1:' + DBG + '/json/version')).json(); } catch (e) { /* */ } }
  const ws = new WebSocket(ver.webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0; const wait = {}; let onEvent = null;
  ws.addEventListener('message', ev => { const m = JSON.parse(ev.data); if (m.id && wait[m.id]) { wait[m.id](m); delete wait[m.id]; } else if (onEvent) onEvent(m); });
  const send = (method, params, sessionId) => new Promise((res, rej) => {
    const i = ++id; wait[i] = m => (m.error ? rej(new Error(method + ': ' + m.error.message)) : res(m.result));
    ws.send(JSON.stringify({ id: i, method, params: params || {}, sessionId }));
  });

  async function scenario(name, opts, body) {
    if (process.env.ONLY && !new RegExp(process.env.ONLY).test(name)) return;
    console.log('\n=== ' + name + ' ===');
    const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
    const { sessionId: s } = await send('Target.attachToTarget', { targetId, flatten: true });
    const errors = [], asked = [];
    onEvent = m => {
      if (m.sessionId !== s) return;
      if (m.method === 'Runtime.exceptionThrown') errors.push(m.params.exceptionDetails.exception ? m.params.exceptionDetails.exception.description : m.params.exceptionDetails.text);
      if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') errors.push(m.params.args.map(a => a.value || a.description).join(' '));
      if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') errors.push(m.params.entry.text + ' ' + (m.params.entry.url || ''));
      if (m.method === 'Network.requestWillBeSent') asked.push(m.params.request.url);
    };
    for (const d of ['Runtime', 'Page', 'Log', 'Network']) await send(d + '.enable', {}, s);
    await send('Emulation.setDeviceMetricsOverride', { width: opts.w, height: opts.h, deviceScaleFactor: opts.dpr || 1, mobile: !!opts.mobile }, s);
    if (opts.mobile) await send('Emulation.setTouchEmulationEnabled', { enabled: true }, s);
    await send('Page.navigate', { url: 'http://127.0.0.1:' + PORT + '/index.html?lang=' + (opts.lang || 'en') }, s);
    const ev = async x => {
      const r = await send('Runtime.evaluate', { expression: x, awaitPromise: true, returnByValue: true, userGesture: true }, s);
      if (r.exceptionDetails) throw new Error(x.slice(0, 120) + ' -> ' + (r.exceptionDetails.exception || {}).description);
      return r.result.value;
    };
    const until = async (x, ms) => { const t = Date.now(); for (;;) { let v = false; try { v = await ev(x); } catch (e) { /* not there yet */ } if (v) return v; if (Date.now() - t > (ms || 8000)) return false; await sleep(100); } };
    const shot = async f => fs.writeFileSync(path.join(OUT, f + '.png'), Buffer.from((await send('Page.captureScreenshot', { format: 'png' }, s)).data, 'base64'));
    const mouse = (type, x, y) => send('Input.dispatchMouseEvent', { type, x, y, button: 'left', buttons: type === 'mouseReleased' ? 0 : 1, clickCount: 1 }, s);
    const key = (type, k) => send('Input.dispatchKeyEvent', { type, key: k, code: k }, s);
    for (let i = 0; i < 20 && await ev('document.hidden'); i++) { await send('Page.bringToFront', {}, s); await sleep(100); }
    await ev("window.A=()=>document.querySelector('#app').contentWindow;window.V=()=>document.querySelector('#web').contentWindow;" +
      "window.act=k=>document.querySelector('[data-act='+k+']').click();window.fast=ms=>{for(let t=0;t<ms;t+=50)World.tick(50)};" +
      "window.skipWho=()=>{const w=A().document.querySelector('#whoSheet');if(!w.hidden)A().document.querySelector('#whoSkip').click()};1");
    const ONE = n => n + '().__nassar&&' + n + "().__nassar.Link.state==='ok'";
    if (opts.mobile) check(await until(ONE('A')) && !(await ev('!!V().__nassar')), 'the phone is connected, the laptop waits for its tab');
    else check(await until(ONE('A') + '&&' + ONE('V')), 'both screens are connected');
    await body({ ev, until, shot, mouse, key, send, s });
    const outside = asked.filter(u => !/^(http:\/\/127\.0\.0\.1:8190\/|blob:|data:|about:)/.test(u)), files = [...new Set(asked.filter(u => /^http/.test(u)).map(u => new URL(u).pathname))];
    check(outside.length === 0, 'nothing is requested from outside', outside.slice(0, 3).join(' '));
    check(files.every(f => ['/index.html', '/app.html', '/world.js'].includes(f)), 'and only the files of the demo are read', files.join(' '));
    check(errors.length === 0, 'no errors', errors.slice(0, 3).join(' | ').slice(0, 400));
    onEvent = null;
    await send('Target.closeTarget', { targetId });
  }
  // every box inside its parent screen, no sideways scrolling, no text cut in the buttons
  const FITS = "(function(){var b=[];if(document.documentElement.scrollWidth>innerWidth+0.5)b.push('page wider than the window: '+document.documentElement.scrollWidth);" +
    "document.querySelectorAll('.btn,.act,.act b,.act span,figcaption,h1,.top p,.views button,iframe,.plan,.about').forEach(function(e){var r=e.getBoundingClientRect();if(!r.width)return;if(r.left<-0.5||r.right>innerWidth+0.5)b.push((e.id||e.className||e.tagName)+' off screen');if(e.scrollWidth>e.clientWidth+1&&getComputedStyle(e).display!=='inline'&&e.tagName!=='IFRAME')b.push((e.textContent||e.id).slice(0,20)+' cut')});return b.join(', ')})()";

  try {
    await scenario('desktop', { w: 1366, h: 820 }, async ({ ev, until, shot, mouse, key }) => {
      check(await ev("A().document.querySelector('#app').dataset.role==='app'&&V().document.querySelector('#app').dataset.role==='viewer'"), 'the phone drives, the laptop watches');
      check(await until("A().__nassar.Video.alive&&V().__nassar.Video.alive"), 'the video plays on both');
      check(await ev("World.viewers()") === 2, 'from one shared stream');
      check(await until("!A().document.querySelector('#whoSheet').hidden"), 'the phone asks who is driving');
      await until("Array.from(A().document.querySelectorAll('#whoList img')).every(i=>i.naturalWidth===256)");
      await shot('desktop-1-start');
      check(await ev("A().document.querySelectorAll('#whoList img').length") === 2 && await ev("Array.from(A().document.querySelectorAll('#whoList img')).every(i=>i.naturalWidth===256)"), 'with the two pictures');
      await ev("A().document.querySelector('#whoList button').click()");
      check(await ev("/blob:/.test(A().document.querySelector('#stick .knob').style.backgroundImage)"), 'the chosen child is on the stick');
      check(await ev(FITS) === '', 'everything fits', await ev(FITS));
      const f0 = await ev('[World.frames,performance.now()]'); await sleep(2000); const f1 = await ev('[World.frames,performance.now()]');
      const fps = (f1[0] - f0[0]) / (f1[1] - f0[1]) * 1000;
      check(fps > 12, 'the video is smooth', fps.toFixed(1) + ' fps');
      check(await until("V().__nassar.Faces.view.some(e=>e.id==='k1')"), 'Sara has a name on the laptop');
      check(await until("A().__nassar.Faces.view.some(e=>e.id==='k1')"), 'and on the phone');

      const y0 = await ev('World.y'); await ev("document.querySelector('#reset').focus()");
      await key('keyDown', 'ArrowUp'); await sleep(900);
      check(await ev('World.m') === 1 && await ev('World.y') > y0 + 8, 'the arrow keys drive without touching the phone first', (await ev('World.y')).toFixed(0));
      await key('keyUp', 'ArrowUp'); await until('Math.abs(World.v)<1');
      check(await ev('Math.abs(World.v)<1'), 'and the car stops when they are released');
      const st = await ev("(function(){var f=document.querySelector('#app').getBoundingClientRect(),r=A().document.querySelector('#stick').getBoundingClientRect();return [f.left+r.left+r.width/2,f.top+r.top+r.height/2]})()");
      const h0 = await ev('World.h');
      await mouse('mousePressed', st[0], st[1]); await mouse('mouseMoved', st[0] + 45, st[1] - 10); await sleep(700);
      check(await ev('World.h') > h0 + 15, 'the stick turns the car to the right', (await ev('World.h-' + h0)).toFixed(0) + ' deg');
      await mouse('mouseReleased', st[0] + 45, st[1] - 10);
      check(await until('!World.drive&&World.a===0'), 'and letting go stops it');

      await ev("World.place(0,255,0);World.setMode(1);World.command");
      await key('keyDown', 'ArrowUp'); await sleep(1500);
      check(await ev('World.d') > 5 && await ev("World.guard||World.d<=World.g+3"), 'the guard stops it before the wall', await ev('World.d') + ' cm');
      await key('keyUp', 'ArrowUp');

      const denied = await ev("World.denied"), m0 = await ev('World.m');
      await ev("World.api(false,'POST',new URL('http://x/api/x?s=0'),'{\"N\":11,\"D1\":3}')");
      check(await ev('World.denied') === denied + 1 && await ev('World.m') === m0, 'a browser cannot drive');
    });

    await scenario('try these', { w: 1366, h: 820 }, async ({ ev, until, shot, mouse }) => {
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()');
      await ev("act('avoid')");
      check(await until("World.m===3&&A().__nassar.T.m===3&&V().__nassar.T.m===3"), 'avoid: both screens show the mode');
      check(await until("!A().document.querySelector('#mapBox').hidden&&A().__nassar.RoomMap.rev>0"), 'the map opens on the phone');
      await ev('fast(60000)');
      const track = await ev("(function(){var t=World.trail,x=t.map(p=>p[0]),y=t.map(p=>p[1]);return [t.length,Math.max(...x)-Math.min(...x),Math.max(...y)-Math.min(...y),Math.min(...x),Math.max(...x),Math.min(...y),Math.max(...y)]})()");
      check(track[1] > 120 && track[2] > 120, 'it explores the room', track.map(v => Math.round(v)).join(' '));
      check(track[3] > -150 && track[4] < 250 && track[5] > -100 && track[6] < 300, 'and stays inside it');
      await sleep(900); await shot('try-avoid');
      check(await ev("document.querySelector('[data-act=avoid]').getAttribute('aria-pressed')") === 'true', 'its button is marked');
      await ev("V().document.querySelector('#estop').dispatchEvent(new (V().PointerEvent)('pointerdown',{bubbles:true}))");
      check(await until('World.m===0'), 'Stop on the laptop stops the car');

      await ev("document.querySelector('#reset').click()");
      check(await until("World.m===0&&World.x===0&&A().__nassar&&A().__nassar.Link.state==='ok'&&A().__nassar.Video.alive&&V().__nassar&&V().__nassar.Video.alive"), 'start over brings everything back');
      check(await ev('World.viewers()') === 2, 'without leaving old viewers behind', await ev('World.viewers()'));
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()');
      await ev("act('face')");
      check(await until("!World.turn&&V().__nassar.Faces.view.some(e=>e.id==='k2')", 9000), 'next person: Omar is named');
      await sleep(300); await shot('try-face');
      await until('!A().document.querySelector("#qL").disabled');
      await ev("act('face')");
      check(await until("!World.turn&&V().__nassar.Faces.view.some(e=>e.id==='?')", 9000), 'then the visitor gets a question mark');
      check(await until("!V().__nassar.Faces.view.some(e=>e.id==='k1'||e.id==='k2')", 600), 'and the names of the others left with them');
      await sleep(300); await shot('try-visitor');

      await ev("act('line')"); await sleep(300);
      check(await ev('World.m===2&&World.s>0'), 'line: the car stands on it', await ev('World.s'));
      let worst = 0, turned = 0;
      for (let i = 0; i < 40; i++) { worst = Math.max(worst, await ev("(function(){var w=0;for(var i=0;i<24;i++){World.tick(50);w=Math.max(w,Math.abs(Math.hypot(World.x+7*Math.sin(World.h*Math.PI/180)-85,World.y+7*Math.cos(World.h*Math.PI/180)-140)-105))}return w})()")); }
      turned = await ev('World.h');
      check(worst < 4, 'and never leaves it', worst.toFixed(1) + ' cm');
      check(turned > 360, 'for a full round', turned.toFixed(0) + ' deg');
      check(await ev("World.trail.every(p=>p[0]>-60)"), 'without touching anything');
      await sleep(400); await shot('try-line');

      await ev("act('follow')"); await sleep(1500); await ev('fast(3000)');
      check(await ev('World.m===4&&World.d>=18&&World.d<=32'), 'follow: it keeps its distance', await ev('World.d') + ' cm');
      const x0 = await ev('World.x');
      for (let i = 0; i < 20; i++) { await ev("World.people[1].x=Math.min(225,World.people[1].x+2)"); await ev('fast(150)'); }
      await ev('fast(2500)');
      check(await ev('World.x') > x0 + 15 && await ev('World.d<=34'), 'and moves when the person moves', (await ev('World.x-' + x0)).toFixed(0) + ' cm');
      await shot('try-follow');

      await ev("act('dance')");
      check(await until("World.m===5&&A().__nassar.T.k>=0&&A().__nassar.T.j===1"), 'dance: the phone knows the routine');
      check(await until("!A().document.querySelector('#party').hidden"), 'and the party starts');
      const d0 = await ev('[World.x,World.y]'); await sleep(2500); await shot('try-dance'); await ev('fast(58000)');
      check(await ev("World.dance.r") === 1 || await ev("World.dance.r") === 5, 'all five routines run', await ev("World.dance.r"));
      check(await ev('Math.hypot(World.x-' + d0[0] + ',World.y-' + d0[1] + ')') < 60, 'near one place', (await ev('Math.hypot(World.x-' + d0[0] + ',World.y-' + d0[1] + ')')).toFixed(0) + ' cm');
      await ev("act('dance')");
      check(await ev('World.m') === 0, 'a second press stops it');

      await ev("act('scan')");
      check(await until("A().__nassar.Radar.pts.length>=17&&!A().__nassar.Radar.busy", 15000), 'sweep: the radar is filled', await ev("A().__nassar.Radar.pts.length") + ' points');
    });

    await scenario('room and settings', { w: 1180, h: 700 }, async ({ ev, until, shot, mouse }) => {
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()');
      check(await ev(FITS) === '', 'everything fits in the Space frame', await ev(FITS));
      await shot('space-frame');
      await ev("document.querySelector('#plan').scrollIntoView({block:'center'})");
      const P = (x, y) => ev("(function(){var r=document.querySelector('#plan').getBoundingClientRect(),k=r.width/420;return [r.left+(" + x + "+160)*k,r.top+(310-(" + y + "))*k]})()");
      await ev('World.setMode(3)'); await sleep(600);
      const c = await ev('[World.x,World.y]'), a = await P(c[0], c[1]), b = await P(160, 20);
      await mouse('mousePressed', a[0], a[1]); await mouse('mouseMoved', (a[0] + b[0]) / 2, b[1]); await mouse('mouseMoved', b[0], b[1]);
      check(await until("World.lift&&!A().document.querySelector('#alert').hidden&&!V().document.querySelector('#alert').hidden"), 'a lifted car raises the alert on both screens');
      check(await until('World.a===0&&World.b===0'), 'and its motors stop');
      await shot('room-lift');
      await mouse('mouseReleased', b[0], b[1]);
      check(await until("!World.lift&&Math.hypot(World.x-160,World.y-20)<25&&A().document.querySelector('#alert').hidden"), 'put down, it is where it was dropped', await ev('Math.round(World.x)+","+Math.round(World.y)'));
      await ev('World.stop()');
      const s1 = await P(-60, 262), s2 = await P(0, 200);
      await mouse('mousePressed', s1[0], s1[1]); await mouse('mouseMoved', s2[0], s2[1]); await mouse('mouseReleased', s2[0], s2[1]);
      check(await ev('Math.hypot(World.people[0].x,World.people[0].y-200)<8'), 'a person can be dragged too');
      await mouse('mousePressed', s2[0], s2[1]); const w = await P(85, 140); await mouse('mouseMoved', w[0], w[1]); await mouse('mouseReleased', w[0], w[1]);
      check(await ev('!(World.people[0].x>60&&World.people[0].x<110&&World.people[0].y>120&&World.people[0].y<160)'), 'but not into the box');

      await ev("A().__nassar.Sheets.open('set')");
      check(await until("[1,2,3,4,10,11,12,16].every(i=>A().__nassar.Settings.vals[i]===World.param(i))", 8000), 'settings are read from the robot');
      await sleep(400); await shot('settings');
      await ev("A().__nassar.Cmd.send(16,{D1:10,D2:35})"); check(await ev('World.param(10)') === 35, 'and written back');
      check(await ev("A().document.querySelectorAll('.fam-kid img').length") === 2, 'the family card shows the two pictures');
      const put = await ev("(async()=>{const r=await A().fetch('/api/kids?put=k9.jpg&k=x',{method:'POST',body:new Uint8Array([1,2,3]).buffer});const w=await V().fetch('/api/kids?put=k8.jpg',{method:'POST',body:new Uint8Array([1]).buffer});const l=await (await A().fetch('/api/kids')).json();return [r.status,w.status,l.files.map(f=>f[0]).join(',')]})()");
      check(put[0] === 200 && put[1] === 403 && /k9\.jpg/.test(put[2]) && !/k8/.test(put[2]), 'the app can store a picture, a browser cannot', put.join(' '));
      const shotName = await ev("(async()=>{const w=V();let n='';const c=w.HTMLAnchorElement.prototype.click;w.HTMLAnchorElement.prototype.click=function(){n=this.download};w.document.querySelector('#btnShot').click();for(let i=0;i<30&&!n;i++)await new Promise(r=>setTimeout(r,100));w.HTMLAnchorElement.prototype.click=c;return n})()");
      check(/^NASSAR_CAR_.*\.jpg$/.test(shotName), 'the laptop takes a photo', shotName);
    });

    await scenario('phone', { w: 390, h: 844, dpr: 2, mobile: true }, async ({ ev, until, shot }) => {
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()'); await sleep(500);
      check(await ev(FITS) === '', 'everything fits', await ev(FITS)); await shot('phone-app');
      for (const v of ['web', 'room']) {
        await ev("document.querySelector('[data-v=" + v + "]').click()");
        if (v === 'web') check(await until("V().__nassar&&V().__nassar.Link.state==='ok'&&V().__nassar.Video.alive&&V().document.querySelector('#boot').hidden"), 'the laptop starts in its tab');
        await sleep(300);
        check(await ev(FITS) === '', v + ': fits', await ev(FITS)); await shot('phone-' + v);
      }
      check(await ev("document.querySelector('#fApp').offsetWidth===0&&document.querySelector('#fRoom').offsetWidth>0"), 'one view at a time');
      await ev("act('avoid')"); await sleep(1200);
      check(await ev("document.body.dataset.view") === 'app' && await ev("A().innerWidth>300&&!A().document.querySelector('#mapBox').hidden"), 'a try button shows the screen where it happens');
      await shot('phone-avoid');
      await ev("document.querySelector('[data-v=room]').click();document.querySelector('#reset').click()");
      check(await until("document.body.dataset.view==='app'&&World.m===0&&A().__nassar&&A().__nassar.Link.state==='ok'&&A().__nassar.Video.alive"), 'start over works from any tab');
      await ev("document.querySelector('.acts').scrollIntoView()"); await sleep(200); await shot('phone-try');
    });

    await scenario('Arabic', { w: 1366, h: 820, lang: 'ar' }, async ({ ev, until, shot }) => {
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()');
      check(await ev("document.documentElement.dir==='rtl'&&A().document.documentElement.dir==='rtl'&&V().document.documentElement.dir==='rtl'"), 'the page and both screens are in Arabic');
      check(await ev(FITS) === '', 'everything fits', await ev(FITS));
      await until("V().__nassar.Faces.view.length>0"); await shot('arabic');
      await ev("document.querySelector('#lang').click()");
      check(await ev("document.documentElement.lang==='en'&&A().__nassar.I18n.lang==='en'&&V().__nassar.I18n.lang==='en'"), 'one button switches all of them');
    });
    await scenario('Arabic phone', { w: 360, h: 740, dpr: 2, mobile: true, lang: 'ar' }, async ({ ev, until, shot }) => {
      await until("!A().document.querySelector('#whoSheet').hidden"); await ev('skipWho()'); await sleep(400);
      check(await ev(FITS) === '', 'everything fits', await ev(FITS)); await shot('arabic-phone');
    });
  } catch (e) { fail++; console.log('DRIVER ERROR ' + e.stack); }
  console.log('\nRESULT: ' + pass + ' passed, ' + fail + ' failed');
  try { await send('Browser.close'); } catch (e) { edge.kill(); }
  await Promise.race([gone, sleep(8000)]);
  server.close(); ws.close();
  try { fs.rmSync(prof, { recursive: true, force: true, maxRetries: 20, retryDelay: 250 }); } catch (e) { /* still closing */ }
  process.exit(fail ? 1 : 0);
})().catch(e => { console.error(e); process.exit(2); });
