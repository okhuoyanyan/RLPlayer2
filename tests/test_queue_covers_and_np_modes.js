// Real Headless Edge CDP test for:
// 1) Track cover thumbnails in Queue, Recent Plays, Favorites, and Saved Queues
// 2) Now Playing lyrics bilingual line spacing (original<->translation < translation<->next stanza)
// 3) Now Playing single-line vs waterfall lyrics mode (buttons + context menu + persistence)
// 4) Now Playing full waveform vs standalone bar progress mode (buttons + persistence)
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const net = require('node:net');
const cp = require('node:child_process');

const argv = process.argv.slice(2);
const arg = (n, d) => { const i = argv.indexOf(n); return i < 0 ? d : argv[i + 1]; };
const root = path.resolve(arg('--source', path.join(__dirname, '..')));
const workRoot = path.resolve(arg('--work-root', path.join(root, 'build359', 'ui-modes-evidence')));
fs.mkdirSync(workRoot, { recursive: true });
const home = fs.mkdtempSync(path.join(workRoot, 'run-'));
const compiler = arg('--cxx', process.env.CXX || 'C:/Program Files/AMD/ROCm/7.2/bin/clang++.exe');

const cpp = path.join(home, 'export-ui.cpp');
const exe = path.join(home, 'export-ui.exe');
const htmlFile = path.join(home, 'ui.html');
const jsFile = path.join(home, 'app.js');
fs.writeFileSync(
  cpp,
  '#include <fstream>\n#include "net/ui_page.h"\n#include "net/ui_script.h"\n' +
  'int main(int n,char**v){if(n!=3)return 2;std::ofstream(v[1],std::ios::binary)<<rta::net::rta_ui_page();' +
  'std::ofstream(v[2],std::ios::binary)<<rta::net::rta_ui_script();}\n'
);
const build = cp.spawnSync(compiler, ['-std=c++23', '-O0', '-I' + path.join(root, 'src'), cpp, '-o', exe], { windowsHide: true, encoding: 'utf8' });
if (build.status !== 0) throw Error('UI export compile failed: ' + build.stdout + build.stderr);
const exp = cp.spawnSync(exe, [htmlFile, jsFile], { windowsHide: true, encoding: 'utf8' });
if (exp.status !== 0) throw Error('UI export failed');

const html = fs.readFileSync(htmlFile, 'utf8')
  .replaceAll('FILTER_OPTS_1X', '<option value="auto">Auto</option>')
  .replaceAll('FILTER_OPTS_NX', '<option value="">Follow1x</option><option value="auto">Auto</option>')
  .replaceAll('SHAPER_OPTS', '<option value="none">none</option>');
const script = fs.readFileSync(jsFile);
const png = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aN1kAAAAASUVORK5CYII=', 'base64');

const sleep = ms => new Promise(r => setTimeout(r, ms));
const freePort = () => new Promise(r => {
  const s = net.createServer();
  s.listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); });
});

const track1 = 'D:/Music/AlbumOne/01.TrackOne.flac';
const track2 = 'D:/Music/AlbumTwo/02.TrackTwo.dsf';
const track3 = 'rlcloud://acc1/03.CloudTrackThree.flac';

const lrcText = [
  '[00:05.00]始まりの朝',
  '[00:05.00]在新的清晨',
  '[00:12.00]笑顔になってゆく',
  '[00:12.00]也会逐渐绽放笑容',
  '[00:20.00]ずっと いつでも描けるよう',
  '[00:20.00]将之从心中裁剪保存下来'
].join('\n');

let curPos = 14.0;
let mockHasLlmKey = true;
const settings = {
  backend: 'null', device: 'null', volume: '-60', rate: 'src',
  quickstart: '0', gpuvendor: 'off', metaon: '1', metallm: '0',
  metasummary: '0', autoanl: '0', anlmaster: '0', roomcorrauto: '0', uilang: 'zh'
};

const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://127.0.0.1');
  let body = '';
  req.on('data', c => body += c);
  req.on('end', () => {
    res.setHeader('Cache-Control', 'no-store');
    const json = x => { res.setHeader('Content-Type', 'application/json'); res.end(JSON.stringify(x)); };
    if (u.pathname === '/') { res.setHeader('Content-Type', 'text/html; charset=utf-8'); res.end(html); return; }
    if (u.pathname === '/app.js') { res.setHeader('Content-Type', 'text/javascript; charset=utf-8'); res.end(script); return; }
    if (u.pathname === '/api/settings') {
      if (req.method === 'POST' && body) {
        const p = new URLSearchParams(body);
        p.forEach((v, k) => { settings[k] = v; });
      }
      json({ ok: true, kv: settings }); return;
    }
    if (u.pathname === '/api/workbench/state') {
      json({
        ok: true, settings, profile: 'bitperfect', style: 'custom', revision: 'fix-1',
        playing: true, paused: false, file: track1, position: curPos, duration: 240,
        queueIndex: 0, cueStart: -1, cueEnd: -1, peq: { bypass: true, preamp: 0, bands: [] }
      });
      return;
    }
    if (u.pathname === '/api/i18n') { json({ ok: true, lang: 'zh', map: {} }); return; }
    if (u.pathname === '/api/mock/has_llm_key') {
      mockHasLlmKey = u.searchParams.get('v') === '1';
      json({ ok: true, hasLlmKey: mockHasLlmKey }); return;
    }
    if (u.pathname === '/api/status') {
      json({
        ok: true, playing: true, paused: false, current: track1,
        dur: 240, pos: curPos, rate: 44100, outRate: 44100, outBits: 24, outMode: 'pcm',
        volDb: -60, startDb: -60, volumeWritable: true, wf: 0, pulls: 1, gpu: false, hasLlmKey: mockHasLlmKey, summaryEnabled: settings.metasummary === '1', seekWritable: true
      });
      return;
    }
    if (u.pathname === '/api/entity/summary') {
      json({
        ok: true,
        summaryKind: 'track',
        summaryCached: false,
        fields: {
          '曲目': 'Track One (Single Ver.)',
          '人物': '茶太（演唱）；忍（作曲/编曲）',
          '时代': '2010-11-24',
          '风格': 'J-Pop',
          '体裁': '游戏插入歌',
          '机构': 'TEAM Entertainment',
          '地域': '日本',
          '专辑': 'Works Best II (KDSD-00406)',
          '违禁额外键': 'ShouldNeverRender'
        },
        taxonomy: {
          track: 'Track One (Single Ver.)',
          person: '茶太（演唱）；忍（作曲/编曲）',
          era: '2010-11-24',
          style: 'J-Pop',
          genre: '游戏插入歌',
          instrument: '',
          organization: 'TEAM Entertainment',
          region: '日本',
          technique: '',
          album: 'Works Best II (KDSD-00406)'
        },
        citations: [{ id: 'M1', title: 'TEAM Entertainment', url: 'http://www.team-e.co.jp/kdsd-00406/#1' }]
      });
      return;
    }
    if (u.pathname === '/api/queue') {
      json({
        ok: true, index: 0, repeat: 1, mode: 1, shuffle: false, canUndo: false,
        items: [track1, track2, track3],
        cues: [[-1, -1], [-1, -1], [-1, -1]],
        metas: [
          { t: 'Track One', a: 'Chata', al: 'Works Best', d: 240, y: 2010 },
          { t: 'Track Two', a: 'Kawashima Ai', al: 'Umi', d: 210, y: 2008 },
          { t: 'Cloud Track Three', a: 'Sawada Natsu', al: 'Single', d: 195, y: 2015 }
        ]
      });
      return;
    }
    if (u.pathname === '/api/recent') {
      json({
        ok: true,
        items: [
          { path: track1, title: 'Track One', artist: 'Chata', album: 'Works Best II Complete Edition Very Long Album Name Test Wrap' },
          { path: track2, title: 'Track Two', artist: 'Kawashima Ai', album: 'Short' }
        ]
      });
      return;
    }
    if (u.pathname === '/api/fav/list') {
      json({
        ok: true,
        files: [
          { file: track1, title: 'Track One', artist: 'Chata', album: 'Works Best II' },
          { file: track2, title: 'Track Two', artist: 'Kawashima Ai', album: 'Umi' }
        ]
      });
      return;
    }
    if (u.pathname === '/api/sq/list') {
      json({ ok: true, queues: [{ name: 'MyHiFiList', count: 2 }] });
      return;
    }
    if (u.pathname === '/api/sq/info') {
      json({
        ok: true,
        items: [
          { file: track1, cs: -1, ce: -1 },
          { file: track2, cs: -1, ce: -1 }
        ]
      });
      return;
    }
    if (u.pathname === '/api/cover/lookup' || u.pathname === '/api/cover/observe') {
      const f = u.searchParams.get('file') || '';
      json({ ok: true, hasCover: true, coverUrl: '/api/cover?file=' + encodeURIComponent(f) });
      return;
    }
    if (u.pathname === '/api/cover') {
      res.setHeader('Content-Type', 'image/png');
      res.end(png);
      return;
    }
    if (u.pathname === '/api/meta') {
      const f = u.searchParams.get('file') || '';
      json({ ok: true, path: f, title: 'Track One', artist: 'Chata', album: 'Works Best II', hasCover: true, coverUrl: '/api/cover?file=' + encodeURIComponent(f) });
      return;
    }
    if (u.pathname === '/api/lyrics') {
      json({ ok: true, lrc: lrcText });
      return;
    }
    if (u.pathname === '/api/waveform') {
      json({ ok: true, state: 'ready', duration: 240, bins: [0.2, 0.5, 0.8, 0.4, 0.6, 0.3] });
      return;
    }
    if (u.pathname === '/api/seek') {
      json({ ok: true });
      return;
    }
    if (u.pathname === '/api/filters') { json({ ok: true, filters: [] }); return; }
    if (u.pathname === '/api/rates') { json({ ok: true, rates: [44100], sysRate: 44100 }); return; }
    if (u.pathname === '/api/providers') { json({ ok: true, items: [] }); return; }
    if (u.pathname === '/api/devices') { json({ ok: true, devices: [{ id: 'null', name: 'Null Output' }], asioDrivers: [] }); return; }
    if (u.pathname === '/api/lib/stats') { json({ ok: true, tracks: 3, albums: 2, scanning: false, roots: ['D:/Music'] }); return; }
    if (u.pathname === '/favicon.ico') { res.statusCode = 204; res.end(); return; }
    json({ ok: true, items: [], albums: [], tracks: [], roots: [], configured: false });
  });
});

let browser, ws, id = 0, pending = new Map(), exceptions = [], outside = [], closing = false;
const checks = [];
function check(ok, name, detail) {
  checks.push({ ok: !!ok, name, detail });
  console.log((ok ? 'PASS ' : 'FAIL ') + name + (ok ? '' : (' -> ' + JSON.stringify(detail))));
}
function send(method, params = {}) {
  return new Promise((res, rej) => {
    const i = ++id;
    pending.set(i, { res, rej });
    ws.send(JSON.stringify({ id: i, method, params }));
  });
}
async function ev(expr) {
  const j = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true });
  if (j.exceptionDetails) throw Error(JSON.stringify(j.exceptionDetails));
  return j.result.value;
}
async function until(expr, ms = 8000) {
  for (let n = 0; n < ms / 50; n++) {
    if (await ev('!!(' + expr + ')')) return true;
    await sleep(50);
  }
  return false;
}
async function clickEl(selector, right = false) {
  const pt = await ev(`(() => {
    const el = document.querySelector(${JSON.stringify(selector)});
    if (!el) return null;
    const r = el.getBoundingClientRect();
    return { x: r.left + r.width / 2, y: r.top + r.height / 2, w: r.width, h: r.height };
  })()`);
  if (!pt || pt.w <= 0 || pt.h <= 0) throw Error('Invisible element: ' + selector);
  const btn = right ? 'right' : 'left';
  await send('Input.dispatchMouseEvent', { type: 'mousePressed', x: pt.x, y: pt.y, button: btn, clickCount: 1 });
  await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: pt.x, y: pt.y, button: btn, clickCount: 1 });
}

(async () => {
  let base;
  try {
    await new Promise(r => server.listen(0, '127.0.0.1', r));
    base = 'http://127.0.0.1:' + server.address().port;
    const edge = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(fs.existsSync);
    if (!edge) throw Error('Edge unavailable');
    const dp = await freePort();
    browser = cp.spawn(edge, [
      '--headless=new', '--disable-gpu', '--disable-background-networking', '--no-first-run',
      '--user-data-dir=' + path.join(home, 'edge-profile'),
      '--remote-debugging-port=' + dp, '--window-size=1400,960', 'about:blank'
    ], { windowsHide: true, stdio: 'ignore' });
    let targets;
    for (let i = 0; i < 100; i++) {
      try {
        targets = await (await fetch('http://127.0.0.1:' + dp + '/json/list')).json();
        if (targets.some(t => t.type === 'page')) break;
      } catch {}
      await sleep(100);
    }
    ws = new WebSocket(targets.find(t => t.type === 'page').webSocketDebuggerUrl);
    await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });
    ws.onmessage = e => {
      const m = JSON.parse(e.data);
      if (m.id && pending.has(m.id)) {
        const p = pending.get(m.id);
        pending.delete(m.id);
        m.error ? p.rej(Error(JSON.stringify(m.error))) : p.res(m.result);
      } else if (m.method === 'Runtime.exceptionThrown') {
        exceptions.push(m.params.exceptionDetails);
      } else if (m.method === 'Fetch.requestPaused') {
        const p = m.params;
        if (closing) { send('Fetch.continueRequest', { requestId: p.requestId }).catch(() => {}); return; }
        if (p.request.url.startsWith(base + '/')) send('Fetch.continueRequest', { requestId: p.requestId }).catch(() => {});
        else { outside.push(p.request.url); send('Fetch.fulfillRequest', { requestId: p.requestId, responseCode: 403, body: '' }).catch(() => {}); }
      }
    };

    await send('Runtime.enable');
    await send('Page.enable');
    await send('Fetch.enable', { patterns: [{ urlPattern: '*', requestStage: 'Request' }] });
    await send('Page.addScriptToEvaluateOnNewDocument', { source: "localStorage.setItem('rta-quickstart-seen','1');" });

    await send('Page.navigate', { url: base + '/' });
    if (!await until("window.S && PLAYBACK_SETTINGS.ready && document.querySelector('.side .nav[data-v=queue]')")) {
      throw Error('App failed to initialize');
    }

    // 1. Queue covers
    await ev("document.querySelector('.side .nav[data-v=queue]').click()");
    const qOk = await until("S.view==='queue' && document.querySelectorAll('.qrow img.rl-library-art.ok').length===3");
    const qGeom = await ev("Array.from(document.querySelectorAll('.qrow img.rl-library-art')).map(im=>({ok:im.classList.contains('ok'),w:im.naturalWidth,rect:im.getBoundingClientRect().width}))");
    check(qOk && qGeom.every(g => g.ok && g.w > 0 && g.rect >= 24), 'queue rows render cover thumbnails with loaded pixels', qGeom);

    // 2. Recent Plays covers + uniform 46px height
    await ev("document.querySelector('.side .nav[data-v=recent]').click()");
    const rOk = await until("S.view==='recent' && document.querySelectorAll('.rrow img.rl-library-art.ok').length===2");
    const rHeights = await ev("Array.from(document.querySelectorAll('.rrow')).map(r=>Math.round(r.getBoundingClientRect().height))");
    check(rOk && rHeights.length === 2 && rHeights.every(h => h === 46), 'recent plays rows render covers with uniform 46px height', rHeights);

    // 3. Favorites covers
    await ev("document.querySelector('.side .nav[data-v=favs]').click()");
    const fOk = await until("S.view==='favs' && document.querySelectorAll('.favrow img.rl-library-art.ok').length===2");
    check(fOk, 'favorites rows render cover thumbnails with loaded pixels', fOk);

    // 4. Saved Queue covers
    await ev("renderSavedQueuePage('MyHiFiList')");
    const sOk = await until("S.view==='sq' && document.querySelectorAll('.sqtrow img.rl-library-art.ok').length===2");
    check(sOk, 'saved queue rows render cover thumbnails with loaded pixels', sOk);

    // 5. Now Playing: Listening default single-line lyrics, Pro mode waterfall, Modes + Progress Bar + Header Layout
    await ev('openNowPlaying()');
    if (!await until("D('npPage').classList.contains('on') && document.querySelectorAll('#npLyric .npline').length===3")) {
      throw Error('Now Playing lyrics failed to render');
    }

    // Check Listening mode is left of Pro mode, title has clearance below top-right controls, badge placement, fullscreen + desk lyric buttons
    const npLayout = await ev(`(() => {
      const lr = D('npModeListen').getBoundingClientRect();
      const pr = D('npModePro').getBoundingClientRect();
      const vm = D('npViewModes').getBoundingClientRect();
      const tr = D('npTitle').getBoundingClientRect();
      const fsr = D('npFullscreen').getBoundingClientRect();
      const dlr = D('npDeskLyric').getBoundingClientRect();
      const tl = D('npTitle').parentElement;
      return {
        listenLeftOfPro: lr.right <= pr.left + 1,
        titleGapOk: Math.round(tr.top - vm.bottom) >= 14,
        hasFullscreenBtn: !!D('bFullscreen') && !!D('npFullscreen') && fsr.width >= 20,
        hasDeskLyricBtn: !!D('bDeskLyric') && !!D('npDeskLyric') && dlr.width >= 20,
        titleLineClean: tl.classList.contains('nptitleline') && !tl.contains(D('npTrackSource')) && !tl.contains(D('npFavBtn')),
        srcInBadgesRow: D('npBadgesRow') && D('npBadgesRow').contains(D('npTrackSource')) && D('npBadgesRow').contains(D('npMeta')),
        favInControls: document.querySelector('.npctlrow').contains(D('npFavBtn')),
        noCircleKnob: !D('volKnob') && !D('npVolKnob') && !!D('volBtn') && !!D('npVolBtn')
      };
    })()`);
    check(npLayout.listenLeftOfPro && npLayout.titleGapOk && npLayout.hasFullscreenBtn && npLayout.hasDeskLyricBtn &&
      npLayout.titleLineClean && npLayout.srcInBadgesRow && npLayout.favInControls && npLayout.noCircleKnob,
      'Listening/Pro toggle order, title top clearance, fullscreen/desklyric buttons, badges, fav, and volume button are clean', npLayout);

    // Mode 2 (default 聆听模式): left large cover, right single-line lyrics, standalone stripe progress bar
    const listenGeom = await ev(`(() => {
      const cov = D('npCoverWrap').getBoundingClientRect();
      const lyr = D('npLyric').getBoundingClientRect();
      const sr = D('npSeek').getBoundingClientRect();
      const visRows = Array.from(document.querySelectorAll('#npLyric .npline')).filter(e => e.getClientRects().length > 0);
      return {
        isListenClass: D('npPage').classList.contains('np-listen'),
        wfHidden: D('npWaveform').hidden,
        seekHidden: D('npSeek').hidden,
        seekWidth: sr.width,
        covW: Math.round(cov.width),
        covRight: Math.round(cov.right),
        lyrLeft: Math.round(lyr.left),
        proPressed: D('npModePro').getAttribute('aria-pressed'),
        listenPressed: D('npModeListen').getAttribute('aria-pressed'),
        singleRows: visRows.length,
        lyMode: LYVIEW.mode,
        noOldButtons: !D('npProgWave') && !D('npProgBar') && !D('npLrcWaterfall') && !D('npLrcSingle')
      };
    })()`);
    check(listenGeom.isListenClass && listenGeom.wfHidden && !listenGeom.seekHidden && listenGeom.seekWidth > 200 &&
      listenGeom.covW >= 220 && listenGeom.covRight < listenGeom.lyrLeft && listenGeom.singleRows === 1 && listenGeom.lyMode === 'single' &&
      listenGeom.listenPressed === 'true' && listenGeom.proPressed === 'false' && listenGeom.noOldButtons,
      'Listening mode renders large left cover, single-line lyrics default, bar scrubber, and unified 2-mode pill', listenGeom);

    // Right-click lyric menu in Listening mode has display mode options + continuous size slider + ticked offset slider
    await clickEl('#npLyric', true);
    const lyrMenuCheck = await ev(`(() => {
      const m = document.querySelector('.ctxmenu');
      if (!m) return null;
      const items = Array.from(m.querySelectorAll('.ctxitem')).map(e => e.textContent.trim());
      const sz = D('lySizeSlider');
      const off = D('lyOffsetSlider');
      const ticks = Array.from(m.querySelectorAll('.ctx-ticks span')).map(e => e.textContent.trim());
      return {
        hasWaterfall: items.some(s => s.includes('瀑布滚动')),
        hasSingle: items.some(s => s.includes('单句歌词')),
        szType: sz && sz.type, szMin: sz && sz.min, szMax: sz && sz.max, szStep: sz && sz.step,
        offType: off && off.type, offMin: off && off.min, offMax: off && off.max,
        ticksCount: ticks.length
      };
    })()`);
    check(lyrMenuCheck && lyrMenuCheck.hasWaterfall && lyrMenuCheck.hasSingle &&
      lyrMenuCheck.szType === 'range' && lyrMenuCheck.szStep === '0.5' &&
      lyrMenuCheck.offType === 'range' && lyrMenuCheck.ticksCount >= 5,
      'Lyric context menu provides display modes, continuous size slider, and ticked offset slider', lyrMenuCheck);
    await ev('hideContextMenu()');

    // Switch to Mode 1 (专业模式): traditional vertical layout + waveform + waterfall + bilingual spacing
    await clickEl('#npModePro');
    const proState = await ev(`(() => {
      const rows = Array.from(document.querySelectorAll('#npLyric .npline')).filter(e => e.getClientRects().length > 0);
      return {
        isListenClass: D('npPage').classList.contains('np-listen'),
        rlMode,
        wfHidden: D('npWaveform').hidden,
        seekHidden: D('npSeek').hidden,
        proPressed: D('npModePro').getAttribute('aria-pressed'),
        topProPressed: document.querySelector('#rlViewModes [data-rl-mode=pro]').getAttribute('aria-pressed'),
        wfCount: rows.length
      };
    })()`);
    check(!proState.isListenClass && proState.rlMode === 'pro' && !proState.wfHidden && proState.seekHidden &&
      proState.proPressed === 'true' && proState.topProPressed === 'true' && proState.wfCount === 3,
      'Pro mode binds waveform progress bar + waterfall lyrics and syncs top mode switcher', proState);

    const gaps = await ev(`(() => {
      const rows = Array.from(document.querySelectorAll('#npLyric .npline'));
      const textBottom = el => {
        const r = document.createRange();
        r.setStart(el.firstChild, 0);
        r.setEnd(el.firstChild, el.firstChild.textContent.length);
        return r.getBoundingClientRect();
      };
      const m1 = textBottom(rows[0]);
      const tr1 = rows[0].querySelector('.ly-tr').getBoundingClientRect();
      const m2 = textBottom(rows[1]);
      return {
        intraGap: +(tr1.top - m1.bottom).toFixed(2),
        interGap: +(m2.top - tr1.bottom).toFixed(2),
        activeIdx: rows.findIndex(r => r.classList.contains('on'))
      };
    })()`);
    check(gaps.intraGap >= 0 && gaps.interGap > gaps.intraGap * 1.4,
      'bilingual translation is noticeably closer to its own line than to the next lyric line', gaps);

    // Clicking volume trigger pill opens floating vertical slider popover
    await clickEl('#npVolBtn');
    const popGeom = await ev("(()=>{const p=D('npVolPop'),s=D('npVolSlider');return {open:!p.hidden,expanded:D('npVolBtn').getAttribute('aria-expanded'),sr:s.getBoundingClientRect().height};})()");
    check(popGeom.open && popGeom.expanded === 'true' && popGeom.sr >= 100,
      'clicking merged volume button opens vertical volume slider popover', popGeom);
    await ev('rlCloseVolumePopovers()');

    // Switch back to Listening mode for persistence check later
    await clickEl('#npModeListen');
    const backListen = await ev("D('npPage').classList.contains('np-listen') && D('npWaveform').hidden && !D('npSeek').hidden");
    check(backListen, 'clicking Listening mode restores split cover+lyrics layout and bar progress', backListen);

    // 6. Floating track info rail & standalone npSource button removed; right drawer integrates Track Info & fills right edge without Lyric tab
    const noFloat = await ev("!document.querySelector('#npRail') && !!D('npCoverWrap') && D('npCoverWrap').contains(D('npSource'))");
    check(noFloat, 'floating track info rail and standalone 封面与歌词 button are removed and integrated into cover', noFloat);

    // Cover hover blur transition & overlay visibility
    const covPt = await ev("(() => { const r = D('npCoverWrap').getBoundingClientRect(); return { x: r.left + r.width/2, y: r.top + r.height/2 }; })()");
    const covBefore = await ev("({ ovOp: getComputedStyle(D('npCoverOv')).opacity, imgTr: getComputedStyle(D('npCover')).transition })");
    await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: covPt.x, y: covPt.y });
    await sleep(320);
    const covAfter = await ev("({ ovOp: getComputedStyle(D('npCoverOv')).opacity, imgFlt: getComputedStyle(D('npCover')).filter })");
    check(covBefore.ovOp === '0' && Number(covAfter.ovOp) > 0.8 && covAfter.imgFlt.includes('blur') && covBefore.imgTr.includes('filter'),
      'hovering cover smoothly blurs cover art and reveals overlay controls', { covBefore, covAfter });
    await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: 5, y: 5 });

    // Top-right drawer: full right height, tabs ONLY Queue & Track Info (Lyric tab hidden)
    await clickEl('#npQueueDrawer');
    const drawerState = await until("D('right').classList.contains('queue-visible')");
    await sleep(300);
    const drawerGeom = await ev(`(() => {
      const r = D('right').getBoundingClientRect();
      const lyrTab = D('right').querySelector('.rtab[data-t=l]');
      const visTabs = Array.from(D('right').querySelectorAll('.rtab')).filter(t => getComputedStyle(t).display !== 'none').map(t => t.dataset.t);
      return {
        open: D('right').classList.contains('queue-visible'),
        top: Math.round(r.top),
        bottomGap: Math.round(window.innerHeight - r.bottom),
        rightGap: Math.round(window.innerWidth - r.right),
        lyrHidden: getComputedStyle(lyrTab).display === 'none',
        visTabs
      };
    })()`);
    check(drawerState && drawerGeom.top === 0 && drawerGeom.bottomGap <= 1 && drawerGeom.rightGap <= 1 &&
      drawerGeom.lyrHidden && JSON.stringify(drawerGeom.visTabs) === '["q","i"]',
      'Now Playing right drawer fills full right side vertically and replaces duplicate Lyric tab with Track Info', drawerGeom);

    // Narrow viewport (<= 1240px, matching user screenshot 2): #app #npPage #right must STILL fill top:0..bottom:0!
    await send('Emulation.setDeviceMetricsOverride', { width: 1000, height: 680, deviceScaleFactor: 1, mobile: false });
    await sleep(100);
    const narrowDrawer = await ev(`(() => {
      const r = D('right').getBoundingClientRect();
      return { top: Math.round(r.top), bottomGap: Math.round(window.innerHeight - r.bottom), h: Math.round(r.height), innerH: window.innerHeight };
    })()`);
    check(narrowDrawer.top === 0 && narrowDrawer.bottomGap <= 1 && narrowDrawer.h === narrowDrawer.innerH,
      'Now Playing right drawer still fills full height even at <= 1240px viewport width', narrowDrawer);
    await send('Emulation.clearDeviceMetricsOverride', {});
    await sleep(80);

    await clickEl('#right .rtab[data-t=i]');
    const flatOffOk = await until("D('tiGrid') && D('tiGrid').querySelectorAll('.ti-card').length === 10 && D('npAiToggleBadge')");
    const flatOffCheck = await ev(`(() => {
      const card = document.querySelector('#tiGrid .ti-card');
      const cs = getComputedStyle(card);
      return {
        noTiNote: !document.querySelector('#trackinfobox .ti-note'),
        noHintSentence: !D('trackinfobox').textContent.includes('AI 增强未开启：'),
        bgTransparent: cs.backgroundColor === 'rgba(0, 0, 0, 0)' || cs.backgroundColor === 'transparent',
        noTopBoxBorder: parseFloat(cs.borderTopWidth) === 0 && parseFloat(cs.borderLeftWidth) === 0,
        badgeText: D('npAiToggleBadge').textContent.trim()
      };
    })()`);
    check(flatOffOk && flatOffCheck.noTiNote && flatOffCheck.noHintSentence && flatOffCheck.bgTransparent && flatOffCheck.noTopBoxBorder,
      'Track Info omits redundant AI off banner box and uses flat borderless list layout', flatOffCheck);

    // Click AI toggle badge when API key configured -> enables AI and loads 10 categories
    await clickEl('#npAiToggleBadge');
    const tenOk = await until("D('tiGrid') && D('tiGrid').textContent.includes('TEAM Entertainment')");
    const tenCheck = await ev(`(() => {
      const cards = Array.from(document.querySelectorAll('#tiGrid .ti-card'));
      return {
        labels: cards.map(c => c.querySelector('.ti-lb').textContent.trim()),
        keys: cards.map(c => c.dataset.taxKey),
        emptyCount: cards.filter(c => c.classList.contains('empty')).length,
        hasBannedExtra: D('trackinfobox').textContent.includes('ShouldNeverRender')
      };
    })()`);
    check(tenOk && !tenCheck.hasBannedExtra && tenCheck.emptyCount === 2 &&
      JSON.stringify(tenCheck.labels) === '["曲目","人物","时代","风格","体裁","乐器","机构","地域","技法","专辑"]',
      'clicking AI toggle badge enables AI and displays strictly the 10 categories with unfound slots left blank', tenCheck);

    // When API key is NOT configured, clicking badge jumps to Settings -> Metadata -> API key input
    await ev("fetch('/api/mock/has_llm_key?v=0').then(() => { META.hasLlmKey = false; META.llm = 0; META.summary = 0; renderTrackInfoTab(true); })");
    await until("D('npAiToggleBadge') && D('npAiToggleBadge').textContent.includes('去配置')");
    await clickEl('#npAiToggleBadge');
    const jumpOk = await until("!D('npPage').classList.contains('on') && S.view === 'settings' && D('sp_metaadv') && D('sp_metaadv').style.display !== 'none' && D('sp_llmkey')");
    check(jumpOk, 'clicking AI badge without API key closes Now Playing and jumps directly to API Key settings', jumpOk);

    // Verify Pro Mode persistence across reload (and back to Listen Mode)
    await ev("openNowPlaying(); rlSetMode('pro', true);");
    await send('Page.reload', {});
    await until("window.S && PLAYBACK_SETTINGS.ready && D('npPage')");
    await ev('openNowPlaying()');
    await until("D('npPage').classList.contains('on') && document.querySelectorAll('#npLyric .npline').length===3");
    const persisted = await ev("rlMode === 'pro' && !D('npPage').classList.contains('np-listen') && !D('npWaveform').hidden && D('npSeek').hidden && D('npModePro').getAttribute('aria-pressed')==='true'");
    check(persisted, 'Pro/Listening Now Playing mode persists across page reload', persisted);

    check(exceptions.length === 0, 'zero runtime JS exceptions', exceptions);
    check(outside.length === 0, 'zero external network requests', outside);
  } finally {
    closing = true;
    try { if (ws && ws.readyState === 1) { await send('Browser.close').catch(() => {}); await sleep(350); } } catch {}
    try { ws && ws.close(); } catch {}
    try { browser && browser.kill(); } catch {}
    try { server && server.close(); } catch {}
  }
  const failed = checks.filter(c => !c.ok);
  console.log(JSON.stringify({ total: checks.length, passed: checks.length - failed.length, failed: failed.length }));
  if (!failed.length) {
    try { fs.rmSync(home, { recursive: true, force: true, maxRetries: 10, retryDelay: 150 }); } catch {}
  }
  process.exitCode = failed.length ? 1 : 0;
})();
