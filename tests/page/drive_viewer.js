// Drives headless Edge against mock.js: the browser is a viewer (video, data, photos, recording, faces, Stop),
// the app (with its key) drives. Also checks that the radar panel keeps one width whatever the distance shows.
// usage: node drive_viewer.js <edge.exe> <out dir>
'use strict';
const { spawn } = require('child_process'), fs = require('fs'), path = require('path');
const PORT = +process.env.MOCK_PORT || 8080;             // mock.js listens here, its video on the next port
const EDGE = process.argv[2], OUT = process.argv[3];
const APPKEY = require('crypto').createHash('sha256').update('NASSAR_CAR app key v1|mock-pass').digest('hex').slice(0, 32);
const BASE = 'http://127.0.0.1:' + PORT + '/?stream=http://127.0.0.1:' + (PORT + 1) + '/stream';
const sleep = ms => new Promise(r => setTimeout(r, ms));
const sim = async q => (await fetch('http://127.0.0.1:' + PORT + '/sim?' + (q || ''))).json();
let pass = 0, fail = 0;
function check(ok, what, extra) { if (ok) pass++; else fail++; console.log((ok ? 'PASS ' : 'FAIL ') + what + (extra !== undefined ? '  [' + extra + ']' : '')); }

const OVERLAP_ALL = ids => "(function(){var ids=" + JSON.stringify(ids) + ";var a=[];ids.forEach(function(s){document.querySelectorAll(s).forEach(function(e){if(e.hidden||e.closest('[hidden]'))return;var r=e.getBoundingClientRect();var cs=getComputedStyle(e);if(r.width&&r.height&&cs.visibility!=='hidden'&&cs.display!=='none')a.push([s+(e.id?'#'+e.id:''),r,e])})});var bad=[];" +
  "for(var i=0;i<a.length;i++)for(var j=i+1;j<a.length;j++){var p=a[i][1],q=a[j][1];if(a[i][2].contains(a[j][2])||a[j][2].contains(a[i][2]))continue;if(p.left<q.right-1&&q.left<p.right-1&&p.top<q.bottom-1&&q.top<p.bottom-1)bad.push(a[i][0]+'/'+a[j][0])}" +
  "a.forEach(function(x){var r=x[1];if(r.left<-0.5||r.top<-0.5||r.right>innerWidth+0.5||r.bottom>innerHeight+0.5)bad.push(x[0]+' off-screen')});return bad.join(',')})()";
const VIEW_CONTROLS = ['.vtools .tool', '#estop', '#pConn', '#pBatt', '#pMode', '#pRec', '#faceMsg', '#scopeMini', '#viewBar', '.vb-info b', '.vb-info svg', '.vb-data', '#viewLang', '#alert'];
const SHOWN = "(function(s){var e=document.querySelector(s);if(!e)return false;var r=e.getBoundingClientRect();return !e.closest('[hidden]')&&getComputedStyle(e).display!=='none'&&r.width>0&&r.height>0})";
// the readout width for every value the radar can show, measured in one go (no status frame can arrive in between)
const RADAR_WIDTHS = "JSON.stringify((function(){var T=__nassar.T,U=__nassar.UI,sc=document.getElementById('scopeMini'),rd=sc.querySelector('.read'),keep=JSON.stringify(T),out=[],fit=true;" +
  "var cases=[[1,16,0],[1,16,5],[1,16,85],[1,16,120],[1,16,199],[1,16,200],[1,0,50],[0,16,50]];" +
  "cases.forEach(function(c){T.n=c[0];T.f=(T.f&~16)|c[1];T.d=c[2];U.tele();var w=sc.getBoundingClientRect().width;out.push([document.getElementById('tDist').textContent,document.getElementById('tZone').textContent,Math.round(w*10)/10]);" +
  "if(rd.scrollWidth>rd.clientWidth+0.5)fit=false;rd.querySelectorAll('b,em,small').forEach(function(x){var a=x.getBoundingClientRect(),b=rd.getBoundingClientRect();if(a.left<b.left-0.5||a.right>b.right+0.5)fit=false})});" +
  "Object.assign(T,JSON.parse(keep));U.tele();var ws=out.map(function(o){return o[2]}),R=sc.getBoundingClientRect();if(R.left<-0.5||R.right>innerWidth+0.5)fit=false;return {spread:Math.max.apply(null,ws)-Math.min.apply(null,ws),fit:fit,out:out}})())";

async function main() {
  const prof = path.join(OUT, 'profile-viewer');
  fs.rmSync(prof, { recursive: true, force: true });
  const edge = spawn(EDGE, ['--headless=new', '--remote-debugging-port=9336', '--user-data-dir=' + prof, '--no-first-run', 'about:blank'], { stdio: 'ignore' });
  let ver = null;
  for (let i = 0; i < 150 && !ver; i++) { await sleep(200); try { ver = await (await fetch('http://127.0.0.1:9336/json/version')).json(); } catch (e) { /* */ } }
  if (!ver) throw new Error('edge did not start');
  const ws = new WebSocket(ver.webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0; const wait = {}, events = [];
  ws.addEventListener('message', ev => { const m = JSON.parse(ev.data); if (m.id && wait[m.id]) { wait[m.id](m); delete wait[m.id]; } else events.push(m); });
  const send = (method, params, sessionId) => new Promise((res, rej) => {
    const i = ++id; wait[i] = m => (m.error ? rej(new Error(method + ': ' + m.error.message)) : res(m.result));
    ws.send(JSON.stringify({ id: i, method, params: params || {}, sessionId }));
  });

  async function scenario(name, opts) {
    if (process.env.ONLY && !new RegExp(process.env.ONLY).test(name)) return;   // ONLY='landscape' node run.js faces
    console.log('\n=== ' + name + ' ===');
    await sim((opts.sim || '') + 'reset=1&facereset=1&noface=0&facebad=0&nokids=0&nomap=0&seats=3&d=&dropkids=0&latekid=0&logreset=1');
    const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
    const { sessionId: s } = await send('Target.attachToTarget', { targetId, flatten: true });
    const errors = [];
    const onEv = m => {
      if (m.sessionId !== s) return;
      if (m.method === 'Runtime.exceptionThrown') errors.push(m.params.exceptionDetails.exception ? m.params.exceptionDetails.exception.description : m.params.exceptionDetails.text);
      if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') errors.push(m.params.args.map(a => a.value || a.description).join(' '));
    };
    const evTimer = setInterval(() => { while (events.length) onEv(events.shift()); }, 50);
    await send('Runtime.enable', {}, s); await send('Page.enable', {}, s);
    await send('Emulation.setDeviceMetricsOverride', { width: opts.w || 412, height: opts.h || 915, deviceScaleFactor: 2, mobile: true }, s);
    if (opts.ua) await send('Emulation.setUserAgentOverride', { userAgent: opts.ua }, s);
    if (opts.pre) await send('Page.addScriptToEvaluateOnNewDocument', { source: opts.pre }, s);
    await send('Page.navigate', { url: BASE + (opts.key ? '&key=' + APPKEY : '') + ('&lang=' + (opts.lang || 'en')) }, s);
    const ev = async (expr) => {
      const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true }, s);
      if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception ? r.exceptionDetails.exception.description : r.exceptionDetails.text);
      return r.result.value;
    };
    const shot = async (file) => { const r = await send('Page.captureScreenshot', { format: 'png' }, s); fs.writeFileSync(path.join(OUT, file), Buffer.from(r.data, 'base64')); };
    let live = false;
    for (let i = 0; i < 60 && !live; i++) { await sleep(250); try { live = await ev("!!(window.__nassar && __nassar.Link.state==='ok' && __nassar.T.n>3 && __nassar.Video.alive)"); } catch (e) { /* */ } }
    check(live, 'page connected, status and video arriving');
    // closing the previous tab can push this one to the background, where the page rightly stops asking the robot
    for (let i = 0; i < 40; i++) { await send('Page.bringToFront', {}, s); await sleep(100); if (i > 4 && !(await ev('document.hidden'))) break; }
    await sleep(900);
    await ev("(function(){var w=document.getElementById('whoSheet');if(w&&!w.hidden)document.getElementById('whoSkip').click()})()");
    await opts.run({ ev, shot });
    clearInterval(evTimer); while (events.length) onEv(events.shift());
    check(errors.length === 0, 'no script errors', errors.slice(0, 3).join(' | '));
    await send('Target.closeTarget', { targetId });
  }
  // a second page kept open next to the scenario's own one
  async function openPage(key) {
    const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
    const { sessionId: s } = await send('Target.attachToTarget', { targetId, flatten: true });
    await send('Runtime.enable', {}, s); await send('Page.enable', {}, s);
    await send('Emulation.setDeviceMetricsOverride', { width: 412, height: 915, deviceScaleFactor: 1, mobile: true }, s);
    await send('Page.navigate', { url: BASE + (key ? '&key=' + APPKEY : '') + '&lang=en' }, s);
    return { ev: async e => (await send('Runtime.evaluate', { expression: e, awaitPromise: true, returnByValue: true }, s)).result.value,
             close: () => send('Target.closeTarget', { targetId }) };
  }
  const until = async (f, ms) => { for (const t0 = Date.now(); Date.now() - t0 < ms; await sleep(150)) { try { if (await f()) return true; } catch (e) { /* loading */ } } return false; };
  const shown = (ev, sel) => ev(SHOWN + "('" + sel + "')");

  await scenario('browser: view only (portrait)', {
    pre: "window.__dl=[];HTMLAnchorElement.prototype.click=function(){if(this.download)__dl.push({name:this.download,href:this.href})};",
    run: async ({ ev, shot }) => {
      check(await ev("document.getElementById('app').dataset.role") === 'viewer', 'page knows it is a viewer');
      for (const sel of ['#dock', '#tabs', '#head', '#btnMap', '#mapBox', '#pWho', '#stick', '#gear']) check(!(await shown(ev, sel)), 'hidden: ' + sel);
      for (const sel of ['#cam', '#viewBar', '#scopeMini', '#estop', '#btnShot', '#btnRec', '#btnFace', '#btnVideo', '#pBatt', '#pMode']) check(await shown(ev, sel), 'shown: ' + sel);
      const txt = await ev("document.getElementById('viewBar').innerText.replace(/\\s+/g,' ')");
      check(/View only/.test(txt) && /Drive the robot from the Nassar Car app/.test(txt) && /Heading/.test(txt) && /العربية/.test(txt), 'view-only bar: label, hint, heading, language', txt);
      check(/^\d+°$/.test(await ev("document.getElementById('tHead').textContent")), 'heading shown in degrees', await ev("document.getElementById('tHead').textContent"));
      check(/^\d+(\+)?$/.test(await ev("document.getElementById('tDist').textContent")), 'distance shown', await ev("document.getElementById('tDist').textContent"));
      let lg = await sim('log=1');
      check(lg.viewerReqs > 5 && lg.appReqs === 0, 'requests go without the key', lg.viewerReqs + ' / ' + lg.appReqs);
      check(lg.viewer.some(f => /"N":12/.test(f)) && lg.viewer.some(f => /^\{"N":19\}$/.test(f)), 'asks for info and status (read only)', lg.viewer.join(' '));
      check(!lg.viewer.some(f => /"N":16/.test(f)) && lg.cam.viewer === 0 && lg.denied.length === 0, 'never tries settings, telemetry rate or video quality', JSON.stringify({ d: lg.denied, cam: lg.cam }));

      // keyboard, mode pill, radar drag: nothing leaves the page
      await sim('logreset=1');
      for (const k of ['ArrowUp', 'w', 'q', 'e', 'h', 'r', '3', ']']) await ev("window.dispatchEvent(new KeyboardEvent('keydown',{key:'" + k + "'}))");
      await sleep(150);
      for (const k of ['ArrowUp', 'w']) await ev("window.dispatchEvent(new KeyboardEvent('keyup',{key:'" + k + "'}))");
      await ev("document.getElementById('pMode').click()");
      await ev("(function(){var c=document.getElementById('cvMini'),r=c.getBoundingClientRect(),o={pointerId:7,bubbles:true,clientX:r.left+r.width*0.2,clientY:r.top+r.height*0.4};c.dispatchEvent(new PointerEvent('pointerdown',o));c.dispatchEvent(new PointerEvent('pointermove',o));c.dispatchEvent(new PointerEvent('pointerup',o))})()");
      await sleep(600);
      lg = await sim('log=1');
      const moved = lg.viewer.concat(lg.denied).filter(f => !/"N":(19|12)\b/.test(f));
      check(moved.length === 0, 'keys, mode pill and radar drag send nothing', moved.join(' '));
      check(await ev("document.getElementById('app').dataset.sheet") === undefined, 'mode pill opens no sheet');

      // a forged request from the browser is refused by the robot (the hidden buttons are not the protection)
      await sim('logreset=1');
      const forged = await ev("fetch('/api/x?s=0',{method:'POST',body:'{\"N\":10,\"D1\":200,\"D2\":0}{\"N\":19,\"N\":10,\"D1\":200}'}).then(r=>r.text())");
      lg = await sim('log=1');
      check((JSON.parse(forged.split('\n')[0]).f & 32) && lg.denied.length === 2 && !lg.viewer.length, 'forged drive commands refused, flagged', forged.split('\n')[0] + ' ' + lg.denied.join(' '));
      const st = await ev("fetch('/api/cam?q=3').then(r=>r.status)");
      const kd = await ev("fetch('/api/kids?del=k1.jpg',{method:'POST'}).then(r=>r.status)");
      const mc = await ev("fetch('/api/map?r=-1&clear=1').then(r=>r.status)");
      const mt = await ev("fetch('/api/map?r=-1&top=250').then(r=>r.status)");
      const mr = await ev("fetch('/api/map?r=-1').then(r=>r.status)");
      check(st === 403 && kd === 403 && mc === 403 && mt === 403, 'video quality, family photos, map clearing and map speed refused too', [st, kd, mc, mt].join(','));
      check(mr === 200, 'reading the map stays open to everyone', String(mr));

      // Stop works
      await sim('logreset=1');
      await ev("document.getElementById('estop').dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}))"); await sleep(700);
      lg = await sim('log=1');
      check(lg.viewer.filter(f => f === '{"N":100}').length >= 1 && lg.denied.length === 0, 'Stop reaches the robot from the browser', lg.viewer.join(' '));

      // photo → Downloads
      await ev("document.getElementById('btnShot').click()"); await sleep(1200);
      const dl = await ev("JSON.stringify(window.__dl.map(d=>d.name))");
      check(/\.jpg"/.test(dl), 'photo saved to Downloads', dl);

      // faces work for viewers
      await ev("document.getElementById('btnFace').click()");
      let n = 0; for (let i = 0; i < 40 && !n; i++) { await sleep(150); n = await ev("__nassar.Faces.faces.length"); }
      check(n === 3 && (await sim()).faceReqs > 0, 'faces and names over the video', n);
      const ov = await ev(OVERLAP_ALL(VIEW_CONTROLS));
      check(ov === '', 'portrait: nothing overlaps, nothing off screen', ov);
      await shot('V1_viewer_portrait.png');
      await ev("document.getElementById('btnFace').click()");

      // language button
      await ev("document.getElementById('viewLang').click()"); await sleep(400);
      const ar = await ev("[document.documentElement.lang,document.documentElement.dir,document.getElementById('viewBar').innerText.replace(/\\s+/g,' ')].join('|')");
      check(/^ar\|rtl\|/.test(ar) && /للمشاهدة فقط/.test(ar) && /English/.test(ar), 'language button switches to Arabic', ar);
      const ov2 = await ev(OVERLAP_ALL(VIEW_CONTROLS));
      check(ov2 === '', 'Arabic portrait: nothing overlaps', ov2);
      await shot('V2_viewer_portrait_ar.png');
      await ev("document.getElementById('viewLang').click()"); await sleep(200);
    }
  });

  for (const [w, h] of [[320, 568], [360, 640], [360, 740], [390, 844], [640, 360], [740, 360], [844, 390], [915, 412]]) {
    for (const lang of ['en', 'ar']) {
      await scenario('browser ' + w + 'x' + h + ' ' + lang, {
        w, h, lang,
        run: async ({ ev, shot }) => {
          await ev("document.getElementById('btnFace').click()"); await sleep(2600);
          const ov = await ev(OVERLAP_ALL(VIEW_CONTROLS));
          check(ov === '', 'nothing overlaps, nothing off screen', ov);
          check(await shown(ev, '#viewBar') && await shown(ev, '#estop') && await shown(ev, '#btnShot'), 'view bar, Stop and photo button visible');
          const fitBar = await ev("(function(){var b=document.getElementById('viewBar');return b.scrollWidth<=b.clientWidth+0.5&&b.scrollHeight<=b.clientHeight+0.5})()");
          check(fitBar, 'view bar content fits inside it');
          check(await ev("(function(){var T=__nassar.T,k=JSON.stringify(T);T.f|=16;T.d=200;__nassar.UI.tele();var b=document.getElementById('tDist'),r=b.getBoundingClientRect(),t=b.textContent;var range=document.createRange();range.selectNodeContents(b);var first=range.getClientRects()[0];Object.assign(T,JSON.parse(k));__nassar.UI.tele();return t==='200+'&&getComputedStyle(b).direction==='ltr'})()"), 'distance reads 200+ (left to right) in both languages');
          // a long alert (no battery power) must not cover the view bar or the radar
          const ovA = await ev("(function(){var T=__nassar.T;T.f|=2;T.v=466;T.at=performance.now();__nassar.UI.alerts();return 1})()") && await ev(OVERLAP_ALL(VIEW_CONTROLS));
          check(ovA === '', 'with the battery alert shown: nothing overlaps', ovA);
          const r = JSON.parse(await ev(RADAR_WIDTHS));
          check(r.spread < 0.6 && r.fit, 'radar keeps one width (1, 2, 3 digits, 200+, no reading, offline)', JSON.stringify(r.out.map(o => o[0] + ':' + o[2])));
          if (w === 320 || w === 640 || w === 915) await shot('V3_' + w + 'x' + h + '_' + lang + '.png');
          await ev("document.getElementById('btnFace').click()");
        }
      });
    }
  }

  // radar width in the app too (the panel with the head bar), every layout
  for (const [w, h] of [[412, 915], [360, 740], [360, 640], [320, 568], [915, 412], [844, 390], [640, 330]]) {
    for (const lang of ['en', 'ar']) {
      await scenario('app radar width ' + w + 'x' + h + ' ' + lang, {
        w, h, lang, key: true,
        run: async ({ ev, shot }) => {
          const r = JSON.parse(await ev(RADAR_WIDTHS));
          check(r.spread < 0.6 && r.fit, 'radar keeps one width (1, 2, 3 digits, 200+, no reading, offline)', JSON.stringify(r.out.map(o => o[0] + '/' + o[1] + ':' + o[2])));
          if (w === 320 && lang === 'ar') await shot('V4_app_radar_320_ar.png');
        }
      });
    }
  }

  await scenario('app with its key: full controls, commands reach the robot', {
    key: true,
    run: async ({ ev }) => {
      check(await ev("document.getElementById('app').dataset.role") === 'app', 'page knows it is the app');
      check(await shown(ev, '#dock') && await shown(ev, '#tabs') && !(await shown(ev, '#viewBar')), 'driving controls shown, no view-only bar');
      await sim('logreset=1');
      await ev("window.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowUp'}))"); await sleep(400);
      await ev("window.dispatchEvent(new KeyboardEvent('keyup',{key:'ArrowUp'}))"); await sleep(300);
      const lg = await sim('log=1');
      check(lg.app.some(f => /"N":10/.test(f)) && lg.denied.length === 0 && lg.viewerReqs === 0, 'drive commands accepted with the key', lg.app.slice(0, 4).join(' '));
      await ev("__nassar.Video.quality(2)"); await sleep(300);
      check((await sim('log=1')).cam.app >= 1, 'video quality accepted with the key');
      // battery: below 5.5 V the robot is on USB power only (no battery), from 5.5 to 7 V the battery is low
      const al = v => ev("(function(){var T=__nassar.T,k=JSON.stringify(T);T.f|=2;T.v=" + v + ";T.at=performance.now();__nassar.UI.alerts();var t=document.getElementById('alert').innerText.replace(/\\s+/g,' ');Object.assign(T,JSON.parse(k));__nassar.UI.alerts();return t})()");
      const a1 = await al(466), a2 = await al(690);
      check(/No power from the battery/.test(a1) && /USB power/.test(a1), '4.66 V: says the battery is off or empty', a1);
      check(/Battery is low/.test(a2), '6.90 V: says the battery is low', a2);
    }
  });

  await scenario('app and browsers watch the video at the same time', {
    key: true,
    run: async ({ ev }) => {
      const alive = p => p.ev("!!(window.__nassar && __nassar.Video.alive && document.getElementById('cam').naturalWidth > 0)");
      const moving = e => e("(async function(){var i=document.getElementById('cam'),c=document.createElement('canvas');c.width=64;c.height=48;var g=c.getContext('2d',{willReadFrequently:true}),seen={};for(var k=0;k<12;k++){g.drawImage(i,0,0,64,48);var d=g.getImageData(0,0,64,48).data,h=0;for(var j=0;j<d.length;j+=4)h=(h*31+d[j]+d[j+1]+d[j+2])>>>0;seen[h]=1;await new Promise(function(r){setTimeout(r,60)})}return Object.keys(seen).length})()");
      const b1 = await openPage(false);
      check(await until(() => alive(b1), 15000), 'browser shows the video while the app is watching');
      let lg = await sim('log=1');
      check(lg.streams === 2 && lg.streamsApp === 1, 'two videos open: the app (with its key) and the browser', lg.streamsApp + ' of ' + lg.streams);
      await send('Page.bringToFront', {}).catch(() => {});
      check(await ev("__nassar.Video.alive") && (await moving(b1.ev)) >= 2, 'both keep playing', await moving(b1.ev));
      const b2 = await openPage(false), b3 = await openPage(false);
      check(await until(() => alive(b2), 15000) || await until(() => alive(b3), 5000), 'a second browser gets the video');
      lg = await sim('log=1');
      check(lg.streams === 3 && lg.streamsApp === 1 && lg.streamBusy >= 1, 'a third browser is told the video is busy, the app keeps its seat', JSON.stringify([lg.streams, lg.streamsApp, lg.streamBusy]));
      await b1.close();
      check(await until(async () => await alive(b2) && await alive(b3), 25000), 'when a browser leaves, the waiting one starts by itself');
      await b2.close(); await b3.close();
      check(await until(async () => (await sim('log=1')).streams === 1, 5000), 'only the app is left');
    }
  });

  // names on the computer: they follow the phone, and survive a lost or an old family list
  const NAMES = "JSON.stringify([__nassar.Faces.on,__nassar.Faces.view.map(function(e){return e.id}),__nassar.Family.kids.map(function(k){return k.id})])";
  const INK = "(function(){var c=document.getElementById('cvFace'),d=c.getContext('2d').getImageData(0,0,c.width,c.height).data,n=0;for(var i=0;i<d.length;i+=4)if(d[i+3]>200&&Math.abs(d[i]-111)<12&&Math.abs(d[i+1]-227)<12&&Math.abs(d[i+2]-193)<12)n++;return n})()";   // Sara's colour: her box and her name
  const phone = () => { const ask = () => fetch('http://127.0.0.1:' + PORT + '/api/face?k=' + APPKEY).catch(() => {}); ask(); return setInterval(ask, 250); };   // the app, with its faces shown
  await scenario('computer: names appear by themselves while the phone shows them', {
    w: 1366, h: 768, pre: 'localStorage.clear()',
    run: async ({ ev, shot }) => {
      const st = async () => JSON.parse(await ev(NAMES));
      await sleep(2500);
      check(!(await st())[0] && (await sim()).faceReqs === 0, 'nothing is shown, and the face AI sleeps, while nobody asked for faces');
      const p = phone();
      check(await until(async () => { const x = await st(); return x[0] && x[1].indexOf('k1') >= 0; }, 8000), 'the phone shows faces: the computer shows them too', await ev(NAMES));
      check(await until(async () => await ev(INK) > 1500, 2000), 'with the name written', await ev(INK));
      check(await ev("document.getElementById('btnFace').getAttribute('aria-pressed')") === 'true', 'and its button lit');
      await shot('V9_names_follow_phone.png');
      clearInterval(p);
      check(await until(async () => !(await st())[0], 8000) && (await sim()).faceSt === 'off', 'the phone hides them: they leave the computer, which did not keep the AI awake');
      const p2 = phone();
      await until(async () => (await st())[0], 8000);
      await ev("document.getElementById('btnFace').click()"); await sleep(5000);
      check(!(await st())[0], 'hidden on the computer by its own button: stays hidden');
      await ev("document.getElementById('btnFace').click()");
      check(await until(async () => (await st())[1].indexOf('k1') >= 0, 5000), 'and shown again by it');
      clearInterval(p2);
    }
  });
  await scenario('computer: the family list got lost on the way', {
    w: 1366, h: 768, pre: 'localStorage.clear()', sim: 'dropkids=6&',
    run: async ({ ev }) => {
      await ev("document.getElementById('btnFace').click()");
      check(await until(async () => { const x = JSON.parse(await ev(NAMES)); return x[2].length === 2 && x[1].indexOf('k1') >= 0; }, 20000), 'it is asked for again until it arrives', await ev(NAMES));
      check(await until(async () => await ev(INK) > 1500, 2000), 'and the name is written', await ev(INK));
    }
  });
  await scenario('computer: a child was added from the phone after the page was opened', {
    w: 1366, h: 768, pre: 'localStorage.clear()', sim: 'latekid=1&',
    run: async ({ ev }) => {
      check(JSON.parse(await ev(NAMES))[2].join() === 'k2', 'the page opened before Sara was added');
      await sim('latekid=0');
      await ev("document.getElementById('btnFace').click()");
      check(await until(async () => JSON.parse(await ev(NAMES))[2].length === 2, 12000) && await until(async () => await ev(INK) > 1500, 2000), 'her name appears without opening the page again', await ev(NAMES));
    }
  });

  await scenario('browsers came first: the app still gets its video', {
    run: async () => {
      const alive = p => p.ev("!!(window.__nassar && __nassar.Video.alive && document.getElementById('cam').naturalWidth > 0)");
      const b = await openPage(false); await until(() => alive(b), 15000);
      const a = await openPage(true);
      check(await until(() => alive(a), 15000), 'app video starts although two browsers are already watching', JSON.stringify((await sim('log=1')).streams));
      await a.close(); await b.close();
    }
  });

  await scenario('app 1.3: key from the app bridge', {
    pre: "window.NassarApp={appKey:function(){return '" + APPKEY + "'},savePhoto:function(){return 'ok'}};",
    run: async ({ ev }) => {
      check(await ev("document.getElementById('app').dataset.role") === 'app', 'app 1.3 drives');
      await sim('logreset=1'); await sleep(1000);           // a page closed a moment ago may still have had a request on its way
      const lg = await sim('log=1');
      check(lg.appReqs > 3 && lg.viewerReqs === 0, 'all requests carry the key', lg.appReqs + ' / ' + lg.viewerReqs);
    }
  });

  await scenario('older app (1.2, no key): watches and asks to update', {
    ua: 'Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 Chrome/131 Mobile Safari/537.36 NassarCarApp/1.2',
    pre: "window.NassarApp={savePhoto:function(){return 'ok'}};",
    run: async ({ ev, shot }) => {
      check(await ev("document.getElementById('app').dataset.role") === 'viewer', 'older app is a viewer');
      const hint = await ev("document.getElementById('viewHint').textContent");
      check(hint === 'Install the new version of the app to drive the robot', 'asks to install the new version', hint);
      await shot('V5_old_app.png');
    }
  });

  console.log('\nRESULT: ' + pass + ' passed, ' + fail + ' failed');
  ws.close(); edge.kill();
  process.exit(fail ? 1 : 0);
}
main().catch(e => { console.error('DRIVER ERROR', e); process.exit(2); });
