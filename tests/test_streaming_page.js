// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const root = path.resolve(__dirname, '..');
const source = fs.readFileSync(path.join(root, 'src/net/ui_script.h'), 'utf8').replaceAll('\r\n', '\n');
const page = fs.readFileSync(path.join(root, 'src/net/ui_page.h'), 'utf8');
function slice(start, end) {
  const begin = source.indexOf(start);
  const finish = source.indexOf(end, begin);
  assert.ok(begin >= 0 && finish > begin, start);
  return source.slice(begin, finish);
}
const library = slice('/* ---------------- 流媒体 ---------------- */', '/* QUICK_START_LOGIC_BEGIN */');
const nav = slice("Array.prototype.forEach.call(document.querySelectorAll('.nav'), function (e) {\n  if (e.dataset.d)", '/* ---------------- 搜索（全局）');
const settle = () => new Promise(setImmediate);

function fixture(mode, initial = []) {
  const state = {view: 'albums'};
  const requests = [];
  const phones = [];
  const albums = [];
  const buttons = {};
  const list = {innerHTML: ''};
  const ids = new Map();
  const servers = structuredClone(initial);
  let active = servers[0]?.id || '';
  let failList = false;
  const node = id => {
    if (!ids.has(id)) ids.set(id, {
      style: {}, innerHTML: '', focus() {}, addEventListener() {},
      querySelectorAll(selector) { return selector === '.streamingItem' ? albums : phones; },
    });
    return ids.get(id);
  };
  for (const v of ['remote', 'cloud']) buttons[v] = {dataset: {v}};
  function D(id) {
    if (id === 'list') return list;
    if (new RegExp('id=' + id + '(?:[ >])').test(list.innerHTML) ||
        [...ids.values()].some(el => el.innerHTML.includes('id=' + id + '>'))) return node(id);
    return null;
  }
  function api(url, body, method = 'POST') {
    const form = Object.fromEntries(new URLSearchParams(body));
    requests.push([url, form]);
    if (url === '/api/src/config') {
      assert.equal(method, body === undefined ? 'GET' : 'POST');
      if (form.action === 'add') {
        const {pass, action, ...info} = form;
        servers.push({...info, id: '2', hasPass: !!pass});
        active ||= '2';
      } else if (form.action === 'update') {
        const previous = servers.find(server => server.id === form.id);
        const {pass, action, ...info} = form;
        Object.assign(previous, info);
        previous.hasPass ||= !!pass;
      } else if (form.action === 'active') {
        active = form.id;
      } else if (form.action === 'remove') {
        servers.splice(servers.findIndex(server => server.id === form.id), 1);
        active = servers[0]?.id || '';
      } else if (failList) {
        return Promise.reject(new Error('fixture unavailable'));
      }
      return Promise.resolve({ok: true, servers: servers.map(s => ({...s, active: s.id === active})), active});
    }
    if (url.startsWith('/api/src/browse')) {
      assert.equal(method, 'GET');
      const id = new URL('http://localhost' + url).searchParams.get('id');
      const items = id === 'child@opaque' ? [{id:'song', t:'Silent fixture', dir:false}] :
        [{id:'child@opaque', t:'Fixture album', dir:true}];
      albums.length = 0;
      for (let i = 0; i < items.length; i++) albums.push({dataset:{r:String(i)}});
      return Promise.resolve({items});
    }
    if (url === '/api/src/ping') {
      assert.equal(method,'POST');
      assert.ok(form.id || form.base);
      return Promise.resolve({ok:true});
    }
    throw new Error('Unexpected API ' + url);
  }
  const context = vm.createContext({
    D, S: state, URLSearchParams, api, apiGetRaw: url => api(url, undefined, 'GET'), rlMode: mode,
    setView(v) { state.view = v; },
    rlSetMode() { throw new Error('Streaming navigation must preserve the current mode'); },
    cloudLibraryHome() { list.innerHTML = '<div id=cloudFixture></div>'; },
    document: {querySelectorAll() { return Object.values(buttons); }},
    scanCastDevices() {}, pollCastState() {}, initCastControls() {},
    head() {}, tip: () => '', sgroup: (_title, _tip, html) => html, toast() {}, confirm: () => true,
    esc: val => String(val).replaceAll('<', '&lt;'), t: val => val,
    tf: (fmt, args) => fmt.replace(/\{(\d+)\}/g, (_, i) => args[i]),
    playRemote() { throw new Error('This test never plays media'); },
  });
  vm.runInContext(library + nav, context);
  return {ctx:context, node, requests, servers, list, albums, buttons, failConfig(){ failList = true; }};
}

async function check(mode) {
  const f = fixture(mode, [{id:'1', name:'Saved album server', kind:'subsonic',
    base:'http://127.0.0.1:4453', user:'fixture', hasPass:true}]);
  f.buttons.remote.onclick();
  await settle();
  assert.equal(f.ctx.S.view, 'remote');
  assert.match(f.list.innerHTML, /添加服务/);
  assert.match(f.node('sp_src_list').innerHTML, /Saved album server/);
  assert.match(f.node('streamingBrowse').innerHTML, /Fixture album/);
  assert.equal(f.ctx.rlMode, mode);

  f.albums[0].onclick();
  await settle();
  assert.match(f.node('streamingBrowse').innerHTML, /Silent fixture/);
  f.node('streamingBack').onclick();
  await settle();
  assert.match(f.node('streamingBrowse').innerHTML, /Fixture album/);

  f.node('sp_src_add').onclick();
  f.node('sp_src_kind').value = 'emby';
  f.node('sp_src_name').value = 'Second fixture server';
  f.node('sp_src_base').value = 'http://127.0.0.1:8896';
  f.node('sp_src_user').value = 'fixture & user';
  f.node('sp_src_pass').value = 'fixture secret';
  await f.node('sp_src_testform').onclick();
  assert.deepEqual(f.requests.at(-1), ['/api/src/ping', {kind:'emby',name:'Second fixture server',
    base:'http://127.0.0.1:8896',user:'fixture & user',pass:'fixture secret'}]);
  await f.node('sp_src_save').onclick();
  await settle();
  assert.equal(f.servers.length, 2);
  assert.equal(f.node('sp_src_pass').value, '');
  assert.match(f.node('sp_src_list').innerHTML, /Second fixture server/);

  vm.runInContext("srcShowForm(true, SRC.servers[0]);", f.ctx);
  assert.equal(f.node('sp_src_pass').value, '');
  await f.node('sp_src_testform').onclick();
  assert.deepEqual(f.requests.at(-1), ['/api/src/ping', {id:'1'}]);
  f.node('sp_src_name').value = 'Updated fixture';
  await f.node('sp_src_save').onclick();
  await settle();
  assert.equal(f.servers[0].name, 'Updated fixture');
  assert.equal(f.servers[0].hasPass, true);
  assert.equal(f.requests.filter(row => row[1].action === 'update').length, 1);
  assert.ok(f.requests.every(([url]) => /^\/api\/src\//.test(url)));

  const before = f.requests.length;
  f.buttons.cloud.onclick();
  assert.equal(f.ctx.S.view, 'cloud');
  assert.match(f.list.innerHTML, /cloudFixture/);
  assert.equal(f.requests.length, before);
  await f.ctx.openSettingsTab('stream');
  assert.equal(f.ctx.S.view,'remote');
  assert.equal(f.ctx.rlMode,mode);
  f.failConfig();
  await f.ctx.openStreaming();
  assert.match(f.node('sp_src_list').innerHTML,/streamingConfigRetry/);
}

(async () => {
  assert.match(page, /class=nav data-v=remote/);
  assert.doesNotMatch(source, /class=(?:spane|stab) data-g=stream/);
  assert.match(source, /D\('sp_save'\).onclick = applySettings/);
  assert.match(source, /else if \(v === 'cloud'\) cloudLibraryHome\(\)/);
  await check('listen');
  await check('pro');
  console.log('Streaming sidebar add/edit/test/browse, settings compatibility and cloud isolation passed in both modes');
})().catch(error => { console.error(error); process.exitCode = 1; });
