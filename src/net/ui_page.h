// ui_page.h — RLPlayer 界面骨架（单页应用外壳）
//
// 设计取向：Roon 式「左导航 + 主内容 + 右队列 + 底部播放条」。
// 与 HQPlayer 的差别：以【专辑】为一等公民，而不是让用户翻目录树；搜索是全局的。
//
// 主题：全部颜色走 CSS 变量，html[data-theme] 切换三套主题（深色 / 白色 / 浅蓝）。
// 规律：组件样式里【不允许再出现硬编码颜色】，否则换主题时必然漏掉某块 ——
// 这是本轮加主题时定的规矩。
#pragma once
#include <string>
#include "ui_modes_styles.h"
#include "ui_mobile_remote.h"
#include "ui_listening_settings_styles.h"
#include "ui_studio.h"
#include "ui_waveform.h"
#include "ui_eq_console.h"
#include "ui_listening_home.h"
#include "ui_listening_library.h"
#include "version.h"   // RLPLAYER_VERSION：给 /app.js 加版本参数，避免 WebView2 缓存旧脚本

namespace rta::net {

// 左上角品牌图（#7，2026-10-27 用户 261026-09：「当前软件主页左上角，没有更换新的图标」）
//
// 以前这里是 <div class=logo>R</div> —— 一个 CSS 渐变方块里放字母 R，**没有任何图片**。
// 现在换成最新 RLP 官方图标：96×96 PNG 直接内嵌成 data URI，零网络请求、零静态文件依赖，
// 打包成单 exe 也不会丢图。源图 = res/official-icon-source.png（1024×1024 RLP 官方源），
// 用 Pillow LANCZOS 缩到 96×96 后 optimize 成 PNG（15094 字节 → base64 20128 字符）。
// 为什么不用 <img src='/favicon.png'>：那条路要打一次 HTTP 请求，首屏会闪一下白框；
// 而且 favicon 端点返回的是 app_icon.h 里的另一份图标，两处一旦不同步就又是"两个品牌"。
inline const char* rta_logo_data_uri() {
    return "data:image/png;base64,"
           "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"
           "TM31CrVcLmyVC2lhIyQqGc0nIGF93UQ6NNadMveqkZE3wUcm3/oheV+e2AWQ3SAQ2QJT4hwhhK+lW0AhHDv2IYVjLIzHj25O"
           "J3VqZ+9fwaNbJj5pa4Ftb71kMW9+kY1IOTZFaHGYM1QjajEN5849tj6XObtLFrI0hDQAxFkDZ5pV0JampDRtQSa9IYPW3h2g"
           "7T0AafxIbAop+TV2ZcUc42u+pooEOfXcpQ6Jerd50eC2y6Dm71GzeRgSwcyCE+rF0fhRAI4dUwefUUB+6sfe/6IX911xgpmp"
           "9Sd2NNrRVg/ZmwkibsudSWnna9U0Ul5oR8eX4pmJ5PhamVlMcXf+KHPWObHIxFJGuklkg8iGafqMsmnKpkU2qFmnYl1q1qVm"
           "jcg6NRvNh9SsU7NJivEnRKaqTMyYmjEjMkOpVFJ5VZIjrnuLqA3m59xIMRo1uyBbAk1rvar08wBponfBef/dn/3ZH3uxUT77"
           "5j7cz372s/HAdTccrGv9kNYauzs+ugvKmoVvKVXXzcmXtmmjUYu39xPNDV43Scq41DYmubKWL9XJOlRyuh+z+qzB7poUi6eS"
           "oM5Rw4mnT4+XOayszNrPVRpakKIbZ1nZQC4nKlUuLzbKdZ2DnG4qZndxQ++9ua43bOuwpi5Mtuh94caj0f/5J//35x6GwwGO"
           "a0gnIcHQeLT0e5ON2T/P03rbikK/lUgaMbN1las2DjDpRt6oZWa/S97SvSiSM+xkFrV0t+M1GaXL01lcT9DUNTckLQ+y9c7K"
           "PhspbUlEWwFV3foIy8rtOidV2goKu2txY3tdlc1djNifKLyt6XTbvO7eRSeGd07KpZ0Lv5e+4ZhucQ9HPDwUb3n7+z83mU6P"
           "qNY1SGgbpLt7nrrIyLq7pKzXad9qYrS7G1iaKwnbzkFrH6PXb+utES9pFgs2TdDW9SjblnlgzE8zN8lF8p5irZEONkq25q4Y"
           "23Kjpc4N7e5dWNO/tm/LxaUm24vwfe9rZrVzPiwsjB964/gzn8qRepxv0juSfmx5afwr3ruoamKm1iYWvcssu0vPpJvp2pPh"
           "dfe3SXv3VtP/pdrE0mQosTTlVlMSNTMoSVFSaYmDqSzF6DOFmWpLlM2s+/sUZQZMBWbNz2knHqsQZqSvlaZZ0dbdOxb7j/UX"
           "UeQKCv8t/E7fCbdj9+a6q6UIIS4uL/1K+sIRtl9l+OyzxpEj/szn/9OZq66+YU9Ue7/WVZTesOKurzvH342iWrqqVjcMb8ug"
           "jdxHJtbM2p8futS/ObWBiogQTTJOpxHB2sJKc1tS87X0d5Vs3fnKzcZ31HTJlGx9rm3TDa8wcPUKM1CuSD/352+nfCKGEMLC"
           "wuhfvfrik59tkOavu85WAPnoRz86funEhcenk9nbzTTixJttvaCgIeB6E+/Ntgw+6Hp/G6FSf6yXmrTzJujPXZC+TtW2v9At"
           "V5f3efZOSjOPUP3Tab1wub2Wd/ul9HPTGvqMvm0R+UuPGUDmrnyJIs6PR+Nn3n7nte/7whe+MJnvEr5i58xRB5/Rd9x/+I61"
           "tbVHprPZXjOLSb/Blm76/kJpT/vYDOBw80mabPET1szZafqnLLd02tzMhQ4JpHe5gm0X3VxhHozlerb2fsZ6/ozv5+L3OVWb"
           "zO/M9iPQPHEE8cPx8MLOXXsefPG7X32+vfPh//1G7XRM7rz/wfdtrE//bDab7dNY1yIuGN14RmtvjdO2t7bfiGDzNzu3DnK+"
           "rmAthy790r/ZX1Nd6vQstq2E1/1dt97o3ScqZfvNr9tDGeHKV4gw5/Sbq8/nzohZLeLCcDQ8v2N58adeeu6bj/cd7/e80Dn9"
           "eShy5Ih/7puPPL60c8fh0Wj4VCgGwdJQh5ieo7vhmi3SiybGmTvX0nXZzM+Iyg16IrnNJzf29a5kbnOCphnElFrbmR/58dxA"
           "nzmebvpdx8623alzVw9e6ZLxrTzyFW5laBpZhN5IWItmZiEUYTwePbW8Y8fhtPhHrrj42+4TnvuTnfK5L/yns/e8/Yd+d1Ju"
           "LBj2HoNg6Rabesuk1W0X1mw/39K7tHn+fbl26kiP3uhHGL25nFdcp/aChPk5/rJ1WUW2w8f3/affl9wzI7No4J3zriiKOBov"
           "/Math/b9/JPfeOyNrU73+7pT/gqnRAHuvv8j961trv/ibDb7O6Y61FinoUlCbMpm1t2NKfNz57bcst04ZsmjhHuXxml/IfMd"
           "8a7HtdPcVLfNc8653x4ja92QDpFtF1R8n3/anLJjhfAiiX11zs2Gg+EfLS8s/erzz3/tW1vX7m+zAfn7jrhmJ99x/+E7Njc2"
           "PlXW9U/HqrrHEK+aZ3ha0wm5pYnSetrHuXtIe6MW2tHJ1tOXdSzrFdF6i+RjW1OcbbF6kb5ux7Y57m4wBb2/5bFICc6cc40I"
           "IHofvl0U4U8WlpY/lx1tgyz6/fh3+RtagesPmRER7rrnh+/cnG6+v67iAzHW77TIIUP3J1Rx3fCLvjM0nXcP7cJpjwab51Uk"
           "a+3pzaA1s+8Rsmw5RGy5Du97tE+7dq7MHJqpiDsnXl4PEp4ugv/aYGH81ZeffeK53utwVxrC8//lBnRPdPiw49ixeusXPvCB"
           "n16+uH7x6rqcXl1h12htV4HuU2W3WdyBsWjYGGVkYkW6fMOCmrbXyKsi4kzoih9bY2D0SoG6/fU70fbkmzQ+PopRm0gNVomT"
           "KTBxyAYiq87JJUTOi7mzofBvjkJxes+eq09/9bE/Wdv+NIdD5nb0B/Eqf9s/eTMAjkX+hu5NtraVNwusXcvzpz/96R/odX76"
           "05/uTNM5uyKs2w/iiQ97Dic+/wdZ9P6f/wc/5dQjvRSxswAAAABJRU5ErkJggg==";
}

inline std::string rta_ui_page() {
    std::string h;
    h += "<!doctype html><html lang=zh data-theme=dark><head><meta charset=utf-8>";
    h += "<meta name=viewport content='width=device-width,initial-scale=1'>";
    h += "<title>RLPlayer</title>";
    // theme-color 决定 Edge「应用窗口」标题栏/边框的颜色；不设就是系统白，跟深色本体割裂。
    h += "<meta name=theme-color content='#0c0e13'>";
    h += "<link rel=icon type='image/png' href='/favicon.png'>";
    h += "<style>";
    // ---------- 主题变量 ----------
    // 2026-10-27（真窗口 UI 扫描 BUG-1）：--mut2 是「9–11px 次要文字」的专用色，
    // 原来三主题取值只到 3.36/2.84/2.66 :1（WCAG AA 要求 4.5:1），浅色/蓝连大字的 3:1 都不到。
    // 现在按**实测反解**提到 AA：dark #78849a / light #5f6f86 / blue #4f6b8d
    //   （对 --bg / --bg2 / --bg3 分别 5.28~4.88 / 5.12~4.52 / 5.29~4.54，见 build-ufix 报告）
    // 纯装饰用途（进度条填充、PEQ 关闭节点、封面首字占位）不该跟着提亮 ⟹ 拆出 --deco，
    // 取值就是旧的 --mut2，那些地方的像素与改动前完全一致。
    h += ":root{color-scheme:dark;"
         "--bg:#08090c;--bg2:#0c0e13;--bg3:#11141b;"
         "--topbg:linear-gradient(180deg,#12151c,#0b0d11);"
         "--barbg:linear-gradient(180deg,#11141b,#0a0c10);"
         "--line:rgba(255,255,255,.075);"
         "--hov:rgba(255,255,255,.055);--hov2:rgba(255,255,255,.11);"
         "--field:rgba(6,8,11,.9);--crumb:rgba(8,9,12,.94);"
         "--txt:#e9edf5;--txt2:#c3ccdb;--mut:#828ea3;--mut2:#78849a;--deco:#5b6478;"
         "--acc:#3b82f6;--acc2:#8b5cf6;--acc-weak:rgba(59,130,246,.16);--acc-text:#9dc0ff;"
         "--nav-on:linear-gradient(90deg,rgba(59,130,246,.24),rgba(59,130,246,.04));--nav-on-text:#cfe0ff;"
         "--cvbg:#151a24;--phbg:linear-gradient(135deg,#1a2233,#12161f);--ph-txt:rgba(255,255,255,.14);"
         "--shadow:rgba(0,0,0,.45);--track:rgba(255,255,255,.09);--toast:rgba(22,28,38,.97);"
         "--ok:#34d399;--ok-bg:rgba(52,211,153,.14);--ok-line:rgba(52,211,153,.3);--ok-text:#6ee7b7;"
         "--warn:#fbbf24;--danger:#e8654b;--bp-direct:#a78bfa;"
         "}";
    // 白色主题
    h += "html[data-theme=light]{color-scheme:light;"
         "--bg:#f4f6f9;--bg2:#ffffff;--bg3:#eef1f6;"
         "--topbg:linear-gradient(180deg,#ffffff,#f3f5f9);"
         "--barbg:linear-gradient(180deg,#ffffff,#f0f3f8);"
         "--line:rgba(15,23,42,.10);"
         "--hov:rgba(15,23,42,.05);--hov2:rgba(15,23,42,.09);"
         "--field:#ffffff;--crumb:rgba(244,246,249,.94);"
         "--txt:#0f172a;--txt2:#334155;--mut:#5a6b82;--mut2:#5f6f86;--deco:#8794a8;"
         "--acc:#2563eb;--acc2:#7c3aed;--acc-weak:rgba(37,99,235,.12);--acc-text:#1d4ed8;"
         "--nav-on:linear-gradient(90deg,rgba(37,99,235,.13),rgba(37,99,235,.02));--nav-on-text:#1e40af;"
         "--cvbg:#e6ecf5;--phbg:linear-gradient(135deg,#e6ecf6,#dae2ee);--ph-txt:rgba(15,23,42,.20);"
         "--shadow:rgba(15,23,42,.13);--track:rgba(15,23,42,.10);--toast:rgba(255,255,255,.98);"
         "--ok:#059669;--ok-bg:rgba(5,150,105,.10);--ok-line:rgba(5,150,105,.25);--ok-text:#047857;"
         "--warn:#b45309;--danger:#dc2626;--bp-direct:#6d28d9;"
         "}";
    // 浅蓝主题
    h += "html[data-theme=blue]{color-scheme:light;"
         "--bg:#e9f2ff;--bg2:#f7fbff;--bg3:#dcebfe;"
         "--topbg:linear-gradient(180deg,#ffffff,#e9f4ff);"
         "--barbg:linear-gradient(180deg,#f7fbff,#e4f0ff);"
         "--line:rgba(12,60,120,.13);"
         "--hov:rgba(12,60,120,.06);--hov2:rgba(12,60,120,.11);"
         "--field:#ffffff;--crumb:rgba(233,242,255,.94);"
         "--txt:#0b2545;--txt2:#1e3a5f;--mut:#4a6b93;--mut2:#4f6b8d;--deco:#7d97b8;"
         "--acc:#0d6efd;--acc2:#3b9bff;--acc-weak:rgba(13,110,253,.13);--acc-text:#0b5ed7;"
         "--nav-on:linear-gradient(90deg,rgba(13,110,253,.16),rgba(13,110,253,.02));--nav-on-text:#0a58ca;"
         "--cvbg:#d9e9ff;--phbg:linear-gradient(135deg,#dbeafe,#cde2ff);--ph-txt:rgba(11,37,69,.20);"
         "--shadow:rgba(11,37,69,.15);--track:rgba(11,37,69,.10);--toast:rgba(255,255,255,.98);"
         "--ok:#0f766e;--ok-bg:rgba(15,118,110,.10);--ok-line:rgba(15,118,110,.25);--ok-text:#0b5f59;"
         "--warn:#b45309;--danger:#c2410c;--bp-direct:#4338ca;"
         "}";
    h += "*{box-sizing:border-box;margin:0;padding:0}html,body{height:100%}";
    h += "body{font:13px/1.5 'Microsoft YaHei UI','Microsoft YaHei','PingFang SC','Noto Sans CJK SC','Noto Sans SC','Source Han Sans SC','Yu Gothic UI','Hiragino Sans',Inter,'Segoe UI Variable','Segoe UI',system-ui,sans-serif;background:var(--bg);color:var(--txt);overflow:hidden;-webkit-font-smoothing:antialiased}";
    h += "button{font:inherit;color:inherit;background:none;border:0;cursor:pointer}input,select{font:inherit;color:inherit}";
    h += "a{color:inherit;text-decoration:none}";
    // 2026-10-23 用户 261023-04 #8：深色主题下曲目页「默认排序」下拉的**菜单列表**看不清。
    // 原因：<select> 本体有 color:var(--txt)（浅色字），但 <option> 没有显式 background —— 弹层
    // 在某些宿主（WebView2 / 高对比主题）按系统浅底渲染，于是浅字压浅底。
    // 修法：全局给 select / option 都定死 color+background（三套主题都走 CSS 变量），
    //       不依赖浏览器对 <option> 的默认配色。:checked 项再给强调色，键盘/鼠标都看得清。
    h += "select{color:var(--txt);background-color:var(--field)}";
    h += "select option{background-color:var(--bg2);color:var(--txt)}";
    // 选中项不写死「白字 + 强调蓝」（#3b82f6 底上白字对比度只有 3.68:1）；交给系统高亮，
    // 其余选项统一 bg2/txt，深色 16:1 / 浅色 14:1，菜单怎么弹都读得清。
    h += "select option:checked{background-color:var(--acc-weak);color:var(--acc-text)}";
    h += "select option:disabled{color:var(--mut2)}";
    // 3.3.9：切页期间露出的必须是「页面底色」，不能是 body 的深黑。
    // rl 模式下 .main 用 --rl-ground（深绿/米白/浅蓝），这里让 #app 与遮罩都跟随同一底色。
    h += "#app{position:relative;display:grid;grid-template-columns:212px 1fr 378px;grid-template-rows:52px 1fr 88px;height:100vh;overflow:hidden;background:var(--rl-ground,var(--bg))}";
    h += "#app.noq{grid-template-columns:212px 1fr 0}#app.noq #right{display:none}#app.noq #pageVeil{right:0}";
    // 2026-11-12（3.3.8）：整页切换必须左右同帧。切页时主区和右栏一起藏起来，
    // 用主题色遮罩盖住内容区；等左页 DOM + 首屏封面解码完成，再同一帧撤遮罩/显两侧。
    // 只藏右栏会让右栏位置露出黑块，且左页封面异步到达时仍会「队列先出、专辑后到」。
    h += "#app.rlPageSwitching .main,#app.rlPageSwitching #right{visibility:hidden}";
    h += "#pageVeil{display:none;position:absolute;left:212px;right:378px;top:52px;bottom:88px;z-index:40;background:var(--rl-ground,var(--bg));pointer-events:none}";
    // 快页面（<150ms）根本不显示遮罩，避免「闪一下黑」；只有真正慢的切页才铺底色过渡。
    h += "#app.rlPageSwitching.rlSwitchSlow #pageVeil{display:block}";
    h += "#pageVeil{animation:rlVeilIn .12s ease-out}@keyframes rlVeilIn{from{opacity:.35}to{opacity:1}}";
    // 2026-10-23（UI 评审 #1/#3/#9/#18）：窄窗口（≤1240px）右侧队列/歌词抽屉会吃掉 378px，
    // 把主区挤到 434px → 曲目名被压成 0 宽、专辑网格只剩 2 列。窄窗默认收起抽屉，主区优先。
    h += "@media (max-width:1240px){#app{grid-template-columns:200px minmax(0,1fr) 0}#app #right{display:none}#pageVeil{left:200px;right:0}}";
    // 窄窗口下曲目行按「歌名 > 艺术家 > 规格」优先级收列，绝不把歌名压成 0 宽（评审 #3/#18 的根因兜底）
    h += ".trow-track .ar,.trow-track .bd{overflow:hidden}";
    // 261027-03 #3：末尾补 26px —— 曲目行/专辑行都多了一列「＋」，
    // 窄屏媒体查询若还只给 6 列，那个「＋」会被挤到第二行（专辑页在 ≤1400px 一直有这个毛病）。
    h += "@media (max-width:1400px){.trow-track{grid-template-columns:28px 24px minmax(120px,1.8fr) minmax(0,1fr) 0px 58px 26px!important}}";
    h += "@media (max-width:1120px){.trow-track{grid-template-columns:28px 24px minmax(0,1fr) minmax(0,.9fr) 0px 58px 26px!important}}";
    
    // 顶栏
    // 顶栏与内容同底色、无分隔线：整块界面连成一片（QQ 音乐式一体化）。
    h += ".top{grid-column:1/-1;display:flex;align-items:center;gap:10px;padding:0 10px 0 16px;background:var(--bg);border-bottom:0;position:relative;z-index:9;min-width:0}";
    h += ".hsep{width:1px;height:18px;background:var(--line);margin:0 2px;flex:none}";
    h += "#app{--side-width:212px;grid-template-columns:var(--side-width) minmax(0,1fr) 378px}#app.noq{grid-template-columns:var(--side-width) minmax(0,1fr) 0}"
         ".top-brand{box-sizing:border-box;display:flex;align-items:center;gap:10px;width:calc(var(--side-width) - 16px);flex:none;min-width:0}.top-brand .ttl{min-width:0;overflow:hidden}"
         ".top>.hsep{position:absolute;inset-inline-start:calc(var(--side-width) - 1px);top:50%;transform:translateY(-50%);margin:0;pointer-events:none}.queue-drawer-toggle{position:relative;border-radius:9px}.queue-drawer-toggle[aria-expanded=true]{background:var(--acc-weak);color:var(--acc-text)}"
         "#npQueueDrawer{position:absolute;z-index:81;right:56px;top:16px}#npFullscreen{position:absolute;z-index:81;right:16px;top:16px}.queue-drawer-close{margin-inline-start:4px}"
         ".fullscreen-btn[aria-pressed=true],.desklyric-btn.on,.desklyric-btn[aria-pressed=true]{background:var(--acc-weak);color:var(--acc-text)}"
         "#app.noq #right{position:absolute;right:0;top:52px;bottom:88px;width:min(380px,calc(100% - 14px));z-index:80;display:flex;box-shadow:-14px 0 38px rgba(0,0,0,.42);transform:translateX(104%);opacity:0;visibility:hidden;pointer-events:none;transition:transform .24s cubic-bezier(.22,1,.36,1),opacity .2s ease,visibility .24s}"
         "#app.queue-revealed.noq #right{transform:none;opacity:1;visibility:visible;pointer-events:auto}"
         "#npPage #right .rtab[data-t=l]{display:none!important}"
         "#npPage #right #lyricbox{display:none!important}.queue-spacer{pointer-events:none}"
         ".qi.q-rich{height:64px;display:grid;grid-template-columns:20px 45px minmax(0,1fr) auto 24px;gap:8px;align-items:center;box-sizing:border-box}.q-rich .q-art{width:45px;height:45px;object-fit:cover;border-radius:5px;background:var(--hov)}"
         ".q-rich .q-art-placeholder{display:grid;place-items:center;color:var(--mut2)}.q-rich [hidden]{display:none}.q-rich .q-text{min-width:0;text-align:start;border:0;background:none;color:inherit;padding:0}.q-rich .q-text>*{display:block;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}.q-rich strong{font-size:14px;line-height:17px}.q-rich .q-id,.q-rich time{font-size:12px;line-height:14px;color:var(--mut2)}"
         "@media(max-width:1240px){#app{--side-width:200px;grid-template-columns:var(--side-width) minmax(0,1fr) 0}#app #right{position:absolute;right:0;top:52px;bottom:88px;width:min(380px,calc(100% - 14px));z-index:80;display:flex;box-shadow:-14px 0 38px rgba(0,0,0,.42);transform:translateX(104%);opacity:0;visibility:hidden;pointer-events:none;transition:transform .24s cubic-bezier(.22,1,.36,1),opacity .2s ease,visibility .24s}#app.queue-revealed #right{transform:none;opacity:1;visibility:visible;pointer-events:auto}}"
         "#app #npPage #right{position:absolute;right:0;top:0;bottom:0;height:100%;max-height:100%;width:min(440px,calc(100% - 14px));z-index:84;display:flex;box-shadow:-18px 0 54px rgba(0,0,0,.55);transform:translateX(104%);opacity:0;visibility:hidden;pointer-events:none;transition:transform .24s cubic-bezier(.22,1,.36,1),opacity .2s ease,visibility .24s}"
         "#app #npPage #right.queue-visible{transform:none;opacity:1;visibility:visible;pointer-events:auto}";
    h += ".ptitle{font-weight:650;font-size:14px;color:var(--txt);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;max-width:220px;min-width:0;flex:0 1 auto}";
    h += ".pcnt{font-size:11px;color:var(--mut2);white-space:nowrap;min-width:0;overflow:hidden;text-overflow:ellipsis;flex:0 1 auto}";
    h += "#cloudLibraryUpdated{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;min-width:0;color:var(--acc-text)}#cloudLibraryUpdated[hidden]{display:none}";
    h += "@media(max-width:1100px){.top .pcnt{display:none}.top .ptitle{max-width:180px}}";
    h += ".ptools{display:flex;align-items:center;gap:4px;flex:none}";
    h += ".wctl{display:none;align-items:center;margin-left:2px;margin-right:-10px;flex:none}";
    h += "html.webview2 .wctl{display:flex}";
    h += ".wbtn{width:44px;height:52px;border-radius:0;display:grid;place-items:center;color:var(--mut);transition:.12s}";
    h += ".wbtn:hover{background:var(--hov);color:var(--txt)}";
    h += ".wbtn.close:hover{background:#e81123;color:#fff}";
    h += ".wbtn svg{width:12px;height:12px}";
    // ---------- 261024-04 #1：窗口边缘拉伸热区（页面发起 resize） ----------
    // 背景：WebView2 的 3 个子窗口属于别的进程，宿主无法 subclass，鼠标事件全被它们吃掉 ⟹
    // 原生的边缘 hit-test 收不到鼠标。改成「页面发起 resize」：页面在最外 5px 铺 8 条不可见热区，
    // mousedown 时 postMessage('resize:<方向>')，宿主（launcher.cpp）据此走 WM_NCLBUTTONDOWN。
    // 这里只负责**光标形状**与命中区域；真正的判定在 ui_script 的 document 捕获阶段按坐标做
    //（这样 CDP 的合成 mousedown 派给 document 也能触发，与真实鼠标行为一致）。
    // z-index 取最大：必须盖在弹层 / 单曲页 / 设置页之上，否则在那些页面上又拖不动窗口。
    h += "html.webview2 #rzHot{position:fixed;inset:0;z-index:2147483000;pointer-events:none}";
    h += "html.webview2 #rzHot i{position:fixed;display:block;pointer-events:auto;background:transparent}";
    h += "html.webview2 #rzHot .rz-l{left:0;top:0;bottom:0;width:5px;cursor:ew-resize}";
    // 261025（窄窗右边缘拖不动）：右热区回到 5px，与 rzDirAt 的判定带 E=5 一致 ——
    // 261024-05 曾把它收窄到 3px 想"躲开滚动条"，实测反而造成两个问题：
    //   ① 判定带 5px、光标带只有 3px，剩下 2px 里光标不是 ew-resize（看着就不像能拖）；
    //   ② 那 2px 落在原生滚动条上：光标是滚动条，按下时**列表跟着滚一格**再改窗口大小（双重动作）。
    // 真正的解法不是躲，是让滚动条别贴着窗口右边：右边缘的滚动容器由
    // ui_script 的 rzBindEdgeInset() 加 .rz-edge-inset（右侧 5px 透明边框），滚动条整体退到 5px 内侧，
    // 最外 5px 永远属于页面/热区。见下面的 .rz-edge-inset 规则。
    h += "html.webview2 #rzHot .rz-r{right:0;top:0;bottom:0;width:var(--rzband,5px);cursor:ew-resize}";
    h += "html.webview2 #rzHot .rz-t{left:0;right:0;top:0;height:5px;cursor:ns-resize}";
    h += "html.webview2 #rzHot .rz-b{left:0;right:0;bottom:0;height:5px;cursor:ns-resize}";
    h += "html.webview2 #rzHot .rz-tl{left:0;top:0;width:10px;height:10px;cursor:nwse-resize}";
    h += "html.webview2 #rzHot .rz-tr{right:0;top:0;width:10px;height:10px;cursor:nesw-resize}";
    h += "html.webview2 #rzHot .rz-bl{left:0;bottom:0;width:10px;height:10px;cursor:nesw-resize}";
    h += "html.webview2 #rzHot .rz-br{right:0;bottom:0;width:10px;height:10px;cursor:nwse-resize}";
    // 261025：贴住窗口右边缘的滚动容器，右侧让出 --rzband（=5px，与上面热区/RZ_BAND 同值）。
    // 用**透明边框**而不是 margin：box-sizing:border-box ⟹ 外框尺寸/位置不变（不会反馈到探测本身），
    // 只有 padding box 收 5px，而滚动条画在 padding box 里 ⟹ 滚动条退到 5px 内侧。
    // 元素没有背景时，透明边框区不画任何东西（父级底色透上来），视觉零变化。
    h += "html.webview2 .rz-edge-inset{border-right:var(--rzband,5px) solid transparent!important}";
    // #7：.logo 现在是「装图片的框」—— 去掉品牌色渐变底（否则 8px 圆角处会露出一圈蓝边，
    // 和图标本身的深色底打架）；尺寸/圆角/阴影保持不变，只把内容从字母换成 img。
    h += ".logo{width:27px;height:27px;border-radius:8px;background:transparent;display:grid;place-items:center;overflow:hidden;box-shadow:0 2px 14px var(--acc-weak);flex:none}";
    h += ".logo .logoimg{width:27px;height:27px;display:block;object-fit:contain;-webkit-user-drag:none}";
    h += ".ttl{font-weight:650;letter-spacing:.2px;flex:none}.ttl small{display:block;font-size:9px;font-weight:500;color:var(--mut2);letter-spacing:1.3px;margin-top:-3px}";
    h += ".search{flex:1;max-width:460px;margin-left:14px;position:relative}";
    h += ".search input{width:100%;padding:8px 32px 8px 32px;border-radius:9px;border:1px solid var(--line);background:var(--field);transition:.15s;font-size:12.5px}";
    h += ".search input:focus{outline:0;border-color:var(--acc);box-shadow:0 0 0 3px var(--acc-weak)}";
    h += ".search svg{position:absolute;left:10px;top:9px;opacity:.4}";
    // 2026-10-27（真窗口扫描 BUG-2）：960 宽时顶栏搜索框只剩 ~125px，占位符「搜索专辑 / 艺术家 / 曲目…」
    // 被**字符中间硬裁**（input 的 placeholder 默认 clip，且没有省略号）。
    // 两条一起做：① 装不下就换短文案（JS：ui_script.h 的 syncSearchPh，按实测宽度判定，不用魔法断点）；
    //             ② 这里补 ellipsis 兜底 —— Chromium 对 ::placeholder 的 text-overflow 支持不稳，
    //                所以只当补充，不能当主修。
    // 颜色显式写 --mut2：不写就吃浏览器默认占位灰（≈ --txt 的 54% 不透明），AA 无从谈起。
    h += ".search input::placeholder{color:var(--mut2);opacity:1;text-overflow:ellipsis;white-space:nowrap;overflow:hidden}";
    h += ".search .q-clear{position:absolute;right:8px;top:50%;transform:translateY(-50%);background:none;border:none;color:var(--mut2);font-size:16px;line-height:1;cursor:pointer;padding:2px 6px;border-radius:50%;display:inline-flex;align-items:center;justify-content:center;transition:.15s}";
    h += ".search .q-clear:hover{color:var(--txt);background:var(--hov)}";
    h += ".nav-badge{position:absolute;top:2px;right:2px;background:var(--acc);color:#fff;border-radius:10px;font-size:9.5px;padding:0 5px;line-height:14px;font-weight:600;pointer-events:none}";
    h += ".t2.t-next{color:var(--mut2);font-size:11px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;margin-top:2px}";
    h += "@keyframes spin{from{transform:rotate(0deg)}to{transform:rotate(360deg)}}";
    h += ".spinning svg{animation:spin 1s linear infinite}";
    h += ".btn:focus-visible,.ibtn:focus-visible,.k:focus-visible{outline:2px solid var(--acc);outline-offset:2px}";
    h += "button:disabled,.btn:disabled{opacity:.45;cursor:not-allowed}";
    h += ".sp{flex:1}.ibtn{width:32px;height:32px;border-radius:8px;display:grid;place-items:center;color:var(--mut);transition:.15s}";
    h += ".ibtn:hover{background:var(--hov2);color:var(--txt)}";
    // 主题切换
    h += ".themes{display:flex;gap:6px;align-items:center;margin-right:4px}";
    h += ".sw{width:18px;height:18px;border-radius:50%;border:1px solid var(--line);cursor:pointer;transition:.15s;position:relative}";
    h += ".sw:hover{transform:scale(1.12)}";
    h += ".sw.on{box-shadow:0 0 0 2px var(--acc)}";
    h += ".sw[data-theme=dark]{background:linear-gradient(135deg,#1b2130,#0a0b0e)}";
    h += ".sw[data-theme=light]{background:linear-gradient(135deg,#ffffff,#e6e9ef)}";
    h += ".sw[data-theme=blue]{background:linear-gradient(135deg,#e9f2ff,#bcd9ff)}";
    // 侧栏
    h += ".side{background:var(--bg2);border-right:1px solid var(--line);padding:10px 8px;overflow:auto;display:flex;flex-direction:column}";
    h += ".side .sp{flex:1;min-height:12px}";
    // 2026-10-27（261027-02 #3）：左栏是 column flex 容器，条目默认 flex-shrink:1；而 .nav 带
    // overflow:hidden ⟹ 自动最小尺寸为 0 ⟹ 窗口高度不够时条目会被压扁，且各条压扁程度不同
    // （实测 876×608 视口：一级行 29.11px、二级行 36px，差 6.89px = 用户说的「各个元素没有统一间隔」）。
    // 判据：高度不够就让 .side 滚动（它本来就有 overflow:auto），绝不压扁条目。
    h += ".side>*{flex:none}.sqlist>*{flex:none}";
    h += ".side .nav svg{width:16px;height:16px;flex:none}";
    // 2026-10-27（261027-02 #3）：行高必须显式写死 —— 旧代码靠行盒默认值（12.5px 字 ⟹ 18.75px），
    // 与「我的歌单」的二级行（内含 20px 小按钮 ⟹ 行高 20px）天然差 1.25px，用户看到的就是「各元素间隔不统一」。
    // 现在 .nav 行 = 9+9+18 = 36px，二级行也用 18px 行高 + 18px 小按钮 ⟹ 两者逐像素相等。
    h += ".nav{display:flex;align-items:center;gap:10px;padding:9px 12px;border-radius:9px;color:var(--mut);cursor:pointer;font-weight:500;transition:.13s;white-space:nowrap;overflow:hidden;font-size:12.5px;line-height:18px}";
    h += ".nav:hover{background:var(--hov);color:var(--txt)}";
    h += ".nav.on{background:var(--nav-on);color:var(--nav-on-text)}";
    // 2026-10-27（261027-02 #3，用户「播放、我的歌单两个对齐，这一列各个元素没有统一间隔」）：
    // 「播放」区标题（.sec）与「我的歌单」标题（.sqhd）**共用同一套盒模型**，标题左边缘/行高/
    // 到第一项的间距因此逐像素一致。旧账：.sec 是 margin 12px + 无 padding，.sqhd 是 padding-left 22px、
    // 下边距 2px、字距 .6px ⟹ 标题左边缘差 10px、标题到首项间距差 4px、行高也不同。
    h += ".nav svg{flex:none}.sec,.sqlist .sqhd{margin:16px 12px 6px;padding:0;font-size:10px;letter-spacing:1.2px;color:var(--mut2);font-weight:600;line-height:1.2}";
    // 保存的队列（261026-08 #6）：缩进的二级条目，悬停露出「改名 / 删除」两个小按钮
    h += ".sqlist{display:flex;flex-direction:column}";
    // 2026-10-27（261027-02 #3）：.sqhd 的样式已并入上面的 ".sec,.sqlist .sqhd" 组合选择器 ——
    // 两个区块标题必须同一套数字，写两处必然再次漂移（本轮就是这么坏的）。这里不再单独覆盖。
    // #3：二级条目的左内边距 38px = 12px(.nav 内边距) + 16px(图标) + 10px(.nav gap)，
    // 与「播放」区带图标的 .nav 条目**文字左边缘对齐**（预留同样的图标槽）；行高对齐 .nav 的 36px。
    // 261027-04 #3：用户「我的歌单…只有自定义名字，名字前面没有图标，请为歌单添加一个通用的图标标识，
    //   跟上面的播放队列/最近播放/我的最爱等对齐」。旧版 padding-left:38px 只是**空着**一个图标槽 ⟹
    //   文字确实对齐、但槽里没东西，用户看到的就是"没图标"。
    // 现在：padding-left 38→12，槽里放 16px 线性图标（同 .nav svg 尺寸），gap 10 与 .nav 一致
    //   ⟹ 文字左边缘 = .side 的 8px + 12 + 16 + 10 = 46.00px（与一级导航逐像素相同）。
    h += ".sqlist .sqrow{padding:9px 8px 9px 12px;font-size:12px;line-height:18px;gap:10px;min-height:36px}";
    // 2026-11-12：我的歌单标题右侧「+」新建（QQ 音乐式），双击歌单行改名。
    h += ".sqlist .sqhd{display:flex;align-items:center;justify-content:space-between;gap:6px}";
    h += ".sqlist .sqadd{width:18px;height:18px;min-width:18px;padding:0;border:1px solid var(--line);border-radius:5px;background:transparent;color:var(--mut2);font-size:14px;line-height:1;display:grid;place-items:center;cursor:pointer}";
    h += ".sqlist .sqadd:hover{border-color:var(--acc);color:var(--acc-text);background:var(--hov)}";
    h += ".sqlist .sqn{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".sqlist .sqb{width:20px;height:18px;border-radius:5px;display:grid;place-items:center;font-size:12px;line-height:1;color:var(--mut2);flex:none;opacity:0;transition:.12s}";
    h += ".sqlist .sqrow:hover .sqb{opacity:1}";
    h += ".sqlist .sqb:hover{background:var(--hov2);color:var(--txt)}";
    h += ".sqlist .sqb.del:hover{color:var(--danger)}";
    // #2（261026-09）：「我的歌单」空态提示（左栏二级条目区里的一行灰字）
    h += ".sqlist .sqempty{padding:6px 8px 2px 38px;font-size:10.5px;color:var(--mut2);line-height:1.5}";
    // #1（261026-09）我的最爱：顶部一行行为提示 + 单击选中态（双击才是播放整列）
    h += ".favhint{padding:8px 20px 2px;font-size:11.5px;color:var(--mut2);line-height:1.6}";
    h += ".favhint b{color:var(--txt2);font-weight:600}";
    h += ".trow.fsel{background:var(--hov)}";
    // #1：我的最爱列表的列标题（序号/标题/艺术家/专辑）。与 .trow 用同一套 padding/margin/gap，
    // 所以列位置逐像素对齐（本项目的列表都没有表头，这里是因为用户点名要这四列才加一行）
    h += ".favhead{display:grid;gap:11px;align-items:center;padding:2px 20px 6px;margin:0 10px;font-size:10.5px;letter-spacing:.5px;color:var(--mut2)}";
    h += ".favhead .n{text-align:right}.favhead .du{text-align:left}";
    h += ".trow.fsel .n{color:var(--acc-text)}";
    // （历史）我的最爱 / 播放列表页里的「保存的队列」区块 + 行 —— #1 已撤掉页面底部区块，
    // 下面这两条 .sqsec/.sqitem 仅保留给以后可能的复用，当前无 DOM 使用。
    h += ".sqsec{border-top:1px solid var(--line);margin:22px 10px 6px;padding-top:14px}";
    h += ".sechd{display:flex;align-items:center;gap:10px;padding:0 10px 8px;font-size:11px;letter-spacing:.6px;color:var(--mut2)}";
    h += ".sqitem{display:flex;align-items:center;gap:10px;padding:9px 20px;border-radius:8px;font-size:12.5px}";
    h += ".sqitem:hover{background:var(--hov)}";
    h += ".sqitem .sqt{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".sqitem .sqn2{color:var(--mut2);font-size:11px;flex:none}";
    h += ".sqitem .btn{padding:3px 10px;font-size:11px}";
    // 播放列表页（#3）
    h += ".plrow{display:flex;align-items:center;gap:10px;padding:10px 20px;border-bottom:1px solid var(--line);font-size:12.5px}";
    h += ".plrow:hover{background:var(--hov)}";
    h += ".plrow .pln{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;cursor:pointer}";
    h += ".plrow .plc{color:var(--mut2);font-size:11px;flex:none}";
    h += ".plrow .btn{padding:3px 10px;font-size:11px}";
    h += ".pltracks{padding:2px 0 8px 34px}";
    h += ".pltracks .plt{display:flex;align-items:center;gap:8px;padding:5px 12px;font-size:12px;color:var(--txt2);border-radius:7px}";
    h += ".pltracks .plt:hover{background:var(--hov)}";
    h += ".pltracks .plt .ptn{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".pltracks .plt .qdel{width:22px;height:22px;border-radius:5px;color:var(--mut2);flex:none;opacity:0}";
    h += ".pltracks .plt:hover .qdel{opacity:1}";
    h += ".pltracks .plt .qdel:hover{background:var(--hov2);color:var(--danger)}";
    // 主区
    h += "#app.setmode .crumb{display:none}";
    h += ".main{overflow:auto;position:relative}";
    h += ".main>.pad{padding:18px}";
    h += ".btn{padding:6px 13px;border-radius:8px;background:var(--hov);border:1px solid var(--line);font-size:12px;transition:.14s;white-space:nowrap}";
    h += ".btn:hover{background:var(--hov2)}";
    // 禁用态只动透明度与指针 —— 三个主题下都不需要额外配色（标签写回批任务进行中用）
    h += ".btn:disabled{opacity:.45;pointer-events:none}";
    h += ".btn.pri{background:linear-gradient(180deg,var(--acc),var(--acc2));border-color:transparent;color:#fff;font-weight:600;box-shadow:0 2px 12px var(--acc-weak)}";
    h += ".btn.pri:hover{filter:brightness(1.08)}";
    // 专辑网格
    h += ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(152px,1fr));gap:16px;padding:18px}";
    h += ".card{cursor:pointer;transition:.16s;border-radius:11px;padding:7px;margin:-7px}";
    h += ".card:hover{background:var(--hov)}";
    h += ".card .cv{aspect-ratio:1;border-radius:9px;background:var(--cvbg) center/cover no-repeat;border:1px solid var(--line);position:relative;overflow:hidden;box-shadow:0 4px 16px var(--shadow)}";
    h += ".card .cv .ph{position:absolute;inset:0;display:grid;place-items:center;font-size:30px;font-weight:800;color:var(--ph-txt);background:var(--phbg)}";
    h += ".card .cv img{position:absolute;inset:0;width:100%;height:100%;object-fit:cover;display:block}";
    h += ".card .cv .pl{position:absolute;right:7px;bottom:7px;width:32px;height:32px;border-radius:50%;background:var(--acc);display:grid;place-items:center;opacity:0;transform:translateY(5px);transition:.16s;box-shadow:0 3px 12px var(--shadow)}";
    h += ".card:hover .cv .pl{opacity:1;transform:none}";
    h += ".card .nm{font-size:12.5px;font-weight:600;margin-top:9px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += ".card .ar{font-size:11px;color:var(--mut2);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;margin-top:2px}";
    // 专辑头
    h += ".ahead{display:flex;gap:20px;padding:22px 22px 16px;align-items:flex-end}";
    h += ".ahead .cv{width:168px;height:168px;border-radius:12px;background:var(--cvbg) center/cover no-repeat;border:1px solid var(--line);flex:none;box-shadow:0 10px 34px var(--shadow)}";
    h += ".ahead .info{min-width:0;padding-bottom:5px}";
    // 无封面艺术家的首字母占位必须居中在圆形/方形头像内（261024-01 顺带修：以前字母跑到圆外左上角）
    h += ".ahead .cv{position:relative;overflow:hidden}";
    h += ".ahead .cv .ph{position:absolute;inset:0;display:grid;place-items:center;font-size:46px;font-weight:800;color:var(--ph-txt);background:var(--phbg)}";
    h += ".ahead .kind{font-size:10px;letter-spacing:1.4px;color:var(--mut2);font-weight:600}";
    h += ".ahead h1{font-size:26px;line-height:1.2;font-weight:750;letter-spacing:-.4px;margin:5px 0 7px;word-break:break-word;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:100%}";
        h += ".ahead .sub{font-size:12.5px;color:var(--mut);margin-bottom:13px}";
    // ===== 艺术家头像（2026-10-26 261026-01 #1）=====
    // 用户原话：「艺术家页…几乎全都是空白或者是专辑封面」+「不要用专辑封面，也不要大灰块」。
    // 旧实现有两个坑：① .card .cv / .ahead .cv 自带 background:var(--cvbg) —— 图没取到时
    // 留下就是一块**灰底**；② 列表里还渲染了 .ph 首字母块。现在 .acv 一律去掉灰底，
    // 图取不到时露出低饱和圆形占位（浅描边 + 音符图标，opacity .35），<img> 保留但 opacity:0。
    h += ".card .cv.acv,.ahead .cv.acv{background:transparent;border-radius:50%}";
    h += ".card .cv.acv .aph,.ahead .cv.acv .aph{position:absolute;inset:0;display:grid;place-items:center;color:var(--deco);opacity:.9;pointer-events:none}";
    // 2026-10-27（261027-03 #7）：占位从「opacity .35 的音符图标」改成**首字**（用户原话：
    // 「每张头像位置立刻渲染首字母占位（带艺人名首字）」），但仍不许出现 2026-10-26 被否掉的
    // 「大灰块」⟹ 只给字上色（--deco：装饰色，不随 AA 提亮，75% 不透明），不加底色块。
    h += ".acv .aini{font-weight:650;line-height:1;letter-spacing:0;color:var(--deco);opacity:.75}";
    h += ".card .cv.acv img.err,.ahead .cv.acv img.err{opacity:0}";
    h += ".ahead .cv.acv img,.ahead .cv.acv svg{display:block}";
    // 图落地才淡入（.ok 由加载泵在 onload 里加）—— 这样「一张一张出现」看得出来，
    // 也不会出现「解码到一半先画半张」的闪烁。
    h += ".card .cv.acv img,.ahead .cv.acv img{opacity:0;transition:opacity .22s ease}";
    h += ".card .cv.acv img.ok,.ahead .cv.acv img.ok{opacity:1}";
    h += ".ahead .cv.acv img{position:absolute;inset:0;width:100%;height:100%;object-fit:cover}";
    // 头像进度条（复用 .albprog 的骨架）：加载中显示 x/y 且数字会动，收尾后变暗
    h += ".albprog.artprog{padding-top:6px}";
    h += ".albprog.done .t{color:var(--mut2)}";
    h += ".albprog.done .bar i{background:var(--deco)}";
    h += ".albprog .artagain{margin-left:8px;padding:2px 9px;font-size:11px;line-height:1.5}";
    // ===== 单曲页「分析」条（2026-10-27 261027-04 #4）=====
    // 用户要求把「主页/设置-分析」整页搬到**正在播放的那首歌**上，展示三类：动态 / 音质 / 假无损。
    // 版面：一条横向带（3 块并排），夹在「歌词+资料」与「播放控制」之间 —— 进单曲页第一眼就能看到，
    // 又不挤占封面/标题区。每块 = 小标题 + 一句人话结论 + 2×2 指标格（指标名 + 数值 + 单位）。
    // 指标格用 --mut2 小字 + tabular-nums，数值右对齐 ⟹ 三条并排时数字列也能对齐。
    h += ".npanal{display:flex;flex-direction:column;gap:8px;min-width:0}";
    h += ".npanal-hd{display:flex;align-items:center;gap:8px;min-width:0;flex-wrap:wrap;row-gap:4px}";
    h += ".npanal-hd .t{font-size:10px;letter-spacing:1.4px;color:var(--mut2);font-weight:700;white-space:nowrap}";
    h += ".npanal-hd .st{font-size:10.5px;color:var(--mut2);min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npanal-hd .sp{flex:1 1 0;min-width:0}";
// 2026-11-02：英文按钮比中文长，原来是 flex 默认允许收缩 ⟹ 文字溢出盒子、两个按钮压在一起（截图实测）。
//   按钮不收缩，让状态文字收缩。
h += ".npanal-hd .npanal-btn{flex:0 0 auto}";
    h += ".npanal-btn{font-size:10.5px;padding:2px 9px;border-radius:6px;border:1px solid var(--line);background:transparent;color:var(--mut);cursor:pointer;white-space:nowrap;transition:.13s}";
    h += ".npanal-btn:hover{color:var(--txt);border-color:var(--acc);background:var(--hov)}";
    h += ".npanal-btn.on{color:var(--ok-text);border-color:var(--ok-line);background:var(--ok-bg)}";
    h += ".npanal-grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:10px;min-width:0}";
    h += ".npanal-card{background:rgba(255,255,255,.045);border:1px solid rgba(255,255,255,.08);border-radius:11px;padding:6px 10px;min-width:0;display:flex;flex-direction:column;gap:3px}";
    h += ".npanal-card .ct{font-size:10.5px;font-weight:700;letter-spacing:.6px;color:var(--mut);display:flex;align-items:baseline;gap:6px;min-width:0}";
    h += ".npanal-card .ct i{font-style:normal;font-size:9.5px;font-weight:400;color:var(--mut2);letter-spacing:0}";
    // 2026-11-02：英文文案比中文长，原来 nowrap+ellipsis 会把结论吃掉半句 ⟹ 允许折行（最多 3 行）
h += ".npanal-verdict{font-size:12.5px;font-weight:650;color:var(--txt);line-height:1.35;min-width:0;white-space:normal;overflow-wrap:anywhere;display:-webkit-box;-webkit-line-clamp:3;-webkit-box-orient:vertical;overflow:hidden}";
    h += ".npanal-verdict.warn{color:var(--warn)}";
    h += ".npanal-verdict.ok{color:var(--ok-text)}";
    h += ".npanal-verdict.mut{color:var(--mut2);font-weight:500;font-size:11.5px}";
    h += ".npanal-kv{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:0 10px;font-size:10.5px;line-height:1.45}";
    h += ".npanal-kv .r{display:flex;align-items:baseline;justify-content:space-between;gap:6px;min-width:0;flex-wrap:wrap}";
// ③ 假无损卡：值最长（"Bandwidth limited (not judged lossy)"）⟹ 这一卡用单列，避免压到右边那一项
h += "#npAnlFake .npanal-kv{grid-template-columns:minmax(0,1fr)}";
h += "#npAnlFake .npanal-kv .v{text-align:right}";
    h += ".npanal-kv .k{color:var(--mut2);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;flex:0 1 auto;min-width:0}";
    // 2026-11-02：值允许折行（英文长句原来会压到右边那一列上，实测「Verdict」整格压住「Cutoff」）
h += ".npanal-kv .v{font-variant-numeric:tabular-nums;font-weight:600;color:var(--txt2);white-space:normal;overflow-wrap:anywhere;text-align:right;flex:0 1 auto;min-width:0}";
    h += ".npanal-kv .v i{font-style:normal;font-weight:400;color:var(--mut2);font-size:9.5px}";
    h += ".npanal-skel{height:9px;border-radius:4px;background:var(--track);animation:npanlpulse 1.2s ease-in-out infinite}";
    h += "@keyframes npanlpulse{0%,100%{opacity:.35}50%{opacity:.85}}";
    h += "@media (prefers-reduced-motion:reduce){.npanal-skel{animation:none}}";
    // 矮窗（<680px 高，例如 1280x720 或 1366x768 再加缩放）才收起指标格，只留三句结论 ——
    // 800p 这种常见笔记本屏必须**保留指标名 + 数值 + 单位**（用户要求的就是这三样）。
    h += "@media (max-height:680px){.npanal-kv{display:none}}";
    h += "@media (max-width:1100px){.npanal-grid{grid-template-columns:repeat(3,minmax(0,1fr));gap:7px}.npanal-card{padding:6px 8px}}";
    // ===== 分析卡三级折叠（2026-10-27 用户 261027-05 A5）=====
    // L0 = 单行卡（标题在左、摘要贴右，**只有一行**，副标题让位给摘要）；
    // L1 = 上面原有的 .npanal-card（标题 + 一句结论 + 2×2 指标格）；
    // L2 = 追加一块 .npanal-det 横跨三列（全部原始指标 + 判定依据 + caveat）。
    h += ".npanal-ctl{display:flex;align-items:center;gap:6px;min-width:0}";
    h += ".npanal-lvltxt{font-size:10px;color:var(--mut2);border:1px solid var(--line);border-radius:5px;padding:1px 6px;white-space:nowrap}";
    h += ".npanal-card.l0{flex-direction:row;align-items:baseline;gap:8px;padding:5px 10px}";
    h += ".npanal-card.l0 .ct{margin:0;flex:0 0 auto}";
    h += ".npanal-card.l0 .ct i{display:none}";
    h += ".npanal-card.l0 .npanal-verdict{flex:1 1 auto;min-width:0;text-align:right;font-size:11.5px;font-weight:600}";
    h += ".npanal-card.l0 .npanal-verdict.mut{font-size:11px}";
    // L2 的原始指标块**必须自己滚动**：35 行铺开会把播放控制区顶出视口
    // （实测 1600×950 下 L2 高 1038 px ⟹ 控制条 bottom=1136 > innerHeight 858）。
    // 上限 30vh：L1(210) + 30vh(≈290) + 控制区 仍留在视口内；超出部分在块内滚动。
    // position/z-index：L2 撑高后，右栏「AI 整理」浮卡会盖住表头按钮 —— 分析条自己成一层排在它上面。
    // 2026-11-02：分析条是 sticky + z-index:20，但原来**没有背景色** ⟹ 滚到下面时正文会从条缝里透出来，
//   截图里「Completed」徽标就压在分析条标题上。给它一个不透明底。
h += ".npanal{position:relative;z-index:20;background:var(--bg);padding-top:4px;padding-bottom:2px}";
    // 2026-11-02（阿拉伯语实测）：数值格在 RTL 里会被 bidi 重排（"−0.861" 显示成 "0.861-"）⟹
//   数字串单独隔离成 LTR，并按左对齐放回单元格。
h += "html[dir=rtl] .npanal-kv .v,html[dir=rtl] .npanal-det .v{unicode-bidi:isolate;direction:ltr;text-align:left}";
// 2026-11-02（用户：音频质量「必须全部展开」）：原来这里是 30vh 的内部滚动框，展开后还要再滚一次才对，
//   而且判定依据那一组会被截在框口。改成随内容展开（整页滚动）。
h += ".npanal-det{grid-column:1/-1;display:flex;flex-direction:column;gap:6px;min-width:0;max-height:none;overflow:visible;overscroll-behavior:contain;background:rgba(255,255,255,.045);border:1px solid rgba(255,255,255,.08);border-radius:11px;padding:8px 10px}";
    // L2 里一行两格会把"指标名…数值"拉开到 500px，读起来断裂 ⟹ 宽屏四列（窄屏由下面的媒体查询回落两列）
    h += ".npanal-det .npanal-kv{grid-template-columns:repeat(3,minmax(0,1fr))}";
    h += ".npanal-det .dh{font-size:10.5px;font-weight:700;letter-spacing:.6px;color:var(--mut);display:flex;align-items:baseline;gap:6px}";
    h += ".npanal-det .dh i{font-style:normal;font-size:9.5px;font-weight:400;color:var(--mut2);letter-spacing:0}";
    h += ".npanal-det-g{display:flex;flex-direction:column;gap:2px;padding-top:5px;border-top:1px dashed var(--line)}";
    h += ".npanal-det-g:first-child{border-top:0;padding-top:0}";
    h += ".npanal-det-g .dh{font-size:10px;color:var(--mut2);letter-spacing:.3px;font-weight:600}";
    h += ".npanal-det .note{font-size:10.5px;color:var(--mut2);line-height:1.6;white-space:pre-wrap;border-top:1px dashed var(--line);padding-top:5px}";
    // L2 在矮窗里也要给指标格（@media max-height:680px 会隐藏 .npanal-kv）——
    // 用户点开「全部指标」就是为了看数字，再藏起来等于按钮骗人 ⟹ 这里显式恢复。
    h += "@media (max-height:680px){.npanal-det .npanal-kv{display:grid}}";
    h += "@media (max-width:1200px){.npanal-det .npanal-kv{grid-template-columns:repeat(2,minmax(0,1fr))}}";
    // ⚠️ 2026-10-27 本轮实测抓到的**真 bug**（不是本轮引入，是分析卡落地时就带着的）：
    // 指标格里的 <span class=k> 撞上了播放键的全局样式 ".k{width:32px;height:32px;display:grid}"
    // ⟹ 每个指标名只有 32px 宽，一律被截成 2~3 个字（实测 .k 的 scrollWidth=69px、宽度只有 32px，
    // "动态 P95−P10" 显示成 "动态 P…"）。这里把三个属性按回文字宽度。
    h += ".npanal-kv .k{display:block;width:auto;height:auto;min-width:0;place-items:initial}";
    h += ".npanal-kv .v{display:inline;width:auto;height:auto}";
    // 版本对比的提示块（单曲页右键「对比版本…」打开的是弹窗，这里只给样式复用）
    h += ".anl-note{margin-top:6px;font-size:11px;color:var(--mut2);line-height:1.6;white-space:pre-wrap}";
    h += ".anl-empty{color:var(--mut2);font-size:12px;padding:10px 0}";
    h += ".anlrow{display:flex;align-items:baseline;justify-content:space-between;gap:10px;padding:3px 0;border-bottom:1px dashed var(--line);font-size:12px}";
    h += ".anlrow:last-child{border-bottom:0}";
    h += ".anl-k{color:var(--mut);display:flex;align-items:center;gap:5px;min-width:0}";
    h += ".anl-v{font-variant-numeric:tabular-nums;font-weight:600;text-align:right;white-space:nowrap}";
    h += ".anl-v i{font-style:normal;font-weight:400;color:var(--mut2);font-size:10.5px}";
    h += ".anlck input{accent-color:var(--acc)}";
    h += ".anldir{font-weight:600;color:var(--acc-text)}";
    h += ".bio-box{font-size:13px;line-height:1.75;color:var(--txt2);white-space:pre-wrap;word-break:break-word}";
    h += ".bio-box.collapsed{max-height:140px;overflow:hidden;-webkit-mask-image:linear-gradient(180deg,#000 65%,transparent)}";
    // 261024-04 #4b：资料块（AI 整理 / 简介 / 风格 / 来源）原来**没有任何 CSS**（.sec-card 只在标记里出现），
    // 于是专辑页的正文左边界几乎贴到卡片边（实测 0px）。这里补齐卡片外观 + 与设置页 .sgbody 同量级的内边距
    // （设置页卡片 = .sgroup 边框 + .sgbody padding 14px 16px）。左内边距取 18px，判据要求 ≥16px。
    h += ".sec-card{padding:14px 18px;border:1px solid var(--line);border-radius:12px;background:var(--bg2);min-width:0}";
    h += ".sec-card .sec-title{font-size:12px;font-weight:600;letter-spacing:1px;color:var(--mut2);margin-bottom:8px}";
    // 资料整理失败：只留一行「可点击重试」，绝不 toast（261024-04 #7）
    h += ".summ-retry{display:inline-flex;align-items:center;gap:6px;font-size:11.5px;color:var(--mut);cursor:pointer;padding:3px 0}";
    h += ".summ-retry:hover{color:var(--acc-text)}";
    // 专辑页顶部「后台整理曲目资料」的细进度条（不打扰：2px 线 + 一行小字，完成后自己消失）
    h += ".albprog{position:sticky;top:0;z-index:5;display:flex;align-items:center;gap:10px;padding:6px 22px;background:var(--bg);border-bottom:1px solid var(--line)}";
    h += ".albprog .t{font-size:11px;color:var(--mut2);white-space:nowrap}";
    h += ".albprog .bar{flex:1;height:2px;border-radius:2px;background:var(--track);overflow:hidden}";
    h += ".albprog .bar i{display:block;height:100%;width:0;background:var(--acc);transition:width .25s ease}";
    h += ".chip-copy{display:inline-flex;align-items:center;gap:4px;font-size:11.5px;padding:4px 10px;border-radius:6px;background:var(--hov);border:1px solid var(--line);color:var(--txt2);cursor:pointer;transition:.14s;white-space:nowrap}";
    h += ".chip-copy:hover{background:var(--hov2);color:var(--txt)}";
    // 曲目行
    h += ".trow{display:grid;grid-template-columns:34px 1fr 88px 58px;gap:11px;align-items:center;padding:8px 20px;cursor:pointer;border-radius:7px;margin:0 10px;font-size:12.5px}";
    h += ".trow:hover{background:var(--hov)}";
    h += ".trow.on{background:var(--acc-weak)}";
    h += ".trow .n{color:var(--mut2);text-align:right;font-variant-numeric:tabular-nums;font-size:11.5px}";
    h += ".trow .tt{min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += "img.rl-library-art{visibility:hidden}img.rl-library-art.ok{visibility:visible}.track-cloud-art{position:relative;display:grid;place-items:center;color:var(--mut2);font-size:15px}.track-cloud-art img{position:absolute;inset:0;pointer-events:none}#artProgWrap[hidden]{display:none}";
    h += ".album-song-title{display:flex;align-items:center;gap:8px}.album-song-art{width:30px;height:30px;flex:none;border-radius:5px;background:var(--bg3);overflow:hidden;pointer-events:none;user-select:none}.album-song-art img{width:100%;height:100%;object-fit:cover;visibility:hidden;pointer-events:none}.album-song-label{min-width:0;overflow:hidden;text-overflow:ellipsis}";
    h += ".track-source{display:inline-block;flex:none;margin-right:5px;padding:0 4px;border:1px solid var(--line);border-radius:4px;color:var(--mut2);font-size:10px;line-height:1.45;white-space:nowrap;vertical-align:baseline}.album-source-badges{margin:4px 9px 7px}.album-song-title .track-source{margin-right:0}";
    h += ".trow .ar{color:var(--mut2);min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-size:11.5px}";
    // 261027-04 #2：.du 原来**只有 text-align:right**，没有 nowrap/ellipsis ⟹ 长专辑名在窄列里
    // 自动折 2~3 行，把最近播放的行撑成 32/50/68px 各不相同（用户：「每一行的行距不一样」）。
    // 这里补上单行省略（.tt/.ar 早就有了，唯独漏了这一列）。
    h += ".trow .du{color:var(--mut2);text-align:right;font-variant-numeric:tabular-nums;font-size:11.5px;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += ".trow .bd{font-size:9.5px;color:var(--acc-text);text-align:right;letter-spacing:.3px}";
    // 最近播放行（261027-04 #2）：用户「每一行的行距不一样，主要是专辑名称那些占用的行数不一样」。
    // 双保险：①四列全部 minmax(0,..)（旧版是 inline 的 "34px 1fr 160px 92px"，没有 0 下限，
    //   长内容可以把列撑开）；②行高写死 44px —— 无论名字多长，行高恒为 44px。
    // 三列文本都 nowrap+ellipsis，全名走 title（hover 可看），所以"更长"只影响省略号位置，不影响行高。
    h += ".rrow{grid-template-columns:34px minmax(0,1.5fr) minmax(0,1fr) minmax(0,1.1fr);height:46px;padding-block:7px;box-sizing:border-box}";
    h += ".favrow,.sqtrow{min-height:46px;padding-block:7px;box-sizing:border-box}";
    h += ".rrow .du{text-align:left}";
    // 通用列表
    h += ".row{display:flex;align-items:center;gap:11px;padding:9px 18px;cursor:pointer;transition:background .1s;border-bottom:1px solid var(--line)}";
    h += ".row:hover{background:var(--hov)}.row .ico{width:20px;text-align:center;flex:none;opacity:.75}";
    h += ".row .nm{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.row .meta{font-size:11px;color:var(--mut2);flex:none}";
    h += ".rowdir .nm{color:var(--acc-text)}";
    h += ".empty{padding:44px 20px;text-align:center;color:var(--mut2);font-size:12.5px;line-height:2}";
    // 文件夹：地址栏
    h += ".pathbar{display:flex;gap:8px;align-items:center;padding:12px 18px;border-bottom:1px solid var(--line);position:sticky;top:0;background:var(--bg);z-index:4}";
    h += ".pb{width:30px;height:30px;border-radius:8px;border:1px solid var(--line);background:var(--hov);font-size:13px;flex:none}";
    h += ".pb:hover{background:var(--hov2)}";
    h += ".pin{flex:1;min-width:0;padding:7px 11px;border-radius:8px;border:1px solid var(--line);background:var(--field);font-size:12px;font-family:ui-monospace,Consolas,monospace}";
    h += ".pin:focus{outline:0;border-color:var(--acc);box-shadow:0 0 0 3px var(--acc-weak)}";
    h += ".psel{max-width:200px;padding:7px 9px;border-radius:8px;border:1px solid var(--line);background:var(--field);font-size:12px}";
    h += ".frows{padding-bottom:20px}";
    h += ".folder-row{gap:10px}.folder-row .nm strong,.folder-row .nm small{display:block;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}"
         ".folder-row .nm strong{font-weight:550}.folder-row .nm small{font-size:11px;color:var(--mut2);margin-block-start:2px}"
         ".folder-row [data-folder-check]{flex:none;accent-color:var(--acc)}"
         ".folder-row:has([data-folder-check]:checked),.folder-row:focus-within{background:var(--hov)}"
         ".folder-row [data-folder-open]{flex:none;min-width:32px;min-height:30px;padding:0 7px;font-size:15px}"
         ".folder-row [data-folder-open]:focus-visible,.folder-row [data-folder-check]:focus-visible{outline:2px solid var(--acc);outline-offset:2px}"
         ".folder-note,.folder-pager{padding:6px 18px;margin:0;color:var(--mut2);font-size:12px}"
         ".folder-pager{display:flex;align-items:center;gap:10px}.folder-pager[hidden]{display:none}";
    h += ".cloud-library{max-width:850px;margin-inline:auto;padding:clamp(12px,3vw,26px)}"
         ".cloud-library-toolbar,.cloud-connect-actions,.cloud-manage-header{display:flex;flex-wrap:wrap;align-items:center;gap:8px;margin:8px 0 14px}"
         "#list>.cloud-library-toolbar[hidden]{display:none}"
         ".cloud-manage-header{justify-content:space-between}.cloud-panel-title,.cloud-manage-header h2{font-size:19px;margin:12px 0}.cloud-panel-title:focus{outline:none}"
         ".cloud-vendors{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,150px),1fr));grid-auto-rows:1fr;gap:8px;padding:0;border:0;margin:14px 0 20px;min-inline-size:0}"
         ".cloud-vendors legend,.cloud-vendor input{position:absolute;inline-size:1px;block-size:1px;overflow:hidden;clip-path:inset(50%);white-space:nowrap}"
         ".cloud-vendor{position:relative;display:flex;align-items:center;gap:8px;min-width:0;min-height:48px;cursor:pointer;border:1px solid var(--line);border-radius:9px;padding:9px 16px 9px 9px;background:var(--card);overflow-wrap:anywhere}"
         ".cloud-vendor:has(:checked){outline:2px solid var(--rl-accent);outline-offset:-2px}"
         ".cloud-vendor:has(:focus-visible){outline:2px solid var(--rl-accent);outline-offset:2px}"
         ".cloud-vendor:has(:checked)::after{content:'\\2713';position:absolute;inset-block-start:3px;inset-inline-end:5px;color:var(--rl-accent);font-size:11px}"
         ".cloud-provider-mark{display:grid;place-items:center;flex:none;width:29px;height:29px;border-radius:7px;background:#34475e;color:white;font-size:11px;font-weight:700}"
         ".cloud-provider-baidu,.cloud-provider-onedrive{background:#234eae}.cloud-provider-quark{background:#4e39ad}.cloud-provider-aliyun{background:#7b40b0}.cloud-provider-139{background:#006a69}.cloud-provider-google{background:#256244}"
         ".cloud-account-list,.cloud-library-tracks{list-style:none;padding:0;margin:6px 0}"
         ".cloud-account-row{position:relative;display:grid;grid-template-columns:auto minmax(0,1fr) auto auto;gap:8px;align-items:center;padding:8px 10px;margin:5px 0;background:var(--card);border:1px solid var(--line);border-radius:8px}"
         ".cloud-account-main{cursor:pointer;text-align:start;padding:3px;border:0;background:none;color:inherit;min-width:0}"
         ".cloud-account-main strong,.cloud-account-main span{display:block;overflow-wrap:anywhere}.cloud-account-main span,.cloud-account-row small{font-size:11px;color:var(--mut2)}"
         ".cloud-account-menu summary,.cloud-more summary{cursor:pointer}.cloud-account-menu summary{list-style:none;font-size:18px;padding:1px 6px}"
         ".cloud-account-menu[open] div{position:absolute;inset-inline-end:8px;top:calc(100% - 4px);z-index:2;display:grid;gap:5px;padding:6px;border:1px solid var(--line);border-radius:8px;background:var(--card)}"
         ".cloud-account-error{grid-column:2/-1;margin:0;color:var(--mut2);overflow-wrap:anywhere;font-size:12px}"
         ".cloud-account-error p{margin:3px 0}.cloud-account-error p:empty,#cloudPickerError:empty,#cloudPickerNotice:empty,#cloudPickerChosenKind:empty{display:none}"
         ".cloud-more{flex-basis:100%;margin:10px 0}.cloud-empty{color:var(--mut2)}"
         ".cloud-openlist-form{max-width:520px;margin-top:12px}.cloud-openlist-form label{display:grid;gap:5px;margin:9px 0}.cloud-openlist-form input{min-width:0}"
         ".cloud-grant-flow{inline-size:min(100%,560px);min-inline-size:0;overflow-wrap:anywhere}"
         ".cloud-grant-step{display:grid;justify-items:start;gap:8px;min-inline-size:0;padding-block:14px;border-block-end:1px solid var(--line)}"
         ".cloud-grant-step h3{font-size:14px;font-weight:650;margin:0;color:var(--txt)}"
         ".cloud-grant-flow .hint{margin:0;line-height:1.55}.cloud-grant-details{padding-block:5px}.cloud-grant-details summary{cursor:pointer;color:var(--txt2)}"
         ".cloud-grant-details[open]>*:not(summary){margin-block-start:7px}.cloud-grant-flow>.cloud-grant-details{margin-block-start:7px}"
         ".cloud-grant-step input,.cloud-grant-step select{box-sizing:border-box;max-inline-size:100%;min-width:0;padding:8px 10px;color:var(--txt);background:var(--field);border:1px solid var(--line);border-radius:8px;font:inherit}"
         ".cloud-grant-step input{inline-size:100%}.cloud-grant-step input:focus,.cloud-grant-step select:focus{outline:none;border-color:var(--acc);box-shadow:0 0 0 3px var(--acc-weak)}"
         ".cloud-grant-actions{display:flex;flex-wrap:wrap;align-items:center;gap:8px}.cloud-grant-actions .btn,.cloud-grant-step>.btn{white-space:normal}"
         ".cloud-grant-link{padding:4px;border:0;background:none;color:var(--txt2);cursor:pointer;text-decoration:underline;text-underline-offset:2px}"
         ".cloud-qr-img{display:block;width:180px;height:180px;border-radius:10px;background:#fff;padding:8px;box-sizing:border-box}"
         "#cloudGrantChoice{max-inline-size:100%}#cloudGrantChoice label{display:grid;gap:4px}#cloudGrantStatus:empty{display:none}"
         ".cloud-library-tracks{max-height:190px;overflow:auto}.cloud-library-tracks li,.cloud-picker-line{display:flex;gap:8px;padding:5px 0;align-items:center;justify-content:space-between;border-bottom:1px solid var(--line)}"
         ".cloud-library-tracks li span,.cloud-picker-line span{overflow-wrap:anywhere;min-width:0}.cloud-picker-line span{flex:1}"
         ".cloud-picker-line{padding:5px 8px;min-height:34px}.cloud-picker-line.rowdir,.cloud-root-choice{cursor:pointer}"
         ".cloud-picker-items{max-height:340px;overflow:auto}.cloud-picker-line button,.cloud-library-tracks button{flex:none}";
    h += ".row .nm.dir{color:var(--acc-text);font-weight:550}";
    // 播放队列主视图
    h += ".qlist2{padding:4px 0 24px}";
    h += ".qrow{display:flex;align-items:center;gap:12px;padding:9px 18px;cursor:pointer;border-bottom:1px solid var(--line);transition:background .1s}";
    h += ".qrow:hover{background:var(--hov)}";
    h += ".qrow.on{background:var(--acc-weak)}.qrow.on .qt{color:var(--acc-text);font-weight:650}";
    h += ".qrow .qn{width:26px;text-align:right;font-size:11px;color:var(--mut2);flex:none;font-variant-numeric:tabular-nums}";
    h += ".qrow .qt{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-size:12.5px}";
    h += ".qrow .qp{font-size:11px;color:var(--mut2);flex:none;max-width:38%;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    // ★ 261027-03 #3：× 从 opacity:0 改成常显 .45（hover 1）——
    //   用户「已经添加的歌曲不能删除」的真因不是删不掉（实测点得到），而是**根本看不见**这个按钮。
    //   同时补上 button 的复位样式（旧版这行少了 background/border/cursor，× 长成系统灰键）。
    h += ".qrow .qdel{width:24px;height:24px;border-radius:6px;color:var(--mut2);flex:none;opacity:.6;transition:opacity .12s,background .12s,color .12s;background:none;border:none;cursor:pointer;font-size:15px;line-height:1;display:flex;align-items:center;justify-content:center;font-family:inherit}";
    h += ".qrow:hover .qdel{opacity:1}.qrow .qdel:hover{background:var(--hov2);color:var(--danger)}";
    h += ".qrow .qdel:focus-visible{opacity:1;outline:2px solid var(--acc);outline-offset:1px}";
    // 队列页工具条（＋ 添加曲目 / 排序 / 撤销排序 / 保存为歌单 / 清空队列）
    // 261027-04 #1：用户「'添加曲目'和'保存为歌单'、'清空队列'不在同一行，把后两个放到'添加曲目'右面」。
    // 旧版：「保存为歌单 / 清空队列」在顶栏 head() 的 #tools 里，「＋ 添加曲目」在这条 .qhd 里 ⟹
    //   两条不同的行，怎么调都对不齐。现在三个按钮同在这条 flex 行：
    //     [＋ 添加曲目]  ……（排序组）……  [保存为歌单][清空队列]
    // 高度写死 30px + inline-flex 居中：.btn 原来只有 padding，'＋ 添加曲目' 的全角＋会撑高行盒，
    //   三个按钮 top 会差 1~2px（正是用户说的"不在同一行"）。写死之后 top 差 0.00px。
    // flex-wrap:wrap + .qhdend{margin-left:auto}：窄窗（<1100px）整行换行时，右组作为**一整块**下沉，
    //   不会一个按钮留在上一行、一个掉到下一行。
    h += ".qhd{display:flex;align-items:center;gap:8px;row-gap:8px;padding:10px 20px 6px;flex-wrap:wrap}";
    // 2026-10-27：.qhdsp 现在是**显式弹性占位**（HTML 里真实存在的 span），比 margin-left:auto 可靠 ——
    // 后者在 flex-wrap 容器里遇到空间不足会把右组挤到第二行且被内容盖住（1340 宽实机已复现）。
    h += ".qhdmid,.qhdend{display:flex;align-items:center;gap:8px;flex:none}";
    h += ".qhdend{margin-left:0}";
    // 2026-10-27：qhdmid 也**不能**用 margin-left:auto —— 实测它会像 qhdend 一样被挤出可视区。
    // 这条工具条上的一切都必须按顺序左排，靠 flex-wrap 换行，绝不靠剩余空间定位。
    h += ".qhdmid{margin-left:0}";
    // ⚠️ 临时诊断（2026-10-27 铁律 11 排查）：给右组加红底黄边，用来判断它到底是"不可见"还是"没渲染"。
    //    定位确认后必须删掉这一行。
    h += ".qhd .btn{height:30px;display:inline-flex;align-items:center;justify-content:center;padding:0 13px;line-height:1}";
    h += ".qhdlb{font-size:12px;color:var(--mut2)}";
    h += ".qhdhint{font-size:11px;color:var(--acc-text);background:var(--acc-weak);border-radius:10px;padding:2px 8px}";
    h += ".qaddr{display:flex;align-items:center;gap:10px;padding:7px 10px;border-bottom:1px solid var(--line);cursor:pointer;transition:background .1s}";
    h += ".qaddr:hover{background:var(--hov)}";
    h += ".qaddr.added{opacity:.55}";
    h += ".qaddr .qt1{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-size:12.5px}";
    h += ".qaddr .qa2{flex:none;max-width:38%;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-size:11px;color:var(--mut2)}";
    h += ".qaddr .qd{flex:none;width:52px;text-align:right;font-size:11px;color:var(--mut2);font-variant-numeric:tabular-nums}";
    // 拖拽提示
    h += "#dropmask{position:fixed;inset:0;z-index:90;display:none;align-items:center;justify-content:center;background:rgba(8,9,12,.72);backdrop-filter:blur(2px);pointer-events:none}";
    h += "#dropmask.on{display:flex}";
    h += "#dropmask>div{border:2px dashed var(--acc);border-radius:16px;padding:42px 64px;font-size:16px;color:var(--acc-text);background:rgba(59,130,246,.08)}";
    // 右侧
    h += "#right{background:var(--bg2);border-left:1px solid var(--line);display:flex;flex-direction:column;overflow:hidden}";
    h += ".rhead{display:flex;align-items:center;gap:8px;padding:10px 14px;border-bottom:1px solid var(--line);font-size:12px;font-weight:600;color:var(--txt2);flex:none;min-height:42px}";
    h += ".rhead .cnt{font-weight:400;color:var(--mut2);font-size:11px}.rbody{flex:1;overflow:auto}";
    h += ".qi{display:flex;gap:9px;padding:8px 14px;cursor:pointer;border-left:3px solid transparent;font-size:12.5px;align-items:center}";
    h += ".qi:hover{background:var(--hov)}";
    h += ".qi.on{background:var(--acc-weak);border-left-color:var(--acc);color:var(--acc-text)}";
    h += ".qi .n{color:var(--mut2);width:20px;flex:none;text-align:right;font-variant-numeric:tabular-nums;font-size:11px}";
    h += ".qi .t{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += ".qi .qdel{width:20px;height:20px;border-radius:4px;color:var(--mut2);opacity:0;transition:.12s;background:none;border:none;cursor:pointer;font-size:14px;line-height:1;display:flex;align-items:center;justify-content:center;flex:none}";
    h += ".qi:hover .qdel{opacity:1}.qi .qdel:hover{background:var(--hov2);color:var(--danger)}";
    h += ".ctx-menu{position:fixed;z-index:9999;background:var(--bg2);border:1px solid var(--line);border-radius:8px;box-shadow:0 8px 24px var(--shadow);padding:4px 0;min-width:130px;user-select:none}";
    h += ".ctx-item{padding:7px 14px;cursor:pointer;font-size:12.5px;color:var(--txt);display:flex;align-items:center;gap:8px;transition:background .1s}";
    h += ".ctx-item:hover{background:var(--hov)}.ctx-item.danger:hover{color:var(--danger);background:var(--hov2)}";
    // 右栏快速设置
    h += ".set{padding:14px;display:none}.set.on{display:block}.fld{margin-bottom:14px}";
    h += ".fld label{display:block;font-size:11px;color:var(--mut);margin-bottom:5px;font-weight:500}";
    h += ".fld select,.fld input{width:100%;padding:7px 10px;border-radius:8px;border:1px solid var(--line);background:var(--field);transition:.15s;font-size:12px}";
    h += ".fld select:focus,.fld input:focus{outline:0;border-color:var(--acc)}";
    h += ".chk{display:flex;align-items:center;gap:8px;font-size:12px;color:var(--txt2);cursor:pointer;margin-bottom:11px}.chk input{width:15px;height:15px;accent-color:var(--acc)}";
    h += ".rootline{display:flex;align-items:center;gap:6px;font-size:11.5px;color:var(--mut);padding:5px 0;border-bottom:1px solid var(--line)}";
    h += ".rootline span{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;direction:rtl;text-align:left}";
    h += ".rootline button{color:var(--mut2);font-size:15px;line-height:1;padding:0 6px}";
    h += ".rootline button:hover{color:var(--danger)}";
    // 播放条
    // 2026-10-23 用户 261023-04 #1（底栏严重错误）：现场是「控制键被推到最右、中间只有一行黄色非 bit-perfect、
    // 信号链/歌词/音量整组不见了」。根因：底栏是 3 列 grid，但 #bpBadge 作为第 4 个子项插在 .np 与 .ctr 之间，
    // grid 自动排布把 .ctr 放到第 3 列、把 .vol 挤到第 2 行（88px 行高之外 = 看不见）。
    // 修法（判据：控制组中心与底栏中心偏差 < 8px；bLyric/bChain/音量任何宽度都可见）：
    //   ① 三列改为 minmax(0,1fr) | auto | minmax(0,1fr)：左右两列严格等宽 ⟹ 中间控制组水平居中；
    //   ② bit-perfect 状态改为紧凑 chip（#bpBadge），收进右侧状态簇，不再占中间列；
    //   ③ 窄屏压缩音量条/隐藏格式徽标，但歌词、信号链、音量三件套始终保留。
    h += ".bar{grid-column:1/-1;display:grid;grid-template-columns:minmax(0,1fr) auto minmax(0,1fr);align-items:center;gap:14px;padding:0 16px;background:var(--barbg);border-top:1px solid var(--line)}";
    h += ".np{display:flex;align-items:center;gap:11px;min-width:0;max-width:340px;justify-self:start;cursor:pointer;border-radius:10px;padding:4px 6px;margin-left:-6px;transition:.14s}";
    h += ".np:hover{background:var(--hov)}";
    h += ".cv2{width:56px;height:56px;border-radius:9px;flex:none;background:var(--cvbg) center/cover no-repeat;border:1px solid var(--line);box-shadow:0 3px 14px var(--shadow)}";
    h += ".np .tx{min-width:0}.np .t1{font-size:12.5px;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += ".np .t2{font-size:10.5px;color:var(--mut2);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;margin-top:2px}";
    h += ".ctr{display:flex;flex-direction:column;align-items:center;gap:7px;width:clamp(300px,34vw,540px);flex:none}.keys{display:flex;align-items:center;gap:6px}";
    // bit-perfect 状态 chip（#bpBadge）：紧凑小标签，颜色区分三态；空态不占位。
    // 颜色全部走主题变量：--ok-text / --warn / --bp-direct（三套主题各一份，浅色底也够对比度）。
    h += "#bpBadge{display:none;align-items:center;font-size:9.5px;font-weight:700;letter-spacing:.4px;padding:2px 7px;border-radius:5px;border:1px solid var(--line);background:var(--hov);white-space:nowrap;line-height:1.5}";
    h += "#bpBadge.bp-yes{display:inline-flex;color:var(--ok-text);border-color:var(--ok-line);background:var(--ok-bg)}";
    h += "#bpBadge.bp-no{display:inline-flex;color:var(--warn);border-color:currentColor;background:var(--hov)}";
// 2026-10-25（261025-02 #1）：升频三态（PCM-PCM / PCM-DSD / DSD-DSD）统一用 bp-up 的冷色，
// 与 bit-perfect 的绿、非 bit-perfect 的橙区分开 —— 一眼能看出「这次到底有没有动数据」。
h += "#bpBadge.bp-up{display:inline-flex;color:var(--acc);border-color:currentColor;background:var(--hov)}";
// 2026-10-26（261025-02 #3）：曲目行「+」入队按钮 —— 默认淡显，hover 行才亮，键盘也够得着
h += ".add-btn{display:flex;align-items:center;justify-content:center;width:20px;height:20px;border-radius:6px;border:1px solid var(--line);background:transparent;color:var(--mut2);font-size:14px;line-height:1;cursor:pointer;padding:0;opacity:.6;transition:opacity .12s,color .12s,border-color .12s}";
h += ".trow:hover .add-btn{opacity:1}";
h += ".add-btn:hover{color:var(--acc);border-color:var(--acc);background:var(--hov)}";
h += ".add-btn:focus-visible{opacity:1;outline:2px solid var(--acc);outline-offset:1px}";
h += ".ctxmenu{position:fixed;z-index:9000;min-width:132px;padding:4px;border-radius:11px;border:1px solid var(--line);background:var(--bg2);backdrop-filter:blur(16px);box-shadow:0 12px 34px rgba(0,0,0,.42);animation:rlPopIn .15s cubic-bezier(.16,1,.3,1);transform-origin:top left}";
h += "@keyframes rlPopIn{from{opacity:0;transform:translateY(-4px) scale(.97)}to{opacity:1;transform:none}}";
h += "@keyframes rlNpIn{from{opacity:0;transform:scale(.985)}to{opacity:1;transform:none}}";
h += "@keyframes rlModalIn{from{opacity:0;transform:translateY(8px) scale(.97)}to{opacity:1;transform:none}}";
h += "@keyframes rlVolPopIn{from{opacity:0;transform:translateY(8px) scale(.96)}to{opacity:1;transform:none}}";
h += ".ctx-slider-box{padding:4px 11px 8px;display:flex;flex-direction:column;gap:6px}";
h += ".ctx-slider-head{display:flex;align-items:center;justify-content:space-between;gap:8px;font-size:11px;color:var(--mut2)}";
h += ".ctx-slider-val{font-size:11.5px;font-weight:600;color:var(--txt);font-variant-numeric:tabular-nums}";
h += ".ctx-slider-reset{font-size:10.5px;color:var(--acc-text);background:var(--hov);border:1px solid var(--line);border-radius:5px;padding:1px 6px;cursor:pointer;transition:.12s}";
h += ".ctx-slider-reset:hover{border-color:var(--acc);background:var(--hov2)}";
h += ".ctx-range{width:100%;height:5px;accent-color:var(--acc);cursor:pointer;margin:2px 0}";
h += ".ctx-ticks{position:relative;display:flex;justify-content:space-between;font-size:9.5px;color:var(--mut2);font-variant-numeric:tabular-nums;padding-top:4px;margin-top:1px}";
h += ".ctx-ticks span{position:relative;text-align:center}";
h += ".ctx-ticks span::before{content:'';position:absolute;left:50%;top:-5px;width:1px;height:4px;background:var(--mut2);opacity:.65;transform:translateX(-50%)}";
h += ".ctx-ticks span.major{color:var(--txt2);font-weight:600}";
h += ".ctx-ticks span.major::before{height:6px;background:var(--acc);opacity:.9}";
h += ".ctxitem{padding:7px 11px;border-radius:6px;font-size:12.5px;cursor:pointer;white-space:nowrap}";
h += ".ctxitem:hover{background:var(--hov);color:var(--acc)}";
h += ".ctxitem.has-sub{display:flex;align-items:center;justify-content:space-between;gap:18px;position:relative}";
h += ".ctxitem.has-sub .ctxarrow{color:var(--mut2);font-size:14px;line-height:1}";
h += ".ctxsub{display:none;position:absolute;left:100%;top:-4px;min-width:170px;max-width:300px;max-height:320px;overflow:auto;padding:4px;border:1px solid var(--line);border-radius:8px;background:var(--bg2);box-shadow:0 10px 30px rgba(0,0,0,.35);z-index:9001}";
h += ".ctxitem.has-sub.open .ctxsub,.ctxitem.has-sub:hover .ctxsub{display:block}";
h += ".ctxitem.has-sub.flip .ctxsub{left:auto;right:100%}";
h += ".ctxsub .ctxitem{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
h += ".ctxsub .ctxmuted{color:var(--mut2);cursor:default;font-size:11.5px}";
h += ".cvSrc{padding:8px 10px;border:1px solid var(--line);border-radius:8px;background:var(--field);font-size:12px;color:var(--txt);margin-bottom:10px;line-height:1.5}";
h += ".cvGrid{display:grid;grid-template-columns:1fr 1fr;gap:10px}";
h += ".cvField{display:flex;flex-direction:column;gap:4px;min-width:0}";
h += ".cvField.wide{grid-column:1 / -1}";
h += ".cvField label{font-size:11.5px;color:var(--mut)}";
h += ".cvField select,.cvField input[type=text],.cvField input[type=number]{height:30px;padding:0 8px;border-radius:7px;border:1px solid var(--line);background:var(--field);color:var(--txt);font-size:12.5px;outline:none;width:100%;box-sizing:border-box}";
h += ".cvField select:focus,.cvField input:focus{border-color:var(--acc)}";
h += ".cvRow{display:flex;gap:8px;align-items:center}";
h += ".cvChks{display:flex;flex-wrap:wrap;gap:12px;margin-top:8px;font-size:12px;color:var(--txt)}";
h += ".cvChks label{display:flex;align-items:center;gap:6px;cursor:pointer}";
h += ".cvBar{height:6px;border-radius:99px;background:var(--field);border:1px solid var(--line);overflow:hidden;margin-top:10px}";
h += ".cvFill{height:100%;width:0;background:linear-gradient(90deg,var(--acc),var(--acc2));transition:width .16s linear}";
h += ".cvStatus{font-size:12px;color:var(--mut);margin-top:6px;min-height:18px;word-break:break-all}";
h += ".cvFoot{display:flex;gap:8px;justify-content:flex-end;align-items:center;margin-top:12px}";
h += "@media (max-width:540px){.cvGrid{grid-template-columns:1fr}}";
    h += "#bpBadge.bp-direct{display:inline-flex;color:var(--bp-direct);border-color:currentColor;background:var(--hov)}";
    // 2026-10-30：第四态「链路逐位·源有损」。用中性的青蓝，不用黄色 —— 黄色是"出问题了"，
    // 而这一态恰恰说明链路没问题、只是源本身有损（mp3/aac）。染成警告色会继续误导用户。
    h += "#bpBadge.bp-lossy{display:inline-flex;color:#38bdf8;border-color:currentColor;background:var(--hov)}";
    // 窄屏（1024 级）：中间控制组收窄、右侧只压缩音量条与格式徽标 —— 歌词/信号链/音量必须还在。
    h += "@media (max-width:1180px){.bar{gap:10px;padding:0 12px}.ctr{width:300px}.np{max-width:260px}.np .cv2{width:48px;height:48px}.vol{gap:6px}.vol input[type=range]{width:64px}#fmt{display:none}}";
    h += "#bRep{position:relative}";
    // 2026-11-12：循环键与其它播放键的图标必须同一视觉中心。旧版 #repIco 是行内 span，
    // 基线/行高把图标往下顶；单曲「1」也没有钉在右下角。两者都改成网格居中。
    h += "#bRep>span,#npRep>span{display:grid;place-items:center;line-height:0;width:100%;height:100%}#repIco{display:grid;place-items:center;line-height:0;width:100%;height:100%}";

    // 正在播放整页（2026-10-23 用户 261023-04 #5：仍有黑边框）
    // 根因更正：1.3.8 的「负 inset + padding 补偿」在几何上不可能盖住那条缝 ——
    //   #npPage 是 WebView 内的覆盖层，CSS 只能超出**页面视口**，超不出 WebView 控件本身；
    //   而 launcher 为了让 WM_NCHITTEST 拿到边缘缩放热区，把 WebView 内缩了 kBandInset(5 逻辑像素)，
    //   这条边带由宿主用主题 --bg 上色，WebView 永远盖不到它。不同 DPI 下边带是 5~8 物理像素，
    //   页面边缘却仍是模糊封面的彩色像素 ⟹ 视觉上就是一圈黑框。
    // 现在的修法：让页面**最外圈像素自己等于 --bg**（8px 纯色 + 64px 柔和内阴影形成暗角），
    //   宿主边带与 --bg 逐字节同色（launcher.cpp 的 kBgDark/kBgLight/kBgBlue 与 ui_page 的 --bg 一致），
    //   接缝两侧颜色差 ≈ 0，任何 DPI/窗口尺寸都看不出来；缩放热区仍由宿主边带保留，不受影响。
    h += "#npPage{position:fixed;inset:0;z-index:70;display:none;background:var(--bg);overflow:hidden}";
    h += "#npPage.on{display:block;animation:rlNpIn .24s cubic-bezier(.16,1,.3,1)}";
    // 边带同色暗角：最外 8px 纯 --bg（覆盖宿主 5~8 物理像素的边带），再向内 64px 柔和过渡。
    // 用「8px 实心边框 + 内阴影」而不是两层 box-shadow：边框像素是纯 --bg（逐像素实测 08090C），
    // 保证宿主 5px 边带与页面外圈逐字节同色；内阴影从边框内侧开始做暗角渐隐。
    // 2026-10-24（用户实机：这条"同色外圈 + 暗角"反而变成明显的黑边过渡）：
// 宿主已改为 WebView 满幅（launcher kBandInset=0），页面不需要再遮任何边带 → 整块删除。
h += "#npPage .npedge{display:none}";
    // 拖拽条：贴顶 34px，透明，不挡下方内容（z-index 高于背景、低于关闭按钮）
    h += "#npPage .npgrip{position:absolute;top:0;left:0;right:0;height:34px;z-index:5;cursor:grab;background:transparent}";
    h += "#npPage .npgrip:active{cursor:grabbing}";
    h += ".npbg{position:absolute;inset:-60px;background-size:cover;background-position:center;filter:blur(64px) saturate(1.15) brightness(.38);transform:scale(1.08)}";
    h += ".npveil{position:absolute;inset:0;background:linear-gradient(180deg,rgba(8,9,12,.35),rgba(8,9,12,.82))}";
    // 三段式网格（261024-01 #3b，用户原话「丑的令人震惊」）：
    //   行1 封面+标题 / 行2 歌词（左）+ 资料标签栏（右，默认只露标签）/ 行3 控制区。
    //   资料内容改为右侧抽屉，默认完全不出现在版面上；歌词与资料永远**左右相邻**，绝不上下堆叠。
    //   旧版四行（资料整行 + 歌词整行）已删除 —— 那正是用户说的"上下排列丑到不忍直视"。
    // 内容列限宽并居中：hero / 歌词+标签栏 / 控制区 共用同一条左右边界（对齐判据靠这个，而不是靠肉眼）
    // 2026-10-27（261027-04 #4）：行数 3 → 4 —— 新增的「分析条」夹在 歌词/资料 与 控制区 之间
    // （行3 = #npAnal，auto 高；行2 仍是 minmax(0,1fr) ⟹ 只有歌词那一行会被压缩，绝不溢出窗口）。
    h += ".npgrid{position:relative;z-index:2;height:100%;display:grid;grid-template-rows:auto minmax(0,1fr) auto;gap:18px;padding:44px 40px 18px;box-sizing:border-box;max-width:1240px;margin:0 auto}";
    h += ".npgrid.nolyric #npLyric{display:none}";
    // 行2：歌词区占满主区域（曲目信息已整合进右上角右侧面板）
    h += ".npbody{display:grid;grid-template-columns:minmax(0,1fr);gap:22px;min-height:0;align-items:stretch}";
    // 261024-05 A12：AI 关闭时「专辑」标签也要常驻（本地曲目）——无歌词时歌词列 display:none，
    // 药丸卡会被当成第一列拉伸成整行（截图可见），这里显式钉在右列并靠右，保持与有歌词时同一位置。
    h += ".nprail{display:none;min-height:0;align-self:start;grid-column:2;grid-row:1;justify-self:end}";
    h += ".nprail.on{display:block}";
    // 资料卡：右侧一张紧凑浮卡（caption + 三个标签），比"贯穿全高的分隔线 + 飘着的药丸"更像正式组件
    h += ".nprailcard{display:flex;flex-direction:column;gap:5px;padding:9px;border-radius:14px;background:rgba(255,255,255,.045);border:1px solid rgba(255,255,255,.08);backdrop-filter:blur(8px);min-width:104px}";
    h += ".nprailcap{font-size:9.5px;letter-spacing:1.5px;color:var(--mut2);font-weight:700;padding:0 4px 3px}";
    h += ".npchipwrap{display:flex;flex-direction:column;align-items:stretch;gap:4px;min-height:0}";
    // 标签（歌曲/专辑/艺术家/作品）：默认只露这一列药丸，点开才从右侧滑出抽屉。
    h += ".npchip{display:flex;align-items:center;gap:8px;justify-content:space-between;padding:7px 10px;border-radius:9px;font-size:12px;color:var(--mut);background:transparent;border:1px solid transparent;cursor:pointer;transition:.14s;white-space:nowrap;line-height:1.5;text-align:left}";
    h += ".npchip:hover{color:var(--txt);background:rgba(255,255,255,.09)}";
    h += ".npchip.on{color:var(--acc-text);background:var(--acc-weak);border-color:var(--acc-weak);font-weight:600}";
    // 261024-02 #5：单曲页「推送到设备」按钮（和元数据芯片同一行；投放中高亮）
    h += ".npcast{display:inline-flex;align-items:center;gap:0;font-size:11.5px;padding:4px 10px;border-radius:12px;background:var(--bg3);color:var(--txt2);border:1px solid var(--line);cursor:pointer;transition:.15s;white-space:nowrap}";
    h += ".npcast:hover{background:var(--hov);color:var(--txt);border-color:var(--acc)}";
    h += ".npcast.on{background:var(--ok-bg);color:var(--ok-text);border-color:var(--ok-line);font-weight:600}";
    h += "#castBadge{display:none;align-items:center;color:var(--ok-text);border-color:var(--ok-line);background:var(--ok-bg);cursor:default}";
    // 设备选择浮层
    h += ".castpick{display:flex;flex-direction:column;gap:6px}";
    h += ".castpick-row{display:flex;flex-direction:column;align-items:flex-start;gap:2px;text-align:left;padding:10px 12px;border-radius:10px;border:1px solid var(--line);background:var(--bg3);cursor:pointer;transition:.14s;width:100%}";
    h += ".castpick-row:hover{border-color:var(--acc);background:var(--hov)}";
    h += ".castpick-row .cpn{font-size:13px;font-weight:600;color:var(--txt)}";
    h += ".castpick-row .cph{font-size:11px;color:var(--mut2)}";
    // 261024-04 #7：自动加载的一行状态（后台整理中 / 失败可点击重试）
    h += ".nprailhint{font-size:10.5px;line-height:1.5;color:var(--mut2);padding:3px 2px 0}";
    h += ".nprailhint .nprailerr{color:var(--warn);cursor:pointer}";
    h += ".nprailhint .nprailerr:hover{text-decoration:underline}";
    h += ".nprailhint .nprailbusy{color:var(--mut2)}";
    h += ".npchip .dot{width:5px;height:5px;border-radius:50%;background:currentColor;opacity:.4;flex:none;transition:.2s}";
    h += ".npchip.ok .dot{background:var(--ok);opacity:1}";
    h += ".npchip.busy .dot{animation:npdot 1.1s ease-in-out infinite}";
    h += ".npchip.err .dot{opacity:.9;background:var(--warn)}";
    h += "@keyframes npdot{0%,100%{opacity:.25}50%{opacity:1}}";
    h += "@media (prefers-reduced-motion:reduce){.npchip.busy .dot{animation:none}}";
    // 资料抽屉（默认隐藏，transform 滑入 / 滑出；不改变版面尺寸 ⟹ 歌词不会被挤压跳动）
    h += ".npdrawerbg{position:absolute;inset:0;z-index:5;background:rgba(0,0,0,.34);opacity:0;pointer-events:none;transition:opacity .2s}";
    h += ".npdrawerbg.on{opacity:1;pointer-events:auto}";
    h += ".npdrawer{position:absolute;top:0;right:0;bottom:0;z-index:6;width:min(460px,46vw);display:flex;flex-direction:column;background:var(--bg2);border-left:1px solid var(--line);box-shadow:-28px 0 70px rgba(0,0,0,.5);transform:translateX(102%);visibility:hidden;transition:transform .22s cubic-bezier(.4,0,.2,1),visibility .22s}";
    h += ".npdrawer.on{transform:none;visibility:visible}";
    h += ".npdhead{display:flex;align-items:center;gap:9px;padding:16px 16px 12px;border-bottom:1px solid var(--line);flex:none;min-width:0}";
    h += ".npdkicker{font-size:9.5px;letter-spacing:1.2px;font-weight:700;color:var(--acc-text);background:var(--acc-weak);border-radius:5px;padding:2px 6px;flex:none}";
    h += ".npdname{font-size:13.5px;font-weight:650;color:var(--txt);min-width:0;flex:1 1 auto;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npdclose{width:26px;height:26px;border-radius:50%;display:grid;place-items:center;color:var(--mut);flex:none;transition:.13s}";
    h += ".npdclose:hover{background:var(--hov2);color:var(--txt)}";
    h += ".nphero{display:grid;grid-template-columns:auto minmax(0,1fr);gap:26px;align-items:center;min-height:0}";
    h += ".npcover{position:relative;height:clamp(132px,24vh,236px);aspect-ratio:1/1;border-radius:14px;overflow:hidden;box-shadow:0 24px 70px rgba(0,0,0,.6);cursor:pointer;flex:none}";
    h += ".npcover.is-disabled{cursor:default}";
    h += ".npcover img{width:100%;height:100%;aspect-ratio:1/1;object-fit:cover;border-radius:14px;display:block;transition:filter .28s cubic-bezier(.4,0,.2,1),transform .28s cubic-bezier(.4,0,.2,1)}";
    h += ".npcover:not(.is-disabled):hover img,.npcover:not(.is-disabled):focus-within img{filter:blur(10px) brightness(.64);transform:scale(1.06)}";
    h += ".npcover-ov{position:absolute;inset:0;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:8px;padding:14px;background:rgba(10,12,18,.26);opacity:0;transform:translateY(4px);transition:opacity .24s cubic-bezier(.4,0,.2,1),transform .24s cubic-bezier(.4,0,.2,1);border-radius:14px}";
    h += ".npcover:not(.is-disabled):hover .npcover-ov,.npcover:not(.is-disabled):focus-within .npcover-ov{opacity:1;transform:translateY(0)}";
    h += ".npcover.is-disabled .npcover-ov{pointer-events:none}";
    h += ".npcover-btn{display:inline-flex;align-items:center;gap:6px;padding:8px 14px;border-radius:999px;font-size:12px;font-weight:600;color:#fff;background:rgba(20,24,34,.72);border:1px solid rgba(255,255,255,.26);box-shadow:0 8px 24px rgba(0,0,0,.35);backdrop-filter:blur(10px);cursor:pointer;transition:transform .16s ease,background .16s ease,border-color .16s ease}";
    h += ".npcover-btn:hover:not(:disabled){transform:scale(1.04);background:rgba(30,36,50,.88);border-color:rgba(255,255,255,.45)}";
    h += ".npcover-btn:disabled{opacity:.45;cursor:default}";
    h += ".npcover-sub{display:flex;gap:6px;flex-wrap:wrap;justify-content:center}";
    h += ".npcover-subbtn{padding:4px 9px;border-radius:999px;font-size:11px;color:rgba(255,255,255,.92);background:rgba(20,24,34,.62);border:1px solid rgba(255,255,255,.18);backdrop-filter:blur(8px);cursor:pointer;transition:background .15s ease,border-color .15s ease}";
    h += ".npcover-subbtn:hover:not(:disabled){background:rgba(34,40,56,.85);border-color:rgba(255,255,255,.38)}";
    h += "@media (prefers-reduced-motion:reduce){.npcover img,.npcover-ov,.npcover-btn{transition:none!important}}";
    h += "#trackinfobox{padding:14px 18px 24px;display:flex;flex-direction:column;gap:8px}";
    h += ".ti-head{display:flex;align-items:flex-start;justify-content:space-between;gap:10px;padding-bottom:12px;border-bottom:1px solid var(--line)}";
    h += ".ti-title{font-size:14px;font-weight:650;color:var(--txt);line-height:1.35;word-break:break-word}";
    h += ".ti-sub{font-size:11.5px;color:var(--mut2);margin-top:3px}";
    h += ".ti-actions{display:flex;align-items:center;gap:6px;flex:none}";
    h += ".ti-badge{display:inline-flex;align-items:center;gap:4px;font-size:11px;padding:3px 9px;border-radius:999px;background:var(--hov);color:var(--mut);border:1px solid var(--line);white-space:nowrap;cursor:pointer;transition:.14s;font-family:inherit;line-height:1.3}";
    h += ".ti-badge:hover{color:var(--txt);border-color:var(--acc);background:var(--hov2)}";
    h += ".ti-badge.ok{color:var(--ok-text);background:var(--ok-bg);border-color:var(--ok-line)}";
    h += ".ti-grid{display:flex;flex-direction:column}";
    h += ".ti-card{display:grid;grid-template-columns:68px minmax(0,1fr);gap:10px;align-items:baseline;padding:9px 2px;border-bottom:1px solid var(--line);background:transparent;border-top:0;border-left:0;border-right:0;border-radius:0;text-align:left}";
    h += ".ti-card:last-child{border-bottom:0}";
    h += ".ti-card.empty{opacity:.58}";
    h += ".ti-lb{font-size:11.5px;font-weight:600;letter-spacing:.3px;color:var(--mut2);white-space:nowrap;text-align:left}";
    h += ".ti-vl{font-size:12.5px;line-height:1.6;color:var(--txt);word-break:break-word;white-space:pre-wrap;text-align:left}";
    h += ".ti-card.empty .ti-vl{color:var(--mut2)}";
    h += ".ti-note{font-size:11.5px;line-height:1.5;color:var(--mut2);padding:4px 2px}";
    h += ".ti-cites{display:flex;gap:6px;flex-wrap:wrap;padding-top:8px}";
    h += ".media-picker{display:grid;gap:14px}.media-picker-head{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap}.media-picker-track{font-weight:600;min-width:0;overflow-wrap:anywhere}.media-picker-tabs{display:flex;gap:3px;padding:3px;border-radius:9px;border:1px solid var(--line);background:var(--field)}.media-picker-tabs button{padding:5px 14px;border-radius:6px;font-size:12px;color:var(--mut2)}.media-picker-tabs button[aria-pressed=true]{background:var(--card);color:var(--txt);box-shadow:0 1px 3px var(--shadow)}.media-picker button:focus-visible{outline:2px solid currentColor;outline-offset:2px}";
    h += ".media-picker-status{font-size:12px;color:var(--mut2);min-height:14px}.media-picker-status:empty{display:none}.media-picker-options{display:grid;gap:10px}.media-picker-options.cover{grid-template-columns:repeat(auto-fit,minmax(min(100%,135px),1fr))}.media-choice{display:grid;gap:7px;min-width:0;padding:10px;border:1px solid var(--line);border-radius:10px;background:var(--card);text-align:start}.media-choice[aria-current=true]{border-color:currentColor}.media-choice img{display:block;width:100%;aspect-ratio:1;object-fit:contain;border-radius:6px;background:var(--field)}.media-choice small{color:var(--mut2);overflow-wrap:anywhere}.media-choice-footer{display:flex;justify-content:space-between;gap:8px;align-items:center}.media-choice p{margin:0;white-space:pre-wrap;overflow-wrap:anywhere;font-size:13px;line-height:1.55}.media-picker-auto{justify-self:start}.media-picker .btn:disabled{opacity:.55;cursor:default}";
    h += ".npinfo{min-width:0}";
    h += ".npkind{font-size:10px;letter-spacing:1.6px;color:var(--mut2);font-weight:600;margin-bottom:8px}";
    h += ".nptitleline{display:flex;align-items:center;gap:10px;min-width:0}";
    h += ".nptit{font-size:clamp(19px,2.6vh,27px);font-weight:700;line-height:1.3;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npsub{font-size:13px;color:var(--mut);margin-top:8px;line-height:1.6;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npmline{display:flex;align-items:center;gap:6px;flex-wrap:wrap;margin-top:10px;min-height:22px}";
    h += ".npmline .source-badge{margin-inline-start:0}";
    // 时长行的 "/" 必须与下面播放键的中心严格对齐（用户 2026-10-22 UI3）。
    // 为什么「整行居中」不够：播放键两侧按钮数不同（左 2 右 2 但按钮宽度不同），
    // 更早的版本整行 flex 居中时播放键本身并不在容器正中 —— 那正是用户看到
    // 「/ 没有跟播放键对齐」的原因（第十二轮改成"居中"只解决了整行，没解决这一层）。
    // 现在的做法：时长行与播放键行【共用同一条 3 列网格 + 同一个宽度】，
    //   列 = 1fr | auto | 1fr。
    //   左右 1fr 由网格保证严格等宽 ⟹ 中间列的水平中心 == 容器水平中心；
    //   时长行的 "/" 放在中间列，播放键也放在中间列 ⟹ 两者中心必然重合。
    // 宽度必须两边一样（都取 --npctl-w），否则两个容器中心不同，对齐又跑了。
    // 整页控制组宽度：261024-01 起控制键与时间/音量同处一行 ⟹ 必须收窄（旧 70vw 在新布局里会溢出）
    h += ":root{--npctl-w:min(460px,40vw)}";
    h += ".npkeys{display:grid;grid-template-columns:1fr auto 1fr;align-items:center;gap:14px;width:var(--npctl-w)}";
    h += ".npkeys .grp{display:flex;align-items:center;gap:14px}";
    h += ".npkeys .grp.l{justify-content:flex-end}.npkeys .grp.r{justify-content:flex-start}";
    // 261024-01 #3b：时间不再是"当前 x:xx / 总时长 y:yy"两条对称列（那是上下堆叠时代的对齐补丁），
    // 现在是控制行左侧的一个紧凑整体，与控制键/音量同高。
    h += ".nptime{font-size:12px;color:var(--mut2);display:flex;align-items:center;gap:6px;font-variant-numeric:tabular-nums;white-space:nowrap}";
    h += ".nptime .tval{font-weight:600;color:var(--txt2);min-width:0}";
    h += ".nptime .tsep{opacity:.45}";
    h += ".npseek{width:100%;height:5px;border-radius:3px;background:rgba(255,255,255,.16);position:relative;cursor:pointer;transition:height .15s}";
    h += ".npseek:hover{height:7px}";
    h += ".npseek>i{position:absolute;left:0;top:0;bottom:0;border-radius:2px;background:var(--acc);width:0}";
    h += ".nptime .tlab{font-size:10px;color:var(--mut2);letter-spacing:.4px}";
    h += ".nptime .tval{min-width:42px;text-align:center;font-weight:600;color:var(--txt2)}";
    h += ".nptime .tsep{opacity:.45;margin:0 1px;text-align:center;min-width:10px}";
    // 整页音量（用户 UI2：单曲播放页缺音量调节；261024-01 #3b ①：并入控制行，不再单独占底部一行）
    h += ".npvol{display:flex;align-items:center;gap:8px;color:var(--mut);width:auto;min-width:150px}";
    h += ".npvol input[type=range]{width:104px;accent-color:var(--acc)}";
    h += ".npvol .vlab{font-size:11px;min-width:46px;text-align:right;font-variant-numeric:tabular-nums;color:var(--txt2)}";
    // 行3：歌词区（独立滚动，min-height:0 保证网格行真的能压缩 —— 这是 1024x640 下
    // 歌词压到进度条上的根因：旧实现 .nplyric 固定 58vh 且控件绝对定位，二者必然重叠）
    h += ".nplyric2{--nppad:0px;min-height:0;overflow:auto;text-align:center;scrollbar-width:none;padding:2px 0;-webkit-mask-image:linear-gradient(180deg,transparent 0,#000 26px,#000 calc(100% - 26px),transparent 100%);mask-image:linear-gradient(180deg,transparent 0,#000 26px,#000 calc(100% - 26px),transparent 100%)}";
    // 无歌词/纯音乐时把提示垂直居中，避免大片空白显得像没加载出来
    h += ".nplyric2.empty{display:flex;flex-direction:column;align-items:center;justify-content:center}";
    h += ".nplyric2::-webkit-scrollbar{display:none}";
    // 261024-02 #4：上下留半屏空白，让**第一行和最后一行也能滚到容器正中**
    //（否则首行贴顶、末行贴底，"active 行居中"在两端的数学目标不可达）
    // 261024-03 #3：上下留白改由 JS 按【真实行高】写进 --nppad（= (容器高 - 行高)/2）。
    // 旧实现写死 calc(50% - 22px)，22px 只是某个字号下的一半行高：893x587 档行高 27px 时
    // 少留 8.7px ⟹ 首行/末行永远差 8.7/9.4px 才到正中（实测数字见 tools/lyr_dpr.js 输出）。
    h += ".nplyric2::before,.nplyric2::after{content:'';display:block;height:var(--nppad,0px);pointer-events:none}";
    // 纯文本歌词（无时间轴）的显式提示：旧版只是"不滚动"，用户看起来像坏了
    h += ".ly-hint{position:sticky;top:0;z-index:2;font-size:10.5px;letter-spacing:.3px;color:var(--mut2);background:transparent;border-bottom:0;padding:3px 0;margin-bottom:4px;pointer-events:none}";
    // 2026-10-30（261029-03 #5 字号）：字号改由 #npLyric 上的 --ly-size 决定（右键菜单四档），
    //   没设过就退回原来的 clamp()，老用户观感零变化。
    h += ".npline{font-size:var(--ly-size,clamp(13px,1.9vh,17px));line-height:1.38;padding:9px 0;color:var(--mut);transition:.18s}";
    // 译文与原文同属一组，间距必须明显小于到下一句歌词的距离
    h += ".ly-tr{display:block;font-size:.86em;line-height:1.36;color:var(--mut2);opacity:.92;margin-top:4px;font-weight:400;letter-spacing:.01em;transform:none}";
    // 音译行：斜体，紧随原文/译文其下
    h += ".ly-ph{display:block;font-size:.76em;line-height:1.35;color:var(--mut2);font-style:italic;margin-top:3px;font-weight:400;transform:none}";
    // 单句歌词模式：仅展示当前高亮这一句（及其译文/音译）居中放大显示；纯文本无时间轴歌词仍可正常滚动浏览
    h += ".nplyric2.single:not(.plain){display:flex;flex-direction:column;align-items:center;justify-content:center;overflow:hidden;-webkit-mask-image:none;mask-image:none;padding:8px 16px}";
    h += ".nplyric2.single:not(.plain)::before,.nplyric2.single:not(.plain)::after{content:none;display:none}";
    h += ".nplyric2.single:not(.plain) .npline:not(.on){display:none}";
    h += ".nplyric2.single:not(.plain) .npline.on{font-size:calc(var(--ly-size,clamp(14px,2.1vh,19px)) * 1.28);line-height:1.45;padding:0;transform:none;max-width:min(820px,92%)}";
    h += ".nplyric2.single:not(.plain) .npline.on .ly-tr{font-size:.76em;margin-top:8px;line-height:1.45}";
    h += ".nplyric2.single:not(.plain) .npline.on .ly-ph{font-size:.68em;margin-top:4px;line-height:1.4}";
    // 单曲播放页右上角模式切换（进度条：波纹/横条；歌词：瀑布/单句）
    h += ".npmodes{position:absolute;z-index:81;right:98px;top:17px;display:flex;align-items:center;gap:8px;flex-wrap:wrap;justify-content:flex-end;max-width:calc(100% - 170px)}";
    h += "@keyframes rlNpModeMorph{0%{opacity:.52;transform:translateY(6px) scale(.988)}100%{opacity:1;transform:none}}";
    h += "@keyframes rlModeMorph{0%{opacity:.58;transform:translateY(8px) scale(.992)}100%{opacity:1;transform:none}}";
    h += "#npGrid.np-mode-anim{animation:rlNpModeMorph .28s cubic-bezier(.22,1,.36,1)}";
    h += "#rlListenHome.rl-mode-anim{animation:rlModeMorph .28s cubic-bezier(.22,1,.36,1)}";
    h += ".npseg{display:inline-flex;align-items:center;gap:2px;padding:2px;border-radius:9px;background:rgba(255,255,255,.08);border:1px solid rgba(255,255,255,.12);backdrop-filter:blur(8px)}";
    h += ".npsegbtn{border:0;background:transparent;color:var(--mut);font-size:11.5px;padding:4px 9px;border-radius:7px;cursor:pointer;line-height:1.25;transition:.14s;white-space:nowrap}";
    h += ".npsegbtn:hover{color:var(--txt)}";
    h += ".npsegbtn[aria-pressed=true]{background:var(--acc-weak);color:var(--acc-text);font-weight:600}";
    h += ".npsegbtn:focus-visible{outline:2px solid var(--acc);outline-offset:1px}";
    h += "html[data-theme=light] .npseg,html[data-theme=blue] .npseg{background:rgba(15,23,42,.06);border-color:rgba(15,23,42,.12)}";
    // 假名注音：行内小字，放在汉字之前（行内注音而不是 ruby，避免逐字对齐把行高撑乱）
    h += ".ly-furi{font-size:.62em;color:var(--mut2);margin-right:6px;letter-spacing:.02em;font-weight:400}";
    h += ".npline ruby{ruby-position:over;ruby-align:center}.npline ruby rt{font-size:.55em;color:var(--mut2);font-weight:400;line-height:1.15;letter-spacing:.02em}";
    // 右键菜单的分组标题与分隔线（歌词菜单用；之前只有 ctxitem）
    h += ".ctxhead{padding:5px 11px 3px;font-size:11px;color:var(--mut2);letter-spacing:.03em}";
    h += ".ctxsep{height:1px;background:var(--line);margin:5px 4px}";
    h += ".ctxitem.on{color:var(--acc)}";
    h += ".ctxmk{display:inline-block;width:14px;opacity:.85}";
    h += ".ctxnote{padding:4px 11px 6px;font-size:10.5px;color:var(--mut2);letter-spacing:.02em}";
    h += ".npline.on{color:var(--txt);font-weight:650;transform:scale(1.03)}";
// 2026-11-02：只在中文界面出现的内容（如 QQ 群）。语言标记挂在 body 上，切语言即时生效。
h += "body[data-i18n-lang]:not([data-i18n-lang=zh]) .zh-only{display:none!important}";
    // 行3：控制区（261024-01 #3b ①：音量不再是底部独立一行）——
    //   进度条一行；下面**同一行**放「时间（左）/ 控制键（中）/ 音量（右）」，
    //   三列都居中于同一条竖轴，整页底部只剩这一块控制区。
    h += ".npctl2{min-height:0;display:grid;grid-template-rows:auto auto;gap:12px;justify-items:center}";
    h += ".npctlrow{display:grid;grid-template-columns:minmax(0,1fr) auto minmax(0,1fr);align-items:center;gap:16px;width:100%}";
    h += ".npctlrow .nptime{justify-self:start}";
    h += ".npctlrow .npkeys{justify-self:center}";
    h += ".npctlrow .npvol{justify-self:end}";
    h += ".npdstat{font-size:10.5px;color:var(--mut2);white-space:nowrap;flex:none}";
    h += ".npdbody{flex:1;min-height:0;overflow:auto;padding:14px 16px 22px;font-size:12.5px;line-height:1.7;color:var(--txt2);scrollbar-width:thin}";
    h += ".npdbody::-webkit-scrollbar{width:6px}";
    h += ".npdbody::-webkit-scrollbar-thumb{background:var(--line);border-radius:3px}";
    h += ".npdsec{margin-bottom:8px}";
    h += ".npdsec h4{font-size:12px;color:var(--txt);margin:0 0 4px;font-weight:650}";
    h += ".npdbody p{margin:0 0 5px}";
    h += ".npdstream-wrap{display:flex;flex-direction:column;min-height:100%}";
    h += ".npdstream-stat{font-size:12px;color:var(--txt2);font-variant-numeric:tabular-nums;font-weight:600;margin-bottom:8px}";
    h += ".npdstream-text{flex:1;min-height:0;overflow:auto;white-space:pre-wrap;word-break:break-word;font-size:12.5px;line-height:1.7;color:var(--txt2);padding-bottom:12px;scrollbar-width:thin}";
    h += ".npdstream-text::-webkit-scrollbar{width:6px}";
    h += ".npdstream-text::-webkit-scrollbar-thumb{background:var(--line);border-radius:3px}";
    // 标签值网格（261024-01 #4）：label 小字灰、value 主色；长文本（简介/曲目列表/制作人员…）独占整行。
    // 三处复用：单曲页抽屉 / 专辑页简介 / 艺术家页资料 —— 一致性靠同一份样式。
    h += ".efields{display:grid;grid-template-columns:repeat(auto-fill,minmax(178px,1fr));gap:13px 22px}";
    h += ".efrow{min-width:0}";
    h += ".efrow.wide{grid-column:1/-1}";
    h += ".efrow .lb{font-size:10px;letter-spacing:.8px;color:var(--mut2);font-weight:600;margin-bottom:3px}";
    h += ".efrow .vl{font-size:12.5px;line-height:1.72;color:var(--txt);word-break:break-word}";
    h += ".efrow.wide .vl{color:var(--txt2);white-space:pre-wrap}";
    h += ".efrow .vl a{color:var(--acc-text)}";
    // 261024-02 #3：本地曲目列表（序号 / 曲名 / 时长 三列，等宽数字保证时长右对齐）
    h += ".ef-tracklist{display:flex;flex-direction:column;gap:1px;margin-top:2px}";
    h += ".eft-row{display:grid;grid-template-columns:26px minmax(0,1fr) auto;gap:10px;align-items:baseline;padding:3px 0;border-bottom:1px solid rgba(255,255,255,.05)}";
    h += ".eft-row:last-child{border-bottom:0}";
    h += ".eft-n{font-family:ui-monospace,Consolas,monospace;font-size:11px;color:var(--mut2);text-align:right}";
    h += ".eft-t{color:var(--txt);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".eft-d{font-family:ui-monospace,Consolas,monospace;font-size:11.5px;color:var(--mut);font-variant-numeric:tabular-nums}";
    h += ".trlist-head{display:flex;align-items:baseline;gap:8px;padding:2px 4px 8px;border-bottom:1px solid var(--line);margin-bottom:4px}";
    h += ".trlist-head .lb{font-size:11px;letter-spacing:1px;color:var(--mut2);font-weight:700}";
    h += ".trlist-head .sp{flex:1}";
    h += ".trlist-head .sum{font-size:11.5px;color:var(--mut);font-variant-numeric:tabular-nums}";
    // 261024-02 #2：资料里可点的外链（点击交给宿主用系统浏览器打开）
    h += ".eflink{color:var(--acc-text);text-decoration:none;border-bottom:1px dashed currentColor;cursor:pointer;word-break:break-all}";
    h += ".eflink:hover{color:var(--acc)}";
    h += "html[data-theme=light] .eft-row,html[data-theme=blue] .eft-row{border-bottom-color:var(--line)}";
    h += ".npdskel i{display:block;height:9px;border-radius:5px;margin-bottom:8px;background:linear-gradient(90deg,var(--hov),var(--hov2) 45%,var(--hov));background-size:220% 100%;animation:npskel 1.4s ease-in-out infinite}";
    h += "@keyframes npskel{0%{background-position:0 0}100%{background-position:-220% 0}}";
    h += "@media (prefers-reduced-motion:reduce){.npdskel i{animation:none}}";
    h += ".npdhint{font-size:11px;color:var(--mut2);line-height:1.6}";
    h += ".npdwork{display:flex;align-items:center;gap:10px;padding:5px 0;border-bottom:1px solid rgba(255,255,255,.07);font-size:11.5px;color:var(--txt2)}";
    h += ".npdwork .wy{font-family:ui-monospace,Consolas,monospace;color:var(--mut);width:38px;flex:none}";
    h += ".npdwork .wt{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npdwork .wp{color:var(--mut2);flex:none;max-width:34%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".npclose{position:absolute;top:16px;left:16px;width:36px;height:36px;border-radius:50%;background:rgba(255,255,255,.12);display:flex;align-items:center;justify-content:center;color:var(--txt);z-index:4}";
    h += ".npclose:hover{background:rgba(255,255,255,.16)}";
    // 窄/矮窗口（用户 261023-04 #6 的 1024x640）：压缩行高与留白，但行间距不小于 12px
    h += "@media (max-height:720px){#npPage:not(.np-listen) .npgrid{padding:36px 24px 10px;gap:12px}#npPage:not(.np-listen) .nphero{gap:16px}#npPage:not(.np-listen) .npcover{height:clamp(108px,22vh,164px)}.npkind{margin-bottom:5px}.nptit{font-size:19px}.npsub{font-size:11.5px;margin-top:5px}.npmline{margin-top:6px;min-height:20px}.npctl2{gap:8px}.npdbody{font-size:12px;line-height:1.6}}";
    h += "@media (max-width:1120px){#npPage:not(.np-listen) .npgrid{padding:38px 24px 12px}#npPage:not(.np-listen) .nphero{gap:16px}#npPage:not(.np-listen) .npcover{height:clamp(108px,20vh,180px)}}";
    // 模式二（聆听模式）：左大封面 + 右歌词 + 底部条纹进度条
    h += "#npPage.np-listen .npbg{filter:blur(72px) saturate(1.22) brightness(.44)}";
    h += "#npPage.np-listen .npgrid{grid-template-columns:minmax(220px,43%) minmax(0,1fr);grid-template-rows:auto minmax(0,1fr) auto;column-gap:clamp(24px,4vw,64px);row-gap:14px;max-width:1320px;padding:76px 46px 18px}";
    h += "#npPage.np-listen .nphero{display:contents}";
    h += "#npPage.np-listen .npcover{grid-column:1;grid-row:1 / 3;align-self:center;justify-self:center;width:min(100%,clamp(220px,min(36vw,52vh),430px));height:auto;aspect-ratio:1/1;border-radius:14px;box-shadow:0 28px 80px rgba(0,0,0,.55);transition:transform .28s cubic-bezier(.22,1,.36,1),opacity .24s ease}";
    h += "#npPage.np-listen .npinfo{grid-column:2;grid-row:1;align-self:end;text-align:center;padding-top:10px;transition:transform .28s cubic-bezier(.22,1,.36,1),opacity .24s ease}";
    h += "#npPage.np-listen .npkind{display:none}";
    h += "#npPage.np-listen .nptitleline{justify-content:center}";
    h += "#npPage.np-listen .nptit{font-size:clamp(21px,2.7vh,28px);white-space:normal;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical}";
    h += "#npPage.np-listen .npsub{margin-top:6px;font-size:13px;color:var(--txt2);opacity:.84}";
    h += "#npPage.np-listen .npmline{justify-content:center;margin-top:8px}";
    h += "#npPage.np-listen .npbody{grid-column:2;grid-row:2;min-height:0}";
    h += "#npPage.np-listen .npgrid.nolyric #npLyric{display:flex}";
    h += "#npPage.np-listen .npctl2{grid-column:1 / -1;grid-row:3}";
    h += "@media (max-width:920px){#npPage.np-listen .npgrid{grid-template-columns:minmax(180px,38%) minmax(0,1fr);column-gap:22px;padding:66px 24px 14px}#npPage.np-listen .npcover{width:min(100%,clamp(170px,32vw,300px))}}";
    // 浅色/浅蓝主题：整页跟随主题，Windows 原生标题栏（已按同一主题上色）才不会
    // 出现"上面一条浅色、下面一整块深色"的割裂感。
    h += "html[data-theme=light] .npbg,html[data-theme=blue] .npbg{filter:blur(64px) saturate(1.05) brightness(1.12)}";
    h += "html[data-theme=light] .npveil{background:linear-gradient(180deg,rgba(244,246,249,.62),rgba(244,246,249,.95))}";
    h += "html[data-theme=blue] .npveil{background:linear-gradient(180deg,rgba(233,242,255,.64),rgba(233,242,255,.96))}";
    h += "html[data-theme=light] .npclose,html[data-theme=blue] .npclose{background:rgba(15,23,42,.08);color:var(--txt)}";
    h += "html[data-theme=light] .npclose:hover,html[data-theme=blue] .npclose:hover{background:rgba(15,23,42,.15)}";
    h += "html[data-theme=light] .npseek,html[data-theme=blue] .npseek{background:rgba(15,23,42,.16)}";
    h += "html[data-theme=light] .npcover img,html[data-theme=blue] .npcover img{box-shadow:0 24px 70px rgba(15,23,42,.22)}";
    h += "html[data-theme=light] .nprailcard,html[data-theme=blue] .nprailcard{background:rgba(15,23,42,.04);border-color:rgba(15,23,42,.10)}";
    h += "html[data-theme=light] .npdwork,html[data-theme=blue] .npdwork{border-bottom-color:var(--line)}";
    // 2.0 单曲页 UI: 控制排按钮、AI 展开动效与响应式
    h += ".npctl-ibtn{width:32px;height:32px;border-radius:9px;display:inline-grid;place-items:center;color:var(--mut);background:transparent;border:0;cursor:pointer;transition:.13s;flex:none;padding:0}";
    h += ".npctl-ibtn:hover{background:var(--hov2);color:var(--txt)}";
    h += ".npctl-ibtn.on{color:var(--ok-text);background:var(--ok-bg);border:1px solid var(--ok-line)}";
    h += ".npinfo #npAddQ{display:none!important}";
    h += ".npvol{display:flex;align-items:center;gap:6px;color:var(--mut);width:auto;min-width:0}";
    h += ".npvol input[type=range]{width:clamp(60px,7vw,96px);accent-color:var(--acc)}";
    h += ".npvol .vlab{font-size:11px;min-width:44px;text-align:right;font-variant-numeric:tabular-nums;color:var(--txt2)}";
    h += "@media (max-width:980px){.npvol input[type=range]{width:52px}.npctlrow{gap:8px}}";
    h += ".npai-arr{display:inline-flex;align-items:center;justify-content:center;transition:transform .18s ease;opacity:.75}";
    h += ".npchip:hover .npai-arr{opacity:1}";
    h += "#npAiEntry.on .npai-arr{transform:rotate(180deg);opacity:1}";
    h += "#npAiSum{transition:opacity .18s ease,max-height .18s ease}";
    h += "@media (prefers-reduced-motion:reduce){.npai-arr,.npdrawer,.npdrawerbg,#npAiSum,#right,#npPage,.ctxmenu,.rlVolPop,#modal .mcard,#npGrid,#rlListenHome,.npcover,.npinfo{transition:none!important;animation:none!important}}";
    h += ".k{width:32px;height:32px;border-radius:9px;display:grid;place-items:center;color:var(--mut);transition:.13s}";
    h += ".k:hover{background:var(--hov2);color:var(--txt)}";
    h += ".k.big{width:40px;height:40px;border-radius:50%;background:linear-gradient(180deg,var(--acc),var(--acc2));color:#fff;box-shadow:0 3px 16px var(--acc-weak)}";
    h += ".k.big:hover{filter:brightness(1.1)}";
    h += ".prog{width:100%;display:flex;align-items:center;gap:9px;font-size:10.5px;color:var(--mut2);font-variant-numeric:tabular-nums;max-width:560px}";
    h += ".track{flex:1;height:5px;border-radius:3px;background:var(--track);overflow:hidden;cursor:pointer;position:relative}";
    h += ".track i{display:block;height:100%;border-radius:3px;background:linear-gradient(90deg,var(--acc),var(--acc2));transition:width .18s linear;width:0}";
    h += ".vol{display:flex;align-items:center;gap:8px;justify-content:flex-end;justify-self:end;min-width:0}.vol input[type=range]{width:88px;accent-color:var(--acc)}";
    h += ".badge{font-size:9.5px;padding:2px 7px;border-radius:5px;background:var(--acc-weak);color:var(--acc-text);border:1px solid var(--acc-weak);font-weight:600;letter-spacing:.3px;white-space:nowrap}";
    h += ".badge.g{background:var(--ok-bg);color:var(--ok-text);border-color:var(--ok-line)}";
    h += ".chip{display:inline-flex;align-items:center;gap:5px;font-size:11px;padding:3px 9px;border-radius:12px;background:var(--bg3);color:var(--txt2);border:1px solid var(--line);cursor:pointer;transition:.15s;user-select:none}";
    h += ".chip:hover{background:var(--hov);color:var(--txt);border-color:var(--acc)}";
    h += ".toast{position:fixed;left:50%;transform:translateX(-50%);bottom:104px;z-index:9500;background:var(--toast);border:1px solid var(--line);border-radius:9px;padding:9px 17px;font-size:12px;opacity:0;transition:.25s;pointer-events:none;box-shadow:0 8px 26px var(--shadow)}";
    h += ".toast.on{opacity:1;bottom:114px}";
    h += ".scanbar{height:3px;background:var(--acc-weak);border-radius:2px;overflow:hidden;margin:8px 18px 0}";
    h += ".scanbar i{display:block;height:100%;background:linear-gradient(90deg,var(--acc),var(--acc2));width:0;transition:width .3s}";
    // 右栏标签页
    h += ".rtab{padding:4px 10px;border-radius:7px;font-size:11.5px;color:var(--mut);transition:.13s}";
    h += ".rtab:hover{background:var(--hov);color:var(--txt)}";
    h += ".rtab.on{background:var(--acc-weak);color:var(--acc-text);font-weight:600}";
    // 歌词
    h += "#lyricbox{--lyrpad:0px;height:100%;overflow:auto;padding:18px 20px;text-align:center;position:relative}";
    // 同上：留白按真实行高算（旧 calc(50% - 18px) 在行高 34px 时也差 1px，行高变化后误差更大）
    h += "#lyricbox::before,#lyricbox::after{content:'';display:block;height:var(--lyrpad,0px)}";
    h += ".ly{font-size:13.5px;line-height:2.1;color:var(--mut2);transition:.2s;cursor:pointer;border-radius:6px;padding:1px 6px}";
    h += ".ly:hover{background:var(--hov);color:var(--mut)}";
    h += ".ly.on{color:var(--txt);font-weight:600;font-size:15px}";
    h += ".ly.none{color:var(--mut2);font-size:12px;line-height:1.9}";
    // 播放列表
    h += ".plrow{display:flex;align-items:center;gap:8px;padding:8px 14px;cursor:pointer;font-size:12.5px;border-bottom:1px solid var(--line)}";
    h += ".plrow:hover{background:var(--hov)}";
    h += ".plrow .nm{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
    h += ".plrow .n{font-size:11px;color:var(--mut2)}";
    h += ".plrow button{color:var(--mut2);font-size:14px;padding:0 5px}";
    h += ".plrow button:hover{color:var(--danger)}";
    // 弹层
    h += "#modal{position:fixed;inset:0;z-index:40;background:rgba(0,0,0,.45);backdrop-filter:blur(3px);display:none;place-items:center;padding:12px;box-sizing:border-box;overflow:auto}";
    h += "#modal.on{display:grid}";
    h += "#modal.on:has(.media-picker){z-index:80}";
    h += ".mcard{width:min(600px,92vw);max-height:calc(100vh - 56px);display:flex;flex-direction:column;overflow:hidden;background:var(--bg2);border:1px solid var(--line);border-radius:14px;box-shadow:0 24px 70px var(--shadow)}";
    h += "#modal.on .mcard{animation:rlModalIn .2s cubic-bezier(.16,1,.3,1)}";
    h += ".mhead{display:flex;align-items:center;gap:9px;padding:14px 18px;border-bottom:1px solid var(--line);font-weight:650;flex:none}";
    h += ".mbody{padding:16px 18px 22px;flex:1;min-height:0;overflow:auto}";
    h += ".chain{display:flex;flex-direction:column;gap:0}";
    h += ".cnode{display:flex;gap:12px;align-items:flex-start;padding:9px 0}";
    h += ".cnode .dot{width:9px;height:9px;border-radius:50%;background:var(--mut2);margin-top:6px;flex:none;box-shadow:none}";
    h += ".cnode.pass .dot{background:var(--ok);box-shadow:0 0 10px var(--ok-line)}";
    h += ".cnode.gpu .dot{background:#fbbf24;box-shadow:0 0 10px #fbbf2455}";
    h += ".cnode.break .dot{background:#ef4444;box-shadow:0 0 10px #ef444455}";
    h += ".cnode.lossy .dot{background:#38bdf8;box-shadow:0 0 10px #38bdf855}";
    h += ".cnode.neutral .dot{background:var(--mut2);box-shadow:none}";
    h += ".chainlegend{display:flex;flex-wrap:wrap;gap:12px;font-size:11px;color:var(--mut2);margin:0 0 10px}";
    h += ".chainlegend i{display:inline-block;width:8px;height:8px;border-radius:50%;margin-right:4px}";
    h += ".chainTag{display:inline-block;margin-left:6px;padding:1px 5px;border-radius:4px;font-size:9px;letter-spacing:.4px;vertical-align:1px}";
    h += ".chainTag.break{background:#ef444422;color:#f87171}";
    h += ".chainTag.gpu{background:#fbbf2422;color:#fbbf24}";
    h += ".chainTag.lossy{background:#38bdf822;color:#38bdf8}";
    h += ".cnode .k{font-size:10px;letter-spacing:1.1px;color:var(--mut2);font-weight:600;white-space:nowrap}";
    h += ".cnode > div:last-child{min-width:0}";
    h += ".cnode .v{font-size:12.5px;color:var(--txt);margin-top:1px}";
    h += ".cline{width:1px;height:14px;background:var(--line);margin-left:4px}";
    // 设置页
    h += "#setpage{display:none;padding:20px 24px 104px}";   // 底部留出 sticky 保存栏的高度 + 呼吸位（UI 评审：窄窗底栏压字）
    h += "#setpage.on{display:block}";
    h += ".sgroup{margin-bottom:22px;border:1px solid var(--line);border-radius:12px;background:var(--bg2);overflow:visible}";
    h += ".sghead{display:flex;align-items:center;gap:9px;padding:11px 16px;border-bottom:1px solid var(--line);font-weight:650;font-size:12.5px;background:var(--bg3);border-radius:11px 11px 0 0}";
    h += ".sghead .hint{font-weight:400;font-size:11px;color:var(--mut2)}";
    h += ".sgbody{padding:14px 16px;display:grid;grid-template-columns:repeat(auto-fill,minmax(260px,1fr));gap:14px 20px}";
    h += ".sfld{min-width:0}";
    h += ".sfld label{display:block;font-size:11px;color:var(--mut);margin-bottom:5px;font-weight:500}";
    h += ".sfld .hint{font-size:10.5px;color:var(--mut2);margin-top:4px;line-height:1.5}";
    // ===== 20 段 PEQ（261024-03 #5：文字对齐 + HIFI 交互） =====
    // 为什么弃 table：th/td 的列宽由内容撑开，表头与输入框天生不同宽（用户看到的"文字没对齐"）。
    // 现在表头与每一行共用同一个【内容无关】的列模板（px + fr，没有 auto）⟹ 列位置逐像素一致。
    // 表格与曲线同宽（720px）：列宽不至于被拉成"一大片空白输入框"，也不会跟上面的曲线错位
    // 261026-09 #3（用户：「PEQ 里面的波形和下面的表格，需要根据软件宽度自动匹配宽度」）：
    // 以前两处都写死 max-width:720px ⟹ 1600px 宽的窗口右边留一大片空白，900px 时又刚好顶满。
    // 现在**取消像素上限**，改成 100% 跟随容器；列宽用 fr 分配，窄窗时表格容器横向滚动
    //（.peqrows 的 min-width 由子行撑开，不会撑破外层 grid）。
    h += ".peqwrap{--peqcols:36px minmax(0,1.3fr) minmax(0,1fr) minmax(0,.9fr) 96px 40px;width:100%;max-width:none}";
    h += ".peqhd,.peqr{display:grid;grid-template-columns:var(--peqcols);gap:0 8px;align-items:center}";
    // 表头必须跟数据行【同一个滚动容器、同一个内容宽度】：否则滚动条宽度 + 表头自带边框
    // 会让两边的可用宽度差 8~10px，fr 列随之变宽，逐列中心偏差线性放大到 9px（实测 1.7/4.9/7.7/9.0）。
    h += ".peqhd{position:sticky;top:0;z-index:3;background:var(--field);border-bottom:1px solid var(--line);padding:7px 8px;font-size:11px;font-weight:600;color:var(--mut2);letter-spacing:.2px}";
    h += ".peqhd>span{padding:0 6px;white-space:nowrap}";
    h += ".peqhd>.num,.peqc.num{text-align:right}";
    h += ".peqhd>.c,.peqc.c{text-align:center}";
    h += ".peqrows{max-height:340px;overflow:auto;border:1px solid var(--line);border-radius:8px}";
    // #3：窄窗（容器 < 520px）时表格不压缩到看不清 —— 行保持最小宽度，容器横向滚动。
    // 只给 peqhd/peqr 设 min-width，溢出发生在 .peqrows 内部，外层 grid 不会被撑破。
    h += ".peqhd,.peqr{min-width:480px}";
    h += ".peqr{padding:3px 8px;border-bottom:1px solid rgba(255,255,255,.05)}";
    h += ".peqr:last-child{border-bottom:0}";
    h += ".peqr:hover{background:var(--hov)}";
    h += ".peqr.sel{background:var(--acc-weak);box-shadow:inset 2px 0 0 var(--acc)}";
    h += ".peqr:focus{outline:0;background:var(--hov)}";
    h += ".peqn{font-family:ui-monospace,Consolas,monospace;font-size:11px;color:var(--mut2);font-variant-numeric:tabular-nums;text-align:right;padding:0 6px}";
    h += ".peqr.sel .peqn{color:var(--acc-text);font-weight:700}";
    h += ".peqc{padding:0 6px;min-width:0}";
    // 覆盖 .sfld input 的 31px 高 / 7px 内边距（特异性 0,3,1 > 0,2,1）
    h += ".peqwrap .peqc input[type=text],.peqwrap .peqc input[type=number],.peqwrap .peqc select{width:100%;height:24px;min-height:24px;box-sizing:border-box;padding:0 6px;border-radius:5px;border:1px solid var(--line);background:var(--field);color:var(--txt);font-size:11.5px;font-family:inherit;line-height:22px;font-variant-numeric:tabular-nums}";
    h += ".peqwrap .peqc input[type=text],.peqwrap .peqc input[type=number]{text-align:right}";
    h += ".peqwrap .peqc input:focus,.peqwrap .peqc select:focus{outline:0;border-color:var(--acc);box-shadow:0 0 0 2px var(--acc-weak)}";
    h += ".peqwrap .peqc input[type=checkbox]{width:14px;height:14px;min-height:0;margin:0;accent-color:var(--acc)}";
    // #3：波形容器同样取消 720px 上限；里面的 svg 用 width:100% + viewBox 由 JS 按实际
    // clientWidth 重算（见 ui_script.h 的 peqDrawCurve / peqObserveWidth），所以横轴刻度
    // 不会随窗口拉伸变形（不是靠 CSS 缩放糊上去的）。
    h += ".peqcv{position:relative;width:100%;max-width:none;background:var(--field);border:1px solid var(--line);border-radius:8px;padding:6px 10px 2px;user-select:none;box-sizing:border-box}";
    h += ".peqcv svg.peqsvg{display:block;width:100%;height:auto;touch-action:none}";
    h += ".peqnode{fill:var(--acc);stroke:var(--bg);stroke-width:1.4;cursor:ns-resize}";
    h += ".peqnode:hover,.peqnode.on{fill:var(--acc2);stroke-width:2}";
    h += ".peqnode.off{fill:var(--deco);opacity:.5}";
    h += ".peqhit{fill:transparent;cursor:ns-resize}";
    h += ".peqtip{position:absolute;z-index:6;pointer-events:none;background:var(--toast);border:1px solid var(--line);border-radius:7px;padding:4px 8px;font-size:11px;color:var(--txt);box-shadow:0 6px 18px var(--shadow);white-space:nowrap;opacity:0;transition:opacity .1s}";
    h += ".peqtip.on{opacity:1}";
    h += ".peqlegend{display:flex;gap:14px;flex-wrap:wrap;font-size:10.5px;color:var(--mut2);padding:5px 2px 0}";
    h += ".peqlegend b{color:var(--txt2);font-weight:600}";
    // 261024-04 #3：PEQ 旁路的语义必须一眼看懂 —— 组标题下常驻一行「PEQ 当前：生效 / 已旁路」。
    // 生效用正文色（不是绿色：绿色在本项目里已经专指 bit-perfect / GPU），旁路用弱化色。
    h += ".peqstat{display:flex;align-items:center;gap:8px;font-size:12px;color:var(--txt)}";
    h += ".peqstat .tag{font-size:10.5px;font-weight:700;letter-spacing:.3px;padding:2px 8px;border-radius:9px;border:1px solid var(--line);background:var(--hov);color:var(--txt2);flex:none}";
    h += ".peqstat.bypass{color:var(--mut)}";
    h += ".peqstat.bypass .tag{color:var(--mut2);border-style:dashed}";
    h += ".peqstat .sub{font-size:11px;color:var(--mut2)}";
    // ===== 房间校正（测量向导）2026-10-26 261026-01 #2 =====
    // 后端还没有 HTTP 端点（算法 room_correction.h / 编排 room_measurement.h，无人暴露），
    // 所以这张卡是「入口 + 说明 + 向导预览」：按钮上必须带「预览」角标，向导第一步必须写明。
    h += ".rcbadge{font-size:10px;font-weight:700;letter-spacing:.4px;padding:1px 7px;border-radius:8px;border:1px solid var(--warn);color:var(--warn);margin-left:7px;vertical-align:1px}";
    h += ".rcnote{font-size:11.5px;color:var(--mut2);line-height:1.7}";
    h += ".rcsub{font-size:10.5px;color:var(--mut2);line-height:1.55;margin-top:4px;word-break:break-word}";
    h += ".rcnote code{font-family:ui-monospace,Consolas,monospace;font-size:11px;background:var(--field);border:1px solid var(--line);border-radius:4px;padding:1px 5px;color:var(--txt2)}";
    h += "#roomWiz{position:fixed;inset:0;z-index:120;display:none;align-items:center;justify-content:center;background:rgba(0,0,0,.55);padding:24px}";
    h += "#roomWiz.on{display:flex}";
    // 2026-10-26（用户实机反馈）：--card 这个变量整个项目里**没有定义**，background:var(--card) 等于空，
    // 卡片就是透明的，底下 EQ 表格的字直接透上来，很难看清。改用有定义的不透明底色 --bg3。
    h += ".rw-card{width:min(620px,94vw);max-height:86vh;overflow:auto;background:var(--bg3);border:1px solid var(--line);border-radius:14px;box-shadow:0 24px 64px rgba(0,0,0,.72);padding:20px 22px}";
    h += ".rw-head{display:flex;align-items:center;gap:9px;font-size:14px;font-weight:650;color:var(--txt)}";
    h += ".rw-head .sp{flex:1}";
    h += ".rw-x{background:none;border:0;color:var(--mut2);font-size:18px;line-height:1;padding:4px;cursor:pointer;border-radius:6px}";
    h += ".rw-x:hover{color:var(--txt);background:var(--hov)}";
    h += ".rw-dots{display:flex;gap:5px;margin:12px 0 14px}";
    h += ".rw-dot{flex:1;height:3px;border-radius:2px;background:var(--track)}";
    h += ".rw-dot.on{background:var(--acc)}";
    h += ".rw-step{font-size:10.5px;color:var(--mut2);letter-spacing:.4px}";
    h += ".rw-title{font-size:14px;font-weight:650;color:var(--txt);margin:3px 0 9px}";
    h += ".rw-body{font-size:12.5px;color:var(--txt2);line-height:1.8;min-height:104px}";
    h += ".rw-body b{color:var(--txt)}";
    h += ".rw-body code{font-family:ui-monospace,Consolas,monospace;font-size:11.5px;background:var(--field);border:1px solid var(--line);border-radius:4px;padding:1px 5px;color:var(--txt2)}";
    h += ".rw-body .warnline{display:block;margin-top:10px;padding:8px 11px;border-left:3px solid var(--warn);background:var(--hov);border-radius:0 8px 8px 0;color:var(--txt2)}";
    h += ".rw-body select{height:30px;padding:0 9px;border-radius:7px;border:1px solid var(--line);background:var(--field);color:var(--txt);font-size:12px;font-family:inherit}";
    h += ".rw-foot{display:flex;align-items:center;gap:8px;margin-top:16px;padding-top:13px;border-top:1px solid var(--line)}";
    h += ".rw-foot .sp{flex:1}";
    h += ".rw-foot .btn[disabled]{opacity:.4;cursor:not-allowed}";

    // 2026-10-24（用户 261024-01 #5）：「密码框跟其他框样式不一样」的根因 ——
    // 旧选择器只列了 text/number，password 完全没命中任何一条规则 ⟹ 落到浏览器默认样式
    // （无内边距、方角、原生边框、宽度不铺满）。这里把所有文本类 input 一起列全，逐项对齐。
    h += ".sfld select,.sfld input[type=text],.sfld input[type=number],.sfld input[type=password],.sfld input[type=url],.sfld input[type=search]{width:100%;padding:7px 10px;border-radius:8px;border:1px solid var(--line);background:var(--field);font-size:12px;font-family:inherit;line-height:1.45;color:var(--txt);transition:.15s;min-height:31px}";
    h += ".sfld select:focus,.sfld input:focus{outline:0;border-color:var(--acc);box-shadow:0 0 0 3px var(--acc-weak)}";
    h += ".sfld input::placeholder{color:var(--mut2);opacity:1}";
    // 2026-10-24（用户 261024-01 #7）：长说明不再铺在页面上 —— 收进 (?) 图标，hover/focus 才显示。
    h += ".tip{display:inline-flex;align-items:center;justify-content:center;width:15px;height:15px;margin-left:5px;border-radius:50%;border:1px solid var(--line2,var(--line));color:var(--mut2);font-size:9.5px;font-weight:700;line-height:1;cursor:help;vertical-align:1px;position:relative;user-select:none;flex:none}";
    h += ".tip:hover,.tip:focus{border-color:var(--acc);color:var(--acc);outline:0}";
    // 2026-10-27（用户 261027-03 #6「所有 ? 的帮助文档都被左侧栏挡住文字」）：
    // 旧实现是**伪元素** .tip::after（content:attr(data-tip) + position:absolute + left:50%/bottom:100%），
    // 它长在 .tip 里面，而设置页整块在 .main{overflow:auto} 里滚动 ⟹ 浮层一旦伸出主区左边界
    // 就被 overflow **裁掉**（主区左边界 x=212 正是左栏右边界）⟹ 用户看到的就是"被左侧栏挡住"。
    // 实测（build-tip，uicheck.js 的 tips 模式，69 个 ? 逐个 hover）：**17 个**浮层压在左栏上，
    // 重叠 30~2445.7px²（最狠的「输出 · 模式」「输出 · 后端」各被吃掉 69.5px 宽），
    // 同一批 17 个还被 .main 裁掉 1.71~69.5px —— 两者是同一件事的两面（裁剪线就在 x=212）。
    // z-index 不是原因（40 本来就能压住左栏，左栏没有层叠上下文）——
    // overflow 容器的子树再怎么抬 z-index 也出不了裁剪框。
    // 新实现：body 下的固定定位单例 #tipLayer，位置由 ui_script 的 tipPlace() 算，
    // 横向夹在「左栏右边界 → 视口右边界」、纵向夹在视口内，与任何滚动容器/层叠上下文无关。
    h += "#tipLayer{position:fixed;left:0;top:0;z-index:9100;max-width:290px;background:var(--bg3);color:var(--txt2);border:1px solid var(--line);border-radius:9px;padding:8px 10px;font-size:11px;line-height:1.6;font-weight:400;white-space:normal;text-align:left;box-shadow:0 10px 28px var(--shadow);opacity:0;visibility:hidden;transition:opacity .12s;pointer-events:none}";
    h += "#tipLayer.on{opacity:1;visibility:visible}";
    h += ".sfld.wide{grid-column:1/-1}";
    h += ".sfld .chk{margin:0}";
    // 元数据「高级选项」：左右两列卡片（左=数据源，右=DeepSeek 接入 + 标签写回）。
    // 2026-10-23 用户 261023-04 #3：原来左边只有一行按钮、右边一整竖排，左右失衡又挤。
    h += ".meta-adv-grid{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:16px;align-items:start}";
    h += ".meta-card{border:1px solid var(--line);border-radius:10px;background:var(--bg2);padding:14px 16px;min-width:0}";
    h += ".meta-card .mh{display:flex;align-items:baseline;gap:8px;font-size:12.5px;font-weight:650;color:var(--txt);margin-bottom:10px;padding-bottom:8px;border-bottom:1px solid var(--line)}";
    h += ".meta-card .mh.sub{margin-top:16px}";
    h += ".meta-src-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:10px 14px}";
    h += ".meta-card .chk{margin-bottom:0}";
    // 2026-10-24 #5：DeepSeek API Key 也是 password，之前落在 .sfld 之外没有任何输入框样式
    //（和内嵌表单里那个密码框同病）。同样逐项对齐到文本框。
    h += ".meta-card input[type=text],.meta-card input[type=password]{width:100%;padding:7px 10px;border-radius:8px;border:1px solid var(--line);background:var(--field);font-size:12px;font-family:inherit;line-height:1.45;color:var(--txt);min-height:31px;transition:.15s}";
    h += ".meta-card input:focus{outline:0;border-color:var(--acc);box-shadow:0 0 0 3px var(--acc-weak)}";
    h += "@media (max-width:1100px){.meta-adv-grid{grid-template-columns:1fr}}";
    // 官方推荐预设卡片
    h += ".preset-card{margin-bottom:18px;border:1px solid var(--line);border-radius:12px;background:var(--bg2);overflow:hidden}";
    h += ".preset-card-head{display:flex;align-items:center;justify-content:space-between;padding:11px 16px;border-bottom:1px solid var(--line);background:var(--bg3)}";
    h += ".preset-card-title{font-size:13px;font-weight:650;color:var(--txt);display:flex;align-items:center;gap:8px}";
    h += ".preset-caps-line{font-size:12px;color:var(--txt2);padding:9px 16px;border-bottom:1px solid var(--line);background:var(--field);display:flex;align-items:center;gap:6px}";
    // 2026-10-27（261027-02 #2，用户「4 个预设一行就行，不要分两行」）：
    // 旧规则是 repeat(3) ⟹ 第 4 张卡必然掉到第二行。改成 4 列，只有窗口真的窄了才换行。
    // 断点反推（实测）：设置页内容宽 ≈ 视口 - 212(左栏) - 48(#setpage 内边距) - 32(卡片内边距)，
    // 单卡宽 = (内容宽 - 3×12) / 4。要让单卡 ≥ 200px（标题「原音直通（bit-perfect）」约 150px +
    // 左右内边距 28px 不挤），需要内容宽 ≥ 836 ⟹ 视口 ≥ 1096；实测视口 1076 时单卡只有 176px
    // （副标题换到 4 行、明显挤），所以断点定在 1140px：视口 ≥1141 一行 4 个（单卡 ≥206px），
    // 更窄才降成 2×2 / 单列。
    h += ".preset-grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px;padding:14px 16px}";
    h += "@media (max-width:1140px){.preset-grid{grid-template-columns:repeat(2,minmax(0,1fr))}}";
    h += "@media (max-width:720px){.preset-grid{grid-template-columns:1fr}}";
    h += ".preset-btn{display:flex;flex-direction:column;align-items:flex-start;text-align:left;padding:12px 14px;border-radius:10px;border:1px solid var(--line);background:var(--field);color:var(--txt);cursor:pointer;transition:all .15s ease;min-height:76px;width:100%}";
    h += ".preset-btn:hover{border-color:var(--acc);background:var(--hov);transform:translateY(-1px);box-shadow:0 3px 12px var(--shadow)}";
    h += ".preset-btn:active{transform:translateY(0)}";
    h += ".preset-btn-top{display:flex;align-items:center;justify-content:space-between;width:100%;margin-bottom:6px}";
    h += ".preset-btn-title{font-size:13px;font-weight:650;color:var(--txt)}";
    h += ".preset-btn-badge{font-size:11px;color:var(--warn);font-weight:600}";
    h += ".preset-btn-sub{font-size:11.5px;line-height:1.45;color:var(--mut)}";
    // 设置页分页（对齐 HQPlayer 的 Inputs / Outputs / PCM / SDM / Advanced）
    h += ".stabs{display:flex;gap:4px;padding:10px 0 12px;margin:0 0 14px;border-bottom:1px solid var(--line);position:sticky;top:0;background:var(--bg);z-index:6}";
    h += ".stab{padding:7px 15px;border-radius:8px;font-size:12px;color:var(--mut);border:1px solid transparent;transition:.13s}";
    h += ".stab:hover{background:var(--hov);color:var(--txt2)}";
    h += ".stab.on{background:var(--acc-weak);color:var(--acc-text);border-color:rgba(59,130,246,.32);font-weight:600}";
    h += ".spane{display:none}.spane.on{display:block}";
    // 261026-09 #4：声道微调从 2 行变成 6 / 8 行之后，固定 4 列会排成 1.5 行很难看；
    // 改成按可用宽度均分（窄窗自动落到 2 列），项数只由后端给的设备声道数决定。
    h += ".trimgrid{display:grid;grid-template-columns:repeat(auto-fill,minmax(148px,1fr));gap:10px}";
    // 2026-10-24（用户 261024-01 #5）：流媒体多服务器列表 + 行内操作
    h += ".srvlist{display:flex;flex-direction:column;gap:8px}";
    h += ".srvrow{display:grid;grid-template-columns:9px minmax(0,1fr) auto;align-items:center;gap:9px 12px;padding:10px 13px;border:1px solid var(--line);border-radius:10px;background:var(--field);transition:.13s}";
    h += ".srvrow.on{border-color:var(--acc);background:var(--hov);box-shadow:0 0 0 1px var(--acc-weak)}";
    h += ".srvrow:hover{background:var(--hov)}";
    h += ".srvrow.on:hover{background:var(--hov2,var(--hov))}";
    h += ".srvdots{width:9px;height:9px;border-radius:50%;background:var(--track);flex:none}";
    h += ".srvrow.on .srvdots{background:var(--ok);box-shadow:0 0 9px var(--ok-line)}";
    h += ".srvmain{min-width:0}";
    h += ".srvname{display:flex;align-items:center;gap:7px;font-size:12.5px;font-weight:650;color:var(--txt);min-width:0}";
    h += ".srvname .nm{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".srvurl{font-size:11px;color:var(--mut2);margin-top:3px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += ".srvacts{display:flex;gap:6px;align-items:center;flex-wrap:wrap;justify-content:flex-end}";
    h += ".srvtag{font-size:10px;font-weight:600;letter-spacing:.2px;padding:2px 8px;border-radius:9px;border:1px solid var(--line);background:var(--hov);color:var(--mut2);white-space:nowrap}";
    h += ".srvtag.on{background:var(--ok-bg);border-color:var(--ok-line);color:var(--ok-text)}";
    h += ".srvtag.kind{background:var(--acc-weak);border-color:rgba(59,130,246,.28);color:var(--acc-text)}";
    h += ".srvbtn{font-size:11.5px;color:var(--mut);padding:4px 9px;border-radius:7px;border:1px solid transparent;transition:.13s;white-space:nowrap}";
    h += ".srvbtn:hover{background:var(--hov);color:var(--txt);border-color:var(--line)}";
    h += ".srvbtn.pri{color:var(--acc-text);border-color:rgba(59,130,246,.3);background:var(--acc-weak)}";
    h += ".srvbtn.pri:hover{color:var(--acc-text);background:var(--acc-weak);border-color:var(--acc)}";
    h += ".srvbtn.del:hover{color:var(--danger);border-color:var(--danger)}";
    h += ".srvempty{padding:16px;text-align:center;color:var(--mut2);font-size:12px;border:1px dashed var(--line);border-radius:10px;background:var(--hov)}";
    h += ".srvform{display:grid;grid-template-columns:repeat(auto-fill,minmax(220px,1fr));gap:12px 18px;margin-top:12px;padding:14px 15px;border:1px solid var(--acc);border-radius:10px;background:var(--hov)}";
    h += ".srvform .sfld.wide{grid-column:1/-1}";
    h += ".streamingPage{display:grid;gap:16px;max-width:1100px;margin:0 auto;padding:14px clamp(12px,2.8vw,28px) 24px}";
    h += ".streamingPanel,.streamingCast{background:var(--phbg);border:1px solid var(--line);border-radius:12px;padding:16px}";
    h += ".streamingHeader{display:flex;justify-content:space-between;gap:12px;align-items:center;margin-bottom:12px}.streamingHeader h2{font-size:15px;margin:0;color:var(--txt);font-weight:650}";
    h += ".streamingNotice{padding:14px 8px;color:var(--mut);font-size:13px}.streamingBrowse{display:grid;gap:3px}.streamingItem{width:100%;text-align:left;border:0;color:inherit;font:inherit;background:transparent}.streamingCast summary{cursor:pointer;color:var(--mut);font-size:13px}";
    h += ".srvform .mh{grid-column:1/-1;display:flex;align-items:center;gap:8px;font-size:12px;font-weight:650;color:var(--txt);margin-bottom:2px}";
    h += "@media (max-width:820px){.srvrow{grid-template-columns:9px minmax(0,1fr)}.srvacts{grid-column:2/-1;justify-content:flex-start}}";
    // 本地音乐库统计条（信息密度：一眼看到规模与上次扫描结果，不再靠一段说明）
    h += ".libstats{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px 14px;font-size:11.5px;color:var(--txt2)}";
    h += ".libstats .it{background:var(--field);border:1px solid var(--line);border-radius:9px;padding:9px 12px;min-width:0}";
    h += ".libstats .lbl{display:block;font-size:10px;color:var(--mut2);margin-bottom:3px}";
    h += ".libstats .val{font-weight:650;font-size:14px;color:var(--txt);font-variant-numeric:tabular-nums;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    h += "@media (max-width:1100px){#crumb,#sub{display:none}.search{max-width:320px}}";
    h += ".setfoot{display:flex;gap:10px;align-items:center;padding:12px 2px 10px;position:sticky;bottom:0;background:var(--bg);border-top:1px solid var(--line);z-index:6}";
    h += ".setfoot .sp{flex:1}";
    h += ".meter-bar{height:6px;border-radius:3px;background:var(--track);overflow:hidden;position:relative;margin:4px 0 2px}";
    h += ".meter-val{height:100%;width:0%;background:linear-gradient(90deg,var(--acc),#22c55e);transition:width .12s ease;border-radius:3px}";
    h += ".meter-val.clip{background:var(--err)}";
    // 2026-10-23 用户 261023-04 #10/#12：「采集/投放实时状态」原来是一个 260px 宽的窄列里再套
    // auto-fill 网格 —— 外层 .sgbody 把整块塞进单个网格单元，内层只剩 1 列，于是所有指标竖排成长条。
    // 修法：① 标记里给状态网格加 .sfld.wide（跨满 .sgbody 所有列）；② 卡片横向 auto-fill（宽屏 4~6 个/行、
    // 窄屏自动换行）；③ 每卡「小标题 + 大数值」两级字号，数值用 tabular-nums 对齐。
    h += ".in-stat-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(200px,1fr));gap:10px 14px;font-size:11.5px;color:var(--txt2)}";
    h += ".in-stat-item{background:var(--field);padding:10px 13px;border-radius:9px;border:1px solid var(--line);min-width:0}";
    h += ".in-stat-item .lbl{display:block;font-size:10px;color:var(--mut2);margin-bottom:4px;letter-spacing:.2px}";
    h += ".in-stat-item .val{font-weight:650;font-variant-numeric:tabular-nums;font-size:15px;line-height:1.3;color:var(--txt)}";
    h += ".in-stat-item .val.sm{font-size:12px;font-weight:600;word-break:break-all}";
    h += "@media (max-width:1200px){.in-stat-grid{grid-template-columns:repeat(auto-fill,minmax(160px,1fr))}}";
    // 收藏 / EQ 卡片 / 调音卡片 / 芯片 / 排序
    h += ".fav-btn{background:none;border:none;cursor:pointer;padding:2px 4px;display:inline-flex;align-items:center;justify-content:center;color:var(--mut2);border-radius:4px;transition:color .15s,transform .1s}";
    h += ".fav-btn:hover{color:#e05666;transform:scale(1.15)}";
    h += ".fav-btn.on{color:#e05666}";
    h += ".fav-btn.on svg{fill:#e05666;stroke:#e05666}";
    h += ".model-card{background:var(--card);border:1px solid var(--line);border-radius:8px;padding:12px 14px;cursor:pointer;transition:all .15s ease}";
    h += ".model-card:hover{border-color:var(--acc);background:var(--hov)}";
    h += ".model-card.active{border-color:var(--acc);box-shadow:0 0 0 1.5px var(--acc);background:var(--hov)}";
    h += ".preset-card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:14px 16px;display:flex;flex-direction:column;justify-content:space-between;transition:all .15s ease;cursor:pointer}";
    h += ".tc-curve{padding:2px 0}";
    h += ".tc-curve svg{max-width:100%}";
    h += ".preset-card:hover{border-color:var(--line2);box-shadow:0 2px 10px rgba(0,0,0,.08)}";
    h += ".preset-card.active{border-color:var(--acc);box-shadow:0 0 0 2px var(--acc);background:var(--hov)}";
    h += ".brand-chip{font-size:12px;padding:5px 12px;border-radius:16px;background:var(--hov);border:1px solid var(--line);color:var(--txt);cursor:pointer;transition:all .15s}";
    h += ".brand-chip:hover{border-color:var(--acc);color:var(--acc)}";
    h += ".track-sort{font-size:12px;height:26px;background:var(--hov);border:1px solid var(--line);border-radius:5px;color:var(--txt);padding:0 8px;cursor:pointer}";
    // 滚动条
    h += "::-webkit-scrollbar{width:9px;height:9px}::-webkit-scrollbar-thumb{background:var(--track);border-radius:5px}";
    h += "::-webkit-scrollbar-track{background:transparent}";
    h += R"QSCSS(
.quick-start{max-width:1160px;margin:0 auto;padding:30px 32px 42px;color:var(--txt)}
.qs-intro,.qs-device,.qs-profile-top,.qs-preview{display:flex;justify-content:space-between;align-items:center;gap:16px}
.qs-intro{margin-bottom:26px}.qs-eyebrow{font-size:10px;letter-spacing:2.4px;color:var(--mut2);margin-bottom:9px}
.qs-intro h1{font-size:28px;letter-spacing:-.7px;margin:0 0 8px;font-weight:650}.qs-intro p{color:var(--mut);margin:0;line-height:1.7}
.qs-device{padding:20px 22px;background:var(--card);border:1px solid var(--line);border-radius:12px}.qs-device>div{display:flex;flex-wrap:wrap;align-items:center;gap:8px 14px;min-width:0}
.qs-device strong{font-size:16px;overflow-wrap:anywhere}.qs-label{font-size:12px;color:var(--mut)}.qs-backend{font-size:11px;color:var(--acc-text);background:var(--acc-weak);border-radius:5px;padding:4px 7px}
.qs-caps{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));margin:14px 0 20px;border:1px solid var(--line);border-radius:10px;background:var(--card)}
.qs-cap{display:flex;flex-direction:column;gap:8px;min-width:0;padding:17px 20px;border-right:1px solid var(--line)}.qs-cap:last-child{border:0}.qs-cap>span{font-size:11px;color:var(--mut2);letter-spacing:1px}.qs-cap strong{font-size:14px;font-weight:550;overflow-wrap:anywhere}
.qs-note{color:var(--mut);font-size:12px;padding:0 2px;line-height:1.7}.quick-start h2{font-size:15px;font-weight:600;margin:28px 0 13px}
.qs-profiles{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:13px}.qs-profile{color:var(--txt);text-align:left;border:1px solid var(--line);background:var(--card);border-radius:11px;padding:20px;display:flex;flex-direction:column;gap:13px;cursor:pointer;min-width:0;transition:border-color .15s,background .15s}
.qs-profile:hover:not(:disabled),.qs-profile[aria-pressed=true]{border-color:var(--acc);background:var(--hov)}.qs-profile:disabled{opacity:.5;cursor:default}.qs-profile-top{flex-wrap:wrap;gap:6px}.qs-profile-top strong{font-size:15px;font-weight:600}.qs-profile>span:not(:first-child){font-size:12px;color:var(--mut);line-height:1.7}
.qs-recommend{color:var(--acc-text);background:var(--acc-weak);font-size:10px;border-radius:4px;padding:3px 6px}.qs-profile .qs-profile-action{margin-top:auto;color:var(--acc-text);padding-top:8px}
.qs-preview{margin-top:14px;padding:18px 20px;border:1px solid var(--acc);border-radius:10px;background:var(--card)}.qs-preview[hidden]{display:none}.qs-preview p{color:var(--txt2);font-size:12px;line-height:1.7;margin:8px 0}.qs-preview small{color:var(--mut);font-size:11px}
.qs-actions{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:10px}.qs-action{border:1px solid var(--line);border-radius:9px;background:var(--card);color:var(--txt2);padding:14px;display:flex;align-items:center;justify-content:space-between;gap:10px;cursor:pointer;text-align:left;font-size:12px}.qs-action:hover{border-color:var(--acc);color:var(--txt)}.qs-action span{color:var(--mut2)}
.qs-foot{font-size:11px;color:var(--mut2);line-height:1.7;margin-top:20px}.quick-start button:focus-visible{outline:2px solid var(--acc);outline-offset:3px}
@media(max-width:1050px){.quick-start{padding:24px 20px}.qs-profiles{grid-template-columns:1fr}.qs-profile{gap:7px;padding:15px 18px}.qs-actions{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(max-width:650px){.qs-intro,.qs-device,.qs-preview{align-items:flex-start;flex-direction:column}.qs-caps{grid-template-columns:1fr}.qs-cap{border-right:0;border-bottom:1px solid var(--line)}}
)QSCSS";
    h += rta_ui_modes_css();
    h += rta_ui_mobile_remote_css();
    h += rta_ui_listening_settings_css();
    h += R"ANALINE(
html[data-rl-mode=listen] .side .nav[data-v=settings],html[data-rl-mode=listen] #rlSystemSection{display:none!important}
.rlInlineLibrary{width:min(540px,calc(100vw - 32px));max-height:85vh;border:1px solid var(--rl-line);border-radius:12px;padding:24px;background:var(--rl-panel);color:var(--rl-title)}.rlInlineLibrary::backdrop{background:#0009}.rlLibraryHead,.rlLibraryActions{display:flex;gap:10px;align-items:center;justify-content:space-between}.rlLibraryHead h2{margin:0 0 16px}.rlInlineLibrary input{width:100%;margin:9px 0 18px}.rlInlineLibrary p{font-size:12px;color:var(--rl-muted)}
#npAnal .npanal-line{display:grid;grid-template-columns:repeat(3,minmax(0,1fr)) auto;gap:8px;align-items:center;min-height:38px}
#npAnal .npanal-summary{display:flex;align-items:center;justify-content:space-between;gap:10px;min-width:0;min-height:32px;line-height:1.3;padding:6px 10px;border:1px solid var(--line);border-radius:6px;background:var(--card);color:var(--txt);text-align:start;font:inherit;font-size:12px;cursor:pointer}
#npAnal .npanal-summary span{flex:none;color:var(--txt2)}
#npAnal .npanal-summary strong{overflow:hidden;white-space:nowrap;text-overflow:ellipsis;font-weight:500}
#npAnal .npanal-summary strong.ok{color:var(--good,#75cdb5)}
#npAnal .npanal-summary strong.warn{color:var(--warn,#e6b16b)}
#npAnal .npanal-summary:disabled{cursor:default;opacity:.7}
#npAnal .npanal-grid[hidden]{display:none!important}
#npAnal .npanal-grid{margin-top:8px}
#npAnal .npanal-status{padding:6px 0;font-size:11px;color:var(--mut)}
#npAnal .npanal-summary:focus-visible{outline:2px solid var(--acc);outline-offset:2px}
#npAnal #npAnlMore{min-height:32px;white-space:nowrap}
@media(max-width:700px){#npAnal .npanal-line{gap:4px}#npAnal .npanal-summary{gap:4px;padding:6px;font-size:11px}#npAnal .npanal-summary strong{max-width:65%}}
)ANALINE";
    h += rta_ui_studio_css();
    h += rta_ui_eq_console_css();
    h += rta_ui_waveform_css();
    h += rta_ui_listening_home_css();
    h += R"CONTROLS336(
/* The numeric field, slider and fine steps share one confirmed backend value. */
.rlSrOnly{position:absolute!important;width:1px!important;height:1px!important;min-width:0!important;padding:0!important;margin:-1px!important;overflow:hidden!important;clip:rect(0,0,0,0)!important;white-space:nowrap!important;border:0!important}
html[data-rl-mode] .rlVolumeControl,.rlVolumeControl{position:relative;display:inline-flex;align-items:center;gap:6px;min-width:0;white-space:nowrap;font-variant-numeric:tabular-nums}
.rlVolTrig{display:inline-flex;align-items:center;gap:6px;height:32px;padding:0 11px;border-radius:999px;border:1px solid var(--line);background:var(--hov);color:var(--txt);cursor:pointer;transition:background .15s ease,border-color .15s ease,transform .15s ease;font-size:11.5px;font-weight:600;line-height:1}
.rlVolTrig:hover:not(:disabled){background:var(--hov2);border-color:var(--acc)}
.rlVolTrig[aria-expanded=true]{border-color:var(--acc);background:var(--acc-weak);color:var(--acc-text)}
.rlVolTrig[data-muted=true] .rlVolTrigText{color:var(--mut2)}
.rlVolTrig:disabled,.rlVolTrig[data-locked=true]{opacity:.5;cursor:default}
.rlVolTrig svg{width:15px;height:15px;flex:none;overflow:visible}
.rlVolTrig .volQuiet,.rlVolTrig[data-muted=true] .volSound{display:none}
.rlVolTrig[data-muted=true] .volQuiet{display:block}
.rlVolTrigText{min-width:46px;text-align:right;font-variant-numeric:tabular-nums}
.rlVolPop{position:absolute;right:0;bottom:calc(100% + 10px);z-index:9100;width:72px;padding:12px 10px 10px;border-radius:16px;border:1px solid var(--line);background:var(--bg2);backdrop-filter:blur(18px);box-shadow:0 16px 42px rgba(0,0,0,.46);display:flex;flex-direction:column;align-items:center;gap:10px;animation:rlVolPopIn .16s cubic-bezier(.16,1,.3,1);transform-origin:bottom center}
.rlVolPop[hidden]{display:none}
.rlVolPopHead{display:flex;flex-direction:column;align-items:center;gap:1px;width:100%}
.rlVolPop .rlVolVal{display:block;width:52px;height:20px;padding:0 2px;border:1px solid transparent;border-radius:5px;background:transparent;color:var(--txt);font:650 11.5px/20px inherit;text-align:center;appearance:textfield;font-variant-numeric:tabular-nums;transition:border-color .12s,background .12s}
.rlVolPop .rlVolVal:hover{border-color:var(--line);background:var(--field)}
.rlVolPop .rlVolVal::-webkit-inner-spin-button,.rlVolPop .rlVolVal::-webkit-outer-spin-button{-webkit-appearance:none;margin:0}
.rlVolPop .rlVolVal:focus{outline:0;border-color:var(--acc);background:var(--field)}
.rlVolPop .rlVolVal[aria-invalid=true]{border-color:var(--warn)}
.rlVolPop .rlVolUnit{font-size:9px;line-height:1;color:var(--mut2);letter-spacing:.3px}
.rlVolSlider{position:relative;width:32px;height:142px;display:flex;align-items:center;justify-content:center;cursor:pointer;touch-action:none;outline:none;user-select:none}
.rlVolSlider:focus-visible .rlVolRail{box-shadow:0 0 0 2px var(--acc)}
.rlVolRail{position:relative;width:6px;height:100%;border-radius:999px;background:var(--track,rgba(255,255,255,.14));overflow:visible}
.rlVolFill{position:absolute;left:0;right:0;bottom:0;height:50%;border-radius:999px;background:linear-gradient(180deg,var(--acc),var(--acc2,var(--acc)));pointer-events:none}
.rlVolZeroTick{position:absolute;left:-5px;right:-5px;bottom:50%;height:1px;background:var(--mut2);opacity:.55;pointer-events:none}
.rlVolThumb{position:absolute;left:50%;bottom:50%;width:16px;height:16px;border-radius:50%;background:#fff;border:2px solid var(--acc);box-shadow:0 2px 8px rgba(0,0,0,.38);transform:translate(-50%,50%);pointer-events:none;transition:transform .08s ease}
.rlVolSlider:hover .rlVolThumb,.rlVolSlider.dragging .rlVolThumb{transform:translate(-50%,50%) scale(1.14)}
.rlVolPopActions{display:flex;align-items:center;justify-content:center;gap:6px;width:100%;padding-top:2px;border-top:1px solid var(--line)}
.rlVolumeControl .rlVolMute{display:inline-grid;place-items:center;width:28px;min-width:28px;height:28px;padding:0;border:1px solid var(--line);border-radius:8px;background:transparent;color:var(--txt2);cursor:pointer;transition:background .12s,color .12s,border-color .12s}
.rlVolumeControl .rlVolMute:hover:not(:disabled){color:var(--txt);border-color:var(--line);background:var(--field)}
.rlVolumeControl .rlVolMute[aria-pressed=true]{color:var(--acc-text);background:var(--acc-weak);border-color:var(--acc)}
.rlVolumeControl .rlVolMute:disabled{opacity:.45;cursor:default}
.rlVolumeControl .rlVolMute svg{width:15px;height:15px;overflow:visible}
.rlVolumeControl .rlVolZero{display:inline-grid;place-items:center;width:28px;min-width:28px;height:28px;padding:0;border:1px solid transparent;border-radius:8px;background:transparent;color:var(--txt2);cursor:pointer;transition:background .12s,color .12s}
.rlVolumeControl .rlVolZero:hover:not(:disabled){color:var(--txt);background:var(--field);border-color:var(--line)}
.rlVolumeControl .rlVolZero:disabled{opacity:.45;cursor:default}
.rlVolumeControl .rlVolZero svg{width:14px;height:14px;overflow:visible}
.rlVolumeControl button:disabled,.rlVolumeControl input:disabled{opacity:.5;cursor:default}
.rlVolumeControl .rlVolumePending{font-size:10px;color:var(--mut);max-width:90px;overflow:hidden;text-overflow:ellipsis}
.rlVolumeControl .volQuiet,.rlVolumeControl [aria-pressed=true] .volSound{display:none}.rlVolumeControl [aria-pressed=true] .volQuiet{display:block}
#npWaveform{align-self:stretch}#npPage #npWaveform[hidden],#npPage #npSeek[hidden]{display:none!important}
#npPage .ly-hint{background:transparent!important;border:0;color:var(--mut2)}
#rlStudio #npAnal{background:transparent;padding:0;z-index:auto}#rlStudio .npanal-kv{display:grid}#rlStudio .npanal-card,#rlStudio .npanal-det{background:var(--card);border-color:var(--line)}
#rlStudio .rlMonitorControls{display:flex;gap:16px;align-items:center;flex-wrap:wrap;font-size:12px;margin-bottom:12px;color:var(--txt2)}#rlStudio .rlMonitorControls label{display:inline-flex;gap:6px;align-items:center}
#rlStudio #npAnal .npanal-grid{margin-top:12px}#rlStudio .npanal-det{padding:14px}#rlStudio .npanal-card{padding:12px}
#rlListenFavorite{display:inline-flex;align-items:center;gap:7px}#rlListenFavorite.on{color:#ef6b80;border-color:currentColor}#rlListenFavorite.on svg{fill:currentColor}
@media(max-width:980px){.npctlrow{grid-template-columns:auto 1fr;gap:10px}.npctlrow .npkeys{grid-column:1/-1;grid-row:1;justify-self:center}.npctlrow .nptime{grid-row:2}.npctlrow .npvol{grid-row:2}.npvol.rlVolumeControl input[type=range]{width:58px}}
@media(max-width:600px){html[data-rl-mode] .rlVolumeControl input[type=range]{width:46px;min-width:30px}#rlStudio .npanal-grid{grid-template-columns:1fr}#rlStudio .npanal-det .npanal-kv{grid-template-columns:1fr}}
)CONTROLS336";
    h += "</style></head><body>";
    h += "<div id=app>";
    // 整页切换遮罩：只盖主区+右栏，顶栏/侧栏/底栏保持可用；颜色跟随主题，避免黑块。
    h += "<div id=pageVeil aria-hidden=true></div>";

    // ---------- 顶栏 ----------
    // #7（2026-10-27 用户 261026-09）：左上角不再是字母 R，而是官方图标（折纸音符，data URI 内嵌，零请求）
    h += "<div class=top id=topbar><div class=top-brand><div class=logo id=brandLogo><img class=logoimg alt='RLPlayer' width=27 height=27 draggable=false src='";
    h += rta_logo_data_uri();
    h += "'></div><div class=ttl>RLPlayer<small>HIGH-FIDELITY ENGINE</small></div></div>";
    h += "<span class=hsep></span><b id=pth class=ptitle>专辑</b><span id=cnt class=pcnt></span>";
    h += "<button class=btn id=cloudLibraryUpdated type=button hidden></button>";
    h += "<div class=search><svg width=14 height=14 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><circle cx='11' cy='11' r='7'/><path d='M20 20l-3.5-3.5'/></svg>";
    h += "<input id=q placeholder='搜索专辑 / 艺术家 / 曲目…' autocomplete=off spellcheck=false>";
    h += "<button id=qClear class=q-clear title='清空搜索' style='display:none'>&times;</button></div><div class=sp></div>";
    h += "<span id=tools class=ptools></span>";
    h += "<div id=rlViewModes role=group aria-label='界面模式'><button type=button data-rl-mode=listen aria-pressed=true>聆听模式</button><button type=button data-rl-mode=pro aria-pressed=false>专业模式</button><button type=button id=rlMobileOpen aria-haspopup=dialog aria-controls=rlMobileDialog aria-expanded=false>手机控制</button></div>";
    h += "<div class=themes><button class='sw on' data-theme=dark title='深色'></button>";
    h += "<button class=sw data-theme=light title='白色'></button><button class=sw data-theme=blue title='浅蓝'></button></div>";
    h += "<button class=ibtn id=bHelp title='快捷键与技巧'><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><circle cx='12' cy='12' r='9'/><path d='M9.5 9a2.5 2.5 0 015 .5c0 1.5-2.5 2-2.5 3.5'/><circle cx='12' cy='17' r='.7' fill='currentColor'/></svg></button>";
    h += "<button class=ibtn id=bScan title='重新扫描音乐库'><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M21 12a9 9 0 1 1-3-6.7'/><path d='M21 4v5h-5'/></svg></button>";
    h += "<button type=button class='ibtn queue-drawer-toggle' id=tq title='队列和歌词' aria-label='队列和歌词' aria-controls=right aria-expanded=false><svg width=17 height=17 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M3 6h11M3 12h11M3 18h7M18 8v11a2 2 0 1 1-2-2h2m0-9 3-1'/></svg><span id=tqBadge class=nav-badge style='display:none'></span></button>";
    h += "<button type=button class='ibtn fullscreen-btn' id=bFullscreen title='全屏模式' aria-label='全屏模式' aria-pressed=false><svg width=15 height=15 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 stroke-linecap=round stroke-linejoin=round><path d='M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5'/></svg></button>";
    h += "<div class=wctl><button class=wbtn id=wMin title='最小化'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M5 12h14'/></svg></button>";
    h += "<button class=wbtn id=wMax title='最大化'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><rect x='6' y='6' width='12' height='12' rx='1.5'/></svg></button>";
    h += "<button class='wbtn close' id=wClose title='关闭'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M6 6l12 12M18 6L6 18'/></svg></button></div></div>";

    // ---------- 侧栏（只保留真正的入口；播放列表就用播放队列） ----------
    h += "<div class=side>";
    h += "<button type=button class=nav data-v=listening><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8' aria-hidden='true'><path d='M4 14v-3a8 8 0 0116 0v3'/><rect x='3' y='12' width='4' height='8' rx='2'/><rect x='17' y='12' width='4' height='8' rx='2'/></svg><span id=rlHomeNavLabel>聆听室</span></button>";
    h += "<div class='nav on' data-v=albums><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><circle cx='12' cy='12' r='9'/><circle cx='12' cy='12' r='2.5'/></svg>专辑</div>";
    h += "<div class=nav data-v=artists><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><circle cx='12' cy='8' r='3.6'/><path d='M4.5 20.5c0-4.1 3.4-6.8 7.5-6.8s7.5 2.7 7.5 6.8'/></svg>艺术家</div>";
    // 2026-10-23 用户 261023-04 #9：「古典作品」不再占左导航（作品/版本推荐入口移到单曲页「作品」tab）。
    // 实现仍保留 loadWorksView/openWorkVersions/renderWorkVersions，只是不再有导航入口。
    h += "<div class=nav data-v=tracks><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M14.5 4.5v11.2'/><circle cx='12' cy='17.5' r='2.8'/><path d='M14.5 4.5c2.6.6 4 2 4.5 4.2'/></svg>曲目</div>";
    // 2026-10-27（261027-04 #4）：用户原话「主页-分析和设置-分析，整个功能页不应该放到这里，
    // 直接将分析放到正在播放的那首歌音乐上」⟹ 左栏「分析」导航项与设置页「分析」页签**两者都删除**，
    // 分析改挂在单曲页（#npAnal，见下方 markup）并在播放开始时自动跑一次。
    h += "<div class=nav data-v=files><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M3 7.5a2 2 0 012-2h4l1.8 2H19a2 2 0 012 2v8a2 2 0 01-2 2H5a2 2 0 01-2-2z'/></svg>文件夹</div>";
    h += "<div class=nav data-v=remote><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M7 18a4.5 4.5 0 010-9 6 6 0 0111.6 1.6A3.7 3.7 0 0118 18z'/></svg>流媒体</div>";
    h += "<div class=nav data-v=cloud><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M7 18a4.5 4.5 0 010-9 6 6 0 0111.6 1.6A3.7 3.7 0 0118 18z'/><path d='M12 14v4M10 16h4'/></svg>网盘</div>";
    // 2026-10-23 用户 261023-04 #2：EQ 与房间校正**不再留在左导航**，改为设置页的一个页签（data-g=eq）。
    // （261023-03 曾把它做成独立主导航页；本轮用户明确要求「放到设置里面单开一页，不是放到主页里面」。）
    h += "<div class=sec>播放</div>";
    h += "<div class=nav data-v=queue><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M4 6h10M4 12h10M4 18h7'/><path d='M17 15.5V7l4-1v8.5'/><circle cx='16' cy='16.5' r='1.6' fill='currentColor' stroke='none'/><circle cx='20' cy='15' r='1.6' fill='currentColor' stroke='none'/></svg>播放队列</div>";
    h += "<div class=nav data-v=recent><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><circle cx='12' cy='12' r='8.5'/><path d='M12 7.2V12l3.2 2'/></svg>最近播放</div>";
    // 2026-10-26（用户 261026-08 #5）：我的最爱 = 红心收藏（数据源就是既有的 /api/fav 机制）。
    h += "<div class=nav data-v=favs><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><path d='M20.84 4.61a5.5 5.5 0 00-7.78 0L12 5.67l-1.06-1.06a5.5 5.5 0 00-7.78 7.78l1.06 1.06L12 21.23l7.78-7.78 1.06-1.06a5.5 5.5 0 000-7.78z'/></svg>我的最爱</div>";
    // 2026-10-27（用户 261026-09 #2）：「播放队列 / 播放列表」是重复设计 ⟹ 左栏「播放」区
    // 只留三项：播放队列 / 最近播放 / 我的最爱。播放列表入口（261026-08 #3 加的 /api/pl UI，
    // 含右键「加入播放列表…」）整体撤掉；后端端点保留（见 tools/rtaweb.cpp 的 /api/pl 注释），
    // 只是不再有前端入口 —— 用户明确说「只需要播放队列、最近播放、我的最爱这三个」。
    // 保存的具名队列 = 「我的歌单」：显示在我的最爱下面，容器由 renderSavedQueues() 填充
    //（每项 = 名字 + 改名 + 删除，点名字进详情页）；在播放队列页有「保存为歌单」入口。
    h += "<div id=sqList class=sqlist></div>";
    h += "<div class=sp></div>";
    h += "<div class=sec id=rlSystemSection>系统</div>";
    h += "<div class=nav data-v=settings><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8'><circle cx='12' cy='12' r='3.2'/><path d='M12 3.5v2.2M12 18.3v2.2M4.4 7.9l1.9 1.1M17.7 15l1.9 1.1M4.4 16.1l1.9-1.1M17.7 9l1.9-1.1'/></svg>设置</div>";
    h += "</div>";

    // ---------- 主区 ----------
    h += "<div class=main>";
    h += "<div class=scanbar id=scanbar style='display:none'><i id=scanfill></i></div>";
    h += "<div id=list></div>";
    h += "<div id=setpage></div>";
    h += "</div>";

    // ---------- 右侧（只在浏览 / 队列 / 最近播放时显示） ----------
    h += "<div id=right><div class=rhead>";
    h += "<button class='rtab on' data-t=q>队列</button><button class=rtab data-t=l>歌词</button><button class=rtab data-t=i>曲目信息</button>";
    h += "<span class=sp></span><span class=cnt id=rcnt></span>";
    h += "<button type=button class=ibtn id=qclr aria-label='清空队列' title='清空队列' style='width:26px;height:26px'><svg width=14 height=14 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.8 aria-hidden=true><path d='M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 10v6m4-6v6'/></svg></button>";
    h += "<button type=button class='ibtn queue-drawer-close' id=queueDrawerClose aria-label='关闭右侧栏' title='关闭'>&times;</button></div>";
    h += "<div class=rbody><div id=qlist></div><div id=lyricbox style='display:none'></div><div id=trackinfobox style='display:none'></div></div>";
    h += "</div>";

    // 参数控件只作为【状态源】存在（隐藏）。可见入口统一在设置页，
    // 免得右边和设置页各有一份、两边不一致（本轮用户反馈的就是这个问题）。
    h += "<div id=quickCtl style='display:none'>";
    h += "<select id=sDSD>";
    h += "<option value=0>PCM</option>";
    h += "<option value=dop64>DSD64 · DoP</option><option value=dop128>DSD128 · DoP</option>";
    h += "<option value=dop256>DSD256 · DoP</option><option value=dop512>DSD512 · DoP</option>";
    h += "<option value=dop1024>DSD1024 · DoP</option>";
    h += "<option value=nat64>DSD64 · Native</option><option value=nat128>DSD128 · Native</option>";
    h += "<option value=nat256>DSD256 · Native</option><option value=nat512>DSD512 · Native</option>";
    h += "<option value=nat1024>DSD1024 · Native</option>";
    h += "</select>";
    h += "<div id=devName></div>";
    // 首次默认 = **src（源采样率直通）** —— 261030-01 规格 D-17：
    //   「软件默认 = 源采样率直通（不滤波）；升频默认 = poly-sinc-short-lp」。
    //
    // 历史：2026-10-22 用户反馈「默认 max 会挑设备最高率（384k），某些设备独占直接不出声」，
    // 当时把默认改成了 follow。但 follow 在「源 44.1k + 系统混音 48k」时会**必然重采样**，
    // 那等于默认就破坏了逐位直通 —— 与 D-17 冲突。
    // src 与 max 的区别正在这里：src 只要设备支持源率就逐位直通，不支持时由
    // rate_pick.h 的降级逻辑处理（不会去挑 384k），所以 10-22 那个坑不会被重新踩到。
    h += "<select id=sRate><option value=src>源采样率（直通）</option><option value=follow>跟随系统</option><option value=max>自动（按族策略选最高）</option>";
    // 2026-11-01：旧列表止于 768000，而 DSP 实测到 1411200（32×）与 1536000（32×）都成立
    // （rtaplay --rate 1411200 --analyze 实跑：4410 帧 → 144496 帧，211 抽头/相位）。列表本身
    // 不是能力上限，只是可选项；设备不支持时由 rate_pick 的降级逻辑如实报错。
    for (int r : {44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000, 705600, 768000,
                  1411200, 1536000}) {
        h += "<option value=" + std::to_string(r) + ">" + std::to_string(r) + "</option>";
    }
    h += "</select>";
    h += "<select id=sRateFamilyPolicy><option value=prefer>同族优先（默认）</option><option value=strict>严格同族</option><option value=compatible>兼容重采样</option></select>";
    // 261030-01：两个下拉各自的源类型固定（1x=44.1/48k，Nx=88.2k+），
    // 选项列表分开生成 —— 排除规则与「A dB · t ms」都在服务端算，前端零逻辑。
    h += "<select id=sFilt>FILTER_OPTS_1X</select>";
    h += "<select id=sFiltNx>FILTER_OPTS_NX</select>";
    h += "<select id=sShap>SHAPER_OPTS</select>";
    h += "<input id=sBuf type=number value=100>";
    h += "<input type=checkbox id=sLoud><input type=checkbox id=sIsp checked><select id=s2s><option value=auto>自动</option><option value=1>开启</option><option value=0>关闭</option></select>";
    h += "<select id=sGpu><option value=auto>自动</option><option value=amd>AMD</option><option value=nvidia>NVIDIA</option><option value=off>关闭</option></select>";
    h += "<input type=checkbox id=sShuf>";
    // 2026-10-26（用户 261026-08 #2）：循环 + 随机合并成**一个四态模式**。
    // #sRep 是唯一真相源，取值与后端 g_q.repeat 同一套编号：
    //   0=关闭循环（顺序播完停止） 1=专辑/列表循环 2=单曲循环 3=随机播放（打乱后循环）
    h += "<select id=sRep><option value=0>关闭循环（顺序播完停止）</option>"
         "<option value=1>专辑/列表循环</option><option value=2>单曲循环</option>"
         "<option value=3>随机播放</option></select>";
    h += "<input id=sRoot>";
    h += "<button id=bAddRoot></button><button id=bRescan></button>";
    h += "<div id=roots2></div>";
    h += "<button id=bUpnp></button><button id=bNet></button><div id=upnpList></div><div id=netMsg></div>";
    // 流媒体服务器控件由侧栏「流媒体」视图渲染。
    h += "</div>";

    // ---------- 播放条 ----------
    h += "<div class=bar><div class='np' id=npOpen title='打开正在播放'>";
    h += "<div class=cv2 id=cv></div><div class=tx><div class=t1 id=npt>未播放</div><div class=t2 id=npart></div>";
    h += "<div class=t2 id=nps>选择一个专辑开始</div>";
    h += "<div class='t2 t-next' id=npNextTrack style='display:none' title='下一首'></div></div></div>";
    // 2026-10-23（用户 261023-02 #1）：底栏常驻 bit-perfect 徽标。
    // 2026-10-23（用户 261023-04 #1）：它**不能**再作为底栏 grid 的第 4 个子项（那会把控制组挤到最右、
    // 把右侧状态簇挤到第二行）。现在作为紧凑 chip 收进 .vol 状态簇，由 CSS 控制显隐与配色。
    h += "<div class=ctr><div class=keys>";
    // 播放模式（四态，用户 261026-08 #2）：循环与随机合并成**这一个**按钮。
    // 图标由 JS 的 repIconHtml(mode) 按当前模式重画（单曲带 1 / 纯循环 / 斜杠划掉 / 交叉双箭头），
    // title 与 aria-label 都写清"当前是什么模式"——只改图标不改行为是本项目明令禁止的假修。
    h += "<button class=k id=bRep title='播放模式' aria-label='播放模式' data-mode=0><span id=repIco>";
    h += "<svg width=17 height=17 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2>";
    h += "<path d='M4 9V7a2 2 0 012-2h11'/><path d='M14 2.5L17.5 5 14 7.5'/><path d='M20 15v2a2 2 0 01-2 2H7'/><path d='M10 21.5L6.5 19 10 16.5'/></svg></span>";
    h += "</button>";
    h += "<button class=k id=bPrev title='上一首'><svg width=17 height=17 viewBox='0 0 24 24' fill=currentColor><path d='M6 5h2v14H6zM20 5v14l-11-7z'/></svg></button>";
    h += "<button class='k big' id=bPause title='暂停 / 继续'><svg width=15 height=15 viewBox='0 0 24 24' fill=currentColor><path id=icP d='M7 5h4v14H7zM13 5h4v14h-4z'/></svg></button>";
    h += "<button class=k id=bNext title='下一首'><svg width=17 height=17 viewBox='0 0 24 24' fill=currentColor><path d='M16 5h2v14h-2zM4 5v14l11-7z'/></svg></button>";
    h += "<button class=k id=bStop title='停止'><svg width=15 height=15 viewBox='0 0 24 24' fill=currentColor><rect x='6' y='6' width='12' height='12' rx='2'/></svg></button>";
    h += "</div><div class=prog><span id=tpos title='当前时间'>0:00</span><div class=track id=seek><i id=bar></i><input class=transportSeek id=transportSeek type=range min=0 max=1 step=any value=0 disabled dir=ltr aria-label='播放进度' aria-keyshortcuts='ArrowLeft ArrowRight Home End'></div><span id=tdur title='总时长'>0:00</span></div></div>";
    h += "<div class=vol><button class=ibtn id=bLyric title='歌词'><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.8><path d='M4 5h16M4 10h16M4 15h10'/><circle cx='18' cy='17' r='2.5'/></svg></button>";
    h += "<button type=button class='ibtn desklyric-btn' id=bDeskLyric title='桌面歌词' aria-label='桌面歌词' aria-pressed=false><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.7><rect x='3' y='4' width='18' height='15' rx='3.5'/><text x='12' y='14.8' text-anchor='middle' font-size='9.5' font-weight='700' fill='currentColor' stroke='none'>词</text></svg></button>";
    h += "<button class=ibtn id=bChain title='信号链'><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.8><path d='M9 12a3 3 0 016 0'/><path d='M6 12H3M21 12h-3'/><circle cx=12 cy=12 r=3'/></svg></button>";
    h += "<span id=bpBadge title=''></span>";
    h += "<span class=badge id=fmt>--</span><span class='badge g' id=gpub style='display:none'>GPU</span>";
    // 261024-02 #5：投放中的底栏徽标（与单曲页按钮、流媒体页推送区块同源 /api/cast/state）
    h += "<span class=badge id=castBadge style='display:none' title='正在投放'>UPnP</span>";
    h += "<div class='transportVolume rlVolumeControl' role=group aria-label='音量（dB）'>";
    h += "<span id=volumePending class=rlVolumePending>音量尚未读取</span>";
    h += "<button type=button id=volBtn class=rlVolTrig disabled aria-haspopup=dialog aria-expanded=false aria-controls=volPop aria-label='音量控制' title='点击打开音量滑块（滚轮微调 / 中键静音）'>"
         "<svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 aria-hidden=true><path d='M3 10v4h4l5 4V6L7 10H3z'/><path class=volSound d='M16.5 8.5a5 5 0 010 7'/><path class=volQuiet d='m16 9 6 6m0-6-6 6'/></svg>"
         "<span class=rlVolTrigText id=volBtnVal>0.0 dB</span></button>"
         "<div class=rlVolPop id=volPop role=dialog aria-label='音量调节' hidden>"
         "<div class=rlVolPopHead><input class=rlVolVal id=volKnobVal type=number min=-120 max=20 step=0.1 value=0 aria-label='音量（dB）'><span class=rlVolUnit>dB</span></div>"
         "<div class=rlVolSlider id=volSlider role=slider tabindex=0 aria-label='音量滑块' aria-valuemin=-120 aria-valuemax=20 aria-valuenow=0 aria-valuetext='0.0 dB'>"
         "<div class=rlVolRail><div class=rlVolZeroTick title='0 dB'></div><div class=rlVolFill id=volSliderFill></div><div class=rlVolThumb id=volSliderThumb></div></div></div>"
         "<div class=rlVolPopActions>"
         "<button type=button id=volFloor class=rlVolMute disabled aria-label='静音' aria-pressed=false title='静音'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 aria-hidden=true><path d='M3 10v4h4l5 4V6L7 10H3z'/><path class=volSound d='M16.5 8.5a5 5 0 010 7'/><path class=volQuiet d='m16 9 6 6m0-6-6 6'/></svg></button>"
         "<button type=button id=volZero class=rlVolZero disabled aria-label='音量归 0 dB' title='音量归 0 dB'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 stroke-linecap=round stroke-linejoin=round aria-hidden=true><path d='M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8'/><path d='M3 3v5h5'/></svg></button>"
         "</div></div>";
    h += "<input id=vol class=rlSrOnly type=range min=-120 max=20 step=0.1 value=0 disabled aria-busy=true aria-label='音量（dB）'>";
    h += "</div></div></div>";
    h += "<div id=playbackSettingsNotice role=status aria-live=polite style='position:fixed;z-index:200;left:50%;bottom:96px;transform:translateX(-50%);max-width:calc(100% - 32px);padding:12px 16px;border:1px solid var(--line);border-radius:10px;background:var(--phbg);color:var(--txt)'>";
    h += "<span id=playbackSettingsMsg>正在读取播放设置，完成后请再次点击播放。</span> <button class='btn pri' id=playbackSettingsRetry hidden>重新读取播放设置</button></div>";
    // ---------- 正在播放（点封面/曲名打开） ----------
    // 布局：CSS Grid 四行（2026-10-23 用户 261023-04 #6）——
    //   .nphero 封面+标题区 / .npdata 资料区 / #npLyric 歌词区 / .npctl2 进度控制区。
    //   任何尺寸下四行互不重叠：每行 min-height:0 + 行内滚动，控件不再绝对定位。
    h += "<div id=npPage>";
    h += "<div class=npbg id=npbg></div><div class=npveil></div>";
    // #5：页面最外圈刷成 --bg（暗角），与宿主 5px 边带同色 ⟹ 接缝不可见（见上方 CSS 注）
    h += "<div class=npedge></div>";
    // 2026-10-23 用户反馈「单曲播放页面无法拖动窗口（主页面可以）」：
    //   主页面的拖拽热区在顶栏，而 npPage 是 fixed 全屏覆盖层、把顶栏盖住 → 没有可拖区域。
    //   这里加一条覆盖层自己的拖拽条：透明、贴顶、高度 34px，鼠标按下时通过
    //   chrome.webview.postMessage("drag") 交给 launcher 的 WM_NCLBUTTONDOWN/HTCAPTION。
    h += "<div class=npgrip id=npGrip title='拖拽移动窗口'></div>";
    h += "<button class=npclose id=npClose title='返回'><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M15 5l-7 7 7 7'/></svg></button>";
    h += "<div class=npmodes id=npViewModes>"
         "<div class=npseg role=group aria-label='播放页模式'>"
         "<button type=button class=npsegbtn id=npModeListen data-rl-np-mode=listen aria-pressed=true title='聆听模式：左封面右歌词 + 条纹进度条'>聆听模式</button>"
         "<button type=button class=npsegbtn id=npModePro data-rl-np-mode=pro aria-pressed=false title='专业模式：波纹进度条 + 瀑布歌词'>专业模式</button>"
         "</div>"
         "</div>";
    h += "<button type=button class='ibtn queue-drawer-toggle' id=npQueueDrawer aria-label='队列和曲目信息' title='队列和曲目信息' aria-controls=right aria-expanded=false><svg width=17 height=17 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M3 6h11M3 12h11M3 18h7M18 8v11a2 2 0 1 1-2-2h2m0-9 3-1'/></svg></button>";
    h += "<button type=button class='ibtn fullscreen-btn' id=npFullscreen aria-label='全屏模式' title='全屏模式' aria-pressed=false><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 stroke-linecap=round stroke-linejoin=round><path d='M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5'/></svg></button>";
    h += "<div class=npgrid id=npGrid>";
    // 行1：封面（悬浮模糊显示封面与歌词/本地换图入口） + 标题区
    h += "<div class=nphero>";
    h += "<div class='npcover is-disabled' id=npCoverWrap><img id=npCover alt=''>"
         "<div class=npcover-ov id=npCoverOv>"
         "<button type=button class='btn npcover-btn' id=npSource disabled aria-label='封面与歌词' title='选择封面与歌词'>"
         "<svg width=15 height=15 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.7 stroke-linecap=round aria-hidden=true><rect x='3' y='4' width='18' height='16' rx='2'/><path d='m6 16 4-4 3 3 2-2 3 3'/><circle cx='9' cy='9' r='1'/></svg>"
         "<span>封面与歌词</span></button>"
         "<div class=npcover-sub>"
         "<button type=button class='btn npcover-subbtn' id=npSetCover title='仅设置当前歌曲封面，不修改专辑和音乐文件' aria-label='设置歌曲封面'>本地封面</button>"
         "<button type=button class='btn npcover-subbtn' id=npResetCover title='恢复自动封面' style='display:none'>恢复自动</button>"
         "</div></div><input type=file id=npCoverFile accept='image/*' style='display:none'></div>";
    h += "<div class=npinfo>";
    h += "<div class=npkind id=npKind>正在播放</div>";
    h += "<div class=nptitleline><div class=nptit id=npTitle>未播放</div></div>";
    h += "<div style=\"display:flex;gap:8px;align-items:center;margin:6px 0 2px\">"
         "<button class=btn id=npAddQ title=\"把这一首加入播放队列（追加在末尾；不改正在播的那首）\" style=\"padding:3px 10px;font-size:11.5px\">\uff0b 加入队列</button>"
         "<span id=npAddQTip style=\"font-size:11px;color:var(--mut2)\"></span></div>";
    h += "<div class=npsub id=npSub></div>";
    h += "<div class=npnext id=npNextTrackHero style='display:none;font-size:12px;color:var(--mut2);margin-top:4px'></div>";
    // npMeta：元数据补全芯片 + 来源徽标（同排展示） + 当前 EQ/IR 芯片，由 renderNp 填充
    h += "<div class=npmline id=npBadgesRow><span id=npTrackSource style='display:contents'></span><span id=npMeta style='display:contents'></span></div>";
    h += "</div></div>";
    // 行2：歌词主视区（曲目信息已整合至右上角抽屉第三页签）
    h += "<div class=npbody id=npBody>";
    h += "<div class=nplyric2 id=npLyric><div class=npline>还没有在播放</div></div>";
    h += "</div>";
    // 音质监控完整移入数字音乐台；播放详情专注封面、歌词、资料与播放控制。
    // 行4：控制区（整页也要能操作，否则进来就必须退出）
    h += "<div class=npctl2>";
    h += "<div id=npWaveform></div><div class=npseek id=npSeek hidden><i id=npBar></i><input class=transportSeek id=npTransportSeek type=range min=0 max=1 step=any value=0 disabled dir=ltr aria-label='播放进度' aria-keyshortcuts='ArrowLeft ArrowRight Home End'></div>";
    // 261024-01 #3b ①：音量不再单独一行 —— 「时间 / 控制键 / 音量」同处一行（三列网格，中列恒居中）。
    h += "<div class=npctlrow>";
    h += "<div class=nptime><span class=tval id=npPos>0:00</span><span class=tsep id=npSep>/</span><span class=tval id=npDur>0:00</span></div>";
    h += "<div class=npkeys>";
    // 左组：循环方式 + 上一首。循环按钮直接把 #sRep 的值改掉并下发（唯一真相源，
    // 见 ui_script 的 cycleRep()——整页与底栏/设置页共用同一个值，不各存一份）。
    h += "<div class='grp l'>";
    // 同一个四态播放模式按钮（整页镜像；#npRep 与 #bRep 共用 applyRep，不各存一份状态）
    h += "<button class=k id=npRep title='播放模式' aria-label='播放模式' data-mode=0><span id=npIco>";
    h += "<svg width='18' height='18' viewBox='0 0 24 24' fill=none stroke='currentColor' stroke-width='2'>";
    h += "<path d='M4 9V7a2 2 0 012-2h11'/><path d='M14 2.5L17.5 5 14 7.5'/><path d='M20 15v2a2 2 0 01-2 2H7'/><path d='M10 21.5L6.5 19 10 16.5'/></svg></span>";
    h += "</button>";
    h += "<button class=k id=npPrev title='上一首'><svg width='18' height='18' viewBox='0 0 24 24' fill='currentColor'><path d='M6 5h2v14H6zM20 5v14l-11-7z'/></svg></button>";
    h += "</div>";
    h += "<button class='k big' id=npPlay title='暂停 / 继续'><svg width='16' height='16' viewBox='0 0 24 24' fill='currentColor'><path id='npIcP' d='M7 5h4v14H7zM13 5h4v14h-4z'/></svg></button>";
    h += "<div class='grp r'>";
    h += "<button class=k id=npNext title='下一首'><svg width='18' height='18' viewBox='0 0 24 24' fill='currentColor'><path d='M16 5h2v14h-2zM4 5v14l11-7z'/></svg></button>";
    h += "<button class=k id=npStop title='停止'><svg width='15' height='15' viewBox='0 0 24 24' fill='currentColor'><rect x='6' y='6' width='12' height='12' rx='2'/></svg></button>";
    h += "<button class='k fav-btn' id=npFavBtn title='收藏' style='display:none'><svg width=17 height=17 viewBox='0 0 24 24' fill=none stroke='currentColor' stroke-width=2><path d='M20.84 4.61a5.5 5.5 0 00-7.78 0L12 5.67l-1.06-1.06a5.5 5.5 0 00-7.78 7.78l1.06 1.06L12 21.23l7.78-7.78 1.06-1.06a5.5 5.5 0 000-7.78z'/></svg></button>";
    h += "</div>";   // .grp.r
    h += "</div>";   // .npkeys —— 音量必须和 npkeys 同级，才是"同一行"
    // 音量并入同一控制行（#3b ①）；合并静音与音量滑块弹出层
    h += "<div class='npvol rlVolumeControl' role=group aria-label='音量（dB）'>";
    h += "<button type=button class='ibtn npctl-ibtn desklyric-btn' id=npDeskLyric aria-label='桌面歌词' title='桌面歌词' aria-pressed=false><svg width=16 height=16 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.7><rect x='3' y='4' width='18' height='15' rx='3.5'/><text x='12' y='14.8' text-anchor='middle' font-size='9.5' font-weight='700' fill='currentColor' stroke='none'>词</text></svg></button>";
    h += "<button type=button id=npVolBtn class=rlVolTrig disabled aria-haspopup=dialog aria-expanded=false aria-controls=npVolPop aria-label='音量控制' title='点击打开音量滑块（滚轮微调 / 中键静音）'>"
         "<svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 aria-hidden=true><path d='M3 10v4h4l5 4V6L7 10H3z'/><path class=volSound d='M16.5 8.5a5 5 0 010 7'/><path class=volQuiet d='m16 9 6 6m0-6-6 6'/></svg>"
         "<span class=rlVolTrigText id=npVolBtnVal>0.0 dB</span></button>"
         "<div class=rlVolPop id=npVolPop role=dialog aria-label='音量调节' hidden>"
         "<div class=rlVolPopHead><input class=rlVolVal id=npVolKnobVal type=number min=-120 max=20 step=0.1 value=0 aria-label='音量（dB）'><span class=rlVolUnit>dB</span></div>"
         "<div class=rlVolSlider id=npVolSlider role=slider tabindex=0 aria-label='音量滑块' aria-valuemin=-120 aria-valuemax=20 aria-valuenow=0 aria-valuetext='0.0 dB'>"
         "<div class=rlVolRail><div class=rlVolZeroTick title='0 dB'></div><div class=rlVolFill id=npVolSliderFill></div><div class=rlVolThumb id=npVolSliderThumb></div></div></div>"
         "<div class=rlVolPopActions>"
         "<button type=button class=rlVolMute id=npVolFloor disabled aria-label='静音' aria-pressed=false title='静音'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 aria-hidden=true><path d='M3 10v4h4l5 4V6L7 10H3z'/><path class=volSound d='M16.5 8.5a5 5 0 010 7'/><path class=volQuiet d='m16 9 6 6m0-6-6 6'/></svg></button>"
         "<button type=button id=npVolZero class=rlVolZero disabled aria-label='音量归 0 dB' title='音量归 0 dB'><svg viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2 stroke-linecap=round stroke-linejoin=round aria-hidden=true><path d='M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8'/><path d='M3 3v5h5'/></svg></button>"
         "</div></div>"
         "<input id=npVol class=rlSrOnly type=range min=-120 max=20 step=0.1 value=0 disabled aria-label='音量（dB）'>";
    h += "<span class='vlab rlSrOnly' id=npVolLab>音量尚未读取</span><span id=npRawVolumeNotice class=rlRawVolumeNotice role=note hidden></span></div>";
    h += "</div>";   // .npctlrow
    h += "</div>";   // .npctl2
    // 关：.npgrid → #npPage
    h += "</div>";
    // 资料抽屉（#3b ③）：默认隐藏；点右侧标签才滑出。层级在 .npgrid 之上、#modal 之下。
    h += "<div class=npdrawerbg id=npDrawerBg></div>";
    h += "<aside class=npdrawer id=npDrawer>";
    h += "<div class=npdhead><span class=npdkicker id=npDrawerKind>资料</span>";
    h += "<div class=npdname id=npDrawerName></div>";
    h += "<span class=npdstat id=npDataStat></span>";
    h += "<button class=npdclose id=npDataClose title='关闭（Esc）'><svg width=14 height=14 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M18 6L6 18M6 6l12 12'/></svg></button>";
    h += "</div><div class=npdbody id=npDataBody></div></aside>";
    h += "</div>";

    h += "<div id=modal><div class=mcard><div class=mhead><b id=mtitle>信号链</b><span class=sp></span><button class=ibtn id=mclose><svg width=15 height=15 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><path d='M18 6L6 18M6 6l12 12'/></svg></button></div><div class=mbody id=mbody></div></div></div>";
    h += "<div class=toast id=toast></div></div>";
    // 2026-10-27（铁律 11 抓到的真 bug，影响所有升级用户）：
    // 原来是 <script src=/app.js>（无版本参数）。WebView2 复用同一份用户数据目录，
    // 它的 disk cache 会把 /app.js 缓存住 —— 后端明明换了新脚本（Cache-Control: no-store 也发了），
    // 页面却仍在跑旧代码：本轮「保存为歌单/清空队列」两个按钮因此**整个不出现**（连红底诊断样式都不出）。
    // 修法：URL 带版本号，升级后 URL 必变 ⟹ 必然重新拉取。--no-store 只是补充，不是主力。
    // 版本号 + **编译时间**：只带版本号不够 —— 开发期 version.h 长期不变（本轮实测 ?v=1.5.3
    // 与上一次完全相同 ⟹ WebView2 仍命中旧缓存，改动继续不生效）。带上 __DATE__/__TIME__
    // 后每次重新编译 URL 必变，保证「改了前端就一定看得到」，正式发版时版本号本身也会变。
    h += rta_ui_mobile_remote_html();
    h += "<script src=/app.js?v=";
    h += RLPLAYER_VERSION;
    h += "-";
    h += __DATE__;
    h += "-";
    h += __TIME__;
    h += "></script></body></html>";
    return h;
}

} // namespace rta::net
