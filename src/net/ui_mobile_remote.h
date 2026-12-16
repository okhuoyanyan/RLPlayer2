#pragma once

namespace rta::net {

inline const char* rta_ui_mobile_remote_css() {
    return R"MOBILECSS(
#rlViewModes [data-receiving=true]::after { content:''; width:7px; height:7px; margin-inline-start:5px; border-radius:50%; background:var(--rl-accent); flex:none; }
:is(#rlMobileDialog,#rlMobileApproval) { box-sizing:border-box; width:min(510px,calc(100vw - 36px)); max-height:calc(100dvh - 36px); margin:auto; padding:0; overflow:auto; color:var(--rl-title); background:var(--rl-panel); border:1px solid var(--rl-line); border-radius:15px; box-shadow:0 18px 80px #0007; text-align:start; font:inherit; }
:is(#rlMobileDialog,#rlMobileApproval)::backdrop { background:#071112a6; backdrop-filter:blur(7px); }
:is(#rlMobileDialog,#rlMobileApproval) [hidden] { display:none!important; }
:is(#rlMobileDialog,#rlMobileApproval) button:focus-visible { outline:2px solid var(--rl-accent); outline-offset:3px; }
.rlMobileBody { padding:16px 24px 12px; }
.rlMobileBody p { margin:0 0 12px; line-height:1.55; }
.rlMobileBody p:last-child { margin-bottom:0; }
#rlMobileStatus[data-error=true],#rlMobileApprovalStatus { color:var(--rl-error); }
#rlMobileFirewall { margin:12px 0; padding:12px; border:1px solid var(--rl-line); border-radius:8px; }
#rlMobileFirewall[data-blocked=true] #rlMobileFirewallStatus { color:var(--rl-error); }
#rlMobileFirewall summary { cursor:pointer; }
#rlMobileFirewall details p { margin-top:8px; }
#rlMobileDevices { display:grid; gap:4px; }
.rlMobileDevice { display:flex; flex-wrap:wrap; gap:8px; align-items:center; justify-content:space-between; overflow-wrap:anywhere; }
.rlMobileDop { margin-top:14px; padding-top:12px; border-top:1px solid var(--rl-line); }
.rlMobileDop label { display:flex; gap:8px; align-items:baseline; cursor:pointer; }
.rlMobileDop label+label,.rlMobileDop label+button { margin-top:8px; }
@media(max-width:420px) { .rlMobileBody { padding-inline:18px; } }
@media(prefers-reduced-motion:reduce) { :is(#rlMobileDialog,#rlMobileApproval)::backdrop { backdrop-filter:none; } }
)MOBILECSS";
}

inline const char* rta_ui_mobile_remote_html() {
    return R"MOBILEHTML(<dialog id=rlMobileDialog aria-labelledby=rlMobileTitle>
<header class=rlListeningDialogHeader><h2 id=rlMobileTitle>RLNet 接收</h2>
<button type=button class=rlListeningClose id=rlMobileClose aria-label=关闭 title=关闭>×</button></header>
<div class=rlMobileBody>
<p id=rlMobileStatus role=status></p>
<p>手机与电脑连接同一局域网。在手机上选择这台电脑，首次连接时在电脑上允许。</p>
<section id=rlMobileFirewall hidden>
<p id=rlMobileFirewallStatus role=status></p>
<details id=rlMobileFirewallHelp>
<summary>检查 Windows 防火墙</summary>
<p>打开 Windows 安全中心的「防火墙和网络保护」，选择「允许应用通过防火墙」。为当前安装的 RLPlayer 勾选专用网络。若仍被阻止，请在「高级设置」的入站规则中检查当前程序，或联系网络管理员。</p>
<button type=button class=btn id=rlMobileFirewallRefresh>重新检查防火墙</button>
</details>
</section>
<p id=rlMobileKeepHint class=rlListeningHint hidden>关闭接收会断开连接，已授权设备会保留。</p>
<p><strong>已授权设备</strong></p><div id=rlMobileDevices></div>
<section id=rlMobileDop class=rlMobileDop hidden>
<p class=rlListeningHint><strong>DoP（DSD over PCM）</strong>：把 DSD 封装在 PCM 帧里传输，只在接收端/解码器不支持原生 DSD 时才需要。开启时电脑会自动探测设备接受的最高 DoP 载波并确定档位；你只需要确认说明书支持 DoP。</p>
<label><input type=checkbox id=rlMobileDop><span>设备说明书确认支持 DoP（档位自动检测）</span></label>
<p class=rlListeningHint id=rlMobileDopAuto>开启后自动检测最高档位。</p>
<button type=button class=btn id=rlMobileDopSave>保存 DoP 确认</button>
</section>
</div>
<footer class=rlListeningDialogFooter><div class=rlListeningDialogButtons>
<button type=button class=btn id=rlMobileBack>关闭</button>
<button type=button class=btn id=rlMobileStop hidden>关闭接收</button>
<button type=button class="btn pri" id=rlMobileStart hidden>开启接收</button>
</div></footer>
</dialog><dialog id=rlMobileApproval aria-labelledby=rlMobileApprovalTitle aria-describedby=rlMobileApprovalDevice>
<header class=rlListeningDialogHeader><h2 id=rlMobileApprovalTitle>RLNet 连接请求</h2></header>
<div class=rlMobileBody>
<p id=rlMobileApprovalDevice></p>
<p>允许后，该设备下次可直接连接。你可以在「手机控制」中撤销授权。</p>
<p id=rlMobileApprovalStatus role=status hidden></p>
</div>
<footer class=rlListeningDialogFooter><div class=rlListeningDialogButtons>
<button type=button class=btn id=rlMobileDeny autofocus>拒绝</button>
<button type=button class="btn pri" id=rlMobileAllow>允许</button>
</div></footer>
</dialog>)MOBILEHTML";
}

inline const char* rta_ui_mobile_remote_js() {
    return R"MOBILEJS(
(function () {
  const button = D('rlMobileOpen'), dialog = D('rlMobileDialog'), approval = D('rlMobileApproval');
  if (!button || !dialog || !approval || location.hostname !== '127.0.0.1' && location.hostname !== 'localhost') return;
  const start = D('rlMobileStart'), stop = D('rlMobileStop'), allow = D('rlMobileAllow'), deny = D('rlMobileDeny');
  const dop = D('rlMobileDop'), dopSave = D('rlMobileDopSave');
  const approvalStatus = D('rlMobileApprovalStatus');
  let state = null, busy = false, pollVersion = 0, problem = '', requestId = '';
  let dopDirty = false;

  function paint() {
    const on = !!(state && state.enabled);
    button.dataset.receiving = String(on);
    if (dialog.open) {
      rlSetText('rlMobileStatus', t(problem || (!state ? '正在读取 RLNet 状态…' : on ?
        (state.discovering ? 'RLNet 接收已开启' : 'RLNet 接收已开启，局域网发现暂不可用') : 'RLNet 接收已关闭')));
      D('rlMobileStatus').dataset.error = String(!!problem);
      const firewall = D('rlMobileFirewall'), blocked = !!(state && (state.firewallBlockedTcp || state.firewallBlockedUdp));
      const checking = !!(state && state.firewallChecking);
      const timedOut = !!(state && state.firewallTimedOut);
      firewall.hidden = !on;
      if (blocked && firewall.dataset.blocked !== 'true') D('rlMobileFirewallHelp').open = true;
      firewall.dataset.blocked = String(blocked);
      rlSetText('rlMobileFirewallStatus', t(blocked ?
        'Windows 防火墙已阻止 RLNet 的部分局域网入站连接。允许 RLPlayer 访问专用网络后重试。' :
        checking ? '正在检查 Windows 防火墙…' :
        timedOut ? '无法确认 Windows 防火墙状态（检查超时）。若手机仍找不到电脑，请检查专用网络权限。' :
        '未确认 Windows 防火墙拦截。若手机仍找不到电脑，请检查专用网络权限。'));
      D('rlMobileFirewallRefresh').disabled = busy || checking;
      D('rlMobileKeepHint').hidden = !on;
      start.hidden = !state || on;
      stop.hidden = !on;
      start.disabled = stop.disabled = busy;
      D('rlMobileDop').hidden = !state || !state.rlnetDopAvailable;
      const enabledDop = !!(state && state.rlnetDopEnabled);
      if (!dopDirty) dop.checked = enabledDop;
      rlSetText('rlMobileDopAuto', enabledDop
        ? '已自动检测：DSD' + state.rlnetDopMaxLevel + (state.rlnetDopAllow48k ? '（含 48 kHz 系列）' : '')
        : '开启后自动检测设备接受的最高 DoP 载波。');
      dop.disabled = dopSave.disabled = busy;
      const list = D('rlMobileDevices'), rows = state && state.paired || [];
      const key = JSON.stringify(rows);
      if (list.rlKey !== key) {
        list.rlKey = key;
        list.replaceChildren(...(rows.length ? rows.map(function (entry) {
          const row = document.createElement('div'), name = document.createElement('span');
          const remove = document.createElement('button');
          row.className = 'rlMobileDevice';
          name.textContent = entry.name;
          remove.type = 'button';
          remove.className = 'btn';
          remove.textContent = t('撤销授权');
          remove.setAttribute('aria-label', tf('撤销 {0} 的授权', [entry.name]));
          remove.onclick = () => change('revoke-device', {id:entry.id});
          row.append(name, remove);
          return row;
        }) : [document.createTextNode(t('暂无已授权设备'))]));
      }
    }
    const request = on && state.pending && state.pending[0];
    if (!request) {
      requestId = '';
      if (approval.open) approval.close();
      return;
    }
    if (requestId !== request.id) {
      requestId = request.id;
      approvalStatus.hidden = true;
    }
    let description = tf('来自 {0} 的连接请求', [request.name]);
    if (request.peer) description += ' · ' + request.peer;
    rlSetText('rlMobileApprovalDevice', description);
    allow.disabled = deny.disabled = busy;
    if (!approval.open) approval.showModal();
  }

  async function poll(refreshFirewall) {
    if (busy) return;
    const ticket = ++pollVersion;
    try {
      const query = dialog.open ? (refreshFirewall === true ? '?firewall=refresh' : '?firewall=1') : '';
      const next = await apiGetRaw('/api/mobile-admin' + query);
      if (ticket === pollVersion && next && next.ok) { state = next; paint(); }
    } catch (error) {
      if (ticket === pollVersion && dialog.open && !state) {
        problem = '无法读取 RLNet 状态，请重试';
        paint();
      }
    }
  }

  async function change(action, fields) {
    if (busy) return;
    const choice = action === 'approve' || action === 'deny';
    ++pollVersion;
    busy = true;
    problem = '';
    approvalStatus.hidden = true;
    paint();
    try {
      const next = await apiRaw('/api/mobile-admin', new URLSearchParams({action:action, ...fields}));
      if (!next || !next.ok) throw Error();
      state = next;
    } catch (error) {
      if (error.status !== 410) {
        problem = error.status && error.message || '无法更新 RLNet 状态，请重试';
        if (choice) {
          rlSetText('rlMobileApprovalStatus', t(problem));
          approvalStatus.hidden = false;
        }
      }
    } finally {
      busy = false;
      if (action === 'rlnet-dop') dopDirty = false;
      paint();
      if (choice || dialog.open) poll();
    }
  }

  button.onclick = function () {
    if (dialog.open) return;
    dialog.showModal();
    button.setAttribute('aria-expanded','true');
    problem = '';
    paint();
    poll();
  };
  D('rlMobileBack').onclick = D('rlMobileClose').onclick = () => dialog.close();
  D('rlMobileFirewallRefresh').onclick = () => poll(true);
  dialog.addEventListener('close', () => button.setAttribute('aria-expanded','false'));
  start.onclick = () => change('activate');
  stop.onclick = () => change('disable');
  dop.onchange = () => { dopDirty = true; };
  dopSave.onclick = () => change('rlnet-dop', {enabled:dop.checked ? '1' : '0', device:state.rlnetDopDevice});
  allow.onclick = () => change('approve', {id:requestId});
  deny.onclick = () => change('deny', {id:requestId});
  approval.addEventListener('cancel', (event) => { event.preventDefault(); deny.click(); });
  window.rlPaintMobileRemote = paint;
  poll();
  setInterval(poll, 1400);
  window.addEventListener('focus', poll);
}) ();
)MOBILEJS";
}
} // namespace rta::net
