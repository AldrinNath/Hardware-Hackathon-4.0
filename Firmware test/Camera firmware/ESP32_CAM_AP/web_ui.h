#pragma once
// Offline single-page UI served at "/". No external resources.

static const char INDEX_HTML[] = R"rawliteral(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM</title>
<style>
:root{--bg:#111418;--card:#1b2027;--fg:#e8ecf1;--mut:#8b96a5;--acc:#3b82f6;--bad:#ef4444}
*{box-sizing:border-box}body{margin:0;font:15px/1.4 system-ui,sans-serif;background:var(--bg);color:var(--fg)}
header{padding:10px 14px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:6px}
header h1{font-size:17px;margin:0}#sys{color:var(--mut);font-size:12px}
main{display:grid;gap:12px;padding:0 12px 16px;grid-template-columns:1fr}
@media(min-width:900px){main{grid-template-columns:2fr 1fr}}
.card{background:var(--card);border-radius:10px;padding:12px}
.card h2{font-size:14px;margin:0 0 8px;color:var(--mut);text-transform:uppercase;letter-spacing:.05em}
#view{width:100%;background:#000;border-radius:6px;min-height:180px;display:block}
.row{display:flex;align-items:center;gap:8px;margin:6px 0;flex-wrap:wrap}
.row label{flex:0 0 120px;color:var(--mut)}.row input[type=range]{flex:1;min-width:120px}
.row output{width:44px;text-align:right;font-variant-numeric:tabular-nums}
button,select,input[type=text],input[type=password],input[type=number]{background:#262d36;color:var(--fg);border:1px solid #333c48;border-radius:6px;padding:7px 10px;font:inherit}
button{cursor:pointer}button.p{background:var(--acc);border-color:var(--acc)}button.d{background:var(--bad);border-color:var(--bad)}
#shot img{max-width:100%;margin-top:8px;border-radius:6px}
#msg{position:fixed;bottom:12px;left:50%;transform:translateX(-50%);background:#000c;padding:8px 14px;border-radius:6px;display:none}
details summary{cursor:pointer;color:var(--mut);margin:6px 0}
progress{width:100%}
</style></head><body>
<header><h1>ESP32-CAM OV3660</h1><span id="sys">connecting…</span></header>
<main>
<div>
 <div class="card">
  <img id="view" alt="live view">
  <div class="row"><button id="sbtn" class="p">Stop stream</button><span id="sfps" style="color:var(--mut)"></span></div>
 </div>
 <div class="card" id="shot"><h2>Capture</h2>
  <div class="row"><select id="csize"></select>
   <label style="flex:0 0 auto"><input type="checkbox" id="cflash"> flash</label>
   <button class="p" id="cbtn">Take photo</button><span id="cinfo" style="color:var(--mut)"></span></div>
  <a id="clink" download="capture.jpg"></a>
 </div>
</div>
<div>
 <div class="card"><h2>Flash</h2>
  <div class="row"><button id="fon">On</button><button id="foff">Off</button></div>
  <div id="flashctl"></div>
 </div>
 <div class="card"><h2>Camera</h2><div id="camctl"></div>
  <details><summary>Advanced</summary><div id="advctl"></div></details>
  <div class="row"><button class="p" id="save">Save to flash</button><button id="reset">Reset saved</button></div>
 </div>
 <div class="card"><h2>System</h2>
  <details><summary>Wi-Fi access point (applies after save + reboot)</summary>
   <div class="row"><label>SSID</label><input type="text" id="ap_ssid" maxlength="32"></div>
   <div class="row"><label>Password</label><input type="password" id="ap_password" maxlength="63" placeholder="unchanged"></div>
   <div class="row"><label>Channel</label><input type="number" id="ap_channel" min="1" max="13"></div>
   <div class="row"><button id="apset">Apply</button></div>
  </details>
  <details><summary>Firmware update (OTA)</summary>
   <div class="row"><input type="file" id="otafile" accept=".bin"><button id="otabtn">Upload</button></div>
   <progress id="otaprog" value="0" max="100" hidden></progress>
  </details>
  <div class="row"><button class="d" id="reboot">Reboot</button></div>
 </div>
</div>
</main>
<div id="msg"></div>
<script>
const $=id=>document.getElementById(id);
const host=location.hostname||'192.168.4.1';
const streamUrl=`http://${host}:81/stream`;
const SIZES=['QQVGA','QCIF','HQVGA','240X240','QVGA','CIF','HVGA','VGA','SVGA','XGA','HD','SXGA','UXGA','FHD','QXGA'];
const toast=t=>{const m=$('msg');m.textContent=t;m.style.display='block';clearTimeout(toast.t);toast.t=setTimeout(()=>m.style.display='none',2500)};
// [key,label,type,min,max,options]
const CAM=[
 ['framesize','Resolution','sel',0,0,SIZES.map(n=>[n,n])],
 ['quality','JPEG quality (low=best)','rng',6,63],
 ['fps','FPS cap (0=max)','rng',0,30],
 ['brightness','Brightness','rng',-2,2],
 ['contrast','Contrast','rng',-2,2],
 ['saturation','Saturation','rng',-2,2],
 ['special_effect','Effect','sel',0,0,[[0,'None'],[1,'Negative'],[2,'Grayscale'],[3,'Red tint'],[4,'Green tint'],[5,'Blue tint'],[6,'Sepia']]],
 ['awb','Auto white balance','chk'],
 ['wb_mode','WB mode','sel',0,0,[[0,'Auto'],[1,'Sunny'],[2,'Cloudy'],[3,'Office'],[4,'Home']]],
 ['aec','Auto exposure','chk'],
 ['ae_level','AE level','rng',-2,2],
 ['aec_value','Exposure','rng',0,1200],
 ['agc','Auto gain','chk'],
 ['agc_gain','Gain','rng',0,30],
 ['gainceiling','Gain ceiling','sel',0,0,[0,1,2,3,4,5,6].map(i=>[i,(2<<i)+'x'])],
 ['vflip','Vertical flip','chk'],
 ['hmirror','Horizontal mirror','chk'],
];
const ADV=[['awb_gain','AWB gain','chk'],['aec2','AEC DSP','chk'],['sharpness','Sharpness','rng',-2,2],
 ['bpc','BPC','chk'],['wpc','WPC','chk'],['raw_gma','Raw gamma','chk'],['lenc','Lens correction','chk'],['dcw','Downsize (DCW)','chk']];
const FL=[['flash_level','Level %','rng',0,100],['flash_cap','Duty cap %','rng',0,100],['flash_timeout','Auto-off s','rng',5,600]];
const ctl={};
async function post(url,body){
 const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/json'},body:body?JSON.stringify(body):''});
 const j=await r.json().catch(()=>({}));if(!r.ok)throw new Error(JSON.stringify(j.errors||j.error||r.status));return j;}
async function set(k,v){try{await post('/control',{[k]:v});}catch(e){toast('Error: '+e.message);refresh();}}
function build(list,root){
 for(const [k,l,t,mn,mx,opts] of list){
  const row=document.createElement('div');row.className='row';
  const lab=document.createElement('label');lab.textContent=l;row.appendChild(lab);let el;
  if(t==='rng'){el=document.createElement('input');el.type='range';el.min=mn;el.max=mx;
   const o=document.createElement('output');el.oninput=()=>o.textContent=el.value;
   el.onchange=()=>set(k,+el.value);row.append(el,o);el.out=o;}
  else if(t==='chk'){el=document.createElement('input');el.type='checkbox';el.onchange=()=>set(k,el.checked);row.append(el);}
  else{el=document.createElement('select');for(const [v,n] of opts){const op=new Option(n,v);el.add(op);}
   el.onchange=()=>set(k,isNaN(+el.value)?el.value:+el.value);row.append(el);}
  ctl[k]=el;root.appendChild(row);}
}
build(CAM,$('camctl'));build(ADV,$('advctl'));build(FL,$('flashctl'));
SIZES.forEach((n,i)=>$('csize').add(new Option(n,n)));$('csize').value='QXGA';
let editing=false;document.addEventListener('focusin',e=>{if(e.target.matches('input,select'))editing=true});
document.addEventListener('focusout',()=>editing=false);
async function refresh(){
 try{const s=await (await fetch('/status')).json();
  s.framesize=s.framesize_name;for(const k in ctl){if(!(k in s))continue;const el=ctl[k];
   if(el===document.activeElement)continue;
   if(el.type==='checkbox')el.checked=!!s[k];else{el.value=s[k];if(el.out)el.out.textContent=s[k];}}
  const y=s.system;const up=y.uptime_s;
  $('sys').textContent=`up ${Math.floor(up/3600)}h${String(Math.floor(up/60)%60).padStart(2,'0')}m · heap ${(y.free_heap/1024|0)}k · psram ${(y.free_psram/1024|0)}k · clients ${y.clients} · streams ${y.streams}`+(s.flash.on?` · flash ${s.flash.level}%`:'');
  $('sfps').textContent=y.streams?`${y.stream_fps.toFixed(1)} fps`:'';
  if(!editing){$('ap_ssid').value=s.ap_ssid;$('ap_channel').value=s.ap_channel;}
 }catch(e){$('sys').textContent='offline';}
}
let streaming=true;
function startStream(){$('view').src=streamUrl+'?t='+Date.now();streaming=true;$('sbtn').textContent='Stop stream';}
function stopStream(){$('view').src='';streaming=false;$('sbtn').textContent='Start stream';}
$('sbtn').onclick=()=>streaming?stopStream():startStream();
$('view').onerror=()=>{if(streaming)setTimeout(startStream,2000)};
$('cbtn').onclick=async()=>{
 $('cbtn').disabled=true;$('cinfo').textContent='…';const t=performance.now();
 try{const r=await fetch(`/capture?size=${$('csize').value}&flash=${$('cflash').checked?1:0}`);
  if(!r.ok)throw new Error(r.status);const b=await r.blob();const u=URL.createObjectURL(b);
  const a=$('clink');if(a.href)URL.revokeObjectURL(a.href);a.href=u;a.innerHTML='';const im=new Image();im.src=u;a.appendChild(im);
  im.onload=()=>$('cinfo').textContent=`${im.naturalWidth}×${im.naturalHeight}, ${(b.size/1024|0)} kB, ${Math.round(performance.now()-t)} ms (tap to save)`;
 }catch(e){$('cinfo').textContent='failed: '+e.message;}
 $('cbtn').disabled=false;};
$('fon').onclick=()=>post('/flash',{on:true,level:+ctl.flash_level.value}).then(refresh).catch(e=>toast(e.message));
$('foff').onclick=()=>post('/flash',{on:false}).then(refresh).catch(e=>toast(e.message));
$('save').onclick=()=>post('/settings/save').then(()=>toast('Saved')).catch(e=>toast(e.message));
$('reset').onclick=()=>confirm('Erase saved settings? Defaults apply after reboot.')&&post('/settings/reset').then(()=>toast('Erased')).catch(e=>toast(e.message));
$('reboot').onclick=()=>confirm('Reboot camera?')&&post('/reboot').then(()=>{toast('Rebooting…');stopStream();setTimeout(()=>location.reload(),8000)});
$('apset').onclick=async()=>{const b={ap_ssid:$('ap_ssid').value,ap_channel:+$('ap_channel').value};
 if($('ap_password').value)b.ap_password=$('ap_password').value;
 try{await post('/control',b);toast('Applied - now Save to flash and Reboot');}catch(e){toast('Error: '+e.message);}};
$('otabtn').onclick=()=>{const f=$('otafile').files[0];if(!f)return toast('Choose a .bin file');
 stopStream();const x=new XMLHttpRequest();const p=$('otaprog');p.hidden=false;
 x.upload.onprogress=e=>p.value=e.loaded*100/e.total;
 x.onload=()=>{toast(x.status==200?'Update OK - rebooting':'Update failed: '+x.responseText);if(x.status==200)setTimeout(()=>location.reload(),10000);};
 x.onerror=()=>toast('Upload error');x.open('POST','/ota');x.send(f);};
startStream();refresh();setInterval(refresh,2000);
</script></body></html>)rawliteral";
