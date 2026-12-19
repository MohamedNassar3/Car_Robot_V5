/* Runs inside each screen of the demo, before the robot's own page script. The page itself is unchanged: here its network calls
   (commands, map, faces, family files, video) are answered by the simulated robot in the parent page instead of the real one. */
(function () {
  'use strict';
  let W = null;
  try { W = window.parent !== window ? window.parent.World : null; } catch (e) { /* opened inside someone else's page */ }
  if (!W) { location.replace('index.html'); return; }
  const APP = /^[0-9a-f]{32}$/.test(new URLSearchParams(location.search).get('key') || '');

  /* settings live in this page's memory only: both screens share one address, so they must not share one storage */
  let prefs = JSON.stringify({ pv: 2, faces: true, kid: '', lang: new URLSearchParams(location.search).get('lang') || 'en' });
  try {
    Storage.prototype.getItem = function () { return prefs; };
    Storage.prototype.setItem = function (k, v) { prefs = String(v); };
  } catch (e) { /* no storage at all: the page copes */ }

  const mine = u => /^\/api\//.test(u.pathname), netFetch = window.fetch.bind(window);
  window.fetch = function (input, init) {
    const u = new URL(typeof input === 'string' ? input : input.url, location.href);
    if (!mine(u)) return netFetch(input, init);
    const o = init || {};
    return new Promise(function (res, rej) {
      if (o.signal) o.signal.addEventListener('abort', function () { rej(new DOMException('aborted', 'AbortError')); });
      setTimeout(function () {                                   // a short trip over the robot's Wi-Fi
        const r = W.api(APP, (o.method || 'GET').toUpperCase(), u, o.body);
        res(new Response(r.body, { status: r.status, headers: { 'Content-Type': r.type } }));
      }, 10);
    });
  };
  navigator.sendBeacon = function (url, body) { W.api(APP, 'POST', new URL(url, location.href), body); return true; };
  window.__demoFile = function (name) { return W.fileUrl(name); };          // family pictures (build.py points Family.url here)

  /* video: the page asks for a stream address, and gets the simulator's pictures one by one */
  const cam = document.getElementById('cam'), src = Object.getOwnPropertyDescriptor(HTMLImageElement.prototype, 'src');
  let leave = null, busy = 0;
  function stop() { if (leave) leave(); leave = null; busy = 0; }
  function next(url) {
    const t = performance.now();
    if (busy && t - busy < 500) return;                          // still loading the last picture: skip this one, as the robot does for a slow viewer
    busy = t; src.set.call(cam, url);
  }
  cam.decoding = 'sync';
  cam.addEventListener('load', function () { busy = 0; });
  cam.addEventListener('error', function () { busy = 0; });
  Object.defineProperty(cam, 'src', {
    configurable: true,
    get: function () { return src.get.call(cam); },
    set: function (v) { stop(); if (/^demo/.test(v)) leave = W.watch(next); else src.set.call(cam, v); }
  });
  cam.removeAttribute = function (n) { if (n === 'src') stop(); Element.prototype.removeAttribute.call(cam, n); };
  window.addEventListener('pagehide', stop);
})();
