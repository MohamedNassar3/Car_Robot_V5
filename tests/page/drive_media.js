// Drives headless Edge against mock.js and checks the photo / video buttons.
// usage: node drive_media.js <edge.exe> <out dir>
'use strict';
const { spawn } = require('child_process'), fs = require('fs'), path = require('path');
const PORT = +process.env.MOCK_PORT || 8080;             // mock.js listens here, its video on the next port
const EDGE = process.argv[2], OUT = process.argv[3];
const KEY = require('crypto').createHash('sha256').update('NASSAR_CAR app key v1|mock-pass').digest('hex').slice(0, 32);   // the app's key for mock.js
const URL0 = 'http://127.0.0.1:' + PORT + '/?stream=http://127.0.0.1:' + (PORT + 1) + '/stream&key=' + KEY;
const sleep = ms => new Promise(r => setTimeout(r, ms));
const sim = async q => (await fetch('http://127.0.0.1:' + PORT + '/sim?' + q)).json();
let pass = 0, fail = 0;
function check(ok, what, extra) { if (ok) pass++; else fail++; console.log((ok ? 'PASS ' : 'FAIL ') + what + (extra ? '  [' + extra + ']' : '')); }

// a fake Android bridge that keeps everything it receives in window.__saved
const FAKE_APP = `window.__saved = { photos: [], clips: {}, ends: [] };
window.NassarApp = {
  savePhoto: function (n, b) { __saved.photos.push({ n: n, b: b }); return 'ok'; },
  recStart: function (n, m) { var id = 'r' + (Object.keys(__saved.clips).length + 1); __saved.clips[id] = { n: n, m: m, parts: [] }; return id; },
  recChunk: function (id, b) { __saved.clips[id].parts.push(b); return 'ok'; },
  recEnd: function (id, keep) { __saved.ends.push({ id: id, keep: keep }); return 'ok'; }
};`;
const CATCH_DL = `window.__dl = [];
HTMLAnchorElement.prototype.click = function () { if (this.download) __dl.push({ name: this.download, href: this.href }); };`;

async function main() {
  const prof = path.join(OUT, 'profile');
  const edge = spawn(EDGE, ['--headless=new', '--remote-debugging-port=9333', '--user-data-dir=' + prof, '--no-first-run',
    '--autoplay-policy=no-user-gesture-required', 'about:blank'], { stdio: 'ignore' });
  let ver = null;
  for (let i = 0; i < 50 && !ver; i++) { await sleep(200); try { ver = await (await fetch('http://127.0.0.1:9333/json/version')).json(); } catch (e) { /* */ } }
  if (!ver) throw new Error('edge did not start');
  const ws = new WebSocket(ver.webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0; const wait = {}, events = [];
  ws.addEventListener('message', ev => {
    const m = JSON.parse(ev.data);
    if (m.id && wait[m.id]) { wait[m.id](m); delete wait[m.id]; } else events.push(m);
  });
  const send = (method, params, sessionId) => new Promise((res, rej) => {
    const i = ++id; wait[i] = m => (m.error ? rej(new Error(method + ': ' + m.error.message)) : res(m.result));
    ws.send(JSON.stringify({ id: i, method, params: params || {}, sessionId }));
  });

  async function scenario(name, opts) {
    if (process.env.ONLY && !new RegExp(process.env.ONLY).test(name)) return;   // ONLY='landscape' node run.js faces
    console.log('\n=== ' + name + ' ===');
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
    await send('Page.navigate', { url: URL0 }, s);
    const ev = async (expr) => {
      const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true }, s);
      if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception ? r.exceptionDetails.exception.description : r.exceptionDetails.text);
      return r.result.value;
    };
    const shot = async (file) => {
      const r = await send('Page.captureScreenshot', { format: 'png' }, s);
      fs.writeFileSync(path.join(OUT, file), Buffer.from(r.data, 'base64'));
    };
    let live = false;
    for (let i = 0; i < 60 && !live; i++) {
      await sleep(250);
      try { live = await ev("!!(window.__nassar && __nassar.Link.state==='ok' && document.getElementById('cam').naturalWidth>0)"); } catch (e) { /* page loading */ }
    }
    check(live, 'page connected and video showing');
    // closing the previous tab can push this one to the background, where the page rightly stops asking the robot
    for (let i = 0; i < 40; i++) { await send('Page.bringToFront', {}, s); await sleep(100); if (i > 4 && !(await ev('document.hidden'))) break; }
    const toastTxt = () => ev("document.getElementById('toast').textContent");
    await opts.run({ ev, shot, toastTxt, s, send });
    clearInterval(evTimer); while (events.length) onEv(events.shift());
    check(errors.length === 0, 'no script errors', errors.slice(0, 3).join(' | '));
    await send('Target.closeTarget', { targetId });
  }

  // ── A: inside the new app (bridge present) ──
  await scenario('app 1.2 with gallery bridge', {
    pre: FAKE_APP,
    run: async ({ ev, shot, toastTxt }) => {
      await shot('A0_portrait.png');
      check(await ev("!document.getElementById('btnShot').hidden && !document.getElementById('btnRec').hidden"), 'photo and record buttons shown');
      await ev("document.getElementById('btnShot').click()"); await sleep(800);
      const p = await ev("JSON.stringify(__saved.photos.map(function(x){return {n:x.n,len:x.b.length}}))");
      const photos = JSON.parse(p);
      check(photos.length === 1 && /^NASSAR_CAR_\d{8}_\d{6}\.jpg$/.test(photos[0].n), 'photo handed to the app with a dated name', p);
      const dim = await ev("new Promise(function(r){var i=new Image();i.onload=function(){r(i.naturalWidth+'x'+i.naturalHeight)};i.onerror=function(){r('bad')};i.src='data:image/jpeg;base64,'+__saved.photos[0].b})");
      check(dim === '640x480', 'photo is a real JPEG at the stream size', dim);
      check(/gallery/.test(await toastTxt()), 'photo message', await toastTxt());

      await ev("document.getElementById('btnRec').click()"); await sleep(1200);
      check(await ev("!document.getElementById('pRec').hidden && document.getElementById('btnRec').classList.contains('rec')"), 'recording indicator on');
      await shot('A1_recording_portrait.png');
      await sleep(2800);
      const t = await ev("document.getElementById('tRec').textContent");
      check(/^00:0[34]$/.test(t), 'timer counts', t);
      await ev("document.getElementById('btnRec').click()"); await sleep(1500);
      const c = JSON.parse(await ev("JSON.stringify({clips:Object.keys(__saved.clips).map(function(k){var c=__saved.clips[k];return {id:k,n:c.n,m:c.m,parts:c.parts.length,len:c.parts.join('').length}}),ends:__saved.ends})"));
      const clip = c.clips[0] || {};
      check(c.clips.length === 1 && clip.parts >= 3, 'video arrived in pieces about every second', JSON.stringify(clip));
      check(c.ends.length === 1 && c.ends[0].keep === 1, 'video finished and kept', JSON.stringify(c.ends));
      check(/\.(mp4|webm)$/.test(clip.n) && (clip.m === 'video/mp4' || clip.m === 'video/webm'), 'video type', clip.m + ' ' + clip.n);
      const meta = await ev("new Promise(function(r){var c=__saved.clips.r1;var bin=c.parts.map(function(p){return atob(p)}).join('');var u=new Uint8Array(bin.length);for(var i=0;i<bin.length;i++)u[i]=bin.charCodeAt(i);" +
        "var v=document.createElement('video');v.muted=true;v.onloadedmetadata=function(){r(v.videoWidth+'x'+v.videoHeight)};v.onerror=function(){r('bad '+(v.error&&v.error.code))};" +
        "v.src=URL.createObjectURL(new Blob([u],{type:c.m}));})");
      check(meta === '640x480', 'recorded video plays back at the stream size', meta);
      check(/gallery/.test(await toastTxt()), 'video message', await toastTxt());
      check(await ev("document.getElementById('pRec').hidden"), 'recording indicator off');

      // switching the video off while recording must stop and save
      await ev("document.getElementById('btnRec').click()"); await sleep(1500);
      await ev("document.getElementById('btnVideo').click()"); await sleep(1200);
      const e2 = JSON.parse(await ev("JSON.stringify(__saved.ends)"));
      check(e2.length === 2 && e2[1].keep === 1, 'turning video off stops and saves the recording', JSON.stringify(e2));
      await ev("document.getElementById('btnShot').click()"); await sleep(300);
      check(/video on/i.test(await toastTxt()), 'photo with video off explains why', await toastTxt());
      await ev("document.getElementById('btnVideo').click()"); await sleep(2500);

      // Arabic
      await ev("__nassar.I18n.set ? __nassar.I18n.set('ar') : 0"); await sleep(300);
      await ev("document.getElementById('btnRec').click()"); await sleep(1200);
      await shot('A2_recording_arabic.png');
      check(await ev("document.getElementById('btnRec').getAttribute('aria-label')") === 'إيقاف التسجيل', 'Arabic: record button label');
      await ev("document.getElementById('btnRec').click()"); await sleep(1500);
      check(/معرض/.test(await toastTxt()), 'Arabic: video message', await toastTxt());
      await ev("__nassar.I18n.set('en')"); await sleep(300);   // later scenarios share this profile
    }
  });

  // ── A landscape ──
  await scenario('app 1.2 landscape', {
    pre: FAKE_APP, w: 915, h: 412,
    run: async ({ ev, shot }) => {
      await ev("document.getElementById('btnRec').click()"); await sleep(1200);
      await shot('A3_recording_landscape.png');
      const overlap = await ev("(function(){var a=['btnShot','btnRec','btnVideo','btnFs','estop','pRec','pMode','pBatt','pConn'].map(function(i){var e=document.getElementById(i);return e&&!e.hidden&&e.offsetParent?[i,e.getBoundingClientRect()]:null}).filter(Boolean);var bad=[];" +
        "for(var i=0;i<a.length;i++)for(var j=i+1;j<a.length;j++){var p=a[i][1],q=a[j][1];if(p.left<q.right-1&&q.left<p.right-1&&p.top<q.bottom-1&&q.top<p.bottom-1)bad.push(a[i][0]+'/'+a[j][0])}" +
        "a.forEach(function(x){var r=x[1];if(r.left<0||r.top<0||r.right>innerWidth||r.bottom>innerHeight)bad.push(x[0]+' off-screen')});return bad.join(',')})()");
      check(overlap === '', 'landscape: no overlapping or off-screen buttons', overlap);
      await ev("document.getElementById('btnRec').click()"); await sleep(1500);
    }
  });

  // ── B: a normal browser (no bridge): downloads ──
  await scenario('plain browser', {
    pre: CATCH_DL,
    run: async ({ ev, toastTxt }) => {
      await ev("document.getElementById('btnShot').click()"); await sleep(800);
      const d = JSON.parse(await ev("JSON.stringify(__dl)"));
      check(d.length === 1 && /\.jpg$/.test(d[0].name), 'photo downloaded', JSON.stringify(d.map(x => x.name)));
      const size = d.length ? await ev("fetch(__dl[0].href).then(function(r){return r.blob()}).then(function(b){return b.size})") : 0;
      check(size > 5000, 'downloaded photo has content', size);
      check(/Downloads/.test(await toastTxt()), 'download message', await toastTxt());
      await ev("document.getElementById('btnRec').click()"); await sleep(2500);
      await ev("document.getElementById('btnRec').click()"); await sleep(1500);
      const d2 = JSON.parse(await ev("JSON.stringify(__dl)"));
      check(d2.length === 2 && /\.(mp4|webm)$/.test(d2[1].name), 'video downloaded', JSON.stringify(d2.map(x => x.name)));
    }
  });

  // ── C: the old app 1.1 (no bridge, no downloads): must say so ──
  await scenario('old app 1.1', {
    pre: CATCH_DL, ua: 'Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 Chrome/131.0 Mobile Safari/537.36 NassarCarApp/1.1',
    run: async ({ ev, toastTxt }) => {
      await ev("document.getElementById('btnShot').click()"); await sleep(400);
      check(/new version/.test(await toastTxt()), 'old app is told to update', await toastTxt());
      check((await ev("__dl.length")) === 0, 'old app: nothing pretends to download');
    }
  });

  // ── D: Settings → Family: "Take a photo" opens the phone's camera (an input with capture) next to "Choose a photo" ──
  const APP = v => 'Mozilla/5.0 (Linux; Android 17) AppleWebKit/537.36 Chrome/147.0 Mobile Safari/537.36 NassarCarApp/' + v;
  const OPEN_ADD = "(async function(){for(var i=0;i<40&&!__nassar.Family.loaded;i++)await new Promise(function(r){setTimeout(r,100)});" +
    "__nassar.Sheets.open('set');await new Promise(function(r){setTimeout(r,300)});" +
    "var a=[].slice.call(document.querySelectorAll('.fam-kid')).pop();if(!a)return 'no add button';a.click();await new Promise(function(r){setTimeout(r,300)});" +
    "return document.querySelector('.fam-edit')?'ok':'no editor'})()";
  const BUTTONS = "(function(){var e=document.querySelector('.fam-edit'),bs=[].slice.call(e.querySelectorAll('.row')[0].children);" +
    "var c=e.querySelector('input[type=file][capture]'),f=[].slice.call(e.querySelectorAll('input[type=file]')).filter(function(x){return !x.hasAttribute('capture')})[0];" +
    "return JSON.stringify({b:bs.map(function(b){return [b.textContent,!!b.offsetParent]}),cap:c&&c.getAttribute('capture'),acc:c&&c.accept,hid:c&&c.hidden,gal:f&&f.accept})})()";
  await scenario('family: app 1.5 takes the photo with the phone camera', {
    pre: FAKE_APP, ua: APP('1.5'),
    run: async ({ ev, shot, toastTxt, s, send }) => {
      await sim('logreset=1');
      check(await ev(OPEN_ADD) === 'ok', 'Settings → Family → Add a child opens the editor');
      const b = JSON.parse(await ev(BUTTONS));
      check(b.b.length === 2 && b.b[0][0] === 'Take a photo' && b.b[0][1] && b.b[1][0] === 'Choose a photo' && b.b[1][1], 'two buttons side by side: Take a photo, Choose a photo', JSON.stringify(b.b));
      check(b.cap === 'environment' && b.acc === 'image/*' && b.hid, 'Take a photo asks for the back camera (input capture=environment, images only)', JSON.stringify(b));
      check(b.gal === 'image/*', 'Choose a photo still opens the gallery (no capture)', b.gal);
      await shot('D0_family_buttons.png');
      // what the camera app hands back: a photo arrives in the capture input
      const { root } = await send('DOM.getDocument', { depth: 0 }, s);
      const { nodeId } = await send('DOM.querySelector', { nodeId: root.nodeId, selector: '.fam-edit input[capture]' }, s);
      await send('DOM.setFileInputFiles', { nodeId, files: [path.join(__dirname, 'frames', 'f1.jpg')] }, s);
      await sleep(700);
      const px = await ev("(function(){var d=document.querySelector('.fam-crop canvas').getContext('2d').getImageData(128,128,1,1).data;return [d[0],d[1],d[2]].join(',')})()");
      check(px !== '21,16,31', 'the photo from the camera shows in the circle', px);
      await ev("(function(){var i=document.querySelector('.fam-edit input[type=text]');i.value='Lina';i.dispatchEvent(new Event('input',{bubbles:true}))})()");
      await ev("[].slice.call(document.querySelectorAll('.fam-edit .row')).pop().querySelector('.btn:not(.ghost)').click()");
      await sleep(1200);
      const put = (await sim('log=1')).kidsPut;
      check(put.some(x => /^k\w+-\w+\.jpg$/.test(x[0]) && x[2] === 1 && x[1] > 2000) && put.some(x => x[0] === 'kids.json'), 'saved on the robot: a JPEG of the face, then the list', JSON.stringify(put));
      check(await ev("__nassar.Family.kids.some(function(k){return k.en==='Lina'})"), 'the new child is in the family');
      check(/Saved/.test(await toastTxt()), 'saved message', await toastTxt());
      // Arabic
      await ev("__nassar.I18n.set('ar')"); await sleep(400);
      check(await ev(OPEN_ADD) === 'ok', 'Arabic: the editor opens');
      const ba = JSON.parse(await ev(BUTTONS));
      check(ba.b[0][0] === 'التقط صورة' && ba.b[1][0] === 'اختر صورة', 'Arabic: التقط صورة / اختر صورة', JSON.stringify(ba.b));
      await shot('D1_family_buttons_arabic.png');
      await ev("__nassar.I18n.set('en')"); await sleep(300);   // later scenarios share this profile
    }
  });
  await scenario('family: app 1.4 cannot open the camera, so only the gallery button shows', {
    pre: FAKE_APP, ua: APP('1.4'),
    run: async ({ ev }) => {
      check(await ev(OPEN_ADD) === 'ok', 'the editor opens');
      const b = JSON.parse(await ev(BUTTONS));
      check(b.b.length === 2 && !b.b[0][1] && b.b[1][0] === 'Choose a photo' && b.b[1][1], 'Take a photo hidden, Choose a photo shown', JSON.stringify(b.b));
    }
  });

  console.log('\nRESULT: ' + pass + ' passed, ' + fail + ' failed');
  ws.close(); edge.kill();
  process.exit(fail ? 1 : 0);
}
main().catch(e => { console.error('DRIVER ERROR', e); process.exit(2); });
