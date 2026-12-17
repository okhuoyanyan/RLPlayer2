// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const root = path.resolve(__dirname, '..');
const header = fs.readFileSync(path.join(root, 'src/net/ui_cloud_library.h'), 'utf8');
const core = fs.readFileSync(path.join(root, 'src/net/ui_script.h'), 'utf8');
const start = core.indexOf('var cloudListRequest = 0;');
const browse = core.slice(core.indexOf('/* ---------------- 浏览位置 ---------------- */'),
  core.indexOf('/* ---------------- 专辑视图 ---------------- */'));
const folders = core.slice(core.indexOf('/* ---------------- 文件夹 ---------------- */'),
  core.indexOf('/* ---------------- 最近播放 ---------------- */'));
const combined = header.split('R"CLCJS(')[1].split(')CLCJS"')[0] + browse + folders + core.slice(start,
  core.indexOf('/* ---------------- 流媒体 ---------------- */', start));

function fixture(initialAccounts, providers = [], connection = () => ({ok:true,status:'connected',accountId:'A'})) {
  const ids = new Map();
  const actions = [];
  const accounts = structuredClone(initialAccounts);
  const children = [{name:'目录 & 测试',rel:'目录 & 测试',is_dir:true},{name:'夜.wav',rel:'夜.wav',is_dir:false}];
  let failed = false, expired = false, listingOverride = null, saveFailure = '', generation;
  let pickerMarkup = '', pickerDraws = 0;
  const picker = {
    get innerHTML(){ return pickerMarkup; },
    set innerHTML(markup){ pickerMarkup = markup; ++pickerDraws; parseRows(this,'picker'); },
    querySelector(selector){ return findControl(this,'picker',selector); },
    querySelectorAll(selector) {
      if (selector === '[data-folder-row]') return this.rows || [];
      if (selector === '[data-cloud-pick]') return (this.rows || []).map(row=>row.check).filter(Boolean);
      if (selector === '[data-cloud-remove]') return [...(node('cloudPickerChoices').innerHTML || '').matchAll(/data-cloud-remove=(\d+)/g)]
        .map(([,index])=>Object.assign(node(+index ? 'remove-'+index : 'remove'),{dataset:{cloudRemove:index}}));
      return [];
    }
  };
  const actionPanel = {innerHTML:''};
  const grantChoices = {innerHTML:''};
  let hostMarkup = '';
  const host = {get innerHTML(){return hostMarkup;},set innerHTML(markup){
    hostMarkup = markup;
    if (markup.includes('id=cloudGrantProvider')) ids.delete('cloudGrantProvider');
    parseRows(this,'host');
  },closest(){return null;},querySelector(selector){return findControl(this,'host',selector);},querySelectorAll(selector){
    if (selector === '[data-folder-row]') return this.rows || [];
    if (selector==='[name=cloudVendor]') return providers.filter(p=>p.id!=='local' && p.id!=='webdav')
      .map((_,i)=>Object.assign(node('vendor'+i),{value:String(i)}));
    if (selector === '[data-cloud-relogin]') return [...this.innerHTML.matchAll(/data-cloud-relogin=(\d+)/g)]
      .map((match)=>Object.assign(node('relogin-'+match[1]),{getAttribute:()=>match[1]}));
    if (selector === '[data-openlist-root]') return [...this.innerHTML.matchAll(/data-openlist-root=(\d+)/g)]
      .map((match)=>Object.assign(node('openlist-root-'+match[1]),{getAttribute:()=>match[1]}));
    if (selector === '[data-openlist-choice]') return [...this.innerHTML.matchAll(/data-openlist-choice=(\d+)/g)]
      .map(([,index])=>Object.assign(node('openlist-choice-'+index),{dataset:{openlistChoice:index}}));
    return [];
  }};
  function findControl(panel, namespace, selector) {
    const match = selector.match(/^\[data-folder-(prev|next|queue|more)\]$/);
    if (match) return panel.controls && panel.controls[match[1]];
    const check = selector.match(/^\[data-folder-row="(\d+)"\] \[data-folder-check\]$/);
    if (check) return panel.rows.find(row=>row.dataset.folderRow===check[1])?.check;
    return null;
  }
  function parseRows(panel, namespace) {
    panel.controls = {};
    for (const control of Object.values(panel.oldControls || {})) control.isConnected = false;
    for (const [,key,disabled] of panel.innerHTML.matchAll(/data-folder-(prev|next|queue|more)( disabled)?(?=>)/g)) {
      panel.controls[key] = Object.assign(node(namespace+'-'+key),{disabled:!!disabled,isConnected:true});
    }
    panel.oldControls = panel.controls;
    panel.rows = [...panel.innerHTML.matchAll(/data-folder-row=(\d+)>([\s\S]*?)<\/div>/g)].map(([,index,markup])=>{
      const checkMarkup = markup.match(/<input [^>]*data-folder-check[^>]*>/)?.[0];
      const checkId = namespace==='picker' ? (+index===0 ? 'dir' : +index===1 ? 'track' : 'picker-check-'+index) : 'host-check-'+index;
      const check = checkMarkup ? Object.assign(node(checkId),{
        dataset:{cloudPick:index},checked:/ checked(?: |>|$)/.test(checkMarkup),disabled:/ disabled(?: |>|$)/.test(checkMarkup)}) : null;
      const openId = namespace==='picker' && +index===0 ? 'open-dir' : namespace+'-open-'+index;
      const open = /data-folder-open\b/.test(markup) ? node(openId) : null;
      return Object.assign(node(namespace+'-row-'+index),{check,open,dataset:{folderRow:index},
        querySelector(selector){return selector==='[data-folder-check]' ? check : open;}});
    });
  }
  function node(id) {
    if (!ids.has(id)) ids.set(id, {value:'',focus(){},setAttribute(key,value){this[key]=value;},querySelectorAll(){return [];}});
    return ids.get(id);
  }
  function element(id) {
    if (id === 'list') return host;
    if (id === 'cnt') return node(id);
    if (id === 'cloudLibraryUpdated') return node(id);
    if (id === 'cloudLibraryPicker') return picker;
    if (id === 'cloudGrantChoice') return host.innerHTML.includes('id=cloudGrantChoice') ? grantChoices : null;
    if (id === 'cloudConnectActions') return host.innerHTML.includes('id=cloudConnectActions') ? actionPanel : null;
    if (id === 'cloudGrantProvider') {
      const markup = host.innerHTML.match(/<select id=cloudGrantProvider>([^]*?)<\/select>/)?.[1];
      if (markup === undefined) return null;
      const select = node(id);
      select.options = [...markup.matchAll(/<option value="([^"]*)">/g)].map(([,value])=>({value}));
      return select;
    }
    const idMarker = new RegExp('id=' + id + '(?:[ >])');
    return [picker,host,actionPanel,grantChoices].some(panel=>idMarker.test(panel.innerHTML)) ? node(id) : null;
  }
  const events = new Map();
  const input = {addEventListener(name, handler) { events.set(name,handler); }};
  const context = vm.createContext({
    S:{view:'cloud'},D:element,WV:null,URLSearchParams,AbortController,TextDecoder,atob,window:input,
    document:{...input,activeElement:null},
    head(_title,subtitle){host.subtitle=subtitle;},toast(){},setTimeout,clearTimeout,searchTimer:0,updateSearchClearBtn(){},
    esc:text=>String(text).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('"','&quot;'),
    t:id=>id,tf:(id,values)=>id.replace(/\{(\d+)\}/g,(_,i)=>String(values[i])),
    RL_DROP_EXT:{wav:1},rlDropExt:name=>name.split('.').at(-1),loadQ(){},SEP:'\\',base:p=>p.replace(/[\\/]+$/,''),
    nam:p=>p.split(/[\\/]/).at(-1),join:(a,b)=>a.replace(/[\\/]+$/,'')+'\\'+b,
    api(url){if (url.startsWith('/api/files?')) return Promise.resolve({ok:true,dir:'C:\\Users',dirs:[],files:[]});
      throw Error('unexpected play');},
    apiGetRaw(url, timeout){
      actions.push(['GET',url]);
      if (url.includes('accountId=cloud%3Amount%3A1&path=') && url.endsWith('&path=')) assert.equal(timeout,70000);
      if (url === '/api/cloudcore/library') return failed ? Promise.reject(Error('回环读取失败')) :
        Promise.resolve({ok:true,generation,accounts:structuredClone(accounts),busy:accounts.some(a=>a.status==='running')});
      if (url === '/api/cloudcore/providers') return Promise.resolve({providers});
      if (url === '/api/lib/stats') return Promise.resolve({ok:true,
        roots:['C:\\Users\\Administrator\\Music','c:/users/administrator/music/','C:\\Users\\Public\\Music'],
        personalMusicRoot:'C:\\Users\\Administrator\\Music',publicMusicRoot:'C:\\Users\\Public\\Music'});
      if (url.startsWith('/api/files?')) {
        const dir = new URLSearchParams(url.split('?')[1]).get('dir');
        return Promise.resolve({ok:true,dir,dirs:['子目录'],files:['一.wav','二.wav','三.wav']});
      }
      if (expired && url.startsWith('/api/cloudcore/list?')) return Promise.resolve({ok:false,
        code:'openlist_reauth_required',error:'OpenList 登录已失效，请重新登录'});
      if (listingOverride && url.startsWith('/api/cloudcore/list?')) {
        const value = listingOverride(new URLSearchParams(url.split('?')[1]));
        if (value) return Promise.resolve(value);
      }
      const nested=new URLSearchParams(url.split('?')[1]).has('path') && !!new URLSearchParams(url.split('?')[1]).get('path');
      return Promise.resolve({ok:true,items:nested ? [
        {name:'夜.wav',rel:'目录 & 测试/夜.wav',is_dir:false},
        {name:'月.wav',rel:'目录 & 测试/月.wav',is_dir:false}
      ] : children});
    },
    apiRaw(url,params){actions.push(['POST',url,Object.fromEntries(params)]);return Promise.resolve(connection(url,params));},
    async fetch(url, options) {
      actions.push([options.method,url,Object.fromEntries(options.body)]);
      const result = await connection(url, options.body);
      return {json:()=>Promise.resolve(result)};
    },
    async apiAct(url, params) {
      actions.push(['POST',url,params ? Object.fromEntries(params) : {}]);
      if (url.endsWith('/selection')) {
        if (saveFailure) return {ok:false,error:saveFailure};
        const a=accounts.find(current=>current.id===params.get('accountId'));
        for (const {path,kind,selected} of JSON.parse(params.get('paths'))) {
          a.selections=a.selections.filter(item=>item.path!==path || item.kind!==kind);
          if (selected) a.selections.push({path,kind});
        }
      }
      if (url.startsWith('/api/cloudcore/prepare')) return {ok:true,path:'rlcloud://safe/sample.wav'};
      return {ok:true};
    }
  });
  vm.runInContext(combined,context);
  return {host,picker,node,context,actions,accounts,events,pickerDraws:()=>pickerDraws,
    fail(){failed=true;},expire(value){expired=value;},setListing(fn){listingOverride=fn;},
    failSave(value){saveFailure=value;},setGeneration(value){generation=value;}};
}

const click = (shiftKey = false, detail = 1, control = false) => ({
  shiftKey,detail,target:{closest:()=>control},preventDefault(){this.prevented=true;}
});
function side(ui, button) {
  const down={...click(),button}, release={...click(),button};
  ui.events.get('mousedown')(down);
  ui.events.get('auxclick')(release);
  assert.equal(down.prevented,true);
  assert.equal(release.prevented,true);
}

const idle=()=>new Promise(setImmediate);
const publicGrant = (id,label,issuer, aliases=[issuer], access=null, regions=[]) => ({
  id,label,openListInstance:true,defaultMode:'openlistGrant',openListGrantUrl:'https://api.oplist.org/',
  openListGrant:{url:'https://api.oplist.org/',issuer,aliases,regions,
    inputs:[{id:'refresh_token',required:true},...(access === null ? [] : [{id:'access_token',required:access}]),
      ...(regions.length ? [{id:'region',required:false}] : [])]}
});
function typeToken(input,value) {
  input.onbeforeinput?.();
  input.value = value;
  input.oninput();
}
async function checkTrackPagination() {
  const start=core.indexOf('var trackListRequest = 0');
  const end=core.indexOf('function bindTrackRow', start);
  const calls=[];
  let finishOld;
  const heads=[];
  const context=vm.createContext({
    S:{},D:id=>id==='list' ? {closest:()=>null} : null,head(title,sub){heads.push([title,sub]);},
    tf:(id,args)=>args?id.replace('{0}',args[0]):id,t:id=>id,esc:id=>id,URLSearchParams,clearTimeout,searchTimer:0,updateSearchClearBtn(){},
    renderTracksView(){},renderPanelError(view,retry,error){throw error;},
    api(url){
      const query=new URLSearchParams(url.split('?')[1]);
      calls.push(Object.fromEntries(query));
      if(query.get('q')==='older') return new Promise(resolve=>{finishOld=resolve;});
      const offset=+query.get('offset');
      assert.equal(query.get('limit'),'300');
      return Promise.resolve(offset ? {ok:true,total:301,hasMore:false,nextOffset:null,tracks:[{title:'301 云歌',source:'cloud'}]} :
        {ok:true,total:301,hasMore:true,nextOffset:300,tracks:Array.from({length:300},(_,i)=>({title:String(i+1),source:'local'}))});
    }
  });
  vm.runInContext(browse + core.slice(start,end),context);
  const old=vm.runInContext('loadTracks("older")',context);
  await vm.runInContext('loadTracks("newer")',context);
  assert.equal(context.S.currentTracks.length,300);
  assert.equal(context.S.trackPagination.total,301);
  await vm.runInContext('loadTrackPage(S.trackPagination)',context);
  assert.equal(context.S.currentTracks.length,301);
  assert.equal(context.S.currentTracks.at(-1).title,'301 云歌');
  assert.equal(context.S.trackVisibleCount,301);
  assert.equal(context.S.trackPagination.next,null);
  finishOld({ok:true,hasMore:false,tracks:[{title:'旧查询'}]});
  await old;
  assert.equal(context.S.currentTracks.at(-1).title,'301 云歌');
  assert(calls.some(query=>query.q==='newer' && query.offset==='300'));
  assert.match(core,/id=trackLoadMore/);
  assert.match(core,/loadTrackPage\(page\)/);
  assert.match(core,/IntersectionObserver/);
}
(async()=>{
  await checkTrackPagination();
  const locations = fixture([
    {id:'baidu-account',label:'百度收藏',provider:'baidu',selections:[{path:'古典 & 爵士',kind:'directory'},{path:'夜.wav',kind:'file'}]},
    {id:'another-drive',label:'独立音乐',provider:'115',selections:[{path:'自己的歌.wav',kind:'file'}]},
    {id:'empty-drive',label:'未选择网盘',provider:'123',selections:[]}
  ]);
  await locations.context.loadFiles('');
  assert.match(locations.host.innerHTML,/我的音乐/);
  assert.match(locations.host.innerHTML,/公共音乐/);
  assert.match(locations.host.innerHTML,/C:\\Users\\Administrator\\Music/);
  assert.doesNotMatch(locations.host.innerHTML,/c:\/users\/administrator\/music\//);
  assert.match(locations.host.innerHTML,/百度收藏/);
  assert.match(locations.host.innerHTML,/独立音乐/);
  assert.doesNotMatch(locations.host.innerHTML,/未选择网盘/);
  const rootRows = locations.host.rows;
  rootRows[2].onclick(click());
  assert.match(locations.host.innerHTML,/独立音乐/);
  rootRows[2].ondblclick(click(false,2));
  await idle();
  assert.match(locations.host.innerHTML,/古典 &amp; 爵士/);
  assert.match(locations.host.innerHTML,/夜.wav/);
  assert.doesNotMatch(locations.host.innerHTML,/自己的歌.wav/);
  assert(!locations.actions.some(action=>action[1].startsWith('/api/cloudcore/list?')));
  const bigPath='古典 & 爵士';
  const bigItems=Array.from({length:30000},(_,i)=>({name:'音乐 '+(i+1)+'.wav',
    rel:bigPath+'/音乐 '+(i+1)+'.wav',is_dir:false}));
  locations.setListing(query=>query.get('path')===bigPath ? {ok:true,items:bigItems} : null);
  locations.host.rows[0].ondblclick(click(false,2));
  await idle();
  assert.equal(locations.host.rows.length,300);
  assert.match(locations.host.innerHTML,/第 1–300 项，共 30000 项/);
  assert.match(locations.host.innerHTML,/音乐 300.wav/);
  assert.doesNotMatch(locations.host.innerHTML,/音乐 301.wav/);
  for (let page=1;page<100;++page) locations.node('host-next').onclick();
  assert.equal(locations.host.rows.length,300);
  assert.match(locations.host.innerHTML,/音乐 30000.wav/);
  locations.host.rows[297].onclick(click());
  locations.host.rows[299].onclick(click(true));
  assert.equal(locations.node('host-queue').textContent,'所选 3 首加入队列');
  assert.equal(locations.host.rows[299].check.checked,true);
  locations.host.rows[299].ondblclick(click(false,2));
  assert(!locations.actions.some(action=>action[0]==='POST'));
  side(locations,3);
  await idle();
  assert.match(locations.host.innerHTML,/夜.wav/);
  side(locations,4);
  await idle();
  assert.match(locations.host.innerHTML,/第 29701–30000 项/);
  assert.equal(locations.host.rows[299].check.checked,true);
  side(locations,3);
  await idle();
  side(locations,3);
  await idle();
  locations.host.rows[0].open.onclick(click(false,0,true)); // Native Enter/Space button activation.
  await idle();
  assert.match(locations.host.innerHTML,/子目录/);
  locations.host.rows[1].onclick(click());
  locations.host.rows[3].onclick(click(true));
  assert.equal(locations.node('host-queue').textContent,'所选 3 首加入队列');
  locations.host.rows[0].ondblclick(click(false,2));
  await idle();
  assert.match(locations.host.subtitle,/子目录/);
  side(locations,3);
  await idle();
  assert.equal(locations.host.rows[3].check.checked,true);
  assert(!locations.actions.some(action=>action[0]==='POST'));

  const range = fixture([
    {id:'big',provider:'baidu',label:'大型网盘',status:'running',trackCount:8,selections:[]},
    {id:'keep',provider:'115',label:'另一个网盘',selections:[{path:'保留.wav',kind:'file'}]}
  ]);
  const timersForRange = [];
  range.context.setTimeout = (callback,ms)=>{ if (ms===1300) timersForRange.push(callback); };
  range.setListing(query=>({ok:true,items:query.get('path') ? [] :
    [{name:'选中目录',rel:'选中目录',is_dir:true}].concat(bigItems.map(item=>({...item,rel:item.name})))}));
  range.context.cloudLibraryManage('big');
  await idle();
  assert.equal(range.picker.rows.length,300);
  assert.match(range.picker.innerHTML,/第 1–300 项，共 30001 项/);
  range.picker.rows[0].onclick(click());
  assert.equal(range.picker.rows[0].check.checked,false);
  range.node('picker-next').onclick();
  range.picker.rows[0].onclick(click(true));
  assert.equal(range.node('cloudPickerChosenCount').textContent,'已选来源 301 项');
  let check = range.picker.rows[0].check;
  const oldPickerDraws = range.pickerDraws();
  range.accounts[0].progress={phase:'scanning',directoriesScanned:7,tracksFound:12013};
  timersForRange.shift()();
  await idle();
  assert.equal(range.pickerDraws(),oldPickerDraws);
  assert.equal(range.picker.rows[0].check,check);
  assert.equal(check.checked,true);
  assert.match(range.node('cloudPickerStatus').textContent,/7 个文件夹.*12013 首音乐/);
  range.accounts[0].progress={phase:'scanning',scanMode:'recursive',recursivePages:2,tracksFound:1600};
  range.accounts[0].publishedTrackCount=1100;
  timersForRange.shift()();
  await idle();
  assert.equal(range.pickerDraws(),oldPickerDraws);
  assert.equal(range.picker.rows[0].check,check);
  assert.equal(check.checked,true);
  assert.match(range.node('cloudPickerStatus').textContent,/已收到 2 批.*找到 1600 首音乐.*曲库已有 1100 首可查看/);
  assert.doesNotMatch(range.node('cloudPickerStatus').textContent,/检查 0 个文件夹/);
  range.accounts[0].progress={phase:'scanning',scanMode:'directory',recursivePages:2,recursiveFallbacks:1,
    directoriesScanned:8,tracksFound:1800};
  timersForRange.shift()();
  await idle();
  assert.equal(range.pickerDraws(),oldPickerDraws);
  assert.match(range.node('cloudPickerStatus').textContent,/已检查 8 个文件夹.*找到 1800 首音乐.*曲库已有 1100 首可查看/);
  range.accounts[0].status='error';
  range.accounts[0].error='网盘暂时失去连接，旧曲目已保留';
  timersForRange.shift()();
  await idle();
  assert.equal(range.pickerDraws(),oldPickerDraws);
  assert.match(range.node('cloudPickerStatus').textContent,/读取失败.*8 首音乐/);
  assert.equal(range.node('cloudPickerScan').textContent,'重试读取');
  assert.match(range.node('cloudPickerError').textContent,/旧曲目已保留/);
  for (let page=2;page<101;++page) range.node('picker-next').onclick();
  range.picker.rows.at(-1).onclick(click(true));
  assert.match(range.node('cloudPickerNotice').textContent,/最多保存 4096.*上层文件夹/);
  assert.equal(range.node('cloudPickerChosenCount').textContent,'已选来源 301 项');
  check=range.picker.rows.at(-1).check;
  assert.equal(check.checked,false);
  check.checked=true;
  check.onclick(click(false,1,true));
  assert.equal(range.node('cloudPickerChosenCount').textContent,'已选来源 302 项');
  check.checked=false; // Browser applies the tentative second click, then cancels it.
  const secondClick=click(false,2,true);
  check.onclick(secondClick);
  assert.equal(secondClick.prevented,true);
  check.checked=true;
  range.failSave('连接中断，可重试');
  range.node('cloudPickerSave').onclick();
  await idle();
  assert.equal(range.node('cloudPickerChosenCount').textContent,'已选来源 302 项');
  assert.equal(range.node('cloudPickerNotice').textContent,'连接中断，可重试');
  assert.equal(range.accounts[0].selections.length,0);
  range.failSave('');
  range.accounts[0].status='idle';
  range.node('cloudPickerSave').onclick();
  await idle();
  assert.equal(range.accounts[0].selections.length,302);
  assert(range.accounts[0].selections.some(item=>item.path==='选中目录' && item.kind==='directory'));
  assert(range.accounts[0].selections.some(item=>item.path==='音乐 30000.wav'));
  assert.deepEqual(range.accounts[1].selections,[{path:'保留.wav',kind:'file'}]);
  const saved = range.actions.filter(action=>action[1]==='/api/cloudcore/library/selection');
  assert.equal(saved.length,2); // One rejected request, one atomic successful retry.
  assert.equal(JSON.parse(saved[1][2].paths).length,302);

  const remotePages = fixture([{id:'remote',provider:'baidu',label:'分批读取',
    selections:[{path:'连续分页',kind:'directory'}]}]);
  let finishSecond, tries = 0;
  remotePages.setListing(query=>{
    if (query.get('path')!=='连续分页') return {ok:true,items:[{name:'连续分页',rel:'连续分页',is_dir:true}]};
    if (query.get('offset')==='0') return {ok:true,nextOffset:200,items:[
      {name:'先出现.wav',rel:'连续分页/先出现.wav',is_dir:false}
    ]};
    ++tries;
    return new Promise(resolve=>{finishSecond=resolve;});
  });
  await remotePages.context.loadFiles('');
  remotePages.host.rows[2].ondblclick(click(false,2));
  await idle();
  remotePages.host.rows[0].ondblclick(click(false,2));
  await idle();
  assert.match(remotePages.host.innerHTML,/先出现.wav/);
  assert.equal(tries,0);
  let loading = remotePages.node('host-more').onclick();
  assert.equal(tries,1);
  assert.equal(remotePages.node('host-more').disabled,true);
  assert.match(remotePages.host.innerHTML,/先出现.wav/);
  remotePages.host.rows[0].check.checked=true;
  remotePages.host.rows[0].check.onclick(click(false,1,true));
  finishSecond({ok:false,error:'暂时断网'});
  await loading;
  assert.match(remotePages.host.innerHTML,/重试读取下一批.*暂时断网/);
  assert.equal(remotePages.host.rows[0].check.checked,true);
  loading = remotePages.node('host-more').onclick();
  finishSecond({ok:true,items:[{name:'后出现.wav',rel:'连续分页/后出现.wav',is_dir:false}]});
  await loading;
  assert.match(remotePages.host.innerHTML,/后出现.wav/);
  remotePages.host.rows[1].onclick(click(true));
  assert.equal(remotePages.node('host-queue').textContent,'所选 2 首加入队列');

  remotePages.context.cloudLibraryManage('remote');
  await idle();
  remotePages.picker.rows[0].ondblclick(click(false,2));
  await idle();
  assert.match(remotePages.picker.innerHTML,/先出现.wav/);
  const pickerPage = remotePages.node('picker-more').onclick();
  finishSecond({ok:true,items:[{name:'第二批.wav',rel:'连续分页/第二批.wav',is_dir:false}]});
  await pickerPage;
  assert.match(remotePages.picker.innerHTML,/第二批.wav/);
  remotePages.picker.rows[0].onclick(click());
  remotePages.picker.rows[1].onclick(click(true));
  assert.equal(remotePages.node('cloudPickerChosenCount').textContent,'已选来源 3 项');
  side(remotePages,3);
  await idle();
  assert.match(remotePages.picker.innerHTML,/连续分页/);
  side(remotePages,4);
  await idle();
  assert.match(remotePages.picker.innerHTML,/第二批.wav/);
  assert.equal(remotePages.picker.rows[1].check.checked,true);

  const firstBatch = fixture([{id:'study',provider:'baidu',label:'先读入第一批',status:'running',trackCount:0,selections:[]}]);
  const refreshTimers = [], renders = [], queries = [];
  firstBatch.setGeneration(1);
  firstBatch.context.setTimeout = (run,ms)=>refreshTimers.push({run,ms});
  firstBatch.context.renderTracksView = keep=>{
    renders.push(keep);
    firstBatch.context.rlBrowseCommit(firstBatch.context.rlBrowsePage);
  };
  firstBatch.context.renderPanelError = (_view,_retry,error)=>{throw error;};
  let appliedGeneration = 1;
  firstBatch.context.api = url=>{
    const query = Object.fromEntries(new URLSearchParams(url.split('?')[1]));
    queries.push(query);
    return Promise.resolve({ok:true,hasMore:false,cloudGeneration:appliedGeneration,
      tracks:appliedGeneration > 1 ? [{title:'夜曲，第一批',source:'cloud'}] : []});
  };
  vm.runInContext(core.slice(core.indexOf('var trackListRequest = 0'),core.indexOf('function bindTrackRow(')),firstBatch.context);
  firstBatch.context.cloudLibraryHome(false);
  await idle();
  await firstBatch.context.loadTracks('夜曲');
  await idle();
  assert.equal(firstBatch.context.S.currentTracks.length,0);
  firstBatch.setGeneration(2);
  firstBatch.accounts[0].publishedTrackCount=1;
  refreshTimers.find(timer=>timer.ms===1000).run();
  await idle();
  assert.equal(firstBatch.context.S.currentTracks.length,0);
  assert.equal(queries.length,2);
  appliedGeneration=2;
  refreshTimers.find(timer=>timer.ms===600).run();
  await idle();
  assert.equal(firstBatch.context.S.currentTracks[0].title,'夜曲，第一批');
  assert.equal(firstBatch.context.S.tracksQuery,'夜曲');
  assert.equal(renders.at(-1),true);
  assert.equal(firstBatch.accounts[0].status,'running');
  assert.equal(firstBatch.node('cloudLibraryUpdated').hidden,true);
  firstBatch.setGeneration(3);
  firstBatch.accounts[0].status='error';
  firstBatch.accounts[0].publishedTrackCount=2;
  await firstBatch.context.cloudLibraryRead();
  assert.equal(queries.length,3);
  assert.equal(firstBatch.node('cloudLibraryUpdated').hidden,false);
  assert.match(firstBatch.node('cloudLibraryUpdated').textContent,/已读入 2 首网盘音乐/);
  const commercial = ['baidu','xunlei','quark','aliyun','115','123','189','139','onedrive','google'];
  const empty=fixture([],commercial.map(id=>({id,label:id})));
  vm.runInContext('loadCloud("")',empty.context);
  await idle();
  assert.match(empty.host.innerHTML,/添加网盘/);
  assert.doesNotMatch(empty.host.innerHTML,/name=cloudVendor/);
  empty.node('cloudGrantOther').onclick();
  assert.match(empty.host.innerHTML,/选择网盘厂商/);
  assert.equal((empty.host.innerHTML.match(/name=cloudVendor/g)||[]).length,10);
  assert.equal((empty.host.innerHTML.match(/从官网选曲/g)||[]).length,0);
  assert.doesNotMatch(empty.host.innerHTML,/无法浏览网盘/);
  assert.doesNotMatch(header,/openSettingsTab/);
  empty.fail();
  vm.runInContext('cloudLibraryHome()',empty.context);
  await idle();
  assert.match(empty.host.innerHTML,/回环读取失败/);
  assert.match(empty.host.innerHTML,/重试/);

  const elevenSources = fixture([
    ...commercial.map((provider,i)=>({id:'official:'+provider,provider,official:true,trackCount:i===0?1:0})),
    {id:'fixture-local',provider:'local',trackCount:2},
  ], [...commercial,'local','webdav'].map(id=>({id})));
  vm.runInContext('cloudLibraryHome()',elevenSources.context);
  await idle();
  assert.equal(elevenSources.host.subtitle,'3 首音乐');
  assert.equal((elevenSources.host.innerHTML.match(/class=cloud-account-row/g)||[]).length,2);

  const accounts=[
    {id:'A',provider:'one',label:'甲盘',status:'ready',trackCount:2,selections:[],tracks:[]},
    {id:'B',provider:'two',label:'乙盘',status:'error',error:'<认证失效>',authorizationStatus:'required',trackCount:0,selections:[],tracks:[]},
    {id:'official:xunlei',provider:'xunlei',official:true,label:'迅雷官网下载',status:'idle',selections:[],tracks:[]}
  ];
  const connect=fixture(accounts,[{id:'google',label:'Google Drive',managedReadOnlyViaRclone:true}]);
  vm.runInContext('cloudLibraryChooseConnection([{id:"google",label:"Google Drive",managedReadOnlyViaRclone:true}])',connect.context);
  connect.node('vendor0').onchange();
  assert.match(connect.context.D('cloudConnectActions').innerHTML,/通过 rclone 以只读方式访问/);
  connect.node('cloudConnectPrimary').onclick();
  await idle();
  assert.match(connect.host.innerHTML,/选择网盘音乐/);
  assert(connect.actions.some(entry=>entry[1]==='/api/cloudcore/connect/begin' && entry[2].provider==='google' && entry[2].rcloneConsent==='1'));
  assert(connect.actions.some(entry=>entry[0]==='GET' && entry[1].includes('accountId=A')));
  const waiting=fixture(accounts,[{id:'onedrive',label:'OneDrive'}],(endpoint)=>!endpoint.endsWith('/cancel') ?
    {ok:true,status:'waiting',connectionId:'fixture-session',verificationUrl:'http://127.0.0.1:12345/',interval:60} :
    {ok:true,status:'cancelled'});
  const opened=[], timers=[];
  waiting.context.WV={};
  waiting.context.openExternal=url=>opened.push(url);
  waiting.context.setTimeout=fn=>timers.push(fn);
  waiting.context.clearTimeout=()=>{};
  vm.runInContext('cloudLibraryChooseConnection([{id:"onedrive",label:"OneDrive"}])',waiting.context);
  waiting.node('vendor0').onchange();
  waiting.node('cloudConnectPrimary').onclick();
  await idle();
  assert(waiting.actions.some(entry=>entry[1]==='/api/cloudcore/connect/begin' && !('rcloneConsent' in entry[2])));
  assert.match(waiting.context.D('cloudConnectActions').innerHTML,/打开官方授权页/);
  timers.shift()();
  await idle();
  assert(waiting.actions.some(entry=>entry[1]==='/api/cloudcore/connect/poll'));
  assert.deepEqual(opened,['http://127.0.0.1:12345/']);
  waiting.node('cloudConnectStop').onclick();
  await idle();
  assert(waiting.actions.some(entry=>entry[1]==='/api/cloudcore/connect/cancel' && entry[2].connectionId==='fixture-session'));
  assert.doesNotMatch(waiting.host.innerHTML,/选择网盘音乐/);
  const importing=fixture([...accounts,{id:'official:quark',official:true,provider:'quark',label:'夸克官网导入',selections:[]}],
    [{id:'quark',label:'夸克'}]);
  const officialCommands=[];
  importing.context.WV={};
  importing.context.wcmd=cmd=>officialCommands.push(cmd);
  vm.runInContext('cloudLibraryChooseConnection([{id:"quark",label:"夸克",defaultMode:"officialImport",officialWeb:true}])',importing.context);
  importing.node('vendor0').onchange();
  assert.match(importing.context.D('cloudConnectActions').innerHTML,/打开官网并导入/);
  importing.node('cloudConnectOfficial').onclick();
  await idle();
  assert.deepEqual(officialCommands,['cloudweb:quark']);
  assert(importing.actions.every(entry=>entry[0]!=='POST'));
  assert.deepEqual(importing.accounts.slice(0,accounts.length),accounts);
  assert.match(importing.picker.innerHTML,/夸克官网导入/);
  assert.match(importing.picker.innerHTML,/添加已下载音频/);
  assert.doesNotMatch(importing.picker.innerHTML,/授权已完成/);
  const viaBrowser=fixture([{id:'official:189',official:true,provider:'189',label:'天翼云盘导入',selections:[]}],
    [{id:'189',label:'天翼云盘'}]);
  const openedOfficial=[];
  viaBrowser.context.openExternal=url=>openedOfficial.push(url);
  vm.runInContext('cloudLibraryChooseConnection([{id:"189",label:"天翼云盘",defaultMode:"officialImport",officialUrl:"https://cloud.189.cn/"}])',viaBrowser.context);
  viaBrowser.node('vendor0').onchange();
  viaBrowser.node('cloudConnectOfficial').onclick();
  await idle();
  assert.deepEqual(openedOfficial,['https://cloud.189.cn/']);
  assert.match(viaBrowser.picker.innerHTML,/天翼云盘导入/);
  assert.match(viaBrowser.picker.innerHTML,/打开网盘官网/);
  const capabilities = [
    {id:'xunlei',label:'迅雷',defaultMode:'officialImport',openListInstance:true,officialUrl:'https://pan.xunlei.com/'},
    publicGrant('baidu','百度网盘','baiduyun_go',undefined,false),
    publicGrant('115','115 网盘','115cloud_go',undefined,true)
  ];
  const records = [...accounts,{id:'cloud:mount:1',provider:'xunlei',connectionMode:'openlist-instance',
    canRelogin:true,label:'迅雷音乐',selections:[]}];
  let resolveMount;
  const openList=fixture(records,capabilities,()=>new Promise(resolve=>{resolveMount=resolve;}));
  openList.context.providers = capabilities;
  openList.context.openExternal = url=>{opened.push(url);};
  vm.runInContext('cloudLibraryChooseConnection(providers)',openList.context);
  openList.node('vendor0').onchange();
  assert.match(openList.context.D('cloudConnectActions').innerHTML,/id=cloudConnectPrimary type=button>连接已有 OpenList/);
  openList.node('cloudConnectPrimary').onclick();
  assert.match(openList.host.innerHTML,/label>OpenList 服务地址/);
  assert.match(openList.host.innerHTML,/id=cloudOpenListPassword type=password/);
  openList.node('cloudOpenListUrl').value='http://127.0.0.1:5244';
  openList.node('cloudOpenListRoot').value='/迅雷/音乐';
  const submitEvent={preventDefault(){}};
  openList.node('cloudOpenListForm').onsubmit(submitEvent);
  openList.node('cloudOpenListForm').onsubmit(submitEvent);
  assert.equal(openList.actions.length,1);
  assert.deepEqual(openList.actions[0],['POST','/api/cloudcore/connect/openlist',{
    mode:'instance',provider:'xunlei',preview:'1',url:'http://127.0.0.1:5244',root:'/迅雷/音乐',username:'',password:''
  }]);
  resolveMount({ok:false,error:'目录没有读取权限'});
  await idle();
  assert.equal(openList.node('cloudOpenListStatus').textContent,'目录没有读取权限');
  assert.equal(openList.node('cloudOpenListSubmit').disabled,false);
  openList.node('cloudOpenListForm').onsubmit(submitEvent);
  resolveMount({ok:true,previewId:'test-preview-mount',root:'/迅雷/音乐',directories:[{name:'轻音乐',path:'/迅雷/音乐/轻音乐'}]});
  await idle();
  assert.match(openList.host.innerHTML,/轻音乐/);
  openList.node('openlist-root-0').onclick();
  openList.node('openlist-root-0').onclick();
  assert.deepEqual(openList.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'instance',provider:'xunlei',previewId:'test-preview-mount',root:'/迅雷/音乐/轻音乐'
  }]);
  resolveMount({ok:true,status:'connected',accountId:'cloud:mount:1'});
  await idle();
  assert.match(openList.host.innerHTML,/选择网盘音乐/);

  const retained = {path:'目录 & 测试',kind:'directory'};
  const expiredMount = {...records.at(-1),selections:[retained],status:'error',errorCode:'openlist_reauth_required',
    error:'OpenList 登录已失效，请重新登录'};
  const reconnect = fixture([expiredMount],[],()=>({ok:true,status:'connected',accountId:'cloud:mount:1'}));
  reconnect.expire(true);
  vm.runInContext('cloudLibraryHome(false)',reconnect.context);
  await idle();
  assert.match(reconnect.host.innerHTML,/cloud-account-error[^]*data-cloud-relogin/);
  vm.runInContext('loadCloud("目录 & 测试", "cloud:mount:1")',reconnect.context);
  await idle();
  assert.equal(reconnect.node('cloudConnectionSettings').textContent,'重新登录 OpenList');
  reconnect.node('cloudConnectionSettings').onclick();
  assert.match(reconnect.host.innerHTML,/重新登录 OpenList/);
  reconnect.expire(false);
  reconnect.node('cloudOpenListPassword').value='fixture-relogin-password';
  reconnect.node('cloudOpenListForm').onsubmit(submitEvent);
  await idle();
  assert.equal(reconnect.context.S.cpath,'目录 & 测试');
  assert.deepEqual(reconnect.accounts[0].selections,[retained]);
  vm.runInContext('cloudLibraryManage("cloud:mount:1")',reconnect.context);
  await idle();
  reconnect.node('track').dataset={cloudPick:'1'};
  reconnect.node('track').checked=true;
  reconnect.node('track').onclick(click(false,1,true));
  reconnect.expire(true);
  reconnect.node('cloudPickerReload').onclick();
  await idle();
  assert.match(reconnect.picker.innerHTML,/id=cloudPickerRelogin/);
  reconnect.node('cloudPickerRelogin').onclick();
  reconnect.expire(false);
  reconnect.picker.cloudPicker=null;
  reconnect.node('cloudOpenListForm').onsubmit(submitEvent);
  await idle();
  assert.equal(reconnect.node('cloudPickerChosenCount').textContent,'已选来源 2 项');
  assert.deepEqual(reconnect.accounts[0].selections,[retained]);

  const localVendor = {...capabilities[0],openListLocal:true};
  let companionStarts = 0;
  const sidecar = fixture(records,[localVendor],(url, fields)=>url.endsWith('/openlist-local') ?
    fields.get('action')==='start' && (++companionStarts === 1) ? {ok:true,status:'starting'} :
    fields.get('action')!=='stop' ? {ok:true,status:'ready',url:'http://127.0.0.1:62042'} : {ok:true} :
    fields.get('preview')==='1' ? {ok:true,previewId:'test-preview-sidecar',root:'/',directories:[{name:'本机测试网盘',path:'/本机测试网盘'}]} :
    {ok:true,status:'connected',accountId:'cloud:mount:1'});
  const openedSidecar = [];
  const readinessTimers = [];
  sidecar.context.setTimeout = (fn,delay)=>{ if (delay === 1000) readinessTimers.push(fn); };
  sidecar.context.clearTimeout = ()=>{};
  sidecar.context.singleProvider = [localVendor];
  sidecar.context.openExternal = url=>openedSidecar.push(url);
  vm.runInContext('cloudLibraryChooseConnection(singleProvider)',sidecar.context);
  sidecar.node('vendor0').onchange();
  assert.match(sidecar.context.D('cloudConnectActions').innerHTML,/id=cloudConnectPrimary type=button>设置本机 OpenList/);
  assert.match(sidecar.context.D('cloudConnectActions').innerHTML,/连接已有 OpenList/);
  sidecar.node('cloudConnectPrimary').onclick();
  assert.match(sidecar.host.innerHTML,/在网页里创建管理员/);
  assert.equal(sidecar.actions.length,0);
  sidecar.node('cloudOpenListStart').onclick();
  sidecar.node('cloudOpenListStart').onclick();
  await idle();
  assert.deepEqual(sidecar.actions,[['POST','/api/cloudcore/connect/openlist-local',{action:'start'}]]);
  assert.equal(sidecar.node('cloudOpenListManage').disabled,true);
  assert.equal(sidecar.node('cloudOpenListStop').disabled,false);
  assert.match(sidecar.node('cloudOpenListLocalStatus').textContent,/等待本机 OpenList 就绪/);
  readinessTimers.shift()();
  await idle();
  assert.deepEqual(sidecar.actions.at(-1),['POST','/api/cloudcore/connect/openlist-local',{action:'status'}]);
  sidecar.node('cloudOpenListManage').onclick();
  assert.deepEqual(openedSidecar,['http://127.0.0.1:62042']);
  sidecar.node('cloudOpenListStop').onclick();
  await idle();
  assert.equal(sidecar.node('cloudOpenListNext').disabled,true);
  sidecar.node('cloudOpenListStart').onclick();
  await idle();
  sidecar.node('cloudOpenListNext').onclick();
  assert.equal(sidecar.node('cloudOpenListUrl').value,'http://127.0.0.1:62042');
  assert.equal(sidecar.node('cloudOpenListRoot').value,'/');
  sidecar.node('cloudOpenListForm').onsubmit(submitEvent);
  assert.deepEqual(sidecar.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'instance',provider:'xunlei',preview:'1',url:'http://127.0.0.1:62042',root:'/',username:'',password:'',managed:'1'
  }]);
  await idle();
  assert.match(sidecar.host.innerHTML,/本机测试网盘/);
  sidecar.node('cloudOpenListBack').onclick();
  assert.deepEqual(sidecar.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'instance',provider:'xunlei',previewId:'test-preview-sidecar',cancelPreview:'1'
  }]);
  sidecar.node('cloudOpenListForm').onsubmit(submitEvent);
  await idle();
  sidecar.node('cloudOpenListUseRoot').onclick();
  await idle();
  assert.match(sidecar.host.innerHTML,/选择网盘音乐/);
  assert(openList.actions.some(entry=>entry[0]==='GET' && entry[1].includes('accountId=cloud%3Amount%3A1')));

  vm.runInContext('cloudLibraryChooseConnection(providers)',openList.context);
  openList.node('vendor2').onchange();
  assert.match(openList.context.D('cloudConnectActions').innerHTML,/id=cloudConnectPrimary type=button>通过 OpenList 授权/);
  const openingsBeforeGrant = opened.length;
  openList.node('cloudConnectPrimary').onclick();
  assert.deepEqual(opened.slice(openingsBeforeGrant),['https://api.oplist.org/']);
  assert.match(openList.host.innerHTML,/<input[^>]*id=cloudGrantAccess[^>]*type=password/);
  assert.match(openList.host.innerHTML,/<input[^>]*id=cloudGrantRefresh[^>]*type=password/);
  openList.node('cloudGrantOpen').onclick();
  assert.deepEqual(opened.slice(openingsBeforeGrant),['https://api.oplist.org/','https://api.oplist.org/']);
  const requestsBeforeConsent = openList.actions.length;
  openList.node('cloudGrantForm').onsubmit(submitEvent);
  assert.equal(openList.actions.length,requestsBeforeConsent);
  typeToken(openList.node('cloudGrantAccess'),'fixture-acc');
  typeToken(openList.node('cloudGrantRefresh'),'fixture-ref');
  openList.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(openList.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'115',issuer:'115cloud_go',openlistConsent:'1',access_token:'fixture-acc',refresh_token:'fixture-ref'
  }]);
  openList.node('cloudPanelBack').onclick();
  resolveMount({ok:true,status:'connected',accountId:'cloud:mount:1'});
  await idle();
  assert.match(openList.host.innerHTML,/选择网盘厂商/);
  assert.equal(openList.node('vendor2').checked,true);
  openList.node('vendor1').onchange();
  openList.node('cloudConnectPrimary').onclick();
  assert.match(openList.host.innerHTML,/<input[^>]*id=cloudGrantAccess[^>]*autocomplete=off[^>]*spellcheck=false/);
  for (const access of ['  ', '121.synthetic-manual-access']) {
    const manualBaidu = fixture(accounts);
    manualBaidu.context.cloudLibraryOpenList(capabilities[1],'grant',() => {});
    typeToken(manualBaidu.node('cloudGrantAccess'),access);
    typeToken(manualBaidu.node('cloudGrantRefresh'),'122.synthetic-manual-refresh');
    manualBaidu.node('cloudGrantForm').onsubmit(submitEvent);
    assert.deepEqual(manualBaidu.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
      mode:'grant',provider:'baidu',issuer:'baiduyun_go',openlistConsent:'1',refresh_token:'122.synthetic-manual-refresh',
      ...(access.trim() ? {access_token:access} : {})
    }]);
    await idle();
  }

  vm.runInContext('cloudLibraryHome(false)',openList.context);
  await idle();
  assert.equal((openList.host.innerHTML.match(/data-cloud-relogin=/g)||[]).length,1);
  openList.node('relogin-2').onclick();
  assert.match(openList.host.innerHTML,/重新登录 OpenList/);
  assert.doesNotMatch(openList.host.innerHTML,/id=cloudOpenListUrl/);
  openList.node('cloudOpenListPassword').value='test-only-new-password';
  openList.node('cloudOpenListForm').onsubmit(submitEvent);
  assert.deepEqual(openList.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'instance',provider:'xunlei',accountId:'cloud:mount:1',password:'test-only-new-password'
  }]);
  resolveMount({ok:true,status:'connected',accountId:'cloud:mount:1'});
  await idle();
  assert.match(openList.host.innerHTML,/选择网盘音乐/);
  const ui=fixture(accounts);
  vm.runInContext('cloudLibraryHome()',ui.context);
  await idle();
  const wall=ui.host.innerHTML;
  assert.match(wall,/甲盘/);
  assert.match(wall,/2 首音乐/);
  assert.match(wall,/乙盘/);
  assert.match(wall,/需要授权/);
  assert.match(wall,/&lt;认证失效>/);
  assert.doesNotMatch(wall,/迅雷官网下载/);
  assert.equal((wall.match(/浏览文件/g)||[]).length,2);
  const badges=vm.runInContext('sourceBadgeHtml({sourceTypes:["local","remote","cloud","cloud","constructor"]})',ui.context);
  assert.deepEqual([...badges.matchAll(/>([^<]*)<\/small>/g)].map(m=>m[1]),['本地','网络','网盘']);

  ui.node('dir').dataset={cloudPick:'0'};
  ui.node('track').dataset={cloudPick:'1'};
  ui.node('remove').dataset={cloudRemove:'0'};
  vm.runInContext('cloudLibraryPreferred="A";loadCloudLibrarySettings()',ui.context);
  await idle();
  assert(ui.actions.some(entry=>entry[0]==='GET' && entry[1].includes('accountId=A')));
  assert.match(ui.picker.innerHTML,/勾选文件夹会递归读取/);
  ui.node('dir').checked=true;
  ui.node('dir').onclick(click(false,1,true));
  ui.node('track').checked=true;
  ui.node('track').onclick(click(false,1,true));
  ui.node('open-dir').onclick();
  await idle();
  assert.equal(ui.node('cloudPickerChosenCount').textContent,'已选来源 2 项');
  assert.equal(ui.actions.filter(entry=>entry[0]==='POST').length,0);
  ui.node('cloudPickerSave').onclick();
  await idle();
  assert.deepEqual(ui.accounts[0].selections,[{path:'目录 & 测试',kind:'directory'},{path:'夜.wav',kind:'file'}]);
  assert(ui.actions.some(entry=>entry[1]==='/api/cloudcore/library/scan' && entry[2].accountId==='A'));
  assert.equal(ui.accounts[1].selections.length,0);
  ui.node('remove').onclick();
  ui.node('cloudPickerSave').onclick();
  await idle();
  assert.deepEqual(ui.accounts[0].selections,[{path:'夜.wav',kind:'file'}]);
  assert.equal(ui.actions.filter(entry=>entry[1]==='/api/cloudcore/library/scan').length,2);
  await vm.runInContext('cloudQueue({name:"夜.wav",path:"X:/do-not-use",relative:"目录 & 测试/夜.wav"},"official:xunlei")',ui.context);
  const prepare=ui.actions.find(entry=>entry[0]==='POST' && entry[1].startsWith('/api/cloudcore/prepare'));
  const query=new URLSearchParams(prepare[1].split('?')[1]);
  assert.equal(query.get('accountId'),'official:xunlei');
  assert.equal(query.get('path'),'目录 & 测试/夜.wav');
  assert(ui.actions.some(entry=>entry[1]==='/api/add' && entry[2].file==='rlcloud://safe/sample.wav'));
  const publicProviders = [
    publicGrant('baidu','百度网盘','baiduyun_go',undefined,false),publicGrant('115','115 网盘','115cloud_go',undefined,true),
    publicGrant('123','123 云盘','123cloud_oa'),publicGrant('onedrive','OneDrive','onedrive_pr',['onedrive_pr','onedrive_go'],null,[{id:'global'}]),
    publicGrant('google','Google Drive','googleui_go'),{id:'aliyun',label:'阿里云盘',openListInstance:true}
  ];
  const newGrant = fixture(accounts,publicProviders);
  newGrant.context.sources = publicProviders;
  const external = [];
  newGrant.context.openExternal = url => external.push(url);
  await vm.runInContext('cloudLibraryHome()',newGrant.context);
  await idle();
  newGrant.node('cloudWallAdd').onclick();
  newGrant.actions.length = 0;
  const firstPanel = newGrant.host.innerHTML;
  assert.match(firstPanel,/id=cloudGrantOpen/);
  assert.match(firstPanel,/<h3 id=cloudGrantWebTitle>网页授权/);
  const splitGrantFields = /for="?cloudGrantAccess"?[^]*id="?cloudGrantAccess"?[^]*for="?cloudGrantRefresh"?[^]*id="?cloudGrantRefresh"?/;
  assert.match(firstPanel,splitGrantFields);
  assert.match(firstPanel,/<details class=cloud-grant-details><summary id=cloudGrantAlternatives>其他连接方式/);
  assert.match(firstPanel,/<details class=cloud-grant-details><summary>支持的网盘和权限/);
  for (const id of ['cloudGrantAccess','cloudGrantRefresh']) {
    const tag = firstPanel.match(new RegExp('<input[^>]*id="?'+id+'"?[^>]*>'))?.[0];
    assert.match(tag,/type=(?:"password"|password)(?: |>|")/);
  }
  assert.match(firstPanel,/查看、增删修改文件和获取头像昵称/);
  assert.doesNotMatch(firstPanel,/name=cloudVendor|阿里云盘/);
  assert.deepEqual(external,[]);
  newGrant.node('cloudGrantOpen').onclick();
  assert.deepEqual(external,['https://api.oplist.org/']);
  const access = newGrant.node('cloudGrantAccess');
  const refresh = newGrant.node('cloudGrantRefresh');
  const reveal = newGrant.node('cloudGrantReveal');
  reveal.onclick();
  assert.equal(reveal['aria-pressed'],'true');
  assert.equal(access.type,'text');
  assert.equal(refresh.type,'text');
  reveal.onclick();
  assert.equal(reveal['aria-pressed'],'false');
  assert.equal(access.type,'password');
  assert.equal(refresh.type,'password');
  function pasteResult(value, input = refresh) {
    let intercepted = false;
    input.onpaste({
      clipboardData:{getData(){return value;}},
      preventDefault(){intercepted = true;}
    });
    if (!intercepted) typeToken(input,value);
  }
  const callback = (object,origin='https://api.oplist.org/') => origin+'#'+Buffer.from(JSON.stringify(object)).toString('base64url');
  assert.match(firstPanel,/id=cloudGrantSubmit disabled/);
  assert.match(firstPanel,/按 OpenList 页面上的名称分别粘贴/);
  assert.match(firstPanel,/任一框粘贴官方完整结果/);
  assert.match(firstPanel,/非 UID/);
  pasteResult(callback({driver_txt:'baiduyun_go',refresh_token:'synthetic-baidu-refresh'},'https://api.oplist.org.invalid/'));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/只接受 OpenList 官方授权/);
  pasteResult('121.synthetic-access');
  assert.match(newGrant.node('cloudGrantStatus').textContent,/请填写刷新令牌|未找到有效的刷新令牌/);
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
  typeToken(access,'');
  pasteResult('115 网盘\n刷新令牌：122.synthetic-mismatch');
  assert.match(newGrant.node('cloudGrantStatus').textContent,/网盘标记不一致/);
  pasteResult(callback({driver_txt:'onedrive_cn',refresh_token:'synthetic-onedrive-refresh'}));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/连接已有 OpenList/);
  pasteResult(callback({driver_txt:'123cloud_go',refresh_token:'synthetic-123-refresh'}));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/暂不支持公共授权/);
  pasteResult(callback({driver_txt:'baiduyun_go',driver:'googleui_go',refresh_token:'synthetic-baidu-refresh'}));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/网盘标记不一致/);
  pasteResult('访问令牌 / Refresh Token：122.synthetic-bad-label');
  assert.match(newGrant.node('cloudGrantStatus').textContent,/令牌标签与内容不一致/);
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
  pasteResult(callback({driver_txt:'baiduyun_go',refresh_token:'undefined',access_token:null}));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/未找到有效的刷新令牌|请粘贴授权结果/);
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
  assert.equal(newGrant.actions.length,0);

  pasteResult(callback({driver_txt:'undefined',driver:null,refresh_token:'synthetic-115-refresh',access_token:'undefined'}));
  assert.match(newGrant.host.innerHTML,/<option value="115">115 网盘/);
  assert.equal(newGrant.context.D('cloudGrantChoice').hidden,false);
  newGrant.node('cloudGrantProvider').value='115';
  newGrant.node('cloudGrantProvider').onchange();
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
  assert.match(newGrant.node('cloudGrantStatus').textContent,/请填写访问令牌/);
  assert.match(newGrant.node('cloudGrantStatus').textContent,/115 网盘的两个令牌都必填/);
  assert.equal(access['aria-required'],'true');
  assert.equal(refresh['aria-required'],'true');
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.equal(newGrant.actions.length,0);
  typeToken(access,'synthetic-115-access');
  assert.match(newGrant.host.innerHTML,/这段授权结果来自哪个网盘/);
  assert.equal(newGrant.actions.length,0);
  assert.equal(newGrant.node('cloudGrantProvider').value,'115');
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);
  assert.match(newGrant.node('cloudGrantStatus').textContent,/已选择网盘.*115/);
  assert.equal(newGrant.actions.length,0);
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.equal(access.disabled,true);
  assert.equal(refresh.disabled,true);
  assert.deepEqual(newGrant.actions,[['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'115',issuer:'115cloud_go',openlistConsent:'1',access_token:'synthetic-115-access',refresh_token:'synthetic-115-refresh'
  }]]);
  await idle();
  assert.equal(access.value,'');
  assert.equal(refresh.value,'');
  assert.match(newGrant.host.innerHTML,/选择网盘音乐/);

  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  pasteResult(callback({driver_txt:'onedrive_go',driver:'onedrive',server_use:true,region:'global',refresh_token:'synthetic-onedrive-refresh',
    client_key:'discard-me',endpoint:'https://evil.invalid/'}),access);
  assert.match(newGrant.node('cloudGrantStatus').textContent,/已识别网盘.*OneDrive/);
  assert.equal(newGrant.actions.filter(action=>action[0]==='POST').length,1);
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'onedrive',issuer:'onedrive_pr',openlistConsent:'1',region:'global',refresh_token:'synthetic-onedrive-refresh'
  }]);
  await idle();
  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  pasteResult('122.synthetic-baidu-refresh');
  assert.match(newGrant.node('cloudGrantStatus').textContent,/已识别网盘.*百度网盘/);
  assert.match(newGrant.node('cloudGrantStatus').textContent,/访问令牌选填/);
  assert.equal(access['aria-required'],'false');
  assert.equal(refresh['aria-required'],'true');
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'baidu',issuer:'baiduyun_go',openlistConsent:'1',refresh_token:'122.synthetic-baidu-refresh'
  }]);
  await idle();
  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  pasteResult('122.synthetic-refresh\n121.synthetic-access');
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'baidu',issuer:'baiduyun_go',openlistConsent:'1',
    access_token:'121.synthetic-access',refresh_token:'122.synthetic-refresh'
  }]);
  await idle();
  for (const order of [['access','refresh'],['refresh','access']]) {
    for (const provider of ['baidu','115']) {
      vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
      const values = provider === 'baidu' ?
        {access:'121.synthetic-baidu-access',refresh:'122.synthetic-baidu-refresh'} :
        {access:'synthetic-115-access',refresh:'synthetic-115-refresh'};
      const inputs = {access,refresh};
      typeToken(inputs[order[0]],values[order[0]]);
      if (provider === '115' && order[0] === 'refresh') {
        newGrant.node('cloudGrantProvider').value='115';
        newGrant.node('cloudGrantProvider').onchange();
        assert.match(newGrant.node('cloudGrantStatus').textContent,/请填写访问令牌/);
      }
      if (provider === '115' || order[0] === 'access') assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
      typeToken(inputs[order[1]],values[order[1]]);
      if (provider === '115' && order[0] === 'access') {
        newGrant.node('cloudGrantProvider').value='115';
        newGrant.node('cloudGrantProvider').onchange();
      }
      assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);
      const before = newGrant.actions.length;
      newGrant.node('cloudGrantForm').onsubmit(submitEvent);
      newGrant.node('cloudGrantForm').onsubmit(submitEvent);
      assert.equal(newGrant.actions.length,before+1);
      assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
        mode:'grant',provider,issuer:provider==='baidu'?'baiduyun_go':'115cloud_go',openlistConsent:'1',
        access_token:values.access,refresh_token:values.refresh
      }]);
      await idle();
      assert.equal(access.value,'');
      assert.equal(refresh.value,'');
    }
  }
  for (const provider of ['123','google','onedrive']) {
    vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
    const metadata = publicProviders.find(item=>item.id===provider).openListGrant;
    const value = 'synthetic-'+provider+'-refresh';
    typeToken(access,'synthetic-unused-access');
    typeToken(refresh,value);
    newGrant.node('cloudGrantProvider').value=provider;
    newGrant.node('cloudGrantProvider').onchange();
    assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);
    newGrant.node('cloudGrantForm').onsubmit(submitEvent);
    assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
        mode:'grant',provider,issuer:metadata.issuer,openlistConsent:'1',refresh_token:value
    }]);
    await idle();
  }
  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  typeToken(access,'121.synthetic-misplaced-access');
  pasteResult('122.synthetic-misplaced-refresh',access);
  assert.equal(access.value,'121.synthetic-misplaced-access');
  assert.equal(refresh.value,'122.synthetic-misplaced-refresh');
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);

  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  pasteResult(callback({driver_txt:'baiduyun_go',access_token:'121.synthetic-old',refresh_token:'122.synthetic-old'}));
  pasteResult(callback({driver_txt:'baiduyun_go',access_token:'121.synthetic-new',refresh_token:'122.synthetic-new'}),access);
  assert.equal(access.value,'121.synthetic-new');
  assert.equal(refresh.value,'122.synthetic-new');
  typeToken(access,'121.synthetic-edited');
  assert.equal(refresh.value,'122.synthetic-new');
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,false);
  const beforeConflict = newGrant.actions.length;
  pasteResult(callback({driver_txt:'googleui_go',refresh_token:'synthetic-other-issuer'}));
  assert.match(newGrant.node('cloudGrantStatus').textContent,/授权结果有冲突|网盘标记不一致/);
  assert.equal(newGrant.node('cloudGrantSubmit').disabled,true);
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.equal(newGrant.actions.length,beforeConflict);
  typeToken(access,'');
  typeToken(refresh,'');
  pasteResult(callback({driver_txt:'googleui_go',refresh_token:'synthetic-recovered-google'}));
  newGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'google',issuer:'googleui_go',openlistConsent:'1',refresh_token:'synthetic-recovered-google'
  }]);
  await idle();
  for (const starter of [
    () => {
      typeToken(access,'121.synthetic-auto-previous-access');
      typeToken(refresh,'122.synthetic-auto-previous-refresh');
    },
    () => pasteResult(callback({driver_txt:'115cloud_go',access_token:'synthetic-official-old-access',
      refresh_token:'synthetic-official-old-refresh'}))
  ]) {
    vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
    starter();
    const chooser = newGrant.context.D('cloudGrantChoice');
    const chosen = newGrant.node('cloudGrantProvider');
    const submit = newGrant.node('cloudGrantSubmit');
    assert.equal(chooser.hidden,true);
    assert.equal(submit.disabled,false);
    assert.equal(chosen.value,'');
    typeToken(access,'synthetic-auto-replacement-access');
    assert.notEqual(refresh.value,'');
    typeToken(refresh,'synthetic-auto-replacement-refresh');
    assert.equal(chooser.hidden,false);
    assert.equal(submit.disabled,true);
    const before = newGrant.actions.length;
    newGrant.node('cloudGrantForm').onsubmit(submitEvent);
    assert.equal(newGrant.actions.length,before);
    chosen.value='115';
    chosen.onchange();
    typeToken(access,'synthetic-115-edited-access');
    typeToken(refresh,'synthetic-115-edited-refresh');
    assert.equal(chosen.value,'115');
    assert.equal(submit.disabled,false);
    newGrant.node('cloudGrantForm').onsubmit(submitEvent);
    assert.deepEqual(newGrant.actions.at(-1),['POST','/api/cloudcore/connect/openlist',{
      mode:'grant',provider:'115',issuer:'115cloud_go',openlistConsent:'1',
      access_token:'synthetic-115-edited-access',refresh_token:'synthetic-115-edited-refresh'
    }]);
    await idle();
  }
  vm.runInContext('cloudLibraryAdd(sources)',newGrant.context);
  typeToken(access,'121.synthetic-abandon-access');
  typeToken(refresh,'122.synthetic-abandon-refresh');
  newGrant.node('cloudGrantInstance').onclick();
  assert.equal(access.value,'');
  assert.equal(refresh.value,'');
  assert.match(newGrant.host.innerHTML,/选择网盘厂商/);
  const knownGrant = fixture(accounts,publicProviders);
  knownGrant.context.openExternal = url=>external.push(url);
  knownGrant.context.cloudLibraryChooseConnection(publicProviders);
  knownGrant.node('vendor1').onchange();
  knownGrant.node('cloudConnectPrimary').onclick();
  assert.match(knownGrant.host.innerHTML,splitGrantFields);
  assert.equal(knownGrant.actions.length,0);
  const knownAccess = knownGrant.node('cloudGrantAccess');
  const knownRefresh = knownGrant.node('cloudGrantRefresh');
  typeToken(knownRefresh,'synthetic-known-115-refresh');
  assert.equal(knownGrant.node('cloudGrantSubmit').disabled,true);
  typeToken(knownAccess,'synthetic-known-115-access');
  assert.equal(knownGrant.node('cloudGrantSubmit').disabled,false);
  knownGrant.node('cloudGrantForm').onsubmit(submitEvent);
  assert.deepEqual(knownGrant.actions[0],['POST','/api/cloudcore/connect/openlist',{
    mode:'grant',provider:'115',issuer:'115cloud_go',openlistConsent:'1',
    access_token:'synthetic-known-115-access',refresh_token:'synthetic-known-115-refresh'
  }]);
  await idle();

  const pasted115 = '刷新令牌（Refresh Token）\nsynthetic-115-refresh\n访问令牌（Access Token）\nsynthetic-115-access';
  const parsed = newGrant.context.cloudParseOpenListResult(pasted115,publicProviders);
  assert.equal(parsed.fields.access_token,'synthetic-115-access');
  assert.equal(parsed.fields.refresh_token,'synthetic-115-refresh');
  const reversedBaidu = newGrant.context.cloudParseOpenListResult('122.synthetic-refresh\n121.synthetic-access',publicProviders);
  assert.equal(reversedBaidu.provider.id,'baidu');
  assert.equal(reversedBaidu.fields.access_token,'121.synthetic-access');
  assert.equal(reversedBaidu.fields.refresh_token,'122.synthetic-refresh');

  const hidden = 'secret-fixture https://unsafe.invalid/private <html>';
  const failureCases = [
    [{ok:false,code:'openlist_reauth_required',error:hidden},/授权已失效.*重新授权/],
    [{ok:false,code:'openlist_access_rejected',stage:'list_root',error:hidden},/百度网盘未接受续期后的访问令牌.*核对授予的访问权限/],
    [{ok:false,code:'openlist_renew_unavailable',stage:'init',error:hidden},/OpenList 的授权续期服务.*稍后再试.*两个令牌.*分别填入对应输入框/],
    [{ok:false,code:'openlist_permission_denied',error:hidden},/拒绝访问.*核对授权权限/],
    [{ok:false,code:'openlist_rate_limited',error:hidden},/限制了请求次数.*稍等/],
    [{ok:false,code:'openlist_network_error',error:hidden},/无法连通网盘服务.*检查网络/],
    [{ok:false,code:'openlist_upstream_error',stage:'list_root',error:hidden},/读取网盘根目录失败/],
    [{ok:false,code:'openlist_upstream_error',stage:'init',error:hidden},/暂时无法确定原因/],
    [{ok:false,code:'openlist_invalid_config',error:hidden},/网盘或授权字段不匹配/],
    [{ok:false,code:'openlist_component_unavailable',error:hidden},/本机网盘组件暂不可用/],
    [{ok:false,code:'openlist_save_failed',error:hidden},/无法保存网盘连接/],
    [{ok:false,error:'最多可保存 32 个网盘连接'},/32 个网盘连接上限/],
    [{ok:false,error:'OpenList 授权来源或令牌字段与当前网盘不匹配'},/网盘或授权字段不匹配/],
    [{ok:false,code:'constructor',error:hidden},/暂时无法确定原因/],
    [{ok:true,status:'connected',accountId:{}},/连接结果格式异常/],
    [null,/连接结果格式异常/]
  ];
  function prepareGrant(ui) {
    ui.context.cloudLibraryAdd(publicProviders);
    const input = ui.node('cloudGrantRefresh');
    typeToken(ui.node('cloudGrantAccess'),'121.synthetic-failure-access');
    typeToken(input,'122.synthetic-baidu-refresh');
    ui.node('cloudGrantForm').onsubmit(submitEvent);
    return input;
  }
  async function assertGrantFailure(ui, input, expected) {
    await idle();
    const message = ui.node('cloudGrantStatus').textContent;
    assert.match(message,expected);
    assert.doesNotMatch(message,/secret-fixture|unsafe\.invalid|<html>/);
    assert.equal(input.value,'122.synthetic-baidu-refresh');
    assert.equal(ui.node('cloudGrantAccess').value,'121.synthetic-failure-access');
    assert.equal(ui.node('cloudGrantAccess').disabled,false);
    assert.equal(input.disabled,false);
    assert.equal(ui.node('cloudGrantSubmit').disabled,false);
  }
  for (const [reply,expected] of failureCases) {
    let calls = 0;
    const retry = fixture(accounts,publicProviders,() => ++calls === 1 ? reply : {ok:true,status:'connected',accountId:'A'});
    const retryInput = prepareGrant(retry);
    await assertGrantFailure(retry,retryInput,expected);
    assert.equal(calls,1);
    retry.node('cloudGrantForm').onsubmit(submitEvent);
    await idle();
    assert.equal(calls,2);
    assert.equal(retryInput.value,'');
    assert.equal(retry.node('cloudGrantAccess').value,'');
    assert.match(retry.host.innerHTML,/选择网盘音乐/);
  }
  for (const [fetchMock,expected] of [
    [() => Promise.reject(Error(hidden)),/无法与本机播放器通信/],
    [() => Promise.resolve({json:() => Promise.reject(new SyntaxError(hidden))}),/连接结果格式异常/],
    [() => Promise.reject(Object.assign(Error(hidden),{name:'AbortError'})),/等待连接超时/]
  ]) {
    const ui = fixture(accounts,publicProviders);
    ui.context.fetch = fetchMock;
    await assertGrantFailure(ui,prepareGrant(ui),expected);
  }
  const manualFailure = fixture(accounts,[],() => ({ok:false,code:'openlist_reauth_required',error:hidden}));
  manualFailure.context.cloudLibraryOpenList(capabilities[1],'grant',() => {});
  typeToken(manualFailure.node('cloudGrantRefresh'),'122.synthetic-manual-refresh');
  manualFailure.node('cloudGrantForm').onsubmit(submitEvent);
  await idle();
  assert.match(manualFailure.node('cloudGrantStatus').textContent,/授权已失效.*重新授权/);
  assert.doesNotMatch(manualFailure.node('cloudGrantStatus').textContent,/secret-fixture|unsafe\.invalid|<html>/);
  assert.equal(manualFailure.node('cloudGrantRefresh').value,'122.synthetic-manual-refresh');
  assert.equal(manualFailure.node('cloudGrantSubmit').disabled,false);
  const manageFailure = fixture(accounts,publicProviders);
  manageFailure.context.cloudLibraryManage = () => { throw Error(hidden); };
  const connectedInput = prepareGrant(manageFailure);
  await idle();
  assert.equal(connectedInput.value,'');
  assert.match(manageFailure.node('cloudGrantStatus').textContent,/网盘已连接.*未能打开音乐选择页/);
  assert.equal(manageFailure.node('cloudGrantSubmit').disabled,true);
  manageFailure.node('cloudGrantForm').onsubmit(submitEvent);
  assert.equal(manageFailure.actions.length,1);

  const quarkProviders=[
    {id:'quark',label:'夸克网盘',quarkQr:true,quarkCookie:true,openListInstance:true,defaultMode:'qrCode'},
    ...publicProviders
  ];
  const quarkUI=fixture(accounts,quarkProviders,(endpoint,body)=>{
    if(endpoint==='/api/cloudcore/connect/begin')
      return {ok:true,status:'waiting',connectionId:'q-sess',qrImage:'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk',interval:60};
    if(endpoint==='/api/cloudcore/config')
      return {ok:true,activeId:'quark-cookie-id'};
    return {ok:true,status:'cancelled'};
  });
  quarkUI.context.setTimeout=()=>1;
  quarkUI.context.clearTimeout=()=>{};
  quarkUI.context.cloudLibraryAdd(quarkProviders);
  assert(quarkUI.node('cloudGrantQuarkQR'), 'Quark QR button visible in Add Netdisk');
  assert(quarkUI.node('cloudGrantQuarkCookie'), 'Quark Cookie button visible in Add Netdisk');
  typeToken(quarkUI.node('cloudGrantAccess'),JSON.stringify({driver_txt:'quarkyun_fn',access_token:'a.b.c',refresh_token:'d.e.f'}));
  assert.match(quarkUI.node('cloudGrantStatus').textContent,/夸克扫码登录/);
  quarkUI.node('cloudGrantQuarkQR').onclick();
  await idle();
  const actionsHtml = quarkUI.context.D('cloudConnectActions').innerHTML;
  assert.match(actionsHtml, /id=cloudConnectQRImg/);
  assert.match(actionsHtml, /data:image\/png;base64,iVBOR/);
  quarkUI.node('cloudConnectStop').onclick();
  await idle();
  quarkUI.node('cloudConnectQuarkCookie').onclick();
  quarkUI.node('cloudQuarkCookie').value='Cookie: __pus=abc; __puus=def\n';
  quarkUI.node('cloudQuarkForm').onsubmit(submitEvent);
  await idle();
  const cfgCall=quarkUI.actions.find(entry=>entry[1]==='/api/cloudcore/config');
  assert(cfgCall && cfgCall[2].provider==='quark' && cfgCall[2]['field.cookie']==='__pus=abc; __puus=def');
  assert.equal(quarkUI.node('cloudQuarkCookie').value,'');
  assert.match(quarkUI.host.innerHTML,/选择网盘音乐/);

  console.log('Cloud library UI: grant errors, retry, credential masking, and cloud library actions passed');
})().catch(error=>{console.error(error);process.exitCode=1;});

