// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const scriptPath = process.argv[2] || path.join(__dirname, '../src/net/ui_script.h');
const source = fs.readFileSync(scriptPath, 'utf8');
const cut = (start, end) => {
  const first = source.indexOf(start), last = source.indexOf(end, first);
  assert(first >= 0 && last > first, `Missing production script range: ${start} → ${end}`);
  return source.slice(first,last);
};

function desktop() {
  let now = 0, id = 0, observe;
  const timer = new Map(), styles = new Set();
  const timeouts = (fn, ms) => { timer.set(++id, {fn, due:now+ms}); return id; };
  const clear = key => timer.delete(key);
  const raf = fn => timeouts(fn, 16);
  const advance = ms => {
    const end = now+ms;
    while (true) {
      const next = [...timer.entries()].sort((a,b)=>a[1].due-b[1].due)[0];
      if (!next || next[1].due > end) break;
      timer.delete(next[0]); now=next[1].due; next[1].fn();
    }
    now=end;
  };
  let geometry = 0, decoded = 0;
  const image = {complete:false, getBoundingClientRect() {
    geometry++;
    return {width:45,height:45,bottom:70,top:25,right:70,left:25};
  }, decode() { decoded++; return new Promise(()=>{}); }};
  const list = {children:[{}], textContent:'Same title on old and new view', querySelectorAll() { return [image]; }};
  Object.defineProperty(list, 'firstElementChild', {get:()=>list.children[0]});
  const app = {classList:{add:(...names)=>names.forEach(x=>styles.add(x)),remove:(...names)=>names.forEach(x=>styles.delete(x)),contains:x=>styles.has(x)}};
  const context = vm.createContext({
    D: id => ({app, list})[id], S:{view:'albums'},
    window:{innerHeight:800,innerWidth:1200}, document:{querySelector:()=>null},
    performance:{now:()=>now}, setTimeout:timeouts, clearTimeout:clear,
    requestAnimationFrame:raf,cancelAnimationFrame:clear,
    MutationObserver:class { constructor(fn){this.fn=fn;} observe(){observe=this.fn;} disconnect(){observe=null;} },
  });
  vm.runInContext(cut('var RL_PAGE_TRANSITION=', 'function setView('), context);
  return {advance, begin:context.rlPageTransitionBegin, app, hidden:()=>styles.has('rlPageSwitching'),
    counters:()=>({geometry,decoded}), commit(text) {
      list.children=[{}]; list.textContent=text; if(observe) observe([{target:list, type:'childList'}]);
    }};
}

const cold = desktop();
cold.begin('albums');
cold.advance(5);
cold.commit('New library content');
cold.advance(70);
if (process.argv.includes('--baseline')) {
  assert.equal(cold.hidden(), true, 'frozen player still hides finished text for an undecoded cover');
  cold.advance(500);
  assert.equal(cold.hidden(), false);
  console.log(JSON.stringify({oldColdStillHiddenAtMs:75,oldColdShowsByMs:575,...cold.counters()}));
  process.exit();
}
assert.equal(cold.hidden(), false, 'first screen must render before its first cover decodes');
assert.deepEqual(cold.counters(), {geometry:0,decoded:0});
const unchangedText = desktop();
unchangedText.begin('artists');
unchangedText.begin('artists');
unchangedText.advance(5);
unchangedText.commit('Same title on old and new view');
unchangedText.advance(36);
assert.equal(unchangedText.hidden(), false, 'a new page may have the same text as the previous view');
console.log('Library transition exposes newly committed content without image decode, geometry scans, or identical-text delays');

function gridFixture(size, type) {
  let callback, disconnected = false, valid = true;
  const bound = [], batches = [];
  const holder = {closest:()=>null,innerHTML:''};
  const grid = {children:[],isConnected:true,insertAdjacentHTML(_before,markup){
    for (const match of markup.matchAll(/<article>(\d+)<\/article>/g))
      this.children.push({item:Number(match[1])});
  }};
  const button = {parentElement:{hidden:false}};
  const ctx = vm.createContext({
    D: id => ({list:holder,libraryGridCards:grid,libraryGridMore:button})[id],
    t:x=>x,esc:x=>x,IntersectionObserver:class {
      constructor(fn){callback=fn;} observe(el){assert.equal(el,button);} disconnect(){disconnected=true;}
    },
  });
  vm.runInContext(cut('var rlLibraryGridObserver', 'var albumListRequest'),ctx);
  ctx.rlRenderLibraryGrid(Array.from({length:size},(_,ix)=>ix), '', '', 'More',
    item=>'<article>'+item+'</article>',
    (node, item)=>{assert.equal(node.item,item);bound.push({type,item});},
    (nodes,first)=>batches.push([nodes.length,first]),()=>valid);
  assert.deepEqual(batches,[[48,true]],'initial presentation binds only one screenful');
  callback([{isIntersecting:false}]);
  assert.equal(bound.length,48);
  callback([{isIntersecting:true}]);
  assert.deepEqual(bound.at(-1),{type,item:95},'scroll appends and binds every new tile');
  button.onclick();
  assert.equal(bound.length,144,'keyboard-accessible continuation uses the same path');
  valid=false;
  callback([{isIntersecting:true}]);
  assert.equal(bound.length,144,'callbacks from departed/search-replaced view are ignored');
  ctx.rlStopLibraryGrid();
  assert.equal(disconnected,true);
}

gridFixture(4000,'album');
gridFixture(2000,'artist');
console.log('4,000 album and 2,000 artist results render in 48-card batches and keep new cards interactive');

const observers = [], timers = new Map(), requests = [];
let nextTimer = 0;
const runArtworkPump = () => {
  for (const [id,timer] of timers) {
    if (timer.delay !== 0) continue;
    timers.delete(id);
    timer.fn();
  }
};
const albumUrl = key => '/api/lib/cover?k=' + key;
const artwork = vm.createContext({
  S:{view:'albums',albums:Array.from({length:4},(_,i)=>({k:'album-'+i,cv:true,cvUrl:albumUrl('album-'+i)}))},
  D:id=>id==='list'?{closest:()=>null}:null,
  window:{addEventListener(){}}, URL, URLSearchParams, AbortController,
  location:{origin:'http://127.0.0.1:8899',href:'http://127.0.0.1:8899/'},
  setTimeout(fn,delay){const id=++nextTimer;timers.set(id,{fn,delay});return id;},
  clearTimeout:id=>timers.delete(id),
  fetch(url,options){
    requests.push({url,options});
    return new Promise((_,reject)=>options.signal.addEventListener('abort',()=>reject(new Error('cancelled')),{once:true}));
  },
  IntersectionObserver:class {
    constructor(fn){this.callback=fn;observers.push(this);}
    observe(){}
    unobserve(){}
    disconnect(){this.disconnected=true;}
  },
});
const artworkHeader = fs.readFileSync(path.join(path.dirname(scriptPath),'ui_library_artwork.h'),'utf8');
const artworkScript = artworkHeader.match(/R"RLART\(([\s\S]*?)\)RLART";/);
assert(artworkScript,'Production library artwork script missing');
vm.runInContext(artworkScript[1],artwork);
vm.runInContext(cut('function watchAlbumTileCovers(', 'function albumCardHtml('), artwork);
vm.runInContext(cut('function watchArtistTiles(', '/* ---------------- 艺术家'), artwork);
function fakeCover() {
  let ok = false;
  return {
    isConnected:true,naturalWidth:0,
    classList:{contains:name=>name==='ok'&&ok,toggle(name,value){assert.equal(name,'ok');ok=value;}},
    removeAttribute(name){assert.equal(name,'src');delete this.src;},
    complete(){this.naturalWidth=100;this.onload();},
  };
}
const covers = Array.from({length:4},fakeCover);
artwork.watchAlbumTileCovers(covers.map((img,i)=>({dataset:{i},querySelector:()=>img})),true);
const albumEntries=observers.at(-1);
albumEntries.callback(covers.map((target,index)=>({target,isIntersecting:index<3})),albumEntries);
runArtworkPump();
assert.deepEqual(covers.map(img=>img.src),[albumUrl('album-0'),albumUrl('album-1'),undefined,undefined]);
assert.equal(requests.length,0,'known covers do not need an observation request');
covers[0].complete();
runArtworkPump();
assert.equal(covers[2].src,albumUrl('album-2'),'a finished request releases its slot for the next near cover');
artwork.S.view='tracks';
artwork.rlArtStop();
albumEntries.callback([{target:covers[3],isIntersecting:true}],albumEntries);
runArtworkPump();
assert.equal(albumEntries.disconnected,true);
assert.equal(covers[3].src,undefined,'a departed album view starts no detached cover requests');
assert.equal(covers[1].src,undefined,'a departed album view cancels pending image loads');

artwork.S.view='artists';
const avatars = Array.from({length:4},fakeCover);
artwork.watchArtistTiles(avatars.map((img,i)=>({dataset:{a:'Artist '+i},querySelector:()=>img})),true);
const avatarEntries=observers.at(-1);
avatarEntries.callback(avatars.map((target,index)=>({target,isIntersecting:index<2})),avatarEntries);
runArtworkPump();
assert.equal(requests.length,1,'visible artists share a single observation request');
assert.equal(requests[0].url,'/api/artist/images/observe');
assert.equal(requests[0].options.body.get('names'),'Artist 0\nArtist 1','offscreen artists do not enter the image pump');
artwork.rlArtStop();
assert.equal(requests[0].options.signal.aborted,true,'departure aborts pending artist observations');
avatarEntries.callback([{target:avatars[3],isIntersecting:true}],avatarEntries);
runArtworkPump();
assert.equal(requests.length,1,'a stale avatar observer cannot dispatch');
console.log('Cover requests start near the viewport, respect the two-slot queue and stop on navigation');

// Exercise the production Track renderer on the first response of a 301-track
// library. Small libraries never enter the translated continuation branch.
const trackRows = {children:[],appendChild(node){this.children.push(node);node.detach();}};
const trackViewport = {scrollTop:0,clientHeight:300,scrollHeight:2000};
let trackMarkup = '';
const trackList = {
  set innerHTML(html){trackMarkup=html;trackRows.children=[];},
  get innerHTML(){return trackMarkup;},
  closest(selector){return selector === '.main' ? trackViewport : null;},
};
const trackNext = {};
const fixtureTracks = Array.from({length:301},(_,i)=>({path:'track-'+i,title:'Track '+i,artist:'Artist',album:'Album'}));
const pagination = {generation:1,query:'',next:300,busy:false};
let continuation;
const trackContext = vm.createContext({
  D:id=>({list:trackList,trackListRows:trackRows,trackLoadMore:trackNext})[id],
  S:{view:'tracks',currentTracks:fixtureTracks.slice(0,300),trackPagination:pagination},
  URLSearchParams,
  api(route){
    continuation=route;
    return Promise.resolve({ok:true,hasMore:false,tracks:fixtureTracks.slice(300)});
  },
  renderPanelError(view,retry,error){throw error;},
  t:x=>x,tf:x=>x,window:{addEventListener(){}},performance:{now:()=>0},head:()=>{},esc:x=>x,
  sourceBadgeHtml:()=>'',favIconHtml:()=>'',fmt:()=>'',fmtTag:()=>'',FAV_SET:new Set(),bindTrackRow:()=>{},
  document:{querySelector:selector=>selector==='.main'?trackViewport:null,createElement:()=>{
    const children = [];
    return {
      set innerHTML(html){
        children.push(...Array.from(html.matchAll(/data-i=(\d+)/g),match=>({index:Number(match[1]),querySelector:()=>null,detach:()=>children.shift()})));
      },
      get firstChild(){return children[0];},
    };
  }},
});
vm.runInContext(artworkScript[1],trackContext);
vm.runInContext(cut('var rlBrowsePage', '/* ---------------- 专辑视图'),trackContext);
vm.runInContext(cut('function renderTracksView(', '/* ---------------- 文件夹'),trackContext);
vm.runInContext(cut('function loadTrackPage(', 'function bindTrackRow'),trackContext);
trackContext.trackListRequest=1;
trackContext.renderTracksView(false);
assert.equal(trackRows.children.length,300,'the first 300 rows render when another page exists');
assert.match(trackNext.innerHTML,/向下滚动自动加载更多/);
assert.equal(typeof trackViewport.onscroll,'function');
trackViewport.onscroll();
assert.equal(continuation,undefined,'a distant continuation does not issue an HTTP request');
trackViewport.scrollTop=1450;
trackViewport.onscroll();
setImmediate(()=>{
  assert.match(continuation,/offset=300&limit=300$/);
  assert.equal(trackRows.children.length,301);
  assert.equal(trackNext.hidden,true,'the last page hides the continuation indicator');
  console.log('Tracks renders the first 300 rows and appends row 301 when scrolling reaches the continuation');
});
