#pragma once

namespace rta::net {
inline const char* rta_ui_library_artwork_js() { return R"RLART(
/* Library artwork is requested only while its card or row is near the viewport.
   Observe readiness before requesting image bytes. A definite miss leaves the
   placeholder in place and does not start a loop of cache-busting image GETs. */
var rlArtScope = null;
var rlArtCache = new Map();
var rlArtRoutes = {
  album: { observe:'/api/lib/cover/observe', image:'/api/lib/cover', field:'k' },
  artist:{ observe:'/api/artist/images/observe', image:'/api/artist/image', field:'name', batch:'names' },
  track: { observe:'/api/cover/observe', image:'/api/cover', field:'file' }
};

function rlArtUrl(record, value) {
  if (!value || typeof value !== 'string') return '';
  var url;
  try { url = new URL(value, location.href); } catch (_) { return ''; }
  var route = rlArtRoutes[record.kind];
  if (url.origin !== location.origin || url.pathname !== route.image ||
      url.searchParams.get(route.field) !== record.key) return '';
  var cue = url.searchParams.get('cue');
  if (record.kind === 'track' && (record.cue === null ? cue !== null : cue === null || Number(cue) !== record.cue)) return '';
  return url.pathname + url.search;
}
function rlArtRemember(record, milliseconds) {
  rlArtCache.delete(record.id);
  rlArtCache.set(record.id, { url:record.url, expires:Date.now()+milliseconds });
  if (rlArtCache.size > 512) rlArtCache.delete(rlArtCache.keys().next().value);
}
function rlArtForget(kind, key, cue) {
  rlArtCache.delete(JSON.stringify([kind,key,typeof cue === 'number' && cue >= 0 ? cue : null]));
}
function rlArtStop() {
  var scope = rlArtScope;
  if (!scope) return;
  rlArtScope = null;
  if (scope.observer) scope.observer.disconnect();
  clearTimeout(scope.timer);
  scope.fetches.forEach(function(controller){ controller.abort(); });
  scope.images.forEach(function(cancel){ cancel(); });
}
function rlArtStart(view) {
  rlArtStop();
  var scope = rlArtScope = {
    view:view, records:new Map(), fetches:new Set(), images:new Map(), timer:0,
    deadline:0, progress:null, progressKey:''
  };
  if (typeof IntersectionObserver === 'function') {
    scope.observer = new IntersectionObserver(function(entries) {
      entries.forEach(function(entry){ entry.target.rlArtVisible = entry.isIntersecting; });
      rlArtPumpSoon(scope, 0);
    }, {root:D('list').closest('.main'),rootMargin:'96px 0px'});
  }
  return scope;
}
function rlArtCurrent(scope) {
  return scope === rlArtScope && S.view === scope.view;
}
function rlArtWatch(scope, kind, im, key, hint) {
  if (!im || !key || !rlArtCurrent(scope)) return;
  var cue = hint && typeof hint.cs === 'number' && hint.cs >= 0 ? hint.cs : null;
  var id = JSON.stringify([kind,key,cue]);
  var record = scope.records.get(id);
  if (!record) {
    record = {kind:kind,key:key,cue:cue,id:id,nodes:[],url:'',due:0,started:0,busy:false,done:false,
      failures:0,failedUrl:'',lookUp:kind === 'track' && cue === null && key.indexOf('rlcloud://') !== 0 && !!META.on};
    scope.records.set(id, record);
    var saved = rlArtCache.get(id);
    if (kind === 'album' && hint && hint.cv === true) {
      record.url = rlArtUrl(record, hint.cvUrl || '/api/lib/cover?k=' + encodeURIComponent(key));
      record.done = !!record.url;
    } else if (saved && saved.expires > Date.now()) {
      record.url = saved.url;
      record.done = true;
    }
  }
  record.nodes.push(im);
  if (scope.observer) scope.observer.observe(im);
  else { im.rlArtVisible = true; rlArtPumpSoon(scope,0); }
}
function rlArtNear(im) { return im.isConnected && im.rlArtVisible; }

function rlArtPumpSoon(scope, delay) {
  if (!rlArtCurrent(scope)) return;
  var when = Date.now()+delay;
  if (scope.timer && scope.deadline <= when) return;
  clearTimeout(scope.timer);
  scope.deadline = when;
  scope.timer = setTimeout(function(){ scope.timer=0; rlArtPump(scope); }, delay);
}
function rlArtPaint(scope, record, im) {
  var url = record.url;
  scope.images.set(im, cancel);
  im.rlArtAttempt = url;
  var timer = setTimeout(function(){ finish(false); }, 8000);
  im.onload = function(){ finish(im.naturalWidth > 0); };
  im.onerror = function(){ finish(false); };
  im.src = url;
  function cancel() {
    clearTimeout(timer);
    im.onload = im.onerror = null;
    if (!im.classList.contains('ok')) im.removeAttribute('src');
    scope.images.delete(im);
  }
  function finish(ok) {
    clearTimeout(timer);
    im.onload = im.onerror = null;
    scope.images.delete(im);
    if (!rlArtCurrent(scope) || !im.isConnected) return;
    im.classList.toggle('ok', ok);
    if (!ok) {
      im.removeAttribute('src');
      if (record.url === url) {
        record.url = '';
        record.failedUrl = url;
        record.done = false;
        record.due = Date.now()+800;
        rlArtForget(record.kind, record.key, record.cue);
      }
    } else if (record.done && record.url === url) {
      rlArtRemember(record, 120000);
    }
    rlArtPumpSoon(scope,0);
  }
}
function rlArtResult(record, item) {
  var now = Date.now();
  var url = item && (item.state === 'ready' || item.renderPending) && rlArtUrl(record,item.url);
  if (url && url !== record.failedUrl) record.url = url;
  if (item && item.state === 'pending' && now-record.started < 60000) {
    record.due = now+Math.min(5000,Math.max(850,item.retryAfterMs || 0, (now-record.started)/6));
    return;
  }
  record.done = true;
  rlArtRemember(record, record.url ? 120000 : 30000);
}
function rlArtRead(scope, records) {
  var first=records[0], route=rlArtRoutes[first.kind];
  var endpoint = first.lookUp ? '/api/cover/lookup' : route.observe;
  var body = first.kind === 'track' ? '' :
    new URLSearchParams([[route.batch || route.field,records.map(function(r){return r.key;}).join('\n')]]);
  if (first.kind === 'track') endpoint += '?file=' + encodeURIComponent(first.key) + mediaCueSuffix(first.cue);
  var controller = new AbortController();
  scope.fetches.add(controller);
  var timer = setTimeout(function(){controller.abort();},8000);
  records.forEach(function(r){ r.busy=true; if(!r.started) r.started=Date.now(); });
  fetch(endpoint,{method:'POST',body:body,signal:controller.signal}).then(function(res){
    if (!res.ok) throw new Error('Artwork HTTP ' + res.status);
    return res.json();
  }).then(function(j){
    if (!rlArtCurrent(scope)) return;
    if (!j || !j.ok) throw new Error('Artwork observation failed');
    if (first.kind === 'track') {
      rlArtResult(first,{state:j.pending?'pending':j.hasCover?'ready':'missing',
        url:j.hasCover?j.coverUrl:'',renderPending:j.hasCover === true,retryAfterMs:j.retryAfterMs});
      return;
    }
    var items = new Map((j.items || []).map(function(item){return [item.key,item];}));
    records.forEach(function(r){rlArtResult(r,items.get(r.key));});
  }).catch(function(){
    if (!rlArtCurrent(scope)) return;
    records.forEach(function(r){
      if (++r.failures <= 2) r.due=Date.now()+1500*r.failures;
      else rlArtResult(r,null);
    });
  }).finally(function(){
    clearTimeout(timer);
    scope.fetches.delete(controller);
    records.forEach(function(r){r.busy=false;});
    rlArtPumpSoon(scope,0);
  });
}
function rlArtProgress(scope, near) {
  if (!scope.progress) return;
  var busy=near.filter(function(r){return !r.done || r.nodes.some(function(im){return scope.images.has(im);});}).length;
  var loaded=near.filter(function(r){return r.nodes.some(function(im){return im.naturalWidth > 0;});}).length;
  var misses=near.filter(function(r){return r.done && !r.url;});
  var key=[busy,loaded,misses.length,near.length].join('/');
  if (key === scope.progressKey) return;
  scope.progressKey=key;
  scope.progress.hidden=!busy && !misses.length;
  scope.progress.querySelector('[role=status]').textContent=busy
    ? tf('头像加载中 {0} / {1} 位',[loaded,near.length])
    : misses.length ? tf('{0} 位暂无头像',[misses.length]) : '';
  var button=scope.progress.querySelector('button');
  button.hidden=busy > 0 || !misses.length;
  button.onclick=function(){
    misses.forEach(function(r){
      rlArtForget(r.kind,r.key,r.cue);
      r.done=false; r.started=r.due=r.failures=0; r.failedUrl='';
      r.nodes.forEach(function(im){im.rlArtAttempt='';});
    });
    rlArtPumpSoon(scope,0);
  };
}
function rlArtPump(scope) {
  if (!rlArtCurrent(scope)) return;
  var near=Array.from(scope.records.values()).filter(function(r){return r.nodes.some(rlArtNear);});
  var available=2-scope.images.size;
  near.forEach(function(r){
    if (!r.url || !available) return;
    r.nodes.forEach(function(im){
      if (!available || !rlArtNear(im) || scope.images.has(im) || im.rlArtAttempt === r.url) return;
      available--;
      rlArtPaint(scope,r,im);
    });
  });
  var then=Infinity, now=Date.now();
  var due=near.filter(function(r){
    if (r.done || r.busy) return false;
    if (r.due <= now) return true;
    then=Math.min(then,r.due);
    return false;
  }).sort(function(a,b){return a.due-b.due;});
  while (scope.fetches.size < 2 && due.length) {
    var first=due.shift(), batch=[first];
    if (first.kind !== 'track') {
      for (var i=0;i<due.length && batch.length<24;) {
        if (due[i].kind === first.kind) batch.push(due.splice(i,1)[0]);
        else i++;
      }
    }
    rlArtRead(scope,batch);
  }
  if (then !== Infinity) rlArtPumpSoon(scope,Math.max(50,then-now));
  rlArtProgress(scope,near);
}
window.addEventListener('pagehide',rlArtStop);
)RLART"; }
} // namespace rta::net
