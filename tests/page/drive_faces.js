// Drives headless Edge against mock.js and checks the face AI overlay (button, states, boxes, names, polling, layout).
// usage: node drive_faces.js <edge.exe> <out dir>
'use strict';
const { spawn } = require('child_process'), fs = require('fs'), path = require('path');
const PORT = +process.env.MOCK_PORT || 8080;             // mock.js listens here, its video on the next port
const EDGE = process.argv[2], OUT = process.argv[3];
const KEY = require('crypto').createHash('sha256').update('NASSAR_CAR app key v1|mock-pass').digest('hex').slice(0, 32);   // the app's key for mock.js
const URL0 = 'http://127.0.0.1:' + PORT + '/?stream=http://127.0.0.1:' + (PORT + 1) + '/stream&key=' + KEY;
const sleep = ms => new Promise(r => setTimeout(r, ms));
const sim = async q => (await fetch('http://127.0.0.1:' + PORT + '/sim?' + (q || ''))).json();
let pass = 0, fail = 0;
function check(ok, what, extra) { if (ok) pass++; else fail++; console.log((ok ? 'PASS ' : 'FAIL ') + what + (extra !== undefined ? '  [' + extra + ']' : '')); }

// every pair of visible controls must not overlap (unless one contains the other), and none may leave the screen
const OVERLAP_ALL = ids => "(function(){var ids=" + JSON.stringify(ids) + ";var a=[];ids.forEach(function(s){document.querySelectorAll(s).forEach(function(e){if(e.hidden||e.closest('[hidden]'))return;var r=e.getBoundingClientRect();if(r.width&&r.height&&getComputedStyle(e).visibility!=='hidden')a.push([s+(e.id?'#'+e.id:''),r,e])})});var bad=[];" +
  "for(var i=0;i<a.length;i++)for(var j=i+1;j<a.length;j++){var p=a[i][1],q=a[j][1];if(a[i][2].contains(a[j][2])||a[j][2].contains(a[i][2]))continue;if(p.left<q.right-1&&q.left<p.right-1&&p.top<q.bottom-1&&q.top<p.bottom-1)bad.push(a[i][0]+'/'+a[j][0])}" +
  "a.forEach(function(x){var r=x[1];if(r.left<-0.5||r.top<-0.5||r.right>innerWidth+0.5||r.bottom>innerHeight+0.5)bad.push(x[0]+' off-screen')});return bad.join(',')})()";
const CONTROLS = ['#mapBox', '.vtools .tool', '#estop', '#pConn', '#pBatt', '#pWho', '#pMode', '#pRec', '#faceMsg', '#scopeMini', '#gear', '.quick', '#stick'];
const FSTATE = "JSON.stringify((function(F){var m=document.getElementById('faceMsg'),b=document.getElementById('btnFace');return {ok:F.ok,on:F.on,st:F.st,n:F.faces.length,seq:F.seq,kids:F.kids,shown:F.shown,btn:!b.hidden,label:b.getAttribute('aria-label'),pressed:b.getAttribute('aria-pressed'),msg:m.hidden?'':m.textContent,pref:__nassar.prefs.faces}})(__nassar.Faces))";
// pixels on the face canvas: k1 is the first kid -> ring colour #6fe3c1 ; unknown face -> near-white box/label background
const PIXELS = "(function(){var c=document.getElementById('cvFace'),g=c.getContext('2d'),d=g.getImageData(0,0,c.width,c.height).data,n={mint:0,white:0,any:0};" +
  "for(var i=0;i<d.length;i+=4){if(d[i+3]<60)continue;n.any++;var r=d[i],G=d[i+1],b=d[i+2];if(Math.abs(r-111)<30&&Math.abs(G-227)<30&&Math.abs(b-193)<30)n.mint++;else if(r>220&&G>215&&b>230)n.white++}return JSON.stringify(n)})()";

async function main() {
  const prof = path.join(OUT, 'profile-faces');
  fs.rmSync(prof, { recursive: true, force: true });
  const edge = spawn(EDGE, ['--headless=new', '--remote-debugging-port=9335', '--user-data-dir=' + prof, '--no-first-run', 'about:blank'], { stdio: 'ignore' });
  let ver = null;
  for (let i = 0; i < 50 && !ver; i++) { await sleep(200); try { ver = await (await fetch('http://127.0.0.1:9335/json/version')).json(); } catch (e) { /* */ } }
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
    await sim('reset=1&facereset=1&noface=' + (opts.noface ? 1 : 0) + '&facebad=' + (opts.facebad ? 1 : 0) + '&nokids=' + (opts.nokids ? 1 : 0));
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
    await send('Page.navigate', { url: URL0 + (opts.lang ? '&lang=' + opts.lang : '') }, s);
    const ev = async (expr) => {
      const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true }, s);
      if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception ? r.exceptionDetails.exception.description : r.exceptionDetails.text);
      return r.result.value;
    };
    const shot = async (file) => { const r = await send('Page.captureScreenshot', { format: 'png' }, s); fs.writeFileSync(path.join(OUT, file), Buffer.from(r.data, 'base64')); };
    const state = async () => JSON.parse(await ev(FSTATE));
    const running = async () => { for (const t0 = Date.now(); Date.now() - t0 < 8000; await sleep(60)) { const x = await state(); if (x.st === 'run' && x.n) break; } await sleep(250); };   // faces drawn
    let live = false;
    for (let i = 0; i < 60 && !live; i++) { await sleep(250); try { live = await ev("!!(window.__nassar && __nassar.Link.state==='ok' && __nassar.T.n>3 && __nassar.Video.alive)"); } catch (e) { /* */ } }
    check(live, 'page connected, status and video arriving');
    // closing the previous tab can push this one to the background, where the page rightly stops asking the robot
    for (let i = 0; i < 40; i++) { await send('Page.bringToFront', {}, s); await sleep(100); if (i > 4 && !(await ev('document.hidden'))) break; }
    await sleep(800);
    if (!opts.keepWho) await ev("(function(){var w=document.getElementById('whoSheet');if(w&&!w.hidden)document.getElementById('whoSkip').click()})()");
    await opts.run({ ev, shot, state, running });
    clearInterval(evTimer); while (events.length) onEv(events.shift());
    check(errors.length === 0, 'no script errors', errors.slice(0, 3).join(' | '));
    await send('Target.closeTarget', { targetId });
  }

  await scenario('portrait: faces and names over the video', {
    run: async ({ ev, shot, state }) => {
      let st = await state();
      const s0 = await sim();
      check(st.ok && st.btn, 'board supports face AI: button shown', JSON.stringify(st));
      check(s0.facePeeks >= 1 && s0.faceReqs === 0, 'only a peek at connect: face AI not started until asked', JSON.stringify(s0));
      check(!st.on && st.label === 'Show faces and names' && st.pressed === 'false', 'button label and state (off)');

      await ev("document.getElementById('btnFace').click()");
      const seen = [];
      for (let i = 0; i < 40; i++) {
        await sleep(100);
        st = await state();
        if (st.msg && seen[seen.length - 1] !== st.msg) seen.push(st.msg);
        if (st.st === 'run' && st.n) break;
      }
      check(seen.indexOf('Waking up the face AI…') >= 0 && seen.indexOf('Learning the family’s faces…') >= 0, 'shows waking up, then learning', seen.join(' → '));
      await sleep(600);
      st = await state();
      check(st.on && st.st === 'run' && st.n === 3 && !st.msg, 'running: three faces, no status line', JSON.stringify(st));
      check(st.label === 'Hide faces' && st.pressed === 'true' && st.pref === true, 'button says Hide faces, choice remembered');
      const px = JSON.parse(await ev(PIXELS));
      check(px.mint > 300 && px.white > 200, 'Sara’s box in her colour, the unknown face in white', JSON.stringify(px));
      const toastT = await ev("document.getElementById('toast').textContent");
      check(toastT === 'Hi Sara!', 'greets the recognised child', toastT);
      const r0 = (await sim()).faceReqs; await sleep(2000);
      const rate = ((await sim()).faceReqs - r0) / 2;
      check(rate >= 2.5 && rate <= 6, 'asks the robot about 4 times a second', rate + '/s');
      check(JSON.stringify(st.kids) === '[["k1",1],["k2",1]]', 'learning results arrive', JSON.stringify(st.kids));
      await shot('F1_faces_portrait.png');

      // the box follows the face (mock moves it with time)
      const b1 = await ev("JSON.stringify(__nassar.Faces.faces[0])"); await sleep(700);
      const b2 = await ev("JSON.stringify(__nassar.Faces.faces[0])");
      check(b1 !== b2, 'boxes update as the face moves', b1 + ' → ' + b2);

      // video off: no requests, explanation, overlay cleared
      await ev("document.getElementById('btnVideo').click()"); await sleep(700);
      st = await state();
      const r1 = (await sim()).faceReqs; await sleep(1500);
      const r2 = (await sim()).faceReqs;
      check(st.msg === 'Turn on the video to see faces' && r2 - r1 <= 1, 'video off: asks to turn it on, stops asking the robot', st.msg + ' reqs +' + (r2 - r1));
      check(JSON.parse(await ev(PIXELS)).any === 0, 'video off: no boxes left on screen');
      await ev("document.getElementById('btnVideo').click()");
      for (let i = 0; i < 30; i++) { await sleep(200); st = await state(); if (st.n && !st.msg && await ev('__nassar.Video.alive')) break; }
      check(st.n === 3 && !st.msg, 'video back on: faces again', JSON.stringify(st));

      // Arabic
      await ev("__nassar.I18n.set('ar')"); await sleep(400);
      st = await state();
      check(st.label === 'إخفاء الوجوه', 'Arabic button label', st.label);
      await shot('F2_faces_arabic.png');
      await ev("__nassar.I18n.set('en')"); await sleep(200);

      // with the room map in the corner: nothing overlaps
      await ev("document.getElementById('btnMap').click()"); await sleep(1200);
      const ov = await ev(OVERLAP_ALL(CONTROLS));
      check(ov === '', 'portrait: no control overlaps another', ov);
      await shot('F3_faces_map_portrait.png');
      await ev("document.getElementById('btnMap').click()");

      // off: no requests, overlay cleared, choice remembered
      await ev("document.getElementById('btnFace').click()"); await sleep(600);
      st = await state();
      const r3 = (await sim()).faceReqs; await sleep(1500);
      check(!st.on && st.pref === false && (await sim()).faceReqs - r3 <= 0, 'button off: stops asking the robot', JSON.stringify(st));
      check(JSON.parse(await ev(PIXELS)).any === 0, 'button off: overlay cleared');
      await sleep(2000);
      check((await sim()).faceSt === 'off', 'robot side stops after 3 s of silence');
    }
  });

  await scenario('a name stays long enough to read', {
    run: async ({ ev, shot }) => {
      const VIEW = "JSON.stringify(__nassar.Faces.view.map(e=>e.id))";
      const view = async () => JSON.parse(await ev(VIEW));
      const mint = async () => JSON.parse(await ev(PIXELS)).mint;
      const until = async (f, ms) => { const t0 = Date.now(); while (Date.now() - t0 < ms) { if (await f()) return Date.now() - t0; await sleep(40); } return -1; };
      const count = async id => (await view()).filter(x => x === id).length;
      await ev("document.getElementById('btnFace').click()");
      check(await until(async () => await count('k1') === 1, 6000) >= 0, 'Sara recognised');

      // the detector misses her: the name must not blink, stays 3 s, then leaves
      await sim('k1=gone');
      check(await until(async () => await ev('__nassar.Faces.faces.length') === 2, 2000) >= 0, 'the robot stops seeing her');
      await sleep(400);
      check(await count('k1') === 1 && await mint() > 300, 'a missed look does not erase the name');
      await sleep(1900);
      check(await count('k1') === 1 && await mint() > 300, 'name still readable more than 2 s later', await mint());
      await shot('F7_name_held.png');
      const left = await until(async () => await count('k1') === 0 && await mint() === 0, 4000);
      check(left >= 0, 'then it fades away', left + ' ms more');

      // she comes back, then one turned head makes the robot say "?": her name is kept on the same box
      await sim('k1=name');
      check(await until(async () => await ev('__nassar.Faces.faces.length') === 3 && await count('k1') === 1, 2000) >= 0, 'back in view: named again, once');
      await sim('k1=unk');
      check(await until(async () => (await ev('JSON.stringify(__nassar.Faces.faces[0][5])')) === '"?"', 2000) >= 0, 'the robot is unsure about her');
      await sleep(1200);
      check(await count('k1') === 1 && (await view()).length === 3, 'her name is kept, no second box', await ev(VIEW));
      const unk = await until(async () => await count('k1') === 0, 5000);
      check(unk >= 0 && (await view()).length === 3, 'a stranger in her place does not keep the name for long', unk + ' ms more');

      // the car turns while a name is held: it moves with her place in the picture, and leaves the picture with it
      const MINTX = "(function(){var c=document.getElementById('cvFace'),d=c.getContext('2d').getImageData(0,0,c.width,c.height).data,n=0,x=0;for(var i=0;i<d.length;i+=4)if(d[i+3]>200&&Math.abs(d[i]-111)<12&&Math.abs(d[i+1]-227)<12&&Math.abs(d[i+2]-193)<12){n++;x+=(i/4)%c.width}return n?x/n/c.width*640:-1})()";
      await sim('k1=name'); await until(async () => await count('k1') === 1, 2000);
      await sim('k1=gone'); await until(async () => await ev('__nassar.Faces.faces.length') === 2, 2000);
      const x0 = await ev(MINTX);
      await sim('turn=-10');
      const dx = await until(async () => await ev(MINTX) > x0 + 80, 1500);
      const x1 = await ev(MINTX);
      check(dx >= 0 && x1 < x0 + 130, 'a held name moves with the picture when the car turns', Math.round(x0) + ' to ' + Math.round(x1));
      await sim('turn=-70');
      const out = await until(async () => await count('k1') === 0 && await mint() === 0, 1500);
      check(out >= 0, 'and leaves with her instead of hanging over something else', out + ' ms');
      await sim('turn=80');

      // Hide faces clears everything at once, held names too
      await sim('k1=name'); await until(async () => await count('k1') === 1, 2000);
      await sim('k1=gone'); await until(async () => await ev('__nassar.Faces.faces.length') === 2, 2000);
      await ev("document.getElementById('btnFace').click()"); await sleep(120);
      check(JSON.parse(await ev(PIXELS)).any === 0, 'Hide faces clears held names immediately');
      await sim('k1=name');
    }
  });

  await scenario('driver sheet at start keeps Stop reachable, driver photo beside the connection dot', {
    keepWho: true,
    run: async ({ ev, shot }) => {
      check(!(await ev("document.getElementById('whoSheet').hidden")), 'Who is driving sheet is open');
      const hit = await ev("(function(){var b=document.getElementById('estop').getBoundingClientRect();var e=document.elementFromPoint(b.left+b.width/2,b.top+b.height/2);return !!(e&&e.closest('#estop'))})()");
      check(hit, 'Stop button can be tapped over the sheet');
      await shot('F0_who_sheet.png');
      await ev("document.getElementById('whoSkip').click()"); await sleep(300);
      const r = JSON.parse(await ev("JSON.stringify((function(){var a=document.getElementById('pConn').getBoundingClientRect(),b=document.getElementById('pWho').getBoundingClientRect();return {a:[a.left,a.right],b:[b.left,b.right],pos:getComputedStyle(document.getElementById('pWho')).position}})())"));
      check(r.b[0] >= r.a[1] && r.pos === 'relative', 'driver photo sits next to the connection dot, not on it', JSON.stringify(r));
    }
  });

  await scenario('family card: a photo without a face', {
    facebad: true,
    run: async ({ ev, state, running }) => {
      await ev("document.getElementById('btnFace').click()"); await running();
      const st = await state();
      check(JSON.stringify(st.kids) === '[["k1",1],["k2",0]]', 'robot reports Omar’s photo has no face', JSON.stringify(st.kids));
      const txt = await ev("(function(){var c=__nassar.Family.card();var w=c.querySelector('.hint.warn');return w?w.textContent:''})()");
      check(/couldn’t find a face in the photo of Omar\./.test(txt), 'family card explains which photo to replace', txt);
      await ev("__nassar.I18n.set('ar')"); await sleep(300);
      const txa = await ev("(function(){var c=__nassar.Family.card();var w=c.querySelector('.hint.warn');return w?w.textContent:''})()");
      check(/عمر/.test(txa) && /لم يجد الروبوت وجهًا/.test(txa), 'Arabic family note', txa);
      await ev("__nassar.I18n.set('en')");
      await ev("document.getElementById('btnFace').click()");
    }
  });

  await scenario('no kids saved yet', {
    nokids: true,
    run: async ({ ev, state, running }) => {
      await ev("document.getElementById('btnFace').click()"); await sleep(200);
      const t = await ev("document.getElementById('toast').textContent");
      check(/Add the kids’ photos/.test(t), 'suggests adding the kids’ photos', t);
      await running();
      const st = await state();
      check(st.n === 3 && st.st === 'run', 'faces still shown (as unknown)', JSON.stringify(st));
      const px = JSON.parse(await ev(PIXELS));
      check(px.mint === 0 && px.white > 200, 'no child colours, unknown faces in white', JSON.stringify(px));
      await ev("document.getElementById('btnFace').click()");
    }
  });

  await scenario('landscape with faces and map', {
    w: 915, h: 412,
    run: async ({ ev, shot, state, running }) => {
      await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()"); await running();
      check((await state()).n === 3, 'faces shown in landscape', await ev("(function(n){return JSON.stringify({st:n.Faces.st,busy:n.Faces.busy,timer:n.Faces.t,fails:n.Faces.fails,want:n.Faces.lastWant,seq:n.Faces.seq,video:n.Video.alive,link:n.Link.state,hidden:document.hidden})})(__nassar)"));
      const ov = await ev(OVERLAP_ALL(CONTROLS));
      check(ov === '', 'landscape: no control overlaps another', ov);
      await shot('F4_landscape.png');
      await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()");
    }
  });

  await scenario('landscape Arabic (right-to-left)', {
    w: 915, h: 412, lang: 'ar',
    run: async ({ ev, shot }) => {
      await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()"); await sleep(600);
      const ov = await ev(OVERLAP_ALL(CONTROLS));
      check(ov === '', 'RTL landscape: no control overlaps another (while waking up)', ov);
      await sleep(2200);
      await shot('F5_landscape_ar.png');
      await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()");
      await ev("__nassar.I18n.set('en')");
    }
  });

  for (const [w, h] of [[360, 740], [320, 640], [390, 844]]) {
    await scenario('narrow portrait ' + w + 'x' + h, {
      w, h,
      run: async ({ ev, shot }) => {
        await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()"); await sleep(500);
        const ov = await ev(OVERLAP_ALL(CONTROLS));
        check(ov === '', 'narrow: no control overlaps another (with the status line)', ov);
        await sleep(2200);
        const ov2 = await ev(OVERLAP_ALL(CONTROLS));
        check(ov2 === '', 'narrow: no control overlaps another (running)', ov2);
        await shot('F6_portrait_' + w + '.png');
        await ev("document.getElementById('btnFace').click()"); await ev("document.getElementById('btnMap').click()");
      }
    });
  }

  await scenario('camera board without face AI (WROVER / older firmware)', {
    noface: true,
    run: async ({ ev, state }) => {
      await sleep(500);
      const st = await state();
      check(!st.ok && !st.btn, 'face button stays hidden', JSON.stringify(st));
      const s1 = await sim(); await sleep(1500);
      check((await sim()).faceReqs === 0 && s1.faceReqs === 0, 'never asks the robot to run face AI');
    }
  });

  console.log('\nRESULT: ' + pass + ' passed, ' + fail + ' failed');
  ws.close(); edge.kill();
  process.exit(fail ? 1 : 0);
}
main().catch(e => { console.error('DRIVER ERROR', e); process.exit(2); });
