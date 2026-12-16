// Loopback fixture around the production PC frontend. No audio and no provider access.
const fs = require('node:fs'), path = require('node:path');
const http = require('node:http'), cp = require('node:child_process'), zlib = require('node:zlib');
const argv = process.argv.slice(2);
const root = path.resolve(argv[0] || path.join(__dirname, '..'));
const work = path.resolve(argv[1] || 'D:/RTA-hqplayer/build-temp/art3613-ui-viewport');
fs.mkdirSync(work, { recursive: true });
const out = fs.mkdtempSync(path.join(work, 'browser-'));
const file = name => path.join(out, name);
const cxx = process.env.CXX || 'C:/Program Files/AMD/ROCm/7.2/bin/clang++.exe';
fs.writeFileSync(file('export.cpp'), '#include <fstream>\n#include "net/ui_page.h"\n#include "net/ui_script.h"\nint main(int n,char**v){if(n!=3)return 2;std::ofstream(v[1],std::ios::binary)<<rta::net::rta_ui_page();std::ofstream(v[2],std::ios::binary)<<rta::net::rta_ui_script();}\n');
for (const [cmd, args] of [[cxx, ['-std=c++23','-O0','-I'+path.join(root,'src'),file('export.cpp'),'-o',file('export.exe')]], [file('export.exe'), [file('ui.html'),file('app.js')]]]) {
  const run = cp.spawnSync(cmd, args, { windowsHide:true, encoding:'utf8' });
  if (run.status !== 0) throw Error([cmd,run.error,run.stdout,run.stderr].join('\n'));
}
const html = fs.readFileSync(file('ui.html'), 'utf8').replaceAll('FILTER_OPTS_1X','<option value="auto">Auto</option>').replaceAll('FILTER_OPTS_NX','<option value="">源采样率</option>').replaceAll('SHAPER_OPTS','<option value="none">none</option>');
const script = fs.readFileSync(file('app.js'));
function png(color) {
  const signature = Buffer.from([137,80,78,71,13,10,26,10]);
  function chunk(type, data) {
    const length = Buffer.alloc(4), crc = Buffer.alloc(4);
    const bytes = Buffer.concat([Buffer.from(type),data]);
    let value = 0xffffffff;
    for (const byte of bytes) {
      value ^= byte;
      for (let bit=0;bit<8;bit++) value = value & 1 ? (value >>> 1) ^ 0xedb88320 : value >>> 1;
    }
    crc.writeUInt32BE((value ^ 0xffffffff) >>> 0); length.writeUInt32BE(data.length);
    return Buffer.concat([length,bytes,crc]);
  }
  const header=Buffer.from([0,0,0,64,0,0,0,64,8,2,0,0,0]);
  const scan=Buffer.concat([Buffer.from([0]),...Array.from({length:64},()=>Buffer.from(color))]);
  return Buffer.concat([signature,chunk('IHDR',header),chunk('IDAT',zlib.deflateSync(Buffer.concat(Array(64).fill(scan)))),chunk('IEND',Buffer.alloc(0))]);
}
const pictures={a:png([189,48,64]),b:png([34,112,160]),far:png([95,38,160]),person:png([33,150,102]),track:png([228,153,50])};
const albums=Array.from({length:108},(_,i)=>({k:'unused-'+i,name:'云盘专辑 '+i,artist:'补图艺术家 '+i,dur:100,cv:false,sourceTypes:['cloud']}));
Object.assign(albums[0],{k:'a',name:'云盘专辑甲',artist:'00 A 乐团[旧版标签甲]',artistDisplay:'00 A 乐团',cvPending:true});
Object.assign(albums[1],{k:'b',name:'云盘专辑乙',artist:'00 A 乐团[旧版标签乙]',artistDisplay:'00 A 乐团',cv:true,cvUrl:'/api/lib/cover?k=b&v=blue'});
Object.assign(albums[2],{k:'missing',name:'没有封面的专辑',artist:'01 B 乐团'});
Object.assign(albums[106],{k:'far',name:'远处的专辑'});
const cloud='rlcloud://fixture/music/';
const tracks=Array.from({length:90},(_,i)=>({path:cloud+i+'.flac',title:'云端歌曲 '+i,album:'云盘专辑甲',artist:'00 A 乐团',dur:60,sr:44100,bits:16,ch:2,sourceTypes:['cloud']}));
tracks[1]={...tracks[1],path:tracks[0].path,cs:12.5};
const first = new Map(), hits=[];
const now=()=>Date.now();
function state(key, readyDelay) {
  if (!first.has(key)) first.set(key, now());
  return now()-first.get(key)>=readyDelay ? 'ready' : 'pending';
}
function available(key, ms){return first.has(key)&&now()-first.get(key)>=ms;}
let personDelay=700;
let activeImages=0, peakImages=0, activeObserve=0, peakObserve=0, secondArtistAvailable=false;
const kv={backend:'null',device:'null',volume:'-60',rate:'src',quickstart:'0',gpuvendor:'off',metaon:'0',metallm:'0',metasummary:'0',autoanl:'0',anlmaster:'0',roomcorrauto:'0',uilang:'zh'};
const server=http.createServer((req,res)=>{
  let body='';
  req.on('data',d=>body+=d);
  req.on('end',()=>{
    const u=new URL(req.url,'http://127.0.0.1'), q=name=>u.searchParams.get(name);
    const form=new URLSearchParams(body);
    hits.push({route:u.pathname,query:u.search,body,at:now()});
    function send(data,type='application/json',status=200){
      res.writeHead(status,{'Content-Type':type,'Cache-Control':type==='image/png'&&status===200?'private, max-age=60':'no-store'});
      res.end(type==='application/json'?JSON.stringify(data):data);
    }
    function delayed(counter, fn) {
      if(counter==='image') peakImages=Math.max(peakImages,++activeImages);
      else peakObserve=Math.max(peakObserve,++activeObserve);
      setTimeout(()=>{
        if(counter==='image') activeImages--;
        else activeObserve--;
        if(!res.destroyed)fn();
      },55);
    }
    function image(key){ delayed('image',()=>pictures[key]?send(pictures[key],'image/png'):send('missing','text/plain',404)); }
    const batch=(param,resolve)=>delayed('observe',()=>send({ok:true,items:(form.get(param)||q(param)||'').split('\n').filter(Boolean).map(resolve)}));
    switch(u.pathname){
      case '/': return send(html,'text/html; charset=utf-8');
      case '/app.js': return send(script,'text/javascript; charset=utf-8');
      case '/api/settings': return send({ok:true,kv});
      case '/api/workbench/state': return send({ok:true,settings:kv,profile:'bitperfect',style:'custom',revision:'artwork-fixture',playing:false,paused:false,file:'',position:0,duration:0,queueIndex:0,cueStart:-1,cueEnd:-1,peq:{bypass:true,preamp:0,bands:[]}});
      case '/api/status': return send({ok:true,playing:false,paused:false,current:'',pos:0,volDb:-60});
      case '/api/i18n': return send({ok:true,lang:'zh',map:{}});
      case '/api/lib/stats': return send({ok:true,tracks:tracks.length,albums:albums.length,scanning:false,roots:['D:/Artwork fixture']});
      case '/api/lib/search': return send({ok:true,tracks,hasMore:false});
      case '/api/lib/albums': return send({ok:true,albums:albums.map(a=>a.k==='a'&&available('a',520)?{...a,cv:true,cvPending:false,cvUrl:'/api/lib/cover?k=a&v=red'}:a)});
      case '/api/lib/album': {
        const a=albums.find(a=>a.k===q('k'));
        if(!a) return setTimeout(()=>send({ok:false,error:'测试专辑不可访问'}),500);
        return setTimeout(()=>send({...a,ok:true,tracks:tracks.slice(a.k==='b'?1:0,a.k==='b'?2:11)}),a.k==='a'?500:100);
      }
      case '/api/lib/cover/observe': return batch('k',key=>({
        key,state:key==='b'?'ready':key==='a'||key==='far'?state(key,520):'missing',
        url:key==='a'?'/api/lib/cover?k=a&v=red':key==='b'?'/api/lib/cover?k=b&v=blue':key==='far'?'/api/lib/cover?k=far&v=violet':''
      }));
      case '/api/lib/cover/prefetch': first.set('a',first.get('a')||now());return send({ok:true,queued:1,running:!available('a',520)});
      case '/api/lib/cover/progress': return send({ok:true,running:!available('a',520),done:available('a',520)?1:0,total:1,hit:available('a',520)?1:0});
      case '/api/lib/cover': return image(q('k')==='b'||available(q('k'),520)?q('k'):'');
      case '/api/artist/images/observe': return batch('names',key=>({
        key,state:key==='00 A 乐团'?state(key,personDelay):key==='01 B 乐团'&&secondArtistAvailable?'ready':'missing',
        url:key==='00 A 乐团'||(key==='01 B 乐团'&&secondArtistAvailable)?'/api/artist/image?name='+encodeURIComponent(key)+'&v=portrait':''
      }));
      case '/api/artist/prefetch': first.set('00 A 乐团',first.get('00 A 乐团')||now());return send({ok:true,queued:1,running:true});
      case '/api/artist/image': return image(q('name')==='00 A 乐团'&&available('00 A 乐团',personDelay)?'person':q('name')==='01 B 乐团'&&secondArtistAvailable?'far':'');
      case '/api/cover/observe': {
        const owned=q('file')===tracks[0].path;
        const cue=q('cue'), ready=owned&&state(q('file')+(cue||''),650)==='ready';
        return delayed('observe',()=>send({ok:true,pending:owned&&!ready,hasCover:ready,retryAfterMs:500,
          coverUrl:ready?'/api/cover?file='+encodeURIComponent(q('file'))+(cue?'&cue='+cue:'')+'&v=amber':''}));
      }
      case '/api/cover': return image(q('file')===tracks[0].path&&available(q('file')+(q('cue')||''),650)?q('cue')?'b':'track':'');
      case '/api/entity/knowledge': return setTimeout(()=>send({ok:true,materials:[{kind:'biography',text:'可见的艺人简介',title:'资料',source:'fixture',url:''}]}),2300);
      case '/api/queue': return send({ok:true,items:[],cues:[],index:0,repeat:0,mode:0});
      case '/favicon.ico': return send('','text/plain',204);
    }
    send({ok:true,items:[],albums:[],tracks:[],roots:[],filters:[],configured:false});
  });
});
const wait=ms=>new Promise(r=>setTimeout(r,ms));
let ws, seq=0;
const calls=new Map(), jsErrors=[], checks=[];
function cdp(method,params={}){return new Promise((resolve,reject)=>{const id=++seq;calls.set(id,{resolve,reject});ws.send(JSON.stringify({id,method,params}));});}
async function evalJs(expression){
  const result=await cdp('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});
  if(result.exceptionDetails) throw Error(JSON.stringify(result.exceptionDetails));
  return result.result.value;
}
async function until(expression, ms=5000){
  const at=now();
  do{if(await evalJs(expression))return now()-at;await wait(45);}while(now()-at<ms);
  return null;
}
function check(name, ok, info){checks.push({name,ok:!!ok,info});console.log((ok?'PASS ':'FAIL ')+name+(info===undefined?'':' '+JSON.stringify(info)));}
async function shot(name){
  const snap=await cdp('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
  fs.writeFileSync(file(name+'.png'),Buffer.from(snap.data,'base64'));
}
const loaded=selector=>'(()=>{const im=document.querySelector('+JSON.stringify(selector)+');return im?.naturalWidth===64&&getComputedStyle(im).visibility==="visible"&&getComputedStyle(im).display!=="none";})()';
const albumImg=key=>'#list img[data-album-key="'+key+'"]';
const nav=view=>evalJs('document.querySelector(".side .nav[data-v='+view+']").click()');
const openCard=i=>evalJs('document.querySelector("#list .card[data-i=\\\"'+i+'\\\"]").click()');
async function photograph(target, selector){
  const ms=await until(loaded(selector),3600);
  check(target, ms!==null, {ms});
  if(ms!==null) await shot(target);
}
(async()=>{
  try{
    await new Promise(r=>server.listen(0,'127.0.0.1',r));
    const base='http://127.0.0.1:'+server.address().port;
    const edge='C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
    cp.spawn(edge,['--headless=new','--disable-gpu','--disable-background-networking','--no-first-run','--user-data-dir='+file('edge'),'--remote-debugging-port=0','--window-size=1400,1000','about:blank'],{windowsHide:true,stdio:'ignore'});
    for(let i=0;i<140&&!fs.existsSync(file('edge/DevToolsActivePort'));i++) await wait(70);
    const dp=fs.readFileSync(file('edge/DevToolsActivePort'),'utf8').split(/\r?\n/)[0];
    const targets=await(await fetch('http://127.0.0.1:'+dp+'/json/list')).json();
    ws=new WebSocket(targets.find(t=>t.type==='page').webSocketDebuggerUrl);
    await new Promise((r,j)=>{ws.onopen=r;ws.onerror=j;});
    ws.onmessage=e=>{
      const m=JSON.parse(e.data);
      if(m.id&&calls.has(m.id)){const call=calls.get(m.id);calls.delete(m.id);m.error?call.reject(Error(JSON.stringify(m.error))):call.resolve(m.result);}
      else if(m.method==='Runtime.exceptionThrown')jsErrors.push(m.params.exceptionDetails);
      else if(m.method==='Fetch.requestPaused') {
        const p=m.params;
        if(p.request.url.startsWith(base+'/')) cdp('Fetch.continueRequest',{requestId:p.requestId}).catch(()=>{});
        else cdp('Fetch.fulfillRequest',{requestId:p.requestId,responseCode:403,body:''}).catch(()=>{});
      }
    };
    await cdp('Runtime.enable'); await cdp('Page.enable');
    await cdp('Fetch.enable',{patterns:[{urlPattern:'*',requestStage:'Request'}]});
    await cdp('Page.addScriptToEvaluateOnNewDocument',{source:"localStorage.setItem('rta-quickstart-seen','1');"});
    await cdp('Page.navigate',{url:base});
    if(await until('window.S&&PLAYBACK_SETTINGS.ready&&document.querySelector(".side .nav[data-v=albums]")',12000)===null)throw Error('Real frontend did not initialize');
    await nav('albums');
    check('wall-text-before-cold-art',await until("document.querySelector('#list')?.textContent.includes('云盘专辑甲')",550)!==null);
    await photograph('wall-cold',albumImg('a'));
    await photograph('wall-warm',albumImg('b'));
    check('album-distinct-pixels',await evalJs('(()=>{let c=document.createElement("canvas"),x=c.getContext("2d");return ["a","b"].map(k=>{let i=document.querySelector(\'img[data-album-key="\'+k+\'"]\');if(!i?.naturalWidth)return "";x.drawImage(i,0,0);return Array.from(x.getImageData(0,0,1,1).data).join(",")}).join("/")})()')==='189,48,64,255/34,112,160,255');
    check('wall-offscreen-not-requested',!first.has('far'));
    const initialList=hits.filter(x=>x.route==='/api/lib/albums').length;
    await wait(2150);
    check('no-catalog-poll-for-art',hits.filter(x=>x.route==='/api/lib/albums').length===initialList);
    check('no-png-fetch-for-missing-album',!hits.some(x=>x.route==='/api/lib/cover'&&x.query.includes('k=missing')));
    await evalJs('(()=>{let m=document.querySelector(".main");m.scrollTop=m.scrollHeight})()');
    await wait(130);
    await evalJs('(()=>{let m=document.querySelector(".main");m.scrollTop=m.scrollHeight})()');
    await wait(130);
    await evalJs('(()=>{let m=document.querySelector(".main");m.scrollTop=m.scrollHeight})()');
    await photograph('wall-scrolled',albumImg('far'));
    await nav('tracks');
    check('track-list-text',await until("document.querySelector('#trackListRows')?.textContent.includes('云端歌曲 0')",850)!==null);
    await photograph('cloud-track','#trackListRows .trow:first-child img');
    check('same-file-cue-artwork-has-its-own-image',await until(loaded('#trackListRows .trow:nth-child(2) img')+'&&document.querySelector("#trackListRows .trow:nth-child(2) img").src.includes("cue=12.5")')!==null);
    check('track-offscreen-not-observed',!hits.some(x=>x.route==='/api/cover/observe'&&decodeURIComponent(x.query).includes('/89.flac')));
    await nav('albums'); await until('document.querySelector("#list .card[data-i]")',1500);
    await openCard(1);
    check('album-detail-rows',await until("document.querySelector('.ahead h1')?.textContent==='云盘专辑乙'&&document.querySelector('#list .trow')",1200)!==null);
    await photograph('album-detail','#list .ahead img');
    await evalJs("openAlbum('a');openAlbum('missing-request')");
    check('album-error-retry',await until("document.querySelector('#list')?.textContent.includes('测试专辑不可访问') && document.querySelector('#list button')",1400)!==null);
    await nav('artists');
    check('artist-wall-text',await until("document.querySelector('#list .card[data-a^=\\\"00 A 乐团\\\"]')",1300)!==null);
    const artistCard='#list .card[data-a="00 A 乐团"]';
    check('confirmed-artist-aliases-share-one-card',await evalJs('document.querySelector('+JSON.stringify(artistCard)+')?.textContent.includes("2 张专辑")'));
    await evalJs('document.querySelector('+JSON.stringify(artistCard.replace('[data-a=','[data-a^='))+')?.click()');
    const hero='#list .artist-head img';
    check('artist-header-before-knowledge',await until("document.querySelector('.artist-head h1')?.textContent==='00 A 乐团'&&!document.querySelector('#bioBox')",400)!==null);
    await evalJs('window.fixtureHero=document.querySelector('+JSON.stringify(hero)+')');
    await photograph('artist-portrait',hero);
    check('stable-portrait-after-knowledge',await until("document.querySelector('#bioBox')?.textContent.includes('可见的艺人简介')")!==null&&await evalJs('window.fixtureHero===document.querySelector('+JSON.stringify(hero)+')'));
    await shot('artist-profile');
    await nav('artists');
    await photograph('artist-wall-warm',artistCard+' img');
    check('no-404-storm',hits.filter(x=>x.route==='/api/artist/image'&&decodeURIComponent(x.query).includes('01 B 乐团')).length===0);
    secondArtistAvailable=true;
    if(await until('document.querySelector("#artProgWrap button")?.hidden===false',2200)!==null) await evalJs('document.querySelector("#artProgWrap button").click()');
    check('manual-artist-retry-resolves-visible-miss',await until(loaded('#list .card[data-a="01 B 乐团"] img'))!==null);
    check('artwork-concurrency-bounded',peakImages<=2&&peakObserve<=2,{peakImages,peakObserve});
    check('no-audio-requests',!hits.some(x=>/^\/api\/(play|lib\/play|skip|pause)$/.test(x.route)));
    check('no-script-errors',jsErrors.length===0,jsErrors.map(e=>e.text));
  }finally{
    fs.writeFileSync(file('results.json'),JSON.stringify({checks,hits,jsErrors},null,2));
    console.log(out);
    if(ws?.readyState===WebSocket.OPEN){ws.send(JSON.stringify({id:++seq,method:'Browser.close'}));await wait(250);ws.close();}
    await new Promise(r=>{server.close(r);server.closeAllConnections();});
  }
  process.exitCode=checks.some(x=>!x.ok)?1:0;
})().catch(error=>{console.error(error);process.exitCode=1;});
