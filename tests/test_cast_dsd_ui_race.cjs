'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const [file, expected] = process.argv.slice(2);
assert.ok(file && ['old', 'fixed'].includes(expected), 'usage: node cast_dsd_ui_race.cjs <rtaweb.exe-or-source> <old|fixed>');
const bundle = fs.readFileSync(file).toString('utf8');
const snip = (start, end) => {
  const a = bundle.indexOf(start);
  const b = bundle.indexOf(end, a);
  assert.ok(a >= 0 && b > a, [start, end].join(' through '));
  return bundle.slice(a, b);
};
const blocks = [
  bundle.includes('var upnpDsdModeSave = null;')
    ? snip('var upnpDsdModeSave = null;', 'function apiAct(')
    : snip('function api(u, body, opts)', 'function apiAct('),
  snip('var settingsSaveQueue=Promise.resolve();', 'function saveSettings(immediate)'),
  snip('function playPath(', 'function addPath('),
  snip('function skipTrack(', "D('bNext').onclick"),
  snip("if(D('sp_upnp_dsd_pcm'))D('sp_upnp_dsd_pcm').onchange", "  [['sp_upnp_upsample','upnpUpsample']"),
].join('\n');

async function test(action, succeeds) {
  const calls = [];
  const elem = {value: '1'};
  const ADV = {upnpDsdToPcm: 0};
  let release, saved = '0';
  const env = {
    ADV, D: () => elem, t: x => x, tf: x => x, toast() {}, backendHint() {},
    loadSettings() { ADV.upnpDsdToPcm = Number(saved); return Promise.resolve({ok:true}); },
    ensurePlaybackSettings: () => true, cueQuery: () => '', params: () => '',
    loadQ() {}, S: {playing: true}, URLSearchParams, setTimeout,
    confirmedVolumeForSave: () => null,
    rlSettingsFence: {mark() {}, reconcile() { return {group:false, removed:[]}; }, hasParameters() { return false; }},
    apiRaw(url, body) {
      if (url === '/api/settings') {
        calls.push({url, body});
        return new Promise(resolve => {
          release = () => {
            if (succeeds) saved = new URLSearchParams(body).get('upnpDsdToPcm');
            resolve({ok:succeeds});
          };
        });
      }
      calls.push({url, saved});
      return Promise.resolve({ok:true});
    },
  };
  const ctx = vm.createContext(env);
  vm.runInContext(blocks + "\nfunction saveSettings(){return persistSettings('upnpDsdToPcm='+ADV.upnpDsdToPcm);}", ctx);
  elem.onchange();
  vm.runInContext(action === 'play' ? "playPath('silent.dsf')" : 'skipTrack(1)', ctx);
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(typeof release, 'function', 'real mode handler must attempt a save');
  const actions = () => calls.filter(row => row.url !== '/api/settings');
  if (expected === 'old') {
    assert.deepEqual(actions().map(row => row.saved), ['0'], 'confirm action already used stale setting');
  } else {
    assert.deepEqual(actions(), [], 'no action may reach backend while mode write is blocked');
  }
  release();
  await new Promise(resolve => setImmediate(resolve));
  if (expected === 'fixed') {
    assert.deepEqual(actions().map(row => row.saved), succeeds ? ['1'] : []);
    assert.equal(ADV.upnpDsdToPcm, succeeds ? 1 : 0);
  }
  return {action, saveSucceeds:succeeds, calls};
}

(async () => {
  console.log(JSON.stringify(await Promise.all([
    test('play', true), test('skip', true), test('play', false), test('skip', false),
  ]), null, 2));
})().catch(error => { console.error(error); process.exitCode = 1; });

