// Drives headless Edge against mock.js (simulated robot in a virtual room) and checks the room map panel.
// usage: node drive_map.js <edge.exe> <out dir>
'use strict';
const { spawn } = require('child_process'), fs = require('fs'), path = require('path');
const PORT = +process.env.MOCK_PORT || 8080;             // mock.js listens here, its video on the next port
const EDGE = process.argv[2], OUT = process.argv[3];
const APPKEY = require('crypto').createHash('sha256').update('NASSAR_CAR app key v1|mock-pass').digest('hex').slice(0, 32);   // the app's key for mock.js
const URL0 = 'http://127.0.0.1:' + PORT + '/?stream=http://127.0.0.1:' + (PORT + 1) + '/stream&key=' + APPKEY;
const sleep = ms => new Promise(r => setTimeout(r, ms));
const sim = async q => (await fetch('http://127.0.0.1:' + PORT + '/sim?' + (q || ''))).json();
let pass = 0, fail = 0;
function check(ok, what, extra) { if (ok) pass++; else fail++; console.log((ok ? 'PASS ' : 'FAIL ') + what + (extra !== undefined ? '  [' + extra + ']' : '')); }

const OVERLAP = ids => "(function(){var ids=" + JSON.stringify(ids) + ";var a=[];ids.forEach(function(s){document.querySelectorAll(s).forEach(function(e){if(!e.hidden&&e.offsetParent!==null||e.id==='mapBox'&&!e.hidden){var r=e.getBoundingClientRect();if(r.width&&r.height)a.push([s,r])}})});var bad=[];" +
  "for(var i=0;i<a.length;i++)for(var j=i+1;j<a.length;j++){var p=a[i][1],q=a[j][1];if(a[i][0]!=='#mapBox'&&a[j][0]!=='#mapBox')continue;if(p.left<q.right-1&&q.left<p.right-1&&p.top<q.bottom-1&&q.top<p.bottom-1)bad.push(a[i][0]+'/'+a[j][0])}" +
  "a.forEach(function(x){var r=x[1];if(r.left<0||r.top<0||r.right>innerWidth+0.5||r.bottom>innerHeight+0.5)bad.push(x[0]+' off-screen')});return bad.join(',')})()";
const CONTROLS = ['#mapBox', '#btnVideo', '#btnShot', '#btnRec', '#btnMap', '#btnFs', '#estop', '#pConn', '#pBatt', '#pMode', '#scopeMini', '#gear', '.quick', '#stick', '#tabs button'];
const KEY = k => "window.dispatchEvent(new KeyboardEvent('keydown',{key:'" + k + "'}))";
const MAPSTATE = "JSON.stringify((function(M){return {on:M.on,big:M.big,rev:M.rev,np:M.np,fl:M.fl,img:!!M.img,w:M.w,h:M.h,gone:M.gone,msg:document.getElementById('mapMsg').hidden?'':document.getElementById('mapMsg').textContent}})(__nassar.RoomMap))";
const PIXELS = "(function(){var c=document.getElementById('cvMap'),g=c.getContext('2d'),d=g.getImageData(0,0,c.width,c.height).data,n={wall:0,free:0,path:0};" +
  "for(var i=0;i<d.length;i+=4){var r=d[i],G=d[i+1],b=d[i+2],a=d[i+3];if(a<40)continue;if(r>230&&G<130&&b<140)n.wall++;else if(r>160&&G>140&&b>230&&r<200)n.path++;else if(r>200&&G>200&&b>200)n.free++}return JSON.stringify(n)})()";

async function main() {
  const prof = path.join(OUT, 'profile-map');
  const edge = spawn(EDGE, ['--headless=new', '--remote-debugging-port=9334', '--user-data-dir=' + prof, '--no-first-run', 'about:blank'], { stdio: 'ignore' });
  let ver = null;
  for (let i = 0; i < 50 && !ver; i++) { await sleep(200); try { ver = await (await fetch('http://127.0.0.1:9334/json/version')).json(); } catch (e) { /* */ } }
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
    await sim('reset=1&nomap=' + (opts.nomap ? 1 : 0));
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
    const state = async () => JSON.parse(await ev(MAPSTATE));
    let live = false;
    for (let i = 0; i < 60 && !live; i++) { await sleep(250); try { live = await ev("!!(window.__nassar && __nassar.Link.state==='ok' && __nassar.T.n>3)"); } catch (e) { /* */ } }
    check(live, 'page connected and status arriving');
    // closing the previous tab can push this one to the background, where the page rightly stops asking the robot
    for (let i = 0; i < 40; i++) { await send('Page.bringToFront', {}, s); await sleep(100); if (i > 4 && !(await ev('document.hidden'))) break; }
    await sleep(600);
    await opts.run({ ev, shot, state });
    clearInterval(evTimer); while (events.length) onEv(events.shift());
    check(errors.length === 0, 'no script errors', errors.slice(0, 3).join(' | '));
    await send('Target.closeTarget', { targetId });
  }

  await scenario('portrait: map follows Avoid mode', {
    run: async ({ ev, shot, state }) => {
      let st = await state();
      check(!st.on && await ev("document.getElementById('mapBox').hidden"), 'map hidden while the robot is idle');
      check(await ev("document.getElementById('btnMap').getAttribute('aria-label')") === 'Show room map', 'map button label');
      await ev("document.getElementById('btnMap').click()"); await sleep(1200);
      st = await state();
      check(st.on && /Avoid mode/.test(st.msg), 'map shown on request, explains how to start', st.msg);
      await shot('M0_empty_portrait.png');
      await ev("document.getElementById('btnMap').click()"); await sleep(300);
      check(!(await state()).on, 'map button hides it again');
      const r0 = (await sim()).mapReqs; await sleep(2500);
      check((await sim()).mapReqs === r0, 'no map requests while hidden');

      await ev(KEY('3')); await sleep(1500);
      const sm = await sim();
      check(sm.m === 3 && sm.active, 'Avoid mode reached the robot and the map started', JSON.stringify(sm));
      st = await state();
      check(st.on, 'entering Avoid mode shows the map by itself');
      await sleep(22000);
      st = await state();
      const s2 = await sim();
      check(st.rev === s2.rev || st.rev >= s2.rev - 40, 'page keeps up with the map (rev)', st.rev + ' vs ' + s2.rev);
      check(st.np > 20 && st.img && st.w > 10 && st.h > 10, 'path and cells arrived', JSON.stringify(st));
      check(!st.msg, 'no message over a live map', st.msg);
      check(await ev("__nassar.Settings.vals[16]") === 60, 'top speed read from the robot for the map');
      const px = JSON.parse(await ev(PIXELS));
      check(px.wall > 20 && px.path > 10, 'obstacles and path drawn on the canvas', JSON.stringify(px));
      console.log('     sim map quality so far: ' + JSON.stringify(s2));
      await shot('M1_live_portrait.png');

      await ev("document.getElementById('mapTap').click()"); await sleep(800);
      st = await state();
      check(st.big && await ev("getComputedStyle(document.querySelector('#mapBox .mfoot')).display") === 'flex', 'tap enlarges the map with its legend');
      check(await ev("document.getElementById('mapState').textContent") === 'Drawing', 'state says Drawing');
      const hit = await ev("(function(){var b=document.getElementById('estop').getBoundingClientRect();var e=document.elementFromPoint(b.left+b.width/2,b.top+b.height/2);return !!(e&&e.closest('#estop'))})()");
      check(hit, 'Stop button stays reachable above the big map');
      await shot('M2_big_portrait.png');

      await ev("document.getElementById('mapNew').click()"); await sleep(200);
      check(await ev("document.getElementById('mapNew').textContent") === 'Tap again to clear', 'New map asks for a second tap');
      await sleep(3400);
      check(await ev("document.getElementById('mapNew').textContent") === 'New map', 'confirmation times out');
      const before = (await sim()).rev;
      await ev("document.getElementById('mapNew').click()"); await sleep(150); await ev("document.getElementById('mapNew').click()"); await sleep(700);
      st = await state();
      const s3 = await sim();
      check(s3.path < 15 && st.np < 15, 'two taps start a new map', 'path ' + s3.path + ' np ' + st.np + ' rev ' + before + '→' + s3.rev);

      await sim('lift=1');
      const trace = [];
      for (let i = 0; i < 16; i++) {
        await sleep(250);
        st = await state();
        const sm2 = await sim();
        trace.push((i * 250 + 250) + 'ms fl=' + st.fl + ' rev=' + st.rev + '/' + sm2.rev + ' reqs=' + sm2.mapReqs + ' lost=' + sm2.lost + ' T.f=' + await ev('__nassar.T.f') + ' link=' + await ev('__nassar.Link.state'));
        if (/lifted/.test(st.msg)) break;
      }
      check(/lifted/.test(st.msg), 'lifted robot is explained', st.msg + '\n      ' + trace.join('\n      '));
      await shot('M3_lifted_big.png');
      await sim('lift=0'); await sleep(1800);
      const s4 = await sim();
      st = await state();
      check(!s4.lost && !/lifted/.test(st.msg), 'back on the floor: a new map begins', JSON.stringify({ lost: s4.lost, msg: st.msg }));

      await ev("__nassar.I18n.set('ar')"); await sleep(5000);
      check(await ev("document.getElementById('mapState').textContent") === 'يرسم الآن', 'Arabic state text');
      check(await ev("document.getElementById('mapNew').textContent") === 'خريطة جديدة', 'Arabic New map');
      await shot('M4_big_arabic.png');
      await ev("__nassar.I18n.set('en')"); await sleep(300);

      await ev("document.getElementById('mapSize').click()"); await sleep(400);
      check(!(await state()).big, 'shrink button returns to the corner');
      await ev(KEY('0')); await sleep(1500);
      st = await state();
      check(st.on, 'leaving Avoid mode keeps the map on screen');
      await ev("document.getElementById('mapTap').click()"); await sleep(500);
      const ps = await ev("document.getElementById('mapState').textContent");
      check(/Paused/.test(ps), 'state says Paused after leaving Avoid mode', ps + ' T.m=' + await ev('__nassar.T.m') + ' sim=' + JSON.stringify(await sim()));
      await ev("document.getElementById('mapSize').click()");
      const ov = await ev(OVERLAP(CONTROLS));
      check(ov === '', 'portrait: map overlaps no control', ov);
    }
  });

  await scenario('landscape', {
    w: 915, h: 412,
    run: async ({ ev, shot, state }) => {
      await ev(KEY('3')); await sleep(9000);
      check((await state()).on, 'map shown in Avoid mode');
      const ov = await ev(OVERLAP(CONTROLS));
      check(ov === '', 'landscape: map overlaps no control', ov);
      await shot('M5_landscape.png');
      await ev("document.getElementById('mapTap').click()"); await sleep(700);
      const hit = await ev("(function(){var b=document.getElementById('estop').getBoundingClientRect();var e=document.elementFromPoint(b.left+b.width/2,b.top+b.height/2);return !!(e&&e.closest('#estop'))})()");
      check(hit, 'landscape big map: Stop button reachable');
      await shot('M6_landscape_big.png');
      await ev("document.getElementById('mapSize').click()"); await sleep(300);
      await ev(KEY('0'));
    }
  });

  await scenario('landscape Arabic (right-to-left)', {
    w: 915, h: 412, lang: 'ar',
    run: async ({ ev, shot }) => {
      await ev("document.getElementById('btnMap').click()"); await sleep(1500);
      const ov = await ev(OVERLAP(CONTROLS));
      check(ov === '', 'RTL landscape: map overlaps no control', ov);
      await shot('M7_landscape_ar.png');
      await ev("__nassar.I18n.set('en')");
    }
  });

  for (const [w, h] of [[360, 740], [320, 640]]) {
    await scenario('narrow portrait ' + w + 'x' + h, {
      w, h,
      run: async ({ ev, shot }) => {
        await ev("document.getElementById('btnMap').click()"); await sleep(1200);
        const ov = await ev(OVERLAP(CONTROLS));
        check(ov === '', 'narrow: map overlaps no control', ov);
        await shot('M8_portrait_' + w + '.png');
      }
    });
  }

  await scenario('camera board without a map (old firmware)', {
    nomap: true,
    run: async ({ ev, state }) => {
      await ev("document.getElementById('btnMap').click()"); await sleep(1500);
      const st = await state();
      check(st.gone && /no room map/.test(st.msg), 'explains the board has no map', st.msg);
    }
  });

  console.log('\nRESULT: ' + pass + ' passed, ' + fail + ' failed');
  ws.close(); edge.kill();
  process.exit(fail ? 1 : 0);
}
main().catch(e => { console.error('DRIVER ERROR', e); process.exit(2); });
