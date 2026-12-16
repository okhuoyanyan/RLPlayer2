// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const root = path.resolve(__dirname,'..');
const header = fs.readFileSync(path.join(root,'src/net/ui_queue_drawer.h'),'utf8');
const core = fs.readFileSync(path.join(root,'src/net/ui_script.h'),'utf8');
const script = header.split('R"QDRAW(')[1].split(')QDRAW"')[0];
const calls = [];
const transfer = () => ({
  items: new Map(),
  setData(type,value) {this.items.set(type,value);},
  getData(type) {return this.items.get(type)||'';}
});
const context = vm.createContext({
  URLSearchParams,
  enqueueAlbum:key=>calls.push(['album',key]),
  addPathCue:(key,cs,ce)=>calls.push(['track',key,cs,ce]),
  apiAct:(url,body)=>{calls.push(['artist',url,body.toString()]);return Promise.resolve({ok:true});},
  apiGetRaw:async url=>{
    calls.push(['meta',url]);
    const start=Number(url.split('from=')[1]);
    return {ok:true,offset:start,items:queue.items.slice(start,start+32),cues:queue.cues.slice(start,start+32),
      metas:Array.from({length:32},()=>({t:'识别曲目',a:'音乐家',al:'专辑',d:1}))};
  },
  loadQ(){}, toast(){}, t:s=>s,
  requestAnimationFrame:()=>1
});
vm.runInContext(script,context);
const {QDRAW,bindLibraryDrag,enqueueLibraryDrop,queueDrawerAccept,queueDrawerMeta}=context;
const queue={items:Array.from({length:2000},(_,i)=>'D:/private/'+i+'.wav'),cues:Array.from({length:2000},()=>[-1,-1]),index:0};
function start(item) {
  const image = {draggable:true};
  const element = {closest:()=>null,querySelectorAll:()=>[image]};
  bindLibraryDrag(element,item);
  assert(element.draggable && !image.draggable);
  const dataTransfer=transfer();
  element.ondragstart({target:element,dataTransfer});
  return dataTransfer;
}
(async()=>{
  assert.match(core,/bindLibraryDrag\(e,\{type:'album'/);
  assert.match(core,/bindLibraryDrag\(e,\{type:'artist'/);
  var picked=start({type:'album',key:'唱片 A & Live'});
  assert.equal(enqueueLibraryDrop(picked),true);
  assert.equal(enqueueLibraryDrop(picked),false);
  picked=start({type:'artist',key:'艺术家 & 朋友'});
  assert.equal(enqueueLibraryDrop(picked),true);
  assert.equal(enqueueLibraryDrop(transfer()),false);
  picked=start({type:'track',key:'D:/private/cue.wav',cs:4,ce:8});
  assert.equal(enqueueLibraryDrop(picked),true);
  assert.deepEqual(calls.slice(0,3),[
    ['album','唱片 A & Live'],
    ['artist','/api/lib/enqueue?artist='+encodeURIComponent('艺术家 & 朋友'),''],
    ['track','D:/private/cue.wav',4,8]
  ]);
  queueDrawerAccept(queue);
  queueDrawerMeta(queue,32);
  queueDrawerMeta(queue,32);
  await new Promise(setImmediate);
  assert.deepEqual(calls.filter(x=>x[0]==='meta'),[['meta','/api/queue?meta=1&from=32']]);
  assert.equal(QDRAW.chunks.get(32).length,32);
  assert.equal(QDRAW.chunks.size,1);
  console.log('Queue drawer: typed one-use drops and bounded metadata passed');
})().catch(error=>{console.error(error);process.exitCode=1;});
