#pragma once
#include <Arduino.h>

// GP1247AI v1.1 Onboard Emergency WebUI (#WEBUI-01)
// Zero external CDN, zero hardcoded personal UID/paths, mobile & desktop responsive.

static const char AP_SETUP_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>GP1247AI 配网</title>
<style>
:root{--bg:#0b1011;--card:#131b1d;--bd:#233235;--fg:#eaf6f3;--mu:#8ca59f;--ac:#34e5b5;--ac2:#0c3b31}
@media(prefers-color-scheme:light){:root{--bg:#f4f7f6;--card:#fff;--bd:#d3dfdc;--fg:#11201d;--mu:#4b625d;--ac:#0d8a6a;--ac2:#e2f5ef}}
*{box-sizing:border-box}body{margin:0;padding:18px;font:14px/1.45 system-ui,-apple-system,sans-serif;background:var(--bg);color:var(--fg)}
.w{max-width:440px;margin:0 auto}.card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:18px;margin-top:12px}
h1{font-size:18px;margin:0 0 4px}p{margin:0 0 12px;color:var(--mu);font-size:12px}
label{display:block;font-size:12px;color:var(--mu);margin:10px 0 4px}
input,select,button{width:100%;font:inherit;border-radius:10px;border:1px solid var(--bd);padding:10px 12px;background:var(--bg);color:var(--fg)}
button{margin-top:12px;background:var(--ac);color:#041511;border:0;font-weight:700;cursor:pointer}
.row{display:flex;gap:8px}.row button{margin-top:8px;background:var(--ac2);color:var(--fg);border:1px solid var(--bd)}
#msg{margin-top:10px;font-size:12px;color:var(--ac);min-height:18px}
</style></head><body><div class="w">
<div class="card"><h1>GP1247AI VFD 配网</h1><p>连接 2.4GHz Wi-Fi 后设备将自动重启并同步时间天气</p>
<label>Wi-Fi 名称 (SSID)</label><input id="s" placeholder="请输入 2.4GHz Wi-Fi 名称">
<label>Wi-Fi 密码</label><input id="p" type="password" placeholder="开放网络留空">
<button onclick="save()">保存并连接</button>
<div class="row"><button onclick="scan()">扫描附近网络</button><button onclick="location.href='/?full=1'">完整控制台</button></div>
<div id="list" style="margin-top:10px"></div><div id="msg"></div></div></div>
<script>
async function scan(){
  const d=document.getElementById('list');d.textContent='扫描中...';
  try{const r=await fetch('/api/wifiscan');const j=await r.json();d.innerHTML='';
    (j||[]).slice(0,12).forEach(n=>{const b=document.createElement('button');
      b.style.cssText='margin:4px 0;text-align:left;background:var(--bg);color:var(--fg);border:1px solid var(--bd);font-weight:400';
      b.textContent=`${n.ssid}  (${n.rssi} dBm)`;b.onclick=()=>document.getElementById('s').value=n.ssid;d.appendChild(b);});
    if(!j.length)d.textContent='未扫描到可用网络';
  }catch(e){d.textContent='扫描失败'}
}
async function save(){
  const s=document.getElementById('s').value.trim(),p=document.getElementById('p').value;
  if(!s){document.getElementById('msg').textContent='请输入 SSID';return}
  document.getElementById('msg').textContent='正在写入...';
  try{await fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:`ssid=${encodeURIComponent(s)}&pass=${encodeURIComponent(p)}`});
    document.getElementById('msg').textContent='已保存，设备即将重启连网';
  }catch(e){document.getElementById('msg').textContent='保存失败'}
}
</script></body></html>
)rawliteral";

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>GP1247AI v1.2.2</title>
<style>
:root{--bg:#090d0e;--card:#12191b;--alt:#0d1315;--bd:#223033;--fg:#eaf7f3;--mu:#8aa39d;--ac:#38e8b8;--acBg:#11362d;--warn:#f5b041;--bad:#ef6461}
@media(prefers-color-scheme:light){:root{--bg:#f4f7f6;--card:#fff;--alt:#ebf1ef;--bd:#cddad6;--fg:#11211d;--mu:#4f6661;--ac:#0d8a6a;--acBg:#dcf4ed;--warn:#b7730c;--bad:#c0392b}}
*{box-sizing:border-box}
body{margin:0;padding:12px;font:13px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;background:var(--bg);color:var(--fg)}
.wrap{max-width:960px;margin:0 auto;display:grid;gap:12px}
header{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:8px;padding:12px 14px;background:var(--card);border:1px solid var(--bd);border-radius:14px}
.brand{display:flex;align-items:center;gap:10px}.dot{width:9px;height:9px;border-radius:50%;background:var(--mu)}.dot.ok{background:var(--ac)}
h1{font-size:15px;margin:0;letter-spacing:.2px}.sub{font-size:11px;color:var(--mu)}
.pill{font:600 11px/1 ui-monospace,monospace;padding:5px 9px;border-radius:99px;background:var(--alt);border:1px solid var(--bd);color:var(--fg)}
.grid{display:grid;gap:12px;grid-template-columns:1fr}@media(min-width:760px){.grid.two{grid-template-columns:1fr 1fr}}
.card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:14px;display:grid;gap:10px}
.ch{display:flex;align-items:center;justify-content:space-between;gap:8px}.ch h2{font-size:13px;margin:0}
.stage{background:#040a08;border:1px solid #1a3a32;border-radius:10px;padding:8px;display:flex;justify-content:center}
canvas{width:100%;max-width:759px;height:auto;image-rendering:pixelated;border-radius:4px;display:block}
.row{display:flex;flex-wrap:wrap;gap:6px}.g4{display:grid;grid-template-columns:repeat(4,1fr);gap:6px}.g3{display:grid;grid-template-columns:repeat(3,1fr);gap:6px}.g2{display:grid;grid-template-columns:repeat(2,1fr);gap:6px}
@media(max-width:460px){.g4{grid-template-columns:repeat(2,1fr)}}
button{font:inherit;font-size:12px;padding:8px 10px;border-radius:9px;border:1px solid var(--bd);background:var(--alt);color:var(--fg);cursor:pointer;white-space:nowrap}
button:hover{border-color:var(--ac)}button:active{transform:translateY(1px)}
button.on{background:var(--ac);color:#041612;border-color:var(--ac);font-weight:700}
button.pri{background:var(--acBg);border-color:var(--ac);color:var(--ac);font-weight:600}
button.bad{border-color:var(--bad);color:var(--bad)}
label{display:grid;gap:4px;font-size:11px;color:var(--mu)}
input,select{font:inherit;font-size:12px;padding:7px 9px;border-radius:8px;border:1px solid var(--bd);background:var(--alt);color:var(--fg);width:100%}
input[type=range]{padding:0;accent-color:var(--ac)}
.stat{display:grid;grid-template-columns:repeat(auto-fit,minmax(110px,1fr));gap:6px}
.kv{background:var(--alt);border:1px solid var(--bd);border-radius:9px;padding:7px 9px}.kv b{display:block;font:600 13px/1.25 ui-monospace,monospace;color:var(--fg)}.kv span{font-size:10px;color:var(--mu)}
.toast{position:fixed;left:50%;bottom:16px;transform:translateX(-50%);background:#0d2b24;color:#82ffe0;border:1px solid var(--ac);padding:7px 14px;border-radius:99px;font-size:12px;opacity:0;pointer-events:none;transition:.2s;z-index:99}
.toast.show{opacity:1}
</style></head><body>
<div class="wrap">
  <header>
    <div class="brand"><span id="dot" class="dot"></span><div><h1>GP1247AI 应急控制台 v1.2.2</h1><div id="hdrSub" class="sub">等待连接设备...</div></div></div>
    <div class="row"><span id="mStat" class="pill">MIRROR --</span><span id="tStat" class="pill">--:--</span></div>
  </header>

  <section class="card">
    <div class="ch"><h2>实时荧光镜像（253×63）</h2><div class="row">
      <button id="bGray1" onclick="setCfg({grayMode:1})">4-GRAY</button>
      <button id="bGray0" onclick="setCfg({grayMode:0})">1-BIT</button>
      <button onclick="sendCmd('K:ok')">唤醒/确认</button>
    </div></div>
    <div class="stage"><canvas id="cv" width="253" height="63"></canvas></div>
    <div class="g4">
      <button onclick="sendCmd('K:left')">◀ 左拨</button>
      <button class="pri" onclick="sendCmd('K:ok')">● 确认 (OK)</button>
      <button onclick="sendCmd('K:right')">右拨 ▶</button>
      <button onclick="sendCmd('K:double')">双击返回</button>
    </div>
    <div class="g4">
      <button onclick="sendCmd('K:longok')">长按 OK</button>
      <button onclick="sw2('single')">SW2 单击</button>
      <button onclick="sw2('double')">SW2 双击</button>
      <button onclick="sw2('long')">SW2 长按</button>
    </div>
    <div class="row">
      <button onclick="sendCmd('A:0')">时钟</button>
      <button onclick="sendCmd('A:2')">声学</button>
      <button onclick="sendCmd('A:3')">监控</button>
      <button onclick="sendCmd('A:5')">专注</button>
      <button onclick="sendCmd('A:6')">自检</button>
      <button onclick="sendCmd('A:8')">简报</button>
      <button onclick="sendCmd('A:9')">通知</button>
    </div>
  </section>

  <div class="grid two">
    <section class="card">
      <div class="ch"><h2>显示、主题与声效</h2><span id="briLbl" class="pill">PWM --</span></div>
      <div class="g2">
        <button id="th0" onclick="setCfg({uiTheme:0})">简洁现代</button>
        <button id="th1" onclick="setCfg({uiTheme:1})">高对比工业</button>
      </div>
      <div class="g4">
        <button id="lg1" onclick="setCfg({lang:1})">简体中文</button>
        <button id="lg0" onclick="setCfg({lang:0})">English</button>
        <button id="h24" onclick="setCfg({clock24h:1})">24H</button>
        <button id="h12" onclick="setCfg({clock24h:0})">12H</button>
      </div>
      <div class="g2">
        <button id="ab1" onclick="setCfg({autoB:1})">自动调光：开</button>
        <button id="ab0" onclick="setCfg({autoB:0})">手动亮度</button>
      </div>
      <label>手动亮度等级：<span id="mlVal">6</span> / 10
        <input id="ml" type="range" min="1" max="10" value="6" oninput="mlVal.textContent=this.value" onchange="setCfg({autoB:0,manualLevel:this.value})">
      </label>
      <label>蜂鸣器音量：<span id="bvVal">5</span> / 8
        <input id="bv" type="range" min="0" max="8" value="5" oninput="bvVal.textContent=this.value" onchange="setCfg({buzVol:this.value})">
      </label>
      <div class="g3">
        <button id="bClk" onclick="tog('buzClick')">按键音</button>
        <button id="bDnd" onclick="tog('dndMute')">免打扰静音</button>
        <button id="bSwp" onclick="tog('wheelSwap')">拨轮反转</button>
      </div>
      <div class="sub">蜂鸣器触发源（9 项自定义）</div>
      <div class="g3">
        <button id="bm0" onclick="togBm(0)">拨轮按键</button>
        <button id="bm1" onclick="togBm(1)">开机旋律</button>
        <button id="bm2" onclick="togBm(2)">启辉电弧</button>
        <button id="bm3" onclick="togBm(3)">雷暴闪电</button>
        <button id="bm4" onclick="togBm(4)">界面过渡</button>
        <button id="bm5" onclick="togBm(5)">番茄提示</button>
        <button id="bm6" onclick="togBm(6)">待办久坐</button>
        <button id="bm7" onclick="togBm(7)">消息通知</button>
        <button id="bm8" onclick="togBm(8)">音乐小游戏</button>
      </div>
    </section>

    <section class="card">
      <div class="ch"><h2>荧光管动效与摘要布局</h2><span class="pill">NVS v27</span></div>
      <div class="g3">
        <button id="bBoot" onclick="tog('rhineBootAnim')">开机动画</button>
        <button id="bSfx" onclick="tog('bootSfxEn')">启辉电弧音效</button>
        <button id="bAge" onclick="tog('ballastAgingEn')">镇流器老化闪烁</button>
      </div>
      <div class="sub">镇流器老化频率</div>
      <div class="g4">
        <button id="af0" onclick="setCfg({ballastAgingFreq:0})">极低</button>
        <button id="af1" onclick="setCfg({ballastAgingFreq:1})">低</button>
        <button id="af2" onclick="setCfg({ballastAgingFreq:2})">中</button>
        <button id="af3" onclick="setCfg({ballastAgingFreq:3})">高</button>
      </div>
      <div class="sub">亮屏动画风格（息屏→亮屏）</div>
      <div class="g2">
        <button id="wa0" onclick="setCfg({wakeAnimMode:0})">柔光快醒 (320ms)</button>
        <button id="wa1" onclick="setCfg({wakeAnimMode:1})">老式启辉 (680ms)</button>
      </div>
      <div class="g2">
        <button class="pri" onclick="fx('coldstart')">⚡ 试播老式启辉</button>
        <button class="pri" onclick="fx('emp')">📡 注入 EMP 脉冲</button>
      </div>
      <div class="sub">负一屏摘要卡布局</div>
      <div class="g3">
        <button id="sl0" onclick="setCfg({summaryLayout:0})">双卡并排</button>
        <button id="sl1" onclick="setCfg({summaryLayout:1})">上下双栏</button>
        <button id="sl2" onclick="setCfg({summaryLayout:2})">单卡巨幕</button>
      </div>
    </section>
  </div>

  <section class="card">
    <div class="ch"><h2>天气特效一键试播（不写 NVS）</h2><button onclick="wxDemo('off')">恢复真实天气</button></div>
    <div class="row" id="wxBtns"></div>
  </section>

  <div class="grid two">
    <section class="card">
      <div class="ch"><h2>Wi-Fi 与天气接口</h2></div>
      <div class="g2">
        <label>Wi-Fi 名称<input id="wSsid" placeholder="2.4GHz SSID"></label>
        <label>Wi-Fi 密码<input id="wPass" type="password" placeholder="留空不改"></label>
      </div>
      <button onclick="saveWifi()">保存 Wi-Fi 并重连</button>
      <div class="g2">
        <label>城市名<input id="wxCity" placeholder="如 上海 / 北京"></label>
        <label>Location ID<input id="qwLocId" placeholder="可选，如 101020100"></label>
      </div>
      <div class="g2">
        <label>和风 API Host<input id="qwHost" placeholder="xxxx.re.qweatherapi.com"></label>
        <label>和风 API Key<input id="qwKey" type="password" placeholder="留空不改"></label>
      </div>
      <button class="pri" onclick="saveWx()">保存天气设置并刷新</button>
    </section>

    <section class="card">
      <div class="ch"><h2>设备实时状态</h2><button class="bad" onclick="rebootDev()">重启设备</button></div>
      <div class="stat">
        <div class="kv"><b id="stIp">--</b><span>IP / 网络</span></div>
        <div class="kv"><b id="stEnv">--</b><span>室内温湿</span></div>
        <div class="kv"><b id="stWx">--</b><span>室外天气</span></div>
        <div class="kv"><b id="stFps">--</b><span>VFD 帧率 / BAM</span></div>
        <div class="kv"><b id="stRad">--</b><span>雷达状态</span></div>
        <div class="kv"><b id="stHeap">--</b><span>可用堆 / 运行</span></div>
      </div>
      <div class="sub" id="stErr">零外部依赖单页应急界面 · 支持手机热点秒开</div>
    </section>
  </div>
</div>
<div id="toast" class="toast"></div>
<script>
const W=253,H=63,FB=2024,PAL4=[[6,14,12],[20,96,78],[44,184,148],[96,255,214]],PAL1=[[6,14,12],[96,255,214]];
const WX=[['sunny','晴天'],['clear_night','晴夜'],['cloudy','多云'],['overcast','阴天'],['light_rain','小雨'],['storm','雷暴'],['light_snow','小雪'],['heavy_snow','大雪'],['fog','大雾']];
let S={},ws=null,wsTimer=null,lastWsAt=0,lastFb=new Uint8Array(FB*2),hasFull=false,isGray=true,wsOk=false,httpTmr=null,fCnt=0,fT0=performance.now();
const $=id=>document.getElementById(id),cv=$('cv'),ctx=cv.getContext('2d'),img=ctx.createImageData(W,H);
WX.forEach(([k,n])=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>wxDemo(k);$('wxBtns').appendChild(b);});
function toast(m){const t=$('toast');t.textContent=m;t.classList.add('show');clearTimeout(t._h);t._h=setTimeout(()=>t.classList.remove('show'),1800);}
function drawFb(msb,lsb,g2){
  const d=img.data;let p=0;
  for(let y=0;y<H;y++){const b=y>>3,mask=128>>(y&7),row=b*W;
    for(let x=0;x<W;x++){const m=(msb[row+x]&mask)?2:0,l=(g2&&(lsb[row+x]&mask))?1:0,c=g2?PAL4[m|l]:PAL1[m?1:0];
      d[p++]=c[0];d[p++]=c[1];d[p++]=c[2];d[p++]=255;}}
  ctx.putImageData(img,0,0);
  fCnt++;const dt=performance.now()-fT0;
  if(dt>=800){$('mStat').textContent=`${wsOk?'WS':'HTTP'} ${(fCnt*1000/dt).toFixed(1)} fps`;fCnt=0;fT0=performance.now();}
}
function rleDec(src,off,dst,outLen){let i=off,o=0;while(i<src.length&&o<outLen){const c=src[i++];if(c<128){o+=c+1;}else{const n=c-127;for(let k=0;k<n&&o<outLen&&i<src.length;k++)dst[o++]^=src[i++];}}return o;}
function onWsBin(buf){
  const u=new Uint8Array(buf);if(u.length<8||u[0]!==0x56||u[1]!==0x4D)return;
  const fl=u[2],g2=!!(fl&0x10),diff=!!(fl&1);
  if(!diff){
    if(g2&&u.length>=8+FB*2){lastFb.set(u.subarray(8,8+FB*2),0);isGray=true;hasFull=true;}
    else if(u.length>=8+FB){lastFb.set(u.subarray(8,8+FB),0);lastFb.fill(0,FB);isGray=false;hasFull=true;}
    else return;
  }else{
    if(!hasFull)return;
    rleDec(u,8,lastFb,g2?FB*2:FB);
    if(!g2)lastFb.fill(0,FB);
    isGray=g2;
  }
  drawFb(lastFb.subarray(0,FB),lastFb.subarray(FB,FB*2),isGray);
}
async function pullHttp(){
  if(wsOk)return;
  try{const r=await fetch('/api/screen?t='+Date.now(),{cache:'no-store'});const b=new Uint8Array(await r.arrayBuffer());
    if(b.length>=FB*2){lastFb.set(b.subarray(0,FB*2),0);isGray=true;hasFull=true;drawFb(lastFb.subarray(0,FB),lastFb.subarray(FB,FB*2),true);}
    else if(b.length>=FB){lastFb.set(b.subarray(0,FB),0);lastFb.fill(0,FB);isGray=false;hasFull=true;drawFb(lastFb.subarray(0,FB),lastFb.subarray(FB,FB*2),false);}
  }catch(_){}
}
function startWs(){
  if(ws){try{ws.close()}catch(_){}}
  try{ws=new WebSocket(`ws://${location.hostname}:81/`);ws.binaryType='arraybuffer';}catch(_){return}
  ws.onopen=()=>{wsOk=true;lastWsAt=performance.now();clearInterval(httpTmr);httpTmr=null;};
  ws.onmessage=e=>{lastWsAt=performance.now();if(typeof e.data!=='string')onWsBin(e.data);};
  ws.onclose=()=>{wsOk=false;if(!httpTmr)httpTmr=setInterval(pullHttp,500);clearTimeout(wsTimer);wsTimer=setTimeout(startWs,2500);};
  ws.onerror=()=>{try{ws.close()}catch(_){}};
}
setInterval(()=>{if(wsOk&&performance.now()-lastWsAt>5000){try{ws&&ws.close();}catch(_){}wsOk=false;if(!httpTmr)httpTmr=setInterval(pullHttp,500);}},1500);
function sendCmd(c){if(ws&&ws.readyState===1){try{ws.send(c);return;}catch(_){}}post('/api/control',{cmd:c}).catch(()=>toast('指令发送失败'));}
async function post(url,obj){
  const body=Object.entries(obj).map(([k,v])=>`${encodeURIComponent(k)}=${encodeURIComponent(v)}`).join('&');
  const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
  if(!r.ok)throw new Error('HTTP '+r.status);return r.text();
}
async function setCfg(o){try{await post('/api/settings',o);toast('已保存并生效');setTimeout(loadStatus,260);}catch(e){toast('保存失败');}}
function tog(k){const cur=k==='wheelSwap'?(S[k]===1):!!S[k];const o={};o[k]=cur?0:1;setCfg(o);}
function togBm(b){const cur=(S.buzzerMask??511);setCfg({buzzerMask:(cur^(1<<b))});}
async function sw2(ev){try{await post('/api/input/sw2',{event:ev});}catch(_){}}
async function fx(cmd){try{await fetch('/api/fx?cmd='+cmd,{method:'POST'});toast(cmd==='emp'?'已注入 EMP':'已触发启辉');}catch(_){toast('触发失败');}}
async function wxDemo(cmd){try{await fetch('/api/wxdemo?mode='+encodeURIComponent(cmd),{method:'POST'});toast(cmd==='off'?'已恢复真实天气':'已切换试播：'+cmd);}catch(_){toast('天气试播失败');}}
async function saveWifi(){const s=$('wSsid').value.trim();if(!s){toast('请输入 SSID');return;}await post('/api/wifi',{ssid:s,pass:$('wPass').value});toast('Wi-Fi 已保存，设备重启中');}
async function saveWx(){
  const o={wxCity:$('wxCity').value.trim(),qwLocId:$('qwLocId').value.trim(),qwHost:$('qwHost').value.trim(),wxRefresh:1};
  if($('qwKey').value.trim())o.qwKey=$('qwKey').value.trim();
  await post('/api/settings',o);toast('天气设置已保存并刷新');setTimeout(loadStatus,400);
}
async function rebootDev(){if(!confirm('确认重启设备？'))return;await post('/api/control',{cmd:'R'});toast('设备重启中...');}
function mark(id,on){const el=$(id);if(el)el.classList.toggle('on',!!on);}
async function loadStatus(){
  try{const r=await fetch('/api/status',{cache:'no-store'});const j=await r.json();S=j;
    $('dot').classList.add('ok');
    $('hdrSub').textContent=`${j.ssid||'AP'} · ${j.ip||'--'} · RSSI ${j.rssi??'--'} dBm`;
    $('tStat').textContent=j.time||'--:--';
    $('briLbl').textContent=`PWM ${j.brightness??'--'} · ${j.ldrLux??'--'}lx`;
    mark('bGray1',j.grayMode!==0);mark('bGray0',j.grayMode===0);
    mark('th0',j.uiTheme===0);mark('th1',j.uiTheme===1);
    mark('lg1',j.lang===1);mark('lg0',j.lang===0);
    mark('h24',!!j.clock24h);mark('h12',!j.clock24h);
    mark('ab1',!!j.autoB);mark('ab0',!j.autoB);
    if(document.activeElement!==$('ml')){$('ml').value=j.manualLevel||6;$('mlVal').textContent=j.manualLevel||6;}
    if(document.activeElement!==$('bv')){$('bv').value=j.buzVol??5;$('bvVal').textContent=j.buzVol??5;}
    mark('bClk',!!j.buzClick);mark('bDnd',!!j.dndMute);mark('bSwp',j.wheelSwap===1);
    {const bm=(j.buzzerMask??511);for(let i=0;i<9;i++)mark('bm'+i,!!(bm&(1<<i)));}
    mark('bBoot',j.rhineBootAnim!==false);mark('bSfx',j.bootSfxEn!==false);mark('bAge',j.ballastAgingEn!==false);
    for(let i=0;i<4;i++)mark('af'+i,(j.ballastAgingFreq??1)===i);
    mark('wa0',(j.wakeAnimMode??0)===0);mark('wa1',(j.wakeAnimMode??0)===1);
    for(let i=0;i<3;i++)mark('sl'+i,(j.summaryLayout??0)===i);
    if(document.activeElement!==$('wxCity')&&j.wxCity)$('wxCity').value=j.wxCity;
    if(document.activeElement!==$('qwLocId')&&j.qwLocId)$('qwLocId').value=j.qwLocId;
    if(document.activeElement!==$('qwHost')&&j.qwHost)$('qwHost').value=j.qwHost;
    $('stIp').textContent=j.ip||'--';
    $('stEnv').textContent=j.ahtOk?`${Number(j.temp).toFixed(1)}°C / ${j.rh}%`:'离线';
    $('stWx').textContent=j.wxOk?`${j.wxCity||''} ${Number(j.wxTemp).toFixed(1)}°C`:'未同步';
    $('stFps').textContent=`${Number(j.fps||0).toFixed(1)} / ${Number(j.bamHz||0).toFixed(0)}Hz`;
    $('stRad').textContent=j.radarUart?(j.present?'在席':'无人'):'离线';
    $('stHeap').textContent=`${Math.round((j.heap||0)/1024)}KB / ${Math.round((j.uptime||0)/60)}m`;
  }catch(_){$('dot').classList.remove('ok');}
}
startWs();httpTmr=setInterval(pullHttp,700);loadStatus();setInterval(loadStatus,2500);
</script></body></html>
)rawliteral";
