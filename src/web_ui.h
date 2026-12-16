#pragma once
// Single-page control app served from flash. Talks to /ws (see handleCommand in master.cpp).
static const char INDEX_HTML[] = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<meta name="theme-color" content="#0b0b12">
<title>DMX Master</title>
<style>
:root{--bg:#0b0b12;--card:#15151f;--line:#262634;--txt:#e8e8f0;--dim:#8a8aa0;--acc:#7c5cff;--acc2:#00e5ff;--bad:#ff3b5c;--ok:#2bff88}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:radial-gradient(1200px 600px at 50% -200px,#1d1540,var(--bg));color:var(--txt);font:15px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;min-height:100vh}
header{position:sticky;top:0;z-index:5;padding:10px 14px 8px;background:#0b0b12dd;backdrop-filter:blur(10px);border-bottom:1px solid var(--line)}
.top{display:flex;align-items:center;gap:10px}
header h1{font-size:17px;margin:0;flex:1;letter-spacing:.5px}
.dot{width:10px;height:10px;border-radius:50%;background:var(--bad);box-shadow:0 0 8px var(--bad)}
.dot.on{background:var(--ok);box-shadow:0 0 8px var(--ok)}
#sel{display:grid;grid-template-columns:1.3fr repeat(4,1fr);gap:6px;margin-top:8px}
#sel button{position:relative;padding:8px 0;font-weight:700}
#sel button i{position:absolute;top:5px;right:6px;width:7px;height:7px;border-radius:50%;background:#444}
#sel button i.up{background:var(--ok);box-shadow:0 0 6px var(--ok)}
main{max-width:560px;margin:auto;padding:12px;display:grid;gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:16px;padding:14px}
.card h2{margin:0 0 10px;font-size:13px;text-transform:uppercase;letter-spacing:1.5px;color:var(--dim);display:flex;justify-content:space-between;gap:8px}
button{background:#22222f;color:var(--txt);border:1px solid var(--line);border-radius:10px;padding:10px 12px;font:inherit;cursor:pointer;transition:.15s}
button:active{transform:scale(.96)}
button.on{background:var(--acc);border-color:var(--acc);box-shadow:0 0 14px #7c5cff88}
#bo{background:#2a1118;border-color:#5a1a28;font-weight:700}
#bo.on{background:var(--bad);border-color:var(--bad);box-shadow:0 0 16px var(--bad)}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(95px,1fr));gap:8px}
.row{display:grid;grid-template-columns:92px 1fr 44px;align-items:center;gap:8px;margin:6px 0}
.row label{color:var(--dim);font-size:13px}
.row output{text-align:right;font-variant-numeric:tabular-nums;font-size:13px}
input[type=range]{-webkit-appearance:none;appearance:none;width:100%;height:28px;background:transparent}
input[type=range]::-webkit-slider-runnable-track{height:6px;border-radius:3px;background:var(--trk,linear-gradient(90deg,#333,var(--acc)))}
input[type=range]::-moz-range-track{height:6px;border-radius:3px;background:var(--trk,linear-gradient(90deg,#333,var(--acc)))}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:22px;height:22px;margin-top:-8px;border-radius:50%;background:#fff;box-shadow:0 0 0 3px #0006}
input[type=range]::-moz-range-thumb{width:22px;height:22px;border-radius:50%;background:#fff;border:0}
#pad{position:relative;width:100%;aspect-ratio:2/1;border-radius:12px;touch-action:none;overflow:hidden;
 background:linear-gradient(#ffffff10 1px,transparent 1px) 0 0/12.5% 25%,linear-gradient(90deg,#ffffff10 1px,transparent 1px) 0 0/12.5% 25%,radial-gradient(circle at 50% 50%,#24204a,#101018);border:1px solid var(--line)}
#pad .k{position:absolute;width:26px;height:26px;margin:-13px 0 0 -13px;border-radius:50%;pointer-events:none;display:flex;align-items:center;justify-content:center;font-size:11px;font-weight:700}
#knob{background:#fff;box-shadow:0 0 18px var(--acc2),0 0 4px #fff;z-index:2}
.ghost{border:2px solid var(--gc);color:var(--gc);opacity:.85}
.xyinfo{display:flex;justify-content:space-between;color:var(--dim);font-size:13px;margin:8px 0}
.nudge{display:grid;grid-template-columns:repeat(5,1fr);gap:6px}
.led{border-color:var(--c);color:var(--c);font-weight:600}
.led.lit{background:var(--c);color:#000;box-shadow:0 0 16px var(--c)}
#raw{display:grid;grid-template-columns:repeat(auto-fill,minmax(70px,1fr));gap:6px}
#raw div{background:#0f0f18;border:1px solid var(--line);border-radius:8px;padding:6px;text-align:center;font-size:11px;color:var(--dim)}
#raw b{display:block;font-size:17px;color:var(--txt);font-variant-numeric:tabular-nums}
input[type=text],input[type=password],input[type=number],select{background:#0f0f18;color:var(--txt);border:1px solid var(--line);border-radius:10px;padding:10px;font:inherit;width:100%}
.inl{display:flex;gap:8px;align-items:center}
small{color:var(--dim)}
.node{display:grid;grid-template-columns:1fr 92px auto;gap:8px;align-items:center;padding:8px 0;border-top:1px solid var(--line)}
.node:first-child{border-top:0}
.node .m{font-family:ui-monospace,monospace;font-size:13px}
.node .st{font-size:12px;color:var(--dim)}
.off .m{opacity:.45}
.node .acts{display:flex;gap:6px}
.node .acts button{padding:8px 10px;font-size:13px}
#otamsg{margin-top:8px;font-size:13px;color:var(--acc2);min-height:1em}
.bar{height:6px;border-radius:3px;background:#0f0f18;overflow:hidden;margin-top:6px}
.bar div{height:100%;width:0;background:linear-gradient(90deg,var(--acc),var(--acc2));transition:width .2s}
.meter{flex:1;height:14px;border-radius:7px;background:#0f0f18;overflow:hidden;border:1px solid var(--line)}
.meter div{height:100%;width:0;background:linear-gradient(90deg,#2bff88,#ffd500 70%,#ff3b5c);transition:width .1s}
#beat{width:18px;height:18px;border-radius:50%;background:#2a2a38;flex:none;transition:background .25s,box-shadow .25s}
#beat.hit{background:var(--acc2);box-shadow:0 0 18px var(--acc2);transition:none}
#bpm{min-width:64px;text-align:right;font-variant-numeric:tabular-nums;font-size:13px}
</style></head><body>
<header>
 <div class="top"><div class="dot" id="dot"></div><h1>✦ DMX Master</h1><button id="bo">BLACKOUT</button></div>
 <div id="sel"></div>
</header>
<main>

<section class="card"><h2>Position <span id="deg"></span></h2>
 <div id="pad"><div class="k" id="knob"></div></div>
 <div class="xyinfo"><span>pan <b id="pv">0</b></span><span>white = set · rings = live</span><span>tilt <b id="tv">0</b></span></div>
 <div class="nudge">
  <button data-n="-1,0">◀</button><button data-n="0,-1">▲</button><button id="center">●</button><button data-n="0,1">▼</button><button data-n="1,0">▶</button>
 </div>
 <div id="sl-move"></div>
</section>

<section class="card"><h2>Color</h2>
 <div class="grid" id="sw"></div>
 <div id="sl-color"></div>
</section>

<section class="card"><h2>Effects <small>all fixtures</small></h2>
 <div class="grid" id="fx"></div>
 <div id="sl-fx"></div>
</section>

<section class="card"><h2>Sound <span id="mic"></span></h2>
 <div class="inl"><div id="beat"></div><div class="meter"><div id="lvl"></div></div><span id="bpm">– BPM</span></div>
 <div class="grid" style="margin-top:10px"><button id="ms">Music sync</button></div>
 <div id="sl-snd"></div>
 <small>♪ effects react to every beat. Music sync locks the other effects to the tempo
 (FX speed picks 8 / 4 / 2 beats per move). Wave &gt; 0 makes the fixtures take turns.</small>
</section>

<section class="card"><h2>Strobe</h2><div id="sl-strobe"></div></section>

<section class="card"><h2>Lasers</h2>
 <div class="grid"><button id="lr">Red laser</button><button id="lg">Green laser</button></div>
 <div id="sl-laser"></div>
</section>

<section class="card"><h2>Built-in programs</h2><div class="grid" id="mac"></div></section>

<section class="card"><h2>Fixtures <span id="wch"></span></h2>
 <div id="nodes"></div>
 <small>Each node remembers its number. Identify flashes that fixture white for 3 s.
 Update: the node joins WiFi, then Flash sends it <b>.pio/build/node/firmware.bin</b>.</small>
 <div id="otamsg"></div><div class="bar"><div id="otabar"></div></div>
</section>

<section class="card"><h2>DMX out <span id="fps"></span></h2>
 <div id="raw"></div>
 <div class="inl" style="margin-top:10px"><small style="white-space:nowrap">Start address (all)</small>
  <input type="number" id="addr" min="1" max="500"><button id="setaddr">Set</button></div>
</section>

<section class="card"><h2>Network <span id="net"></span></h2>
 <form method="post" action="/wifi" style="display:grid;gap:8px">
  <input type="text" name="ssid" placeholder="Home WiFi name (empty = AP only)" autocomplete="off">
  <input type="password" name="pass" placeholder="Password">
  <button>Save &amp; reboot</button>
 </form>
 <h2 style="margin-top:16px">MQTT / Home Assistant <span id="mqs"></span></h2>
 <form id="mqf" style="display:grid;gap:8px">
  <div class="inl"><input type="text" name="host" placeholder="Broker IP (e.g. HA's IP)" autocomplete="off" style="flex:3">
   <input type="number" name="port" placeholder="1883" style="flex:1"></div>
  <div class="inl"><input type="text" name="user" placeholder="User" autocomplete="off">
   <input type="password" name="pass" placeholder="Password (empty = keep)"></div>
  <button>Save MQTT</button>
 </form>
 <div class="inl" style="margin-top:12px"><small style="flex:1">Master firmware <b id="ver"></b></small>
  <button id="updm">Update master…</button></div>
 <small>Use <b>.pio/build/master/firmware.bin</b></small>
</section>
<input type="file" id="fwfile" accept=".bin" hidden>
</main>
<script>
const $=id=>document.getElementById(id);
const NF=4,NAMES=['Pan','Tilt','Speed','Dimmer','Strobe','Red','Green','Blue','White','Laser R','Laser G','Y-Strobe','Macro'];
const GC=['#00e5ff','#ff4fd8','#ffd500','#2bff88'];
let ws,S=null,mask=(1<<NF)-1;const touched={},pend=new Map();
const focus=()=>{for(let i=0;i<NF;i++)if(mask&(1<<i))return i;return 0};
const busy=k=>touched[k]&&Date.now()-touched[k]<700;
function send(k,m){touched[k]=Date.now();pend.set(k,m)}
setInterval(()=>{if(ws&&ws.readyState===1){for(const m of pend.values())ws.send(m);pend.clear()}},40);
function connect(){ws=new WebSocket(`ws://${location.host}/ws`);
 ws.onopen=()=>$('dot').classList.add('on');
 ws.onclose=()=>{$('dot').classList.remove('on');setTimeout(connect,1000)};
 ws.onmessage=e=>apply(JSON.parse(e.data));}

// ---- fixture selector ----
const selBtns=[];
{const a=document.createElement('button');a.textContent='All';a.onclick=()=>{mask=(1<<NF)-1;selChanged()};$('sel').appendChild(a);selBtns.push(a);
 for(let i=0;i<NF;i++){const b=document.createElement('button');b.innerHTML=`${i+1}<i></i>`;b.style.color=GC[i];
  b.onclick=()=>{const all=mask==(1<<NF)-1;mask=all?(1<<i):(mask^(1<<i));if(!mask)mask=1<<i;selChanged()};$('sel').appendChild(b);selBtns.push(b)}}
function selChanged(){selBtns[0].classList.toggle('on',mask==(1<<NF)-1);
 for(let i=0;i<NF;i++)selBtns[i+1].classList.toggle('on',mask!=(1<<NF)-1&&!!(mask&(1<<i)));
 for(const k in touched)delete touched[k];if(S)apply(S)}

// ---- sliders ----
const sliders={};
function slider(host,key,label,max,cmd,trk,fmt,min=0){
 const r=document.createElement('div');r.className='row';
 r.innerHTML=`<label>${label}</label><input type="range" min="${min}" max="${max}"><output>0</output>`;
 const i=r.querySelector('input'),o=r.querySelector('output');
 if(trk)i.style.setProperty('--trk',trk);
 const show=v=>o.textContent=fmt?fmt(v):v;
 i.oninput=()=>{show(+i.value);send(key,cmd(+i.value))};
 $(host).appendChild(r);sliders[key]={i,show};}
const ch=c=>v=>`c,${mask},${c},${v}`;
const off10=v=>v<10?'off':v;
slider('sl-move','c2','Move speed',255,ch(2),'linear-gradient(90deg,#00e5ff,#333)',v=>v<20?'fast':v>235?'slow':v);
slider('sl-color','c3','Dimmer',255,ch(3),'linear-gradient(90deg,#111,#fff)');
slider('sl-color','c5','Red',255,ch(5),'linear-gradient(90deg,#111,#ff2a2a)');
slider('sl-color','c6','Green',255,ch(6),'linear-gradient(90deg,#111,#2aff5a)');
slider('sl-color','c7','Blue',255,ch(7),'linear-gradient(90deg,#111,#2a6bff)');
slider('sl-color','c8','White',255,ch(8),'linear-gradient(90deg,#111,#fff)');
slider('sl-fx','fs','FX speed',100,v=>`fs,${v}`,null,null,1);
slider('sl-fx','fz','FX size',127,v=>`fz,${v}`);
slider('sl-fx','sp','Wave',100,v=>`sp,${v}`,'linear-gradient(90deg,#333,#ff4fd8)',v=>v?v+'%':'sync');
slider('sl-snd','ss','Sensitivity',100,v=>`ss,${v}`,'linear-gradient(90deg,#333,#00e5ff)',null,1);
slider('sl-strobe','c4','Beam strobe',255,ch(4),'linear-gradient(90deg,#333,#fff)',off10);
slider('sl-strobe','c11','Yellow strobe',255,ch(11),'linear-gradient(90deg,#333,#ffd500)',v=>v<10?'off':(1+(v-10)*19/245).toFixed(1)+'Hz');
slider('sl-laser','c9','Red laser',255,ch(9),'linear-gradient(90deg,#111,#ff0030)');
slider('sl-laser','c10','Green laser',255,ch(10),'linear-gradient(90deg,#111,#00ff40)');

// ---- XY pad ----
const pad=$('pad');let pan=128,tilt=64;const ghosts=[];
for(let i=0;i<NF;i++){const g=document.createElement('div');g.className='k ghost';g.textContent=i+1;g.style.setProperty('--gc',GC[i]);pad.appendChild(g);ghosts.push(g)}
function place(el,p,t){el.style.left=(p/255*100)+'%';el.style.top=(t/255*100)+'%'}
function showXY(){place($('knob'),pan,tilt);$('pv').textContent=pan;$('tv').textContent=tilt;
 $('deg').textContent=`${Math.round(pan/255*360)}° / ${Math.round(tilt/255*180)}°`}
const sendXY=()=>{showXY();send('p',`p,${mask},${pan},${tilt}`)};
function padAt(e){const r=pad.getBoundingClientRect();
 pan=Math.round(Math.min(1,Math.max(0,(e.clientX-r.left)/r.width))*255);
 tilt=Math.round(Math.min(1,Math.max(0,(e.clientY-r.top)/r.height))*255);sendXY()}
pad.onpointerdown=e=>{pad.setPointerCapture(e.pointerId);padAt(e)};
pad.onpointermove=e=>{if(e.buttons)padAt(e)};
document.querySelectorAll('[data-n]').forEach(b=>b.onclick=()=>{const[dp,dt]=b.dataset.n.split(',').map(Number);
 pan=Math.min(255,Math.max(0,pan+dp));tilt=Math.min(255,Math.max(0,tilt+dt));sendXY()});
$('center').onclick=()=>{pan=128;tilt=128;sendXY()};

// ---- colours: each LED colour is a separate emitter, so plain on/off toggles ----
const LEDS=[['Red',5,'#ff2a2a'],['Green',6,'#2aff5a'],['Blue',7,'#2a6bff'],['White',8,'#ffffff']];
function setCh(c,v){const k='c'+c;sliders[k].i.value=v;sliders[k].show(v);send(k,`c,${mask},${c},${v}`)}
LEDS.forEach(([n,c,col])=>{const b=document.createElement('button');b.className='led';b.textContent=n;b.style.setProperty('--c',col);
 b.onclick=()=>{const on=!b.classList.contains('lit');b.classList.toggle('lit',on);setCh(c,on?255:0)};$('sw').appendChild(b)});
{const b=document.createElement('button');b.textContent='All off';b.onclick=()=>[5,6,7,8].forEach(c=>setCh(c,0));$('sw').appendChild(b)}

// ---- effects / macros / toggles ----
const FX=['Off','Circle','Figure 8','Pan sweep','Color fade','Party','Color chase','♪ Beat color','♪ Beat flash','♪ Beat jump','♪ Music level'];
FX.forEach((n,i)=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>send('e',`e,${i}`);$('fx').appendChild(b)});
const MAC=[['DMX control',0],['Auto 1',75],['Auto 2',125],['Sound 1',175],['Sound 2',225],['Reset',255]];
MAC.forEach(([n,v])=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>send('c12',`c,${mask},12,${v}`);$('mac').appendChild(b)});
$('bo').onclick=()=>send('k',`k,${S&&S.bo?0:1}`);
$('ms').onclick=()=>send('ms',`ms,${S&&S.ms?0:1}`);
const laserT=(id,c)=>$(id).onclick=()=>setCh(c,S&&S.ch[focus()][c]>0?0:255);
laserT('lr',9);laserT('lg',10);
$('setaddr').onclick=()=>send('a',`a,${$('addr').value}`);
NAMES.forEach((n,i)=>{const d=document.createElement('div');d.innerHTML=`${i+1} ${n}<b id="r${i}">0</b>`;$('raw').appendChild(d)});

// ---- fixtures / nodes ----
function renderNodes(s){
 const up=[true,false,false,false];
 let h=`<div class="node"><div><div class="m">Fixture 1 · master <small>v${s.ver}</small></div><div class="st">wired DMX</div></div><div></div><div class="acts"><button data-id="-1">Identify</button></div></div>`;
 s.nodes.sort((a,b)=>a.s-b.s||a.m.localeCompare(b.m)).forEach(n=>{const on=n.a<3;if(on)up[n.s]=true;
  const opts=[1,2,3].map(k=>`<option value="${k}"${k==n.s?' selected':''}>Fixture ${k+1}</option>`).join('');
  const ota=n.o==1?'joining WiFi…':n.o==2?`update ready · ${n.ip}`:n.o==3?'WiFi join failed':'';
  const ub=n.o==2?`<button data-fl="${n.ip}" data-nm="Fixture ${n.s+1}">Flash…</button>`:n.o==1?'':`<button data-ota="${n.i}">Update</button>`;
  h+=`<div class="node${on?'':' off'}"><div><div class="m">${n.m.slice(9)} <small>v${n.v}</small></div><div class="st">${on?`${n.r} dBm · ${n.q} fps`:`offline ${n.a}s`}${ota?' · '+ota:''}</div></div>
  <select data-as="${n.i}">${opts}</select><div class="acts"><button data-id="${n.i}">Identify</button>${ub}</div></div>`});
 if(!s.nodes.length)h+=`<div class="node"><small>No nodes heard yet. Power one on — it finds the channel by itself.</small></div>`;
 const box=$('nodes');if(box.contains(document.activeElement)&&document.activeElement.tagName=='SELECT')return up;
 box.innerHTML=h;
 box.querySelectorAll('[data-id]').forEach(b=>b.onclick=()=>send('id'+b.dataset.id,`id,${b.dataset.id}`));
 box.querySelectorAll('[data-ota]').forEach(b=>b.onclick=()=>send('ota'+b.dataset.ota,`ota,${b.dataset.ota}`));
 box.querySelectorAll('[data-fl]').forEach(b=>b.onclick=()=>pickFw(`http://${b.dataset.fl}/update`,b.dataset.nm));
 box.querySelectorAll('[data-as]').forEach(x=>x.onchange=()=>send('as'+x.dataset.as,`as,${x.dataset.as},${x.value}`));
 return up;}

// ---- firmware upload (master: same origin, node: straight to its IP) ----
let fwTarget=null;
function pickFw(url,name){fwTarget={url,name};$('fwfile').value='';$('fwfile').click()}
$('updm').onclick=()=>pickFw('/update','Master');
$('fwfile').onchange=()=>{const f=$('fwfile').files[0];if(!f||!fwTarget)return;const{url,name}=fwTarget;
 const msg=t=>$('otamsg').textContent=`${name}: ${t}`,bar=p=>$('otabar').style.width=p+'%';
 const x=new XMLHttpRequest();x.open('POST',url);
 x.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round(e.loaded/e.total*100);bar(p);msg(`uploading ${p}%`)}};
 x.onload=()=>{bar(x.status==200?100:0);msg(x.status==200?'done, rebooting…':'failed – '+x.responseText)};
 x.onerror=()=>{bar(0);msg('connection error')};
 const fd=new FormData();fd.append('firmware',f,f.name);msg('uploading…');x.send(fd)};

// ---- MQTT settings ----
fetch('/mqtt').then(r=>r.json()).then(m=>{const f=$('mqf');f.host.value=m.host;f.port.value=m.port;f.user.value=m.user}).catch(()=>{});
$('mqf').onsubmit=e=>{e.preventDefault();fetch('/mqtt',{method:'POST',body:new URLSearchParams(new FormData($('mqf')))})
 .then(()=>{$('mqf').pass.value='';$('mqs').textContent='saved…'})};

// ---- incoming state ----
let lastNodes='',lastBc=null,beatT=0;
function apply(s){S=s;const f=focus(),c=s.ch[f];
 for(const k in sliders){if(busy(k))continue;
  const v=k[0]=='c'?c[+k.slice(1)]:s[k];sliders[k].i.value=v;sliders[k].show(v)}
 if(!busy('p')){pan=c[0];tilt=c[1];showXY()}
 ghosts.forEach((g,i)=>place(g,s.out[i][0],s.out[i][1]));
 [...$('fx').children].forEach((b,i)=>b.classList.toggle('on',i==s.fx));
 const m=c[12];const mi=m<50?0:m<100?1:m<150?2:m<200?3:m<250?4:5;
 [...$('mac').children].forEach((b,i)=>b.classList.toggle('on',i==mi));
 $('bo').classList.toggle('on',!!s.bo);
 $('ms').classList.toggle('on',!!s.ms);
 $('mic').textContent=s.mic?'mic ✓':'no mic signal';$('lvl').style.width=s.lv+'%';
 $('bpm').textContent=s.bpm?s.bpm+' BPM':'– BPM';
 if(lastBc!==null&&s.bc!==lastBc){const b=$('beat');b.classList.add('hit');clearTimeout(beatT);beatT=setTimeout(()=>b.classList.remove('hit'),90)}
 lastBc=s.bc;
 [...$('sw').querySelectorAll('.led')].forEach((b,i)=>b.classList.toggle('lit',c[5+i]>0));
 $('lr').classList.toggle('on',c[9]>0);$('lg').classList.toggle('on',c[10]>0);
 s.out[f].forEach((v,i)=>$('r'+i).textContent=v);
 $('fps').textContent=`fixture ${f+1} · addr ${s.addr} · ${s.fps} fps`;
 if(document.activeElement!==$('addr'))$('addr').value=s.addr;
 $('net').textContent=s.net+(s.rssi?` ${s.rssi}dBm`:'');
 $('wch').textContent=`WiFi ch ${s.wch}`;$('ver').textContent=s.ver;
 $('mqs').textContent=['off','connecting…','connected ✓'][s.mq]||'';
 const nk=JSON.stringify(s.nodes);
 if(nk!==lastNodes){lastNodes=nk;const up=renderNodes(s);up.forEach((u,i)=>selBtns[i+1].querySelector('i').classList.toggle('up',u))}}
selChanged();showXY();connect();
</script></body></html>)HTML";
