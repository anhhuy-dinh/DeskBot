// The phone settings page (single self-contained HTML file, no external resources).
#pragma once

namespace pet {

inline constexpr const char kPetWebPage[] = R"HTML(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#000000"><meta name="apple-mobile-web-app-capable" content="yes">
<title>DeskBot</title>
<style>
:root{--a:#35e6ff;--bg:#0b0d10;--card:#15191e;--t:#e8eef3;--m:#8b98a5}
*{box-sizing:border-box}body{margin:0;font:16px/1.4 -apple-system,system-ui,sans-serif;background:var(--bg);color:var(--t)}
header{padding:20px 16px 8px;display:flex;align-items:center;gap:12px}
header h1{margin:0;font-size:22px}#mood{color:var(--m);font-size:14px}
.face{width:44px;height:44px;border-radius:50%;background:#000;display:flex;gap:6px;align-items:center;justify-content:center}
.face i{width:10px;height:14px;border-radius:5px;background:var(--a);display:block}
main{padding:8px 12px 40px;max-width:520px;margin:auto}
section{background:var(--card);border-radius:16px;padding:14px 16px;margin:12px 0}
h2{font-size:13px;text-transform:uppercase;letter-spacing:.06em;color:var(--m);margin:0 0 10px}
.row{display:flex;justify-content:space-between;align-items:center;margin:8px 0;gap:12px}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
button,select,input[type=text]{font:inherit;color:var(--t);background:#222932;border:1px solid #2d3641;border-radius:12px;padding:10px}
button:active{background:var(--a);color:#000}
input[type=range]{width:60%;accent-color:var(--a)}
.stat{display:grid;grid-template-columns:1fr 1fr;gap:6px 12px;font-size:15px}.stat b{font-weight:600}
#snap{width:100%;max-width:260px;aspect-ratio:1;border-radius:50%;background:#000;display:block;margin:6px auto}
small{color:var(--m)}
</style></head><body>
<header><div class="face"><i></i><i></i></div><div><h1 id="name">DeskBot</h1><div id="mood">connecting…</div></div></header>
<main>
<section><h2>Status</h2><div class="stat">
<span>Expression</span><b id="s_expr">–</b><span>Mood</span><b id="s_mood">–</b>
<span>Happiness</span><b id="s_happy">–</b><span>Battery</span><b id="s_batt">–</b>
<span>Idle</span><b id="s_idle">–</b><span>SD card</span><b id="s_sd">–</b></div></section>

<section><h2>Make it react</h2><div class="grid">
<button data-e="happy">Happy</button><button data-e="love">Love</button><button data-e="surprised">Surprise</button>
<button data-e="angry">Angry</button><button data-e="sad">Sad</button><button data-e="dizzy">Dizzy</button>
<button data-e="confused">Confused</button><button data-e="wink">Wink</button><button data-e="sleepy">Sleepy</button>
</div><div class="grid" style="margin-top:8px">
<button data-ev="pet">Pet it</button><button data-ev="tap">Poke</button><button data-ev="shake">Shake</button></div></section>

<section><h2>Apps</h2><div class="grid">
<button data-s="eyes">Face</button><button data-s="clock">Clock</button><button data-s="dice">Dice</button>
<button data-s="coin">Coin</button><button data-s="ttt">Tic-tac-toe</button><button data-s="menu">Menu</button></div></section>

<section><h2>Look</h2>
<div class="row"><span>Theme</span><select id="theme"></select></div>
<div class="row"><span>Brightness</span><input type="range" id="brightness" min="5" max="100"></div>
<div class="row"><span>Volume</span><input type="range" id="volume" min="0" max="100"></div>
<div class="row"><span>Sounds</span><input type="checkbox" id="sound"></div>
<div class="row"><span>Sleep after (min)</span><input type="range" id="sleep_minutes" min="1" max="30"></div>
<div class="row"><span>Wake after nap (min, 0 = never)</span><input type="range" id="nap_minutes" min="0" max="120"></div>
<div class="row"><span>Night (no nap wake-ups)</span><span><input type="number" id="night_start" min="0" max="23" style="width:3.5em"> to <input type="number" id="night_end" min="0" max="23" style="width:3.5em"> h</span></div>
<div class="row"><span>Screen rotation</span><select id="rotation"><option value="0">0°</option><option value="90">90° ↻</option><option value="180">180°</option><option value="270">270° ↻</option></select></div>
<div class="row"><span>Name</span><input type="text" id="nm" maxlength="24" style="width:55%"></div>
</section>

<section><h2>Screen preview</h2><img id="snap" alt=""><div class="row"><button id="refresh" style="width:100%">Refresh preview</button></div>
<small>Colours in the preview are approximate.</small></section>

<section><h2>Clock</h2><div class="row"><span id="clk">–</span><button id="synct">Sync time from phone</button></div></section>
</main>
<script>
const $=id=>document.getElementById(id);
const post=(u,b)=>fetch(u,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)}).then(r=>r.json()).catch(()=>{});
let editing=false;
function show(s){
 $('name').textContent=s.name;$('mood').textContent=s.asleep?'sleeping… zzz':'feeling '+s.mood;
 $('s_expr').textContent=s.expression;$('s_mood').textContent=s.mood;$('s_happy').textContent=Math.round(s.happiness*100)+'%';
 $('s_batt').textContent=(s.battery<0?'–':s.battery+'%')+(s.charging?' ⚡':'');$('s_idle').textContent=s.idle_s+' s';
 $('s_sd').textContent=s.sd?(s.sd_free_mb!=null?(s.sd_free_mb/1024).toFixed(1)+' of '+(s.sd_total_mb/1024).toFixed(1)+' GB free':'yes'):'no';
 if(!editing){$('brightness').value=s.brightness;$('volume').value=s.volume;$('sound').checked=s.sound;
  $('sleep_minutes').value=s.sleep_minutes;$('nap_minutes').value=s.nap_minutes;$('night_start').value=s.night_start;$('night_end').value=s.night_end;$('rotation').value=s.rotation;$('theme').value=s.theme;if(document.activeElement!==$('nm'))$('nm').value=s.name;}
 $('clk').textContent=s.time>1.6e9?new Date(s.time*1000).toLocaleString():'not set';
}
function poll(){fetch('/api/status').then(r=>r.json()).then(show).catch(()=>{$('mood').textContent='offline?'})}
function syncTime(){return post('/api/time',{epoch:Math.floor(Date.now()/1000),tz_offset_min:-new Date().getTimezoneOffset()})}
fetch('/api/themes').then(r=>r.json()).then(j=>{for(const t of j.themes){const o=document.createElement('option');o.value=o.textContent=t;$('theme').appendChild(o)}poll()});
document.querySelectorAll('[data-e]').forEach(b=>b.onclick=()=>post('/api/action',{expression:b.dataset.e}));
document.querySelectorAll('[data-ev]').forEach(b=>b.onclick=()=>post('/api/action',{event:b.dataset.ev}));
document.querySelectorAll('[data-s]').forEach(b=>b.onclick=()=>post('/api/action',{screen:b.dataset.s}));
$('theme').onchange=e=>post('/api/settings',{theme:e.target.value});
for(const k of ['brightness','volume','sleep_minutes','nap_minutes','night_start','night_end']){const el=$(k);el.oninput=()=>editing=true;
 el.onchange=()=>{editing=false;post('/api/settings',{[k]:+el.value}).then(s=>s&&show(s))}}
$('rotation').onchange=e=>post('/api/settings',{rotation:+e.target.value});
$('sound').onchange=e=>post('/api/settings',{sound:e.target.checked});
$('nm').onchange=e=>post('/api/settings',{name:e.target.value});
$('refresh').onclick=()=>{$('snap').src='/api/snapshot?'+Date.now()};
$('synct').onclick=()=>syncTime().then(poll);
syncTime();setInterval(poll,2000);
</script></body></html>)HTML";

}  // namespace pet
