// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace rta::net {

inline const char* rta_ui_cloud_library_js() {
    return R"CLCJS(
var cloudLibraryPreferred = '';
var cloudLibraryHomeRequest = 0;
var cloudLibraryPoll = 0;
var cloudLibraryTagPoll = 0;
var cloudScanFollow = new Set();
var cloudLibraryPublished = {generation:0,count:0};
var cloudLibraryApplied = Object.create(null);
var cloudLibraryAutoRefresh = Object.create(null);
var cloudLibraryRefreshJob = null;

function sourceBadgeHtml(item, legacySource) {
  var sourceTypes = Array.isArray(item && item.sourceTypes) ? item.sourceTypes : [item && item.source || legacySource];
  var labels = {local:'本地', remote:'网络', cloud:'网盘'};
  return sourceTypes.filter(function (source, i, all) {
    return Object.prototype.hasOwnProperty.call(labels, source) && all.indexOf(source) === i;
  }).map(function (source) {
    return '<small class=track-source>' + esc(t(labels[source])) + '</small>';
  }).join('');
}

function cloudLibraryRead() {
  return apiGetRaw('/api/cloudcore/library').then(function (j) {
    if (!j || !j.ok) throw Error(j && j.error || t('无法读取网盘状态'));
    if (Number.isInteger(j.generation) && j.generation > cloudLibraryPublished.generation) {
      cloudLibraryPublished = {generation:j.generation,count:(j.accounts || []).reduce(function (count,account) {
        return count + (account.publishedTrackCount || account.trackCount || 0);
      },0)};
      cloudLibraryOfferRefresh();
    }
    (j.accounts || []).forEach(function (account) {
      if (account.status === 'running' && account.id) cloudLibraryFollowScan(account.id);
    });
    clearTimeout(cloudLibraryTagPoll);
    if (j.tagProbe && j.tagProbe.active) {
      cloudLibraryTagPoll = setTimeout(function () {
        if (typeof document === 'undefined' || document.visibilityState !== 'hidden') {
          cloudLibraryRead().catch(function () {});
        }
      }, 2500);
    }
    return j;
  });
}

function cloudLibraryViewCount(view) {
  if (view === 'tracks') return (S.currentTracks || []).length;
  if (view === 'albums' && !S.albumsSubset) return (S.albums || []).length;
  if (view === 'artists') return S.artistListCount || 0;
  return -1;
}
function cloudLibraryRendered(view,result) {
  cloudLibraryApplied[view] = Number.isInteger(result.cloudGeneration) ? result.cloudGeneration : cloudLibraryPublished.generation;
  cloudLibraryOfferRefresh();
}
function cloudLibraryOfferRefresh() {
  var button = D('cloudLibraryUpdated'), view = S.view;
  if (!button) return;
  var applied = cloudLibraryApplied[view];
  var generation = cloudLibraryPublished.generation, count = cloudLibraryPublished.count;
  var entries = cloudLibraryViewCount(view);
  var pending = entries >= 0 && applied !== undefined && applied < generation && (count > 0 || applied > 0);
  button.hidden = !pending;
  if (!pending) return;
  var label = tf('已读入 {0} 首网盘音乐 · 更新列表',[count]);
  if (button.textContent !== label) button.textContent = label;
  var key = [view,generation,S.tracksQuery,S.albumsQuery,S.artistListQuery].join('\u0000');
  var search = D('q');
  var editing = search && search === document.activeElement;
  var inPlace = view !== 'tracks' || !S.trackPagination || !S.trackPagination.busy;
  button.onclick = function () { cloudLibraryRefreshView(view,generation,0); };
  // Fill an untouched, empty view as soon as the first readable batch lands.
  // Subsequent batches update the prompt and leave an in-use list in place.
  if (entries === 0 && count > 0 && !editing && inPlace && cloudLibraryAutoRefresh[view] !== key) {
    cloudLibraryAutoRefresh[view] = key;
    cloudLibraryRefreshView(view,generation,0);
  }
}
function cloudLibraryRefreshView(view,generation,attempt) {
  if (S.view !== view || cloudLibraryRefreshJob || !(cloudLibraryApplied[view] < generation)) return;
  var job = cloudLibraryRefreshJob = {};
  var request = view === 'tracks' ? loadTracks(S.tracksQuery || '',true) :
    view === 'albums' ? loadAlbums(S.albumsQuery || '',S.albumsTitle,true) : loadArtists(S.artistListQuery || '',true);
  var expected = view === 'tracks' ? S.trackPagination : view === 'albums' ? S.albumsQuery : S.artistListQuery;
  Promise.resolve(request).finally(function () {
    if (cloudLibraryRefreshJob === job) cloudLibraryRefreshJob = null;
    var current = view === 'tracks' ? S.trackPagination : view === 'albums' ? S.albumsQuery : S.artistListQuery;
    if (S.view !== view || current !== expected || !(cloudLibraryApplied[view] < generation)) return;
    if (attempt < 2) setTimeout(function () {
      var live = view === 'tracks' ? S.trackPagination : view === 'albums' ? S.albumsQuery : S.artistListQuery;
      if (live === expected) cloudLibraryRefreshView(view,generation,attempt + 1);
    },600);
  });
}

function cloudLibraryAction(action, accountId) {
  return apiAct('/api/cloudcore/library/' + action, new URLSearchParams({accountId: accountId || ''})).then(function (j) {
    if (!j || !j.ok) throw Error(j && j.error || t('无法更新网盘音乐'));
    return j;
  });
}

function cloudLibraryFollowScan(accountId) {
  if (cloudScanFollow.has(accountId)) return;
  cloudScanFollow.add(accountId);
  var failures = 0;
  function check() {
    cloudLibraryRead().then(function (result) {
      failures = 0;
      var account = (result.accounts || []).find(function (item) { return item.id === accountId; });
      if (account ? account.status === 'running' : result.busy) { setTimeout(check, 1000); return; }
      cloudScanFollow.delete(accountId);
    }).catch(function () {
      if (++failures < 3) setTimeout(check,1500);
      else cloudScanFollow.delete(accountId);
    });
  }
  check();
}

function cloudLibraryPickImport(accountId, kind) {
  return fetch('/api/cloudcore/library/pick', {method:'POST',body:new URLSearchParams({accountId:accountId,kind:kind})})
    .then(function (response) { return response.json(); }).then(function (j) {
      if (j && j.cancelled) return false;
      if (!j || !j.ok) throw Error(j && j.error || t('无法添加官网下载内容'));
      return true;
    });
}

function cloudHasOfficialWindow(account) {
  return account && (account.officialWeb === true || ['xunlei','quark','139'].includes(account.provider));
}

var cloudProviderMarks = {baidu:'百',xunlei:'雷',quark:'夸',aliyun:'阿',115:'115',123:'123',189:'天',139:'移',onedrive:'OD',google:'G'};
var cloudConnectPending = null;
var cloudGrantClear = null;

function cloudProviderMark(id) {
  return '<span class="cloud-provider-mark cloud-provider-' + esc(id) + '" aria-hidden=true>' +
    esc(cloudProviderMarks[id] || '⋯') + '</span>';
}
function cloudOpenPanel(title, markup, standalone) {
  if (cloudGrantClear) cloudGrantClear();
  ++cloudLibraryHomeRequest;
  ++cloudListRequest;
  clearTimeout(cloudLibraryPoll);
  S.view = 'cloud';
  S.cloudAccountId = '';
  head('网盘', title, '');
  D('list').innerHTML = '<section class=cloud-library>' + (standalone ? '' :
    '<button class=btn id=cloudPanelBack type=button>← ' + esc(t('返回网盘')) + '</button>') +
    '<h2 class=cloud-panel-title id=cloudPanelTitle tabindex=-1>' + esc(title) + '</h2>' + markup + '</section>';
  if (D('cloudPanelBack')) D('cloudPanelBack').onclick = function () { cloudLibraryHome(false); };
  D('cloudPanelTitle').focus();
}
function cloudLibraryManage(accountId, importRoute, restore) {
  cloudLibraryPreferred = accountId || '';
  cloudOpenPanel(t('选择网盘音乐'), cloudLibraryPanel());
  loadCloudLibrarySettings(false, importRoute, restore);
}
function cloudLibraryAdvanced(provider, accountId) {
  cloudOpenPanel(t('高级连接'), cloudConnectionForm());
  loadCloudConnection(provider, accountId);
}
function cloudStatusLabel(account) {
  if (account.authorizationStatus === 'required') return t('需要授权');
  if (account.status === 'running') return t('正在读取');
  if (account.status === 'ready') return t('读取完成');
  if (account.status === 'cancelled') return t('读取已取消');
  if (account.status === 'error' || account.error) return t('读取失败');
  if (account.official || String(account.id).indexOf('official:') === 0) return t('官网导入');
  return t('等待读取');
}
function cloudSelectionCount(items) {
  var files = items.filter(function (item) { return item.kind === 'file'; }).length;
  var directories = items.length - files;
  return [directories ? tf('{0} 个文件夹',[directories]) : '',files ? tf('{0} 首单独选择的曲目',[files]) : '']
    .filter(Boolean).join(' · ');
}
function cloudReadingStatus(account) {
  var progress = account.progress || {};
  if (account.status === 'running') {
    var reading = progress.phase === 'saving' ? t('正在保存读取结果…') :
      progress.scanMode === 'recursive' ?
        tf('正在读取 · 已收到 {0} 批 · 找到 {1} 首音乐',[progress.recursivePages || 0,progress.tracksFound || 0]) :
        tf('正在读取 · 已检查 {0} 个文件夹 · 找到 {1} 首音乐',
          [progress.directoriesScanned || 0,progress.tracksFound || 0]);
    return reading + (account.publishedTrackCount > 0 ?
      ' · ' + tf('曲库已有 {0} 首可查看',[account.publishedTrackCount]) : '');
  }
  if (account.status === 'ready') return tf('读取完成 · 曲库有 {0} 首音乐',[account.trackCount || 0]);
  if (account.status === 'error' || account.status === 'cancelled') return cloudStatusLabel(account) +
    ' · ' + tf('曲库仍有 {0} 首音乐',[account.trackCount || 0]);
  if (account.status === 'idle' && (account.selections || []).length) return t('已选好音乐，可以开始读取');
  return cloudStatusLabel(account);
}
function cloudScanLabel(account) {
  if (account.status === 'running') return t('取消读取');
  if (account.errorCode === 'openlist_reauth_required' && account.canRelogin) return t('重新登录 OpenList');
  if (account.status === 'error') return t('重试读取');
  return t(account.lastReadAt ? '重新读取音乐' : '读取音乐');
}
function cloudReadFolder(id,path,offset) {
  return apiGetRaw('/api/cloudcore/list?' + new URLSearchParams({accountId:id,path:path,offset:offset || 0}),70000);
}
function cloudFolderBatch(state,id,path,decode) {
  if (state.remoteRequest) return state.remoteRequest;
  if (state.remoteNext === null) return Promise.resolve();
  var offset = state.remoteNext || 0;
  state.remoteBusy = true;
  state.remoteError = '';
  state.remoteRequest = cloudReadFolder(id,path,offset).then(function (j) {
    if (!j || !j.ok) throw Object.assign(Error(j && j.error || t('无法读取当前网盘目录')),
      {code:j && j.code});
    var incoming = decode(j.items || []);
    if (!state.remoteRows) { state.remoteRows = []; state.remotePaths = new Set(); }
    incoming.forEach(function (row) {
      if (state.remotePaths.has(row.path)) return;
      state.remotePaths.add(row.path);
      state.remoteRows.push(row);
    });
    state.remoteNext = Number.isInteger(j.nextOffset) && j.nextOffset > offset ? j.nextOffset : null;
  }).catch(function (error) {
    state.remoteError = error.message;
    state.remoteErrorCode = error.code;
  }).finally(function () { state.remoteBusy = false; state.remoteRequest = null; });
  return state.remoteRequest;
}
function cloudLibrarySync(providerId) {
  cloudOpenPanel(t('接入官方同步盘'), '<p class=hint>' +
    esc(t('选择电脑上已安装的官方同步盘。文件下载由系统及同步客户端处理。')) +
    '</p><div id=cloudSyncChoices aria-live=polite role=status>' +
    esc(t('正在查找官方同步盘…')) + '</div>');
  var host = D('cloudSyncChoices');
  apiGetRaw('/api/cloudcore/connect/sync').then(function (result) {
    if (S.view !== 'cloud' || host !== D('cloudSyncChoices')) return;
    if (!result || !result.ok) throw Error(result && result.error || t('无法查找官方同步盘'));
    var roots = (result.roots || []).filter(function (root) { return root.provider === providerId; });
    host.innerHTML = roots.length ? roots.map(function (root,i) {
      return '<button class=btn type=button data-cloud-sync=' + i + '>' + esc(root.label) + '</button>';
    }).join(' ') : '<p>' + esc(t('这台电脑上没有检测到该厂商的官方同步盘。')) + '</p>';
    host.querySelectorAll('[data-cloud-sync]').forEach(function (button) {
      button.onclick = function () {
        if (host.cloudSyncBusy) return;
        host.cloudSyncBusy = true;
        button.disabled = true;
        cloudConnectRequest('sync',{syncId:roots[+button.dataset.cloudSync].id}).then(function (j) {
          if (S.view !== 'cloud' || host !== D('cloudSyncChoices')) return;
          if (!j || !j.ok || j.status !== 'connected' || !j.accountId)
            throw Error(j && j.error || t('无法接入官方同步盘'));
          cloudLibraryManage(j.accountId);
        }).catch(function (error) { if (host === D('cloudSyncChoices')) toast(error.message); })
          .finally(function () { host.cloudSyncBusy = false; button.disabled = false; });
      };
    });
  }).catch(function (error) { if (host === D('cloudSyncChoices')) host.textContent = error.message; });
}
function cloudConnectRequest(action, values) {
  return apiRaw('/api/cloudcore/connect/' + action, new URLSearchParams(values));
}
function cloudOpenListRequest(url, values) {
  var controller = new AbortController();
  var timeout = setTimeout(function () { controller.abort(); }, 100000);
  var receiving = false;
  return fetch(url, {
    method:'POST',body:new URLSearchParams(values),signal:controller.signal
  }).then(function (response) {
    receiving = true;
    return response.json();
  }).catch(function (error) {
    if (controller.signal.aborted || (error && error.name === 'AbortError')) {
      throw Object.assign(Error(t('等待 OpenList 连接超时，请查看网盘连接状态。')),{kind:'timeout'});
    }
    throw Object.assign(Error(t('无法读取 OpenList 连接结果，请重试。')),
      {kind:receiving && error && error.name === 'SyntaxError' ? 'response' : 'transport'});
  }).finally(function () { clearTimeout(timeout); });
}
function cloudOpenListChooseRoot(provider, preview, label, back) {
  var folders = Array.isArray(preview.directories) ? preview.directories : [];
  var base = {mode:'instance',provider:provider.id,previewId:preview.previewId};
  var session = {cancelPreview:function () {
    cloudOpenListRequest('/api/cloudcore/connect/openlist',Object.assign({},base,{cancelPreview:'1'})).catch(function () {});
  }};
  cloudConnectPending = session;
  cloudOpenPanel(provider.label + ' · ' + t('选择网盘挂载目录'),
    '<p class=hint>' + esc(t('选择连接后要访问的目录。下一步可以勾选要读取的文件夹或曲目。')) + '</p><p>' +
    esc(tf('当前目录 {0}',[preview.root])) + '</p><div class=cloud-library-toolbar>' +
    '<button class="btn pri" id=cloudOpenListUseRoot type=button>' + esc(t('使用当前目录')) + '</button>' +
    '<button class=btn id=cloudOpenListBack type=button>' + esc(t('返回连接设置')) + '</button></div>' +
    '<ul class=cloud-library-tracks>' + folders.map(function (folder,i) {
      return '<li class="folder-row cloud-root-choice" data-openlist-choice=' + i + '><span>' + esc(folder.name) +
        '</span><button class=btn type=button data-openlist-root=' + i + ' data-folder-open title="' + esc(t('使用此目录')) +
        '" aria-label="' + esc(t('使用此目录') + ' · ' + folder.name) + '">›</button></li>';
    }).join('') + '</ul><p id=cloudOpenListPreviewStatus class=hint aria-live=polite role=status></p>',true);
  var submit = D('cloudOpenListUseRoot'), status = D('cloudOpenListPreviewStatus');
  var buttons = [submit].concat(Array.from(D('list').querySelectorAll('[data-openlist-root]')));
  var busy = false;
  function choose(root) {
    if (busy || cloudConnectPending !== session) return;
    busy = true;
    buttons.forEach(function (button) { button.disabled = true; });
    status.textContent = t('正在连接选中的目录…');
    var values = Object.assign({},base,{root:root});
    if (label) values.label = label;
    cloudOpenListRequest('/api/cloudcore/connect/openlist',values).then(function (result) {
      if (cloudConnectPending !== session) return;
      if (!result || !result.ok || result.status !== 'connected' || !result.accountId)
        throw Error(result && result.error || t('无法连接选中的目录'));
      cloudConnectPending = null;
      cloudLibraryManage(result.accountId);
    }).catch(function (error) { if (cloudConnectPending === session) status.textContent = error.message; })
      .finally(function () { busy = false; buttons.forEach(function (button) { button.disabled = false; }); });
  }
  submit.onclick = function () { choose(preview.root); };
  buttons.slice(1).forEach(function (button) {
    button.onclick = function () { choose(folders[+button.getAttribute('data-openlist-root')].path); };
  });
  D('list').querySelectorAll('[data-openlist-choice]').forEach(function (row) {
    row.ondblclick = function (event) {
      if (!event.target.closest('button')) choose(folders[+row.dataset.openlistChoice].path);
    };
  });
  D('cloudOpenListBack').onclick = function () { cloudForgetConnect(); back(); };
  submit.focus();
}
function cloudLibraryRelogin(account, back, resume) {
  cloudLibraryOpenList({id:account.provider,label:account.label || account.provider},'instance',back,account.id,'',resume);
}
function cloudLibraryOpenList(provider, mode, back, accountId, localUrl, resume) {
  cloudForgetConnect();
  if (mode === 'grant') {
    cloudLibraryGrantPanel([provider],false,provider,back);
    return;
  }
  function input(id, label, type, extra) {
    return '<label>' + esc(t(label)) + '<input id=' + id + ' type=' + type +
      ' autocomplete=off spellcheck=false' + (extra || '') + '></label>';
  }
  var instructions = accountId ? '使用同一个 OpenList 账号重新登录。选中的目录和曲目会继续保留。' :
    localUrl ? '请用 OpenList 网页中创建的只读账号。如果该账号的根目录就是刚挂载的网盘，可保留目录 /。' :
    '请填写已挂载该网盘的 OpenList 服务地址和挂载目录。服务器使用 HTTPS，本机服务也可使用 HTTP。允许访客读取的实例可留空账号和密码。';
  cloudOpenPanel(provider.label + ' · ' + t(accountId ? '重新登录 OpenList' : '连接已有 OpenList'),
    '<p class=hint>' + esc(t(instructions)) + '</p>' +
    '<form id=cloudOpenListForm class=cloud-openlist-form autocomplete=off>' + (accountId ?
      input('cloudOpenListPassword','OpenList 密码','password',' required') +
      input('cloudOpenListOtp','两步验证验证码（选填）','password',' inputmode=numeric') :
      input('cloudOpenListUrl','OpenList 服务地址','url',localUrl ? ' readonly' : ' required placeholder="https://example.com"') +
      input('cloudOpenListRoot','网盘挂载目录','text',' required placeholder="/网盘/音乐"') +
      input('cloudOpenListUser','OpenList 账号（选填）','text') +
      input('cloudOpenListPassword','OpenList 密码（选填）','password') +
      '<details class=cloud-more><summary>' + esc(t('其他访问设置')) + '</summary>' +
      input('cloudOpenListToken','访问令牌（选填）','password') +
      input('cloudOpenListMeta','目录访问密码（选填）','password') +
      input('cloudOpenListOtp','两步验证验证码（选填）','password',' inputmode=numeric') + '</details>') +
    (accountId ? '' : input('cloudOpenListLabel','网盘显示名称（选填）','text',' maxlength=64')) +
    '<div class=cloud-library-toolbar><button class="btn pri" id=cloudOpenListSubmit type=submit>' +
    esc(t(accountId ? '重新登录' : '连接并选择音乐')) + '</button> ' +
    '<button class=btn id=cloudOpenListBack type=button>' + esc(t(accountId ? '返回网盘' : '返回连接方式')) + '</button></div>' +
    '<p id=cloudOpenListStatus role=status aria-live=polite class=hint></p></form>', true);
  var form = D('cloudOpenListForm'), submit = D('cloudOpenListSubmit'), status = D('cloudOpenListStatus');
  var pending = false;
  var alive = function () { return S.view === 'cloud' && form === D('cloudOpenListForm'); };
  if (!accountId) D('cloudOpenListRoot').value = '/';
  if (localUrl) D('cloudOpenListUrl').value = localUrl;
  function clearSecrets() {
    form.querySelectorAll('input[type=password]').forEach(function (field) { field.value = ''; });
  }
  D('cloudOpenListBack').onclick = function () { clearSecrets(); back(); };
  form.onsubmit = function (event) {
    event.preventDefault();
    if (pending) return;
    var values = {mode:mode,provider:provider.id};
    if (accountId) {
      values.accountId = accountId;
      values.password = D('cloudOpenListPassword').value;
      var otp = D('cloudOpenListOtp').value.trim();
      if (otp) values.otp_code = otp;
    } else {
      values.preview = '1';
      values.url = D('cloudOpenListUrl').value.trim();
      values.root = D('cloudOpenListRoot').value.trim();
      values.username = D('cloudOpenListUser').value.trim();
      values.password = D('cloudOpenListPassword').value;
      if (localUrl) values.managed = '1';
      var optional = {token:'cloudOpenListToken',meta_password:'cloudOpenListMeta',otp_code:'cloudOpenListOtp'};
      Object.keys(optional).forEach(function (key) {
        var value = D(optional[key]).value;
        if (value) values[key] = value;
      });
    }
    var label = accountId ? '' : D('cloudOpenListLabel').value.trim();
    if (label) values.label = label;
    pending = submit.disabled = true;
    status.textContent = t('正在连接网盘…');
    cloudOpenListRequest('/api/cloudcore/connect/openlist',values).then(function (result) {
      if (values.preview) {
        if (!result || !result.ok || !result.previewId || !result.root)
          throw Error(result && result.error || t('无法读取网盘挂载目录'));
        if (alive()) {
          clearSecrets();
          cloudOpenListChooseRoot(provider,result,label,function () { cloudLibraryOpenList(provider,mode,back,'',localUrl); });
        } else cloudOpenListRequest('/api/cloudcore/connect/openlist',{
          mode:'instance',provider:provider.id,previewId:result.previewId,cancelPreview:'1'
        }).catch(function () {});
        return;
      }
      if (!alive()) return;
      if (!result || !result.ok || result.status !== 'connected' || !result.accountId || (accountId && result.accountId !== accountId))
        throw Error(result && result.error || t('连接失败，请检查填写的信息。'));
      clearSecrets();
      if (resume) resume(); else cloudLibraryManage(result.accountId);
    }).catch(function (error) { if (alive()) status.textContent = error.message; })
      .finally(function () { pending = submit.disabled = false; });
  };
  D(accountId ? 'cloudOpenListPassword' : localUrl ? 'cloudOpenListUser' : 'cloudOpenListUrl').focus();
}
function cloudLibraryLocalOpenList(provider, back) {
  cloudForgetConnect();
  cloudOpenPanel(provider.label + ' · ' + t('设置本机 OpenList'),
    '<p class=hint>' + esc(t('本机 OpenList 只在这台电脑上运行。首次打开网页时，请在网页里创建管理员，再添加要使用的网盘。为播放器创建只读账号，并把账号的根目录设为刚添加的网盘。')) + '</p>' +
    '<div class=cloud-library-toolbar><button class="btn pri" id=cloudOpenListStart type=button>' + esc(t('启动本机 OpenList')) + '</button>' +
    '<button class=btn id=cloudOpenListManage type=button disabled>' + esc(t('打开 OpenList 网页')) + '</button>' +
    '<button class="btn pri" id=cloudOpenListNext type=button disabled>' + esc(t('已添加网盘，选择音乐')) + '</button>' +
    '<button class=btn id=cloudOpenListStop type=button disabled>' + esc(t('停止本机 OpenList')) + '</button>' +
    '<button class=btn id=cloudOpenListUseExisting type=button>' + esc(t('连接已有 OpenList')) + '</button>' +
    '<button class=btn id=cloudOpenListBack type=button>' + esc(t('返回连接方式')) + '</button></div>' +
    '<p class=hint id=cloudOpenListLocalStatus role=status aria-live=polite></p>',true);
  var start = D('cloudOpenListStart'), manage = D('cloudOpenListManage'), next = D('cloudOpenListNext');
  var stop = D('cloudOpenListStop'), status = D('cloudOpenListLocalStatus');
  var url = '', phase = 'stopped', run = 0, timer = 0;
  var alive = function () { return S.view === 'cloud' && D('cloudOpenListStart') === start; };
  function show(state, message) {
    phase = state;
    start.disabled = state !== 'stopped';
    manage.disabled = next.disabled = state !== 'ready';
    stop.disabled = state !== 'ready' && state !== 'starting';
    status.textContent = message || '';
  }
  function request(action) {
    return cloudOpenListRequest('/api/cloudcore/connect/openlist-local',{action:action});
  }
  function current(id) { return alive() && id === run; }
  start.onclick = function () {
    if (phase !== 'stopped') return;
    var id = ++run, deadline = Date.now() + 90000;
    show('launching',t('正在启动本机 OpenList…'));
    function ready(action) {
      if (!current(id)) return;
      request(action).then(function (result) {
        if (!current(id)) return;
        if (!result || !result.ok) throw Error(result && result.error || t('无法启动本机 OpenList'));
        if (result.status === 'starting') {
          if (Date.now() >= deadline) throw Error(t('本机 OpenList 尚未就绪，可重试或连接已有 OpenList。'));
          show('starting',t('正在等待本机 OpenList 就绪，首次启动可能需要一点时间。'));
          timer = setTimeout(function () { ready('status'); }, 1000);
          return;
        }
        if (!/^http:\/\/127\.0\.0\.1:[1-9]\d{0,4}$/.test(result.url))
          throw Error(t('本机 OpenList 进程已退出，可重试或连接已有 OpenList。'));
        url = result.url;
        show('ready',t('本机 OpenList 已启动，可以打开网页添加网盘。'));
      }).catch(function (error) { if (current(id)) show('stopped',error.message); });
    }
    ready('start');
  };
  stop.onclick = function () {
    if (phase !== 'ready' && phase !== 'starting') return;
    var previous = phase, id = ++run;
    clearTimeout(timer);
    show('stopping',t('正在停止本机 OpenList…'));
    request('stop').then(function (result) {
      if (!current(id)) return;
      if (!result || !result.ok) throw Error(result && result.error || t('无法停止本机 OpenList'));
      url = '';
      show('stopped',t('本机 OpenList 已停止。'));
    }).catch(function (error) { if (current(id)) show(previous === 'ready' ? 'ready' : 'stopped',error.message); });
  };
  manage.onclick = function () { if (phase === 'ready' && url) openExternal(url); };
  next.onclick = function () { if (phase === 'ready' && url) cloudLibraryOpenList(provider,'instance',back,'',url); };
  D('cloudOpenListUseExisting').onclick = function () { cloudLibraryOpenList(provider,'instance',back); };
  D('cloudOpenListBack').onclick = function () { ++run; clearTimeout(timer); back(); };
  start.focus();
}
function cloudForgetConnect() {
  if (cloudGrantClear) cloudGrantClear();
  var session = cloudConnectPending;
  cloudConnectPending = null;
  if (!session) return;
  clearTimeout(session.timer);
  if (session.id) cloudConnectRequest('cancel', {connectionId:session.id}).catch(function () {});
  if (session.cancelPreview) session.cancelPreview();
}
var cloudOpenListOfficialSite = 'https://api.oplist.org/';

function cloudOpenListTokenValid(value) {
  return typeof value === 'string' && /^[A-Za-z0-9._~+\/=-]{6,10000}$/.test(value);
}

function cloudParseOpenListResult(raw, providers, slot) {
  var text = String(raw || '').trim();
  var fail = function (error) { return {error:t(error)}; };
  if (!text) return fail('请粘贴授权结果。');
  if (text.length > 12000) return fail('授权结果太长，请只复制官方授权结果。');
  var originPattern = /^https:\/\/api\.oplist\.org\/#([A-Za-z0-9+/_=%-]+)$/i;
  var callback = originPattern.exec(text);
  if (callback) {
    try {
      var fragment = decodeURIComponent(callback[1]);
      if (!/^[A-Za-z0-9+/_-]+={0,2}$/.test(fragment)) throw Error();
      var bytes = Uint8Array.from(atob(fragment.replace(/-/g,'+').replace(/_/g,'/')),function (c) { return c.charCodeAt(0); });
      text = new TextDecoder('utf-8',{fatal:true}).decode(bytes);
    } catch (_) { return fail('官方授权链接不完整，请重新复制授权结果。'); }
  } else if (/^[a-z][a-z\d+.-]*:\/\//i.test(text)) {
    return fail('只接受 OpenList 官方授权结果链接。');
  }
  var fields = Object.create(null), preferred = '', bare = [];
  var capabilities = providers.filter(function (item) { return !!item.openListGrant; });
  var missing = function (value) {
    return value == null || typeof value === 'string' && /^(?:undefined|null|none|nil|n\/a|nan|-)?$/i.test(value.trim());
  };
  function byDriver(driver, allowBase) {
    return capabilities.find(function (item) {
      var grant = item.openListGrant;
      return grant.issuer === driver || grant.aliases.includes(driver) ||
        allowBase && (item.id === driver || grant.aliases.some(function (alias) { return alias.split('_')[0] === driver; }));
    });
  }
  if (callback || text.charAt(0) === '{') {
    var data;
    try { data = JSON.parse(text); } catch (_) { return fail('授权结果格式错误，请重新复制。'); }
    if (!data || Array.isArray(data) || typeof data !== 'object' || !missing(data.message_err))
      return fail('授权结果无效，请在官方网页完成授权后复制。');
    if (!missing(data.server_use) && data.server_use !== true && data.server_use !== 'true')
      return fail('请在官方授权页勾选使用 OpenList 提供的参数。');
    var primary = !missing(data.driver_txt), secondary = !missing(data.driver);
    if (primary || secondary) {
      var rawDriver = primary ? String(data.driver_txt) : String(data.driver);
      if (/^(?:quarkyun_fn|quarkyun_oa|QuarkOpen|quark)$/i.test(rawDriver)) return {quarkUnsupported:true};
      var match = primary ? byDriver(data.driver_txt,false) : byDriver(data.driver,false);
      if (!match) return {unsupported:true};
      if (primary && secondary && byDriver(data.driver,true) !== match)
        return fail('授权结果的网盘标记不一致，请重新复制。');
      preferred = match.id;
    }
    ['access_token','refresh_token','region'].forEach(function (name) {
      if (!missing(data[name])) fields[name] = data[name];
    });
  } else {
    var titles = {baidu:['百度网盘','百度云盘','baidu netdisk','baidu'],115:['115 网盘','115云盘','115 cloud','115'],
      123:['123 云盘','123网盘','123 cloud','123'], onedrive:['onedrive','microsoft onedrive'],
      google:['google drive','谷歌云盘','谷歌网盘'], aliyun:['阿里云盘'], quark:['夸克网盘'],
      xunlei:['迅雷云盘'],189:['天翼云盘'],139:['中国移动云盘']};
    var lines = text.split(/\r?\n/).map(function (line) { return line.trim(); }).filter(Boolean);
    for (var i=0; i<lines.length; ++i) {
      var line = lines[i], normalized = line.toLowerCase();
      var brand = Object.keys(titles).find(function (id) { return titles[id].includes(normalized); });
      if (brand) {
        if (preferred && preferred !== brand) return fail('授权结果包含多个网盘，请只粘贴一个网盘的结果。');
        preferred = brand;
        continue;
      }
      var labelled = /^(访问令牌值?|访问\s*token|access[ _-]*token|刷新令牌值?|刷新\s*token|refresh[ _-]*token)(?:\s*(?:[（(](access|refresh)[ _-]*token[)）]|\/\s*(access|refresh)[ _-]*token))?(?=$|\s|[：:=])\s*(?:[：:=]\s*)?(.*)$/i.exec(line);
      if (labelled) {
        var key = /^(访问|access)/i.test(labelled[1]) ? 'access_token' : 'refresh_token';
        var bilingual = labelled[2] || labelled[3];
        if (bilingual && bilingual.toLowerCase() + '_token' !== key)
          return fail('授权结果的令牌标签与内容不一致，请从官方网页重新复制。');
        var value = labelled[4] || lines[++i] || '';
        if (!missing(value)) {
          if (Object.prototype.hasOwnProperty.call(fields,key)) return fail('授权结果包含重复的令牌，请重新复制。');
          fields[key] = value;
        }
      } else if (!missing(line)) bare.push(line);
    }
    if (bare.length > 2 || (bare.length === 2 && (fields.access_token || fields.refresh_token)))
      return fail('授权结果包含多余内容，请重新复制。');
    if (bare.length === 2) {
      if (/^122\./.test(bare[0]) && /^121\./.test(bare[1])) bare.reverse();
      fields.access_token = bare[0]; fields.refresh_token = bare[1];
    }
    else if (bare.length === 1 && /^121\./.test(bare[0]) && !fields.access_token) fields.access_token = bare[0];
    else if (bare.length === 1 && /^122\./.test(bare[0]) && !fields.refresh_token) fields.refresh_token = bare[0];
    else if (bare.length === 1 && slot && !fields.access_token && !fields.refresh_token) fields[slot] = bare[0];
    else if (bare.length === 1 && !fields.refresh_token) fields.refresh_token = bare[0];
    else if (bare.length === 1 && !fields.access_token) fields.access_token = bare[0];
    else if (bare.length) return fail('授权结果包含多余内容，请重新复制。');
  }
  if (/^121\./.test(fields.refresh_token || '') || /^122\./.test(fields.access_token || ''))
    return fail('授权结果的令牌标签与内容不一致，请从官方网页重新复制。');
  if (/^122\./.test(fields.refresh_token || '') || /^121\./.test(fields.access_token || '')) {
    if (preferred && preferred !== 'baidu') return fail('授权结果的网盘标记不一致，请重新复制。');
    preferred = 'baidu';
  }
  if (fields.access_token !== undefined && !cloudOpenListTokenValid(fields.access_token))
    return fail('未找到有效的访问令牌，请检查刚复制的内容。');
  if ((!slot || fields.refresh_token !== undefined) && !cloudOpenListTokenValid(fields.refresh_token))
    return fail('未找到有效的刷新令牌，请检查刚复制的内容。');
  if (fields.access_token === undefined && fields.refresh_token === undefined)
    return fail('未找到有效的刷新令牌，请检查刚复制的内容。');
  var candidates = capabilities.filter(function (item) { return !preferred || item.id === preferred; });
  if (!candidates.length) return {unsupported:true};
  if (fields.region !== undefined) {
    candidates = candidates.filter(function (item) {
      return (item.openListGrant.regions || []).some(function (region) { return region.id === fields.region; });
    });
    if (!candidates.length) return {unsupported:true};
  }
  return {fields:fields,candidates:candidates,provider:preferred ? candidates[0] : null};
}

function cloudOpenListGrantFailure(reply) {
  if (!reply || reply.ok !== false)
    return t('播放器返回的连接结果格式异常。请先在网盘管理中确认是否已连接，再重试。');
  switch (reply.code) {
    case 'openlist_reauth_required': return t('网盘授权已失效。请在 OpenList 官方网页重新授权，再粘贴新结果。');
    case 'openlist_access_rejected':
      return t('百度网盘未接受续期后的访问令牌。请在 OpenList 官方网页核对授予的访问权限，再重新授权。');
    case 'openlist_renew_unavailable':
      return t('OpenList 的授权续期服务暂时无法完成请求。请稍后再试，或从官方授权页重新取得两个令牌，分别填入对应输入框。');
    case 'openlist_permission_denied': return t('网盘拒绝访问。请在 OpenList 官方网页核对授权权限，再重新授权。');
    case 'openlist_rate_limited': return t('网盘暂时限制了请求次数。请稍等片刻，再点连接。');
    case 'openlist_network_error': return t('播放器无法连通网盘服务。请检查网络，再点连接。');
    case 'openlist_upstream_error':
      return t(reply.stage === 'list_root' ?
        '读取网盘根目录失败。请在网盘官网确认目录可以打开，再点连接。' :
        '网盘服务连接失败，暂时无法确定原因。请确认网盘官网可以访问，再点连接。');
    case 'openlist_invalid_config': return t('网盘或授权字段不匹配。请核对网盘，再从 OpenList 官方网页复制完整结果。');
    case 'openlist_component_unavailable': return t('本机网盘组件暂不可用。请重启播放器，仍失败请检查播放器更新。');
    case 'openlist_save_failed': return t('播放器无法保存网盘连接。请检查播放器目录是否可以写入，再点连接。');
  }
  switch (reply.error) {
    case '请选择有效的网盘':
    case '请选择有效的 OpenList 连接方式':
    case 'OpenList 授权来源或令牌字段与当前网盘不匹配':
    case '连接设置包含无效字符':
      return t('网盘或授权字段不匹配。请核对网盘，再从 OpenList 官方网页复制完整结果。');
    case '本机网盘组件未提供 OpenList 连接功能':
    case '网盘组件暂不可用':
    case '本机网盘组件版本过旧，请更新播放器':
      return t('本机网盘组件暂不可用。请重启播放器，仍失败请检查播放器更新。');
    case '最多可保存 32 个网盘连接':
      return t('已达到 32 个网盘连接上限。请在网盘管理中移除不用的连接，再添加。');
    case '暂时无法为网盘连接生成标识':
    case '暂时无法保存网盘连接，请检查播放器目录的写入权限':
      return t('播放器无法保存网盘连接。请检查播放器目录是否可以写入，再点连接。');
    case '无法读取网盘目录，请检查授权、目录及访问权限':
      return t('读取网盘根目录失败。请在网盘官网确认目录可以打开，再点连接。');
  }
  return t('网盘服务连接失败，暂时无法确定原因。请确认网盘官网可以访问，再点连接。');
}

function cloudOpenListGrantConnected(reply) {
  return reply && reply.ok === true && reply.status === 'connected' &&
    typeof reply.accountId === 'string' && !!reply.accountId.trim();
}

function cloudOpenListGrantRequestFailure(error) {
  if (error && error.kind === 'timeout')
    return t('等待连接超时。请先在网盘管理中确认是否已连接，再重试。');
  if (error && error.kind === 'response') return cloudOpenListGrantFailure(null);
  return t('无法与本机播放器通信。请先在网盘管理中确认是否已连接，再重试。');
}

function cloudOpenListGrantManage(accountId, alive, status) {
  try {
    cloudLibraryManage(accountId);
  } catch (_) {
    var message = t('网盘已连接，但未能打开音乐选择页。请从网盘管理打开此连接。');
    if (alive()) status.textContent = message;
    else toast(message);
  }
}

function cloudLibraryQuarkCookie(provider, back, existing) {
  cloudForgetConnect();
  var editId = existing && existing.id || '';
  var title = (provider && provider.label || t('夸克网盘')) + ' · ' + t(editId ? '修改 Cookie 连接' : 'Cookie 连接');
  cloudOpenPanel(title,
    '<div class=cloud-grant-flow>' +
    '<section class=cloud-grant-step aria-labelledby=cloudQuarkGuideTitle><h3 id=cloudQuarkGuideTitle>' + esc(t('获取夸克网页 Cookie')) + '</h3>' +
    '<p class=hint>' + esc(t('打开夸克网盘网页版并登录后，按 F12 打开开发者工具 → 网络(Network)，复制任意请求中的 Cookie 请求头粘贴到下方。')) + '</p>' +
    '<button class=btn id=cloudQuarkOpenWeb type=button>' + esc(t('打开夸克网盘网页')) + '</button></section>' +
    '<form id=cloudQuarkForm class=cloud-grant-step autocomplete=off aria-labelledby=cloudQuarkFormTitle><h3 id=cloudQuarkFormTitle>' +
    esc(t('连接设置')) + '</h3>' +
    '<label for=cloudQuarkCookie>' + esc(t('网页 Cookie')) + '</label>' +
    '<input id=cloudQuarkCookie type=password maxlength=12000 autocomplete=off spellcheck=false autocapitalize=off' +
    (editId ? ' placeholder="' + esc(t('留空沿用已保存的 Cookie')) + '"' : '') + '>' +
    '<label for=cloudQuarkRoot>' + esc(t('起始文件夹 ID（根目录填 0）')) + '</label>' +
    '<input id=cloudQuarkRoot type=text maxlength=256 autocomplete=off spellcheck=false value="' + esc(existing && existing.root || '0') + '">' +
    '<label for=cloudQuarkLabel>' + esc(t('网盘显示名称（选填）')) + '</label>' +
    '<input id=cloudQuarkLabel type=text maxlength=64 value="' + esc(existing && existing.label || '') + '">' +
    '<p id=cloudQuarkStatus class=hint role=status aria-live=polite></p>' +
    '<div class=cloud-grant-actions><button class="btn pri" type=submit id=cloudQuarkSubmit>' + esc(t(editId ? '保存并重新连接' : '连接并选择音乐')) +
    '</button><button class=cloud-grant-link type=button id=cloudQuarkReveal aria-pressed=false>' + esc(t('显示 Cookie')) +
    '</button></div></form></div>',false);
  var form = D('cloudQuarkForm'), cookie = D('cloudQuarkCookie'), root = D('cloudQuarkRoot'), label = D('cloudQuarkLabel');
  var submit = D('cloudQuarkSubmit'), reveal = D('cloudQuarkReveal'), status = D('cloudQuarkStatus');
  var visible = false, pending = false;
  var alive = function () { return S.view === 'cloud' && D('cloudQuarkForm') === form; };
  function clearSecret() { cookie.value = ''; }
  if (D('cloudPanelBack')) D('cloudPanelBack').onclick = function () { clearSecret(); back(); };
  D('cloudQuarkOpenWeb').onclick = function () { openExternal('https://pan.quark.cn/'); cookie.focus(); };
  reveal.onclick = function () {
    visible = !visible;
    cookie.type = visible ? 'text' : 'password';
    reveal.setAttribute('aria-pressed',visible ? 'true' : 'false');
    reveal.textContent = t(visible ? '隐藏 Cookie' : '显示 Cookie');
  };
  form.onsubmit = function (event) {
    event.preventDefault();
    if (pending) return;
    var rawCookie = cookie.value.replace(/[\r\n]+/g,' ').trim().replace(/^cookie\s*:\s*/i,'').trim();
    if (!editId && !rawCookie) {
      status.textContent = t('请填写有效的夸克网盘网页 Cookie');
      cookie.focus();
      return;
    }
    var values = {provider:'quark',root:(root.value || '').trim() || '0'};
    if (editId) values.id = editId;
    if (rawCookie) values['field.cookie'] = rawCookie;
    if (label.value.trim()) values.label = label.value.trim();
    pending = submit.disabled = cookie.disabled = root.disabled = label.disabled = reveal.disabled = true;
    status.textContent = t('正在连接夸克网盘…');
    cloudOpenListRequest('/api/cloudcore/config',values).then(function (reply) {
      if (!alive()) return;
      if (!reply || !reply.ok) {
        status.textContent = reply && reply.error || t('夸克网盘连接失败，请检查 Cookie 是否完整有效。');
        return;
      }
      clearSecret();
      cloudOpenListGrantManage(editId || reply.activeId || reply.accountId,alive,status);
    },function (error) {
      if (alive()) status.textContent = cloudOpenListGrantRequestFailure(error);
    }).finally(function () {
      pending = submit.disabled = cookie.disabled = root.disabled = label.disabled = reveal.disabled = false;
    });
  };
  cookie.focus();
}

function cloudLibraryAdd(providers, standalone) {
  cloudForgetConnect();
  cloudLibraryGrantPanel(providers,standalone,null,function () { cloudLibraryHome(false); });
}

function cloudLibraryGrantPanel(providers, standalone, fixedProvider, back) {
  var supported = providers.filter(function (item) { return !!item.openListGrant; });
  var instances = providers.some(function (item) { return item.openListInstance; });
  var quark = !fixedProvider && providers.find(function (item) { return item.id === 'quark'; });
  var showQuark = !!(quark && (quark.quarkQr || quark.quarkCookie));
  cloudOpenPanel(fixedProvider ? fixedProvider.label + ' · ' + t('OpenList 授权') : t('添加网盘'),
    '<div class=cloud-grant-flow>' + (showQuark ?
    '<section class=cloud-grant-step aria-labelledby=cloudGrantQuarkTitle><h3 id=cloudGrantQuarkTitle>' + esc(t('夸克网盘直连')) + '</h3>' +
    '<p class=hint>' + esc(t('内置 OpenList QuarkTV 与网页 Cookie 直连，无需配置开放平台或搭建外部 OpenList 服务。')) + '</p>' +
    '<div class=cloud-grant-actions>' +
    (quark.quarkQr ? '<button class="btn pri" id=cloudGrantQuarkQR type=button>' + esc(t('夸克扫码登录')) + '</button>' : '') +
    (quark.quarkCookie ? '<button class=btn id=cloudGrantQuarkCookie type=button>' + esc(t('使用 Cookie 连接')) + '</button>' : '') +
    '</div></section>' : '') + (supported.length ?
    '<section class=cloud-grant-step aria-labelledby=cloudGrantWebTitle><h3 id=cloudGrantWebTitle>' + esc(t('网页授权')) + '</h3>' +
    '<p class=hint>' + esc(t('在官方网页选择网盘，勾选使用 OpenList 提供的参数，由 OpenList 提供授权和后续续期。')) + '</p>' +
    '<button class=btn id=cloudGrantOpen type=button>' + esc(t('打开 OpenList 官方授权页')) + '</button>' +
    '<details class=cloud-grant-details><summary>' + esc(t('支持的网盘和权限')) + '</summary><p class=hint>' +
    supported.map(function (item) { return esc(item.label); }).join('、') + '</p><p class=hint>' +
    esc(t('共享授权可能包含写权限，请在官方网页核对后决定是否同意。')) + '</p>' +
    (supported.some(function (item) { return item.id === '115'; }) ? '<p class=hint>' +
      esc(t('115 请选非 UID 的验证登录。授权页列出查看、增删修改文件和获取头像昵称的权限。')) + '</p>' : '') +
    '</details></section>' +
    '<form id=cloudGrantForm class=cloud-grant-step autocomplete=off aria-labelledby=cloudGrantHeading><h3 id=cloudGrantHeading>' +
    esc(t('回填授权结果')) + '</h3><p class=hint id=cloudGrantHint>' +
    esc(t('按 OpenList 页面上的名称分别粘贴。')) + ' ' + esc(t('也可以在任一框粘贴官方完整结果。')) + '</p>' +
    '<label for=cloudGrantAccess>' + esc(t('访问令牌 / Access Token')) + '</label>' +
    '<input id=cloudGrantAccess type=password maxlength=12000 autocomplete=off spellcheck=false autocapitalize=off aria-describedby=cloudGrantHint>' +
    '<label for=cloudGrantRefresh>' + esc(t('刷新令牌 / Refresh Token')) + '</label>' +
    '<input id=cloudGrantRefresh type=password maxlength=12000 autocomplete=off spellcheck=false autocapitalize=off aria-describedby=cloudGrantHint>' +
    '<div id=cloudGrantChoice hidden><label for=cloudGrantProvider>' + esc(t('这段授权结果来自哪个网盘？')) +
    '<select id=cloudGrantProvider><option value="">' + esc(t('请选择网盘')) + '</option>' +
    supported.map(function (item) { return '<option value="' + esc(item.id) + '">' + esc(item.label) + '</option>'; }).join('') +
    '</select></label></div>' +
    (fixedProvider ? '<details class=cloud-grant-details><summary>' + esc(t('其他访问设置')) + '</summary>' +
      '<label for=cloudGrantLabel>' + esc(t('网盘显示名称（选填）')) + '</label>' +
      '<input id=cloudGrantLabel type=text maxlength=64></details>' : '') +
    '<p id=cloudGrantStatus class=hint role=status aria-live=polite></p>' +
    '<div class=cloud-grant-actions><button class="btn pri" type=submit id=cloudGrantSubmit disabled>' + esc(t('连接并选择音乐')) +
    '</button><button class=cloud-grant-link type=button id=cloudGrantReveal aria-pressed=false>' + esc(t('显示授权结果')) + '</button></div></form>' :
    '<p class=hint>' + esc(t('当前组件未提供 OpenList 公共授权。')) + '</p>') +
    (fixedProvider ? '' : '<details class=cloud-grant-details><summary id=cloudGrantAlternatives>' + esc(t('其他连接方式')) + '</summary><div class=cloud-grant-actions>' +
    (instances ? '<button class=btn type=button id=cloudGrantInstance>' + esc(t('连接已有 OpenList')) + '</button>' : '') +
    '<button class=btn type=button id=cloudGrantOther>' + esc(t('其他添加方式')) + '</button></div></details>') + '</div>',standalone);
  var form = D('cloudGrantForm');
  var reopenPanel = function () { cloudLibraryGrantPanel(providers,standalone,fixedProvider,back); };
  if (D('cloudGrantQuarkQR')) D('cloudGrantQuarkQR').onclick = function () {
    cloudLibraryChooseConnection(providers,false,'quark',reopenPanel,false,true);
  };
  if (D('cloudGrantQuarkCookie')) D('cloudGrantQuarkCookie').onclick = function () {
    cloudLibraryQuarkCookie(quark,reopenPanel);
  };
  function other(instanceOnly) {
    var alternatives = providers.map(function (item) { return Object.assign({},item,{openListGrantUrl:'',openListGrant:null}); });
    cloudLibraryChooseConnection(alternatives,false,'',function () { cloudLibraryAdd(providers,standalone); },instanceOnly);
  }
  if (D('cloudGrantOther')) D('cloudGrantOther').onclick = function () { other(false); };
  if (D('cloudGrantInstance')) D('cloudGrantInstance').onclick = function () { other(true); };
  if (!form) return;
  var access = D('cloudGrantAccess'), refresh = D('cloudGrantRefresh');
  var inputs = {access_token:access,refresh_token:refresh};
  var submit = D('cloudGrantSubmit'), reveal = D('cloudGrantReveal'), status = D('cloudGrantStatus');
  var chooser = D('cloudGrantChoice'), chosen = D('cloudGrantProvider');
  var visible = false, pending = false, accepted = false, provider = null;
  var evidence = Object.create(null);
  var invalid = Object.create(null);
  var alive = function () { return S.view === 'cloud' && D('cloudGrantForm') === form; };
  function clearSecrets() {
    access.value = refresh.value = '';
    evidence = Object.create(null);
    cloudGrantClear = null;
  }
  cloudGrantClear = clearSecrets;
  if (D('cloudPanelBack')) D('cloudPanelBack').onclick = function () { clearSecrets(); back(); };
  D('cloudGrantOpen').onclick = function () {
    openExternal(fixedProvider && fixedProvider.openListGrantUrl || cloudOpenListOfficialSite);
    access.focus();
  };
  reveal.onclick = function () {
    visible = !visible;
    access.type = refresh.type = visible ? 'text' : 'password';
    reveal.setAttribute('aria-pressed',visible ? 'true' : 'false');
    reveal.textContent = t(visible ? '隐藏授权结果' : '显示授权结果');
  };
  form.onsubmit = function (event) {
    event.preventDefault();
    if (pending || accepted) return;
    validate();
    if (submit.disabled || !provider) return;
    var fields = readFields();
    var values = {mode:'grant',provider:provider.id,issuer:provider.openListGrant.issuer,openlistConsent:'1'};
    provider.openListGrant.inputs.forEach(function (field) {
      if (['access_token','refresh_token','region'].includes(field.id) && fields[field.id]) values[field.id] = fields[field.id];
    });
    var label = D('cloudGrantLabel');
    if (label && label.value.trim()) values.label = label.value.trim();
    pending = submit.disabled = access.disabled = refresh.disabled = chosen.disabled = reveal.disabled = true;
    status.textContent = tf('正在连接 {0}…',[provider.label]);
    cloudOpenListRequest('/api/cloudcore/connect/openlist',values).then(function (reply) {
      if (!alive()) return;
      if (!cloudOpenListGrantConnected(reply)) {
        status.textContent = cloudOpenListGrantFailure(reply);
        return;
      }
      accepted = true;
      clearSecrets();
      cloudOpenListGrantManage(reply.accountId,alive,status);
    },function (error) {
      if (alive()) status.textContent = cloudOpenListGrantRequestFailure(error);
    }).finally(function () {
      pending = access.disabled = refresh.disabled = chosen.disabled = reveal.disabled = false;
      if (!accepted && alive()) submit.disabled = false;
    });
  };
  function issuerEvidence() {
    return [evidence.refresh_token,evidence.access_token].find(function (entry) { return entry && entry.provider; });
  }
  function regionEvidence() {
    return [evidence.refresh_token,evidence.access_token].find(function (entry) { return entry && entry.region; });
  }
  function readFields() {
    var region = regionEvidence();
    return {access_token:access.value.trim(),refresh_token:refresh.value.trim(),region:region && region.region};
  }
  function validate() {
    var fields = readFields();
    var baidu = /^121\./.test(fields.access_token) || /^122\./.test(fields.refresh_token);
    var issuer = issuerEvidence();
    var recognized = issuer && issuer.provider || (baidu ? supported.find(function (item) { return item.id === 'baidu'; }) : null);
    var candidates = fields.region ? regionEvidence().candidates : supported;
    provider = recognized || fixedProvider || candidates.find(function (item) { return item.id === chosen.value; });
    Array.from(chosen.options).forEach(function (option) {
      option.hidden = option.disabled = !!option.value && !candidates.some(function (item) { return item.id === option.value; });
    });
    chooser.hidden = !!(recognized || fixedProvider || (!fields.access_token && !fields.refresh_token));
    var error = invalid.access_token || invalid.refresh_token;
    if (!error && fields.access_token && !cloudOpenListTokenValid(fields.access_token))
      error = t('未找到有效的访问令牌，请检查刚复制的内容。');
    if (!error && fields.refresh_token && !cloudOpenListTokenValid(fields.refresh_token))
      error = t('未找到有效的刷新令牌，请检查刚复制的内容。');
    if (!error && (/^121\./.test(fields.refresh_token) || /^122\./.test(fields.access_token)))
      error = t('授权结果的令牌标签与内容不一致，请从官方网页重新复制。');
    if (!error && baidu && (!provider || provider.id !== 'baidu' || chosen.value && chosen.value !== 'baidu'))
      error = t('授权结果的网盘标记不一致，请重新复制。');
    if (!error && provider && fields.region && !(provider.openListGrant.regions || []).some(function (region) {
      return region.id === fields.region;
    })) error = t('网盘或授权字段不匹配。请核对网盘，再从 OpenList 官方网页复制完整结果。');
    var missing = provider && provider.openListGrant.inputs.find(function (field) {
      return field.required && !fields[field.id];
    });
    Object.keys(inputs).forEach(function (slot) {
      var required = provider && provider.openListGrant.inputs.some(function (field) { return field.id === slot && field.required; });
      inputs[slot].setAttribute('aria-required',required ? 'true' : 'false');
    });
    submit.disabled = !!(pending || accepted || error || !provider || missing);
    status.textContent = error || (provider ? tf(recognized ? '已识别网盘：{0}。请核对后连接。' : '已选择网盘：{0}。',[provider.label]) : '');
    if (!error && provider && provider.id === 'baidu') status.textContent += ' ' + t('百度网盘的访问令牌选填。');
    if (!error && provider && provider.id === '115') status.textContent += ' ' + t('115 网盘的两个令牌都必填。');
    if (!error && missing && (fields.access_token || fields.refresh_token)) {
      if (missing.id === 'access_token') status.textContent += ' ' + t('请填写访问令牌。');
      if (missing.id === 'refresh_token') status.textContent += ' ' + t('请填写刷新令牌。');
    }
  }
  function update(slot, raw, previous) {
    var otherSlot = slot === 'access_token' ? 'refresh_token' : 'access_token';
    var original = readFields();
    original[slot] = previous.trim();
    delete invalid[slot];
    if (!raw.trim()) {
      inputs[slot].value = '';
      delete evidence[slot];
      if (!inputs[otherSlot].value.trim()) {
        chosen.value = '';
      }
      validate();
      return;
    }
    var result = cloudParseOpenListResult(raw,providers,slot);
    var error = result.error || (result.quarkUnsupported ?
      t('夸克公共令牌缺少配套应用密钥，请改用上方「夸克扫码登录」或「使用 Cookie 连接」。') :
      result.unsupported ? t('这个网盘暂不支持公共授权。可连接已有 OpenList 的挂载目录。') : '');
    if (!error) {
      var currentId = fixedProvider && fixedProvider.id || chosen.value;
      var knownBaidu = /^121\./.test(original.access_token) || /^122\./.test(original.refresh_token);
      var issuer = issuerEvidence();
      var sourceId = issuer && issuer.provider.id || (knownBaidu ? 'baidu' : '');
      var resultId = result.provider && result.provider.id;
      var resultRegion = result.fields.region;
      var isPair = result.fields.access_token && result.fields.refresh_token;
      if ((resultId && (currentId && currentId !== resultId || sourceId && sourceId !== resultId)) ||
          (resultRegion && original.region && resultRegion !== original.region) ||
          (!isPair && result.fields[otherSlot] && original[otherSlot] && result.fields[otherSlot] !== original[otherSlot])) {
        error = t('两框中的授权结果有冲突。请清空两框，再粘贴同一次授权的结果。');
      }
    }
    if (error) {
      invalid[slot] = error;
    } else {
      var parsedEvidence = result.provider || result.fields.region ?
        {provider:result.provider,region:result.fields.region,candidates:result.candidates} : null;
      Object.keys(inputs).forEach(function (key) {
        if (!result.fields[key]) return;
        if (parsedEvidence) evidence[key] = parsedEvidence;
        else if (result.fields[key] !== original[key] || (result.fields.access_token && result.fields.refresh_token)) delete evidence[key];
      });
      inputs[slot].value = result.fields[slot] || original[slot];
      if (result.fields[otherSlot]) {
        inputs[otherSlot].value = result.fields[otherSlot];
        delete invalid[otherSlot];
      }
      if (result.fields[otherSlot] && !result.fields[slot]) inputs[otherSlot].focus();
    }
    validate();
  }
  Object.keys(inputs).forEach(function (slot) {
    var field = inputs[slot];
    var previous = '';
    field.onbeforeinput = function () { previous = field.value; };
    field.oninput = function () {
      update(slot,field.value,previous);
      previous = '';
    };
    field.onpaste = function (event) {
      if (!event.clipboardData) return;
      var raw = event.clipboardData.getData('text/plain');
      if (!raw.trim()) return;
      event.preventDefault();
      update(slot,raw,field.value);
    };
  });
  chosen.onchange = validate;
  validate();
}
function cloudLibraryChooseConnection(providers, standalone, previousProvider, backToAdd, instanceOnly, autoBegin) {
  cloudForgetConnect();
  var commercial = providers.filter(function (provider) {
    return !!cloudProviderMarks[provider.id] && (!instanceOnly || provider.openListInstance);
  }).map(function (provider) {
    return provider.openListGrant && !provider.openListGrantUrl ?
      Object.assign({},provider,{openListGrantUrl:provider.openListGrant.url}) : provider;
  });
  cloudOpenPanel(t('添加网盘'), '<fieldset class=cloud-vendors><legend>' + esc(t('选择网盘厂商')) + '</legend>' +
    commercial.map(function (provider, i) {
      return '<label class=cloud-vendor><input type=radio name=cloudVendor value=' + i + '>' +
        cloudProviderMark(provider.id) + '<span>' + esc(provider.label) + '</span></label>';
    }).join('') + '</fieldset><div id=cloudConnectActions class=cloud-connect-actions></div>' +
    '<p id=cloudConnectStatus class=hint aria-live=polite role=status></p>' +
    '<details class=cloud-more><summary>' + esc(t('自定义连接')) + '</summary><p class=hint>' +
    esc(t('连接 WebDAV、本地目录，或使用获批的开放平台凭据。')) +
    '</p><button class=btn type=button id=cloudAdvancedBase>' + esc(t('打开高级连接')) + '</button></details>', standalone);
  var actions = D('cloudConnectActions'), status = D('cloudConnectStatus');
  if (backToAdd && D('cloudPanelBack')) D('cloudPanelBack').onclick = backToAdd;
  var current = commercial.find(function (provider) { return provider.id === previousProvider; }) || null;
  var alive = function () { return S.view === 'cloud' && actions === D('cloudConnectActions'); };
  D('cloudAdvancedBase').onclick = function () { cloudForgetConnect(); cloudLibraryAdvanced('local'); };
  function say(value) { if (alive()) status.textContent = value || ''; }
  function importMode(provider) { return /^(officialImport|localImport|openlistGrant|openlistInstance)$/.test(provider.defaultMode || ''); }
  function openList(mode, launchGrantPage) {
    var provider = current;
    var back = function () { cloudLibraryChooseConnection(providers,standalone,provider.id,backToAdd,instanceOnly); };
    if (mode === 'local') { cloudLibraryLocalOpenList(provider,back); return; }
    cloudLibraryOpenList(provider,mode,back);
    if (launchGrantPage && mode === 'grant') openExternal(provider.openListGrantUrl);
  }
  function offerImport(provider, route, launch) {
    var embedded = cloudHasOfficialWindow({provider:provider.id,officialWeb:route.embedded || provider.officialWeb});
    var accountId = route.importAccountId || 'official:' + provider.id;
    var officialUrl = route.officialUrl || provider.officialUrl;
    if (launch && embedded && WV) wcmd('cloudweb:' + provider.id);
    else if (launch && officialUrl) openExternal(officialUrl);
    cloudLibraryManage(accountId,{officialUrl:officialUrl});
    if (!launch || embedded || officialUrl || !WV) return;
    var picker = D('cloudLibraryPicker');
    cloudLibraryPickImport(accountId,'file').then(function (added) {
      if (added && picker === D('cloudLibraryPicker')) loadCloudLibrarySettings(true);
    }).catch(function (error) { if (picker === D('cloudLibraryPicker')) toast(error.message); });
  }
  function draw(state) {
    if (!alive()) return;
    var primary = !current ? t('继续') : instanceOnly ? t('连接已有 OpenList') : current.quarkQr ? t('夸克扫码登录') : importMode(current) ? t(current.openListGrantUrl ?
      '通过 OpenList 授权' : current.openListLocal ? '设置本机 OpenList' :
      current.openListInstance ? '连接已有 OpenList' : '导入已下载音频') :
      current.managedReadOnlyViaRclone ? t('使用 rclone 授权') : t('授权连接');
    var sharedGoogle = current && current.id === 'google' && current.managedReadOnlyViaRclone;
    var safeQrImage = state && typeof state.qrImage === 'string' && /^[A-Za-z0-9+/=]{16,32768}$/.test(state.qrImage) ? state.qrImage : '';
    actions.innerHTML = '<button class="btn pri" id=cloudConnectPrimary type=button' + (!current || state ? ' disabled' : '') +
      '>' + esc(primary) + '</button>' +
      (!instanceOnly && current && current.quarkCookie && !state ?
        '<button class=btn id=cloudConnectQuarkCookie type=button>' + esc(t('使用 Cookie 连接')) + '</button>' : '') +
      (state && state.verificationUrl ?
      '<button class=btn id=cloudConnectOpen type=button>' + esc(t('打开官方授权页')) + '</button>' : '') +
      (state && state.userCode ? '<code>' + esc(state.userCode) + '</code>' : '') +
      (state && state.qrContent ? '<canvas id=cloudConnectQR role=img aria-label="' + esc(t('官方授权二维码')) + '"></canvas>' : '') +
      (safeQrImage ? '<img id=cloudConnectQRImg class=cloud-qr-img width=180 height=180 alt="' + esc(t('官方授权二维码')) +
        '" src="data:image/png;base64,' + safeQrImage + '">' : '') +
      (state ? '<button class=btn id=cloudConnectStop type=button>' + esc(t('取消授权')) + '</button>' : '') +
      (current && current.openListInstance && (!importMode(current) || current.openListGrantUrl || current.openListLocal) ?
        '<button class=btn id=cloudConnectOpenList type=button>' + esc(t('连接已有 OpenList')) + '</button>' : '') +
      (current && current.openListLocal && (!importMode(current) || current.openListGrantUrl) ?
        '<button class=btn id=cloudConnectOpenListLocal type=button>' + esc(t('设置本机 OpenList')) + '</button>' : '') +
      (current && current.openListGrantUrl && !importMode(current) ?
        '<button class=btn id=cloudConnectOpenListGrant type=button>' + esc(t('通过 OpenList 授权')) + '</button>' : '') +
      (current && current.openListInstance && importMode(current) && !current.openListGrantUrl && !current.openListLocal ?
        '<p class=hint>' + esc(t('需要一个已挂载该网盘的 OpenList 服务。')) + '</p>' : '') +
      (current && current.managedReadOnlyViaRclone ? '<p class=hint>' +
        esc(t('通过 rclone 以只读方式访问。')) + '</p>' : '') +
      (sharedGoogle ? '<p class=hint>' + esc(t('Google Drive 的共享授权即将停用，可改用自己的应用授权。')) +
        ' <button class=btn id=cloudConnectOwn type=button>' + esc(t('使用自有授权')) + '</button></p>' : '') +
      (current ? '<details class=cloud-more><summary>' + esc(t('其他添加方式')) + '</summary><p class=hint>' +
        esc(t('可选择官网下载的音频或同步到电脑的目录。')) + '</p>' +
        '<button class=btn id=cloudConnectImport type=button>' + esc(t('从电脑导入')) + '</button> ' +
        '<button class=btn id=cloudConnectSync type=button>' + esc(t('接入官方同步盘')) + '</button> ' +
        (current.officialUrl || cloudHasOfficialWindow({provider:current.id,officialWeb:current.officialWeb}) ?
        '<button class=btn id=cloudConnectOfficial type=button>' + esc(t('打开官网并导入')) + '</button> ' : '') +
        '<button class=btn id=cloudConnectAdvanced type=button>' + esc(t('打开高级连接')) + '</button></details>' : '');
    D('cloudConnectPrimary').onclick = begin;
    if (D('cloudConnectQuarkCookie')) D('cloudConnectQuarkCookie').onclick = function () {
      var provider = current;
      cloudForgetConnect();
      cloudLibraryQuarkCookie(provider, function () {
        cloudLibraryChooseConnection(providers,standalone,provider.id,backToAdd,instanceOnly);
      });
    };
    if (D('cloudConnectOpenList')) D('cloudConnectOpenList').onclick = function () { openList('instance'); };
    if (D('cloudConnectOpenListLocal')) D('cloudConnectOpenListLocal').onclick = function () { openList('local'); };
    if (D('cloudConnectOpenListGrant')) D('cloudConnectOpenListGrant').onclick = function () { openList('grant',true); };
    if (D('cloudConnectStop')) D('cloudConnectStop').onclick = function () { cloudForgetConnect(); draw(); say(t('已取消授权')); };
    if (D('cloudConnectOpen')) D('cloudConnectOpen').onclick = function () { openExternal(state.verificationUrl); };
    var canvas = D('cloudConnectQR');
    if (canvas) {
      var qr = qrcodegen.QrCode.encodeText(state.qrContent,qrcodegen.QrCode.Ecc.MEDIUM);
      var step = Math.max(2,Math.floor(180/(qr.size+8)));
      canvas.width = canvas.height = step*(qr.size+8);
      var ctx = canvas.getContext('2d');
      ctx.fillStyle = 'white';
      ctx.fillRect(0,0,canvas.width,canvas.height);
      ctx.fillStyle = 'black';
      for (var y=0;y<qr.size;++y) for (var x=0;x<qr.size;++x)
        if (qr.getModule(x,y)) ctx.fillRect((x+4)*step,(y+4)*step,step,step);
    }
    if (D('cloudConnectImport')) D('cloudConnectImport').onclick = function () { cloudForgetConnect(); offerImport(current,{},false); };
    if (D('cloudConnectSync')) D('cloudConnectSync').onclick = function () { cloudForgetConnect(); cloudLibrarySync(current.id); };
    if (D('cloudConnectOfficial')) D('cloudConnectOfficial').onclick = function () {
      cloudForgetConnect(); offerImport(current,{},true);
    };
    if (D('cloudConnectAdvanced')) D('cloudConnectAdvanced').onclick = function () { cloudForgetConnect(); cloudLibraryAdvanced(current.id); };
    if (D('cloudConnectOwn')) D('cloudConnectOwn').onclick = D('cloudConnectAdvanced').onclick;
  }
  function result(session, value) {
    if (!alive() || cloudConnectPending !== session) {
      if (value && value.connectionId) cloudConnectRequest('cancel', {connectionId:value.connectionId}).catch(function () {});
      return;
    }
    if (!value || !value.ok) throw Error(value && value.error || t('官方授权失败'));
    session.id = value.connectionId || session.id;
    if (value.status === 'connected' && value.accountId) {
      cloudConnectPending = null;
      cloudLibraryManage(value.accountId);
    } else if (value.status === 'actionRequired') {
      cloudConnectPending = null;
      if (value.mode === 'officialImport' || value.mode === 'localImport') {
        if (current.openListGrantUrl || current.openListLocal || current.openListInstance)
          openList(current.openListGrantUrl ? 'grant' : current.openListLocal ? 'local' : 'instance');
        else offerImport(current,value,false);
      }
      else { draw(); say(value.error || t('此网盘需要应用凭据，可在高级连接中填写。')); }
    } else if (value.status === 'waiting' && session.id) {
      var verificationUrl = value.verificationUrl || session.verificationUrl;
      var userCode = value.userCode || session.userCode;
      var qrContent = value.qrContent || session.qrContent;
      var qrImage = value.qrImage || session.qrImage;
      if (verificationUrl !== session.verificationUrl || userCode !== session.userCode ||
          qrContent !== session.qrContent || qrImage !== session.qrImage) {
        session.verificationUrl = verificationUrl;
        session.userCode = userCode;
        session.qrContent = qrContent;
        session.qrImage = qrImage;
        draw(session);
        if (verificationUrl && WV) openExternal(verificationUrl);
      }
      say(qrContent || qrImage ? t('请用厂商手机应用扫码并确认授权。') :
        userCode ? t('请在官网输入短码并确认授权。') : t('等待你在官网确认授权…'));
      session.timer = setTimeout(function () {
        if (cloudConnectPending !== session) return;
        if (!alive()) { cloudForgetConnect(); return; }
        cloudConnectRequest('poll', {connectionId:session.id}).then(function (next) { result(session,next); })
          .catch(function (error) { failed(session,error); });
      }, 1000 * (value.interval || 3));
    } else throw Error(value.error || t('授权已结束，请重试。'));
  }
  function failed(session,error) {
    if (!alive() || cloudConnectPending !== session) return;
    cloudForgetConnect();
    draw();
    say(error.message);
  }
  function begin() {
    if (!current || cloudConnectPending) return;
    if (instanceOnly) { openList('instance'); return; }
    if (importMode(current)) {
      if (current.openListGrantUrl || current.openListLocal || current.openListInstance)
        openList(current.openListGrantUrl ? 'grant' : current.openListLocal ? 'local' : 'instance',true);
      else offerImport(current,{},false);
      return;
    }
    var session = {};
    cloudConnectPending = session;
    draw(session);
    say(t('正在获取官方授权入口…'));
    var values = {provider:current.id};
    if (current.managedReadOnlyViaRclone) values.rcloneConsent = '1';
    cloudConnectRequest('begin', values).then(function (value) { result(session,value); })
      .catch(function (error) { failed(session,error); });
  }
  D('list').querySelectorAll('[name=cloudVendor]').forEach(function (radio) {
    radio.checked = commercial[+radio.value] === current;
    radio.onchange = function () { cloudForgetConnect(); current = commercial[+radio.value]; draw(); say(''); };
  });
  draw();
  if (current) D('cloudConnectPrimary').focus();
  if (autoBegin && current && !instanceOnly) begin();
}
function cloudLibraryHome(showEmpty) {
  cloudForgetConnect();
  var request = ++cloudLibraryHomeRequest;
  ++cloudListRequest;
  clearTimeout(cloudLibraryPoll);
  S.view = 'cloud';
  S.cloudAccountId = '';
  S.cpath = '';
  if (typeof rlPageTransitionBegin === 'function') rlPageTransitionBegin('cloud');
  var host = D('list');
  head('网盘', '', '');
  host.innerHTML = '<section class=cloud-library><p role=status>' + esc(t('正在读取网盘状态')) + '</p></section>';
  var valid = function () { return request === cloudLibraryHomeRequest && S.view === 'cloud' && !S.cloudAccountId; };
  Promise.all([cloudLibraryRead(), apiGetRaw('/api/cloudcore/providers')]).then(function (responses) {
    if (!valid()) return;
    var data = responses[0], providers = responses[1].providers || [];
    var accounts = (data.accounts || []).filter(function (a) { return !a.official || a.trackCount || (a.selections || []).length; });
    var count = accounts.reduce(function (sum,a) { return sum + (a.trackCount || 0); },0);
    head('网盘', tf('{0} 首音乐', [count]), '');
    host.innerHTML = '<section class=cloud-library><header class=cloud-manage-header><h2>' + esc(t('网盘音乐')) +
      '</h2><button class="btn pri" id=cloudWallAdd type=button>＋ ' + esc(t('添加网盘')) + '</button></header>' +
      (accounts.length ? '<ul class=cloud-account-list>' + accounts.map(function (a,i) {
        var last = a.lastReadAt ? new Date(a.lastReadAt * 1000).toLocaleString() : t('从未读取');
        return '<li class=cloud-account-row>' + cloudProviderMark(a.provider) +
          '<button class=cloud-account-main type=button data-cloud-manage=' + i + '><strong>' + esc(a.label || a.provider) +
          '</strong><span>' + (a.connectionMode === 'sync' ? esc(t('已通过官方同步盘接入')) + ' · ' :
          a.connectionMode === 'openlist-instance' ? esc(t('通过 OpenList 实例连接')) + ' · ' :
          a.connectionMode === 'quark-tv' ? esc(t('通过 QuarkTV 扫码连接')) + ' · ' :
          a.connectionMode === 'quark-cookie' ? esc(t('通过夸克 Cookie 连接')) + ' · ' :
          a.connectionMode === 'openlist-grant' ? esc(t('通过 OpenList 授权连接')) + ' · ' : '') +
          esc(last) + ((a.selections || []).length ? ' · ' + esc(cloudSelectionCount(a.selections)) : '') + '</span></button>' +
          '<small data-cloud-count=' + i + '>' + esc(tf('{0} 首音乐',[a.trackCount || 0])) + '</small>' +
          '<details class=cloud-account-menu><summary aria-label="' + esc(t('网盘操作')) + '">⋯</summary>' +
          '<div><button class=btn type=button data-cloud-browse=' + i + '>' + esc(t('浏览文件')) + '</button>' +
          (a.canRelogin && a.errorCode !== 'openlist_reauth_required' ?
            '<button class=btn type=button data-cloud-relogin=' + i + '>' + esc(t('重新登录 OpenList')) + '</button>' : '') +
          (!a.official && a.connectionMode !== 'openlist-instance' && a.connectionMode !== 'openlist-grant' && a.connectionMode !== 'quark-tv' ?
            '<button class=btn type=button data-cloud-edit=' + i + '>' + esc(t('修改连接')) + '</button>' : '') + '</div></details>' +
          '<div class=cloud-account-error><span data-cloud-state=' + i + '>' + esc(cloudReadingStatus(a)) +
          '</span><p role=status data-cloud-error=' + i + '>' + esc(a.error || '') + '</p>' +
          '<button class=btn type=button data-cloud-scan=' + i +
          (a.canRelogin && a.errorCode === 'openlist_reauth_required' || !(a.selections || []).length ? ' hidden' : '') +
          '>' + esc(cloudScanLabel(a)) + '</button>' +
            (a.canRelogin && a.errorCode === 'openlist_reauth_required' ? '<button class=btn type=button data-cloud-relogin=' + i + '>' +
              esc(t('重新登录 OpenList')) + '</button>' : '') + '</div></li>';
      }).join('') + '</ul>' :
      '<p class=cloud-empty>' + esc(t('添加网盘，选择要纳入音乐库的文件夹或曲目。')) + '</p>') +
      '<p id=cloudWallStatus role=status class=hint></p></section>';
    var add = function () { cloudLibraryAdd(providers); };
    D('cloudWallAdd').onclick = add;
    function on(name, fn) {
      host.querySelectorAll('[data-cloud-' + name + ']').forEach(function (button) {
        button.onclick = function () { fn(accounts[+button.getAttribute('data-cloud-' + name)],button); };
      });
    }
    on('manage', function (a) { cloudLibraryManage(a.id); });
    on('browse', function (a) { loadCloud('',a.id); });
    on('relogin', function (a) {
      cloudLibraryRelogin(a,function () { cloudLibraryHome(false); });
    });
    on('edit', function (a) {
      if (a.connectionMode === 'quark-cookie') {
        cloudLibraryQuarkCookie({id:'quark',label:t('夸克网盘')},function () { cloudLibraryHome(false); },a);
        return;
      }
      cloudLibraryAdvanced(a.provider,a.id);
    });
    on('scan', function (a, button) {
      if (a.canRelogin && a.errorCode === 'openlist_reauth_required') {
        cloudLibraryRelogin(a,function () { cloudLibraryHome(false); });
        return;
      }
      button.disabled = true;
      var action = a.status === 'running' ? 'cancel' : 'scan';
      cloudLibraryAction(action,a.id).then(function () {
        if (action === 'scan') cloudLibraryFollowScan(a.id);
        if (valid()) { clearTimeout(cloudLibraryPoll); poll(); }
      }).catch(function (error) { if (valid()) D('cloudWallStatus').textContent = error.message; })
        .finally(function () { button.disabled = false; });
    });
    var failures = 0, reading = false, wasBusy = data.busy;
    function paint(selector, text) {
      var el = host.querySelector(selector);
      if (el && el.textContent !== text) el.textContent = text;
    }
    function poll() {
      if (!valid() || reading) return;
      reading = true;
      cloudLibraryRead().then(function (fresh) {
        if (!valid()) return;
        failures = 0;
        if (D('cloudWallStatus')) D('cloudWallStatus').textContent = '';
        var byId = new Map((fresh.accounts || []).map(function (a) { return [a.id,a]; }));
        accounts.forEach(function (a,i) {
          var next = byId.get(a.id);
          if (!next) return;
          accounts[i] = next;
          paint('[data-cloud-count="' + i + '"]',tf('{0} 首音乐',[next.trackCount || 0]));
          paint('[data-cloud-state="' + i + '"]',cloudReadingStatus(next));
          paint('[data-cloud-error="' + i + '"]',next.error || '');
          paint('[data-cloud-scan="' + i + '"]',cloudScanLabel(next));
          var scanButton = host.querySelector('[data-cloud-scan="' + i + '"]');
          var reloginButton = host.querySelector('.cloud-account-error [data-cloud-relogin="' + i + '"]');
          if (reloginButton) reloginButton.hidden = next.errorCode !== 'openlist_reauth_required';
          if (scanButton) scanButton.hidden = !!reloginButton && !reloginButton.hidden || !(next.selections || []).length;
        });
        var total = accounts.reduce(function (sum,a) { return sum + (a.trackCount || 0); },0);
        if (count !== total) { count = total; head('网盘',tf('{0} 首音乐',[count]),''); }
        wasBusy = fresh.busy;
        if (fresh.busy) cloudLibraryPoll = setTimeout(poll,1500);
      }).catch(function () {
        if (!valid()) return;
        if (wasBusy && ++failures < 3) { cloudLibraryPoll = setTimeout(poll,1500); return; }
        var status = D('cloudWallStatus');
        if (!status) return;
        status.innerHTML = esc(t('暂时无法读取网盘状态。')) +
          ' <button class=btn type=button id=cloudStatusRetry>' + esc(t('重试')) + '</button>';
        if (D('cloudStatusRetry')) D('cloudStatusRetry').onclick = poll;
      }).finally(function () { reading = false; });
    }
    if (!accounts.length && showEmpty !== false) cloudLibraryAdd(providers,true);
    else if (data.busy) cloudLibraryPoll = setTimeout(poll,1500);
  }).catch(function (error) {
    if (!valid()) return;
    host.innerHTML = '<section class=cloud-library><p role=status>' + esc(error.message) +
      '</p><button class=btn id=cloudWallRetry type=button>' + esc(t('重试')) + '</button></section>';
    D('cloudWallRetry').onclick = cloudLibraryHome;
  });
}

function cloudLibraryPanel() {
  return '<div id=cloudLibraryPicker><p role=status>' + esc(t('正在读取网盘状态')) + '</p></div>';
}

function loadCloudLibrarySettings(reload, importRoute, restore) {
  var host = D('cloudLibraryPicker');
  if (!host) return;
  if (host.cloudPicker) { if (reload) host.cloudPicker.refresh(); return; }
  var accounts = [], selected = '', path = '', folderRows = [], pending = new Map(restore && restore.pending);
  var listing = 0, reading = 0, saving = false, scanAction = false;
  var alive = function () { return host === D('cloudLibraryPicker'); };
  var account = function () { return accounts.find(function (item) { return item.id === selected; }); };
  var key = function (item) { return item.kind + '\u0000' + item.path; };
  var official = function (a) { return a && (a.importOnly || String(a.id).indexOf('official:') === 0); };
  var history = folderHistory(), pages = new Map(), state = {page:0,anchor:-1};
  var notice = '', chosenPage = 0, lastChoices = '', statusFailures = 0;
  var listingError = '', listingBusy = false, authExpired = false;
  var back = D('cloudPanelBack');
  if (back) back.onclick = function () {
    if (saving) return;
    if (pending.size) {
      notice = t('有未保存的选择，可继续编辑或放弃修改。');
      paintStatus();
      if (D('cloudPickerDiscard')) D('cloudPickerDiscard').focus();
      return;
    }
    cloudLibraryHome(false);
  };
  function remembered() {
    return new Map((account() && account().selections || []).map(function (item) { return [key(item),item]; }));
  }
  function effective(values) {
    var entries = values || remembered();
    pending.forEach(function (item,id) { if (item.selected) entries.set(id,item); else entries.delete(id); });
    return Array.from(entries.values());
  }
  function update(changes) {
    var original = remembered(), next = new Map(pending);
    changes.forEach(function (change) {
      var row = change[0], id = key(row), checked = change[1];
      if (original.has(id) === checked) next.delete(id);
      else next.set(id,{path:row.path,kind:row.kind,selected:checked});
    });
    if (original.size + deltaCount(original,next) > 4096) {
      notice = t('一次最多保存 4096 个选择。可勾选上层文件夹，一起读取里面的音乐。');
      updateChecks();
    } else {
      pending = next;
      notice = '';
      paintChoices();
    }
    paintStatus();
  }
  function deltaCount(original, entries) {
    var delta = 0;
    entries.forEach(function (item,id) {
      if (item.selected && !original.has(id)) ++delta;
      else if (!item.selected && original.has(id)) --delta;
    });
    return delta;
  }
  function updateChecks() {
    var selectedKeys = new Set(effective().map(key));
    host.querySelectorAll('[data-cloud-pick]').forEach(function (check) {
      check.checked = selectedKeys.has(key(folderRows[+check.dataset.cloudPick]));
    });
  }
  function scan(action) {
    if (scanAction) return;
    var id = selected;
    if (action === 'scan' && account().canRelogin && account().errorCode === 'openlist_reauth_required') {
      var resume = function () { cloudLibraryManage(id,null,{path:path,pending:Array.from(pending.entries())}); };
      cloudLibraryRelogin(account(),resume,resume);
      return;
    }
    scanAction = true;
    notice = '';
    paintStatus();
    cloudLibraryAction(action,id).then(function () {
      if (!alive()) return;
      if (action === 'scan') cloudLibraryFollowScan(id);
      if (id === selected) {
        notice = '';
        refresh();
      }
    }).catch(function (error) {
      if (alive() && id === selected) { notice = error.message; paintStatus(); }
    }).finally(function () { scanAction = false; if (alive()) paintStatus(); });
  }
  function writeText(id, text) {
    var element = D(id);
    if (element && element.textContent !== text) element.textContent = text;
  }
  function paintStatus() {
    var current = account(), chosen = effective();
    if (!current) return;
    writeText('cloudPickerStatus',cloudReadingStatus(current));
    writeText('cloudPickerError',current.error || '');
    writeText('cloudPickerNotice',notice);
    var scan = D('cloudPickerScan'), saveButton = D('cloudPickerSave');
    if (scan) {
      scan.disabled = saving || scanAction || (current.status !== 'running' && (pending.size > 0 || !chosen.length));
      writeText('cloudPickerScan', cloudScanLabel(current));
    }
    if (saveButton) saveButton.disabled = saving || !pending.size || current.status === 'running';
    if (D('cloudPickerDiscard')) D('cloudPickerDiscard').hidden = saving || !pending.size;
    if (D('cloudPickerStatusRetry')) D('cloudPickerStatusRetry').hidden = statusFailures < 3;
  }
  function paintChoices() {
    var list = D('cloudPickerChoices');
    if (!list) return;
    var chosen = effective(), size = 100;
    chosenPage = Math.min(chosenPage,Math.max(0,Math.ceil(chosen.length / size) - 1));
    var first = chosenPage * size;
    var markup = chosen.slice(first,first + size).map(function (item,index) {
      return '<li><span title="' + esc(item.path) + '">' + esc(item.label || item.path) +
        '</span><button class=btn type=button data-cloud-remove=' + (first + index) + (saving ? ' disabled' : '') +
        '>' + esc(t('取消选择')) + '</button></li>';
    }).join('');
    if (markup !== lastChoices) { list.innerHTML = markup; lastChoices = markup; }
    writeText('cloudPickerChosenCount',tf('已选来源 {0} 项',[chosen.length]));
    writeText('cloudPickerChosenKind',cloudSelectionCount(chosen));
    var prev = D('cloudChosenPrev'), next = D('cloudChosenNext');
    if (prev) prev.disabled = chosenPage === 0 || saving;
    if (next) next.disabled = first + size >= chosen.length || saving;
    if (D('cloudChosenPages')) D('cloudChosenPages').hidden = chosen.length <= size;
    host.querySelectorAll('[data-cloud-remove]').forEach(function (element) {
      element.onclick = function () {
        update([[chosen[+this.dataset.cloudRemove],false]]);
        updateChecks();
        if (D('cloudPickerChosenCount')) D('cloudPickerChosenCount').focus();
      };
    });
  }
  function render() {
    if (!alive()) return;
    var current = account();
    var selectedKeys = new Set(effective().map(key));
    var first = folderPageStart(folderRows,state);
    host.innerHTML = (current && accounts.length === 1 ?
      '<p class=cloud-picker-account><strong>' + esc(current.label || current.provider) + '</strong></p>' :
      '<div class=cloud-library-toolbar><label for=cloudPickerAccount>' + esc(t('网盘账号')) + '</label> ' +
      '<select id=cloudPickerAccount ' + (saving ? 'disabled' : '') + '><option value="">' + esc(t('选择网盘账号')) + '</option>' +
      accounts.map(function (item) { return '<option value="' + esc(item.id) + '"' + (item.id === selected ? ' selected' : '') +
        '>' + esc(item.label || item.provider) + '</option>'; }).join('') + '</select></div>') +
      (current ? '<p id=cloudPickerStatus class=hint>' + esc(cloudReadingStatus(current)) + '</p>' +
        '<p id=cloudPickerError role=status class=hint>' + esc(current.error || '') + '</p>' +
        '<button class=btn id=cloudPickerStatusRetry type=button hidden>' + esc(t('重试读取网盘状态')) + '</button>' : '') +
      (current && !official(current) ?
        '<div class=cloud-library-toolbar><button type=button class=btn id=cloudPickerUp ' + (!path || saving ? 'disabled' : '') +
        '>↑ ' + esc(t('上一级')) + '</button><span dir=auto>' + esc(path ? '/' + path : '/') + '</span>' +
        '<button type=button class=btn id=cloudPickerReload ' + (saving ? 'disabled' : '') + '>' +
          esc(t(listingError ? '重试读取这个文件夹' : '刷新文件')) + '</button>' +
        (authExpired && current.canRelogin ? '<button type=button class="btn pri" id=cloudPickerRelogin>' +
          esc(t('重新登录 OpenList')) + '</button>' : '') + '</div>' +
        (listingError ? '<p class=hint role=status>' + esc(listingError) + '</p>' : '') +
        folderPageHtml(folderRows,state) + '<div class=cloud-picker-items>' +
        folderRows.slice(first,first + FOLDER_PAGE_SIZE).map(function (item,index) {
          var i = first + index;
          return '<div class="cloud-picker-line folder-row' + (item.directory ? ' rowdir' : '') + '" data-folder-row=' + i + '>' +
            (item.selectable ? '<input type=checkbox data-cloud-pick=' + i + ' data-folder-check aria-label="' +
              esc(tf('选择 {0}',[item.name])) + '"' + (selectedKeys.has(key(item)) ? ' checked' : '') + (saving ? ' disabled' : '') + '>' : '') +
            '<span dir=auto>' + esc(item.name) + '</span>' +
            (item.directory ? '<button class=btn type=button data-cloud-open=' + i + ' data-folder-open aria-label="' +
              esc(t('打开文件夹') + ' · ' + item.name) + '" title="' + esc(t('打开文件夹')) + '"' +
              (saving ? ' disabled' : '') + '>›</button>' : '') + '</div>';
        }).join('') + (folderRows.length || listingError ? '' : '<p class=hint role=status>' +
          esc(t(listingBusy ? '正在读取文件…' : '此目录没有文件')) + '</p>') + '</div>' +
        '<p class=hint>' + esc(t('双击打开文件夹。按住 Shift 可连续选择。勾选文件夹会递归读取其中的音乐。')) + '</p>' :
        current ? '<p class=hint>' + esc(t('可添加官网下载的音频或已经同步到电脑的目录。')) +
          (cloudHasOfficialWindow(current) || importRoute && importRoute.officialUrl ?
            ' <button type=button class=btn id=cloudPickerOfficial>' +
            esc(t(cloudHasOfficialWindow(current) ? '从官网选曲' : '打开网盘官网')) + '</button>' : '') +
          ' <button type=button class=btn id=cloudPickerImportFile>' + esc(t('添加已下载音频')) + '</button>' +
          ' <button type=button class=btn id=cloudPickerImportFolder>' + esc(t('添加同步目录')) + '</button></p>' :
        '<p class=hint>' + esc(t('先添加一个网盘账号，再选择纳入音乐库的文件或目录。')) + '</p>') +
      (current ? '<details open><summary id=cloudPickerChosenCount></summary><p id=cloudPickerChosenKind class=hint></p>' +
        '<ul id=cloudPickerChoices class=cloud-library-tracks></ul><div id=cloudChosenPages class=folder-pager hidden>' +
        '<button class=btn type=button id=cloudChosenPrev>' + esc(t('上一页')) + '</button><button class=btn type=button id=cloudChosenNext>' +
        esc(t('下一页')) + '</button></div></details>' +
        '<div class=cloud-library-toolbar><button class="btn pri" type=button id=cloudPickerSave disabled>' +
        esc(t('保存并读取音乐')) + '</button><button class=btn type=button id=cloudPickerScan disabled>' +
        esc(cloudScanLabel(current)) + '</button><button class=btn type=button id=cloudPickerDiscard hidden>' +
        esc(t('放弃修改')) + '</button></div>' : '') +
      '<p id=cloudPickerNotice class=hint role=status aria-live=polite>' + esc(notice) + '</p>';
    lastChoices = '';
    if (D('cloudPickerAccount')) D('cloudPickerAccount').onchange = function () {
      if (pending.size || saving) { this.value = selected; notice = t('请先保存当前账号的选择'); paintStatus(); return; }
      selected = this.value;
      chosenPage = 0;
      history = folderHistory();
      notice = '';
      pick('');
    };
    if (D('cloudPickerOfficial')) D('cloudPickerOfficial').onclick = function () {
      if (WV && cloudHasOfficialWindow(current)) wcmd('cloudweb:' + current.provider);
      else if (importRoute && importRoute.officialUrl) openExternal(importRoute.officialUrl);
      else toast(t('从官网选曲需在 Windows RLPlayer 应用中打开。'));
    };
    function addImport(button, kind) {
      if (!button) return;
      button.onclick = function () {
        button.disabled = true;
        cloudLibraryPickImport(current.id,kind).then(function (added) {
          if (added && alive()) { notice = t('已添加官网下载内容'); refresh(); }
        }).catch(function (error) { if (alive()) { notice = error.message; paintStatus(); } })
          .finally(function () { button.disabled = false; });
      };
    }
    addImport(D('cloudPickerImportFile'),'file');
    addImport(D('cloudPickerImportFolder'),'directory');
    if (!current) return;
    folderBindRows(host,folderRows,{state:state,open:function (row) { pick(row.path); },
      locked:function () { return saving; },selectable:function (row) { return !saving && row.selectable; },select:update});
    var currentState = state, currentPath = path, currentId = selected;
    folderBindPage(host,state,render,function () { return readBatch(currentState,currentId,currentPath); });
    if (D('cloudPickerReload')) D('cloudPickerReload').onclick = function () { pick(path,true,true); };
    if (D('cloudPickerRelogin')) D('cloudPickerRelogin').onclick = function () {
      var restorePicker = {path:path,pending:Array.from(pending.entries())};
      var resume = function () { cloudLibraryManage(current.id,null,restorePicker); };
      cloudLibraryRelogin(current,resume,resume);
    };
    if (D('cloudPickerUp')) D('cloudPickerUp').onclick = function () { pick(folderCloudParent(path)); };
    if (D('cloudChosenPrev')) D('cloudChosenPrev').onclick = function () { --chosenPage; paintChoices(); };
    if (D('cloudChosenNext')) D('cloudChosenNext').onclick = function () { ++chosenPage; paintChoices(); };
    D('cloudPickerSave').onclick = save;
    D('cloudPickerScan').onclick = function () { scan(account().status === 'running' ? 'cancel' : 'scan'); };
    D('cloudPickerDiscard').onclick = function () { cloudLibraryHome(false); };
    D('cloudPickerStatusRetry').onclick = function () { statusFailures = 0; refresh(); };
    paintChoices();
    paintStatus();
  }
  function readBatch(currentState,id,currentPath) {
    return cloudFolderBatch(currentState,id,currentPath,function (items) {
      return items.map(function (item) {
        return {name:item.name,path:folderCloudPath(item.rel || item.name),
          directory:!!item.is_dir,kind:item.is_dir ? 'directory' : 'file',
          selectable:item.is_dir || !!RL_DROP_EXT[rlDropExt(item.name)]};
      });
    }).then(function () {
      if (currentState === state && id === selected && currentPath === path) folderRows = currentState.remoteRows || [];
    });
  }
  function pick(nextPath, fromHistory, reloadListing) {
    if (saving) return;
    var request = ++listing, id = selected, current = account();
    path = nextPath;
    if (!fromHistory) history.visit(path);
    folderRows = [];
    var cacheKey = id + '\u0000' + path;
    if (reloadListing) pages.delete(cacheKey);
    state = folderCachedState(pages,cacheKey);
    listingError = '';
    authExpired = false;
    listingBusy = !!id && !official(current);
    render();
    if (!id || official(current)) return;
    var read = state.remoteRequest || (state.remoteRows ? Promise.resolve() : readBatch(state,id,path));
    read.then(function () {
      if (!alive() || request !== listing || id !== selected) return;
      if (!state.remoteRows) {
        authExpired = state.remoteErrorCode === 'openlist_reauth_required';
        throw Error(state.remoteError || t('无法读取当前网盘目录'));
      }
      listingBusy = false;
      folderRows = state.remoteRows;
      render();
    }).catch(function (error) {
      if (alive() && request === listing && id === selected) {
        listingBusy = false;
        listingError = error.message;
        render();
      }
    });
  }
  function refresh() {
    var request = ++reading;
    cloudLibraryRead().then(function (j) {
      if (!alive() || request !== reading) return;
      if (statusFailures && notice === t('暂时无法读取网盘状态。')) notice = '';
      statusFailures = 0;
      var old = account(), choicesBefore = JSON.stringify(old && old.selections || []);
      accounts = j.accounts || [];
      if ((!pending.size || restore) && cloudLibraryPreferred && accounts.some(function (a) { return a.id === cloudLibraryPreferred; })) {
        selected = cloudLibraryPreferred;
        cloudLibraryPreferred = '';
        pick(restore ? restore.path : '');
        restore = null;
        if (typeof host.scrollIntoView === 'function') host.scrollIntoView({block:'nearest'});
      } else if (selected && !account()) {
        selected = '';
        pending.clear();
        pick('');
      } else if (!selected) render();
      else {
        if (choicesBefore !== JSON.stringify(account().selections || [])) { updateChecks(); paintChoices(); }
        paintStatus();
      }
      if (account() && account().status === 'running') {
        setTimeout(function () { if (alive() && request === reading) refresh(); },1300);
      }
    }).catch(function () {
      if (!alive() || request !== reading) return;
      notice = t('暂时无法读取网盘状态。');
      if (++statusFailures < 3) setTimeout(function () { if (alive() && request === reading) refresh(); },1300);
      if (account()) paintStatus();
      else {
        host.innerHTML = '<p class=hint role=status>' + esc(notice) +
          ' <button class=btn type=button id=cloudPickerStatusRetry>' + esc(t('重试')) + '</button></p>';
        D('cloudPickerStatusRetry').onclick = refresh;
      }
    });
  }
  function save() {
    if (saving || !selected || !pending.size || account().status === 'running') return;
    saving = true;
    notice = t('正在保存选择…');
    render();
    var id = selected, changes = Array.from(pending.values()).sort(function (a,b) { return Number(a.selected) - Number(b.selected); });
    apiAct('/api/cloudcore/library/selection',new URLSearchParams({accountId:id,paths:JSON.stringify(changes)}))
      .then(function (j) {
        if (!j || !j.ok) throw Error(j && j.error || t('保存网盘音乐选择失败'));
        account().selections = effective();
        pending.clear();
        return cloudLibraryAction('scan',id).then(function () {
          notice = t('选择已保存');
          cloudLibraryFollowScan(id);
        }).catch(function (error) {
          notice = t('选择已保存。') + ' ' + error.message;
        });
      }).catch(function (error) { notice = error.message; }).finally(function () {
        saving = false;
        render();
        refresh();
      });
  }
  host.cloudPicker = {refresh:refresh,move:function (delta) {
    return !saving && history.move(delta,function (location) { pick(location,true); });
  }};
  refresh();
}
)CLCJS";
}

} // namespace rta::net

