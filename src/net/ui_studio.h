#pragma once
namespace rta::net {
inline const char* rta_ui_studio_css(){return R"STUDIO(
#rlStudio [hidden]{display:none!important}
#rlStudio[hidden],html[data-rl-mode=pro] #rlListenHome>.rlListenHeading,html[data-rl-mode=pro] #rlListenHome>.rlListenGrid,html[data-rl-mode=pro] #rlListenHome>#rlHomeShelf{display:none}
#rlStudio{--desk-wood:#181b22;--desk-panel:#1f242e;--desk-field:#13161d;--desk-line:#303746;--desk-brass:#d6b67c;--desk-text:#edf1f7;--desk-muted:#97a3b6;--rl-title:var(--desk-text);--rl-copy:#cbd2df;--rl-muted:var(--desk-muted);--rl-line:var(--desk-line);--rl-panel:var(--desk-panel);--rl-field:var(--desk-field);--rl-accent:var(--desk-brass);--rl-ink:#15171c;--rl-tint:#282e3b;color:var(--desk-text);background:var(--desk-wood);border:1px solid var(--desk-line);border-radius:10px;padding:18px 20px;text-align:start;container-type:inline-size;box-shadow:0 14px 30px #0002,inset 0 1px rgba(255,255,255,.04);transition:background-color .24s ease,color .2s ease,border-color .2s ease}
/* 2026-11-12：专业模式不再固定深棕 —— 白/浅蓝主题各自给出同材质的浅色台面，
   否则外壳是白的、中间一块深棕，割裂感就是用户说的「配色很突兀」。 */
html[data-rl-mode=pro][data-theme=light] #rlStudio{--desk-wood:#f4f6f9;--desk-panel:#ffffff;--desk-field:#eef1f6;--desk-line:#cdd5e0;--desk-brass:#8c6223;--desk-text:#1a2230;--desk-muted:#5a697d;--rl-ink:#ffffff;--rl-tint:#e6eaf0}
html[data-rl-mode=pro][data-theme=blue] #rlStudio{--desk-wood:#e9eff6;--desk-panel:#f7fafe;--desk-field:#edf3fa;--desk-line:#b8c7d9;--desk-brass:#2c5d82;--desk-text:#16293d;--desk-muted:#4c6680;--rl-ink:#ffffff;--rl-tint:#d5e2f0}
html[data-rl-mode=pro] #rlListenHome{padding-top:16px}#rlStudio *{box-sizing:border-box}#rlStudio button,#rlStudio select,#rlStudio input{font:inherit}#rlStudio button{cursor:pointer}#rlStudio button:disabled{opacity:.45;cursor:default}#rlStudio .btn{min-height:32px;padding:6px 12px;border-radius:4px;border:1px solid var(--desk-line);background:var(--desk-panel);color:var(--desk-text);font-size:12px;white-space:normal}#rlStudio .btn.pri{background:var(--desk-brass);color:var(--rl-ink,#15171c);border-color:var(--desk-brass)}
.digitalHeader,.digitalSectionHeading,.digitalCurrent,.digitalToolbar,.digitalSegmentTools,.digitalMonitorHeader{display:flex;align-items:center;gap:10px;justify-content:space-between}.digitalHeader{padding-bottom:12px}.digitalHeader h1{font:600 27px/1.2 var(--rl-serif,Georgia,serif);margin:0}.digitalHeader p{font-size:11px;color:var(--desk-muted);margin:4px 0 0}.digitalState{font:11px ui-monospace,Consolas,monospace;color:var(--desk-muted);display:flex;align-items:center;gap:7px}.digitalState:before{content:'';height:6px;width:6px;border-radius:50%;background:currentColor}.digitalState[data-state=running]{color:var(--desk-brass)}.digitalCurrent{justify-content:flex-start;padding:12px 0;border-top:1px solid var(--desk-line)}.digitalCover{height:48px;width:48px;flex:none;border-radius:4px;background:var(--desk-panel) center/cover;border:1px solid var(--desk-line)}.digitalTrack{min-width:0;flex:1}.digitalTrack h2{font:600 18px/1.3 var(--rl-serif,Georgia,serif);margin:0;overflow-wrap:anywhere}.digitalTrack p{font-size:11px;color:var(--desk-muted);margin:4px 0 0;overflow-wrap:anywhere}.digitalMessage{min-height:18px;color:var(--desk-muted);font-size:12px;line-height:1.5;margin:9px 0}.digitalMessage[data-error=true]{color:var(--rl-error,#ffbdad)}.digitalTopMessage{margin:0;max-width:50%;text-align:end}.digitalTopMessage:empty{display:none}.digitalFootnote{color:var(--desk-muted);font-size:11px;line-height:1.6;margin:8px 0}.rlRawVolumeNotice{font-size:11px;color:var(--desk-muted)}
#rlStudio #rlProPath{display:block;padding:0;margin:0 0 16px;background:var(--desk-field);border:1px solid var(--desk-line);border-radius:5px}#rlStudio #rlProPath .rlQueueHeading{padding:7px 11px;border-bottom:1px solid var(--desk-line)}#rlStudio .rlQueueHeading h2{font-size:12px;margin:0}#rlStudio .rlPathNodes{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:0;padding:0}#rlStudio .rlPathNode{margin:0;border:0;border-inline-end:1px solid var(--desk-line);padding:9px 11px;background:none}#rlStudio .rlPathNode:last-child{border:0}#rlStudio .rlPathNode small{display:block;font-size:10px;color:var(--desk-muted);margin-bottom:4px}#rlStudio .rlPathNode strong{font:600 13px/1.5 ui-monospace,Consolas,monospace;overflow-wrap:anywhere}.digitalSignalDetail{font-size:10px;color:var(--desk-muted);display:block;margin-top:4px;overflow-wrap:anywhere}.digitalSignalDetail:empty{display:none}
.digitalTabs{display:flex;gap:24px;border-bottom:1px solid var(--desk-line);margin-bottom:16px}.digitalTabs button{background:none;border:0;border-bottom:3px solid transparent;color:var(--desk-muted);padding:10px 2px 11px;font:600 15px/1.2 var(--rl-serif,Georgia,serif)}.digitalTabs button[aria-selected=true]{color:var(--desk-brass);border-bottom-color:var(--desk-brass)}.digitalPanel[hidden]{display:none}.digitalSectionHeading{margin:0 0 8px}.digitalSectionHeading h2{font:600 16px/1.3 var(--rl-serif,Georgia,serif);margin:0}.digitalCompareReading{font-size:11px;color:var(--desk-muted)}.digitalSlots{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:9px;margin:0 0 16px}.digitalSlot{display:grid;grid-template-columns:minmax(0,1fr) auto;align-items:center;gap:8px;min-width:0;padding:10px 11px;border:1px solid var(--desk-line);border-radius:5px;background:var(--desk-field);color:var(--desk-text)}.digitalSlot[aria-current=true]{border-color:var(--desk-brass);box-shadow:inset 0 2px var(--desk-brass);background:var(--desk-field)}.digitalSlotSelect{display:grid;grid-template-columns:28px minmax(0,1fr);gap:3px 8px;text-align:start;min-width:0;padding:0;border:0;background:none;color:inherit;font:inherit;cursor:pointer}.digitalSlotCode{grid-row:span 3;color:var(--desk-brass);font:600 24px/1.1 Georgia,serif;align-self:center}.digitalSlotName{font-size:13px;min-width:0;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}.digitalSlotName input{width:100%;min-width:0;padding:2px 3px;background:var(--desk-field);border:1px solid var(--desk-brass);color:var(--desk-text)}.digitalSlotSettings{font:10px/1.5 ui-monospace,Consolas,monospace;color:var(--desk-muted);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.digitalSlotState{font-size:10px;color:var(--desk-brass)}
.rlSlotKnob{position:relative;width:48px;height:48px;flex:0 0 48px;cursor:ns-resize;touch-action:none;border-radius:50%;outline:none;user-select:none}.rlSlotKnob::before{content:'';position:absolute;inset:2px;border-radius:50%;background:var(--desk-panel);border:1px solid var(--desk-line)}.rlSlotKnob:focus-visible{outline:2px solid var(--desk-brass);outline-offset:2px}.rlSlotKnob svg{position:relative;z-index:1;display:block;width:48px;height:48px;overflow:visible}.rlSlotKnob .rlVolTrack{fill:none;stroke:var(--desk-line);stroke-width:4;stroke-linecap:round;opacity:.7}.rlSlotKnob .rlVolArc{fill:none;stroke:var(--desk-brass);stroke-width:4;stroke-linecap:round}.rlSlotKnob .rlVolCap{fill:var(--desk-field);stroke:var(--desk-line);stroke-width:1}.rlSlotKnob .rlVolCenter{position:absolute;z-index:3;left:50%;top:50%;transform:translate(-50%,-50%);width:34px;height:12px;pointer-events:auto}.rlSlotKnob .rlVolVal{display:block;width:34px;min-width:34px;height:12px;padding:0;border:0;background:transparent;color:var(--desk-text);font-family:ui-monospace,Consolas,monospace;font-size:9.5px;line-height:12px;font-weight:700;text-align:center;font-variant-numeric:tabular-nums;cursor:text}.rlSlotKnob .rlVolVal::-webkit-inner-spin-button,.rlSlotKnob .rlVolVal::-webkit-outer-spin-button{-webkit-appearance:none;margin:0}.rlSlotKnob .rlVolVal:focus{outline:1px solid var(--desk-brass);outline-offset:1px;border-radius:3px}.rlSlotKnob .rlVolUnit{position:absolute;left:50%;top:calc(100% + 1px);transform:translateX(-50%);font-size:7px;line-height:1;letter-spacing:.04em;color:var(--desk-muted);pointer-events:none}.rlSlotKnob[data-locked=true]{opacity:.45;cursor:default}.rlSlotKnob svg,.rlSlotKnob svg *{shape-rendering:geometricPrecision;transition:none!important}
.digitalRack{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));border:1px solid var(--desk-line);border-radius:5px;overflow:hidden}.digitalModule{padding:15px;min-width:0;background:var(--desk-panel);border-inline-end:1px solid var(--desk-line)}.digitalModule:last-child{border:0}.digitalModule>header{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-bottom:12px}.digitalModule h2{font:600 16px/1.3 var(--rl-serif,Georgia,serif);margin:0}.digitalFields{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}.digitalField{display:flex;flex-direction:column;gap:5px;min-width:0;font-size:11px;color:var(--desk-muted)}.digitalField.wide{grid-column:1/-1}.digitalField select,.digitalField input,.digitalQuickEq select,.digitalSegmentTools input{width:100%;min-width:0;padding:7px 8px;border:1px solid var(--desk-line);background:var(--desk-field);color:var(--desk-text);border-radius:3px;min-height:33px;font-size:12px}.digitalCheck{display:flex;align-items:center;gap:7px;color:var(--desk-text);font-size:12px}.digitalCheck.wide{grid-column:1/-1}.digitalCheck input{width:15px;height:15px;accent-color:var(--desk-brass)}.digitalReading{color:var(--desk-muted);font-size:10px;margin:11px 0 0;line-height:1.6;overflow-wrap:anywhere}.digitalTag{font-size:10px;color:var(--desk-brass)}.digitalQuickEqInOutput{margin-top:10px;padding-top:10px;border-top:1px solid var(--desk-line);display:flex;flex-direction:column;gap:6px}.digitalQuickEqRow{display:flex;align-items:center;gap:8px;flex-wrap:wrap}.digitalQuickEqRow select{flex:1;min-width:120px;padding:6px 8px;border:1px solid var(--desk-line);background:var(--desk-field);color:var(--desk-text);border-radius:3px;min-height:32px;font-size:12px}.digitalQuickEqMeta{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}.digitalSegment{margin-top:18px;padding-top:14px;border-top:1px solid var(--desk-line)}.digitalSegmentTools{flex-wrap:wrap;font-size:11px;color:var(--desk-muted)}.digitalSegmentTools label{display:flex;align-items:center;gap:7px}.digitalSegmentTools input[type=number]{width:93px;min-height:29px;font:11px ui-monospace,Consolas,monospace}.digitalSegmentTools output{font:12px ui-monospace,Consolas,monospace;color:var(--desk-brass)}.digitalWaveform{min-height:96px;margin:10px 0;background:var(--desk-field);border:1px solid var(--desk-line);border-radius:5px;overflow:hidden}
/* 2026-11-12：同曲片段重做 —— 不再是一个 96px 的空黑盒；波形铺在浅色/木色台面上，空态也有说明。 */
.rlSegQuick{display:flex;align-items:center;gap:8px;flex-wrap:wrap}.rlSegTitleWrap{display:flex;align-items:center;gap:10px;flex-wrap:wrap}.rlSegTimeBadge{font:600 12.5px/1.2 ui-monospace,Consolas,monospace;color:var(--desk-brass);background:var(--desk-field);border:1px solid var(--desk-line);border-radius:4px;padding:3px 9px;letter-spacing:.02em}.rlSegAct{min-height:28px!important;padding:4px 10px!important;font-size:11.5px!important;display:inline-flex;align-items:center;gap:5px}.rlSegLoopPill{min-height:28px!important;padding:4px 10px!important;font-size:11.5px!important;display:inline-flex;align-items:center;gap:6px;cursor:pointer;user-select:none}.rlSegLoopPill input{width:14px;height:14px;margin:0;accent-color:var(--desk-brass)}.rlSegLoopPill:has(input:checked){border-color:var(--desk-brass);background:var(--rl-tint);color:var(--desk-brass)}.rlSegList{display:flex;flex-wrap:wrap;gap:7px;margin-top:8px}.rlSegChip{display:inline-flex;align-items:center;border:1px solid var(--desk-line);background:var(--desk-field);border-radius:6px;overflow:hidden;transition:border-color .15s,background .15s}.rlSegChip.active{border-color:var(--desk-brass);background:var(--rl-tint)}.rlSegChipLoad{border:0;background:none;color:var(--desk-text);padding:5px 9px;font-size:11.5px;display:inline-flex;align-items:center;gap:6px}.rlSegChipLoad strong{color:var(--desk-brass);font-weight:600}.rlSegChipLoad span{font:11px ui-monospace,Consolas,monospace;color:var(--desk-muted)}.rlSegChipDel{border:0;border-inline-start:1px solid var(--desk-line);background:none;color:var(--desk-muted);padding:5px 7px;font-size:12px;line-height:1}.rlSegChipDel:hover{color:var(--rl-error,#ffbdad);background:rgba(255,255,255,.04)}.rlSegWaveWrap{position:relative;margin:10px 0 4px}
.rlSegWave{min-height:0;margin:0;background:transparent;border:0;border-radius:0;overflow:visible}
.rlSegWave .rlWavePlot{height:78px;background:var(--desk-field);border:1px solid var(--desk-line);border-radius:5px}
.rlSegWave .rlWaveMeta{margin-top:6px;font-size:11px}
.rlSegWave .rlWaveRange{display:none!important}
.rlSegHint{font-size:11px;line-height:1.5;color:var(--desk-muted);margin:6px 0 0}
.rlSegHint[data-error=true]{color:var(--rl-error,#ffbdad)}
.digitalAdvanced{box-sizing:border-box;position:fixed;inset:0;margin:auto;max-width:820px;width:calc(100vw - 36px);max-height:calc(100dvh - 36px);overflow:auto;background:var(--desk-wood,#29241d);color:var(--desk-text,#f1e6cf);border:1px solid var(--desk-line,#66543b);border-radius:8px;padding:20px;box-shadow:0 22px 80px #0008}.digitalAdvanced::backdrop{background:#100e0bc9}.digitalAdvanced header{display:flex;align-items:center;justify-content:space-between;gap:15px;margin-bottom:15px}.digitalAdvanced h2{font:600 22px var(--rl-serif,Georgia,serif);margin:0}.digitalAdvGroups{display:flex;flex-direction:column;gap:12px}.digitalAdvGroup{border:1px solid var(--desk-line);border-radius:6px;padding:12px 14px;background:var(--desk-panel)}.digitalAdvGroupHead{display:flex;align-items:baseline;justify-content:space-between;gap:10px;flex-wrap:wrap;margin:0 0 10px;padding-bottom:7px;border-bottom:1px solid var(--desk-line)}.digitalAdvGroupHead h3{margin:0;font:600 13px/1.3 var(--rl-serif,Georgia,serif);color:var(--desk-brass)}.digitalAdvGroupHead small{font-size:10px;color:var(--desk-muted)}.digitalAdvanced .digitalFields{grid-template-columns:repeat(2,minmax(0,1fr));gap:10px 12px}.digitalAdvanced .digitalField small{font-size:10px;line-height:1.5}.digitalAdvanced .digitalField.check{flex-direction:row;align-items:center;flex-wrap:wrap;gap:5px 8px;padding:4px 0}.digitalAdvanced .digitalField.check>span{order:1;font-size:12px;color:var(--desk-text)}.digitalAdvanced .digitalField.check>input[type=checkbox]{order:0;margin:0}.digitalAdvanced .digitalField.check>small{order:2;flex-basis:100%;margin-top:0}.digitalAdvanced input[type=checkbox]{width:16px;min-height:16px;align-self:flex-start;accent-color:var(--desk-brass)}.digitalAdvanced footer{display:flex;justify-content:space-between;align-items:center;border-top:1px solid var(--desk-line);padding-top:12px;margin-top:16px;font-size:11px;color:var(--desk-muted)}#rlStudio :focus-visible{outline:2px solid var(--desk-brass);outline-offset:3px}.digitalMonitorHeader{margin-bottom:12px;align-items:flex-start}.digitalMonitorHeader h2{font:600 20px/1.3 var(--rl-serif,Georgia,serif);margin:0}.digitalMonitorHeader p{margin:4px 0;font-size:12px;color:var(--desk-muted)}
@container(max-width:850px){.digitalRack{grid-template-columns:1fr 1fr}.digitalModule:nth-child(2){border:0}.digitalModule:last-child{grid-column:1/-1;border-top:1px solid var(--desk-line)}.digitalSlots{gap:6px}.digitalSlot{padding:9px 8px;gap:6px}.digitalSlotSelect{grid-template-columns:22px minmax(0,1fr)}.digitalSlotCode{font-size:20px}.rlSlotKnob{width:42px;height:42px;flex-basis:42px}.rlSlotKnob svg{width:42px;height:42px}.rlSlotKnob .rlVolCenter{width:30px}.rlSlotKnob .rlVolVal{width:30px;min-width:30px;font-size:8.5px}.digitalQuickEq{flex-wrap:wrap}}
@container(max-width:530px){.digitalRack{grid-template-columns:1fr}.digitalModule{border:0;border-bottom:1px solid var(--desk-line)}.digitalModule:last-child{border:0}.digitalSlots{grid-template-columns:repeat(2,minmax(0,1fr))}.digitalTabs{gap:17px}.digitalTabs button{font-size:13px}.digitalTopMessage{max-width:100%;text-align:start}.digitalHeader{flex-wrap:wrap}.digitalQuickEq label{flex-basis:100%}.digitalQuickEq select{margin:7px 0 0;max-width:none}.digitalCurrent{flex-wrap:wrap}.digitalTrack{min-width:130px}#rlStudio .rlPathNodes{grid-template-columns:1fr}#rlStudio .rlPathNode{border:0;border-bottom:1px solid var(--desk-line)}.digitalAdvanced .digitalFields{grid-template-columns:1fr}}
@container(max-width:350px){.digitalSlots{grid-template-columns:1fr}}
@media(forced-colors:active){.digitalSlot[aria-current=true],.digitalTabs button[aria-selected=true]{outline:2px solid Highlight}}
)STUDIO";}
inline const char* rta_ui_studio_js(){return R"STUDIO(
var RL_STUDIO={pending:false,switching:false,instantSelect:false,selected:'A',frame:null,subscribed:false,tab:'ab',draft:{},inflight:{},editVersion:0,timer:0,waveform:null,range:{start:0,end:0},rangeFile:'',rangeIdentity:'',rangeVersion:0,rename:null};
function rlStudioEnabled(value){return value===true||String(value)==='1';}
function rlStudioCurrent(){return typeof rlConsole!=='undefined'?rlConsole.state:null;}
function rlStudioOption(value,label){return '<option value="'+esc(value)+'">'+esc(t(label))+'</option>';}
function rlStudioField(id,label,options,wide,key){return '<label class="digitalField'+(wide?' wide':'')+'"><span>'+esc(t(label))+'</span><select id="'+id+'"'+(key?' data-studio-key="'+key+'"':'')+'>'+options+'</select></label>';}
// 2026-11-12：DSD 调制模块也把 SDM Oversampling 1x/Nx 放到外面 —— 与 PCM 滤波的 1x/Nx 同构，
// 不再只藏在「高级」对话框里。留空 = 跟随 PCM 同名滤波。
function rlStudioSdmFilterOptions(sourceId,label){var src=D(sourceId),extra=sourceId==='sFilt'?'<option value="direct">'+esc(t('原音直通'))+'</option>':'';return '<option value="">'+esc(t(label))+'</option>'+extra+(src?src.innerHTML:'');}
var RL_STUDIO_ADVANCED={
 pcm:[
  {title:'滤波器覆盖',hint:'仅在需要覆盖所选滤波器默认设计时调整',fields:[
   ['phase','相位','select',[['','跟随滤波器预设'],['linear','线性相位'],['minimum','最小相位'],['intermediate','混合相位']],'强制相位会覆盖所选滤波器的相位。'],
   ['taps','原型抽头数','number',[0,2097152,1024],'0 使用预设自动长度。'],
   ['atten','阻带衰减 · dB','number',[0,300,1],'0 使用预设；实际衰减仍取决于抽头数。'],
   ['transition','过渡带占比','number',[0,.45,.005],'0 使用预设；0.04 表示 4%。']
  ]},
  {title:'峰值保护',hint:'防止插值过载削波',fields:[
   ['isp','过采样峰值保护','check',null,'插值峰值超满幅时预衰减。']
  ]},
  {title:'耳机交叉馈送',hint:'模拟音箱声场，缓解耳机头中效应',id:'crossfeed',fields:[
   ['crossfeed','启用耳机交叉馈送','check',null,'耳机交叉馈送会改变声像和频响；默认关闭。'],
   ['crossfeed_freq','交叉馈送截止频率（Hz）','number',[300,1200,10],'低于此频段的信号会少量送入另一声道。'],
   ['crossfeed_level','交叉声道衰减（dB）','number',[3,15,.5],'值越大效果越轻；12 dB 轻度，6 dB 标准。']
  ]},
  {title:'录音噪声清理',hint:'只在 PCM 域处理，会改变样本',id:'cleanup',fields:[
   ['cleanup','启用录音噪声清理','check',null,'开启后按估计或手动噪声底清理底噪。'],
   ['cleanup_auto','自动估计噪声底','check',null,'证据不足时不降噪。'],
   ['cleanup_strength','清理强度','number',[0,1,.05],'0 至 1，较大值可能影响微弱细节。'],
   ['cleanup_noise_db','手动噪声底 · dBFS','number',[-120,-60,.1],'仅手动模式使用。']
  ]}
 ],
 sdm:[
  {title:'DSD 直通',hint:'同速率 DSD 源逐位直通开关',fields:[
   ['directsdm','同速率 DSD 尝试直通','check',null,'需源与目标同速率、音量 0 dB、无 EQ 或卷积等处理。']
  ]},
  {title:'SDM 调制器调参',hint:'控制 1-bit 噪声整形与稳定边界',fields:[
   ['modcut','噪声整形拐点 · kHz','number',[0,200,5],'0 使用默认 100 kHz；非 EC 仅允许 0 或 100 至 200 kHz。'],
   ['moddith','调制器抖动 · LSB','number',[-1,1,.001],'-1 使用默认值。'],
   ['oobgain','带外增益','number',[0,20,.01],'0 跟随调制器默认值；实际稳定性以信号链为准。'],
   ['ahmbits','AHM 位数','select',[[6,'6 bit'],[8,'8 bit']],'实时 DSD 仍是 1 bit；多电平由离线工具导出。']
  ]},
  {title:'DSD 源文件转 PCM',hint:'仅在 DSD 源以 PCM 或重新调制路径播放时生效',fields:[
   ['dsdkind','DSD 源抽取器','select',[['fir','FIR · Kaiser'],['iir','IIR · Butterworth'],['cic','CIC · 6 级']],'用于 DSD 源转 PCM；直通时跳过。'],
   ['dsdconv','DSD 源转换通带','select',[['narrow','narrow · 20 kHz'],['wide','wide · 30 kHz'],['xfi','XFi · 40 kHz']],'通带越宽，需要的抽头越多。'],
   ['dsd2stage','DSD 两段抽取','check',null,'使用两段方式完成 DSD 源抽取。']
  ]}
 ],
 output:[
  {title:'格式与采样率',hint:'采样率族策略、位深、声道布局与缓冲',fields:[
   ['rateFamilyPolicy','采样率族策略','select',[['prefer','同族优先（默认）'],['strict','严格同族'],['compatible','兼容转换（允许跨族）']],'同族优先只自动选择源采样率同族；严格同族拒绝手动跨族；兼容允许无同族时跨族回退。'],
   ['bits','PCM 输出位深','select',[[0,'自动'],[16,'16 bit'],[24,'24 bit'],[32,'32 bit']],'DSD 输出恒为 1 bit。'],
   ['channels','输出声道数','select',[[0,'跟随源'],[1,'1'],[2,'2'],[6,'5.1 · 6'],[8,'7.1 · 8']],'与硬件布局对应。'],
   ['buffer','输出缓冲（毫秒）','number',[10,2000,10],'较小延迟更低但更易欠载，通常 100 ms。']
  ]},
  {title:'响度与音量归一',hint:'等响度补偿与 ReplayGain 标签增益',fields:[
   ['loudness','启用响度补偿','check',null,'低音量时补偿听感。'],
   ['rgmode','ReplayGain','select',[['off','关闭'],['track','按单曲'],['album','按专辑']],'使用文件里的响度标签。'],
   ['rgclip','ReplayGain 防削波','check',null,'按峰值标签限制增益。']
  ]},
  {title:'声道微调与房间校正',hint:'多声道增益微调、外部 EQ 与 IR 卷积',fields:[
   ['trim','各声道增益 · dB','text',null,'按声道顺序填写 8 个值，以英文逗号分隔，例如 0,0,0,0,0,0,0,0。'],
   ['eq','外部 EQ 文件','text',null,'保留已有外部校正文件；导入耳机 EQ 使用调音台。'],
   ['ir','卷积文件','text',null,'本机 IR 文件完整路径。'],
   ['irgpu','GPU 卷积','check',null,'设备支持时使用 GPU。'],
   ['roomcorrauto','自动应用房间校正','check',null,'仅布局匹配时应用已有校正集。']
  ]}
 ]
};
function rlInstallStudio(){
 var home=D('rlListenHome'),path=D('rlProPath');if(!home||!path||D('rlStudio'))return;
 var studio=document.createElement('section');studio.id='rlStudio';studio.hidden=true;studio.setAttribute('aria-labelledby','rlStudioHeading');
 studio.innerHTML='<header class=digitalHeader><div><h1 id=rlStudioHeading>数字音乐台</h1><p>细调每一组声音，随时对比同一片段</p></div><p class="digitalMessage digitalTopMessage" id=rlStudioMessage role=status aria-live=polite></p><span class=digitalState id=rlStudioState></span></header>'
 +'<div class=digitalCurrent><div class=digitalCover id=rlStudioCover aria-hidden=true></div><div class=digitalTrack><h2 id=rlStudioTrack></h2><p id=rlStudioMeta></p></div></div><p class=digitalFootnote id=rlStudioRawVolumeNotice hidden></p><div id=rlStudioSignalHost></div>'
 +'<nav class=digitalTabs role=tablist aria-label="数字音乐台"><button id=rlStudioTab_ab type=button role=tab aria-selected=true aria-controls=rlStudioPanel_ab data-studio-tab=ab>播放台</button><button id=rlStudioTab_eq type=button role=tab aria-selected=false aria-controls=rlStudioPanel_eq data-studio-tab=eq tabindex=-1>EQ 调音台</button><button id=rlStudioTab_monitor type=button role=tab aria-selected=false aria-controls=rlStudioPanel_monitor data-studio-tab=monitor tabindex=-1>音质监控</button></nav>'
 +'<section id=rlStudioPanel_ab class=digitalPanel role=tabpanel aria-labelledby=rlStudioTab_ab><header class=digitalSectionHeading><h2>四组独立调音</h2><span class=digitalCompareReading id=rlStudioCompareState>正在读取当前组…</span></header><div class=digitalSlots id=rlStudioSlots></div>'
 +'<div class=digitalRack><section class=digitalModule data-studio-group=filter><header><h2>PCM 滤波</h2><span style="display:flex;gap:6px"><button class=btn type=button data-filter-browse=filter>滤波器详情</button><button class=btn type=button data-studio-advanced=pcm>高级</button></span></header><div class=digitalFields>'
 +rlStudioField('rlStudioFilter1','1x 音源滤波','',true,'filter')+rlStudioField('rlStudioFilterNx','Nx 音源滤波','',true,'filterNx')+rlStudioField('rlStudioTwoStage','两段升频','',false,'twostage')+rlStudioField('rlStudioShaper','PCM 抖动 / 噪声整形','',false,'shaper')+rlStudioField('rlStudioDacBits','DAC 有效位深',rlStudioOption(0,'自动（跟随输出容器）')+Array.from({length:25},function(_,i){return rlStudioOption(i+8,(i+8)+' bit');}).join(''),false,'dacbits')+'</div><p class=digitalReading id=rlStudioReading_filter></p></section>'
 +'<section class=digitalModule data-studio-group=dsd><header><h2>DSD 调制</h2><button class=btn type=button data-studio-advanced=sdm>高级</button></header><div class=digitalFields>'
 +rlStudioField('rlStudioSdmFilter1','SDM 1x 滤波',rlStudioSdmFilterOptions('sFilt','跟随 PCM 1x'),true,'sdmfilt')+rlStudioField('rlStudioSdmFilterNx','SDM Nx 滤波',rlStudioSdmFilterOptions('sFiltNx','跟随 PCM Nx'),true,'sdmfiltnx')+rlStudioField('rlStudioModFamily','调制器族',[['dsd','DSD 标准'],['chebyshev','Chebyshev'],['ec','EC'],['ahm','AHM']].map(function(p){return rlStudioOption(p[0],p[1]);}).join(''),false,'modfamily')+rlStudioField('rlStudioModOrder','请求阶数',rlStudioOption(5,'5 阶')+rlStudioOption(7,'7 阶'),false,'modorder')+'</div><p class=digitalReading id=rlStudioReading_dsd></p></section>'
 +'<section class=digitalModule data-studio-group=output><header><h2>输出规格</h2><button class=btn type=button data-studio-advanced=output>高级</button></header><div class=digitalFields>'+rlStudioField('rlStudioRouteBackend','输出后端',[['wasapi','WASAPI 独占'],['wasapi-shared','WASAPI 共享'],['asio','ASIO'],['null','Null 不出声']].map(function(p){return rlStudioOption(p[0],p[1]);}).join(''),false,'backend')+rlStudioField('rlStudioOutputMode','输出格式',rlStudioOption('pcm','PCM')+rlStudioOption('dop','DSD · DoP')+rlStudioOption('native','DSD · Native'),false,'outputMode')+rlStudioField('rlStudioRouteDevice','输出设备','',true,'device')+rlStudioField('rlStudioPcmRate','PCM 采样率','',true,'rate')+rlStudioField('rlStudioDsdRate','DSD 倍率',[64,128,256,512,1024].map(function(n){return rlStudioOption(n,'DSD'+n);}).join(''),true,'dsdRate')+'</div>'
 +'<div class=digitalQuickEqInOutput><label class="digitalField wide" for=rlStudioQuickEq><span>加载 EQ（16 组候选）</span><div class=digitalQuickEqRow><select id=rlStudioQuickEq aria-label="加载已保存的均衡"></select><button class=btn type=button data-studio-tab=eq>打开调音台</button></div></label></div>'
 +'</section></div>'
 +'<section class=digitalSegment id=rlStudioSegment><header class=digitalSectionHeading><div class=rlSegTitleWrap><h2>同曲片段</h2><output id=rlStudioRangeReadout class=rlSegTimeBadge>—</output></div><div class=rlSegQuick><button class="btn rlSegAct" type=button id=rlStudioSetStart title="将当前播放位置设为起点">标记开始</button><button class="btn rlSegAct" type=button id=rlStudioSetEnd title="将当前播放位置设为终点并应用片段">标记结束</button><label class="btn rlSegLoopPill" for=rlStudioLoop><input type=checkbox id=rlStudioLoop><span>循环播放</span></label><button class="btn pri rlSegAct" type=button id=rlStudioSegSave title="保存当前起点与终点为段落书签">＋ 保存段落</button><button class="btn rlSegAct" type=button id=rlStudioSegClear>清除</button></div></header><div class=rlSegWaveWrap><div id=rlStudioWaveform class="digitalWaveform rlSegWave"></div></div><div id=rlStudioSegList class=rlSegList hidden></div><div class=digitalSegmentTools hidden><label>起点 · 秒<input id=rlStudioRangeStart type=number min=0 step=.01></label><label>终点 · 秒<input id=rlStudioRangeEnd type=number min=0 step=.01></label></div><p class=rlSegHint id=rlStudioRangeState hidden></p></section></section>'
 +'<section id=rlStudioPanel_eq class=digitalPanel role=tabpanel aria-labelledby=rlStudioTab_eq hidden>'+(typeof rlEqConsoleHTML==='function'?rlEqConsoleHTML():'')+'</section>'
 +'<section id=rlStudioPanel_monitor class=digitalPanel role=tabpanel aria-labelledby=rlStudioTab_monitor hidden><header class=digitalMonitorHeader><div><h2 id=rlStudioMonitorTrack></h2><p id=rlStudioMonitorMeta></p></div><span class=digitalTag>当前曲目</span></header>'+(typeof rlStudioMonitorHTML==='function'?rlStudioMonitorHTML():'')+'</section>';
 home.appendChild(studio);D('rlStudioSignalHost').appendChild(path);
 ['rlStudioSource','rlStudioFilter','rlStudioOutput'].forEach(function(id,index){var node=path.querySelectorAll('.rlPathNode')[index];if(node&&!D(id)){var span=document.createElement('span');span.id=id;span.className='digitalSignalDetail';node.appendChild(span);}});
 studio.addEventListener('change',rlStudioEdit);studio.addEventListener('input',function(e){if(e.target.matches('input[data-studio-key]'))rlStudioEdit(e);});
 studio.addEventListener('click',rlStudioClick);studio.addEventListener('dblclick',function(e){clearTimeout(RL_STUDIO.nameTimer);var name=e.target.closest('[data-slot-name]');if(name)rlStudioRename(name.dataset.slotName);});
 studio.querySelector('.digitalTabs').addEventListener('keydown',function(e){if(e.key!=='ArrowLeft'&&e.key!=='ArrowRight')return;e.preventDefault();var tabs=['ab','eq','monitor'],i=tabs.indexOf(RL_STUDIO.tab);rlStudioTab(tabs[(i+(e.key==='ArrowRight'?1:2))%3]);D('rlStudioTab_'+RL_STUDIO.tab).focus();});
 D('rlStudioSetStart').onclick=function(){rlStudioSetBoundary('start');};D('rlStudioSetEnd').onclick=function(){rlStudioSetBoundary('end');};
 if(D('rlStudioSegSave'))D('rlStudioSegSave').onclick=function(){rlStudioSegSaveCurrent();};
 ['rlStudioRangeStart','rlStudioRangeEnd'].forEach(function(id){D(id).onchange=function(){rlStudioRangeChange(Number(D('rlStudioRangeStart').value),Number(D('rlStudioRangeEnd').value),true,true);};});
 D('rlStudioLoop').onchange=function(){rlStudioRangeChange(Number(D('rlStudioRangeStart').value),Number(D('rlStudioRangeEnd').value),true,false);};
 D('rlStudioSegClear').onclick=function(){rlStudioClearRange();};
 if(D('rlStudioSegList'))D('rlStudioSegList').onclick=function(e){
  var del=e.target.closest('[data-seg-del]');
  if(del){rlStudioSegRemove(del.dataset.segDel);return;}
  var load=e.target.closest('[data-seg-id]');
  if(load)rlStudioSegApplyBookmark(load.dataset.segId);
 };
 rlStudioSubscribe();if(typeof rlAttachEqConsole==='function')rlAttachEqConsole();if(typeof rlAttachStudioMonitor==='function')rlAttachStudioMonitor();applyI18n(studio);
 Promise.all([rlCompare.refresh(),rlConsole.refresh()]).then(function(){RL_STUDIO.selected=rlCompare.activeId;rlStudioSync();}).catch(function(e){rlStudioSay(e.message,true);});rlStudioSync();
}
function rlAttachStudio(){return rlInstallStudio();}
function rlStudioSubscribe(){if(RL_STUDIO.subscribed)return;rlConsole.subscribe(rlStudioSync);rlCompare.subscribe(rlStudioSync);RL_STUDIO.subscribed=true;}
function rlStudioSay(message,error){var e=D('rlStudioMessage');if(e){e.textContent=t(message||'');e.dataset.error=String(!!error);}}
function rlStudioTab(tab){if(!['ab','eq','monitor'].includes(tab))return;RL_STUDIO.tab=tab;['ab','eq','monitor'].forEach(function(id){D('rlStudioPanel_'+id).hidden=id!==tab;var b=D('rlStudioTab_'+id);b.setAttribute('aria-selected',String(id===tab));b.tabIndex=id===tab?0:-1;});if(tab==='eq'&&typeof rlEqRefresh==='function')rlEqRefresh();if(tab==='monitor'&&typeof rlPaintStudioMonitor==='function')rlPaintStudioMonitor(RL_STUDIO.frame);if(tab==='ab')rlStudioWave();}
function rlOpenStudioModule(group){if(!D('rlStudio'))rlInstallStudio();if(group==='eq'){rlStudioTab('eq');return;}rlStudioTab('ab');if(group==='pcm'||group==='sdm'||group==='output')rlStudioAdvanced(group);}
function rlStudioClick(e){var b=e.target.closest('button');if(!b)return;if(b.dataset.shaperHelp){rlOpenShaperInfo();return;}if(b.dataset.filterBrowse){rlFilterBrowserOpen(b.dataset.filterBrowse);return;}if(b.dataset.studioTab)rlStudioTab(b.dataset.studioTab);if(b.dataset.studioSlot&&!e.target.closest('[data-slot-name] input')){var name=e.target.closest('[data-slot-name]');if(name){clearTimeout(RL_STUDIO.nameTimer);RL_STUDIO.nameTimer=setTimeout(function(){rlStudioSelect(b.dataset.studioSlot);},280);}else rlStudioSelect(b.dataset.studioSlot);}if(b.dataset.studioAdvanced)rlStudioAdvanced(b.dataset.studioAdvanced);}
function rlStudioRun(action,message){
 RL_STUDIO.pending=true;rlStudioSay('应用中…');rlStudioSync();
 return rlWorkbenchQueue.run(action).then(function(result){rlStudioSay(message||'已自动保存并应用');return result;}).catch(function(e){rlStudioSay(e.message||'应用失败，已保留原配置',true);throw e;}).finally(function(){RL_STUDIO.pending=rlWorkbenchQueue.pending>0;rlStudioSync();});
}
function rlStudioEdit(e){if(RL_STUDIO.switching)return;var field=e.target,key=field.dataset.studioKey;if(!key||field.disabled)return;
 var value=field.type==='checkbox'?(field.checked?'1':'0'):field.value;
 if(field.type==='number'&&(!field.checkValidity()||!Number.isFinite(Number(value)))){rlStudioSay('请输入范围内的有效数值',true);return;}
 if(key==='outputMode'||key==='dsdRate'){var mode=D('rlStudioOutputMode').value;RL_STUDIO.draft.dsd=mode==='pcm'?'0':D('rlStudioDsdRate').value;RL_STUDIO.draft.dsdnative=mode==='native'?'1':'0';}
 else if(key==='backend'){RL_STUDIO.draft.backend=value;RL_STUDIO.draft.device='';rlStudioRefreshRouteDevices(value,'');}
 else if(key==='filter'&&value==='direct'){
  RL_STUDIO.draft.filter='direct';RL_STUDIO.draft.filterNx='';RL_STUDIO.draft.rate='src';RL_STUDIO.draft.shaper='none';
  if(D('rlStudioFilterNx'))D('rlStudioFilterNx').value='';
  if(D('rlStudioPcmRate'))D('rlStudioPcmRate').value='src';
  if(D('rlStudioShaper'))D('rlStudioShaper').value='none';
 }
 else if(key==='sdmfilt'&&value==='direct'){
  RL_STUDIO.draft.sdmfilt='direct';RL_STUDIO.draft.sdmfiltnx='';RL_STUDIO.draft.directsdm='1';
  if(D('rlStudioSdmFilterNx'))D('rlStudioSdmFilterNx').value='';
 }
 else if(key==='rate'&&value!=='src'&&D('rlStudioFilter1')&&D('rlStudioFilter1').value==='direct'){
  RL_STUDIO.draft.rate=value;RL_STUDIO.draft.filter='';
  D('rlStudioFilter1').value='';
 }
 else RL_STUDIO.draft[key]=value;
 RL_STUDIO.editVersion++;rlStudioOutputVisibility();if(key.indexOf('cleanup')===0)rlStudioSync();rlStudioSay('正在自动保存…');clearTimeout(RL_STUDIO.timer);RL_STUDIO.timer=setTimeout(function(){rlStudioFlush().catch(function(){});},field.type==='number'||field.type==='text'?450:150);
}
function rlStudioFlush(){
 clearTimeout(RL_STUDIO.timer);
 // 秒切是乐观的：本地先画 B，后台还在确认 select。此时立刻编辑不能报“正在切换”，
 // 而是等 select 落定后再把编辑排进同一队列。
 if(typeof rlCompare!=='undefined'&&rlCompare.saving&&RL_STUDIO.instantSelect){
  return new Promise(function(resolve,reject){var waited=0,timer=setInterval(function(){waited+=25;if(!rlCompare.saving){clearInterval(timer);resolve();}else if(waited>=10000){clearInterval(timer);reject(Error(t('正在切换，请稍候')));}},25);}).then(rlStudioFlush);
 }var rate=D('rlStudioPcmRate'),choice=rate&&rate.selectedOptions[0];if(Object.hasOwn(RL_STUDIO.draft,'rate')&&D('rlStudioOutputMode').value==='pcm'&&choice&&choice.disabled){rlStudioSay('当前设备不支持所选采样率，请选择可用规格',true);return Promise.reject(Error(t('当前设备不支持所选采样率，请选择可用规格'))); }var keys=Object.keys(RL_STUDIO.draft);if(!keys.length)return Promise.resolve();
 var patch=Object.assign({},RL_STUDIO.draft),id=rlCompare.activeId;RL_STUDIO.draft={};Object.assign(RL_STUDIO.inflight,patch);
 return rlStudioRun(function(){return rlCompare.update(patch,id);}).finally(function(){Object.keys(patch).forEach(function(k){if(RL_STUDIO.inflight[k]===patch[k])delete RL_STUDIO.inflight[k];});rlStudioSync();});
}
function rlStudioWaitSelect(){
 if(typeof rlCompare==='undefined'||!rlCompare.saving)return Promise.resolve();
 return new Promise(function(resolve,reject){var waited=0,timer=setInterval(function(){waited+=25;if(!rlCompare.saving){clearInterval(timer);resolve();}else if(waited>=10000){clearInterval(timer);reject(Error(t('正在切换，请稍候')));}},25);});
}
function rlStudioApplyLegacySettings(settings){
 if(!settings||typeof SET_KEYS==='undefined')return;
 SET_KEYS.forEach(function(p){var e=D(p[0]);if(!e||settings[p[1]]===undefined)return;if(e.tagName==='SELECT'&&typeof setSelectValue==='function')setSelectValue(e,String(settings[p[1]]));else e.value=String(settings[p[1]]);});
}
function rlStudioSelect(id){
 if(id===rlCompare.activeId||RL_STUDIO.switching)return Promise.resolve();
 var hasDraft=Object.keys(RL_STUDIO.draft).length>0;
 var eqBusy=typeof RL_EQ_WRITE!=='undefined'&&!!(RL_EQ_WRITE.busy||RL_EQ_WRITE.pending);
 if(rlCompare.saving&&!hasDraft&&!eqBusy)return rlStudioWaitSelect().then(function(){return rlStudioSelect(id);});
 if(hasDraft||eqBusy){
  // 有未落盘编辑时先按旧路径刷新，避免把编辑写到下一组。
  RL_STUDIO.switching=true;rlStudioSync();
  return Promise.all([rlStudioFlush(),typeof rlEqFlush==='function'?rlEqFlush():Promise.resolve()]).then(function(){return rlStudioRun(function(){return rlCompare.load(id);},'已切换当前组');}).catch(function(){}).finally(function(){RL_STUDIO.switching=false;rlStudioSync();});
 }
 var slot=rlCompare.slots.find(function(s){return s.id===id;});
 if(!slot||!slot.settings||!rlConsole.state){
  RL_STUDIO.switching=true;rlStudioSync();
  return rlStudioRun(function(){return rlCompare.load(id);},'已切换当前组').catch(function(){}).finally(function(){RL_STUDIO.switching=false;rlStudioSync();});
 }
 var previous={id:rlCompare.activeId,settings:JSON.parse(JSON.stringify(rlConsole.state.settings||{})),peq:JSON.parse(JSON.stringify(rlConsole.state.peq||null)),vol:typeof S!=='undefined'?S.vol:undefined};
 // 乐观秒切：先用本地快照把四个槽位、参数和 EQ 一起画出来，再让服务端确认。
 rlCompare.activeId=id;
 rlConsole.state.settings=Object.assign({},rlConsole.state.settings||{},slot.settings||{});
 if(slot.peq)rlConsole.state.peq=JSON.parse(JSON.stringify(slot.peq));
 rlConsole.state.profile=id;rlStudioApplyLegacySettings(slot.settings);
 if(slot.settings&&slot.settings.volume!==undefined&&typeof S!=='undefined'&&!(typeof isRawVolumeLocked==='function'&&isRawVolumeLocked())){
  var nextVol=Number(slot.settings.volume);
  if(Number.isFinite(nextVol)){S.vol=S.volDb=nextVol;if(typeof VOLUME_WRITE!=='undefined')VOLUME_WRITE.confirmed=nextVol;if(typeof syncVolUi==='function')syncVolUi(nextVol);}
 }
 rlCompare.notify();rlStudioSync();
 if(typeof rlEqSync==='function')rlEqSync(rlConsole.state,false);
 rlStudioSay(tf('已切换到 {0} 组',[id]));
 RL_STUDIO.instantSelect=true;
 return rlCompare.load(id,true).then(function(result){
  if(result&&result.warning)rlStudioSay(tf('已切换到 {0} 组：{1}',[id,result.warning]),true);
  // 后台用服务端状态校准一次，不阻塞点击；失败时回滚到切换前的快照。
  setTimeout(function(){if(typeof rlConsole!=='undefined')rlConsole.refresh(true).then(function(st){
   if(st&&st.settings&&st.settings.volume!==undefined&&typeof S!=='undefined'&&!(typeof isRawVolumeLocked==='function'&&isRawVolumeLocked())){
    var sv=Number(st.settings.volume);
    if(Number.isFinite(sv)){S.vol=S.volDb=sv;if(typeof VOLUME_WRITE!=='undefined')VOLUME_WRITE.confirmed=sv;if(typeof syncVolUi==='function')syncVolUi(sv);}
   }
  }).catch(function(){});},260);
  return result;
 }).catch(function(e){
  if(rlCompare.activeId===id){
   rlCompare.activeId=previous.id;
   rlConsole.state.settings=previous.settings;
   if(previous.peq)rlConsole.state.peq=previous.peq;
   if(previous.vol!==undefined&&typeof S!=='undefined'&&!(typeof isRawVolumeLocked==='function'&&isRawVolumeLocked())){
    S.vol=S.volDb=previous.vol;if(typeof VOLUME_WRITE!=='undefined')VOLUME_WRITE.confirmed=previous.vol;if(typeof syncVolUi==='function')syncVolUi(previous.vol);
   }
   rlCompare.notify();rlStudioSync();
   if(typeof rlEqSync==='function')rlEqSync(rlConsole.state,false);
  }
  rlStudioSay(e.message||t('切换失败'),true);throw e;
 }).finally(function(){RL_STUDIO.instantSelect=false;});
}
function rlStudioSelectDelta(delta){var ids=['A','B','C','D'],i=ids.indexOf(rlCompare.activeId);return rlStudioSelect(ids[(Math.max(0,i)+delta+4)%4]);}
function rlStudioRename(id){
 if(RL_STUDIO.rename)return;var span=document.querySelector('[data-slot-name="'+id+'"]'),slot=rlCompare.slots.find(function(s){return s.id===id;});if(!span||!slot)return;
 RL_STUDIO.rename=id;var input=document.createElement('input');input.value=slot.name||id;input.maxLength=48;input.setAttribute('aria-label',t('对比组名称'));span.textContent='';span.appendChild(input);input.focus();input.select();var done=false;
 function finish(save){if(done)return;done=true;var name=input.value.trim();RL_STUDIO.rename=null;if(save&&name&&name!==slot.name)rlStudioRun(function(){return rlCompare.rename(id,name);},'组名已保存').catch(function(){});else rlStudioPaintCompare(true);}
 input.addEventListener('click',function(e){e.stopPropagation();});input.addEventListener('dblclick',function(e){e.stopPropagation();});input.onkeydown=function(e){e.stopPropagation();if(e.key==='Enter'){e.preventDefault();finish(true);}if(e.key==='Escape'){e.preventDefault();finish(false);}};input.onblur=function(){finish(true);};
}
// 2026-11-15（用户要求）：A–D 四组各自绑定输出后端/设备，方便 AB 两台设备。
// 口径：backend/device/buffer 已进入配置组（workbench_profiles::profile_key），
// 切组时由工作台按同一播放位置重开流；这里只负责把选择写进当前组。
var RL_STUDIO_ROUTE = { names: {}, loading: 0, cache: {} };
function rlStudioBackendLabel(v){return t(({wasapi:'WASAPI 独占', 'wasapi-shared':'WASAPI 共享', asio:'ASIO', null:'Null 不出声', upnp:'UPnP 投放'})[v]||v||'WASAPI 独占');}
function rlStudioRouteName(v){return RL_STUDIO_ROUTE.names[v]||v||t('默认设备');}
function rlStudioRouteDevices(backend,selected){
  if(backend==='null')return Promise.resolve([{id:'',name:t('不出声（只跑 DSP）')}]);
  if(backend==='upnp')return Promise.resolve([{id:'',name:t('使用设置→输出里的投放设备')}]);
  if(typeof api!=='function')return Promise.resolve([]);
  var url=backend==='asio'?'/api/asiodevices':'/api/devices';
  var gen=++RL_STUDIO_ROUTE.loading;
  return api(url).then(function(j){
    var list=(j&&(j.devices||j.drivers))||[];
    list.forEach(function(d){if(d&&d.id)RL_STUDIO_ROUTE.names[d.id]=d.name||d.id;});
    RL_STUDIO_ROUTE.cache[backend]=list;
    return gen===RL_STUDIO_ROUTE.loading?list:(RL_STUDIO_ROUTE.cache[backend]||[]);
  }).catch(function(){return RL_STUDIO_ROUTE.cache[backend]||[];});
}
function rlStudioPaintRouteDevice(sel,list,selected,backend){
  if(!sel)return;
  var def=backend==='asio'?t('（第一个可用驱动）'):(backend==='null'?t('不出声（只跑 DSP）'):(backend==='upnp'?t('使用全局投放设备'):t('默认设备')));
  var h='<option value="">'+esc(def)+'</option>';
  list.forEach(function(d){
    if(!d||!d.id)return;
    var name=d.name||d.id||'';
    if(d.default)name+=' '+t('（默认）');
    if(d.channels)name+=' · '+d.channels+'ch'+(d.mixRate?('/'+(d.mixRate/1000)+'k'):'');
    h+='<option value="'+esc(d.id||'')+'">'+esc(name)+'</option>';
  });
  sel.innerHTML=h;
  var want=selected||'';
  if(want&&!Array.from(sel.options).some(function(o){return o.value===want;})){
    sel.add(new Option(want+' '+t('（已断开或未就绪）'),want));
  }
  sel.value=want;
}
function rlStudioRefreshRouteDevices(backend,selected){
  var sel=D('rlStudioRouteDevice');if(!sel)return;
  if(RL_STUDIO_ROUTE.cache[backend]){
    rlStudioPaintRouteDevice(sel,RL_STUDIO_ROUTE.cache[backend],selected,backend);
    return;
  }
  rlStudioPaintRouteDevice(sel,[],selected,backend);
  if(RL_STUDIO_ROUTE.fetchingBackend===backend)return;
  RL_STUDIO_ROUTE.fetchingBackend=backend;
  rlStudioRouteDevices(backend,selected).then(function(list){
    if(RL_STUDIO_ROUTE.fetchingBackend===backend)RL_STUDIO_ROUTE.fetchingBackend='';
    var curSel=D('rlStudioRouteDevice'),bSel=D('rlStudioRouteBackend');
    if(!curSel||!bSel||bSel.value!==backend)return;
    var state=rlStudioCurrent(),s=(state&&state.settings)||{};
    var want=Object.hasOwn(RL_STUDIO.draft,'device')?RL_STUDIO.draft.device:(Object.hasOwn(RL_STUDIO.inflight,'device')?RL_STUDIO.inflight.device:(s.device||''));
    rlStudioPaintRouteDevice(curSel,list,want,backend);
  });
}
function rlStudioCrossfeedPreset(name) {
 if(!['off','light','standard'].includes(name)||RL_STUDIO.switching||!PLAYBACK_SETTINGS.ready)return Promise.resolve();
 var patch=name==='off'?{crossfeed:'0'}:{crossfeed:'1',crossfeed_freq:'700',crossfeed_level:name==='light'?'12':'6'};
 Object.assign(RL_STUDIO.draft,patch);RL_STUDIO.editVersion++;
 var dialog=D('rlStudioAdvancedDialog');if(dialog)Object.keys(patch).forEach(function(key){rlStudioSetValue(dialog.querySelector('[data-studio-key="'+key+'"]'),patch[key]);});
 clearTimeout(RL_STUDIO.timer);return rlStudioFlush().catch(function(){});
}
function rlStudioAdvancedFieldHtml(f){
 var options='';
 if(f[2]==='select')options=f[3].map(function(o){return '<option value="'+esc(o[0])+'">'+esc(t(o[1]))+'</option>';}).join('');
 if(f[2]==='filter')options='<option value="">'+esc(t('跟随上级滤波'))+'</option>'+(D('sFilt')?D('sFilt').innerHTML:'');
 var control=f[2]==='select'||f[2]==='filter'
   ?'<select data-studio-key="'+f[0]+'">'+options+'</select>'
   :'<input data-studio-key="'+f[0]+'" type="'+(f[2]==='check'?'checkbox':f[2])+'"'+(f[2]==='number'?' min="'+f[3][0]+'" max="'+f[3][1]+'" step="'+f[3][2]+'"':'')+'>';
 var cls='digitalField'+(f[2]==='text'?' wide':'')+(f[2]==='check'?' check':'');
 return '<label class="'+cls+'"><span>'+esc(t(f[1]))+'</span>'+control+'<small>'+esc(t(f[4]))+'</small></label>';
}
function rlStudioAdvanced(group){
 var old=D('rlStudioAdvancedDialog');if(old)old.remove();
 var dialog=document.createElement('dialog');dialog.id='rlStudioAdvancedDialog';dialog.className='digitalAdvanced';dialog.dataset.studioAdvancedGroup=group;
 var titles={pcm:'PCM 高级参数',sdm:'DSD 高级参数',output:'输出与处理高级参数'};
 var sections=RL_STUDIO_ADVANCED[group]||[];
 var nativeClose=dialog.close.bind(dialog);
 dialog.close=function(){try{nativeClose();}finally{if(dialog.parentNode)dialog.remove();}};
 dialog.innerHTML='<header><h2>'+esc(t(titles[group]))+'</h2><button class=btn type=button aria-label="关闭">×</button></header><div class=digitalAdvGroups>'
  +sections.map(function(sec){
   return '<section class=digitalAdvGroup'+(sec.id?' data-adv-section="'+sec.id+'"':'')+'><header class=digitalAdvGroupHead><h3>'+esc(t(sec.title))+'</h3><small>'+esc(t(sec.hint||''))+'</small></header><div class=digitalFields>'+sec.fields.map(rlStudioAdvancedFieldHtml).join('')+'</div></section>';
  }).join('')
  +'</div><footer><span>'+esc(t('改动自动保存并应用到当前组'))+'</span><span id=rlStudioAdvancedState></span></footer>';
 if(group==='pcm'){
  var cfSec=dialog.querySelector('[data-adv-section="crossfeed"] .digitalFields');
  if(cfSec){
   var presets=document.createElement('div');presets.className='digitalField wide';
   presets.innerHTML='<span>'+esc(t('快捷预设'))+'</span><div style="display:flex;gap:8px;flex-wrap:wrap">'+[['off','关闭'],['light','轻度 · 12 dB'],['standard','标准 · 6 dB']].map(function(p){return '<button class=btn type=button data-crossfeed-preset="'+p[0]+'">'+esc(t(p[1]))+'</button>';}).join('')+'</div>';
   cfSec.prepend(presets);
   presets.querySelectorAll('button').forEach(function(button){button.onclick=function(){rlStudioCrossfeedPreset(button.dataset.crossfeedPreset);};});
  }
  var clSec=dialog.querySelector('[data-adv-section="cleanup"] .digitalFields');
  var status=document.createElement('section');status.className='digitalField wide';
  status.innerHTML='<span>'+esc(t('清理实况'))+'</span><p id=rlStudioCleanupStatus role=status></p><button class=btn type=button id=rlStudioCleanupRefresh>'+esc(t('刷新清理状态'))+'</button>';
  if(clSec)clSec.appendChild(status);
 }
 D('rlStudio').appendChild(dialog);
 if(group==='pcm'&&D('rlStudioCleanupRefresh'))D('rlStudioCleanupRefresh').onclick=rlStudioRefreshCleanupStatus;
 dialog.querySelector('header button').onclick=function(){dialog.close();};
 dialog.addEventListener('click',function(e){if(e.target!==dialog)return;var r=dialog.getBoundingClientRect();if(e.clientX<r.left||e.clientX>r.right||e.clientY<r.top||e.clientY>r.bottom)dialog.close();});
 dialog.addEventListener('close',function(){RL_STUDIO.cleanupGeneration=(RL_STUDIO.cleanupGeneration||0)+1;rlStudioFlush().catch(function(){});dialog.remove();});
 rlStudioSync();applyI18n(dialog);dialog.showModal();if(group==='pcm')rlStudioRefreshCleanupStatus();
}
function rlStudioCleanupConfig(){var state=rlStudioCurrent(),kv=Object.assign({},state&&state.settings,RL_STUDIO.inflight,RL_STUDIO.draft);return {enabled:rlStudioEnabled(kv.cleanup),auto:kv.cleanup_auto===undefined||rlStudioEnabled(kv.cleanup_auto),manualNoiseDb:Number(kv.cleanup_noise_db),backend:kv.backend||ADV.backend};}
function rlStudioPaintCleanupStatus(){var node=D('rlStudioCleanupStatus');if(!node||typeof cleanupStatusText!=='function')return;var c=rlStudioCleanupConfig(),state=rlStudioCurrent()||{},source=c.backend==='upnp'?'cast':'local',report=RL_STUDIO.cleanupReport,facts=report&&report.source===source&&report.identity===rlStudioTrackIdentity()?report.facts:null;node.textContent=cleanupStatusText(facts,{enabled:c.enabled,auto:c.auto,manualNoiseDb:c.manualNoiseDb,playing:source==='cast'?!!(facts&&facts.running):!!state.playing,paused:source==='cast'?false:!!state.paused,current:source==='cast'?facts&&(facts.src||facts.file)||'':state.file||''});}
function rlStudioRefreshCleanupStatus(){
 rlStudioPaintCleanupStatus();var dialog=D('rlStudioAdvancedDialog'),c=rlStudioCleanupConfig();if(!dialog||!dialog.open||dialog.dataset.studioAdvancedGroup!=='pcm'||!c.enabled||rlMode!=='pro'||S.view!=='listening')return Promise.resolve();
 var source=c.backend==='upnp'?'cast':'local',identity=rlStudioTrackIdentity(),generation=RL_STUDIO.cleanupGeneration=(RL_STUDIO.cleanupGeneration||0)+1;
 function current(){return generation===RL_STUDIO.cleanupGeneration&&D('rlStudioAdvancedDialog')===dialog&&dialog.open&&rlMode==='pro'&&S.view==='listening'&&identity===rlStudioTrackIdentity()&&source===(rlStudioCleanupConfig().backend==='upnp'?'cast':'local');}
 return apiGetRaw(source==='cast'?'/api/cast/state':'/api/signal').then(function(j){if(!current())return;RL_STUDIO.cleanupReport={source:source,identity:identity,facts:j&&j.ok?(source==='cast'?j:j.path):null};rlStudioPaintCleanupStatus();}).catch(function(){if(current()){RL_STUDIO.cleanupReport=null;rlStudioPaintCleanupStatus();}});
}
function rlStudioSetValue(el,value){if(!el)return;var v=String(value===undefined?'':value);if(el.type==='checkbox'){el.checked=rlStudioEnabled(v);return;}if(el.tagName==='SELECT'&&!Array.from(el.options).some(function(o){return o.value===v;}))el.add(new Option(v||t('未指定'),v));el.value=v;}
function rlStudioSyncOptions(){[['rlStudioFilter1','sFilt',''],['rlStudioFilterNx','sFiltNx',''],['rlStudioPcmRate','sRate',''],['rlStudioRateFamily','sRateFamilyPolicy',''],['rlStudioTwoStage','s2s',''],['rlStudioShaper','sShap','']].forEach(function(p){
 var target=D(p[0]),source=D(p[1]);if(!target||!source)return;
 // 3.3.9：1x 的“空值”在后端等同自动选型；旧实现没有空值选项，于是显示成「未指定」，
  // 看起来像没配置。这里补一个 value="" 的「自动（推荐）」，与后端语义一致。
 var html=source.innerHTML;
 if(p[0]==='rlStudioFilter1'&&html.indexOf('value=""')<0)html='<option value="">'+esc(t('自动（推荐）'))+'</option>'+html;
 if(p[0]==='rlStudioFilter1'&&html.indexOf('value="direct"')<0)html=html.replace('</option>','</option><option value="direct">'+esc(t('原音直通'))+'</option>');
 if(target.rlSource===html)return;var value=target.value;target.innerHTML=html;target.rlSource=html;if(Array.from(target.options).some(function(o){return o.value===value;}))target.value=value;
});[['rlStudioSdmFilter1','sFilt','跟随 PCM 1x'],['rlStudioSdmFilterNx','sFiltNx','跟随 PCM Nx']].forEach(function(p){var target=D(p[0]),source=D(p[1]);if(!target||!source)return;var extra=p[0]==='rlStudioSdmFilter1'?'<option value="direct">'+esc(t('原音直通'))+'</option>':'';var html='<option value="">'+esc(t(p[2]))+'</option>'+extra+source.innerHTML;if(target.rlSource===html)return;var value=target.value;target.innerHTML=html;target.rlSource=html;target.value=value;});}
function rlStudioSync(){
 var studio=D('rlStudio');if(!studio||rlMode!=='pro')return;rlStudioSyncOptions();var state=rlStudioCurrent(),settings=state&&state.settings,busy=RL_STUDIO.pending||rlConsole.busy||rlCompare.saving,ready=!!(settings&&PLAYBACK_SETTINGS.ready&&rlCompare.activeId);
 var wantBackend=(Object.hasOwn(RL_STUDIO.draft,'backend')?RL_STUDIO.draft.backend:Object.hasOwn(RL_STUDIO.inflight,'backend')?RL_STUDIO.inflight.backend:(settings&&settings.backend))||(typeof ADV!=='undefined'&&ADV.backend)||'wasapi';
 var wantDevice=Object.hasOwn(RL_STUDIO.draft,'device')?RL_STUDIO.draft.device:(Object.hasOwn(RL_STUDIO.inflight,'device')?RL_STUDIO.inflight.device:(settings&&settings.device||''));
 rlStudioRefreshRouteDevices(wantBackend,wantDevice);
 if(settings){studio.querySelectorAll('[data-studio-key]').forEach(function(field){var key=field.dataset.studioKey;if(Object.hasOwn(RL_STUDIO.draft,key)||Object.hasOwn(RL_STUDIO.inflight,key))return;if(key==='outputMode'||key==='dsdRate'){if(Object.hasOwn(RL_STUDIO.draft,'dsd')||Object.hasOwn(RL_STUDIO.inflight,'dsd'))return;var dsd=String(settings.dsd||'0'),level=Number(dsd.replace(/^(nat|dop)/,''))||0;rlStudioSetValue(field,key==='outputMode'?(level?(rlStudioEnabled(settings.dsdnative)||dsd.indexOf('nat')===0?'native':'dop'):'pcm'):String(level||64));}else rlStudioSetValue(field,settings[key]===undefined?({dacbits:0,crossfeed:0,crossfeed_freq:700,crossfeed_level:12,buffer:100})[key]:settings[key]);});}
 studio.querySelectorAll('[data-studio-key]').forEach(function(field){field.disabled=!ready||RL_STUDIO.switching||(field.dataset.studioKey==='cleanup_noise_db'&&rlStudioCleanupConfig().auto);});rlStudioPaintCleanupStatus();studio.querySelectorAll('[data-studio-slot],#rlStudioComparePrev,#rlStudioCompareNext').forEach(function(b){b.disabled=!ready||RL_STUDIO.switching;});
 var raw=D('rlStudioRawVolumeNotice');raw.hidden=!(typeof isRawVolumeLocked==='function'&&isRawVolumeLocked());if(!raw.hidden&&typeof rawVolumeMessage==='function')raw.textContent=rawVolumeMessage();rlStudioOutputVisibility();rlStudioPaintCompare();rlStudioQuickEq();if(typeof rlEqSync==='function')rlEqSync(state,busy);if(D('rlStudioAdvancedState'))rlSetText('rlStudioAdvancedState',t(busy?'应用中…':'已自动保存'));if(RL_STUDIO.tab==='ab')rlStudioWave();if(typeof rlRefreshShaperGuidance==='function')rlRefreshShaperGuidance();
}
function rlStudioOutputVisibility(){var mode=D('rlStudioOutputMode');if(!mode)return;var pcm=mode.value==='pcm';D('rlStudioDsdRate').closest('label').hidden=pcm;D('rlStudioPcmRate').closest('label').hidden=!pcm;}
function rlStudioSlotSummary(slot){var s=slot&&slot.settings;if(!s)return t('正在读取…');var level=Number(String(s.dsd||'0').replace(/^(nat|dop)/,''))||0;var route=s.backend?rlStudioBackendLabel(s.backend)+(s.device?' · '+rlStudioRouteName(s.device):''):'';var filtLabel=level?(s.sdmfilt==='direct'?t('原音直通'):(s.sdmfilt||s.filter||t('原始滤波'))):(s.filter==='direct'?t('原音直通'):(s.filter||t('原始滤波')));return [route,level?(s.sdmfilt==='direct'?t('DSD 直通'):'DSD'+level):s.rate==='src'?t('源采样率'):s.rate==='max'?t('自动采样率'):s.rate+' Hz',filtLabel].filter(Boolean).join(' · ');}
// 2026-11-15（用户报「A–D 四个预设名字还是中文」）：A–D 的名字是**用户数据**
//   （存在 rlplayer-workbench-profiles.json 里，双击可改名），默认就是 A/B/C/D，
//   原则上不翻译 —— 跟专辑名、艺人名一样。但旧版本把四组默认名播种成了
//   「流行/女声/男声/古典」，用户从没改过也永远是中文。这里只对**这四个旧默认名**
//   做本地化（词条键带 @group: 前缀，不会撞到界面上的同名文案）；
//   改过名的（任何别的名字）原样显示，绝不碰用户自己起的名字。
var RL_STUDIO_LEGACY_NAMES = { '流行': 1, '女声': 1, '男声': 1, '古典': 1 };
function rlStudioSlotName(slot, id) {
  var nm = (slot && slot.name) || id;
  // 单元测试的 vm 沙箱里没有 I18N（只塞了被测函数需要的全局）⟹ 必须容错，
  // 否则一次取组名就把整页渲染抛断（test_digital_console335 实测）。
  if (typeof I18N === 'undefined' || !I18N || I18N.lang === 'zh' || !RL_STUDIO_LEGACY_NAMES[nm]) return nm;
  var tr = (I18N.map || {})['@group:' + nm];
  return tr || nm;
}
function rlStudioSlotVolClamp(db){if(typeof volClamp==='function')return volClamp(db);db=Number(db);if(!Number.isFinite(db))return 0;return Math.round(Math.max(-120,Math.min(20,db))*10)/10;}
function rlStudioSlotVolNorm(db){if(typeof volDbToNorm==='function')return volDbToNorm(db);db=Math.max(-120,Math.min(20,Number(db)||0));return db>=0?0.5+0.5*Math.log1p(db/8)/Math.log1p(20/8):0.5-0.5*Math.log1p(-db/8)/Math.log1p(120/8);}
function rlStudioSlotVolFromNorm(norm){if(typeof volNormToDb==='function')return volNormToDb(norm);norm=Math.max(0,Math.min(1,Number(norm)||0));return norm>=0.5?rlStudioSlotVolClamp(8*(Math.exp(((norm-0.5)/0.5)*Math.log1p(20/8))-1)):rlStudioSlotVolClamp(-8*(Math.exp(((0.5-norm)/0.5)*Math.log1p(120/8))-1));}
function rlStudioSlotArc(norm){if(typeof rlVolArcPath==='function')return rlVolArcPath(norm);if(norm<=0.0001)return '';var a0=(-135-90)*Math.PI/180,a1=(-135+270*Math.max(0,Math.min(1,norm))-90)*Math.PI/180;var x0=32+24*Math.cos(a0),y0=32+24*Math.sin(a0),x1=32+24*Math.cos(a1),y1=32+24*Math.sin(a1);return 'M'+x0.toFixed(2)+' '+y0.toFixed(2)+' A24 24 0 '+((270*norm)>180?1:0)+' 1 '+x1.toFixed(2)+' '+y1.toFixed(2);}
function rlStudioSlotVolume(slot,id){
 if(id===rlCompare.activeId&&typeof isRawVolumeLocked==='function'&&isRawVolumeLocked())return 0;
 var s=slot&&slot.settings;
 if(s&&s.volume!==undefined&&Number.isFinite(Number(s.volume)))return rlStudioSlotVolClamp(Number(s.volume));
 if(id===rlCompare.activeId&&typeof S!=='undefined'&&Number.isFinite(Number(S.vol)))return rlStudioSlotVolClamp(Number(S.vol));
 return -60;
}
function rlStudioPaintSlotKnob(id,db,locked){
 var knob=D('rlSlotKnob_'+id);if(!knob)return;
 db=rlStudioSlotVolClamp(db);locked=!!locked;
 var arc=D('rlSlotKnob_'+id+'_Arc');if(arc)arc.setAttribute('d',rlStudioSlotArc(rlStudioSlotVolNorm(db)));
 var val=D('rlSlotKnob_'+id+'_Val');if(val&&document.activeElement!==val)val.value=db.toFixed(1);
 knob.setAttribute('aria-valuenow',db.toFixed(1));
 knob.setAttribute('aria-valuetext',db.toFixed(1)+' dB');
 knob.setAttribute('aria-disabled',String(locked));
 knob.dataset.locked=String(locked);
 knob.tabIndex=locked?-1:0;
}
function rlStudioSyncActiveKnob(db,locked){
 var id=typeof rlCompare!=='undefined'&&rlCompare.activeId;if(!id)return;
 var slot=rlCompare.slots&&rlCompare.slots.find(function(s){return s.id===id;});
 if(slot&&slot.settings&&!locked)slot.settings.volume=String(rlStudioSlotVolClamp(db));
 rlStudioPaintSlotKnob(id,db,locked);
}
function rlStudioSlotKnobCommit(id,db){
 db=rlStudioSlotVolClamp(db);
 var slot=rlCompare.slots&&rlCompare.slots.find(function(s){return s.id===id;});
 if(slot&&slot.settings)slot.settings.volume=String(db);
 rlStudioPaintSlotKnob(id,db,id===rlCompare.activeId&&typeof isRawVolumeLocked==='function'&&isRawVolumeLocked());
 if(!PLAYBACK_SETTINGS.ready)return;
 if(id===rlCompare.activeId&&typeof setVol==='function'&&typeof commitVolumeGesture==='function'){
  if(!(typeof isRawVolumeLocked==='function'&&isRawVolumeLocked())){
   var p=setVol(db,true);commitVolumeGesture();
   if(p&&typeof p.then==='function')p.then(function(){rlStudioSay(tf('{0} 组音量 {1} dB',[id,db.toFixed(1)]));}).catch(function(){});
  }
  return;
 }
 rlStudioRun(function(){return rlCompare.saveVolume(id,db);},tf('{0} 组音量 {1} dB',[id,db.toFixed(1)])).catch(function(){});
}
function rlStudioSlotKnobPreview(id,db){
 db=rlStudioSlotVolClamp(db);
 var slot=rlCompare.slots&&rlCompare.slots.find(function(s){return s.id===id;});
 if(slot&&slot.settings)slot.settings.volume=String(db);
 rlStudioPaintSlotKnob(id,db,false);
 if(id===rlCompare.activeId&&typeof setVol==='function'&&PLAYBACK_SETTINGS.ready){
  setVol(db,true);
 }
}
function rlStudioBindSlotKnob(id){
 var knob=D('rlSlotKnob_'+id);if(!knob||knob.rlSlotKnobBound)return;knob.rlSlotKnobBound=true;
 var dragging=false,pendingEvent=null,rafId=0,lastDb=rlStudioSlotVolume(rlCompare.slots.find(function(s){return s.id===id;}),id);
 function paint(ev){
  if(knob.dataset.locked==='true'||!PLAYBACK_SETTINGS.ready)return;
  var r=knob.getBoundingClientRect();if(!r.width)return;
  var deg=Math.atan2(ev.clientX-(r.left+r.width/2),(r.top+r.height/2)-ev.clientY)*180/Math.PI;
  var norm=(Math.max(-135,Math.min(135,deg))+135)/270;
  lastDb=rlStudioSlotVolFromNorm(norm);
  rlStudioSlotKnobPreview(id,lastDb);
 }
 function schedule(ev){pendingEvent=ev;if(rafId)return;rafId=requestAnimationFrame(function(){rafId=0;var e=pendingEvent;pendingEvent=null;if(dragging&&e)paint(e);});}
 function stopDrag(){
  if(!dragging)return;dragging=false;
  if(rafId&&typeof cancelAnimationFrame==='function')cancelAnimationFrame(rafId);
  rafId=0;pendingEvent=null;rlStudioSlotKnobCommit(id,lastDb);
 }
 knob.addEventListener('pointerdown',function(ev){
  ev.stopPropagation();
  if(ev.target.closest('input'))return;
  if(knob.dataset.locked==='true')return;
  if(ev.button!==0&&ev.pointerType==='mouse')return;
  ev.preventDefault();dragging=true;paint(ev);
  try{knob.setPointerCapture(ev.pointerId);}catch(e){}
 });
 knob.addEventListener('pointermove',function(ev){if(!dragging)return;if(ev.pointerType==='mouse'&&ev.buttons===0){stopDrag();return;}schedule(ev);});
 knob.addEventListener('pointerup',stopDrag);knob.addEventListener('pointercancel',stopDrag);knob.addEventListener('lostpointercapture',stopDrag);
 knob.addEventListener('click',function(ev){ev.stopPropagation();});
 knob.addEventListener('dblclick',function(ev){ev.stopPropagation();if(knob.dataset.locked==='true')return;lastDb=0;rlStudioSlotKnobCommit(id,0);});
 knob.addEventListener('wheel',function(ev){
  if(ev.target.closest('input')||knob.dataset.locked==='true'||!PLAYBACK_SETTINGS.ready)return;
  ev.preventDefault();ev.stopPropagation();
  var step=ev.shiftKey?0.1:0.5;
  var cur=rlStudioSlotVolume(rlCompare.slots.find(function(s){return s.id===id;}),id);
  lastDb=rlStudioSlotVolClamp(cur+(ev.deltaY>0?-step:step));
  rlStudioSlotKnobCommit(id,lastDb);
 },{passive:false});
 knob.addEventListener('keydown',function(ev){
  if(ev.target.closest('input')||knob.dataset.locked==='true'||!PLAYBACK_SETTINGS.ready)return;
  var step=ev.shiftKey?0.1:0.5,cur=rlStudioSlotVolume(rlCompare.slots.find(function(s){return s.id===id;}),id),next=null;
  if(ev.key==='ArrowUp'||ev.key==='ArrowRight')next=cur+step;
  else if(ev.key==='ArrowDown'||ev.key==='ArrowLeft')next=cur-step;
  else if(ev.key==='PageUp')next=cur+6;
  else if(ev.key==='PageDown')next=cur-6;
  else if(ev.key==='Home')next=-120;
  else if(ev.key==='End')next=20;
  if(next===null)return;ev.preventDefault();ev.stopPropagation();lastDb=rlStudioSlotVolClamp(next);rlStudioSlotKnobCommit(id,lastDb);
 });
 var field=D('rlSlotKnob_'+id+'_Val');
 if(field){
  ['pointerdown','click','dblclick'].forEach(function(tp){field.addEventListener(tp,function(ev){ev.stopPropagation();});});
  function commitField(){
   var txt=field.value.trim(),v=Number(txt);
   if(!txt||!Number.isFinite(v)||v<-120||v>20){field.setAttribute('aria-invalid','true');if(typeof toast==='function')toast(t('请输入 -120 至 +20 dB 的音量。'));return;}
   v=rlStudioSlotVolClamp(v);field.value=v.toFixed(1);field.removeAttribute('aria-invalid');lastDb=v;rlStudioSlotKnobCommit(id,v);
  }
  field.addEventListener('change',commitField);
  field.addEventListener('keydown',function(ev){
   if(ev.key==='Enter'){ev.preventDefault();ev.stopPropagation();commitField();field.blur();}
   else if(ev.key==='Escape'){ev.preventDefault();ev.stopPropagation();var cur=rlStudioSlotVolume(rlCompare.slots.find(function(s){return s.id===id;}),id);field.value=cur.toFixed(1);field.removeAttribute('aria-invalid');field.blur();}
  });
 }
}
function rlStudioPaintCompare(force){
 var host=D('rlStudioSlots');if(!host||RL_STUDIO.rename&&!force)return;
 if(!host.querySelector('.digitalSlot')||force){
  var html='';
  ['A','B','C','D'].forEach(function(id){
   html+='<div class=digitalSlot data-slot-card='+id+' aria-current=false>'
    +'<button type=button class=digitalSlotSelect data-studio-slot='+id+' aria-pressed=false>'
    +'<span class=digitalSlotCode>'+id+'</span>'
    +'<span class=digitalSlotName data-slot-name='+id+' title="'+esc(t('双击改名'))+'">'+id+'</span>'
    +'<span class=digitalSlotSettings data-slot-summary='+id+'></span>'
    +'<span class=digitalSlotState data-slot-state='+id+'></span>'
    +'</button>'
    +'<div class="rlVolKnob rlSlotKnob" id=rlSlotKnob_'+id+' data-slot-knob='+id+' role=slider tabindex=0 aria-label="'+esc(tf('{0} 组音量旋钮',[id]))+'" aria-valuemin=-120 aria-valuemax=20 aria-valuenow=-60 aria-valuetext="-60.0 dB">'
    +'<svg viewBox="0 0 64 64" aria-hidden=true><path class=rlVolTrack d="M15.03 48.97 A24 24 0 1 1 48.97 48.97"/><path class=rlVolArc id=rlSlotKnob_'+id+'_Arc d=""/><circle class=rlVolCap cx=32 cy=32 r=20/></svg>'
    +'<span class=rlVolCenter><input class=rlVolVal id=rlSlotKnob_'+id+'_Val type=number min=-120 max=20 step=0.1 value=-60 aria-label="'+esc(tf('{0} 组音量（dB）',[id]))+'"><span class=rlVolUnit>dB</span></span>'
    +'</div></div>';
  });
  host.innerHTML=html;
  ['A','B','C','D'].forEach(rlStudioBindSlotKnob);
 }
 var rawLocked=typeof isRawVolumeLocked==='function'&&isRawVolumeLocked();
 ['A','B','C','D'].forEach(function(id){
  var slot=rlCompare.slots.find(function(s){return s.id===id;}),active=rlCompare.activeId===id;
  var card=host.querySelector('[data-slot-card="'+id+'"]'),btn=host.querySelector('[data-studio-slot="'+id+'"]');
  if(card)card.setAttribute('aria-current',String(active));
  if(btn){btn.disabled=!!(RL_STUDIO.pending||RL_STUDIO.switching);btn.setAttribute('aria-pressed',String(active));}
  var nm=host.querySelector('[data-slot-name="'+id+'"]'),sm=host.querySelector('[data-slot-summary="'+id+'"]'),st=host.querySelector('[data-slot-state="'+id+'"]');
  if(nm)nm.textContent=rlStudioSlotName(slot,id);
  if(sm)sm.textContent=rlStudioSlotSummary(slot);
  if(st)st.textContent=active?t(RL_STUDIO.pending||rlCompare.saving?'应用中…':rlCompare.error?'应用失败，保留当前组':rlCompare.warning?'已切换 · 设备未就绪':'当前组 · 自动保存'):t('独立配置');
  rlStudioPaintSlotKnob(id,rlStudioSlotVolume(slot,id),active&&rawLocked);
 });
 var text=rlCompare.activeId?tf('当前组 {0}',[rlCompare.activeId]):t('正在读取当前组…');if(rlCompare.error)text+=' · '+rlCompare.error;else if(rlCompare.warning)text+=' · '+rlCompare.warning;rlSetText('rlStudioCompareState',text);RL_STUDIO.selected=rlCompare.activeId||'A';
}
function rlStudioQuickEq(){
 var sel=D('rlStudioQuickEq');if(!sel)return;
 var rawBank=(typeof RL_EQ!=='undefined'&&RL_EQ.bank)||[],bank=rawBank.filter(function(s){return s&&s.peq;}),slot=rlCompare.slots.find(function(s){return s.id===rlCompare.activeId;}),active=slot&&slot.eqId||'';
 // 16 个槽位点开直接列全 01..16：已有配置显示名称与来源，空位显示空白（不可选中空槽）；
 // 当前组若还有未保存的手动 PEQ（eqId 为空、bypass=0），单独标出来。
 var off=!!(slot&&slot.peq&&Number(slot.peq.bypass)===1),manual=!!(slot&&slot.peq&&!active&&!off);
 var html='<option value="">'+esc(t('不载入（关闭均衡）'))+'</option>';
 if(manual)html+='<option value="__manual__">'+esc(t('未保存的均衡（当前）'))+'</option>';
 for(var i=1;i<=16;i++){
  var id=String(i),item=rawBank.find(function(s){return s&&String(s.id)===id;});
  if(item&&item.peq){
   html+=rlStudioOption(item.id,String(i).padStart(2,'0')+' · '+item.name+' · '+(item.source==='opra'?t('耳机校准'):t('自定义均衡')));
  }else{
   html+='<option value="" disabled>'+esc(String(i).padStart(2,'0')+' · ')+'</option>';
  }
 }
 if(sel.rlHtml!==html){sel.innerHTML=html;sel.rlHtml=html;}
 var current=bank.find(function(s){return s.id===active;}),want=current?active:(manual?'__manual__':'');
 if(document.activeElement!==sel)sel.value=want;
 sel.onchange=function(){
  var v=sel.value;
  if(!v){
   // 空值必须真的关闭，而不是 return 后继续显示旧预设（用户报的"设置后取消不了"）。
   if(typeof rlEqUnload==='function')rlEqUnload();
   else if(typeof rlEqRestore==='function')rlEqRestore();
   return;
  }
  if(v==='__manual__')return;
  if(typeof rlEqPresetLoad==='function')rlEqPresetLoad(v);
 };
 rlSetText('rlStudioQuickEqState',current?tf('{0} · {1}',[current.source==='opra'?'耳机校准':'自定义均衡',current.name]):off?t('均衡已关闭'):manual?t('当前为未保存的均衡'):t('当前未载入均衡（选择后自动载入）'));
}
function rlStudioTime(value){var v=Math.max(0,Number(value)||0);return fmt(v)+'.'+String(Math.floor(v*100)%100).padStart(2,'0');}
function rlStudioTrackIdentity(){var s=rlStudioCurrent();return s?JSON.stringify([s.file,s.queueIndex,s.cueStart,s.cueEnd]):'';}
function rlStudioLoopMatches(loop,state){return !!state&&loop.file===state.file&&Number(loop.cueStart)===Number(state.cueStart)&&Number(loop.cueEnd)===Number(state.cueEnd);}
function rlStudioWave(){var state=rlStudioCurrent();if(!state||!state.file){if(RL_STUDIO.waveform)RL_STUDIO.waveform.update({file:'',trackKey:'',duration:0,position:0,start:0,end:0});RL_STUDIO.rangeIdentity='';RL_STUDIO.rangeFile='';RL_STUDIO.range={start:0,end:0};D('rlStudioLoop').checked=false;rlStudioRangePaint();return;}var duration=Number(state.duration)||Number(RL_STUDIO.frame&&RL_STUDIO.frame.facts&&RL_STUDIO.frame.facts.duration)||0,identity=rlStudioTrackIdentity();
 if(identity!==RL_STUDIO.rangeIdentity){RL_STUDIO.rangeIdentity=identity;RL_STUDIO.rangeFile=state.file;var loop=rlCompare.loop||{},same=rlStudioLoopMatches(loop,state);RL_STUDIO.range={start:same?Math.min(Number(loop.start)||0,duration):0,end:same&&Number(loop.end)>0?Math.min(Number(loop.end),duration):duration};D('rlStudioLoop').checked=same&&!!loop.enabled&&!!loop.repeat;rlStudioRangePaint();}
 var options={file:state.file,clipStart:Number(state.cueStart)>=0?Number(state.cueStart):0,clipLength:Number(state.cueStart)>=0&&Number(state.cueEnd)>Number(state.cueStart)?Number(state.cueEnd)-Number(state.cueStart):0,trackKey:identity,duration:duration,position:Number((typeof rlLastStatus!=='undefined'&&rlLastStatus&&state&&rlLastStatus.current===state.file&&rlLastStatus.pos)||state.position)||0,start:RL_STUDIO.range.start,end:RL_STUDIO.range.end,selection:true,rangeControls:false,dragSelect:true,onRange:rlStudioRangeChange,onSeek:function(v){apiAct('/api/seek?pos='+encodeURIComponent(duration>0?v/duration:0),'').catch(function(e){rlStudioSay(e.message,true);});}};
 if(!RL_STUDIO.waveform&&typeof rlMountWaveform==='function')RL_STUDIO.waveform=rlMountWaveform(D('rlStudioWaveform'),options);else if(RL_STUDIO.waveform)RL_STUDIO.waveform.update(options);
}
function rlStudioRangePaint(){var range=RL_STUDIO.range;D('rlStudioRangeStart').value=range.start.toFixed(2);D('rlStudioRangeEnd').value=range.end.toFixed(2);rlSetText('rlStudioRangeReadout',rlStudioTime(range.start)+' — '+rlStudioTime(range.end));}
function rlStudioRangeChange(start,end,committed){var state=rlStudioCurrent(),duration=state&&Number(state.duration)||0;
 if(!state||!state.file||rlStudioTrackIdentity()!==RL_STUDIO.rangeIdentity){rlStudioSay('曲目已切换，请重新设置片段',true);return;}
 if(!Number.isFinite(start)||!Number.isFinite(end)||start<0||end<=start||duration>0&&end>duration+.01){rlStudioSay('片段终点必须晚于起点，并位于当前曲目内',true);rlStudioRangePaint();return;}
 RL_STUDIO.range={start:start,end:end};rlStudioRangePaint();if(RL_STUDIO.waveform)RL_STUDIO.waveform.update({start:start,end:end});if(!committed)return;
 var identity=rlStudioTrackIdentity(),loop={file:state.file,start:start,end:end,enabled:1,repeat:D('rlStudioLoop').checked?1:0},version=++RL_STUDIO.rangeVersion;rlSetText('rlStudioRangeState',t('正在保存片段…'));
 rlWorkbenchQueue.run(function(){return rlConsole.refresh().then(function(current){if(rlStudioTrackIdentity()!==identity)throw Error(t('曲目已切换，请重新设置片段'));loop.expected_revision=String(current.revision);return rlCompare.setLoop(loop);});}).then(function(){if(version!==RL_STUDIO.rangeVersion)return;rlSetText('rlStudioRangeState',t(loop.repeat?'片段已保存，循环已启用':'片段已保存，结束时暂停'));}).catch(function(e){rlStudioSay(e.message,true);if(version===RL_STUDIO.rangeVersion){var l=rlCompare.loop||{};if(rlStudioLoopMatches(l,state))RL_STUDIO.range={start:Math.min(Number(l.start)||0,duration),end:Math.min(Number(l.end)||duration,duration)};else RL_STUDIO.range={start:0,end:duration};D('rlStudioLoop').checked=rlStudioLoopMatches(l,state)&&!!l.enabled&&!!l.repeat;rlStudioRangePaint();}});
}
function rlStudioSetBoundary(which){var state=rlStudioCurrent();if(!state)return;var position=Number(state.position)||0;rlStudioRangeChange(which==='start'?position:RL_STUDIO.range.start,which==='end'?position:RL_STUDIO.range.end,true);}

/* 2026-11-12：同曲片段重做（覆盖上面的旧实现）。
   旧版三个叠加问题：① 96px 的 .digitalWaveform 空盒 + 100% 不透明选择带 = 大黑框；
   ② 未播放/停止时 duration=0，起终点按钮被两道静默 gate 吞掉；③ enabled 硬编码 1，清除不了。
   新版：波形始终挂载（空态也有说明），按钮在不可用时置灰并给可见原因，允许暂停中设段，
   失败不再回滚用户刚设的范围；另提供「清除片段」。 */
function rlStudioLiveStatus(state){return (typeof rlLastStatus!=='undefined'&&rlLastStatus&&state&&rlLastStatus.current===state.file)?rlLastStatus:null;}
function rlStudioDuration(state){var live=rlStudioLiveStatus(state);return Number(live&&live.dur)||Number(state&&state.duration)||Number(RL_STUDIO.frame&&RL_STUDIO.frame.facts&&RL_STUDIO.frame.facts.duration)||Number(S&&S.dur)||0;}
function rlStudioSegSay(message,error){var e=D('rlStudioRangeState');if(!e)return;var txt=t(message||'');e.textContent=txt;e.dataset.error=String(!!error);e.hidden=!txt&&!error;}
var RL_SEG_STORAGE='rlplayer-ab-segments-v1';
function rlStudioSegLoadAll(){try{return JSON.parse(localStorage.getItem(RL_SEG_STORAGE)||'{}')||{};}catch(_){return {};}}
function rlStudioSegSaveAll(map){try{var keys=Object.keys(map);if(keys.length>40)delete map[keys[0]];localStorage.setItem(RL_SEG_STORAGE,JSON.stringify(map));}catch(_){}}
function rlStudioSegRenderList(){
 var host=D('rlStudioSegList');if(!host)return;
 var id=rlStudioTrackIdentity(),list=(id&&rlStudioSegLoadAll()[id])||[];
 host.hidden=!list.length;
 if(!list.length){host.innerHTML='';return;}
 var cur=RL_STUDIO.range||{start:0,end:0};
 host.innerHTML=list.map(function(seg,idx){
  var on=Math.abs(cur.start-seg.start)<0.08&&Math.abs(cur.end-seg.end)<0.08;
  return '<div class="rlSegChip'+(on?' active':'')+'">'
   +'<button type=button class=rlSegChipLoad data-seg-id="'+esc(seg.id)+'" title="'+esc(t('点击切换到该段落并立即试听'))+'">'
   +'<strong>'+esc(seg.name||tf('段落 {0}',[idx+1]))+'</strong>'
   +'<span>'+esc(rlStudioTime(seg.start)+' – '+rlStudioTime(seg.end))+'</span></button>'
   +'<button type=button class=rlSegChipDel data-seg-del="'+esc(seg.id)+'" aria-label="'+esc(t('删除段落'))+'" title="'+esc(t('删除段落'))+'">&times;</button></div>';
 }).join('');
}
function rlStudioSegSaveCurrent(){
 var state=rlStudioCurrent(),duration=rlStudioDuration(state),id=rlStudioTrackIdentity();
 if(!state||!state.file||!id||duration<=0||!(state.playing||state.paused)){rlStudioSegSay('请先播放（或暂停）曲目，并标记起止范围后再保存段落。',true);return;}
 var a=Number(RL_STUDIO.range&&RL_STUDIO.range.start)||0,b=Number(RL_STUDIO.range&&RL_STUDIO.range.end)||0;
 if(b<=a+0.05){rlStudioSegSay('请先标记有效的起止段落后再保存。',true);return;}
 var all=rlStudioSegLoadAll(),list=Array.isArray(all[id])?all[id]:[];
 if(list.some(function(x){return Math.abs(x.start-a)<0.08&&Math.abs(x.end-b)<0.08;})){rlStudioSegSay('该段落书签已存在。');return;}
 if(list.length>=12)list.shift();
 list.push({id:'s'+Date.now().toString(36)+Math.random().toString(36).slice(2,5),name:tf('段落 {0}',[list.length+1]),start:Number(a.toFixed(2)),end:Number(b.toFixed(2))});
 all[id]=list;rlStudioSegSaveAll(all);rlStudioSegRenderList();rlStudioSegSay('已保存段落书签，可随时点击切换。');
}
function rlStudioSegApplyBookmark(segId){
 var state=rlStudioCurrent(),duration=rlStudioDuration(state),id=rlStudioTrackIdentity();
 if(!state||!state.file||!id||duration<=0)return;
 var list=rlStudioSegLoadAll()[id]||[],seg=list.find(function(x){return x.id===segId;});
 if(!seg)return;
 rlStudioRangeChange(seg.start,seg.end,true,true);
 apiAct('/api/seek?pos='+encodeURIComponent(Math.max(0,Math.min(.9999,seg.start/duration))),'').catch(function(){});
 rlStudioSegRenderList();
}
function rlStudioSegRemove(segId){
 var id=rlStudioTrackIdentity();if(!id)return;
 var all=rlStudioSegLoadAll(),list=all[id]||[];
 all[id]=list.filter(function(x){return x.id!==segId;});
 if(!all[id].length)delete all[id];
 rlStudioSegSaveAll(all);rlStudioSegRenderList();
}
function rlStudioWave(){
 var state=rlStudioCurrent(),host=D('rlStudioWaveform');
 if(!host)return;
 var cd=typeof rlLastStatus!=='undefined'&&rlLastStatus&&rlLastStatus.cd?rlLastStatus:null;
 if(cd){
  var timeline={file:'',timelineOnly:true,trackKey:cd.cdRevision||cd.current,duration:cd.dur,
   position:cd.pos,selection:false,dragSelect:false,disabled:!cd.seekWritable,
   onSeek:function(v){if(S.cd&&S.cdRevision===cd.cdRevision&&cd.dur>0)doSeek(v/cd.dur);}};
  if(!RL_STUDIO.waveform&&typeof rlMountWaveform==='function')RL_STUDIO.waveform=rlMountWaveform(host,timeline);
  else if(RL_STUDIO.waveform)RL_STUDIO.waveform.update(timeline);
  RL_STUDIO.rangeIdentity='';RL_STUDIO.rangeFile='';RL_STUDIO.range={start:0,end:0};
  D('rlStudioLoop').checked=false;rlStudioRangePaint();rlStudioSegSay('');return;
 }
 if(!state||!state.file){
  RL_STUDIO.rangeIdentity='';RL_STUDIO.rangeFile='';RL_STUDIO.range={start:0,end:0};D('rlStudioLoop').checked=false;
  if(typeof rlMountWaveform==='function'&&!RL_STUDIO.waveform)RL_STUDIO.waveform=rlMountWaveform(host,{file:'',trackKey:'',duration:0,position:0,start:0,end:0,selection:true,rangeControls:false});
  else if(RL_STUDIO.waveform)RL_STUDIO.waveform.update({file:'',timelineOnly:false,trackKey:'',duration:0,position:0,start:0,end:0,selection:true,dragSelect:false});
  rlStudioRangePaint();rlStudioSegSay('播放一首曲目后即可设置同曲片段。');return;
 }
 var duration=rlStudioDuration(state),identity=rlStudioTrackIdentity();
 if(identity!==RL_STUDIO.rangeIdentity){
  RL_STUDIO.rangeIdentity=identity;RL_STUDIO.rangeFile=state.file;
  var loop=rlCompare.loop||{},same=rlStudioLoopMatches(loop,state);
  RL_STUDIO.range={start:same?Math.max(0,Math.min(Number(loop.start)||0,duration)):0,end:same&&Number(loop.end)>0?Math.max(0,Math.min(Number(loop.end),duration)):duration};
  D('rlStudioLoop').checked=same&&!!loop.enabled&&!!loop.repeat;rlStudioRangePaint();
 }
 var options={file:state.file,timelineOnly:false,disabled:false,clipStart:Number(state.cueStart)>=0?Number(state.cueStart):0,clipLength:Number(state.cueStart)>=0&&Number(state.cueEnd)>Number(state.cueStart)?Number(state.cueEnd)-Number(state.cueStart):0,trackKey:identity,duration:duration,position:Number((typeof rlLastStatus!=='undefined'&&rlLastStatus&&state&&rlLastStatus.current===state.file&&rlLastStatus.pos)||state.position)||0,start:RL_STUDIO.range.start,end:RL_STUDIO.range.end,selection:true,rangeControls:false,dragSelect:true,
  onRange:function(a,b,committed){rlStudioRangeChange(a,b,committed);},
  // 3.3.9：拖手柄/平移片段时跟手跳转，播放中即可听到该位置的声音。
  onScrub:function(v){if(!(duration>0))return;apiAct('/api/seek?pos='+encodeURIComponent(Math.max(0,Math.min(.9999,v/duration))),'').catch(function(){});},
  onSeek:function(v){if(!(duration>0))return;apiAct('/api/seek?pos='+encodeURIComponent(Math.max(0,Math.min(.9999,v/duration))),'').catch(function(e){rlStudioSegSay(e.message,true);});}};
 if(!RL_STUDIO.waveform&&typeof rlMountWaveform==='function')RL_STUDIO.waveform=rlMountWaveform(host,options);else if(RL_STUDIO.waveform)RL_STUDIO.waveform.update(options);
 // 3.3.9：判据要用实时状态（rlLastStatus / S），rlConsole.state 会滞后一拍，
 // 旧写法在已经播放时仍显示“播放或暂停后即可设置片段”，看起来像功能没生效。
 var live=rlStudioLiveStatus(state),playingNow=!!(state.playing||state.paused||(live&&live.playing)||(live&&live.paused)||(typeof S!=='undefined'&&S&&(S.playing||S.paused)));
 if(!playingNow||duration<=0)rlStudioSegSay('播放或暂停后即可标记片段');
 else rlStudioSegSay('');
 rlStudioSegRenderList();
}
function rlStudioRangePaint(){
 var state=rlStudioCurrent(),duration=rlStudioDuration(state),range=RL_STUDIO.range||{start:0,end:0};
 var ready=!!(!S.cd&&state&&state.file&&duration>0&&(state.playing||state.paused));
 [['rlStudioRangeStart','start'],['rlStudioRangeEnd','end']].forEach(function(p){var e=D(p[0]);if(!e)return;e.disabled=!!S.cd;e.max=duration||0;if(document.activeElement!==e)e.value=(p[1]==='start'?range.start:range.end).toFixed(2);});
 ['rlStudioSetStart','rlStudioSetEnd'].forEach(function(id){var e=D(id);if(e)e.disabled=!ready;});
 var saveBtn=D('rlStudioSegSave');if(saveBtn)saveBtn.disabled=!ready;
 var loop=D('rlStudioLoop');if(loop)loop.disabled=!!S.cd;
 var clear=D('rlStudioSegClear');if(clear)clear.disabled=!!S.cd||!(state&&state.file);
 rlSetText('rlStudioRangeReadout',ready?rlStudioTime(range.start)+' — '+rlStudioTime(range.end):'—');
 rlStudioSegRenderList();
}
function rlStudioRangeChange(start,end,committed,autoEnable){
 if(S.cd)return;
 var state=rlStudioCurrent(),duration=rlStudioDuration(state);
 if(!state||!state.file||!(state.playing||state.paused)||duration<=0){rlStudioSegSay('请先播放（或暂停）一首本地曲目，再设置片段。',true);rlStudioRangePaint();return;}
 var identity=rlStudioTrackIdentity();
 if(RL_STUDIO.rangeIdentity&&identity!==RL_STUDIO.rangeIdentity){rlStudioSegSay('曲目已切换，请重新设置片段。',true);return;}
 start=Math.max(0,Math.min(Number(start)||0,duration));end=Math.max(0,Math.min(Number(end)||0,duration));
 if(end<=start+0.05){rlStudioSegSay('终点必须晚于起点；请先把播放位置移到更靠后的位置，或直接输入终点秒数。',true);rlStudioRangePaint();return;}
 RL_STUDIO.range={start:start,end:end};rlStudioRangePaint();if(RL_STUDIO.waveform)RL_STUDIO.waveform.update({start:start,end:end});if(!committed)return;
 if(autoEnable!==false)D('rlStudioLoop').checked=true;
 var loop={file:state.file,start:start,end:end,enabled:1,repeat:D('rlStudioLoop').checked?1:0},version=++RL_STUDIO.rangeVersion;
 rlStudioSegSay('正在保存片段…');
 function send(retry){
  return rlConsole.refresh(true).then(function(current){
   if(rlStudioTrackIdentity()!==identity)throw Error(t('曲目已切换，请重新设置片段'));
   if(!(current.playing||current.paused)||!(Number(current.duration)>0))throw Error(t('播放已停止，片段未保存'));
   loop.expected_revision=String(current.revision);
   return rlCompare.setLoop(loop).catch(function(e){
    if(!retry&&/409|改变|刷新/.test(String(e&&e.message||'')))return rlConsole.refresh(true).then(function(c){loop.expected_revision=String(c.revision);return rlCompare.setLoop(loop);});
    throw e;
   });
  });
 }
 rlWorkbenchQueue.run(function(){return send(false);}).then(function(){
  if(version!==RL_STUDIO.rangeVersion)return;
  rlStudioSegSay(loop.repeat?'片段已保存并循环播放':'片段已保存（播到终点暂停）');
 }).catch(function(e){
  rlStudioSegSay('片段保存失败：'+(e&&e.message||'未知原因')+'。设置仍保留在界面上，可再点一次。',true);rlStudioSay(e.message,true);
 });
}
function rlStudioSetBoundary(which){
 var state=rlStudioCurrent(),duration=rlStudioDuration(state);
 if(!state||!state.file||!(state.playing||state.paused)||duration<=0){rlStudioSegSay('播放或暂停一首曲目后才能设起点/终点。',true);return;}
 var live=rlStudioLiveStatus(state),position=Math.max(0,Math.min(Number(live&&live.pos)||Number(S&&S.pos)||Number(state.position)||0,duration));
 if(which==='start'){
  var end=Number(RL_STUDIO.range&&RL_STUDIO.range.end)||duration;
  if(end<=position+0.05)end=duration;
  rlStudioRangeChange(position,end,true,true);
 }else{
  if(position<=0.05){rlStudioSegSay('当前位置在曲目开头，无法作为终点。请先播放/拖动到后面的位置。',true);return;}
  var start=Number(RL_STUDIO.range&&RL_STUDIO.range.start)||0;
  if(start>=position-0.05)start=0;
  rlStudioRangeChange(start,position,true,true);
 }
}
function rlStudioClearRange(){
 var state=rlStudioCurrent();
 if(!state||!state.file){rlStudioSegSay('当前没有可清除的片段。');return;}
 var version=++RL_STUDIO.rangeVersion;
 rlStudioSegSay('正在清除片段…');
 rlWorkbenchQueue.run(function(){return rlConsole.refresh(true).then(function(current){return rlCompare.setLoop({enabled:0,file:state.file,expected_revision:String(current.revision)});});}).then(function(){
  if(version!==RL_STUDIO.rangeVersion)return;
  var duration=rlStudioDuration(state);RL_STUDIO.range={start:0,end:duration};D('rlStudioLoop').checked=false;rlStudioRangePaint();if(RL_STUDIO.waveform)RL_STUDIO.waveform.update({start:0,end:duration});rlStudioSegSay('片段已清除；播放恢复整曲。');
 }).catch(function(e){rlStudioSegSay('清除失败：'+(e&&e.message||'未知原因'),true);});
}
function rlPaintStudio(frame){var studio=D('rlStudio');if(!studio)return;RL_STUDIO.frame=frame;studio.hidden=rlMode!=='pro';if(studio.hidden)return;rlSetText('rlStudioState',t(frame.status));D('rlStudioState').dataset.state=S.playing&&!S.paused?'running':'idle';rlSetText('rlStudioTrack',frame.title);var meta=frame.m?[frame.m.artist,frame.m.album||frame.m.folderName].filter(Boolean).join(' · '):(frame.file?parentFolder(frame.file):'');rlSetText('rlStudioMeta',meta);rlSetText('rlStudioMonitorTrack',frame.title);rlSetText('rlStudioMonitorMeta',meta);var cover=D('rlStudioCover');if(cover.dataset.image!==frame.bg){cover.dataset.image=frame.bg;cover.style.backgroundImage=frame.bg;}rlStudioSync();rlStudioSignal(studio,frame.facts);rlPaintStudioQueue();rlStudioWave();if(typeof rlPaintStudioMonitor==='function')rlPaintStudioMonitor(frame);}
function rlStudioSignal(studio,facts){var current=rlStudioCurrent(),key=facts?JSON.stringify([facts.current,facts.outRate,facts.outBits,facts.outMode,current&&current.revision]):'';if(studio.signalKey!==key){studio.signalKey=key;studio.readingAt=0;['rlStudioSource','rlStudioFilter','rlStudioOutput'].forEach(function(id){rlSetText(id,'');});['filter','output','dsd'].forEach(function(id){rlSetText('rlStudioReading_'+id,t(key?'等候实际信号':'等候播放'));});}if(!key||Date.now()-studio.readingAt<2000)return;studio.readingAt=Date.now();api('/api/signal').then(function(j){var s=j&&j.ok&&j.path;if(!studio.isConnected||studio.signalKey!==key||!s||s.src!==facts.current)return;rlSetText('rlStudioSource',[s.codec&&String(s.codec).toUpperCase(),s.inBits>0&&s.inBits+' bit'].filter(Boolean).join(' · '));rlSetText('rlStudioFilter',s.resample&&s.filter?s.filter:'');rlSetText('rlStudioOutput',s.device||'');rlSetText('rlStudioReading_filter',s.resample&&s.filter?s.filter:t('当前未重采样'));rlSetText('rlStudioReading_output',[s.outRate>0?s.outRate+' Hz':'',s.outBits>0?s.outBits+' bit':''].filter(Boolean).join(' / '));rlSetText('rlStudioReading_dsd',s.outMode==='dsd'?t('DSD 输出'):t('当前输出 PCM'));}).catch(function(){});}
function rlPaintStudioQueue(){var host=D('rlStudioQueue');if(!host)return;}
)STUDIO";}
} // namespace rta::net
