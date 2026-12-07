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
<title>Emochi Live</title>
<style>
*{box-sizing:border-box;font-family:system-ui,-apple-system,sans-serif}
body{margin:0;padding:14px;background:#0d1117;color:#e6edf3;max-width:440px;margin:auto}
h2{margin:0 0 8px;font-size:18px;display:flex;justify-content:space-between;align-items:center}
.badge{background:#1f6feb;padding:3px 9px;border-radius:12px;font-size:12px}
.stats{display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-bottom:10px}
.st{background:#161b22;border:1px solid #30363d;border-radius:10px;padding:6px;text-align:center}
.st b{display:block;font-size:14px;color:#58a6ff}
.st span{font-size:10px;color:#8b949e}
#pad{width:100%;height:170px;background:radial-gradient(circle at center,#1c2430,#0d1117);border:2px solid #30363d;border-radius:16px;touch-action:none;display:flex;align-items:center;justify-content:center;color:#8b949e;font-size:13px;position:relative;overflow:hidden;margin-bottom:10px}
#dot{width:22px;height:22px;border-radius:50%;background:#58a6ff;box-shadow:0 0 14px #58a6ff;position:absolute;pointer-events:none;transform:translate(-50%,-50%);left:50%;top:50%}
.row{display:flex;gap:6px;margin-bottom:10px}
input{flex:1;padding:10px;border-radius:10px;border:1px solid #30363d;background:#161b22;color:#fff;font-size:14px}
button{padding:9px 11px;border-radius:10px;border:1px solid #30363d;background:#21262d;color:#e6edf3;font-size:12px;cursor:pointer}
button:active{background:#1f6feb}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px}
.sec{font-size:11px;color:#8b949e;margin:8px 0 4px;text-transform:uppercase;letter-spacing:.5px}
</style></head><body>
<h2><span>Emochi Live</span><span class="badge" id="lv">Lv 1</span></h2>
<div class="stats">
  <div class="st"><b id="at">--</b><span>Attn</span></div>
  <div class="st"><b id="en">--</b><span>Energy</span></div>
  <div class="st"><b id="xp">--</b><span>XP</span></div>
  <div class="st"><b id="bt">--</b><span>Batt</span></div>
</div>
<div id="pad"><div id="dot"></div><span>Geser untuk gerakkan mata &bull; Tap untuk colek</span></div>
<div class="row">
  <input id="msg" maxlength="44" placeholder="Kirim pesan ke Emochi...">
  <button onclick="say()">Kirim</button>
</div>
<div class="sec">Ekspresi</div>
<div class="grid">
  <button onclick="expr(12)">Jatuh Cinta</button>
  <button onclick="expr(6)">Cool</button>
  <button onclick="expr(8)">Vibing</button>
  <button onclick="expr(11)">Ketawa</button>
  <button onclick="expr(2)">Kaget</button>
  <button onclick="expr(9)">Tidur</button>
</div>
<div class="sec">Event Dunia</div>
<div class="grid">
  <button onclick="evt(1)">Kupu-kupu</button>
  <button onclick="evt(2)">Ngemil</button>
  <button onclick="evt(3)">Hujan</button>
</div>
<div class="sec">Aksesoris</div>
<div class="grid" id="accs">
  <button onclick="acc(0)">Polos</button>
  <button onclick="acc(1)">Beanie</button>
  <button onclick="acc(2)">Pita</button>
  <button onclick="acc(3)">Headset</button>
  <button onclick="acc(4)">Halo</button>
  <button onclick="acc(5)">Mahkota</button>
</div>
<script>
const pad=document.getElementById('pad'),dot=document.getElementById('dot');
let lastSend=0,moved=false;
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
function expr(id){fetch('/api/expr?id='+id).catch(()=>{});}
function evt(id){fetch('/api/event?id='+id).catch(()=>{});}
function acc(id){fetch('/api/acc?id='+id).catch(()=>{});}
async function poll(){
  try{const r=await fetch('/api/state');const d=await r.json();
    document.getElementById('lv').textContent='Lv '+d.lv;
    document.getElementById('at').textContent=d.at+'%';
    document.getElementById('en').textContent=d.en+'%';
    document.getElementById('xp').textContent=d.xp;
    document.getElementById('bt').textContent=d.bt>=0?d.bt+'%':'USB';
  }catch(e){}
}
poll();setInterval(poll,2000);
</script></body></html>)HTML";
