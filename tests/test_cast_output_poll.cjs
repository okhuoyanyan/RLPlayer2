'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const [file, expected = 'fixed'] = process.argv.slice(2);
assert.ok(file && ['old', 'fixed'].includes(expected), 'usage: node test_cast_output_poll.cjs <rtaweb.exe-or-source> [old|fixed]');
const bundle = fs.readFileSync(file).toString('utf8');
function between(start, end) {
  const a = bundle.indexOf(start);
  const b = bundle.indexOf(end, a);
  assert.ok(a >= 0 && b > a, [start, end].join(' through '));
  return bundle.slice(a, b);
}
const script = [
  between('function updateCastStateUi(', 'function castDevLabel'),
  between(bundle.includes('function wantCastPoll()') ? 'function wantCastPoll()' : 'function pollCastState(', 'function openModal('),
  between("Array.prototype.forEach.call(document.querySelectorAll('#setpage .stab'), function (b) {", "if (D('sp_uilang'))"),
].join('\n');

function node(g, on = false) {
  return {dataset:{g}, classList:{
    contains: key => key === 'on' && on,
    toggle(key, value) { assert.equal(key, 'on'); on = value; },
  }};
}
const outTab = node('out');
const inTab = node('in',true);
const outPane = node('out');
const inPane = node('in',true);
const setpage = node('',true);
const format = {hidden:true,textContent:''};
const state = {ok:true,running:false,serveFormat:''};
const outputLabel = '兼容 PCM WAV 192000Hz/24bit/2ch（audio/wav）';
let n = 0, count = 0;
const timers = new Map();
const env = {
  S:{view:'settings'}, ADV:{backend:'upnp'}, CAST:{}, _castPollTimer:null, _castPolling:false,
  D(id) { return {setpage, sp_upnp_format:format, sp_backend:{value:'upnp'}}[id] || null; },
  document:{
    querySelector(selector) { return selector.includes('.spane[data-g=out]') ? outPane : null; },
    querySelectorAll(selector) {
      if (selector.endsWith('.stab')) return [inTab,outTab];
      if (selector.endsWith('.spane')) return [inPane,outPane];
      throw new Error(selector);
    },
  },
  refreshCleanupStatus() {}, loadInputDevices() {}, pollInputState() {}, applyBackendState() {}, scanCastDevices() {},
  observeCleanupReport() {},
  applyCastUi(st) { env.CAST.state = st; vm.runInContext('updateCastStateUi(CAST.state)', ctx); },
  api(url) { assert.equal(url, '/api/cast/state'); count++; return Promise.resolve({...state}); },
  setTimeout(fn) { timers.set(++n,fn); return n; },
  clearTimeout(id) { timers.delete(id); },
};
const ctx = vm.createContext(env);
vm.runInContext(script, ctx);
const flush = () => new Promise(resolve => setImmediate(resolve));
async function tick() {
  assert.equal(timers.size, 1, 'exactly one scheduled refresh');
  const [id, callback] = timers.entries().next().value;
  timers.delete(id);
  callback();
  await flush();
}

(async () => {
  vm.runInContext('pollCastState()', ctx); // Render begins on the input tab.
  await flush();
  assert.equal(count,1);
  assert.equal(timers.size,0);
  outTab.onclick();
  await flush();

  if (expected === 'old') {
    assert.equal(count,1,'output activation did not start polling on the old build');
    state.running = true;
    state.serveFormat = outputLabel;
    assert.equal(timers.size,0,'output remains stale while external playback starts');
    assert.equal(format.hidden,true);
    vm.runInContext('pollCastState()',ctx); // Explicit refresh demonstrates the second regression.
    await flush();
    assert.equal(format.textContent,outputLabel);
    assert.equal(timers.size,1);
    vm.runInContext('pollCastState(true)',ctx);
    await flush();
    assert.equal(timers.size,0,'one-shot discarded active polling on the old build');
  } else {
    assert.equal(count,2,'output activation starts polling');
    state.running = true;
    state.serveFormat = outputLabel;
    await tick();
    assert.equal(format.hidden,false);
    assert.equal(format.textContent,outputLabel);
    const previous = count;
    vm.runInContext('pollCastState(true); pollCastState();',ctx);
    await flush();
    assert.equal(count,previous+1,'concurrent refreshes share one in-flight request');
    assert.equal(timers.size,1,'a one-shot cannot kill the visible output loop');
    inTab.onclick();
    await tick();
    assert.equal(timers.size,1,'active cast remains tracked outside output');
    state.running = false;
    await tick();
    assert.equal(timers.size,0,'hidden idle UI has no timer');
  }
  console.log(JSON.stringify({expected, requests:count, pendingTimers:timers.size, seenFormat:format.textContent}));
})().catch(error => { console.error(error); process.exitCode = 1; });
