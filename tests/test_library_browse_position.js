// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const source = fs.readFileSync(process.argv[2] || path.join(__dirname, '../src/net/ui_script.h'), 'utf8');
function section(first, last) {
  const start = source.indexOf(first);
  const end = source.indexOf(last, start);
  assert.ok(start >= 0 && end > start, `Missing production section ${first}`);
  return source.slice(start, end);
}
const script = [
  section('function head(title', '/* ---------------- 收藏（'),
  section('var albumOpenRequest', '/* ---------------- 261024-04 #7：专辑页'),
  section('var trackListRequest', '/* ---------------- 最近播放 ---------------- */'),
  section('function setView(v,', '/* ---------------- 控件 ---------------- */'),
  section('/* ---------------- 键盘快捷键 ---------------- */', '/* ---------------- 播放队列：'),
  section('/* ---------------- 正在播放整页 ---------------- */', '/* ---------------- 单曲页「资料」面板'),
].join('\n');

const wait = () => new Promise(resolve => setImmediate(resolve));
const noop = () => {};
const range = (count, make) => Array.from({length:count}, (_, i) => make(i));
const title = i => String(i).padStart(4, '0');
const library = range(1068, i => ({path:`track-${i % 900}.wav`,cs:i < 900 ? -1 : i,ce:i < 900 ? -1 : i + 1,
  title:`北海 ${title(1068 - i)}`,artist:'Artist',album:'Album',dur:i + 1}));
const album = i => ({k:`a${i}`,name:`北海 ${title(i)}`,artist:'Artist',tracks:library.slice(0,65),ok:true});
const folders = range(348, i => `目录 ${title(i)}`);
const dir = 'D:\\Fixture';
const child = `${dir}\\${folders[329]}`;
const grand = `${child}\\${folders[155]}`;

function fixture() {
  let requestedScroll = 0;
  let columns = 4;
  let database = library.slice();
  let albums = range(163, album);
  let directory = folders.slice();
  const requests = [];
  const held = [];
  const timers = new Map();
  const events = new Map();
  const voidElements = new Set(['img','input','path','br']);
  let timer = 0;

  function match(node, selector) {
    if (selector.startsWith('.')) return node.classList.contains(selector.slice(1));
    if (selector.startsWith('[')) {
      const [, name, value] = /^\[([\w-]+)(?:="([^"]+)")?\]$/.exec(selector) || [];
      return name && (value === undefined ? node.hasAttribute(name) : node.getAttribute(name) === value);
    }
    return node.tagName === selector.toUpperCase();
  }
  class Element {
    constructor(tag = 'div') {
      this.tagName = tag.toUpperCase();
      this.children = [];
      this.attrs = {};
      this.dataset = {};
      this.style = {};
      this.classList = {
        contains: value => (this.attrs.class || '').split(/\s+/).includes(value),
        add: value => { if (!this.classList.contains(value)) this.attrs.class = `${this.attrs.class || ''} ${value}`; },
        remove: value => { this.attrs.class = (this.attrs.class || '').split(/\s+/).filter(s => s !== value).join(' '); },
        toggle: (value, state = !this.classList.contains(value)) => {
          this.classList[state ? 'add' : 'remove'](value);
          return state;
        },
      };
    }
    get id() { return this.attrs.id; }
    get value() {
      if (this.tagName === 'SELECT' && this.selectedValue === undefined)
        return (this.children.find(option=>option.hasAttribute('selected')) || this.firstChild)?.value || '';
      return this.selectedValue ?? '';
    }
    set value(value) { this.selectedValue = value; }
    get isConnected() { return this === body || !!this.parentElement?.isConnected; }
    get firstChild() { return this.children[0]; }
    get firstElementChild() { return this.firstChild; }
    get childElementCount() { return this.children.length; }
    get scrollTop() { return Math.min(requestedScroll, Math.max(0, this.scrollHeight - this.clientHeight)); }
    set scrollTop(top) { requestedScroll = Math.max(0, Math.min(top, this.scrollHeight - this.clientHeight)); }
    get clientHeight() { return 520; }
    get scrollHeight() { const {rows, rowHeight, spacing, start} = layout(); return start + Math.ceil(rows.length / spacing) * rowHeight + 56; }
    setAttribute(name, value) {
      this.attrs[name] = value;
      if (name.startsWith('data-')) {
        const key = name.slice(5).replace(/-([a-z])/g, (_, letter) => letter.toUpperCase());
        this.dataset[key] = value;
      }
      if (name === 'value') this.value = value;
      if (name === 'disabled') this.disabled = true;
    }
    getAttribute(name) { return this.attrs[name]; }
    hasAttribute(name) { return Object.hasOwn(this.attrs,name) ||
      (name === 'data-browse-key' && Object.hasOwn(this.dataset,'browseKey')); }
    replaceChildren() { for (const child of this.children.slice()) child.remove(); }
    remove() {
      if (!this.parentElement) return;
      const siblings = this.parentElement.children;
      siblings.splice(siblings.indexOf(this), 1);
      this.parentElement = null;
    }
    appendChild(child) { child.remove(); this.children.push(child); child.parentElement = this; }
    querySelectorAll(selector) {
      return this.children.flatMap(child => [
        ...(match(child, selector) ? [child] : []), ...child.querySelectorAll(selector),
      ]);
    }
    querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
    closest(selector) { return match(this, selector) ? this : this.parentElement?.closest(selector) || null; }
    set innerHTML(html) { this.replaceChildren(); this.insertAdjacentHTML('beforeend', html); }
    insertAdjacentHTML(position, html) {
      assert.equal(position, 'beforeend');
      const stack = [this];
      for (const [, closing, tag, attrs] of html.matchAll(/<(\/?)([a-zA-Z][\w-]*)([^>]*)>/g)) {
        if (closing) {
          if (stack.at(-1).tagName === tag.toUpperCase() && stack.length > 1) stack.pop();
          continue;
        }
        const node = new Element(tag);
        for (const [, key, quoted, unquoted] of attrs.matchAll(/([\w-]+)(?:="([^"]*)"|=([^\s]+))?/g))
          node.setAttribute(key, quoted ?? unquoted ?? '');
        stack.at(-1).appendChild(node);
        if (!voidElements.has(tag) && !attrs.endsWith('/')) stack.push(node);
      }
      if (this === list) main.scrollTop = requestedScroll;
    }
    click() { return this.onclick?.({target:this,detail:1}); }
    focus() { document.activeElement = this; }
    getBoundingClientRect() {
      if (this === main) return {top:0,bottom:this.clientHeight};
      const {rows, rowHeight, spacing, start} = layout();
      const top = start + Math.floor(rows.indexOf(this) / spacing) * rowHeight - main.scrollTop;
      return {top,bottom:top + rowHeight};
    }
  }

  const body = new Element('body');
  const main = new Element();
  const list = new Element();
  main.attrs.class = 'main';
  list.attrs.id = 'list';
  body.appendChild(main);
  main.appendChild(list);
  for (const id of ['app','pth','cnt','tools','q','qClear','npPage','setpage','modal']) {
    const el = new Element(id === 'q' ? 'input' : 'div');
    el.attrs.id = id;
    body.appendChild(el);
  }
  for (const view of ['albums','tracks','files','recent']) {
    const nav = new Element();
    nav.attrs.class = 'nav';
    nav.dataset.v = view;
    body.appendChild(nav);
  }
  function layout() {
    const folderRows = list.querySelectorAll('[data-folder-row]');
    const tracks = list.querySelectorAll('.trow');
    if (folderRows.length) return {rows:folderRows,rowHeight:36,spacing:1,start:96};
    if (tracks.length) return {rows:tracks,rowHeight:32,spacing:1,start:72};
    return {rows:list.querySelectorAll('.card'),rowHeight:175,spacing:columns,start:18};
  }
  const D = id => body.querySelector(`[id="${id}"]`);
  const document = {
    querySelector: selector => body.querySelector(selector),
    querySelectorAll: selector => body.querySelectorAll(selector),
    createElement: tag => new Element(tag),
    addEventListener: (event, handler) => events.set(event, handler),
    activeElement:null,
  };

  function api(url) {
    requests.push(url);
    const {pathname, searchParams} = new URL(url, 'http://fixture.invalid');
    let payload;
    if (pathname === '/api/lib/stats') payload = {ok:true,roots:[dir]};
    else if (pathname === '/api/files') {
      const location = searchParams.get('dir').replace(/\\+$/, '');
      payload = {ok:true,dir:location,dirs:location === dir ? directory : location === child ? folders : [],
        files:location === grand ? ['fixture.wav'] : []};
    } else if (pathname === '/api/lib/albums') {
      if (searchParams.get('q') === '新专辑') payload = {ok:true,albums:[{...album(300),name:'新专辑'}]};
      else payload = {ok:true,albums};
    } else if (pathname === '/api/lib/album') payload = album(Number(searchParams.get('k').slice(1)));
    else if (pathname === '/api/lib/search') {
      const offset = Number(searchParams.get('offset'));
      const q = searchParams.get('q');
      const all = !q || q === '北海' || q === '挂起' ? database : q === '无结果' ? [] : [{...library[0],title:q}];
      payload = {ok:true,total:all.length,hasMore:offset + 300 < all.length,nextOffset:offset + 300,
        tracks:all.slice(offset, offset + 300)};
    } else throw Error(`Unexpected request ${url}`);
    const gate = held.find(item => item.match(url));
    if (gate) {
      held.splice(held.indexOf(gate), 1);
      return new Promise(resolve => { gate.release = () => resolve(payload); });
    }
    return Promise.resolve(payload);
  }
  const context = vm.createContext({
    S:{view:'albums',albums:[],roots:[dir]},D,document,URLSearchParams,performance,
    window:{addEventListener:noop},QUICK_START_PREF:{},CLEANUP_UI:{generation:0},rlMode:'listen',SEP:'\\',FAV_SET:new Set(),
    setTimeout(fn) { timers.set(++timer, fn); return timer; }, clearTimeout(id) { timers.delete(id); },
    api,apiGetRaw:api,cloudLibraryRead:async () => ({accounts:[]}),
    t:s=>s,tf:(s,args)=>s.replace(/\{(\d+)\}/g, (_,i)=>args[i]),esc:s=>String(s ?? ''),
    nam:p=>p.split(/[\\/]/).at(-1),base:p=>p.replace(/[/\\]+$/, ''),
    join:(base,name)=>`${base.replace(/[\\/]+$/, '')}\\${name}`,
    fmt:d=>String(d),fmtDurLong:d=>String(d),fmtTag:()=>'',sourceBadgeHtml:()=>'',favIconHtml:()=>'',
    loadRecent:() => { list.innerHTML = '<div>recent</div>'; },
    rlSetNavCurrent(e,on) { e.classList.toggle('on',on); },
    albPrefStop:noop,applyRTab:noop,rlArtStop:noop,rlArtStart:noop,rlArtWatch:noop,rlArtScope:null,watchAlbumArtwork:noop,
    bindLibraryDrag:noop,aiSummaryOn:()=>false,mediaPickerVisible:()=>false,
    stopCurrentCachedCover:noop,renderNp:noop,npAutoSummary:noop,applyRep:noop,syncVolUi:noop,pollCastState:noop,
    queueDrawerMove(toTrack) { columns = toTrack ? 5 : 4; if (toTrack) main.scrollTop = 0; },
    renderPanelError(_view,_retry,e) { throw e; },
  });
  vm.runInContext(script, context);

  return {
    S:context.S,D,main,list,requests,
    albums(next) { albums = next; }, tracks(next) { database = next; }, dirs(next) { directory = next; },
    columns(next) { columns = next; },
    hold(match) { const item = {match}; held.push(item); return item; },
    async nav(view) { body.querySelectorAll('.nav').find(e=>e.dataset.v === view).click(); await wait(); },
    async search(text) {
      const q = D('q'); q.value = text; q.oninput();
      [...timers.values()].forEach(run=>run()); timers.clear();
      await wait();
    },
    flushSearch() { [...timers.values()].forEach(run=>run()); timers.clear(); },
    async esc() { events.get('keydown')({key:'Escape',target:{}}); await wait(); },
    async mouse(button) { events.get('auxclick')({button,preventDefault:noop}); await wait(); },
    async nextTrackPage() { await context.loadTrackPage(context.S.trackPagination); },
    np() { context.openNowPlaying(); },
    position(selector,index,offset=7) {
      const element = list.querySelectorAll(selector)[index];
      assert.ok(element, `No item ${selector} at ${index}`);
      main.scrollTop += element.getBoundingClientRect().top + offset;
      assert.equal(element.getBoundingClientRect().top, -offset, 'fixture must make anchor partly visible');
    },
    offset(selector,i) { return list.querySelectorAll(selector)[i].getBoundingClientRect().top; },
  };
}

async function foldersRememberEachLocation() {
  const e = fixture();
  const row = '[data-folder-row]';
  await e.nav('files');
  e.list.querySelector(row).querySelector('[data-folder-open]').click();
  await wait();
  e.list.querySelector('[data-folder-next]').click();
  e.position(row,29);
  const origin = e.main.scrollTop;
  e.list.querySelectorAll(row)[29].querySelector('[data-folder-open]').click();
  await wait();
  assert.equal(e.D('fPath').value,child);
  assert.equal(e.main.scrollTop,0,'first child visit starts at top');
  e.position(row,155);
  const childScroll = e.main.scrollTop;
  e.list.querySelectorAll(row)[155].querySelector('[data-folder-open]').click();
  await wait();
  assert.equal(e.D('fPath').value,grand);
  e.D('folderUp').click();
  await wait();
  assert.equal(e.main.scrollTop,childScroll,'up returns to the previous directory row');
  await e.esc();
  assert.deepEqual([e.D('fPath').value.replace(/\\+$/, ''),e.main.scrollTop,e.offset(row,29)], [dir,origin,-7],
    'up returns to page two and its previously visible entry');
  await e.mouse(3);
  assert.deepEqual([e.D('fPath').value.replace(/\\+$/, ''),e.main.scrollTop], [child,childScroll]);
  await e.nav('recent');
  await e.nav('files');
  assert.deepEqual([e.D('fPath').value.replace(/\\+$/, ''),e.main.scrollTop], [child,childScroll], 'sidebar returns to the last folder');
  e.dirs([...folders.slice(0,310),'new directory',...folders.slice(310)]);
  await e.mouse(4);
  assert.deepEqual([e.D('fPath').value.replace(/\\+$/, ''),e.offset(row,30)], [dir,-7], 'forward anchors by item after an insertion');
}

async function albumsRememberFilterAndLazyCards() {
  const e = fixture();
  await e.nav('albums');
  await e.search('北海');
  e.D('libraryGridMore').click();
  e.D('libraryGridMore').click();
  e.position('.card',76);
  e.list.querySelectorAll('.card')[76].click();
  await wait();
  assert.equal(e.main.scrollTop,0,'new album detail begins at the top');
  const detail = e.D('bBackAlbums');
  assert.ok(detail);
  detail.click();
  await wait();
  assert.ok(e.requests.at(-1).includes(encodeURIComponent('北海')),'back queries the original album filter');
  assert.deepEqual([e.D('q').value,e.offset('.card',76)], ['北海',-7]);
  e.list.querySelectorAll('.card')[76].click();
  await wait();
  e.columns(3);
  e.albums([album(400),...range(163,album)]);
  await e.esc();
  assert.equal(e.offset('.card',77),-7,'Escape restores the same album after reflow and reordering');
  await e.search('新专辑');
  assert.deepEqual([e.main.scrollTop,e.list.querySelectorAll('.card').length], [0,1]);
}

async function tracksRememberDeepSearchAndIgnoreStalePages() {
  const e = fixture();
  await e.nav('tracks');
  await e.search('北海');
  await e.nextTrackPage();
  await e.nextTrackPage();
  await e.nextTrackPage();
  e.position('.trow',835);
  await e.nav('albums');
  await e.nav('tracks');
  assert.ok(e.list.querySelectorAll('.trow').length >= 836,'sidebar restores the previously loaded range');
  assert.deepEqual([e.D('q').value,e.offset('.trow',835)], ['北海',-7],'returns past the first 800 tracks');
  e.D('trackSort').value = 'title';
  e.D('trackSort').onchange();
  assert.equal(e.main.scrollTop,0,'explicit sorting starts at the top');
  e.position('.trow',120);
  const trackLabel = e.list.querySelectorAll('.trow')[120].querySelector('.album-song-label');
  assert.ok(trackLabel, 'track anchor is rendered');
  e.np();
  await e.esc();
  assert.equal(e.offset('.trow',120),-7,'closing the single-track overlay restores the viewport');
  await e.nav('albums');
  const laterPage = e.hold(url => url.includes('offset=300'));
  await e.nav('tracks');
  assert.equal(typeof laterPage.release,'function','restore requests at least the second backend page');
  assert.equal(e.main.scrollTop,0,'pending pagination does not apply the old offset');
  laterPage.release();
  await wait();
  const offsets = e.requests.filter(url=>url.startsWith('/api/lib/search?')).slice(-4).map(url=>
    Number(new URL(url,'http://fixture.invalid').searchParams.get('offset')));
  assert.deepEqual(offsets,[0,300,600,900]);
  assert.deepEqual([e.D('q').value,e.D('trackSort').value,e.offset('.trow',120)], ['北海','title',-7]);
  assert.match(e.S.currentTracks[947].path,/track-47\.wav/,'restored order includes distinct CUE entries beyond page three');

  await e.nav('files');
  const stale = e.hold(url => url.includes('offset=300'));
  await e.nav('tracks');
  await e.search('新筛选');
  stale.release();
  await wait();
  assert.deepEqual([e.D('q').value,e.main.scrollTop,e.S.currentTracks.length], ['新筛选',0,1],
    'a delayed previous page cannot repopulate a new search');
  const abandoned = e.hold(url=>url.includes(encodeURIComponent('挂起')));
  await e.search('挂起');
  await e.nav('recent');
  abandoned.release();
  await wait();
  assert.equal(e.S.view,'recent','a delayed result cannot reopen an abandoned view');
  assert.equal(e.D('trackListRows'),null);
}

async function trackSearchClearKeepsTheAlbumFilter() {
  const e = fixture();
  await e.nav('albums');
  await e.search('北海');
  e.D('libraryGridMore').click();
  e.position('.card',60);
  await e.nav('files');
  assert.equal(e.D('q').value,'','folders do not show the previous album filter');
  await e.nav('albums');
  assert.deepEqual([e.D('q').value,e.offset('.card',60)], ['北海',-7], 'returning from folders restores the album filter');
  await e.nav('tracks');

  const pending = e.hold(url=>url.includes(encodeURIComponent('挂起')));
  await e.search('挂起');
  e.D('qClear').click();
  await wait();
  pending.release();
  await wait();
  assert.deepEqual([e.S.view,e.S.tracksQuery,e.D('q').value,e.main.scrollTop,e.S.currentTracks.length],
    ['tracks','','',0,300], 'clear stays on tracks and ignores an earlier in-flight search');

  const q = e.D('q');
  q.value = '尚未提交'; q.oninput();
  q.value = ''; q.oninput();
  assert.match(e.requests.at(-1), /q=&offset=0/, 'deleting the final character clears immediately');
  e.flushSearch();
  await wait();
  assert.ok(!e.requests.some(url=>url.includes(encodeURIComponent('尚未提交'))), 'pending debounce gets cancelled');

  await e.search('北海');
  q.onkeydown({key:'Escape'});
  await wait();
  assert.deepEqual([e.S.view,e.S.tracksQuery], ['tracks',''], 'Escape clears the track filter in place');
  await e.search('无结果');
  e.D('bSearchClear').click();
  await wait();
  assert.deepEqual([e.S.view,e.S.tracksQuery], ['tracks',''], 'empty-results action clears the track filter in place');

  await e.nav('albums');
  assert.deepEqual([e.D('q').value,e.offset('.card',60)], ['北海',-7], 'clearing tracks preserves the album filter and anchor');
  await e.nav('tracks');
  assert.deepEqual([e.D('q').value,e.main.scrollTop], ['',0], 'the sidebar keeps the cleared track query');
}

(async () => {
  const scenarios = [foldersRememberEachLocation, albumsRememberFilterAndLazyCards,
    tracksRememberDeepSearchAndIgnoreStalePages, trackSearchClearKeepsTheAlbumFilter];
  let failed = 0;
  for (const scenario of scenarios) {
    try { await scenario(); console.log(`PASS ${scenario.name}`); }
    catch (error) { ++failed; console.error(error); }
  }
  process.exitCode = failed ? 1 : 0;
})();
