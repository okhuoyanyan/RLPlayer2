'use strict';
// Exercise actual production UI callbacks with controlled out-of-order responses.
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const source = fs.readFileSync(process.argv[2] || path.join(__dirname,'../src/net/ui_script.h'),'utf8');
const section = source.slice(source.indexOf('function buildNpMetaHtml('),source.indexOf('/* ---------------- 状态 ---------------- */'));
if (!section.includes('function loadMeta(')) throw Error('Production metadata seam missing');
let checks=0, failures=0;
function check(ok,label) { checks++; if(!ok){failures++;console.log('FAIL '+label);} else console.log('PASS '+label); }
function environment() {
  const elements={}; const requests=[]; const timers=[]; const uploads=[]; const intervals=new Map(); let intervalId=0;
  const D=id=>elements[id]||(elements[id]={textContent:'',title:'',style:{backgroundImage:''},classList:{contains:()=>false,add:()=>{},remove:()=>{}},querySelectorAll:()=>[]});
  const ctx={S:{cur:'old.wav',lastCur:'old.wav',curMeta:{title:'Old'},curCh:2},D,
    api:(url,body)=>new Promise((resolve,reject)=>requests.push({url,body,resolve,reject})),
    XMLHttpRequest:function(){uploads.push(this);this.open=(method,url)=>{this.method=method;this.url=url;};this.send=body=>{this.body=body;};},
    nam:p=>p,t:x=>x,tf:(s,values)=>s.replace('{0}',values[0]),esc:x=>x,
    renderNp:()=>{},Date,URL,encodeURIComponent,location:{href:'http://127.0.0.1:8899/'},
    setTimeout:fn=>{timers.push(fn);return timers.length;},document:{querySelectorAll:()=>[]},
    setInterval:(fn,ms)=>{const id=++intervalId;intervals.set(id,{fn,ms});return id;},clearInterval:id=>intervals.delete(id),
    window:{addEventListener:()=>{}},rlArtForget:()=>{}};
  vm.createContext(ctx);vm.runInContext(section,ctx);
  D('cv').style.backgroundImage="url('old-cover.jpg')";
  return {ctx,D,requests,timers,uploads,intervals};
}
async function flush(){await Promise.resolve();await Promise.resolve();await Promise.resolve();}
(async()=>{
  {
    const e=environment();e.ctx.S.cur='new.wav';e.ctx.S.lastCur='new.wav';e.ctx.loadMeta('new.wav');
    check(e.D('cv').style.backgroundImage==='','switch clears previous song image before request completes');
    check(!e.ctx.S.curMeta,'switch clears previous song metadata before request completes');
    e.requests[0].resolve({title:'New',album:'Tagged',hasCover:true,coverUrl:'/api/cover?file=new.wav&v=revision2'});await flush();
    check(e.D('cv').style.backgroundImage.includes('v=revision2'),'uses authoritative versioned cover URL');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');
    e.ctx.S.cur='new.wav';e.ctx.S.lastCur='new.wav';e.ctx.loadMeta('new.wav');
    e.requests[1].resolve({title:'New',hasCover:true});await flush();
    e.requests[0].resolve({title:'Old',hasCover:true});await flush();
    check(e.D('npt').textContent==='New','late previous song response cannot replace current title');
    check(e.D('cv').style.backgroundImage.includes('new.wav'),'late previous song response cannot replace current cover');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');
    e.ctx.S.cur='new.wav';e.ctx.S.lastCur='new.wav';e.ctx.loadMeta('new.wav');
    e.requests[1].resolve({title:'New',channels:6,hasCover:true});await flush();
    e.requests[0].reject(Error('late old failure'));await flush();
    check(e.D('npt').textContent==='New','late previous song failure cannot reset current title');
    check(e.ctx.S.curCh===6,'late previous song failure cannot reset current channel metadata');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');e.ctx.loadMeta('old.wav');
    e.requests[1].resolve({title:'Fresh',hasCover:true,coverUrl:'/api/cover?file=old.wav&v=fresh'});await flush();
    e.requests[0].resolve({title:'Stale',hasCover:false});await flush();
    check(e.D('npt').textContent==='Fresh'&&e.D('cv').style.backgroundImage.includes('v=fresh'),'late same-file response cannot hide newly acquired art');
  }
  {
    const e=environment();
    e.ctx.META={on:1};e.ctx.loadMeta('old.wav');
    const fallback='/api/cover?file=old.wav&v=fallback';
    e.requests[0].resolve({title:'Track',hasCover:true,coverTrackOwned:false,coverUrl:fallback});await flush();
    const timer=Array.from(e.intervals.values())[0];
    timer.fn();
    check(e.requests[1].url==='/api/cover/lookup?file=old.wav','album-fallback image still allows one recording lookup');
    e.requests[1].resolve({ok:true,hasCover:true,coverUrl:fallback,trackOwned:false,pending:false});await flush();
    timer.fn();
    check(e.requests[2].url==='/api/cover/observe?file=old.wav','settled lookup only polls local resolved art');
    e.requests[2].resolve({ok:true,hasCover:true,coverUrl:'/api/cover?file=old.wav&v=own',trackOwned:true,coverSource:'track_online'});await flush();
    check(e.D('cv').style.backgroundImage.includes('&v=own')&&e.ctx.S.curMeta.coverTrackOwned&&e.intervals.size===0,
      'late recording artwork replaces a visible fallback and ends observation');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');e.ctx.S.cur='';e.ctx.S.lastCur='';
    e.requests[0].resolve({title:'Old',hasCover:true});await flush();
    check(e.D('npt').textContent!=='Old','metadata response after stop is ignored');
  }
  {
    const e=environment(), a='rlcloud://mount/目录 &/first.dff', b='rlcloud://mount/目录 &/second.dff';
    e.ctx.META={on:0};
    e.ctx.S.lastCur=a; e.ctx.loadMeta(a);
    check(e.requests[0].url.endsWith('&art=cache'),'cloud metadata asks for already-available artwork only');
    e.requests[0].resolve({ok:true,title:'First',hasCover:false});await flush();
    check(e.D('npt').textContent==='First'&&e.requests[1].url==='/api/cover/observe?file='+encodeURIComponent(a),
      'cold cloud artwork starts independently with online metadata disabled');
    e.ctx.S.lastCur=b; e.ctx.loadMeta(b);
    e.requests[2].resolve({ok:true,title:'Second',hasCover:false});await flush();
    e.requests[1].resolve({ok:true,hasCover:true,coverUrl:'/api/cover?file='+encodeURIComponent(a)+'&v=old'});await flush();
    check(!e.D('cv').style.backgroundImage&&e.D('npt').textContent==='Second','late cloud artwork cannot cross tracks');
    e.requests[3].resolve({ok:true,hasCover:true,coverSource:'dir',coverUrl:'/api/cover?file='+encodeURIComponent(b)+'&v=new'});await flush();
    check(e.D('cv').style.backgroundImage.includes('&v=new')&&e.ctx.S.curMeta.coverSource==='dir'&&e.intervals.size===0,
      'current cloud artwork paints its own version and ends polling');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');
    e.requests[0].resolve({title:'Track',album:'',folderName:'TEST站测评曲',hasCover:false});await flush();
    check(e.D('npart').textContent==='文件夹：TEST站测评曲','folder context is labeled without inventing a release album');
    check(e.D('cv').style.backgroundImage==='','a confirmed absence of cover clears the old image');
  }
  {
    const e=environment();e.ctx.loadMeta('old.wav');
    e.requests[0].resolve({title:'Track',hasCover:true,coverUrl:'https://untrusted.invalid/art.jpg'});await flush();
    check(e.D('cv').style.backgroundImage.includes('/api/cover?')&&!e.D('cv').style.backgroundImage.includes('untrusted'),'art uses a local resolver URL');
  }
  {
    const e=environment();e.ctx.S.view='album';
    e.ctx.refreshCurrentCover();e.ctx.refreshCurrentCover();
    check(e.timers.length===1,'cover completion refresh is coalesced outside the album grid');
    e.timers.forEach(fn=>fn());
    check(e.requests.length===1&&e.requests[0].url.includes('old.wav'),'cover completion refreshes current song without navigation');
    check(e.ctx.S.view==='album','cover refresh keeps current detail view');
  }
  {
    const e=environment();const image={name:'chosen.png'};
    const upload=e.ctx.saveTrackCover('old.wav',image);
    check(e.uploads[0].method==='POST'&&e.uploads[0].url==='/api/cover/set?file=old.wav'&&e.uploads[0].body===image,'song art upload names exactly the selected track');
    e.ctx.S.lastCur='new.wav';e.uploads[0].status=200;e.uploads[0].responseText='{"ok":true}';e.uploads[0].onload();await upload;
    check(e.requests.length===0,'upload completion after song switch cannot reload previous metadata');
  }
  {
    const e=environment();const upload=e.ctx.saveTrackCover('old.wav',{});
    e.uploads[0].status=200;e.uploads[0].responseText='{"ok":true}';e.uploads[0].onload();await upload;
    check(e.requests.length===1&&e.requests[0].url.includes('old.wav'),'successful current-song upload refreshes its authoritative metadata');
  }
  for (const failure of ['http','json','network','timeout']) {
    const e=environment();let rejected=false;
    const upload=e.ctx.saveTrackCover('old.wav',{}).catch(()=>{rejected=true;});
    if(failure==='network')e.uploads[0].onerror();
    else if(failure==='timeout')e.uploads[0].ontimeout();
    else {e.uploads[0].status=failure==='http'?500:200;e.uploads[0].responseText=failure==='json'?'{broken':'{"ok":true}';e.uploads[0].onload();}
    await upload;check(rejected&&e.requests.length===0,'failed '+failure+' upload cannot claim success or refresh art');
  }
  {
    const e=environment();const reset=e.ctx.resetTrackCover('old.wav');
    check(e.requests[0].url==='/api/cover/reset?file=old.wav'&&e.requests[0].body==='','reset uses explicit POST body for exactly the selected track');
    e.ctx.S.lastCur='new.wav';e.requests[0].resolve({ok:true});await reset;
    check(e.requests.length===1,'reset completion after song switch cannot reload previous metadata');
  }
  {
    const e=environment();let rejected=false;const reset=e.ctx.resetTrackCover('old.wav').catch(()=>{rejected=true;});
    e.requests[0].resolve({ok:false,error:'write refused'});await reset;
    check(rejected&&e.requests.length===1,'reset storage failure is reported without a false UI refresh');
  }
  for (const wasScanning of [true,false]) {
    const e=environment();e.ctx.S.scanning=wasScanning;e.ctx.S.view='settings';
    Object.assign(e.ctx,{renderLibStats:()=>{},toast:()=>{},drawRoots:()=>{},window:{}});
    const begin=source.indexOf('function loadLibStats(');
    vm.runInContext(source.slice(begin,source.indexOf('\n}',begin)+2),e.ctx);
    e.ctx.loadLibStats();e.requests[0].resolve({scanning:false,roots:[],tracks:18,albums:18});await flush();
    e.timers.forEach(fn=>fn());
    check(wasScanning ? e.requests.length===2&&e.requests[1].url.includes('/api/meta?file=old.wav') : e.requests.length===1,
      wasScanning ? 'completed metadata migration refreshes current song without switching tracks' : 'idle library polling does not repeatedly reload current metadata');
  }
  {
    const e=environment();
    const art=fs.readFileSync(path.join(__dirname,'../src/net/ui_library_artwork.h'),'utf8');
    const js=art.slice(art.indexOf('/* Library artwork'),art.indexOf(')RLART"'));
    e.ctx.location.origin='http://127.0.0.1:8899';
    vm.runInContext(js,e.ctx);
    const track={kind:'track',key:'One & A (Live).wav',cue:12.5};
    check(e.ctx.rlArtUrl(track,'/api/cover?file=One%20%26%20A%20%28Live%29.wav&cue=12.500&v=123').endsWith('&v=123'),
      'equivalently escaped exact recording and cue accept the authoritative artwork');
    check(e.ctx.rlArtUrl(track,'/api/cover?file=One%20%26%20A%20%28Live%29.wav&cue=12.6')==='',
      'an artwork result from a neighboring cue segment is rejected');
    check(e.ctx.rlArtUrl(track,'/api/cover?file=Other.wav&cue=12.5')===''&&
      e.ctx.rlArtUrl(track,'https://wrong.invalid/api/cover?file=One%20%26%20A%20%28Live%29.wav&cue=12.5')==='',
      'another recording or origin cannot supply the cover');
    e.ctx.rlArtStop();
  }
  {
    const e=environment();let errors=0;
    Object.assign(e.ctx,{rlArtStop:()=>{},head:()=>{},albumCardHtml:a=>a.name,renderPanelError:()=>{errors++;},
      rlBrowsePage:null,rlLastAlbums:null,rlBrowseBegin(){},rlBrowseSearch(){},rlBrowseCommit(){}});
    Object.assign(e.ctx, {
      watchAlbumTileCovers:()=>{},
      rlRenderLibraryGrid:(albums,_attrs,_prefix,_label,makeCard,_bind,_after,current)=>{
        if(current())e.D('list').innerHTML=albums.map(makeCard).join('');
      },
    });
    const begin=source.indexOf('function loadAlbums('), end=source.indexOf('\n}',begin)+2;
    vm.runInContext('var albumListRequest=0;'+source.slice(begin,end),e.ctx);
    e.ctx.loadAlbums();e.ctx.S.view='album';e.D('list').innerHTML='Duca detail';
    e.requests[0].resolve({albums:[{name:'old grid'}]});await flush();
    check(e.D('list').innerHTML==='Duca detail','late album list cannot replace the open release detail');
    e.ctx.loadAlbums('first');e.ctx.loadAlbums('second');
    e.requests[2].resolve({albums:[{name:'second'}]});await flush();
    e.requests[1].resolve({albums:[{name:'first'}]});await flush();
    check(e.ctx.S.albums[0].name==='second'&&e.D('list').innerHTML==='second',
      'a slower previous filter cannot overwrite the current album list');
    e.ctx.loadAlbums('obsolete');e.ctx.loadAlbums('current');
    e.requests[3].reject(Error('stale'));await flush();
    check(errors===0,'obsolete album failures cannot show a retry panel on the newer list');
    e.requests[4].reject(Error('current'));await flush();
    check(errors===1,'the current album failure can still show the retry panel');
  }
  {
    const e=environment(), a='a'.repeat(64), b='b'.repeat(64);
    let lyricRefresh='', opened=false;
    Object.assign(e.ctx,{openModal:(title,html)=>{opened=true;e.D('mtitle').textContent=title;e.D('mbody').innerHTML=html;},
      toast:()=>{},loadLyrics:file=>{lyricRefresh=file;}});
    Object.assign(e.D('modal').classList,{contains:()=>opened,remove:()=>{opened=false;}});
    const begin=source.indexOf('function mediaPickerVisible('), end=source.indexOf("if (D('npSetCover'))",begin);
    vm.runInContext(source.slice(begin,end),e.ctx);
    e.ctx.S.lastCur='track.wav';
    e.ctx.openSourceChoices('cover');
    check(e.requests[0].url==='/api/media/source/options?file=track.wav&kind=cover','cover picker targets exact playing track');
    e.requests[0].resolve({ok:true,pending:true,retryAfterMs:750});await flush();
    check(e.timers.length===1,'pending candidates are polled without changing playback');
    e.timers.shift()();
    const button={dataset:{choice:b},getAttribute:()=>null,disabled:false};
    e.D('srcList').querySelectorAll=()=>[button];
    e.requests[1].resolve({ok:true,selected:a,items:[
      {id:a,title:'First',album:'Fixture Album'},{id:b,title:'Second',album:'Alternate'},
      {id:'https://another-service.invalid',title:'Bad'}]});await flush();
    check(e.D('srcList').innerHTML.includes('Fixture Album') && e.D('srcList').innerHTML.includes('&amp;choice='+b) &&
      !/another-service|https?:/.test(e.D('srcList').innerHTML),'both real preview URLs are local and keyed by content');
    button.onclick();button.onclick();
    check(e.requests.length===3 && e.requests[2].url.endsWith('&kind=cover&choice='+b) && e.requests[2].body==='',
      'cover apply commits the exact offered choice once');
    e.requests[2].resolve({ok:true,selected:b});await flush();
    check(e.requests[3].url==='/api/meta?file=track.wav' && !opened,'saved cover repaints exact track and closes dialog');
    e.ctx.openSourceChoices('cover');e.D('srcLyrics').onclick();
    button.dataset.choice=a;
    e.requests[5].resolve({ok:true,selected:'auto',items:[{id:a,preview:'First line\nSecond line'}]});await flush();
    e.requests[4].resolve({ok:true,selected:'auto',items:[{id:b,title:'Late old tab'}]});await flush();
    check(e.D('srcList').innerHTML.includes('First line\nSecond line')&&!e.D('srcList').innerHTML.includes('Late old tab'),
      'a slow cover response cannot replace a lyric tab preview');
    button.onclick();e.requests[6].resolve({ok:true,selected:a});await flush();
    check(lyricRefresh==='track.wav','saved lyric reloads actual playback text');
    e.ctx.S.mediaCue=0;e.ctx.openSourceChoices('cover');
    check(e.requests[7].url.includes('cue=0&kind=cover'),'cover picker addresses the correct CUE segment');
    e.ctx.syncMediaPickerTrack('track.wav',4);e.ctx.S.mediaCue=4;
    e.requests[7].resolve({ok:true,selected:'auto',items:[{id:b,title:'Late old track'}]});await flush();
    check(!opened && !e.D('srcList').innerHTML.includes('Late old track'),'switching CUE segment discards slow prior options');
  }
  {
    const e=environment();
    const begin=source.indexOf('var LYRETRY ='),end=source.indexOf('// 右栏歌词',begin);
    Object.assign(e.ctx,{LY:{lines:[{s:'Old'}]},LYMAN:{},parseLrc:x=>[{s:x,t:0}],lyricTimed:()=>false,renderNpLyric:()=>{},syncLyrics:()=>{},clearTimeout:()=>{}});
    e.D('lyricbox').children=[];
    vm.runInContext(source.slice(begin,end),e.ctx);
    e.ctx.loadLyrics('old.wav');e.ctx.S.lastCur='new.wav';e.ctx.loadLyrics('new.wav');
    check(e.ctx.LY.lines.length===0,'previous lyrics clear immediately at song switch');
    e.requests[1].resolve({ok:true,lrc:'New lyric'});await flush();
    e.requests[0].resolve({ok:true,lrc:'Late old lyric'});await flush();
    check(e.ctx.LY.raw==='New lyric' && !e.D('lyricbox').innerHTML.includes('Late old'),'late earlier-track response cannot replace lyrics');
    e.ctx.loadLyrics('new.wav');e.ctx.loadLyrics('new.wav');
    e.requests[3].resolve({ok:true,lrc:'Selected lyric'});await flush();
    e.requests[2].reject(Error('Old automatic lyric failed'));await flush();
    check(e.ctx.LY.raw==='Selected lyric' && !e.D('lyricbox').innerHTML.includes('失败'),'late same-track result cannot clear selected lyrics');
  }
  console.log(JSON.stringify({checks,failures}));process.exitCode=failures?1:0;
})().catch(e=>{console.error(e);process.exitCode=1;});
