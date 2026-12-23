// The settings page in a headless Edge (nothing on screen) against a small stand-in for whlite's server: node tests/page_test.mjs
import http from 'node:http'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import { spawn, spawnSync } from 'node:child_process';
const root = path.resolve(import.meta.dirname, '..'), files = {}, applied = []; let delay = 0;
for (const f of fs.readdirSync(root + '/ui/defaults')) files['settings/' + f] = fs.readFileSync(root + '/ui/defaults/' + f, 'utf8');
files['settings/mac-island.txt'] = files['settings/mac-island.txt'].replace(/^Pill.Size.*\n/m, '');   // an older file without this setting
files['settings/general.txt'] = 'Language\ts\tnl\n';
files['mods.cfg'] = Object.keys(files).map(f => f.slice(9, -4)).map(i => `${i}\t${i}.exe\t@tool\t\t0`).join('\n') + '\n';
const test = `<script type="module">
const wait = ms => new Promise(r => setTimeout(r, ms)), out = [], check = (c, n) => out.push((c ? 'ok   ' : 'FAIL ') + n);
const file = async () => (await fetch('/t/get?n=settings/mac-dock.txt')).text(), ext = (k, t, v) => fetch('/t/set?k=' + k + '&t=' + t + '&v=' + v), val = (s, k) => (s.match(new RegExp('^' + k.replace('.', '[.]') + '\\\\t.\\\\t(.*)$', 'm')) || [])[1];
const T = 'Layout.ShowMusic', mus = () => $$('.chip').find(c => c.textContent === 'Muziek'), on = () => mus().getAttribute('aria-pressed') === 'true', $$ = s => [...document.querySelectorAll(s)], idle = () => document.querySelector('#saved').className.trim() === 'saved', open = n => $$('.nav').find(x => x.title === n).click();
const until = async (f, ms = 6000) => { const t = Date.now(); while (Date.now() - t < ms) { if (await f()) return true; await wait(20); } return false; };
addEventListener('error', e => out.push('FAIL ' + e.message)); addEventListener('unhandledrejection', e => out.push('FAIL ' + e.reason));
try {
  await until(() => document.querySelector('.nav'));
  check(!/Thema|Donker|Licht glas/.test(document.querySelector('#main').textContent), 'no themes to choose from: everything is glass'); open('Dock');
  mus().click(); check(await until(async () => val(await file(), T) === '0'), 'one click is saved, without a button'); check(await until(idle), 'says that everything is saved');
  mus().click(); check(await until(async () => val(await file(), T) === '1'), 'and back again'); await until(idle);
  for (const n of ['Dock', 'Dynamic Island', 'Launchpad', 'Widgets', 'Wallpaper', 'Statistieken', 'Vensterranden', 'Systeem']) { open(n); check(document.querySelector('h1').textContent === n && !/undefined|NaN|null/.test(document.querySelector('#main').textContent), 'page ' + n); }
  open('Dock'); const def = () => $$('label.row').find(r => /Standaardinstellingen/.test(r.textContent)).querySelector('input'), fold = () => document.querySelector('.fold').classList.contains('open');
  check(def().checked && !fold(), 'extra settings are hidden by default'); def().click(); check(fold(), 'and appear when the defaults are switched off'); await wait(300);
  const x = document.querySelector('.fold input[type=range]'); x.value = 15; x.oninput(); check(await until(async () => /Spacing\\ti\\t15$/m.test(await file())), 'an extra setting is saved'); await until(idle);
  def().click(); check(await until(async () => /Spacing\\ti\\t6$/m.test(await file())), 'back to the defaults'); $$('#toast button')[0].click(); check(await until(async () => /Spacing\\ti\\t15$/m.test(await file())), 'and undo brings it back'); await until(idle);
  await ext('Behavior.Pinned', 's', 'NIEUW'); mus().click(); await until(async () => val(await file(), T) === '0'); let s = await file(); check(val(s, 'Behavior.Pinned') === 'NIEUW' && val(s, T) === '0', 'what the Dock saved itself is kept');
  await until(idle); await ext(T, 'i', '1'); check(await until(on, 7000), 'the page follows a change from outside');
  await fetch('/t/slow?ms=400'); const r = document.querySelector('input[type=range]'); r.value = 50; r.oninput(); await wait(900); r.value = 60; r.oninput(); await fetch('/t/slow?ms=0'); check(await until(async () => /IconSize\\ti\\t60$/m.test(await file())), 'a slider moved during the saving counts'); await until(idle);
  const r2 = document.querySelector('input[type=range]'); r2.dispatchEvent(new PointerEvent('pointerdown', { bubbles: true })); await ext(T, 'i', '0'); await wait(5200); check(r2.isConnected, 'nothing is redrawn while a slider is held'); r2.dispatchEvent(new PointerEvent('pointerup', { bubbles: true }));
  await until(() => !on(), 7000); for (let i = 0; i < 7; i++) mus().click(); await until(idle); check(on() && val(await file(), T) === '1', 'fast clicking: the last choice wins');
  open('Dynamic Island'); check($$('.seg button').find(b => b.textContent === 'Middel').classList.contains('sel') && $$('label.row').find(r => /Standaardinstellingen/.test(r.textContent)).querySelector('input').checked, 'a setting missing from an older file counts as the default');
  const seek = q => { const f = document.querySelector('#find'); f.value = q; f.oninput(); return $$('.hit .t').map(x => x.textContent); };
  check(seek('afronding')[0] === 'Afronding', 'search finds an extra setting'); $$('.hit')[0].click(); check(document.querySelector('h1').textContent === 'Dock' && document.querySelector('.fold').classList.contains('open') && !!document.querySelector('.flash'), 'and goes to it, opened and marked');
  check(seek('startmenu').length > 0 && seek('zoom').length > 0, 'search knows everyday words'); check(seek('qqqq').length === 0 && /Niets gevonden/.test(document.querySelector('#main').textContent), 'search without a result says so'); document.querySelector('#find').value = '';
  for (const n of ['Dock', 'Dynamic Island', 'Launchpad', 'Widgets', 'Statistieken']) { open(n); check(document.querySelector('#scene').children.length > 0, 'live picture of ' + n); }
  open('Dock'); { const i = document.querySelector('input[type=range]'), was = document.querySelector('.dk u').offsetWidth; i.value = 90; i.oninput(); check(document.querySelector('.dk u').offsetWidth > was, 'the picture follows the slider'); await until(idle); }
  open('Wallpaper'); check(![...document.querySelectorAll('.fold .t')].some(x => /bestand/i.test(x.textContent)), 'the defaults never touch the chosen wallpaper');
  open('Widgets'); const chip = n => $$('.chip').find(c => c.textContent === n); check(!/Tekst van de notitie/.test(document.querySelector("#main").textContent), 'no question about a widget that is off'); chip('Notitie').click(); check(/Tekst van de notitie/.test(document.querySelector('#main').textContent), 'it appears with the widget');
  $$('.head .sw input')[0].click(); check(await until(async () => /^mac-widgets.*\\t1$/m.test(await (await fetch('/t/get?n=mods.cfg')).text())), 'switching a part off is saved');
  open('Overzicht'); await until(() => $$('.wp').length); check($$('.wp').length === 10, 'the overview shows the ten wallpapers used last');
  $$('.wp')[7].click(); check(await until(async () => /we.7.project/.test(await (await fetch('/t/get?n=settings/mac-wallpaper.txt')).text())), 'a click on a wallpaper sets it'); check($$('.wp')[0].title === 'Wp 7', 'and it moves to the front');
  $$('.exp')[0].click(); check($$('.wp').length === 14, 'and all of them can be folded out'); check($$('.pop .row').length === 6, 'six popular settings'); await until(idle);
  open('Systeem'); const lang = $$('select')[0]; lang.value = 'en'; lang.dispatchEvent(new Event('change')); check(await until(() => document.querySelector('h1').textContent === 'System'), 'the language changes at once'); check(/Language\\ts\\ten/.test(await (await fetch('/t/get?n=settings/general.txt')).text()), 'and is kept');
  const dutch = /(^|[^a-z])(het|een|van|niet|met|voor|uit|zelf|tonen|je|zijn|instellingen)([^a-z]|$)/i, bad = [];
  for (let i = 0; i < $$('.nav').length; i++) { $$('.nav')[i].click(); await wait(30); const sw = $$('label.row').find(r => /default settings/.test(r.textContent)); if (sw && sw.querySelector('input').checked) sw.querySelector('input').click(); for (const x of $$('#main *')) for (const n of x.childNodes) if (n.nodeType === 3 && dutch.test(n.data)) bad.push(n.data); }
  check(!bad.length, 'nothing stays Dutch in English ' + bad.slice(0, 8).join(' / '));
} catch (e) { out.push('FAIL ' + e.stack); }
fetch('/t/done', { method: 'POST', body: out.join('\\n') });
</script>`;
const srv = http.createServer(async (q, a) => {
  const u = new URL(q.url, 'http://x'), g = k => u.searchParams.get(k); if (process.env.LOG) console.log(q.method, q.url); let body = ''; for await (const c of q) body += c; const send = (t, ty = 'text/plain') => { a.writeHead(200, { 'content-type': ty + '; charset=utf-8' }); a.end(t); };
  if (u.pathname === '/') return send(fs.readFileSync(root + '/ui/index.html', 'utf8').replace('</body>', () => test + '</body>'), 'text/html');
  if (u.pathname === '/schema.json') return send(fs.readFileSync(root + '/ui/schema.json', 'utf8'), 'application/json');
  if (u.pathname === '/lang.tsv') return send(fs.readFileSync(root + '/ui/lang.tsv', 'utf8')); if (u.pathname === '/api/wallpapers') return send(Array.from({ length: 14 }, (_, i) => `${i}\tWp ${i}\tvideo\tC:/we/${i}/project.json`).join('\n'));
  if (u.pathname === '/api/file') { if (q.method === 'PUT') { await new Promise(r => setTimeout(r, delay)); files[g('name')] = body; return send('ok'); } const now = files[g('name')] || ''; await new Promise(r => setTimeout(r, delay)); return send(now); }
  if (u.pathname === '/api/status') return send('autostart=1\n'); if (u.pathname === '/api/action') { applied.push(g('name')); return send('ok'); }
  if (u.pathname === '/t/get') return send(files[g('n')]); if (u.pathname === '/t/slow') { delay = +g('ms'); return send('ok'); }
  if (u.pathname === '/t/set') { const n = 'settings/mac-dock.txt', l = files[n].split('\n').filter(x => x && !x.startsWith(g('k') + '\t')); l.push(`${g('k')}\t${g('t')}\t${g('v')}`); files[n] = l.join('\n') + '\n'; return send('ok'); }
  if (u.pathname === '/t/done') { send('ok'); console.log(body); const bad = /FAIL/.test(body); console.log(bad ? 'FAILED' : 'ALL OK'); stop(); setTimeout(() => process.exit(+bad), 200); return; }
  a.writeHead(404); a.end();
}).listen(0, '127.0.0.1');
await new Promise(r => srv.on('listening', r));
const exe = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(f => fs.existsSync(f));
const prof = fs.mkdtempSync(os.tmpdir() + '/whpage-');
// Edge's first process ends at once and leaves the real ones running: stop everything that uses this test's own profile, nothing else
const stop = () => spawnSync('powershell', ['-NoProfile', '-c', `Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" | ? { $_.CommandLine -like '*${path.basename(prof)}*' } | % { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }`]);
spawn(exe, ['--headless=new', '--disable-gpu', '--no-first-run', '--user-data-dir=' + prof, `http://127.0.0.1:${srv.address().port}/?k=test`], { stdio: 'ignore' });
setTimeout(() => { console.log('FAILED: no answer'); stop(); process.exit(1); }, 60000);
