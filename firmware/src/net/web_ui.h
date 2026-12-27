#pragma once
// ============================================================================
// FW-06 Dark-Night 505nm M3E WebUI (zero CDN, zero external assets, self-contained)
//   - Realtime 253x63 (2024 B) 505nm phosphor mirror + virtual wheel / SW2 remote
//   - Brightness/LDR, buzzer/sound, weather/tube FX, LD2410D radar 16-gate panel,
//     notify & custom-card test bench, Wi-Fi/time/order/AHT/todos/LittleFS/OTA.
// ============================================================================

static const char AP_SETUP_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>GP1247AI V4.0 · SoftAP 极速配网（仅支持 2.4GHz Wi-Fi）</title>
<style>
:root{--bg:#03080a;--card:#071215;--bd:#123f3e;--bd2:#1d6a62;--tx:#c9fff4;--dim:#68a9a0;--acc:#4fffd8;--warn:#ffcf6b;--bad:#ff7b7b}
*{box-sizing:border-box}
html,body{margin:0;min-height:100%;background:radial-gradient(circle at 50% -10%,#0a2424 0,#03080a 60%);color:var(--tx);font-family:ui-monospace,SFMono-Regular,Consolas,"Liberation Mono",monospace;font-size:13px;line-height:1.45}
body{padding:14px;display:flex;justify-content:center;align-items:flex-start}
.wrap{width:100%;max-width:440px;margin-top:2vh}
.brand{font-weight:700;letter-spacing:1.4px;color:var(--acc);text-shadow:0 0 12px rgba(79,255,216,.55);font-size:16px;margin-bottom:10px;display:flex;align-items:center;gap:8px}
.brand small{color:var(--dim);font-weight:400;letter-spacing:.5px;font-size:11px;text-shadow:none}
.dot{width:8px;height:8px;border-radius:50%;background:var(--acc);box-shadow:0 0 10px var(--acc);display:inline-block}
.card{border:1px solid var(--bd);background:linear-gradient(180deg,rgba(9,24,26,.97),rgba(5,13,15,.97));border-radius:14px;padding:14px;box-shadow:0 0 22px rgba(32,210,185,.10),inset 0 0 0 1px rgba(79,255,216,.03)}
h1{margin:0 0 4px;font-size:15px;color:var(--acc);letter-spacing:.8px}
.sub{font-size:11px;color:var(--dim);margin-bottom:10px}
.sub b{color:var(--tx)}
label{display:block;font-size:11px;color:var(--dim);margin:8px 0 3px}
input,select{font-family:inherit;font-size:13px;color:var(--tx);background:#041012;border:1px solid var(--bd);border-radius:9px;padding:8px 9px;outline:none;width:100%}
input:focus,select:focus{border-color:var(--acc);box-shadow:0 0 0 1px rgba(79,255,216,.25)}
.btn{font-family:inherit;font-size:12px;color:var(--tx);background:linear-gradient(180deg,#0d2527,#071416);border:1px solid var(--bd2);border-radius:9px;padding:8px 12px;cursor:pointer;transition:.12s}
.btn:hover{border-color:var(--acc);color:#fff;box-shadow:0 0 12px rgba(79,255,216,.22)}
.btn:disabled{opacity:.5;cursor:not-allowed}
.btn.primary{width:100%;margin-top:12px;padding:11px;font-size:14px;font-weight:700;color:#031514;background:linear-gradient(180deg,#6dffe0,#26cbb2);border-color:var(--acc);box-shadow:0 0 16px rgba(79,255,216,.28)}
.btn.scan{width:100%}
.row{display:flex;align-items:center;gap:8px;margin-bottom:8px}
.mut{font-size:11px;color:var(--dim)}
.nets{max-height:188px;overflow:auto;display:flex;flex-direction:column;gap:5px;margin:6px 0 2px}
.net{display:flex;align-items:center;gap:7px;border:1px solid var(--bd);border-radius:9px;padding:7px 9px;background:#041012;cursor:pointer;transition:.12s}
.net:hover{border-color:var(--acc);background:#0a2325}
.net .sig{color:var(--acc);font-size:12px;letter-spacing:-1px;min-width:34px}
.net .ssid{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:var(--tx)}
.net .lock{font-size:11px;color:var(--dim)}
.net .dbm{font-size:10px;color:var(--dim);min-width:46px;text-align:right}
.pw{display:flex;gap:6px}
.pw input{flex:1}
.pw .btn{flex:0 0 auto;padding:8px 10px}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.err{font-size:11px;color:var(--bad);min-height:15px;margin-top:6px;word-break:break-all}
.hint{font-size:10.5px;color:var(--dim);margin-top:10px;border-top:1px dashed rgba(29,106,98,.45);padding-top:8px;line-height:1.55}
.hint b{color:var(--tx)}
.foot{margin-top:10px;text-align:center}
.foot a{color:var(--acc);font-size:11px;text-decoration:none;border-bottom:1px dashed rgba(79,255,216,.4);padding-bottom:1px}
.overlay{display:none;position:fixed;inset:0;background:rgba(2,7,8,.92);z-index:9;align-items:center;justify-content:center;padding:18px}
.overlay.on{display:flex}
.ovcard{max-width:380px;width:100%;border:1px solid var(--acc);border-radius:14px;background:linear-gradient(180deg,#0b2426,#061315);padding:20px;text-align:center;box-shadow:0 0 32px rgba(79,255,216,.25)}
.spin{width:34px;height:34px;border:3px solid rgba(79,255,216,.22);border-top-color:var(--acc);border-radius:50%;margin:0 auto 12px;animation:sp 1s linear infinite}
@keyframes sp{to{transform:rotate(360deg)}}
.ovtitle{font-size:14px;color:var(--acc);font-weight:700;margin-bottom:8px}
.ovmsg{font-size:11.5px;color:var(--dim);line-height:1.65;word-break:break-all}
</style>
</head>
<body>
<div class="wrap">
  <div class="brand"><span class="dot"></span> GP1247AI <small>V4.0 · 505nm M3E</small></div>
  <div class="card">
    <h1>SoftAP 极速配网</h1>
    <div class="sub">仅支持 <b>2.4GHz Wi-Fi</b> · 当前热点 <b>VFD-Terminal</b>（密码 vfd12345）· 地址 <b>192.168.4.1</b></div>
    <div class="row">
      <button id="btnScan" class="btn scan" type="button" onclick="scanWifi()">扫描附近 2.4G Wi-Fi</button>
    </div>
    <div id="scanMsg" class="mut">点击「扫描附近 2.4G Wi-Fi」查找周围热点</div>
    <div id="netList" class="nets"></div>
    <label for="ssid">Wi-Fi 名称 (SSID)</label>
    <input id="ssid" type="text" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="点选上方热点，或手动输入 2.4G SSID">
    <label for="pass">Wi-Fi 密码</label>
    <div class="pw">
      <input id="pass" type="password" autocomplete="off" placeholder="开放网络可留空">
      <button id="btnEye" class="btn" type="button" onclick="togglePw()">显示</button>
    </div>
    <div class="grid2">
      <div><label for="tz">时区 (UTC 偏移)</label><select id="tz"></select></div>
      <div><label for="ntp">NTP 服务器</label><input id="ntp" type="text" value="ntp.aliyun.com" autocomplete="off"></div>
    </div>
    <div id="err" class="err"></div>
    <button id="btnSave" class="btn primary" type="button" onclick="saveWifi()">保存并自动重启连接</button>
    <div class="hint">保存后设备约 <b>1 秒</b> 自动重启并连接新 Wi-Fi；热点 <b>VFD-Terminal</b> 将关闭。请连接你的 Wi-Fi 后访问设备新 IP（串口 115200 会打印 IP，或尝试 <b>vfd.local</b>）。</div>
    <div class="foot"><a href="/?full=1">跳过配网，进入完整控制台 (/?full=1) →</a></div>
  </div>
</div>
<div id="overlay" class="overlay">
  <div class="ovcard">
    <div class="spin"></div>
    <div id="ovTitle" class="ovtitle">正在重启并连接 Wi-Fi…</div>
    <div id="ovMsg" class="ovmsg"></div>
  </div>
</div>
<script>
const $=function(id){return document.getElementById(id);};
let nets=[], scanning=false;
(function(){
  const sel=$('tz');
  const names={'8':'UTC+8 (北京时间)','0':'UTC+0 (伦敦)','9':'UTC+9 (东京)','7':'UTC+7 (曼谷)','1':'UTC+1 (柏林)','-5':'UTC-5 (纽约)','-8':'UTC-8 (洛杉矶)'};
  for(let h=-12;h<=14;h++){
    const o=document.createElement('option');
    o.value=String(h);
    o.textContent=names[h]||('UTC'+(h>=0?'+':'')+h);
    if(h===8) o.selected=true;
    sel.appendChild(o);
  }
})();
function esc(s){
  return String(s==null?'':s).replace(/[&<>"']/g,function(c){return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});
}
function bars(rssi){
  const r=Number(rssi)||-100;
  if(r>=-55) return '▂▄▆█';
  if(r>=-67) return '▂▄▆_';
  if(r>=-78) return '▂▄__';
  return '▂___';
}
async function scanWifi(){
  if(scanning) return;
  scanning=true;
  $('btnScan').disabled=true;
  $('btnScan').textContent='扫描中…';
  $('scanMsg').textContent='正在扫描附近 2.4G Wi-Fi（约 1-2 秒）…';
  $('err').textContent='';
  try{
    const r=await fetch('/api/wifiscan',{cache:'no-store'});
    const arr=await r.json();
    nets=Array.isArray(arr)?arr:[];
    renderNets();
    $('scanMsg').textContent=nets.length?('发现 '+nets.length+' 个热点，点击即可自动填入 SSID'):'未发现热点，请手动输入 2.4G SSID';
  }catch(e){
    $('scanMsg').textContent='扫描失败，请重试或手动输入 SSID';
  }
  scanning=false;
  $('btnScan').disabled=false;
  $('btnScan').textContent='扫描附近 2.4G Wi-Fi';
}
function renderNets(){
  const box=$('netList');
  if(!nets.length){ box.innerHTML=''; return; }
  box.innerHTML=nets.map(function(n,i){
    return '<div class="net" onclick="pickNet('+i+')"><span class="sig">'+bars(n.rssi)+'</span><span class="ssid">'+esc(n.ssid)+'</span><span class="lock">'+(n.enc?'🔒':'🔓')+'</span><span class="dbm">'+esc(n.rssi)+' dBm</span></div>';
  }).join('');
}
function pickNet(i){
  const n=nets[i];
  if(!n) return;
  $('ssid').value=n.ssid;
  $('err').textContent='';
  $('pass').focus();
}
function togglePw(){
  const p=$('pass');
  const show=(p.type==='password');
  p.type=show?'text':'password';
  $('btnEye').textContent=show?'隐藏':'显示';
}
async function saveWifi(){
  const ssid=$('ssid').value.trim();
  const pass=$('pass').value;
  const tzH=$('tz').value;
  const ntp=$('ntp').value.trim()||'ntp.aliyun.com';
  if(!ssid){ $('err').textContent='请先扫描选择热点，或手动输入 Wi-Fi 名称（SSID）'; $('ssid').focus(); return; }
  $('err').textContent='';
  $('btnSave').disabled=true;
  $('btnSave').textContent='正在保存并重启…';
  const body=new URLSearchParams();
  body.append('ssid',ssid);
  body.append('pass',pass);
  body.append('tzH',tzH);
  body.append('ntp',ntp);
  try{
    const r=await fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body.toString()});
    const t=(await r.text()).trim();
    if(t.indexOf('REBOOTING')>=0){
      showOverlay(ssid);
    }else if(t.indexOf('SAVED')>=0){
      $('err').textContent='配置已保存（Wi-Fi 未变化，未触发重启）';
      $('btnSave').disabled=false;
      $('btnSave').textContent='保存并自动重启连接';
    }else{
      $('err').textContent='保存失败：'+t;
      $('btnSave').disabled=false;
      $('btnSave').textContent='保存并自动重启连接';
    }
  }catch(e){
    showOverlay(ssid);
  }
}
function showOverlay(ssid){
  $('overlay').classList.add('on');
  $('ovTitle').textContent='已保存，正在自动重启并连接 Wi-Fi…';
  $('ovMsg').textContent='目标网络：'+ssid+' · 热点 VFD-Terminal 即将关闭；请连接该 Wi-Fi 后访问设备新 IP（串口 115200 会打印 IP，或尝试 vfd.local）。';
}
</script>
</body>
</html>
)rawliteral";

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>GP1247AI V4.0 · 暗夜 505nm M3E 控制台</title>
<style>
:root{--bg:#03080a;--card:#071215;--card2:#0a1a1d;--bd:#123f3e;--bd2:#1d6a62;--tx:#c9fff4;--dim:#68a9a0;--acc:#4fffd8;--acc2:#22c9b0;--warn:#ffcf6b;--bad:#ff7b7b;}
*{box-sizing:border-box}
html,body{margin:0;background:radial-gradient(circle at 20% -10%,#0a2424 0,#03080a 55%);color:var(--tx);font-family:ui-monospace,SFMono-Regular,Consolas,"Liberation Mono",monospace;font-size:13px;line-height:1.45}
body{padding:12px;max-width:1500px;margin:0 auto}
header.top{display:flex;flex-wrap:wrap;gap:8px;align-items:center;justify-content:space-between;margin-bottom:10px;padding:8px 12px;border:1px solid var(--bd);border-radius:12px;background:linear-gradient(90deg,rgba(15,48,46,.75),rgba(5,14,16,.85));box-shadow:0 0 22px rgba(45,255,214,.08)}
.brand{font-weight:700;letter-spacing:1.5px;color:var(--acc);text-shadow:0 0 12px rgba(79,255,216,.55);font-size:16px}
.brand small{color:var(--dim);font-weight:400;letter-spacing:.5px;font-size:11px;margin-left:6px;text-shadow:none}
.chips{display:flex;flex-wrap:wrap;gap:6px}
.chip{border:1px solid var(--bd);background:#051113;color:var(--dim);border-radius:999px;padding:2px 9px;font-size:11px;white-space:nowrap}
.chip b{color:var(--tx);font-weight:600}
.card{border:1px solid var(--bd);background:linear-gradient(180deg,rgba(9,24,26,.95),rgba(5,13,15,.95));border-radius:14px;padding:12px;box-shadow:0 0 18px rgba(32,210,185,.06),inset 0 0 0 1px rgba(79,255,216,.03);margin-bottom:12px}
h2{margin:0 0 8px 0;font-size:13px;color:var(--acc);letter-spacing:1px;font-weight:600;display:flex;align-items:center;gap:7px}
h2::before{content:"";display:inline-block;width:6px;height:6px;border-radius:50%;background:var(--acc);box-shadow:0 0 10px var(--acc)}
.hero{display:grid;grid-template-columns:minmax(0,1.35fr) minmax(300px,1fr);gap:12px;align-items:start}
@media(max-width:960px){.hero{grid-template-columns:1fr}}
.mirror-head{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:7px}
.lcd-wrap{position:relative;border:1px solid var(--bd2);border-radius:10px;background:#010707;padding:6px;box-shadow:inset 0 0 28px rgba(0,0,0,.85),0 0 22px rgba(79,255,216,.14)}
#lcd{display:block;width:100%;height:auto;image-rendering:pixelated;filter:drop-shadow(0 0 7px rgba(79,255,216,.6));background:#010707;border-radius:5px}
.lcd-grid{position:absolute;left:6px;right:6px;top:6px;bottom:6px;pointer-events:none;border-radius:5px;background-image:radial-gradient(rgba(95,255,228,.20) 1px,transparent 1.1px);background-size:4px 4px;mix-blend-mode:screen}
.mirror-meta{display:flex;flex-wrap:wrap;gap:8px;margin-top:6px;font-size:11px;color:var(--dim)}
.mirror-meta span b{color:var(--tx)}
.remote .label,.label{font-size:11px;color:var(--dim);letter-spacing:.8px;margin:8px 0 4px}
.keys{display:flex;flex-wrap:wrap;gap:6px}
button,.key{font-family:inherit;font-size:12px;color:var(--tx);background:linear-gradient(180deg,#0d2527,#071416);border:1px solid var(--bd2);border-radius:9px;padding:6px 10px;cursor:pointer;transition:.12s;box-shadow:0 1px 0 rgba(79,255,216,.12) inset}
button:hover,.key:hover{border-color:var(--acc);color:#fff;box-shadow:0 0 12px rgba(79,255,216,.25)}
button:active,.key:active{transform:translateY(1px);background:#0f3634}
.key small{display:block;font-size:9px;color:var(--dim);margin-top:1px}
.key.ok{border-color:var(--acc);color:var(--acc)}
.key.warn,button.warn{border-color:#8a6420;color:var(--warn)}
button.ok{border-color:var(--acc);color:var(--acc)}
/* FW-14: PC companion single-button dynamic service rows (red STOP / cyan-green START / gray offline) */
.svc-list{display:flex;flex-direction:column;gap:8px;margin-top:6px}
.svc-row{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:8px 10px;border:1px solid var(--bd);border-radius:11px;background:linear-gradient(180deg,#071719,#031012);transition:.15s}
.svc-row.run{border-color:#4dffb8;background:linear-gradient(180deg,#08211b,#04120f);box-shadow:0 0 14px rgba(79,255,184,.24),inset 0 0 18px rgba(79,255,184,.08)}
.svc-info{display:flex;flex-direction:column;gap:2px;min-width:0}
.svc-name{display:flex;align-items:center;gap:7px;font-size:12px;font-weight:700;color:var(--tx);line-height:1.25}
.svc-dot{width:9px;height:9px;border-radius:50%;flex:0 0 9px;background:#46545a}
.svc-dot.off{background:#46545a;box-shadow:0 0 0 2px rgba(70,84,90,.18)}
.svc-dot.on{background:#45d8ff;box-shadow:0 0 8px #45d8ff,0 0 15px rgba(69,216,255,.65)}
.svc-dot.run{background:#5dff9e;box-shadow:0 0 9px #5dff9e,0 0 17px rgba(79,255,145,.85)}
.svc-sub{font-size:11px;color:var(--dim);line-height:1.3}
.svc-sub.off{color:#68787c}
.svc-sub.on{color:#66dcff}
.svc-sub.run{color:#7dffb0;font-weight:700}
.svc-btn{min-width:88px;font-size:12px;font-weight:700;padding:7px 12px;border-radius:10px;white-space:nowrap;transition:.15s}
.svc-btn.start{border-color:#3dffd2;color:#031514;background:linear-gradient(180deg,#7dffe6,#22cdb0);box-shadow:0 0 12px rgba(79,255,216,.32)}
.svc-btn.start:hover{border-color:#9afff0;color:#031514;box-shadow:0 0 16px rgba(79,255,216,.5)}
.svc-btn.stop{border-color:#ff3b4e;color:#fff;background:linear-gradient(180deg,#ff4b5c,#c8102e);box-shadow:0 0 14px rgba(255,59,78,.55),inset 0 0 0 1px rgba(255,190,195,.35)}
.svc-btn.stop:hover{border-color:#ff7080;color:#fff;box-shadow:0 0 18px rgba(255,59,78,.75)}
.svc-btn.off,.svc-btn.off:hover{border-color:#3b474b;color:#66767b;background:#0b1517;box-shadow:none;cursor:not-allowed;opacity:.82}
.svc-btn:disabled{opacity:.65;cursor:wait}
.apps{display:flex;flex-wrap:wrap;gap:5px}
.apps button{font-size:11px;padding:5px 8px;border-radius:8px}
.apps button.act{border-color:var(--acc);color:#031514;background:linear-gradient(180deg,#6dffe0,#26cbb2);font-weight:700}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(340px,1fr));gap:12px;align-items:start}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:8px}
@media(max-width:480px){.grid2{grid-template-columns:1fr}.span2{grid-column:auto}}
.span2{grid-column:1/-1}
label{display:flex;flex-direction:column;gap:3px;font-size:11px;color:var(--dim)}
label.chk{flex-direction:row;align-items:center;gap:6px;font-size:12px;color:var(--tx)}
input[type=text],input[type=number],input[type=password],input:not([type]),select,textarea{font-family:inherit;font-size:12px;color:var(--tx);background:#041012;border:1px solid var(--bd);border-radius:8px;padding:5px 7px;outline:none;min-width:0;width:100%}
input:focus,select:focus,textarea:focus{border-color:var(--acc);box-shadow:0 0 0 1px rgba(79,255,216,.25)}
input[type=range]{width:100%;accent-color:var(--acc);background:transparent;padding:0}
input[type=checkbox]{accent-color:var(--acc);width:15px;height:15px}
.row{display:flex;align-items:center;gap:8px;margin:5px 0;justify-content:space-between}
.row label{flex:1;flex-direction:row;align-items:center;justify-content:space-between}
.row.wrap{flex-wrap:wrap}
.row.wrap input{flex:1;min-width:110px}
.row.wrap label.file{flex:0 1 auto;flex-direction:column;align-items:flex-start}
.btnrow{display:flex;flex-wrap:wrap;gap:6px;margin:7px 0}
.kv{display:flex;justify-content:space-between;gap:8px;padding:3px 0;border-bottom:1px dashed rgba(29,106,98,.35);font-size:12px}
.kv span{color:var(--dim)}
.kv b{color:var(--tx);font-weight:600;text-align:right}
.hint{font-size:11px;color:var(--dim);margin-top:4px;word-break:break-all}
.sep{height:1px;background:linear-gradient(90deg,transparent,var(--bd2),transparent);margin:10px 0}
.list{display:flex;flex-direction:column;gap:5px;max-height:230px;overflow:auto}
.item{border:1px solid var(--bd);border-radius:9px;padding:6px 8px;background:#041012}
.item .t{display:flex;justify-content:space-between;gap:8px;color:var(--tx);font-weight:600}
.item .s{font-size:11px;color:var(--dim);word-break:break-all}
.item .tag{font-size:10px;border:1px solid var(--bd2);border-radius:999px;padding:1px 6px;color:var(--acc)}
.item.high{border-color:#8a6420}
.item.unread{box-shadow:0 0 10px rgba(79,255,216,.12)}
.orders{display:flex;flex-direction:column;gap:5px}
.order{display:flex;align-items:center;gap:6px;border:1px solid var(--bd);border-radius:8px;padding:4px 6px;background:#041012}
.order .nm{flex:1;font-size:12px}
.order.locked{opacity:.75}
.bar{height:9px;border:1px solid var(--bd2);border-radius:999px;overflow:hidden;background:#041012;margin:5px 0}
.bar .fill{height:100%;background:linear-gradient(90deg,#1a8f83,var(--acc));box-shadow:0 0 10px rgba(79,255,216,.5);width:0%}
#radarCv{width:100%;height:auto;border:1px solid var(--bd);border-radius:9px;background:#020b0c;margin:6px 0;display:block}
.toast{position:fixed;right:14px;bottom:14px;max-width:80vw;background:#081a1c;border:1px solid var(--acc);color:var(--tx);border-radius:10px;padding:8px 12px;font-size:12px;box-shadow:0 0 18px rgba(79,255,216,.25);z-index:99;opacity:0;transition:.2s;pointer-events:none}
.toast.on{opacity:1}
::-webkit-scrollbar{width:8px;height:8px}::-webkit-scrollbar-thumb{background:#164b46;border-radius:4px}
/* ===================== FW-08 left-mirror / right-tabbed workbench ===================== */
.work{display:grid;grid-template-columns:minmax(0,44fr) minmax(0,56fr);gap:12px;align-items:start;max-width:1500px;margin:0 auto}
.left{position:sticky;top:12px;max-height:calc(100vh - 24px);overflow:auto;margin-bottom:0;padding:12px;background:linear-gradient(180deg,rgba(9,24,26,.98),rgba(5,13,15,.98))}
.right{min-width:0}
.lhead{display:flex;justify-content:space-between;align-items:flex-start;flex-wrap:wrap;gap:6px;margin-bottom:8px}
.lhead-btns{display:flex;flex-wrap:wrap;gap:4px;justify-content:flex-end}
.lhead-btns button{padding:4px 7px;font-size:11px}
.lhead .brand{font-size:15px;line-height:1.2}
.lhead .brand small{display:block;margin:2px 0 0 0;font-size:10px}
.left .chips{gap:5px;margin-bottom:8px}
.left .chip{padding:2px 7px;font-size:10.5px}
.left .card{margin-bottom:0}
.mirror-head h2{font-size:12px;margin:0}
.mirror-head{margin-bottom:6px}
.lcd-wrap{padding:5px;border-radius:9px}
.lcd-grid{left:5px;right:5px;top:5px;bottom:5px}
.mirror-meta{gap:6px;font-size:10.5px;margin-top:5px}
.remote{border-top:1px dashed rgba(29,106,98,.45);margin-top:9px;padding-top:8px}
.lblrow{display:flex;justify-content:space-between;align-items:center;gap:6px}
.remote .label{margin:5px 0 4px;font-size:10.5px}
.remote .keys{gap:4px}
.remote .key{padding:5px 7px;font-size:10.5px;border-radius:8px;line-height:1.25}
.remote .key small{display:inline;margin-left:3px;font-size:9px}
.btnrow .wide{flex:1;justify-content:center;text-align:center;font-weight:700;color:var(--acc);border-color:var(--acc);background:linear-gradient(180deg,#0f3634,#071416);padding:7px 10px;box-shadow:0 0 14px rgba(79,255,216,.16)}
.right .tabs{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:10px;padding:6px;border:1px solid var(--bd);border-radius:12px;background:rgba(5,15,17,.88);position:sticky;top:12px;z-index:5;backdrop-filter:blur(6px)}
.right .tab{border-radius:999px;padding:7px 13px;font-size:12px;background:transparent;border:1px solid var(--bd);color:var(--dim);box-shadow:none;font-weight:500}
.right .tab:hover{color:var(--tx);border-color:var(--bd2);box-shadow:none}
.right .tab.act{background:linear-gradient(180deg,#6dffe0,#26cbb2);color:#031514;border-color:var(--acc);font-weight:700;box-shadow:0 0 14px rgba(79,255,216,.24)}
.tabpane{display:none}
.tabpane.act{display:block}
.tabpane .card{margin-bottom:10px}
.right .tabs{scrollbar-width:none}
@media(max-width:980px){
  .work{grid-template-columns:1fr}
  .left{position:static;max-height:none}
  .right .tabs{position:static}
  .lhead .brand small{display:inline;margin-left:5px}
}
@media(max-width:520px){
  .right .tabs{gap:4px}
  .right .tab{padding:6px 10px;font-size:11px}
  .tabpane .grid2{grid-template-columns:1fr}
}
/* ===================== FW-17C independent WebUI Rhine test-console skin ===================== */
html[data-skin="rhine"]{--bg:#EAE5DC; --card:#FAF8F4; --card2:#F2EFE9; --bd:#CBC5BA; --bd2:#9E978B; --tx:#1B222A; --dim:#5B6570; --acc:#E85D2A; --acc2:#1A6B8A; --warn:#C96A10; --bad:#D63638; background:#EAE5DC;}
html[data-skin="rhine"] body{background:#EAE5DC; background-image:linear-gradient(rgba(27,34,42,.04) 1px,transparent 1px),linear-gradient(90deg,rgba(27,34,42,.04) 1px,transparent 1px); background-size:20px 20px; color:#1B222A;}
html[data-skin="rhine"] .card{background:#FAF8F4; border:1px solid #CBC5BA; border-radius:6px; box-shadow:0 1px 0 rgba(27,34,42,.05),0 2px 10px rgba(27,34,42,.06);}
html[data-skin="rhine"] .left{background:#FAF8F4; border-color:#CBC5BA; box-shadow:0 2px 12px rgba(27,34,42,.07);}
html[data-skin="rhine"] .brand{color:#1B222A; text-shadow:none}
html[data-skin="rhine"] .brand small{color:#5B6570}
html[data-skin="rhine"] h2{color:#1A6B8A}
html[data-skin="rhine"] h2::before{background:#E85D2A; box-shadow:none}
html[data-skin="rhine"] .chip{background:#F2EFE9; border-color:#CBC5BA; color:#5B6570}
html[data-skin="rhine"] .chip b{color:#1B222A}
html[data-skin="rhine"] button, html[data-skin="rhine"] .key{background:#F2EFE9; color:#1B222A; border:1px solid #9E978B; border-radius:6px; box-shadow:none}
html[data-skin="rhine"] button:hover, html[data-skin="rhine"] .key:hover{border-color:#E85D2A; color:#1B222A; box-shadow:0 0 0 1px rgba(232,93,42,.18)}
html[data-skin="rhine"] button:active, html[data-skin="rhine"] .key:active{background:#E6DFD4}
html[data-skin="rhine"] .key.ok, html[data-skin="rhine"] button.ok{border-color:#E85D2A; color:#B34213}
html[data-skin="rhine"] .key.warn, html[data-skin="rhine"] button.warn{border-color:#C96A10; color:#8A4708}
html[data-skin="rhine"] .lhead-btns button{background:#F2EFE9; color:#1B222A; border-color:#CBC5BA}
html[data-skin="rhine"] .apps button.act{background:#E85D2A; border-color:#E85D2A; color:#fff}
html[data-skin="rhine"] .btnrow .wide{background:#F2EFE9; color:#B34213; border-color:#E85D2A; box-shadow:none}
html[data-skin="rhine"] .right .tabs{background:rgba(250,248,244,.94); border-color:#CBC5BA}
html[data-skin="rhine"] .right .tab{background:#F2EFE9; border-color:#CBC5BA; color:#5B6570}
html[data-skin="rhine"] .right .tab:hover{color:#1B222A; border-color:#9E978B}
html[data-skin="rhine"] .right .tab.act{background:#E85D2A; border-color:#E85D2A; color:#fff; box-shadow:none}
html[data-skin="rhine"] input[type=text], html[data-skin="rhine"] input[type=number], html[data-skin="rhine"] input[type=password], html[data-skin="rhine"] input:not([type]), html[data-skin="rhine"] select, html[data-skin="rhine"] textarea{background:#fff; border-color:#CBC5BA; color:#1B222A}
html[data-skin="rhine"] input:focus, html[data-skin="rhine"] select:focus, html[data-skin="rhine"] textarea:focus{border-color:#E85D2A; box-shadow:0 0 0 1px rgba(232,93,42,.2)}
html[data-skin="rhine"] input[type=range], html[data-skin="rhine"] input[type=checkbox]{accent-color:#E85D2A}
html[data-skin="rhine"] .svc-row{background:#F2EFE9; border-color:#CBC5BA}
html[data-skin="rhine"] .svc-row.run{background:#EAF5F1; border-color:#1A6B8A; box-shadow:none}
html[data-skin="rhine"] .svc-name{color:#1B222A}
html[data-skin="rhine"] .svc-sub{color:#5B6570}
html[data-skin="rhine"] .svc-sub.off{color:#6B727A}
html[data-skin="rhine"] .svc-sub.on{color:#1A6B8A}
html[data-skin="rhine"] .svc-sub.run{color:#145B48}
html[data-skin="rhine"] .svc-dot.off{background:#9E978B; box-shadow:none}
html[data-skin="rhine"] .svc-dot.on{background:#1A6B8A; box-shadow:none}
html[data-skin="rhine"] .svc-dot.run{background:#1B8A63; box-shadow:none}
html[data-skin="rhine"] .svc-btn.start{border-color:#1A6B8A; background:#1A6B8A; color:#fff; box-shadow:none}
html[data-skin="rhine"] .svc-btn.start:hover{border-color:#145772; background:#145772; color:#fff; box-shadow:none}
html[data-skin="rhine"] .svc-btn.stop{border-color:#D63638; background:#D63638; color:#fff; box-shadow:0 0 0 2px rgba(214,54,56,.14)}
html[data-skin="rhine"] .svc-btn.stop:hover{border-color:#B32629; background:#B32629; color:#fff; box-shadow:0 0 0 2px rgba(214,54,56,.22)}
html[data-skin="rhine"] .svc-btn.off, html[data-skin="rhine"] .svc-btn.off:hover{border-color:#CBC5BA; background:#EAE5DC; color:#6B727A; box-shadow:none}
html[data-skin="rhine"] .kv{border-bottom-color:rgba(27,34,42,.14)}
html[data-skin="rhine"] .kv span, html[data-skin="rhine"] .hint, html[data-skin="rhine"] .label, html[data-skin="rhine"] label{color:#5B6570}
html[data-skin="rhine"] label.chk{color:#1B222A}
html[data-skin="rhine"] .kv b{color:#1B222A}
html[data-skin="rhine"] .item, html[data-skin="rhine"] .order{background:#F2EFE9; border-color:#CBC5BA; color:#1B222A}
html[data-skin="rhine"] .item .tag{border-color:#CBC5BA; color:#1A6B8A}
html[data-skin="rhine"] .item.high{border-color:#C96A10}
html[data-skin="rhine"] .item .s span{color:#1A6B8A !important}
html[data-skin="rhine"] .bar{background:#EAE5DC; border-color:#CBC5BA}
html[data-skin="rhine"] .bar .fill{background:linear-gradient(90deg,#1A6B8A,#E85D2A); box-shadow:none}
html[data-skin="rhine"] .toast{background:#FAF8F4; border-color:#E85D2A; color:#1B222A; box-shadow:0 4px 16px rgba(27,34,42,.18)}
html[data-skin="rhine"] .sep{background:linear-gradient(90deg,transparent,#CBC5BA,transparent)}
html[data-skin="rhine"] ::-webkit-scrollbar-thumb{background:#9E978B}
/* Keep 253x63 VFD mirror as deep-black 505nm glass even inside the ivory Rhine console */
html[data-skin="rhine"] .lcd-wrap, html[data-skin="rhine"] #lcd{background:#010707}
html[data-skin="rhine"] .lcd-wrap{border-color:#1A6B8A; box-shadow:inset 0 0 28px rgba(0,0,0,.85),0 0 18px rgba(26,107,138,.28)}
html[data-skin="rhine"] .mirror-meta span b{color:#1B222A}
html[data-skin="rhine"] #radarCv{background:#020b0c; border-color:#CBC5BA}
/* FW-17C: RhineLabWallpaper 35ms staggered card color-flip transition */
.skin-flip .card, .skin-flip .tabs, .skin-flip .chip, .skin-flip .svc-row { transition: background-color .28s cubic-bezier(.22,1,.36,1), border-color .28s ease, color .22s ease, box-shadow .28s ease; }

</style>
</head>
<body>
<div class="work">
<aside class="left card" id="leftPane">
  <div class="lhead">
    <div class="brand">GP1247AI <small>V4.0 · 双 UI 控台</small></div>
    <div class="lhead-btns">
      <button id="btnDevTheme" onclick="toggleDevTheme()">设备: M3E</button>
      <button id="btnWebSkin" onclick="toggleWebSkin()">皮肤: 暗夜</button>
      <button id="langBtn" onclick="toggleLang()">设备语言: 中</button>
    </div>
  </div>
  <div class="chips" id="statusChips">
    <span class="chip">IP <b id="cIp">--</b></span>
    <span class="chip">页面 <b id="cApp">--</b></span>
    <span class="chip">镜像FPS <b id="cFps">--</b></span>
    <span class="chip">亮度 <b id="cBri">--</b></span>
    <span class="chip">Heap <b id="cHeap">--</b></span>
    <span class="chip">时间 <b id="cTime">--</b></span>
  </div>
  <div class="mirror">
    <div class="mirror-head">
      <h2>253×63 · 505nm 实时镜像（2024 B）</h2>
      <div style="display:flex;gap:10px;align-items:center">
        <label class="chk"><input type="checkbox" id="mirSmooth"> 平滑缓冲</label>
        <label class="chk"><input type="checkbox" id="mirOn" checked> 自动刷新</label>
      </div>
    </div>
    <div class="lcd-wrap"><canvas id="lcd" width="253" height="63" data-w="253" data-h="63"></canvas><div class="lcd-grid"></div></div>
    <div class="mirror-meta">
      <span>帧 <b id="mSeq">--</b></span>
      <span>刷新 <b id="mRate">--</b></span>
      <span>页面 <b id="mPage">--</b></span>
      <span>亮度 <b id="mBri">--</b></span>
      <span id="mErr"></span>
    </div>
  </div>
  <div class="remote">
    <div class="lblrow"><span class="label">虚拟三向拨轮</span><span class="label">模拟 GPIO18/2/21</span></div>
    <div class="keys">
      <button class="key" data-key="L">◀ 左</button>
      <button class="key ok" data-key="OK">● 短按 OK</button>
      <button class="key" data-key="DOUBLE">●● 双击 OK<small>播放/暂停</small></button>
      <button class="key" data-key="LONG">长按 OK<small>Astra 菜单</small></button>
      <button class="key" data-key="R">右 ▶</button>
      <button class="key" data-key="LLONG">长左</button>
      <button class="key" data-key="RLONG">长右</button>
    </div>
    <div class="label">虚拟 SW2 按键（模拟 GPIO0）</div>
    <div class="keys">
      <button class="key" data-sw2="single">单按<small>返回/取消/勿扰</small></button>
      <button class="key" data-sw2="double">双击<small>通知/全已读</small></button>
      <button class="key" data-sw2="long">长按 1.5s<small>息屏/唤醒</small></button>
    </div>
    <div class="btnrow">
      <button class="key wide" id="btnWakeFx" onclick="playWakeFx()">✦ 试播当前页亮屏动效</button>
      <button class="key wide" id="btnBootIntroLeft" onclick="playBootIntro()">✦ 试播莱茵开机 ∞ 动画</button>
    </div>
    <div class="label">12 页一键快切</div>
    <div class="apps" id="appBtns"></div>
  </div>
</aside>

<main class="right">
  <nav class="tabs" id="tabs" role="tablist">
    <button class="tab act" data-tab="display">显示与特效</button>
    <button class="tab" data-tab="audio">音频与推送</button>
    <button class="tab" data-tab="radar">雷达与传感</button>
    <button class="tab" data-tab="cards">信息卡与待办</button>
    <button class="tab" data-tab="system">网络与系统</button>
  </nav>
  <div class="tabpane act" id="tab-display">
<section class="card">
  <h2>亮度与光敏</h2>
  <div class="row"><label>手动亮度 <b id="vManual">6/10</b></label></div>
  <input type="range" id="manualLevel" min="1" max="10" step="1" value="6">
  <div class="row"><label class="chk"><input type="checkbox" id="autoB"> 自动亮度（GL5528 光敏）</label></div>
  <div class="row"><label>自动下限 <b id="vMinB">20</b></label></div>
  <input type="range" id="autoMin" min="0" max="500" step="5" value="20">
  <div class="row"><label>自动上限 <b id="vMaxB">480</b></label></div>
  <input type="range" id="autoMax" min="0" max="500" step="5" value="480">
  <div class="kv"><span>当前亮度</span><b id="vBri">--</b></div>
  <div class="kv"><span>光敏 mV / Lux</span><b id="vLdr">--</b></div>
  <div class="kv"><span>自动目标</span><b id="vAutoT">--</b></div>
  <div class="btnrow">
    <button onclick="post('/api/control',{power:1})">唤醒屏幕</button>
    <button onclick="post('/api/control',{power:0})">息屏</button>
    <button onclick="post('/api/settings',{autoB:1})">开自动亮度</button>
  </div>
</section>
<section class="card">
  <h2>天气与电子管特效</h2>
  <div class="grid2">
    <label>城市<input id="wxCity" placeholder="上海"></label>
    <label>天气源<select id="wxSrc"><option value="0">QWeather 和风</option><option value="1">Open-Meteo</option></select></label>
    <label>纬度<input id="wxLat" type="number" step="0.0001"></label>
    <label>经度<input id="wxLon" type="number" step="0.0001"></label>
    <label>QWeather Host<input id="qwHost"></label>
    <label>Location ID<input id="qwLocId"></label>
    <label class="span2">QWeather Key<input id="qwKey" type="password" placeholder="留空不修改；已保存 ****"></label>
  </div>
  <div class="btnrow">
    <button onclick="saveWeather()">保存并刷新天气</button>
    <button id="btnWxSearch" onclick="searchCity()">搜索城市</button>
    <button onclick="post('/api/weather',{qwKeyClear:1})">清空 Key</button>
  </div>
  <select id="wxSearchList" style="display:none" onchange="applyCityChoice()"><option value="">-- 请选择城市 --</option></select>
  <div id="wxSearchMsg" class="hint" style="min-height:15px"></div>
  <div class="row"><label>22 档演示天气 0..21<select id="wxDemo"></select></label></div>
  <div class="row"><label>时钟制式（3 款表盘统一）<select id="clockFmt"><option value="1">24 小时制</option><option value="0">12 小时制 (AM/PM)</option></select></label></div>
  <div class="btnrow">
    <button class="warn" onclick="post('/api/control',{app:0,lightning:1})">⚡ 一键触发闪电 EMP</button>
    <button onclick="post('/api/control',{app:0})">切到天气时钟</button>
  </div>
  <div class="grid2">
    <label class="chk"><input type="checkbox" id="tubeFx"> 电子管起弧/扫屏特效</label>
    <label>起弧风格<select id="tubeIgn"><option value="0">关闭</option><option value="1">柔和</option><option value="2">标准</option><option value="3">凌厉</option></select></label>
    <label>熄屏风格<select id="tubeSlp"><option value="0">直接熄灭</option><option value="1">余晖淡出</option></select></label>
    <label>镇流老化<select id="tubeAge"><option value="0">关闭</option><option value="1">轻微</option><option value="2">明显</option></select></label>
  </div>
  <div class="kv"><span>实时天气</span><b id="vWx">--</b></div>
  <div class="kv"><span>天气错误</span><b id="vWxErr">--</b></div>
</section>
<section class="card">
  <h2>双 UI 主题与莱茵动效</h2>
  <div class="row"><label>设备屏幕主题<select id="uiTheme"><option value="0">0 · M3E 现代圆润</option><option value="1">1 · 莱茵 RHINE · 分析系统</option></select></label></div>
  <div class="row"><label>页间切页动效<select id="pageAnim"><option value="0">0 · 关闭（极速直切）</option><option value="1">1 · 精简（方向斜切）</option><option value="2">2 · 完整（方向视差+落地微暗号）</option></select></label></div>
  <div class="row"><label class="chk"><input type="checkbox" id="rhineBoot"> 莱茵开机播 ∞ 原版 5 幕动画（1.8×）</label></div>
  <div class="btnrow">
  <button id="btnBootIntro" onclick="playBootIntro()">✦ 试播莱茵开机 ∞ 动画（11.2s 五幕）</button>
    <button onclick="switchThemeFast(1)">切到莱茵主题</button>
    <button onclick="switchThemeFast(0)">切回 M3E 主题</button>
  </div>
  <div class="hint">设备主题热切保留切入莱茵 ∞ 与切回 M3E 缪尔塞思水滴涟漪；试播 1.8× 原版 5 幕莱茵开机动画不写入 NVS。网页皮肤按钮仅切换本页外观，与设备屏幕完全独立。</div>
</section>
  </div>
  <div class="tabpane" id="tab-audio">
<section class="card">
  <h2>PC 伴侣远程开关（UDP 4211）</h2>
  <div class="svc-list">
    <div class="svc-row" id="svcNtfRow">
      <div class="svc-info">
        <div class="svc-name"><span class="svc-dot off" id="svcNtfDot"></span>通用通知监听（Antigravity / ReadyFor）</div>
        <div class="svc-sub off" id="svcNtfState">○ 离线</div>
      </div>
      <button class="svc-btn off" id="svcNtfBtn" disabled onclick="toggleSvc('notify')">未连接托盘</button>
    </div>
    <div class="svc-row" id="svcPcRow">
      <div class="svc-info">
  <div class="svc-name"><span class="svc-dot off" id="svcPcDot"></span>PC 性能监控（性能监测）</div>
        <div class="svc-sub off" id="svcPcState">○ 离线</div>
      </div>
      <button class="svc-btn off" id="svcPcBtn" disabled onclick="toggleSvc('pcmon')">未连接托盘</button>
    </div>
    <div class="svc-row" id="svcAudRow">
      <div class="svc-info">
        <div class="svc-name"><span class="svc-dot off" id="svcAudDot"></span>音频频谱 &amp; 歌词（音频监测）</div>
        <div class="svc-sub off" id="svcAudState">○ 离线</div>
      </div>
      <button class="svc-btn off" id="svcAudBtn" disabled onclick="toggleSvc('audio')">未连接托盘</button>
    </div>
  </div>
  <div class="hint" id="svcHint">请先在电脑运行 VFD_Companion_Tray.exe</div>
</section>
<section class="card">
  <h2>蜂鸣器与声音</h2>
  <div class="row"><label>蜂鸣器音量 <b id="vBuz">5/8</b></label></div>
  <input type="range" id="buzVol" min="0" max="8" step="1" value="5">
  <div class="row">
    <label class="chk"><input type="checkbox" id="buzClick"> 拨轮点击音</label>
    <label class="chk"><input type="checkbox" id="dndMute"> 勿扰静音</label>
  </div>
  <div class="btnrow" id="buzTests">
    <button data-buz="chord">开机和弦</button>
    <button data-buz="pomo">番茄胜利</button>
    <button data-buz="msg">消息提示</button>
    <button data-buz="ai">AI 完工</button>
    <button data-buz="sit">久坐提醒</button>
    <button data-buz="level">当前档位滴声</button>
  </div>
  <div class="hint">0 = 静音，1..8 档：10-bit LEDC 声学占空比上限 ≤50%（≤511/1023）。</div>
</section>
<section class="card">
  <h2>推送测试 & 爬虫信息卡</h2>
  <div class="grid2">
    <label>来源<input id="ntSource" value="WEBUI"></label>
    <label>旋律<select id="ntMelody"><option value="0">0 消息</option><option value="1">1 AI 完工</option><option value="2">2 番茄胜利</option><option value="3">3 久坐提醒</option></select></label>
    <label class="span2">标题<input id="ntTitle" value="测试通知"></label>
    <label class="span2">正文<textarea id="ntBody" rows="2">来自 505nm M3E WebUI 的推送测试</textarea></label>
    <label>优先级<select id="ntPriority"><option value="0">0 普通：顶部横幅 + 提示音</option><option value="1">1 高优：全屏反色弹窗 + 反色闪拍</option></select></label>
    <label>时间 (可选)<input id="ntTime" placeholder="HH:MM"></label>
  </div>
  <div class="btnrow">
    <button class="ok" onclick="sendNotify(0)">发送普通通知</button>
    <button class="warn" onclick="sendNotify(1)">发送高优通知</button>
    <button onclick="sendNotifyPreset()">AI 完工一键测试</button>
    <button onclick="post('/api/notify/read',{all:1}).then(loadInbox)">全部标已读</button>
  </div>
  <div id="notifyList" class="list"></div>
</section>
  </div>
  <div class="tabpane" id="tab-radar">
<section class="card">
  <h2>HLK-LD2410D 雷达</h2>
  <div class="kv"><span>协议 / 在线</span><b id="rProto">--</b></div>
  <div class="kv"><span>状态 / 距离 / 久坐</span><b id="rState">--</b></div>
  <div class="kv"><span>配置忙 / 自动门限进度</span><b id="rCfg">--</b></div>
  <canvas id="radarCv" width="640" height="170"></canvas>
  <div class="grid2">
    <label>限距 (m, 0.7~10)<input id="radMaxM" type="number" min="0.7" max="10" step="0.1" value="4"></label>
    <label>无人延迟 (s)<input id="radDis" type="number" min="0" max="65535" step="1" value="30"></label>
    <label class="chk"><input type="checkbox" id="radEng" checked> 工程模式 (0x00FF/0x0012)</label>
  </div>
  <div class="btnrow">
    <button class="ok" onclick="radarApply()">下发限距 / 无人延迟</button>
    <button onclick="radarApplyEng()">应用工程模式开关</button>
    <button onclick="radarCfg({autoGain:1})">自动增益 0x00EE</button>
    <button onclick="radarCfg({autoThresh:1})">空桌自动门限 0x0009</button>
    <button onclick="radarCfg({query:1})">查询进度</button>
    <button onclick="radarCfg({save:1})">掉电保存 0x00FD</button>
  </div>
  <div class="hint" id="rMsg">雷达 16 门能量：上排为运动 MOVE，下排为静止 STAT（另一色折线叠加）。LD2410D 需保持工程模式勾选才能输出 131 字节工程帧。</div>
</section>
  <section class="card">
  <h2>AHT20 温湿度校准</h2>
  <div class="grid2">
    <label>温度偏移 (℃)<input id="ahtTempOff" type="number" step="0.1" min="-10" max="10"></label>
    <label>湿度偏移 (%)<input id="ahtRhOff" type="number" step="1" min="-20" max="20"></label>
    <label>SoC 温漂 K<input id="ahtSocK" type="number" step="0.005" min="0" max="0.3"></label>
    <label>亮度温漂 K<input id="ahtBriK" type="number" step="0.01" min="0" max="0.5"></label>
    <label class="chk"><input type="checkbox" id="ahtAutoComp"> 自动温漂补偿</label>
  </div>
  <div class="btnrow"><button onclick="saveAht()">保存 AHT20 校准</button></div>
  </section>
  </div>
  <div class="tabpane" id="tab-cards">
  <section class="card">
  <h2>B 站粉丝原生直连</h2>
  <div class="grid2">
    <label class="chk" style="align-self:end"><input id="biliEn" type="checkbox" checked> 启用原生直连</label>
    <label>绑定负一屏槽位<select id="biliSlot"><option value="0">槽 0</option><option value="1" selected>槽 1</option><option value="2">槽 2</option><option value="3">槽 3</option></select></label>
    <label>B 站 UID<input id="biliUid" value="0" placeholder="纯数字 1~15 位"></label>
    <label>抓取间隔（分钟，1~1440）<input id="biliInt" type="number" min="1" max="1440" value="10"></label>
  </div>
  <div class="btnrow">
    <button class="ok" onclick="saveBili()">保存设置</button>
    <button onclick="refreshBili()">立即刷新粉丝数</button>
  </div>
  <div class="hint" id="biliStatus">当前粉丝 -- / 今日涨粉 -- / 上次同步 -- / 状态 --</div>
  <div class="hint" id="biliMsg"></div>
  <div class="hint">ESP32 断电/不开电脑也能独立刷新；建议间隔 ≥5 分钟防 B 站 412 风控。</div>
  </section>
  <section class="card">
  <h2>通用爬虫信息卡（LittleFS 4 槽）</h2>
  <div class="grid2">
    <label>槽位<select id="cardSlot" onchange="loadCards()"><option value="0">槽 0</option><option value="1">槽 1</option><option value="2">槽 2</option><option value="3">槽 3</option></select></label>
    <label>徽章<input id="cardBadge"></label>
    <label>标题<input id="cardTitle"></label>
    <label>数值<input id="cardValue"></label>
    <label class="span2">副标题<input id="cardSub"></label>
  </div>
  <div class="btnrow">
    <button class="ok" onclick="saveCard()">更新信息卡</button>
    <button onclick="loadCards(true)">读取 4 槽</button>
    <button onclick="cardPreset('power')">宿舍电费示例</button>
    <button onclick="cardPreset('fans')">B站粉丝示例</button>
    <button onclick="cardPreset('class')">下节课示例</button>
  </div>
  <div class="hint" id="cardMsg"></div>
  </section>
  <section class="card">
  <h2>今日待办（新增 / 勾选 / 删除）</h2>
  <div id="todoList" class="list"></div>
  <div class="row wrap">
    <input id="tText" placeholder="新待办内容">
    <input id="tTime" placeholder="HH:MM" style="max-width:80px">
    <label class="chk"><input id="tRep" type="checkbox"> 每日</label>
    <button onclick="addTodo()">添加</button>
  </div>
  <div class="btnrow"><button onclick="testTodo()">测试提醒 Alert</button></div>
  </section>
  </div>
  <div class="tabpane" id="tab-system">
  <section class="card">
  <h2>网络与系统</h2>
  <div class="label">Wi-Fi / 时间同步</div>
  <div class="grid2">
    <label>SSID<input id="wSsid"></label>
    <label>密码<input id="wPass" type="password" placeholder="留空不修改"></label>
    <label>NTP 服务器<input id="wNtp" value="ntp.aliyun.com"></label>
    <label>时区（小时）<input id="wTz" type="number" step="0.5" value="8"></label>
  </div>
  <div class="btnrow">
    <button onclick="saveWifi()">保存并连接 Wi-Fi</button>
    <button onclick="wifiScan()">扫描 Wi-Fi</button>
    <select id="wifiList" style="max-width:180px" onchange="pickWifi()"></select>
  </div>
  <div class="kv"><span>IP / 模式</span><b id="vIp">--</b></div>
  <div class="kv"><span>设备时间 / RTC / NTP</span><b id="vTime">--</b></div>
  <div class="btnrow"><button onclick="syncBrowserTime()">同步浏览器时间到设备</button></div>
  <div class="sep"></div>
  <div class="label">5 槽主页排序（CLOCK 固定 0 号位；通知中心：双击 SW2 打开）</div>
  <div id="orderList" class="orders"></div>
  <div class="btnrow">
    <button class="ok" onclick="saveOrder()">保存排序</button>
    <button onclick="resetOrder()">恢复默认 5 槽</button>
  </div>
  <div class="sep"></div>
  <div class="label">LittleFS 存储 / 外置字库 / OTA</div>
  <div class="bar"><div class="fill" id="fsBar"></div></div>
  <div class="kv"><span>LittleFS 容量</span><b id="fsText">--</b></div>
  <div class="row wrap">
    <label class="file">上传视频 .vfdv<input type="file" id="vidFile" accept=".vfdv"></label>
    <button onclick="uploadFile('/api/upload','vidFile')">上传视频</button>
  </div>
  <div class="row wrap">
    <label class="file">上传外置字库 .bin<input type="file" id="fontFile" accept=".bin"></label>
    <button onclick="uploadFile('/api/font','fontFile')">上传字库</button>
  </div>
  <div class="kv"><span>内嵌字库 / 片单</span><b id="clipsTxt">--</b></div>
  <div class="btnrow">
    <label class="chk"><input type="checkbox" id="otaArmed" onchange="post('/api/ota',{enable:this.checked?1:0})"> 武装 OTA 升级窗口（10 分钟）</label>
  </div>
  <div class="btnrow">
    <button onclick="post('/api/control',{app:4,refreshClips:1})">刷新视频片单</button>
    <button class="warn" onclick="post('/api/input',{key:'REBOOT'})">重启设备</button>
  </div>
  <div class="hint" id="sysMsg"></div>
  <div class="sep"></div>
  <div class="label">番茄钟快捷</div>
  <div class="btnrow">
    <button onclick="post('/api/pomo',{action:'toggle',switchApp:1})">开始 / 暂停</button>
    <button onclick="post('/api/pomo',{action:'skip',switchApp:1})">跳过阶段</button>
    <button onclick="post('/api/pomo',{action:'reset',switchApp:1})">重置</button>
    <button onclick="post('/api/pomo',{action:'stop',switchApp:1})">停止</button>
  </div>
  </section>
  </div>
</main>
</div>
<div class="toast" id="toast"></div>

<script>
const W=253,H=63,FB=2024;
const $=id=>document.getElementById(id);
const APPS=[[0,'天气时钟'],[2,'音频监测'],[3,'性能监测'],[9,'通知中心(双击SW2)'], [5,'番茄专注'],[6,'硬件自检'],[8,'日常简报'],[4,'复古视频'],[7,'护屏洗屏'],[10,'3D线框实验室'],[11,'8-bit音乐盒'],[12,'宽屏小游戏']];
const APP_NAMES={0:'天气时钟',2:'音频监测',3:'性能监测',4:'复古视频',5:'番茄专注',6:'硬件自检',7:'护屏洗屏',8:'日常简报',9:'通知中心',10:'3D线框实验室',11:'8-bit音乐盒',12:'宽屏小游戏'};
const WX_DEMO=['实时联网天气','实时天气·关闭特效','晴（白天）','晴夜星月','多云','阴','大雾','毛毛雨','小雨','中雨','阵雨','大雨','暴雨','雷阵雨+闪电','雨夹雪','小雪','中雪','大雪','暴雪','晴朗微风(3级·15km/h)','阴天大风(6级·44km/h)','暴雨狂风(8级·68km/h)'];
let S={}, toastTimer=0;
function toast(t){const e=$('toast');e.textContent=String(t);e.classList.add('on');clearTimeout(toastTimer);toastTimer=setTimeout(()=>e.classList.remove('on'),1800);}
// FW-09: unified AbortController timeout wrapper (screen 800ms, status/read 2000ms, writes 3500ms)
async function fetchT(url,opts={},timeoutMs=3500){
  const ctl=new AbortController();
  const timer=setTimeout(()=>ctl.abort(),timeoutMs);
  try{ return await fetch(url,Object.assign({},opts,{signal:ctl.signal})); }
  finally{ clearTimeout(timer); }
}
let mirAbort=null, mirPaused=false, postDepth=0, MIR_MS=90;
function pauseMirror(){
  mirPaused=true;
  if(mirTimer){ clearTimeout(mirTimer); mirTimer=0; }
  if(mirAbort){ try{ mirAbort.abort(); }catch(e){} mirAbort=null; }
  // FW-25: WS mirror runs on dedicated port :81, decoupled from :80 POSTs -> keep alive!
}
function resumeMirror(){
  if(postDepth>0) return;
  mirPaused=false;
  if(mirOn && !document.hidden && !wsOpen) pullScreen();
}
async function post(url,data){
  const body=new URLSearchParams();
  if(data) for(const k in data){ if(data[k]!==undefined && data[k]!==null) body.append(k,String(data[k])); }
  postDepth++; pauseMirror();
  try{
    const r=await fetchT(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body.toString()},3500);
    return await r.text();
  }catch(e){ return 'ERR_TIMEOUT'; }
  finally{ postDepth--; if(postDepth<=0){ postDepth=0; resumeMirror(); } }
}
async function getJson(url,timeoutMs=2000){ const r=await fetchT(url,{cache:'no-store'},timeoutMs); return await r.json(); }
function fmtNum(v,n=1){ return (v===undefined||v===null||isNaN(v))?'--':Number(v).toFixed(n); }
function isFocus(id){ return document.activeElement===$(id); }
// FW-09: dirty protection for editable text/number/password inputs
const DIRTY_SEL='input[type=text],input[type=number],input[type=password],input:not([type]),textarea';
document.addEventListener('input',e=>{ if(e.target && e.target.matches && e.target.matches(DIRTY_SEL)) e.target.dataset.dirty='1'; });
function clearDirty(ids){ for(const id of ids){ const e=$(id); if(e) e.dataset.dirty=''; } }
function setValForce(id,v){ const e=$(id); if(e){ e.value=v; e.dataset.dirty=''; } }
function setInput(id,v){ const e=$(id); if(e && !isFocus(id) && e.dataset.dirty!=='1') e.value=v; }
function setChecked(id,v){ const e=$(id); if(e) e.checked=!!v; }

let statusSoonTimer=0;
function scheduleStatusSoon(ms){
  if(statusSoonTimer) clearTimeout(statusSoonTimer);
  statusSoonTimer=setTimeout(()=>{ statusSoonTimer=0; if(!document.hidden) refreshStatus(); }, ms||450);
}
function toggleLang(){
  const nl=(S.lang===1)?0:1;
  if(wsSendCmd('L:'+nl)){ toast(nl?'设备语言: 中文':'Device language: EN'); scheduleStatusSoon(450); return; }
  post('/api/control',{lang:nl}).then(()=>{ toast(nl?'设备语言: 中文':'Device language: EN'); scheduleStatusSoon(350); });
}
// ---------------- FW-17C: independent device theme vs WebUI skin + Rhine motion controls ----------------
let webSkin='';
const WEB_SKIN_KEY='vfd_web_skin'; /* localStorage['vfd_web_skin'] */
function updateSkinBtn(){ const b=$('btnWebSkin'); if(b) b.textContent='皮肤: '+(webSkin==='rhine'?'莱茵':'暗夜'); }
function applyWebSkin(skin, animate){
  const rhine=(skin==='rhine');
  webSkin=rhine?'rhine':'';
  const root=document.documentElement;
  if(!animate){ root.dataset.skin=rhine?'rhine':''; updateSkinBtn(); return; }
  const els=Array.from(document.querySelectorAll('.card, .tabs')).filter(el=>el.offsetParent!==null || el.id==='tabs');
  els.forEach((el,idx)=>{ el.style.transitionDelay = (idx * 35) + 'ms'; });
  root.classList.add('skin-flip');
  root.dataset.skin=rhine?'rhine':'';
  updateSkinBtn();
  clearTimeout(window.__skinFlipTimer);
  window.__skinFlipTimer=setTimeout(()=>{ root.classList.remove('skin-flip'); els.forEach(el=>{ el.style.transitionDelay=''; }); },650);
}
function toggleWebSkin(){
  const next=(webSkin==='rhine')?'':'rhine';
  try{ localStorage.setItem(WEB_SKIN_KEY,next); }catch(e){}
  applyWebSkin(next,true);
  toast(next==='rhine'?'网页皮肤: 莱茵测控白橙蓝（独立于设备）':'网页皮肤: 暗夜 505nm（独立于设备）');
}
function switchThemeFast(next){
  const t=next?1:0;
  if(wsSendCmd('T:'+t)){ toast('设备主题: '+(t?'莱茵 RHINE':'M3E 现代圆润')); scheduleStatusSoon(450); return; }
  post('/api/control',{uiTheme:t}).then(()=>{ toast('设备主题: '+(t?'莱茵 RHINE':'M3E 现代圆润')); scheduleStatusSoon(350); });
}
function toggleDevTheme(){
  switchThemeFast((S.uiTheme===1)?0:1);
}
async function playBootIntro(){
  if(wsSendCmd('B:1')){ toast('已试播莱茵开机 ∞ 动画（11.2s 五幕，看左侧模拟屏）'); scheduleStatusSoon(450); return; }
  const r=await post('/api/control',{bootIntro:1});
  toast(r==='OK'?'已试播莱茵开机 ∞ 动画（11.2s 五幕，看左侧模拟屏）':(r||'已触发'));
  scheduleStatusSoon(450);
}
// ---------------- App quick buttons (FW-27: WS zero-latency direct switch) ----------------
(function(){ const box=$('appBtns'); for(const [id,nm] of APPS){ const b=document.createElement('button'); b.dataset.app=id; b.textContent=nm; b.onclick=()=>{ if(wsSendCmd('A:'+id)){ toast('切换到 '+nm); scheduleStatusSoon(450); } else { post('/api/control',{app:id}).then(()=>{toast('切换到 '+nm);scheduleStatusSoon(350);}); } }; box.appendChild(b);} })();
$('wxDemo').innerHTML=WX_DEMO.map((n,i)=>'<option value="'+i+'">'+i+' · '+n+'</option>').join('');

// ---------------- Realtime 253x63 505nm mirror (FW-27: 0-latency direct mode + optional 4-frame smooth buffer + WS bidirectional control) ----------------
const lcd=$('lcd'), lctx=lcd.getContext('2d');
const fimg=lctx.createImageData(W,H); // strictly 253x63 (8 bands x 253 cols = 2024 B)
const f32=new Uint32Array(fimg.data.buffer); // little-endian ABGR view for ultra-fast writes
const COL_ON=0xFFDEFF62, COL_OFF=0xFF161605; // #62ffde ON / #051616 OFF
const curFb=new Uint8Array(FB);
const wsDecodeFb=new Uint8Array(FB); // separate decoder state for incremental XOR+RLE diffs
const JB_CAP=4; // FW-27: light 4-frame cap (<=65ms) ONLY when user opts into 平滑缓冲
const jbPool=Array.from({length:JB_CAP},()=>new Uint8Array(FB));
const jbDt=new Uint8Array(JB_CAP);
const jbSeq=new Uint32Array(JB_CAP);
let jbHead=0, jbTail=0, jbCount=0, jbLastDrawT=0, jbDropped=0, jbMaxDepth=0, jbRaf=0;
let mirSmooth=false; // FW-27: default OFF -> 0-latency immediate rendering!
window.__vfdJbStats={get count(){return jbCount;},get dropped(){return jbDropped;},get maxDepth(){return jbMaxDepth;},get smooth(){return mirSmooth;}};
let mirSeq=0, mirBusy=false, mirOn=true, mirCount=0, mirBytesAcc=0, mirLastT=performance.now(), mirFpsVal=0, mirErr='';
let ws=null, wsOpen=false, wsRetryMs=1000, wsRetryTimer=0, wsEverOk=false;
let mirDirectRaf=0, mirDirectDirty=false;
function scheduleDirectDraw(){
  mirDirectDirty=true;
  if(!mirDirectRaf) mirDirectRaf=requestAnimationFrame(()=>{ mirDirectRaf=0; if(mirDirectDirty){ mirDirectDirty=false; drawFrame(curFb); } });
}
function jbReset(){
  jbHead=0; jbTail=0; jbCount=0; jbLastDrawT=0;
  if(jbRaf){ cancelAnimationFrame(jbRaf); jbRaf=0; }
}
function jbFlushToLatest(){
  if(jbCount>0){
    const lastIdx=(jbHead+JB_CAP-1)%JB_CAP;
    curFb.set(jbPool[lastIdx]);
    mirSeq=jbSeq[lastIdx];
    $('mSeq').textContent=mirSeq;
    jbReset();
    scheduleDirectDraw();
  } else {
    jbReset();
  }
}
function wsSendCmd(cmd){
  if(wsOpen && ws && ws.readyState===1){
    try{ ws.send(cmd); jbFlushToLatest(); return true; }catch(_){}
  }
  return false;
}
function jbPush(fb, seq, dtMs){
  if(!mirSmooth){
    curFb.set(fb);
    mirSeq=seq;
    $('mSeq').textContent=mirSeq;
    scheduleDirectDraw();
    return;
  }
  if(jbCount>=JB_CAP){
    jbTail=(jbTail+1)%JB_CAP; jbCount--; jbDropped++;
  }
  jbPool[jbHead].set(fb);
  jbDt[jbHead]=dtMs;
  jbSeq[jbHead]=seq;
  jbHead=(jbHead+1)%JB_CAP;
  jbCount++;
  if(jbCount>jbMaxDepth) jbMaxDepth=jbCount;
  if(!jbRaf) jbRaf=requestAnimationFrame(jbTick);
}
function jbTick(now){
  jbRaf=0;
  if(!mirOn || !mirSmooth || document.hidden || jbCount<=0) return;
  let doDraw=false;
  if(jbCount<=1){
    doDraw=true;
  } else {
    const hdrDt=jbDt[jbTail];
    const targetMs=Math.max(12, Math.min(20, hdrDt>0 ? hdrDt*0.92 : 16));
    if(jbLastDrawT===0 || (now-jbLastDrawT)>=targetMs-2) doDraw=true;
  }
  if(doDraw){
    const idx=jbTail;
    curFb.set(jbPool[idx]);
    drawFrame(curFb);
    mirSeq=jbSeq[idx];
    $('mSeq').textContent=mirSeq;
    jbTail=(jbTail+1)%JB_CAP;
    jbCount--;
    jbLastDrawT=now;
  }
  if(jbCount>0) jbRaf=requestAnimationFrame(jbTick);
}
if($('mirSmooth')) $('mirSmooth').onchange=e=>{ mirSmooth=!!e.target.checked; if(!mirSmooth) jbFlushToLatest(); };
function stopWs(){
  if(wsRetryTimer){ clearTimeout(wsRetryTimer); wsRetryTimer=0; }
  if(ws){ try{ ws.onopen=ws.onmessage=ws.onerror=ws.onclose=null; ws.close(); }catch(_){} ws=null; }
  wsOpen=false;
  jbReset();
}
function decodeXorRleJs(prev, enc, off, end){
  let i=off, o=0;
  while(i<end && o<FB){
    const ctrl=enc[i++];
    if(ctrl<128){
      o += ctrl + 1; // unchanged bytes already match curFb
    } else {
      const lit=(ctrl&127)+1;
      for(let k=0;k<lit && o<FB && i<end;k++) prev[o++]^=enc[i++];
    }
  }
  return o===FB;
}
function connectWs(){
  if(!mirOn || document.hidden || ws || location.protocol==='file:') return;
  try{
    const proto=(location.protocol==='https:')?'wss':'ws';
    const sock=new WebSocket(proto+'://'+location.hostname+':81/ws/screen');
    sock.binaryType='arraybuffer';
    ws=sock;
    const openGuard=setTimeout(()=>{ if(!wsOpen && ws===sock){ try{sock.close();}catch(_){} } },5000);
    sock.onopen=()=>{
      clearTimeout(openGuard);
      wsOpen=true; wsEverOk=true; wsRetryMs=1000;
      if(mirTimer){ clearTimeout(mirTimer); mirTimer=0; }
      if(mirAbort){ try{mirAbort.abort();}catch(_){} mirAbort=null; }
      mirErr='WS 实时流已连接';
      $('mErr').textContent=mirErr;
    };
    sock.onmessage=ev=>{
      if(!(ev.data instanceof ArrayBuffer) || ev.data.byteLength<8) return;
      const u8=new Uint8Array(ev.data);
      if(u8[0]!==0x56 || u8[1]!==0x4D) return; // 'VM' magic
      const flags=u8[2];
      const dtMs=u8[3]; // FW-26: device-side frame delta ms for adaptive jitter buffer pacing
      const seq=(u8[4]|(u8[5]<<8)|(u8[6]<<16)|(u8[7]<<24))>>>0;
      if(flags===0){
        if(u8.length!==8+FB) return;
        wsDecodeFb.set(u8.subarray(8,8+FB));
      } else if(flags===1){
        if(!decodeXorRleJs(wsDecodeFb,u8,8,u8.length)) return;
      } else return;
      mirCount++; mirBytesAcc+=u8.length;
      jbPush(wsDecodeFb, seq, dtMs);
      const now=performance.now();
      if(now-mirLastT>=1000){
        mirFpsVal=mirCount*1000/(now-mirLastT);
        const avgKB=(mirBytesAcc/Math.max(1,mirCount))/1024;
        mirCount=0; mirBytesAcc=0; mirLastT=now;
        const txt='WS '+mirFpsVal.toFixed(1)+' fps · '+avgKB.toFixed(2)+' KB/帧';
        $('mRate').textContent=txt;
        if($('cFps')) $('cFps').textContent=mirFpsVal.toFixed(1)+' fps';
      }
      mirErr='';
      $('mErr').textContent='';
    };
    sock.onerror=()=>{ clearTimeout(openGuard); };
    sock.onclose=()=>{
      clearTimeout(openGuard);
      const wasOpen=wsOpen;
      if(ws===sock) ws=null;
      wsOpen=false;
      if(mirOn && !document.hidden){
        mirErr=wasOpen?'WS 重连中(HTTP 兜底)…':'HTTP 降级镜像';
        $('mErr').textContent=mirErr;
        if(!mirTimer && !mirPaused) pullScreen();
        if(!wsRetryTimer){
          const d=wsRetryMs; wsRetryMs=Math.min(8000,wsRetryMs*2);
          wsRetryTimer=setTimeout(()=>{ wsRetryTimer=0; connectWs(); }, d);
        }
      }
    };
  }catch(e){
    ws=null; wsOpen=false;
    if(!mirTimer && mirOn && !mirPaused && !document.hidden) pullScreen();
  }
}
$('mirOn').onchange=e=>{
  mirOn=e.target.checked;
  if(mirOn){ connectWs(); if(!wsOpen) pullScreen(); }
  else { stopWs(); if(mirTimer){ clearTimeout(mirTimer); mirTimer=0; } if(mirAbort){ try{mirAbort.abort();}catch(_){} mirAbort=null; } }
};
function drawFrame(b){
  // FW-25: Uint32Array + 8-row band-unrolled write (<0.1ms per 253x63 frame)
  for(let band=0;band<7;band++){
    const src=band*W;
    const r0=(band*8)*W;
    for(let x=0;x<W;x++){
      const v=b[src+x];
      const p=r0+x;
      f32[p]    =(v&128)?COL_ON:COL_OFF;
      f32[p+W]  =(v&64) ?COL_ON:COL_OFF;
      f32[p+W*2]=(v&32) ?COL_ON:COL_OFF;
      f32[p+W*3]=(v&16) ?COL_ON:COL_OFF;
      f32[p+W*4]=(v&8)  ?COL_ON:COL_OFF;
      f32[p+W*5]=(v&4)  ?COL_ON:COL_OFF;
      f32[p+W*6]=(v&2)  ?COL_ON:COL_OFF;
      f32[p+W*7]=(v&1)  ?COL_ON:COL_OFF;
    }
  }
  const src7=7*W, r7=56*W;
  for(let x=0;x<W;x++){
    const v=b[src7+x];
    const p=r7+x;
    f32[p]    =(v&128)?COL_ON:COL_OFF;
    f32[p+W]  =(v&64) ?COL_ON:COL_OFF;
    f32[p+W*2]=(v&32) ?COL_ON:COL_OFF;
    f32[p+W*3]=(v&16) ?COL_ON:COL_OFF;
    f32[p+W*4]=(v&8)  ?COL_ON:COL_OFF;
    f32[p+W*5]=(v&4)  ?COL_ON:COL_OFF;
    f32[p+W*6]=(v&2)  ?COL_ON:COL_OFF;
  }
  // 505nm phosphor raster directly at 253x63; CSS drop-shadow + .lcd-grid provide soft glow & dot matrix
  lctx.putImageData(fimg,0,0);
}
let mirTimer=0;
async function pullScreen(){
  if(mirTimer){ clearTimeout(mirTimer); mirTimer=0; }
  if(wsOpen || !mirOn || mirPaused || document.hidden || mirBusy) return;
  mirBusy=true;
  let fresh=false;
  const ctl=new AbortController(); mirAbort=ctl;
  const tmr=setTimeout(()=>ctl.abort(),800);
  try{
    const r=await fetch('/api/screen?seq='+mirSeq,{cache:'no-store',signal:ctl.signal});
    if(r.status===200){
      const ab=await r.arrayBuffer();
      if(ab.byteLength===FB){
        curFb.set(new Uint8Array(ab));
        drawFrame(curFb);
        const hs=r.headers.get('X-Frame-Seq');
        if(hs && !isNaN(parseInt(hs))) mirSeq=parseInt(hs);
        $('mSeq').textContent=mirSeq;
        fresh=true; mirCount++;
        const now=performance.now();
        if(now-mirLastT>=1000){
          mirFpsVal=mirCount*1000/(now-mirLastT); mirCount=0; mirLastT=now;
          $('mRate').textContent='HTTP '+mirFpsVal.toFixed(1)+' fps';
          if($('cFps')) $('cFps').textContent='HTTP '+mirFpsVal.toFixed(1)+' fps';
        }
        mirErr='HTTP 降级';
      }
    }
  }catch(e){ if(e && e.name==='AbortError') mirErr=''; else mirErr='镜像连接中…'; }
  finally{ clearTimeout(tmr); if(mirAbort===ctl) mirAbort=null; mirBusy=false; }
  $('mErr').textContent=mirErr;
  MIR_MS=fresh?35:90;
  if(!wsOpen && mirOn && !mirPaused && !document.hidden) mirTimer=setTimeout(pullScreen, MIR_MS);   // 90ms idle / 35ms active HTTP fallback
}


// ---------------- FW-08 right tabs + wake-fx demo ----------------
document.querySelectorAll('#tabs .tab').forEach(b=>b.onclick=()=>{
  document.querySelectorAll('#tabs .tab').forEach(x=>x.classList.toggle('act',x===b));
  document.querySelectorAll('.tabpane').forEach(p=>p.classList.toggle('act',p.id==='tab-'+b.dataset.tab));
  if(b.dataset.tab==='radar') setTimeout(drawRadar,0);
  if(b.dataset.tab==='audio') loadInbox();
});
async function playWakeFx(){
  if(wsSendCmd('W:1')){ toast('已触发当前页亮屏动效（看左侧模拟屏）'); scheduleStatusSoon(450); return; }
  const r=await post('/api/control',{wakeFx:1});
  toast(r==='OK'?'已触发当前页亮屏动效（看左侧模拟屏）':(r||'已触发')); scheduleStatusSoon(450);
}

// ---------------- Virtual wheel / SW2 (FW-27: WS bidirectional zero-latency + HTTP fallback) ----------------
const KEY_WS_MAP={L:'left',R:'right',OK:'ok',DOUBLE:'double',LONG:'longok',LLONG:'longleft',RLONG:'longright'};
document.querySelectorAll('[data-key]').forEach(b=>b.onclick=()=>{
  const k=b.dataset.key, wk=KEY_WS_MAP[k];
  if(wk && wsSendCmd('K:'+wk)){ scheduleStatusSoon(450); return; }
  post('/api/input',{key:k}).then(()=>{ scheduleStatusSoon(450); });
});
document.querySelectorAll('[data-sw2]').forEach(b=>b.onclick=()=>{
  const ev=b.dataset.sw2;
  if(wsSendCmd('S:'+ev)){ scheduleStatusSoon(450); return; }
  post('/api/input/sw2',{event:ev}).then(()=>{ scheduleStatusSoon(450); });
});

// ---------------- Brightness / Sound controls ----------------
$('manualLevel').oninput=e=>{ $('vManual').textContent=e.target.value+'/10'; };
$('manualLevel').onchange=e=>{ post('/api/settings',{manualLevel:e.target.value}).then(()=>{ toast('手动亮度 '+e.target.value+'/10'); refreshStatus(); }); };
$('autoB').onchange=e=>{ post('/api/settings',{autoB:e.target.checked?1:0}).then(refreshStatus); };
$('autoMin').oninput=e=>{ $('vMinB').textContent=e.target.value; };
$('autoMin').onchange=e=>{ post('/api/settings',{autoMin:e.target.value}).then(refreshStatus); };
$('autoMax').oninput=e=>{ $('vMaxB').textContent=e.target.value; };
$('autoMax').onchange=e=>{ post('/api/settings',{autoMax:e.target.value}).then(refreshStatus); };
$('buzVol').oninput=e=>{ $('vBuz').textContent=e.target.value+(e.target.value==='0'?' 静音':'/8'); };
$('buzVol').onchange=e=>{ post('/api/settings',{buzVol:e.target.value}).then(()=>{ toast('蜂鸣器音量 '+e.target.value+'/8'); refreshStatus(); }); };
$('buzClick').onchange=e=>{ post('/api/settings',{buzClick:e.target.checked?1:0}).then(refreshStatus); };
$('dndMute').onchange=e=>{ post('/api/settings',{dndMute:e.target.checked?1:0}).then(refreshStatus); };
document.querySelectorAll('#buzTests button').forEach(b=>b.onclick=()=>{ post('/api/buzzer/test',{kind:b.dataset.buz}).then(r=>toast(r)); });

// ---------------- Weather / tube FX ----------------
let wxSearchItems=[];
async function saveWeather(){
  const p={city:$('wxCity').value,lat:$('wxLat').value,lon:$('wxLon').value,wxSrc:$('wxSrc').value,locId:$('qwLocId').value,qwHost:$('qwHost').value};
  if($('qwKey').value.trim()) p.qwKey=$('qwKey').value.trim();
  const r=await post('/api/weather',p);
  clearDirty(['wxCity','wxLat','wxLon','wxSrc','qwHost','qwLocId','qwKey']);
  $('qwKey').dataset.dirty=''; $('qwKey').value=''; toast('天气已保存，后台刷新中…'); refreshStatus();
}
$('wxSrc').addEventListener('change',()=>{ $('wxSrc').dataset.dirty='1'; });
$('ahtAutoComp').addEventListener('change',()=>{ $('ahtAutoComp').dataset.dirty='1'; });
let wxSearchBusy=false;
async function searchCity(){
  if(wxSearchBusy) return;
  const q=$('wxCity').value.trim(); const msg=$('wxSearchMsg'); const btn=$('btnWxSearch');
  if(!q){ if(msg) msg.textContent='请先输入城市名'; toast('请先输入城市名'); return; }
  wxSearchBusy=true; if(btn) btn.disabled=true; if(msg) msg.textContent='正在搜索 '+q+' …';
  postDepth++; pauseMirror();
  try{
    const p={q:q, wxSrc:$('wxSrc').value, qwHost:$('qwHost').value.trim()};
    if($('qwKey').value.trim()) p.qwKey=$('qwKey').value.trim();
    // FW-13 P1: 7s timeout for slow city geocoding + mirror paused until done
    const r=await fetchT('/api/wxsearch',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(p).toString()},7000);
    if(!r.ok){ if(msg) msg.textContent='搜索失败 HTTP '+r.status; toast('搜索失败 HTTP '+r.status); return; }
    const j=await r.json();
    if(j.err){
      const em={bad_host:'QWeather Host 格式不合法 (bad_host)', offline_or_empty:'WiFi 未连接或城市为空', timeout:'搜索超时', task_fail:'设备任务创建失败', oom:'设备内存不足'};
      const et=em[j.err]||('搜索失败: '+j.err);
      if(msg) msg.textContent=et; toast(et); $('wxSearchList').style.display='none'; return;
    }
    wxSearchItems=j.items||[];
    const sel=$('wxSearchList');
    if(!wxSearchItems.length){ sel.style.display='none'; if(msg) msg.textContent='未找到「'+q+'」，请换个城市名'; toast('未找到城市'); return; }
    sel.innerHTML='<option value="">-- 请选择城市 --</option>'+wxSearchItems.map((it,i)=>'<option value="'+i+'">'+esc((it.name||'')+' '+(it.adm1||'')+' '+(it.adm2||''))+'</option>').join('');
    sel.style.display='block'; if(msg) msg.textContent='找到 '+wxSearchItems.length+' 个地点，选择后自动保存'; toast('找到 '+wxSearchItems.length+' 个地点');
  }catch(e){ const et=(e&&e.name==='AbortError')?'搜索超时':'搜索失败：网络异常'; if(msg) msg.textContent=et; toast(et); }
  finally{ wxSearchBusy=false; if(btn) btn.disabled=false; postDepth--; if(postDepth<=0){ postDepth=0; resumeMirror(); } }
}
function applyCityChoice(){
  const raw=$('wxSearchList').value; if(raw==='') return; // placeholder: no auto-save
  const i=parseInt(raw,10); if(isNaN(i)) return; const it=wxSearchItems[i]; if(!it) return;
  setValForce('wxCity', it.name||$('wxCity').value); setValForce('wxLat', it.lat); setValForce('wxLon', it.lon); setValForce('qwLocId', it.id||'');
  saveWeather();
}
$('wxDemo').onchange=e=>{ post('/api/settings',{wxDemo:e.target.value}).then(refreshStatus); };
$('tubeFx').onchange=e=>{ post('/api/settings',{tubeFx:e.target.checked?1:0}).then(refreshStatus); };
$('clockFmt').onchange=e=>{ post('/api/settings',{clock24h:e.target.value}).then(refreshStatus); };
$('uiTheme').onchange=e=>{ post('/api/settings',{uiTheme:e.target.value}).then(()=>{ toast('设备主题: '+(Number(e.target.value)===1?'莱茵 RHINE':'M3E 现代圆润')); refreshStatus(); }); };
$('pageAnim').onchange=e=>{ post('/api/settings',{pageAnimMode:e.target.value}).then(refreshStatus); };
$('rhineBoot').onchange=e=>{ post('/api/settings',{rhineBootAnim:e.target.checked?1:0}).then(refreshStatus); };
$('tubeIgn').onchange=e=>{ post('/api/settings',{tubeIgn:e.target.value}).then(refreshStatus); };
$('tubeSlp').onchange=e=>{ post('/api/settings',{tubeSlp:e.target.value}).then(refreshStatus); };
$('tubeAge').onchange=e=>{ post('/api/settings',{tubeAge:e.target.value}).then(refreshStatus); };

// ---------------- Radar ----------------
function radarApply(){
  radarCfg({maxDistM:$('radMaxM').value, disappearSec:$('radDis').value});
}
function radarApplyEng(){
  radarCfg({engineering:$('radEng').checked?1:0});
}
async function radarCfg(obj){
  const r=await post('/api/radar/config',obj);
  if(obj && (obj.maxDistM!==undefined || obj.disappearSec!==undefined)) clearDirty(['radMaxM','radDis']);
  $('rMsg').textContent=r; toast(r); setTimeout(refreshStatus,200);
}
function drawRadar(){
  const cv=$('radarCv'), ctx=cv.getContext('2d'), CW=cv.width, CH=cv.height;
  ctx.fillStyle='#020b0c'; ctx.fillRect(0,0,CW,CH);
  const mv=Array.isArray(S.radarMoveDb)?S.radarMoveDb:new Array(16).fill(0);
  const st=Array.isArray(S.radarStatDb)?S.radarStatDb:new Array(16).fill(0);
  const x0=42, x1=CW-10;
  const yTopM=12, yBaseM=82, yTopS=96, yBaseS=152;
  ctx.strokeStyle='#10403c'; ctx.lineWidth=1;
  const y0=10,y1=CH-20;
  for(let i=0;i<=4;i++){
    const y=y1-(y1-y0)*i/4;
    ctx.beginPath(); ctx.moveTo(x0,y+.5); ctx.lineTo(x1,y+.5); ctx.stroke();
    ctx.fillStyle='#4f8f87'; ctx.font='10px monospace'; ctx.fillText((i*15)+'dB',4,y+3);
  }
  const bw=(x1-x0)/16;
  for(let i=0;i<16;i++){
    const cx=x0+(i+0.5)*bw;
    ctx.fillStyle='#3cffd6';
    const hm=Math.max(0,Math.min(1,(Number(mv[i])||0)/60));
    ctx.fillRect(cx-bw*0.32, yBaseM-hm*(yBaseM-yTopM), bw*0.28, hm*(yBaseM-yTopM));
    ctx.fillStyle='#66b8ff';
    const hs=Math.max(0,Math.min(1,(Number(st[i])||0)/60));
    ctx.fillRect(cx+bw*0.04, yBaseS-hs*(yBaseS-yTopS), bw*0.28, hs*(yBaseS-yTopS));
    ctx.fillStyle='#5f8f89'; ctx.font='10px monospace'; ctx.fillText(String(i),cx-6,CH-4);
  }
  // overlay polylines
  function line(arr,ytop,ybase,color,dash){
    ctx.strokeStyle=color; ctx.lineWidth=1.4; ctx.setLineDash(dash||[]); ctx.beginPath();
    for(let i=0;i<16;i++){ const cx=x0+(i+0.5)*bw; const h=Math.max(0,Math.min(1,(Number(arr[i])||0)/60)); const y=ybase-h*(ybase-ytop); if(i===0) ctx.moveTo(cx,y); else ctx.lineTo(cx,y); }
    ctx.stroke(); ctx.setLineDash([]);
  }
  line(mv,yTopM,yBaseM,'#b6fff2');
  line(st,yTopS,yBaseS,'#d6ecff',[4,3]);
  ctx.fillStyle='#3cffd6'; ctx.font='11px monospace'; ctx.fillText('MOVE',x1-46,22);
  ctx.fillStyle='#66b8ff'; ctx.fillText('STAT',x1-46,108);
  ctx.fillStyle='#4f8f87'; ctx.font='10px monospace'; ctx.fillText('0',x0,CH-4);
}

// ---------------- Notifications & cards ----------------
async function sendNotify(forceP){
  const p=(forceP===0||forceP===1)?forceP:parseInt($('ntPriority').value||'0');
  const obj={source:$('ntSource').value,title:$('ntTitle').value,body:$('ntBody').value,priority:p,melody:$('ntMelody').value};
  if($('ntTime').value.trim()) obj.time=$('ntTime').value.trim();
  const r=await post('/api/notify',obj);
  toast(r); loadInbox(); refreshStatus();
}
function sendNotifyPreset(){
  $('ntSource').value='PC SMTC'; $('ntTitle').value='AI 任务已完成'; $('ntBody').value='FW-06 收官构建成功，请查看结果喵~'; $('ntPriority').value='1'; $('ntMelody').value='1'; $('ntTime').value='';
  sendNotify(1);
}
async function loadInbox(){
  try{
    const j=await getJson('/api/notify');
    const box=$('notifyList'); const items=j.items||[];
    if(!items.length){ box.innerHTML='<div class="item"><div class="s">暂无未读消息 / INBOX EMPTY</div></div>'; return; }
    box.innerHTML=items.map(it=>'<div class="item '+(it.priority?'high ':'')+(it.unread?'unread':'')+'"><div class="t"><span>'+esc(it.source)+' · '+esc(it.title)+'</span><span class="tag">'+(it.priority?'HIGH':'MSG')+(it.unread?' · UNREAD':'')+'</span></div><div class="s">'+esc(it.body)+' <span style="color:#4f8fd6">['+esc(it.time)+']</span></div></div>').join('');
  }catch(e){}
}
function esc(s){ return String(s==null?'':s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
// FW-11/14: PC companion remote service switch (all commands via post() priority queue)
let svcBusy={};
async function svcCmd(svc, start){
  const r=await post('/api/service',{svc:svc, act:start?'start':'stop', action:start?'start':'stop'});
  let msg=''; let ok=false;
  try{
    const j=JSON.parse(r); ok=!!j.ok;
    if(ok) msg=(start?'已下发启动指令 · ':'已下发停止指令 · ')+svc;
    else msg=(j.err==='offline')?'请先在电脑运行 VFD_Companion_Tray.exe':('下发失败: '+(j.err||r));
  }catch(e){ msg='下发失败: '+r; }
  $('svcHint').textContent=msg; toast(msg); refreshStatus();
  return ok;
}
// FW-14: single-button dynamic toggle (offline hint / red STOP when running / cyan START when standby)
async function toggleSvc(svc){
  if(svcBusy[svc]) return;
  const map={notify:{p:'Ntf',on:'svcNtfOn',run:'svcNtfRun'},pcmon:{p:'Pc',on:'svcPcOn',run:'svcPcRun'},audio:{p:'Aud',on:'svcAudOn',run:'svcAudRun'}};
  const m=map[svc]; if(!m) return;
  const btn=$('svc'+m.p+'Btn'); const hint=$('svcHint');
  if(!S[m.on]){
    if(hint) hint.textContent='请先在电脑运行 VFD_Companion_Tray.exe';
    toast('请先在电脑运行 VFD_Companion_Tray.exe');
    return;
  }
  const start=!S[m.run];
  svcBusy[svc]=true;
  if(btn){ btn.disabled=true; btn.textContent=start?'启动中…':'停止中…'; }
  if(hint) hint.textContent=(start?'正在启动 ':'正在停止 ')+svc+' …';
  try{ await svcCmd(svc, start?1:0); }
  finally{ svcBusy[svc]=false; refreshStatus(); }
}
function renderSvc(prefix,on,run,ip){
  const row=$('svc'+prefix+'Row'), dot=$('svc'+prefix+'Dot'), sub=$('svc'+prefix+'State'), btn=$('svc'+prefix+'Btn');
  if(!row||!dot||!sub||!btn) return;
  const svc=(prefix==='Ntf')?'notify':(prefix==='Pc'?'pcmon':'audio');
  const busy=svcBusy[svc]||false;
  row.classList.toggle('run', !!(on&&run));
  dot.classList.remove('off','on','run');
  sub.classList.remove('off','on','run');
  btn.classList.remove('start','stop','off');
  if(!on){
    dot.classList.add('off'); sub.classList.add('off'); sub.textContent='○ 离线';
    btn.classList.add('off'); btn.disabled=true; btn.textContent='未连接托盘';
  }else if(run){
    dot.classList.add('run'); sub.classList.add('run'); sub.textContent='● 运行中'+(ip?(' · '+ip):'');
    btn.classList.add('stop'); btn.disabled=!!busy; btn.textContent=busy?'停止中…':'■ 停止';
  }else{
    dot.classList.add('on'); sub.classList.add('on'); sub.textContent='● 在线待命'+(ip?(' · '+ip):'');
    btn.classList.add('start'); btn.disabled=!!busy; btn.textContent=busy?'启动中…':'▶ 启动';
  }
}

// FW-10: Bilibili native follower direct config (dirty-protected + POST priority)
$('biliEn').addEventListener('change',()=>{ $('biliEn').dataset.dirty='1'; });
$('biliSlot').addEventListener('change',()=>{ $('biliSlot').dataset.dirty='1'; });
async function saveBili(){
  const uid=($('biliUid').value||'').trim();
  if(!/^[0-9]{1,15}$/.test(uid)){ const m='UID 必须为 1~15 位纯数字'; $('biliMsg').textContent=m; toast(m); return; }
  const iv=parseInt($('biliInt').value,10);
  if(isNaN(iv)||iv<1||iv>1440){ const m='抓取间隔需 1~1440 分钟'; $('biliMsg').textContent=m; toast(m); return; }
  const slot=parseInt($('biliSlot').value,10);
  const r=await post('/api/bili',{enabled:$('biliEn').checked?1:0,uid:uid,intervalMin:iv,slot:isNaN(slot)?0:slot});
  if(r==='OK'){ clearDirty(['biliUid','biliInt','biliEn','biliSlot']); $('biliMsg').textContent='已保存 · 启用时后台立即拉取'; toast('B站粉丝设置已保存'); }
  else if(r==='UID_INVALID'){ $('biliMsg').textContent='UID 无效（需 1~15 位纯数字）'; toast('UID 无效'); }
  else { $('biliMsg').textContent='保存失败: '+r; toast('保存失败: '+r); }
  refreshStatus();
}
async function refreshBili(){
  const r=await post('/api/bili/refresh',{});
  if(r==='OK'){ $('biliMsg').textContent='已触发后台拉取，稍后自动刷新状态'; toast('已触发后台刷新'); }
  else if(r==='OFFLINE'){ $('biliMsg').textContent='WiFi 未连接，无法刷新'; toast('WiFi 未连接'); }
  else if(r==='UID_INVALID'){ $('biliMsg').textContent='UID 无效'; toast('UID 无效'); }
  else { $('biliMsg').textContent='刷新请求失败: '+r; toast('刷新失败: '+r); }
  refreshStatus();
}
let cardsCache=[];
async function loadCards(force){
  try{
    const arr=await getJson('/api/cards'); cardsCache=arr||[];
    const sl=parseInt($('cardSlot').value||'0'); const c=cardsCache[sl]||{};
    setValForce('cardTitle', c.title||''); setValForce('cardValue', c.value||''); setValForce('cardSub', c.sub||''); setValForce('cardBadge', c.badge||'');
    if(force) $('cardMsg').textContent='已读取 4 槽: '+cardsCache.map(x=>x.title||'-').join(' / ');
  }catch(e){}
}
async function saveCard(){
  const slot=parseInt($('cardSlot').value||'0');
  const r=await post('/api/card/'+slot,{title:$('cardTitle').value,value:$('cardValue').value,sub:$('cardSub').value,badge:$('cardBadge').value});
  clearDirty(['cardTitle','cardValue','cardSub','cardBadge']);
  $('cardMsg').textContent=r; toast(r); loadCards();
}
function cardPreset(kind){
  if(kind==='power'){ $('cardTitle').value='宿舍电费'; $('cardValue').value='12.8 元'; $('cardSub').value='约 4.2 天'; $('cardBadge').value='谷电'; }
  else if(kind==='fans'){ $('cardTitle').value='B站粉丝'; $('cardValue').value='1,284'; $('cardSub').value='+37 今日'; $('cardBadge').value='UP'; }
  else { $('cardTitle').value='下节课'; $('cardValue').value='14:00 数学'; $('cardSub').value='教二 302'; $('cardBadge').value='课表'; }
  clearDirty(['cardTitle','cardValue','cardSub','cardBadge']);
  saveCard();
}

// ---------------- System: WiFi / time / order / AHT / todo / storage ----------------
async function saveWifi(){
  const obj={ssid:$('wSsid').value,pass:$('wPass').value,ntp:$('wNtp').value,tzH:$('wTz').value};
  const r=await post('/api/wifi',obj); clearDirty(['wSsid','wPass','wNtp','wTz']); $('wPass').value=''; $('sysMsg').textContent=r; toast(r);
}
async function wifiScan(){
  $('sysMsg').textContent='正在扫描 Wi-Fi…';
  try{ const arr=await getJson('/api/wifiscan'); const sel=$('wifiList');
    sel.innerHTML='<option value="">选择网络 ('+arr.length+')</option>'+arr.map((a,i)=>'<option value="'+i+'">'+esc(a.ssid)+' ('+a.rssi+'dBm)'+(a.enc?' 🔒':'')+'</option>').join('');
    sel._arr=arr; $('sysMsg').textContent='扫描完成: '+arr.length+' 个网络';
  }catch(e){ $('sysMsg').textContent='扫描失败'; }
}
function pickWifi(){ const sel=$('wifiList'); const i=parseInt(sel.value); if(isNaN(i)) return; const a=(sel._arr||[])[i]; if(a){ $('wSsid').value=a.ssid; $('wSsid').dataset.dirty='1'; } }
function syncBrowserTime(){
  const tzSec=-new Date().getTimezoneOffset()*60; const ep=Math.floor(Date.now()/1000);
  post('/api/time',{epoch:ep,tzSec:tzSec}).then(r=>{ toast('时间已同步'); $('sysMsg').textContent=r; refreshStatus(); });
}
let orderDirty=false, orderCache='';
function renderOrder(force){
  // FW-13 P1: never let 1.5s refreshStatus clobber an in-progress drag/edit unless forced
  if(!force && orderDirty) return;
  const box=$('orderList'); const arr=(S.pageOrder&&S.pageOrder.length===5)?S.pageOrder.slice():[0,2,3,5,6];
  const key=arr.join(',');
  if(!force && key===orderCache) return;
  orderCache=key; box.innerHTML='';
  arr.forEach((id,idx)=>{
    const d=document.createElement('div'); d.className='order'+(idx===0?' locked':'');
    const nm=document.createElement('span'); nm.className='nm'; nm.textContent=(idx+1)+'. '+(APP_NAMES[id]||('App '+id))+(idx===0?' 🔒':'');
    d.appendChild(nm);
    if(idx>0){
      const up=document.createElement('button'); up.textContent='▲'; up.disabled=idx<=1;
      up.onclick=()=>{ const t=arr[idx-1]; arr[idx-1]=arr[idx]; arr[idx]=t; orderDirty=true; orderCache=''; S.pageOrder=arr; renderOrder(true); };
      const dn=document.createElement('button'); dn.textContent='▼'; dn.disabled=idx>=4;
      dn.onclick=()=>{ const t=arr[idx+1]; arr[idx+1]=arr[idx]; arr[idx]=t; orderDirty=true; orderCache=''; S.pageOrder=arr; renderOrder(true); };
      d.appendChild(up); d.appendChild(dn);
    }
    box.appendChild(d);
  });
  box._arr=arr;
}
function saveOrder(){
  const arr=( $('orderList')._arr || (S.pageOrder||[0,2,3,5,6]) );
  post('/api/settings',{pageOrder:arr.join(',')}).then(r=>{ orderDirty=false; orderCache=''; toast('5 槽排序已保存'); refreshStatus(); });
}
function resetOrder(){ orderDirty=true; orderCache=''; S.pageOrder=[0,2,3,5,6]; renderOrder(true); saveOrder(); }
async function saveAht(){
  const obj={ahtTempOff:$('ahtTempOff').value,ahtRhOff:$('ahtRhOff').value,ahtSocK:$('ahtSocK').value,ahtBriK:$('ahtBriK').value,ahtAutoComp:$('ahtAutoComp').checked?1:0};
  await post('/api/settings',obj); clearDirty(['ahtTempOff','ahtRhOff','ahtSocK','ahtBriK','ahtAutoComp']); toast('AHT20 校准已保存'); refreshStatus();
}
function renderTodos(){
  const box=$('todoList'); const arr=S.todos||[];
  if(!arr.length){ box.innerHTML='<div class="item"><div class="s">暂无待办，在下方添加</div></div>'; return; }
  box.innerHTML=arr.map(it=>{
    const tm=(it.h>23)?'--:--':(String(it.h).padStart(2,'0')+':'+String(it.m).padStart(2,'0'));
    return '<div class="item"><div class="t"><label class="chk"><input type="checkbox" '+(it.done?'checked':'')+' data-todo="'+it.id+'"> '+esc(it.text)+'</label><span class="tag">'+tm+(it.rep?' 每日':'')+'</span></div><button style="margin-top:4px;font-size:11px" data-del="'+it.id+'">删除</button></div>';
  }).join('');
  box.querySelectorAll('[data-todo]').forEach(cb=>cb.onchange=()=>post('/api/todo',{act:'toggle',id:cb.dataset.todo}).then(refreshStatus));
  box.onclick=e=>{
    const b=e.target && e.target.closest ? e.target.closest('[data-del]') : null;
    if(b){ post('/api/todo',{act:'del',id:b.dataset.del}).then(refreshStatus); }
  };
}
async function addTodo(){
  const t=$('tText').value.trim(); if(!t){ toast('请输入待办内容'); return; }
  await post('/api/todo',{act:'add',text:t,time:$('tTime').value.trim(),rep:$('tRep').checked?1:0});
  clearDirty(['tText','tTime']); $('tText').value=''; $('tTime').value=''; refreshStatus();
}
function testTodo(){ post('/api/todo',{act:'test',text:'505nm WebUI 测试提醒 Alert'}).then(r=>toast(r)); }
async function uploadFile(url,inputId){
  const f=$(inputId).files[0]; if(!f){ toast('请先选择文件'); return; }
  const kb=Math.max(0.1,f.size/1024);
  $('sysMsg').textContent='正在上传 '+f.name+'（'+kb.toFixed(1)+' KB）… 请勿关闭页面';
  const fd=new FormData(); fd.append('file',f);
  let upSec=0;
  const upHint=setInterval(()=>{ upSec++; $('sysMsg').textContent='正在上传 '+f.name+'（'+kb.toFixed(1)+' KB）… 已用 '+upSec+'s / 最长 180s，请稍候'; }, 500);
  postDepth++; pauseMirror();
  try{
    // FW-13 P0: 3-minute timeout for 660KB font / multi-MB .vfdv uploads (was 3.5s)
    const r=await fetchT(url,{method:'POST',body:fd},180000);
    const t=await r.text(); $('sysMsg').textContent=t; toast(t); refreshStatus();
  }
  catch(e){ $('sysMsg').textContent=(e&&e.name==='AbortError')?'上传超时（180s）':'上传失败'; }
  finally{ clearInterval(upHint); postDepth--; if(postDepth<=0){ postDepth=0; resumeMirror(); } }
}

// ---------------- Status refresh ----------------
async function refreshStatus(){
  try{
    S=await getJson('/api/status');
    $('cIp').textContent=(S.ip||'--')+(S.ap?' (AP)':'');
    $('cApp').textContent=APP_NAMES[S.app]||('App '+S.app);
    document.querySelectorAll('#appBtns button').forEach(b=>b.classList.toggle('act',Number(b.dataset.app)===S.app));
    $('cFps').textContent=(mirFpsVal>0?mirFpsVal.toFixed(1)+' fps':fmtNum(S.fps,1)+' fps');
    $('cBri').textContent=(S.brightness===undefined?'--':S.brightness)+'/500';
    $('cHeap').textContent=(S.heap?Math.round(S.heap/1024):'--')+'KB';
    $('cTime').textContent=S.time||'--';
    $('langBtn').textContent='设备语言: '+((S.lang===1)?'中':'EN');
    if($('btnDevTheme')) $('btnDevTheme').textContent='设备: '+((S.uiTheme===1)?'莱茵':'M3E');
    updateSkinBtn();
    $('mPage').textContent=APP_NAMES[S.app]||('App '+S.app);
    $('mBri').textContent=(S.brightness===undefined?'--':S.brightness)+'/500';
    // brightness
    setInput('manualLevel', S.manualLevel||6); $('vManual').textContent=(S.manualLevel||6)+'/10';
    setChecked('autoB', S.autoB);
    setInput('autoMin', S.minB===undefined?S.autoMin: (S.minB)); $('vMinB').textContent=(S.minB===undefined?S.autoMin:S.minB)||0;
    setInput('autoMax', S.maxB===undefined?S.autoMax: (S.maxB)); $('vMaxB').textContent=(S.maxB===undefined?S.autoMax:S.maxB)||0;
    $('vBri').textContent=(S.brightness===undefined?'--':S.brightness)+' / 500（目标 '+(S.manualB||'--')+'）';
    $('vLdr').textContent=(S.ldrMv===undefined?'--':S.ldrMv)+' mV / '+fmtNum(S.ldrLux,1)+' Lux';
    $('vAutoT').textContent=S.autoTarget===undefined?'--':S.autoTarget;
    // sound
    setInput('buzVol', S.buzVol===undefined?5:S.buzVol); $('vBuz').textContent=(S.buzVol===undefined?5:S.buzVol)+(S.buzVol===0?' 静音':'/8');
    setChecked('buzClick', S.buzClick); setChecked('dndMute', S.dndMute);
    // weather
    setInput('wxCity', S.wxCity||''); setInput('wxLat', S.wxLat); setInput('wxLon', S.wxLon); setInput('wxSrc', S.wxSrc||0);
    setInput('qwHost', S.qwHost||''); setInput('qwLocId', S.qwLocId||'');
    $('qwKey').placeholder=S.qwKeyMask?('已保存 '+S.qwKeyMask+'，留空不修改'):'未设置 key';
    setInput('wxDemo', S.wxDemo||0);
    setInput('clockFmt', S.clock24h===false?0:1);
    setInput('uiTheme', S.uiTheme===1?1:0);
    setInput('pageAnim', S.pageAnimMode===undefined?2:S.pageAnimMode);
    setChecked('rhineBoot', S.rhineBootAnim===undefined?true:!!S.rhineBootAnim);
    setChecked('tubeFx', S.tubeFx); setInput('tubeIgn', S.tubeIgn); setInput('tubeSlp', S.tubeSlp); setInput('tubeAge', S.tubeAge);
    $('vWx').textContent=S.wxOk?(fmtNum(S.wxTemp,1)+'℃ / '+S.wxHum+'% / code '+S.wxCode+(S.wxCache?'（缓存）':'')+(S.wxMin!==undefined&&S.hasWxMm?' / '+S.wxMin+'~'+S.wxMax+'℃':'')):'未同步';
    $('vWxErr').textContent=S.wxErr||'--';
    // FW-10: Bilibili native follower config/status (all controls dirty-protected)
    const bl=S.bili||{};
    if($('biliEn') && $('biliEn').dataset.dirty!=='1') $('biliEn').checked=!!bl.enabled;
    setInput('biliUid', bl.uid||'0');
    setInput('biliInt', bl.intervalMin===undefined?10:bl.intervalMin);
    const bslot=$('biliSlot');
    if(bslot && bslot.dataset.dirty!=='1' && !isFocus('biliSlot')) bslot.value=String(bl.slot===undefined?1:bl.slot);
    const bst=bl.fetching?'拉取中…':(bl.ok?'OK':((bl.err||'').trim()||'未同步'));
    $('biliStatus').textContent='当前粉丝 '+(bl.ok?bl.follower:'--')+' / 今日涨粉 '+(bl.ok?((Number(bl.delta)>0?'+':'')+bl.delta):'--')+' / 上次同步 '+(bl.lastSync||'--')+' / 状态 '+bst;
    // FW-11/14: PC companion 3-service remote switch statuses (single dynamic button)
    renderSvc('Ntf', S.svcNtfOn, S.svcNtfRun, S.svcNtfIp);
    renderSvc('Pc', S.svcPcOn, S.svcPcRun, S.svcPcIp);
    renderSvc('Aud', S.svcAudOn, S.svcAudRun, S.svcAudIp);
    const anySvc=S.svcNtfOn||S.svcPcOn||S.svcAudOn;
    if($('svcHint')) $('svcHint').textContent=anySvc?'UDP 4211 已连通 · 点击右侧按钮可一键启动 / 停止电脑端模块':'请先在电脑运行 VFD_Companion_Tray.exe';
    // radar
    const protoNames={0:'未探测',1:'LD2410B/C',2:'LD2410S',3:'ASCII',4:'LD2410D'};
    $('rProto').textContent=(protoNames[S.radarProto]||S.radarProto||'--')+' / '+(S.radarUart?'ONLINE':'OFFLINE')+' @'+(S.radarBaud||0)+'bps';
    const stNames=['无人','运动','静止','运动+静止'];
    $('rState').textContent=(stNames[S.radarState]||'--')+' / '+(S.detectCm||0)+' cm / '+(S.sitSec||0)+'s';
    const rc=S.radarCfg||{};
    setInput('radMaxM', S.radarMaxCm?(S.radarMaxCm/100).toFixed(1):'4');
    $('rCfg').textContent=(rc.busy?'忙':'空闲')+' / OK='+(rc.ok?1:0)+' / 进度 '+(rc.autoPct||0)+'%';
    drawRadar();
    // system
    setInput('wSsid', S.ssid||''); setInput('wNtp', S.ntp||'ntp.aliyun.com');
    setInput('wTz', S.tzSec===undefined?8:(S.tzSec/3600));
    $('vIp').textContent=(S.ip||'--')+' / '+(S.ap?'AP+STA':'STA')+' / RSSI '+(S.rssi===undefined?'--':S.rssi+'dBm');
    $('vTime').textContent=(S.time||'--')+' / RTC '+(S.rtcOk?'OK':'--')+' / NTP '+(S.ntpOk?'OK':'--');
    renderOrder();
    setInput('ahtTempOff', S.ahtTempOff===undefined?0:S.ahtTempOff);
    setInput('ahtRhOff', S.ahtRhOff===undefined?0:S.ahtRhOff);
    setInput('ahtSocK', S.ahtSocK===undefined?0:S.ahtSocK);
    setInput('ahtBriK', S.ahtBriK===undefined?0:S.ahtBriK);
    if($('ahtAutoComp').dataset.dirty!=='1') setChecked('ahtAutoComp', S.ahtAutoComp);
    renderTodos();
    const totalKB=S.sdTotalKB||((S.sdTotal||0)*1024), usedKB=S.sdUsedKB||((S.sdUsed||0)*1024);
    $('fsBar').style.width=(totalKB>0?Math.min(100,usedKB*100/totalKB):0)+'%';
    $('fsText').textContent=(usedKB/1024).toFixed(2)+' MB / '+(totalKB/1024).toFixed(2)+' MB（余 '+((totalKB-usedKB)/1024).toFixed(2)+' MB）';
    $('clipsTxt').textContent=(S.sdFont?('外置字库 '+S.sdFontGlyphs+' 字形'):'内嵌字库')+' · 片单 '+((S.clips||[]).length)+' 个'+(S.clips&&S.clips.length?(' ['+S.clips.join(', ')+']'):'');
    setChecked('otaArmed', S.otaArmed);
  }catch(e){}
}
// FW-17C: restore WebUI skin from localStorage['vfd_web_skin'] (independent from device theme)
try{ const sv=localStorage.getItem(WEB_SKIN_KEY)||''; webSkin=(sv==='rhine')?'rhine':''; }catch(e){ webSkin=''; }
applyWebSkin(webSkin,false);
refreshStatus();
loadCards(true);
// FW-26: adaptive status poll (4000ms when WS :81 live to avoid :80 TCP stalls, 1500ms HTTP fallback)
let statusTimer=0;
function scheduleStatusPoll(){
  if(statusTimer) clearTimeout(statusTimer);
  const gap=wsOpen?4000:1500;
  statusTimer=setTimeout(()=>{
    statusTimer=0;
    if(!document.hidden) refreshStatus();
    scheduleStatusPoll();
  }, gap);
}
scheduleStatusPoll();
document.addEventListener('visibilitychange',()=>{ if(!document.hidden){ refreshStatus(); connectWs(); if(!wsOpen) pullScreen(); scheduleStatusPoll(); } else { stopWs(); } });
connectWs();
pullScreen();   // FW-09: first-frame auto ignition
</script>
</body>
</html>

)rawliteral";
