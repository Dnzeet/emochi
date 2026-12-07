#pragma once
#include <Arduino.h>

// QR Code Version 2-L (25x25) untuk "http://192.168.4.1"
static const uint32_t QR_URL[25] = {
  0x1FC437F, 0x1048A41, 0x174225D, 0x175985D, 0x1749F5D,
  0x1047641, 0x1FD557F, 0x0012300, 0x1DF10C4, 0x1B8B861,
  0x0FC7577, 0x17BDDF2, 0x166676B, 0x0EAE4E9, 0x14D09B7,
  0x0C0E2EA, 0x12F93F8, 0x001791F, 0x1FD7753, 0x1055F1B,
  0x17565F1, 0x174A794, 0x1758B99, 0x105E19A, 0x1FD91E3
};

static const char WEB_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head>
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<title>Emochi Studio</title>
<style>
*{box-sizing:border-box;font-family:system-ui,-apple-system,sans-serif}
body{margin:0;padding:14px;background:#0d1117;color:#e6edf3;max-width:440px;margin:auto}
h2{margin:0 0 10px;font-size:18px;display:flex;justify-content:space-between;align-items:center}
.badge{background:#1f6feb;padding:3px 9px;border-radius:12px;font-size:12px}
.stats{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px}
.st{background:#161b22;border:1px solid #30363d;border-radius:10px;padding:6px;text-align:center}
.st b{display:block;font-size:14px;color:#58a6ff}
.st span{font-size:10px;color:#8b949e}
#pad{width:100%;height:160px;background:radial-gradient(circle at center,#1c2430,#0d1117);border:2px solid #30363d;border-radius:16px;touch-action:none;display:flex;align-items:center;justify-content:center;color:#8b949e;font-size:13px;position:relative;overflow:hidden;margin-bottom:10px}
#dot{width:22px;height:22px;border-radius:50%;background:#58a6ff;box-shadow:0 0 14px #58a6ff;position:absolute;pointer-events:none;transform:translate(-50%,-50%);left:50%;top:50%}
.row{display:flex;gap:6px;margin-bottom:10px}
input{flex:1;padding:10px;border-radius:10px;border:1px solid #30363d;background:#161b22;color:#fff;font-size:14px}
button{padding:9px 11px;border-radius:10px;border:1px solid #30363d;background:#21262d;color:#e6edf3;font-size:12px;cursor:pointer}
button:active{background:#1f6feb}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px}
.sec{font-size:11px;color:#8b949e;margin:8px 0 4px;text-transform:uppercase;letter-spacing:.5px}
.sw{display:flex;gap:8px;margin-bottom:10px}
.sw button{flex:1;height:32px;border-radius:8px;border:2px solid #30363d}
</style></head><body>
<h2><span>Emochi Studio</span><span class="badge" id="clk">--:--</span></h2>
<div class="stats">
  <div class="st"><b id="at">--</b><span>Attn</span></div>
  <div class="st"><b id="en">--</b><span>Energy</span></div>
  <div class="st"><b id="bt">--</b><span>Batt</span></div>
</div>
<div id="pad"><div id="dot"></div><span>Geser: gerakkan mata &bull; Tap: colek</span></div>
<div class="row">
  <input id="msg" maxlength="40" placeholder="Kirim pesan ke layar Emochi...">
  <button onclick="say()">Kirim</button>
</div>
<div class="sec">Warna Tema Mochi</div>
<div class="sw">
  <button style="background:#fff;color:#000" onclick="theme(0)">Klasik</button>
  <button style="background:#5ecfff;color:#000" onclick="theme(1)">Cyber</button>
  <button style="background:#ff9ec4;color:#000" onclick="theme(2)">Sakura</button>
  <button style="background:#56f08a;color:#000" onclick="theme(3)">Matrix</button>
  <button style="background:#ffd447;color:#000" onclick="theme(4)">Amber</button>
</div>
<div class="sec">Mode Layar</div>
<div class="grid">
  <button onclick="mode(0)">Mode Pet</button>
  <button onclick="mode(1)">Jam Meja</button>
  <button onclick="mode(2)">Pomodoro 25m</button>
</div>
<script>
const pad=document.getElementById('pad'),dot=document.getElementById('dot');
let lastSend=0,moved=false;
function syncTime(){
  const d=new Date();
  fetch(`/api/time?h=${d.getHours()}&m=${d.getMinutes()}&s=${d.getSeconds()}`).catch(()=>{});
}
function sendLook(cx,cy){
  const r=pad.getBoundingClientRect();
  const nx=Math.max(-1,Math.min(1,((cx-r.left)/r.width)*2-1));
  const ny=Math.max(-1,Math.min(1,((cy-r.top)/r.height)*2-1));
  dot.style.left=((nx+1)*50)+'%'; dot.style.top=((ny+1)*50)+'%';
  const now=Date.now();
  if(now-lastSend>55){lastSend=now;fetch(`/api/look?x=${nx.toFixed(2)}&y=${ny.toFixed(2)}`).catch(()=>{});}
}
pad.addEventListener('pointerdown',e=>{moved=false;pad.setPointerCapture(e.pointerId);sendLook(e.clientX,e.clientY);});
pad.addEventListener('pointermove',e=>{if(e.buttons){moved=true;sendLook(e.clientX,e.clientY);}});
pad.addEventListener('pointerup',()=>{if(!moved)fetch('/api/poke').catch(()=>{});dot.style.left='50%';dot.style.top='50%';fetch('/api/look?x=0&y=0').catch(()=>{});});
function say(){const v=document.getElementById('msg').value.trim();if(!v)return;fetch('/api/say?t='+encodeURIComponent(v)).catch(()=>{});document.getElementById('msg').value='';}
function theme(id){fetch('/api/theme?id='+id).catch(()=>{});}
function mode(id){fetch('/api/mode?id='+id).catch(()=>{});}
async function poll(){
  try{const r=await fetch('/api/state');const d=await r.json();
    document.getElementById('at').textContent=d.at+'%';
    document.getElementById('en').textContent=d.en+'%';
    document.getElementById('bt').textContent=d.bt>=0?d.bt+'%':'USB';
    document.getElementById('clk').textContent=d.tm;
  }catch(e){}
}
syncTime();poll();setInterval(poll,2000);
</script></body></html>)HTML";
