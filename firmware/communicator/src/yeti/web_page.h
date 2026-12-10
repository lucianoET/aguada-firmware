#pragma once
#include <pgmspace.h>

// Página servida em GET / (escura, para celular). Lê /api a cada 2 s.
static const char WEB_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0b0f14">
<title>Yeti</title>
<style>
:root{--bg:#0b0f14;--card:#131a22;--line:#223040;--txt:#e6f2f5;--dim:#7c8c99;--acc:#9ff3ff;
--ok:#5cf08c;--warn:#ffd45a;--bad:#ff5a46;--hot:#ffa03c;--cold:#6eaaff}
*{box-sizing:border-box;margin:0}
body{background:var(--bg);color:var(--txt);font:15px/1.35 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
padding:16px 16px calc(24px + env(safe-area-inset-bottom));max-width:720px;margin:auto}
header{display:flex;align-items:center;gap:10px;margin-bottom:14px}
h1{font-size:22px;font-weight:700;letter-spacing:.5px}
.chip{font-size:12px;padding:3px 10px;border-radius:99px;background:var(--card);border:1px solid var(--line);color:var(--acc);white-space:nowrap}
.dot{width:9px;height:9px;border-radius:50%;background:var(--dim);margin-left:auto;flex:none}
.dot.on{background:var(--ok);box-shadow:0 0 8px var(--ok)}
#off{display:none;background:#3a1714;border:1px solid var(--bad);color:#ffd0c8;padding:10px 12px;border-radius:12px;margin-bottom:12px;font-size:14px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(155px,1fr));gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:16px;padding:14px;min-width:0}
.card.wide{grid-column:1/-1}
.t{font-size:11px;font-weight:700;letter-spacing:1.2px;color:var(--dim);margin-bottom:8px}
.big{font-size:34px;font-weight:700;line-height:1.1;font-variant-numeric:tabular-nums}
.sub{color:var(--dim);font-size:13px;margin-top:4px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.bar{height:10px;border-radius:99px;background:#0d141b;border:1px solid var(--line);margin-top:10px;overflow:hidden}
.bar i{display:block;height:100%;width:0;border-radius:99px;background:var(--warn);transition:width .4s}
.lvl{width:92px;height:92px;border-radius:50%;border:2px solid var(--line);position:relative;margin:2px auto 6px}
.lvl:before{content:"";position:absolute;inset:32px;border-radius:50%;border:1px solid var(--line)}
.lvl b{position:absolute;width:22px;height:22px;border-radius:50%;left:33px;top:33px;background:var(--ok);transition:transform .3s}
.bat{display:flex;align-items:center;gap:4px;margin:4px 0 8px}
.bat div{flex:1;height:30px;border:2px solid var(--txt);border-radius:7px;padding:2px}
.bat div i{display:block;height:100%;width:0;border-radius:4px;background:var(--ok);transition:width .4s}
.bat span{width:5px;height:12px;background:var(--txt);border-radius:2px}
.sig{display:flex;align-items:flex-end;gap:3px;height:22px;margin-bottom:6px}
.sig i{width:7px;border-radius:2px;background:#2a3542}
.sig i.on{background:var(--ok)}
.pulse{display:inline-block;width:10px;height:10px;border-radius:50%;background:var(--dim);margin-right:6px;vertical-align:middle}
.pulse.on{background:var(--ok);animation:p 1s infinite}
@keyframes p{50%{box-shadow:0 0 0 7px #5cf08c00;opacity:.6}}
.row{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
button{flex:1;min-width:64px;min-height:44px;border-radius:12px;border:1px solid var(--line);background:#1a2430;
color:var(--txt);font:600 15px system-ui,sans-serif;cursor:pointer;transition:transform .06s,background .15s}
button:active{transform:scale(.96);background:#243243}
button.sel{background:var(--acc);color:#06222a;border-color:var(--acc)}
button:disabled{opacity:.5;cursor:wait}
.lab{display:flex;justify-content:space-between;align-items:baseline;gap:8px}
.lab span{color:var(--dim);font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
footer{color:var(--dim);font-size:12px;text-align:center;margin-top:18px}
.hide{display:none}
.file{flex:2;display:flex;align-items:center;justify-content:center;min-height:44px;border-radius:12px;border:1px dashed var(--line);
color:var(--dim);font-size:14px;padding:0 10px;cursor:pointer;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.file.ok{color:var(--txt);border-style:solid}
#fw{display:none}
#otabar{background:var(--acc)}
.err{color:var(--bad)!important}
</style></head><body>
<header><h1 id="nome">Yeti</h1><span class="chip" id="humor">…</span><span class="dot" id="online" title="conexão"></span></header>
<div id="off">Sem resposta do Yeti — tentando de novo…</div>
<div class="grid">
 <div class="card" id="c-clima"><div class="t">CLIMA</div>
  <div class="big" id="temp">--</div><div class="sub" id="umid">umidade --</div><div class="sub" id="sens"></div></div>
 <div class="card" id="c-luz"><div class="t">LUZ</div>
  <div class="big" id="lux">--</div><div class="bar"><i id="luxbar"></i></div><div class="sub" id="luxl"></div><div class="sub" id="ldrmv"></div></div>
 <div class="card" id="c-pres"><div class="t">PRESENÇA</div>
  <div class="big" style="font-size:22px"><span class="pulse" id="mov"></span><span id="pres">--</span></div><div class="sub" id="visto"></div></div>
 <div class="card" id="c-mov"><div class="t">MOVIMENTO</div>
  <div class="lvl"><b id="bolha"></b></div><div class="sub" style="text-align:center" id="incl">--</div></div>
 <div class="card" id="c-bat"><div class="t">BATERIA</div>
  <div class="bat"><div><i id="batbar"></i></div><span></span></div><div class="lab"><b id="bat">--</b><span id="vbat"></span></div></div>
 <div class="card" id="c-rede"><div class="t">REDE</div>
  <div class="sig"><i style="height:25%"></i><i style="height:50%"></i><i style="height:75%"></i><i style="height:100%"></i></div>
  <div class="sub" style="color:var(--txt)" id="rede">--</div><div class="sub" id="ip"></div><div class="sub" id="rssi"></div></div>
 <div class="card wide"><div class="lab"><div class="t">VOLUME</div><span id="volv"></span></div>
  <div class="row" id="vol"></div></div>
 <div class="card wide"><div class="lab"><div class="t">TELAS NO DISPLAY</div><span id="tela">--</span></div>
  <div class="row"><button data-a="abrir">Abrir</button><button data-a="proxima">Próxima</button><button data-a="fechar">Fechar</button></div></div>
 <div class="card wide"><div class="lab"><div class="t">FIRMWARE</div><span id="fwv">--</span></div>
  <div class="row"><label class="file" for="fw" id="fwn">Escolher arquivo .bin</label><input type="file" id="fw" accept=".bin">
  <button id="otab" disabled>Gravar</button></div>
  <div class="bar hide" id="otap"><i id="otabar"></i></div><div class="sub" id="otas"></div></div>
</div>
<footer id="rod"></footer>
<script>
const $=id=>document.getElementById(id);
let busy=false;
[0,25,50,75,100].forEach(v=>{const b=document.createElement('button');b.textContent=v;b.dataset.v=v;$('vol').appendChild(b)});
function ago(s){if(s==null)return'nunca visto';if(s<5)return'agora';if(s<60)return'há '+s+' s';if(s<3600)return'há '+Math.floor(s/60)+' min';return'há '+Math.floor(s/3600)+' h'}
function up(s){return s<3600?Math.floor(s/60)+' min':s<86400?Math.floor(s/3600)+' h':Math.floor(s/86400)+' d'}
function luxl(l){return l<3?'escuro':l<50?'penumbra':l<1000?'claro':'sol'}
function show(id,on){$(id).classList.toggle('hide',!on)}
function render(d){
 $('nome').textContent=d.nome[0]+d.nome.slice(1).toLowerCase();document.title=$('nome').textContent;
 $('humor').textContent=d.tela_off?'dormindo · tela apagada':d.humor;
 show('c-clima',d.temp!=null);
 if(d.temp!=null){const t=$('temp');t.textContent=d.temp.toFixed(1)+'°';
  t.style.color=d.sens>=d.quente?'var(--hot)':d.temp<=d.frio?'var(--cold)':'var(--acc)';
  $('umid').textContent='umidade '+(d.umid==null?'--':d.umid+'%');$('sens').textContent=d.sens==null?'':'sensação '+d.sens+'°'}
 show('c-luz',d.lux!=null);
 if(d.lux!=null){$('lux').textContent=d.lux+' lx';$('luxbar').style.width=Math.min(100,Math.log10(d.lux+1)/4*100)+'%';$('luxl').textContent=luxl(d.lux);
  $('ldrmv').textContent=d.ldr_mv==null?'':'sensor '+d.ldr_mv+' mV'}
 show('c-pres',d.pir);
 const here=d.mov||(d.visto!=null&&d.visto<10);
 $('pres').textContent=here?'alguém aqui':'ninguém';$('mov').classList.toggle('on',d.mov);$('visto').textContent=ago(d.visto);
 show('c-mov',d.imu);
 if(d.imu){const r=32,m=Math.hypot(d.tx,d.ty),k=m>1?1/m:1;
  $('bolha').style.transform=`translate(${d.tx*k*r}px,${d.ty*k*r}px)`;
  $('bolha').style.background=d.incl!=null&&d.incl<5?'var(--ok)':'var(--warn)';
  $('incl').textContent=d.tonto?'tonto!':d.incl==null?'calibrando…':d.incl<5?'nivelado':d.incl+'°'}
 show('c-bat',d.vbat!=null);
 if(d.vbat!=null){const p=d.usb?100:Math.max(0,d.bat);
  $('batbar').style.width=p+'%';$('batbar').style.background=d.usb||p>=50?'var(--ok)':p>=20?'var(--warn)':'var(--bad)';
  $('bat').textContent=d.usb?'USB ⚡':p+'%';$('vbat').textContent=d.vbat.toFixed(2)+' V'}
 $('rede').textContent=d.wifi?(d.rede||'Wi-Fi'):'sem Wi-Fi';$('ip').textContent=d.ip;
 $('rssi').textContent=d.rssi==null?'':d.rssi+' dBm · canal '+d.canal;
 const bars=d.rssi==null?0:d.rssi>-55?4:d.rssi>-65?3:d.rssi>-75?2:d.rssi>-85?1:0;
 document.querySelectorAll('.sig i').forEach((e,i)=>e.classList.toggle('on',i<bars));
 $('volv').textContent=d.volume+'%';
 document.querySelectorAll('#vol button').forEach(b=>b.classList.toggle('sel',+b.dataset.v==d.volume));
 $('tela').textContent=d.tela?'mostrando '+d.tela.toLowerCase():'fechadas';
 $('rod').textContent=d.ip+' · nó '+d.no+' · ligado há '+up(d.uptime);
 $('fwv').textContent=d.fw+' · '+(d.fw_kb/1024).toFixed(2)+' de '+(d.fw_max_kb/1024).toFixed(1)+' MB';
 if(!d.fw_max_kb&&!sending){$('otas').textContent='sem espaço para gravação pela página (partição sem OTA)';$('otas').className='sub err'}
}
function online(ok){$('online').classList.toggle('on',ok);$('off').style.display=ok?'none':'block'}
async function poll(){if(busy)return;try{const r=await fetch('/api',{cache:'no-store'});render(await r.json());online(true)}catch(e){online(false)}}
async function cmd(url,btns){busy=true;btns.forEach(b=>b.disabled=true);
 try{const r=await fetch(url,{method:'POST'});if(!r.ok)throw 0;render(await r.json());online(true)}catch(e){online(false)}
 btns.forEach(b=>b.disabled=false);busy=false}
document.addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;
 const g=[...b.parentNode.querySelectorAll('button')];
 if(b.dataset.v!=null)cmd('/api/volume?v='+b.dataset.v,g);else if(b.dataset.a)cmd('/api/telas?acao='+b.dataset.a,g)});
let sending=false;
function ostat(t,err){$('otas').textContent=t;$('otas').className='sub'+(err?' err':'')}
$('fw').onchange=async()=>{const f=$('fw').files[0];$('otab').disabled=true;
 if(!f){$('fwn').textContent='Escolher arquivo .bin';$('fwn').classList.remove('ok');return}
 $('fwn').textContent=f.name+' · '+(f.size/1024|0)+' KB';$('fwn').classList.add('ok');
 const b=new Uint8Array(await f.slice(0,1).arrayBuffer());
 if(b[0]!=0xE9){ostat('não parece firmware de ESP32 (use .pio/build/…/firmware.bin)',true);return}
 ostat('');$('otab').disabled=false};
$('otab').onclick=()=>{const f=$('fw').files[0];if(!f||sending)return;
 if(!confirm('Gravar '+f.name+'? O Yeti reinicia no fim.'))return;
 const x=new XMLHttpRequest(),fd=new FormData();fd.append('firmware',f,f.name);
 sending=busy=true;$('otab').disabled=true;show('otap',true);$('otabar').style.width='0';ostat('enviando…');
 x.upload.onprogress=e=>{if(e.lengthComputable){const p=e.loaded/e.total*100;$('otabar').style.width=p+'%';ostat(p<100?'enviando '+(p|0)+'%':'gravando…')}};
 const fail=t=>{ostat(t,true);sending=busy=false;$('otab').disabled=false};
 x.onload=()=>{if(x.status==200){ostat('gravado, reiniciando…');setTimeout(()=>location.reload(),10000)}else fail('erro: '+(x.responseText||x.status))};
 x.onerror=()=>fail('falha no envio — o Yeti está ligado na rede?');
 x.open('POST','/update');x.send(fd)};
poll();setInterval(poll,2000);
</script></body></html>)HTML";
