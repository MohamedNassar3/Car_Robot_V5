// يشغّل اختبارات الصفحة في متصفح حقيقي بلا واجهة (Edge أو Chrome) أمام روبوت محاكى ، على ويندوز ولينكس وماك.
//   node run.js                  كل المجموعات معًا (لكل مجموعة روبوتها ومنفذها)
//   node run.js viewer faces     مجموعات بعينها
//   BROWSER=/path/to/chrome node run.js
// يحتاج Node 22 فأحدث ولا شيء غيره. اللقطات والسجلات في out/.
'use strict';
const { spawn } = require('child_process'), fs = require('fs'), path = require('path'), net = require('net');
const HERE = __dirname, OUT = path.join(HERE, 'out'), PAGE = path.join(HERE, '..', '..', 'esp32cam', 'app', 'index.html');
const ALL = ['viewer', 'media', 'faces', 'map'];
const suites = process.argv.slice(2).length ? process.argv.slice(2) : ALL;
const BROWSER = [process.env.BROWSER, 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Google/Chrome/Application/chrome.exe', '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser', '/usr/bin/microsoft-edge',
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'].find(p => p && fs.existsSync(p));

const up = port => new Promise(res => { const s = net.connect(port, '127.0.0.1', () => { s.destroy(); res(true); }); s.on('error', () => res(false)); });
async function run(name, i) {
  const port = 8080 + i * 10, dir = path.join(OUT, name), env = Object.assign({}, process.env, { MOCK_PORT: String(port) });
  fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir, { recursive: true });
  if (await up(port)) throw new Error('port ' + port + ' is in use');
  const mock = spawn(process.execPath, [path.join(HERE, 'mock.js'), PAGE, path.join(HERE, 'frames')], { env, stdio: 'ignore' });
  try {
    for (let k = 0; k < 100 && !(await up(port)); k++) await new Promise(r => setTimeout(r, 100));
    const log = fs.createWriteStream(path.join(dir, 'run.log'));
    const code = await new Promise((res, rej) => {
      const p = spawn(process.execPath, [path.join(HERE, 'drive_' + name + '.js'), BROWSER, dir], { env });
      p.stdout.pipe(log); p.stderr.pipe(log); p.on('close', res); p.on('error', rej);
    });
    await new Promise(r => log.end(r));
    const txt = fs.readFileSync(path.join(dir, 'run.log'), 'utf8');
    return { name, code, sum: (txt.match(/RESULT: .*/) || ['no result'])[0], bad: txt.split('\n').filter(l => /^(FAIL|DRIVER ERROR)/.test(l)) };
  } finally {
    mock.kill();                                            // وملف المتصفح المؤقت (عشرات الميجابايت) لا يبقى
    for (const d of fs.readdirSync(dir).filter(f => f.startsWith('profile')))
      try { fs.rmSync(path.join(dir, d), { recursive: true, force: true, maxRetries: 20, retryDelay: 250 }); } catch (e) { /* المتصفح ما زال يُغلق */ }
  }
}
(async function () {
  if (!BROWSER) { console.error('No Edge/Chrome found: set BROWSER=<path>'); process.exit(2); }
  const t0 = Date.now(), r = await Promise.all(suites.map(s => run(s, ALL.indexOf(s))));
  r.forEach(x => { console.log(x.name.padEnd(7) + x.sum); x.bad.forEach(l => console.log('    ' + l)); });
  const ok = r.every(x => x.code === 0);
  console.log((ok ? 'ALL PASSED' : 'FAILED') + ' in ' + Math.round((Date.now() - t0) / 1000) + ' s');
  process.exit(ok ? 0 : 1);
})().catch(e => { console.error(e); process.exit(2); });
