// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace rta::net {
inline const char* rta_queue_drawer_js() {
    return R"QDRAW(
var QDRAW = {parent:null,after:null,explicit:false,npOpen:false,queue:null,chunks:new Map(),
  pending:new Set(),retries:new Map(),paint:0,renderKey:'',rowHeight:64,chunkSize:32,drag:null,sequence:0};

function queueDrawerShown() {
  var r = D('right');
  if (!r || !r.getClientRects().length) return false;
  var np = D('npPage'), app = D('app');
  if (np && r.parentNode === np) return r.classList.contains('queue-visible');
  if (app && app.classList.contains('noq')) return app.classList.contains('queue-revealed');
  return true;
}
function queueDrawerMove(toTrack) {
  var right = D('right');
  if (!QDRAW.parent) { QDRAW.parent = right.parentNode; QDRAW.after = right.nextSibling; }
  if (toTrack) {
    D('npPage').appendChild(right);
    QDRAW.npOpen = false;
    if (typeof RTAB !== 'undefined' && RTAB === 'l') RTAB = 'q';
  } else {
    QDRAW.npOpen = false;
    QDRAW.parent.insertBefore(right,QDRAW.after);
  }
  applyRTab(false);
}
function queueDrawerToggle() {
  var right = D('right');
  var inNp = !!(right && D('npPage') && right.parentNode === D('npPage'));
  if (inNp) {
    QDRAW.npOpen = !QDRAW.npOpen;
    if (QDRAW.npOpen) S.queueHidden = false;
    applyRTab(false);
    if (QDRAW.npOpen) {
      var npTab = D('right').querySelector('.rtab.on');
      if (npTab) npTab.focus();
    } else if (D('npQueueDrawer')) {
      D('npQueueDrawer').focus();
    }
    return;
  }
  if (queueDrawerShown()) {
    S.queueHidden = true;
    QDRAW.explicit = false;
    applyRTab(false);
    (D('npPage').classList.contains('on') ? D('npQueueDrawer') : D('tq')).focus();
  } else {
    QDRAW.explicit = true;
    S.queueHidden = false;
    applyRTab(false);
    var tab = D('right').querySelector('.rtab.on');
    if (tab) tab.focus();
  }
}
function queueDrawerSync(forceHide) {
  var right = D('right');
  var track = right.parentNode === D('npPage');
  D('app').classList.toggle('queue-revealed',!track && QDRAW.explicit && !S.queueHidden && S.view !== 'settings');
  right.classList.toggle('queue-visible',track && !!QDRAW.npOpen && !S.queueHidden);
  var current = track ? D('npQueueDrawer') : D('tq');
  [D('tq'),D('npQueueDrawer')].forEach(function (button) {
    button.setAttribute('aria-expanded',button === current && queueDrawerShown() ? 'true' : 'false');
  });
  queueDrawerSchedule(true);
}
function queueDrawerSchedule(refresh) {
  if (refresh) QDRAW.renderKey = '';
  if (QDRAW.paint) return;
  QDRAW.paint = requestAnimationFrame(function () { QDRAW.paint=0; queueDrawerPaint(); });
}
function queueDrawerAccept(queue) {
  var old = QDRAW.queue;
  var changed = !old || queue.items.length !== old.items.length || queue.items.some(function (file,i) {
    return file !== old.items[i] || String(queue.cues[i]) !== String(old.cues[i]);
  });
  if (changed) {
    QDRAW.chunks = new Map();
    QDRAW.pending = new Set();
    QDRAW.retries = new Map();
  }
  QDRAW.queue = queue;
  if (changed || old.index !== queue.index) queueDrawerSchedule(true);
}
function queueDrawerMeta(queue, start) {
  if (QDRAW.chunks.has(start) || QDRAW.pending.has(start)) return;
  var chunks = QDRAW.chunks, pending = QDRAW.pending;
  pending.add(start);
  apiGetRaw('/api/queue?meta=1&from='+start).then(function (result) {
    if (chunks !== QDRAW.chunks || !result || !result.ok || result.offset !== start || !Array.isArray(result.metas)) return;
    if (!result.items || result.items.length !== Math.min(QDRAW.chunkSize,queue.items.length-start) ||
        result.items.some(function (file,i) {
          return file!==queue.items[start+i] || String((result.cues || [])[i])!==String(queue.cues[start+i]);
        })) return;
    chunks.set(start,result.metas);
    if (chunks.size > 16) chunks.delete(chunks.keys().next().value);
    queueDrawerSchedule(true);
    if (result.probing) {
      var tries = (QDRAW.retries.get(start) || 0) + 1;
      if (tries <= 8) {
        QDRAW.retries.set(start, tries);
        setTimeout(function () {
          if (chunks !== QDRAW.chunks) return;
          chunks.delete(start);
          queueDrawerMeta(queue, start);
        }, 550);
      }
    } else {
      QDRAW.retries.delete(start);
    }
  }).catch(function () {}).finally(function () { pending.delete(start); });
}
function queueDrawerPaint() {
  var queue = QDRAW.queue, list = D('qlist'), body = list.parentNode;
  if (!queue || RTAB !== 'q' || !queueDrawerShown()) return;
  var length = queue.items.length;
  if (!length) {
    list.innerHTML = '<div class=empty>' + esc(t('队列为空')) + '<br>' + esc(t('右键专辑或曲目可加入')) + '</div>';
    return;
  }
  var rowHeight = QDRAW.rowHeight;
  var first = Math.max(0,Math.min(length-1,Math.floor(body.scrollTop/rowHeight)-2));
  var last = Math.min(length,first+Math.ceil(body.clientHeight/rowHeight)+5);
  var renderKey = first+':'+last+':'+queue.index;
  if (renderKey === QDRAW.renderKey) return;
  QDRAW.renderKey = renderKey;
  var focused = document.activeElement;
  var focusIndex = focused && focused.dataset.qFocus;
  var result = '<div class=queue-spacer style="height:'+first*rowHeight+'px"></div>';
  for (var i=first;i<last;++i) {
    var chunk = Math.floor(i/QDRAW.chunkSize)*QDRAW.chunkSize;
    var rows = QDRAW.chunks.get(chunk);
    if (!rows) queueDrawerMeta(queue,chunk);
    var row = rows && rows[i-chunk] || {};
    var file = queue.items[i], cue = queue.cues[i] || [-1,-1];
    var title = row.t || nam(file);
    var art = '/api/cover?file='+encodeURIComponent(file)+(cue[0]>=0?'&cue='+encodeURIComponent(cue[0]):'');
    var sub = [row.a,row.al].filter(Boolean).join(' · ');
    var codec = /^(pcm_|wav$)/i.test(row.codec || '') ? 'PCM' : (row.codec || '').toUpperCase();
    var format = [codec,row.sr ? row.sr/1000+' kHz' : '',row.bits ? row.bits+' bit' : ''].filter(Boolean).join(' · ');
    result += '<div class="qi q-rich'+(i===queue.index?' on':'')+'" draggable=true data-i='+i+'>' +
      '<span class=n>'+(i+1)+'</span>' +
      (rows ? '<img class=q-art src="'+art+'" loading=lazy alt="" onerror="this.hidden=true;this.nextElementSibling.hidden=false">' : '') +
      '<span class="q-art q-art-placeholder"'+(rows?' hidden':'')+' aria-hidden=true>♪</span>' +
      '<button type=button class=q-text data-q-focus=play-'+i+' title="'+esc(title)+'"><strong>'+esc(title)+'</strong>' +
      (sub?'<small class=q-id title="'+esc(sub)+'">'+esc(sub)+'</small>':'')+
      (format?'<small class=q-id>'+esc(format)+'</small>':'')+'</button>' +
      '<time>'+(row.d>0?esc(fmtDurLong(row.d)):'')+'</time>' +
      '<button type=button class=qdel data-q-focus=del-'+i+' aria-label="'+esc(t('从队列移除'))+'">&times;</button></div>';
  }
  list.innerHTML = result+'<div class=queue-spacer style="height:'+(length-last)*rowHeight+'px"></div>';
  if (focusIndex) {
    var restore = list.querySelector('[data-q-focus="'+focusIndex+'"]');
    if (restore) restore.focus({preventScroll:true});
  }
  list.querySelectorAll('.qi').forEach(function (element) {
    var index = +element.dataset.i, file = queue.items[index];
    element.onclick = function (event) {
      if (event.target.closest('.qdel') || S.q.items[index]!==file) return;
      var range=(S.q.cues||[])[index]||[-1,-1];
      playPath(file,range[0],range[1],index);
    };
    element.oncontextmenu = function (event) {
      event.preventDefault();
      showQueueContextMenu(event.clientX,event.clientY,index);
    };
    element.querySelector('.qdel').onclick=function (event) {
      event.stopPropagation();
      if (S.q.items[index]===file) api('/api/qdel?i='+index,'').then(loadQ);
    };
    element.ondragstart=function (event) {
      event.dataTransfer.setData('application/x-rlplayer-queue-index',String(index));
      event.dataTransfer.effectAllowed='move';
    };
    element.ondragover=function (event) {
      if (Array.from(event.dataTransfer.types).includes('application/x-rlplayer-queue-index')) event.preventDefault();
    };
    element.ondrop=function (event) {
      var from=event.dataTransfer.getData('application/x-rlplayer-queue-index');
      if (!/^\d+$/.test(from)) return;
      event.preventDefault();
      event.stopPropagation();
      if (+from!==index && +from<S.q.items.length) api('/api/qmove?from='+from+'&to='+index,'').then(loadQ);
    };
  });
  body.onscroll = function () { queueDrawerSchedule(false); };
}

var MUSIC_DROP_TYPE = 'application/x-rlplayer-library';
function bindLibraryDrag(element, item) {
  if (!element || !item || !item.key) return;
  element.draggable = true;
  element.querySelectorAll('img').forEach(function (image) { image.draggable=false; });
  element.ondragstart = function (event) {
    if (event.target!==element || event.target.closest('button,a,input')) return;
    var token = String(++QDRAW.sequence);
    QDRAW.drag = {token:token,item:item};
    event.dataTransfer.setData(MUSIC_DROP_TYPE,token);
    event.dataTransfer.effectAllowed = 'copy';
  };
  element.ondragend = function () { QDRAW.drag=null; };
}
function enqueueLibraryDrop(transfer) {
  var active = QDRAW.drag;
  if (!active || transfer.getData(MUSIC_DROP_TYPE)!==active.token) return false;
  QDRAW.drag=null;
  var item=active.item;
  if (item.type==='album') enqueueAlbum(item.key);
  else if (item.type==='artist') apiAct('/api/lib/enqueue?artist='+encodeURIComponent(item.key),new URLSearchParams())
    .then(function (result) {
      if (!result || !result.ok) throw Error(result && result.error || t('加入队列失败'));
      loadQ();
    }).catch(function (error) { toast(error.message); });
  else if (item.type==='track') addPathCue(item.key,item.cs,item.ce);
  else return false;
  return true;
}
)QDRAW";
}
}
