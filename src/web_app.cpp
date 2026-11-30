#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_ota_ops.h>
#include <time.h>
#include "web_app.h"
#include "config.h"
#include "settings.h"
#include "net_mgr.h"
#include "display.h"
#include "ota_mgr.h"
#include "alarm_mgr.h"

namespace web_app {

static WebServer server(80);
static uint32_t restartAtMs = 0;  // 非 0 = 到点重启（响应送达后再执行）

// ============================================================
// 页面（无外部资源，纯内联 HTML/CSS/JS，离线可用）
// ============================================================

// ---- 设置页（STA 模式首页）----
static const char PAGE_SETTINGS[] = R"HTML(
<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>红灯钟 · 设置</title>
<style>
body{font-family:system-ui,sans-serif;max-width:560px;margin:0 auto;padding:14px;background:#151515;color:#eee}
h1{font-size:1.25em}
fieldset{border:1px solid #444;border-radius:10px;margin:12px 0;padding:10px 14px}
legend{color:#f66;font-weight:600;padding:0 6px}
label{display:block;margin:8px 0 2px;font-size:.88em;color:#aaa}
input,select{width:100%;box-sizing:border-box;padding:8px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}
.row{display:flex;gap:10px}.row>div{flex:1}
button{padding:9px 14px;border:0;border-radius:6px;background:#c0392b;color:#fff;font-size:.95em;margin:4px 6px 4px 0;transition:transform .08s,filter .12s,box-shadow .12s;-webkit-tap-highlight-color:transparent}
button:hover{filter:brightness(1.12)}
button:active,button.pressed{transform:translateY(1px) scale(.98);filter:brightness(1.4);box-shadow:inset 0 3px 8px rgba(0,0,0,.5)}
button:disabled{opacity:.55;filter:none}
button.gray{background:#555}
.chk label{display:inline-block;margin:10px 14px 0 0;color:#eee;font-size:.95em}
.chk input{width:auto}
#st{font-size:.85em;color:#999;white-space:pre-wrap;line-height:1.6}
#toast{position:fixed;bottom:18px;left:50%;transform:translateX(-50%);background:#333;padding:10px 18px;border-radius:8px;display:none;max-width:90%}
</style>
</head>
<body>
<h1>🔴 红灯钟 <small>v__VER__</small></h1>
<fieldset><legend>状态</legend><div id="st">加载中…</div></fieldset>
<fieldset><legend>显示</legend>
  <label>亮度 (0-7)</label><input id="bri" type="number" min="0" max="7">
  <div class="chk">
    <label><input id="blink" type="checkbox"> 冒号 1Hz 闪烁</label>
    <label><input id="f24" type="checkbox"> 24 小时制</label>
    <label><input id="blank" type="checkbox"> 熄灭小时前导零 (9:41)</label>
  </div>
  <div class="chk">
    <label><input id="dtShow" type="checkbox"> 交替显示日期 (月日)</label>
  </div>
  <label>交替间隔 (秒)</label><input id="dtIv" type="number" min="1" max="600">
</fieldset>
<fieldset><legend>夜间降亮度</legend>
  <div class="chk"><label><input id="dimEn" type="checkbox"> 启用</label></div>
  <div class="row">
    <div><label>开始</label><input id="dimS" type="time"></div>
    <div><label>结束</label><input id="dimE" type="time"></div>
    <div><label>降后亮度</label><input id="dimLv" type="number" min="0" max="7"></div>
  </div>
</fieldset>
<fieldset><legend>时区 / NTP</legend>
  <label>时区</label>
  <select id="tzSel">
    <option value="CST-8">中国 UTC+8</option>
    <option value="JST-9">日本 UTC+9</option>
    <option value="SGT-8">新加坡 UTC+8</option>
    <option value="IST-5:30">印度 UTC+5:30</option>
    <option value="GST-4">海湾 UTC+4</option>
    <option value="MSK-3">莫斯科 UTC+3</option>
    <option value="CET-1CEST,M3.5.0,M10.5.0/3">中欧</option>
    <option value="GMT0">英国 UTC+0</option>
    <option value="EST5EDT,M3.2.0,M11.1.0">美国东部</option>
    <option value="PST8PDT,M3.2.0,M11.1.0">美国西部</option>
    <option value="UTC0">UTC</option>
    <option value="__custom">自定义…</option>
  </select>
  <input id="tz" style="display:none" placeholder="POSIX TZ，如 CST-8">
  <div class="row">
    <div><label>NTP 主服务器</label><input id="ntp1"></div>
    <div><label>NTP 备服务器</label><input id="ntp2"></div>
  </div>
</fieldset>
<button onclick="save()">保存设置</button>
<button class="gray" onclick="api('resync')">立即同步 NTP</button>
<hr style="border-color:#333">
<button class="gray" onclick="api('reprovision')">重进配网模式</button>
<button class="gray" onclick="api('reboot')">重启设备</button>
<button onclick="wipe()">恢复出厂</button>
<a href="/probe"><button class="gray">段码探测 →</button></a>
<a href="/alarm"><button class="gray">闹铃设置 →</button></a>
<a href="/ota"><button class="gray">固件升级 →</button></a>
<div id="toast"></div>
<script>
const $=id=>document.getElementById(id);
// 按下反馈：移动端浏览器的 :active 状态太短，按下去几乎看不出来，
// 这里用 pointerdown 强制给按钮加 .pressed，配合 CSS 做出明显的按下效果。
const unpress=()=>document.querySelectorAll('button.pressed').forEach(b=>b.classList.remove('pressed'));
document.addEventListener('pointerdown',e=>{const b=e.target.closest&&e.target.closest('button');if(b)b.classList.add('pressed');},true);
document.addEventListener('pointerup',unpress,true);document.addEventListener('pointercancel',unpress,true);
function toast(m){const t=$('toast');t.textContent=m;t.style.display='block';setTimeout(()=>t.style.display='none',3000);}
// 用户改动过表单后，5 秒轮询就不再覆盖输入框 ——
// 否则刚输入的值（比如亮度）会被服务器上的旧值刷回去，看着像"改完就弹回去"。
let dirty=false;
document.querySelectorAll('input,select').forEach(el=>{
  el.addEventListener('input',()=>{dirty=true;});
  el.addEventListener('change',()=>{dirty=true;});
});
function fill(s){
  $('bri').value=s.bri; $('blink').checked=s.blink; $('f24').checked=s.f24; $('blank').checked=s.blank;
  $('dtShow').checked=s.dtShow; $('dtIv').value=s.dtIv;
  $('dimEn').checked=s.dimEn; $('dimS').value=s.dimS; $('dimE').value=s.dimE; $('dimLv').value=s.dimLv;
  const matched=[...$('tzSel').options].some(o=>o.value===s.tz);
  $('tzSel').value=matched?s.tz:'__custom';
  $('tz').style.display=matched?'none':'block';
  $('tz').value=s.tz; $('ntp1').value=s.ntp1; $('ntp2').value=s.ntp2;
}
async function load(){
  const s=await (await fetch('/api/status')).json();
  $('st').textContent =
    `模式: ${s.mode==='portal'?'配网热点 '+s.ap:'WiFi客户端'}   IP: ${s.ip}\n`+
    `SSID: ${s.ssid||'—'}   信号: ${s.rssi}dBm   时间: ${s.now}\n`+
    `NTP: ${s.sync?'已同步':'未同步'}   上次校准: ${s.lastSync||'—'}\n`+
    `固件槽: ${s.slot||'?'}   运行: ${s.up}s   空闲内存: ${s.heap}B\n`+
    `闹铃: ${s.ring?'🔔 响铃中（剩 '+s.ringSec+'s）':(s.alarmN?s.alarmN+' 组已设置':'未设置')}\n`+
    `显示: ${s.dtShow?(s.datePh?'📅 日期 (月日)':'🕐 时间')+'  间隔 '+s.dtIv+'s':'只显示时间'}   屏幕: [${s.disp}]`;
  if(!dirty) fill(s);   // 用户正在编辑时不动表单
}
$('tzSel').onchange=()=>{const c=$('tzSel').value==='__custom';
  $('tz').style.display=c?'block':'none';
  if(!c)$('tz').value=$('tzSel').value;};
async function save(){
  const p=new URLSearchParams({
    bri:$('bri').value, blink:$('blink').checked?'1':'0', f24:$('f24').checked?'1':'0',
    blank:$('blank').checked?'1':'0', dimEn:$('dimEn').checked?'1':'0',
    dtShow:$('dtShow').checked?'1':'0', dtIv:$('dtIv').value,
    dimS:$('dimS').value, dimE:$('dimE').value, dimLv:$('dimLv').value,
    tz:$('tz').value||'CST-8', ntp1:$('ntp1').value, ntp2:$('ntp2').value});
  const r=await (await fetch('/api/save',{method:'POST',body:p})).json();
  toast(r.ok?'已保存':'保存失败');
  if(r.ok) dirty=false;   // 保存成功后恢复轮询同步（load 会用服务器上的值回填）
  load();
}
async function api(ep){
  const r=await (await fetch('/api/'+ep,{method:'POST',body:''})).json();
  toast(r.msg||((r.ok?'':'失败 ')+ep));
}
async function wipe(){
  if(!confirm('清除全部配置（含 WiFi）并重启？'))return;
  await fetch('/api/factory',{method:'POST',body:''});
  toast('已恢复出厂，重启中…');
}
load(); setInterval(load,5000);
</script>
</body></html>
)HTML";

// ---- 配网门户页（AP 模式首页，captive portal）----
static const char PAGE_PORTAL[] = R"HTML(
<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>红灯钟 · 配网</title>
<style>
body{font-family:system-ui,sans-serif;max-width:480px;margin:0 auto;padding:16px;background:#151515;color:#eee}
h1{font-size:1.3em}
fieldset{border:1px solid #444;border-radius:10px;margin:14px 0;padding:12px 14px}
legend{color:#f66;font-weight:600;padding:0 6px}
label{display:block;margin:10px 0 4px;font-size:.88em;color:#aaa}
input,select{width:100%;box-sizing:border-box;padding:9px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}
button{padding:10px 16px;border:0;border-radius:6px;background:#c0392b;color:#fff;font-size:1em;margin:4px 6px 4px 0;transition:transform .08s,filter .12s,box-shadow .12s;-webkit-tap-highlight-color:transparent}
button:hover{filter:brightness(1.12)}
button:active,button.pressed{transform:translateY(1px) scale(.98);filter:brightness(1.4);box-shadow:inset 0 3px 8px rgba(0,0,0,.5)}
button:disabled{opacity:.55;filter:none}
button.gray{background:#555}
p{color:#999;font-size:.85em}
</style>
</head>
<body>
<h1>🔴 红灯钟 · 配网</h1>
<p>设备尚未联网。选择 WiFi 并输入密码，保存后设备会自动重启并连接。</p>
<fieldset><legend>选择 WiFi</legend>
  <label>扫描到的网络</label><select id="net"><option>扫描中…</option></select>
  <button class="gray" onclick="scan()">重新扫描</button>
  <label>或手动输入 SSID</label><input id="ssid">
  <label>密码</label><input id="pass" type="password">
  <button onclick="go()">连接并保存</button>
</fieldset>
<script>
const $=id=>document.getElementById(id);
// 按下反馈：移动端浏览器的 :active 状态太短，按下去几乎看不出来，
// 这里用 pointerdown 强制给按钮加 .pressed，配合 CSS 做出明显的按下效果。
const unpress=()=>document.querySelectorAll('button.pressed').forEach(b=>b.classList.remove('pressed'));
document.addEventListener('pointerdown',e=>{const b=e.target.closest&&e.target.closest('button');if(b)b.classList.add('pressed');},true);
document.addEventListener('pointerup',unpress,true);document.addEventListener('pointercancel',unpress,true);
async function scan(){
  $('net').innerHTML='<option>扫描中…</option>';
  try{
    const l=await (await fetch('/api/scan')).json();
    $('net').innerHTML='<option value="">— 选择网络 —</option>'+
      l.map(n=>`<option value="${n.s}">${n.s} (${n.r}dBm)</option>`).join('');
  }catch(e){$('net').innerHTML='<option value="">扫描失败，可手动输入</option>';}
}
$('net').onchange=()=>{if($('net').value)$('ssid').value=$('net').value;};
async function go(){
  if(!$('ssid').value){alert('请输入 SSID');return;}
  const p=new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value});
  await fetch('/api/savewifi',{method:'POST',body:p});
  document.body.innerHTML='<h1>✅ 已保存，设备正在重启并连接 '+$('ssid').value+' …</h1>'+
    '<p>稍后请连接同一网络，访问 <b>http://redclock.local</b>（或路由器分配的 IP）。</p>';
}
scan();
</script>
</body></html>
)HTML";

// ---- 段码映射探测页 ----
static const char PAGE_PROBE[] = R"HTML(
<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>红灯钟 · 段码探测</title>
<style>
body{font-family:system-ui,sans-serif;max-width:560px;margin:0 auto;padding:14px;background:#151515;color:#eee}
h1{font-size:1.25em}
p.hint{color:#999;font-size:.85em;line-height:1.7}
fieldset{border:1px solid #444;border-radius:10px;margin:12px 0;padding:10px 14px}
legend{color:#f66;font-weight:600;padding:0 6px}
input{box-sizing:border-box;padding:8px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}
button{padding:9px 14px;border:0;border-radius:6px;background:#c0392b;color:#fff;font-size:.95em;margin:4px 6px 4px 0;transition:transform .08s,filter .12s,box-shadow .12s;-webkit-tap-highlight-color:transparent}
button:hover{filter:brightness(1.12)}
button:active,button.pressed{transform:translateY(1px) scale(.98);filter:brightness(1.4);box-shadow:inset 0 3px 8px rgba(0,0,0,.5)}
button:disabled{opacity:.55;filter:none}
button.gray{background:#555}
</style>
</head>
<body>
<h1>🔧 段码映射探测</h1>
<p class="hint">
显存 = 16 字节(addr 0-15) × 8 位(bit 0-7)。当前驱动假设：addr 对应芯片 SEG1-16，bit 对应 GRID1-8（假设错了也只需照实测结果填表，不用改驱动）。<br>
流程：① 用下方工具逐个点亮单元，记录"哪个灯亮" → ② 填 include/segmap.h → ③ 用"测试图案"验证。<br>
注意：点亮的是<b>原始显存单元</b>，不经过映射表；测试图案才经过映射表。
</p>
<fieldset><legend>单点亮 / 灭</legend>
  addr <input id="a" type="number" min="0" max="15" value="0" style="width:70px">
  bit <input id="b" type="number" min="0" max="7" value="0" style="width:70px">
  <button onclick="cell(1)">点亮</button>
  <button class="gray" onclick="cell(0)">熄灭</button>
  <button class="gray" onclick="clr()">全灭</button>
</fieldset>
<fieldset><legend>自动扫描 <span id="sc"></span></legend>
  <button id="sb" onclick="scanStart()">开始扫描 (addr0-15 × bit0-7)</button>
  <button class="gray" onclick="scanStop()">停止</button>
  <p class="hint">每个单元停留 <input id="ms" type="number" value="1200" style="width:90px"> ms。看到灯亮时，把"当前 addr/bit ↔ 亮的那段"记下来。</p>
</fieldset>
<fieldset><legend>测试图案（依赖 segmap.h 当前内容）</legend>
  <button onclick="pat('1234')">12:34</button>
  <button onclick="pat('8888')">88:88</button>
  <button onclick="pat('dash')">----</button>
  <button class="gray" onclick="pat('off')">全灭</button>
  <button class="gray" onclick="pat('clock')">退出探测/恢复时钟</button>
</fieldset>
<fieldset><legend>亮度</legend>
  <input id="bri" type="range" min="0" max="7" style="width:60%" oninput="briSet(this.value)">
  <button class="gray" onclick="briSet(8)">显示关</button>
  <button class="gray" onclick="briRestore()">恢复设置亮度</button>
</fieldset>
<script>
const $=id=>document.getElementById(id);
// 按下反馈：移动端浏览器的 :active 状态太短，按下去几乎看不出来，
// 这里用 pointerdown 强制给按钮加 .pressed，配合 CSS 做出明显的按下效果。
const unpress=()=>document.querySelectorAll('button.pressed').forEach(b=>b.classList.remove('pressed'));
document.addEventListener('pointerdown',e=>{const b=e.target.closest&&e.target.closest('button');if(b)b.classList.add('pressed');},true);
document.addEventListener('pointerup',unpress,true);document.addEventListener('pointercancel',unpress,true);
async function post(ep,p){await fetch('/api/'+ep,{method:'POST',body:new URLSearchParams(p)});}
function cell(on){post('cell',{a:$('a').value,b:$('b').value,on:on?1:0});}
function clr(){post('cell',{a:0,b:0,clear:1});}
let timer=null,idx=0;
function scanStart(){
  if(timer)return; idx=0; $('sb').textContent='扫描中…';
  const ms=Math.max(300,+$('ms').value||1200);
  timer=setInterval(async()=>{
    if(idx>=128){scanStop();return;}
    const a=idx>>3,b=idx&7;
    $('sc').textContent=`— 当前 addr${a} bit${b}`;
    if(idx>0){const p=idx-1;await post('cell',{a:p>>3,b:p&7,on:0});}
    await post('cell',{a:a,b:b,on:1});
    idx++;
  },ms);
}
function scanStop(){
  clearInterval(timer); timer=null;
  $('sb').textContent='开始扫描 (addr0-15 × bit0-7)'; $('sc').textContent='';
  clr();
}
function pat(p){post('pat',{p:p});}
function briSet(v){post('bri',{v:v});}
function briRestore(){post('bri',{restore:1});}
</script>
</body></html>
)HTML";

// ---- 固件升级页（Web OTA）----
static const char PAGE_OTA[] = R"HTML(
<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>红灯钟 · 固件升级</title>
<style>
body{font-family:system-ui,sans-serif;max-width:560px;margin:0 auto;padding:14px;background:#151515;color:#eee}
h1{font-size:1.25em}
p.hint{font-size:.85em;color:#999;line-height:1.7}
fieldset{border:1px solid #444;border-radius:10px;margin:12px 0;padding:10px 14px}
legend{color:#f66;font-weight:600;padding:0 6px}
input[type=file]{width:100%;box-sizing:border-box;background:#222;color:#eee;padding:8px;border:1px solid #444;border-radius:6px}
button{padding:9px 14px;border:0;border-radius:6px;background:#c0392b;color:#fff;font-size:.95em;margin:4px 6px 4px 0;transition:transform .08s,filter .12s,box-shadow .12s;-webkit-tap-highlight-color:transparent}
button:hover{filter:brightness(1.12)}
button:active,button.pressed{transform:translateY(1px) scale(.98);filter:brightness(1.4);box-shadow:inset 0 3px 8px rgba(0,0,0,.5)}
button:disabled{opacity:.55;filter:none}
button.gray{background:#555}
#bar{height:16px;background:#222;border:1px solid #444;border-radius:8px;overflow:hidden;margin-top:12px}
#fill{height:100%;width:0;background:#c0392b;transition:width .2s}
#msg{font-size:.9em;color:#999;margin-top:10px;white-space:pre-wrap}
#msg.err{color:#e74c3c}
#msg.ok{color:#2ecc71}
</style>
</head>
<body>
<h1>🔄 固件升级</h1>
<p class="hint">
上传编译产物 <b>firmware.bin</b>（<code>.pio/build/red-led-clock/firmware.bin</code>）。<br>
固件会写进另一个 app 分区，写完校验通过后设备自动重启到新固件。<br>
当前固件所在的分区始终保留，升级失败也不会变砖，可以放心试。
</p>
<fieldset><legend>选择固件</legend>
  <input type="file" id="f" accept=".bin">
  <button onclick="go()">开始升级</button>
  <button class="gray" onclick="location.href='/'">返回设置</button>
</fieldset>
<div id="bar"><div id="fill"></div></div>
<div id="msg"></div>
<fieldset><legend>回退</legend>
  <p class="hint">回到出厂固件（app0 槽里用 USB 烧录的那份）。设备会清空启动分区记录并重启。</p>
  <button class="gray" onclick="rb()">回退到出厂固件</button>
</fieldset>
<script>
const $=id=>document.getElementById(id);
// 按下反馈：移动端浏览器的 :active 状态太短，按下去几乎看不出来，
// 这里用 pointerdown 强制给按钮加 .pressed，配合 CSS 做出明显的按下效果。
const unpress=()=>document.querySelectorAll('button.pressed').forEach(b=>b.classList.remove('pressed'));
document.addEventListener('pointerdown',e=>{const b=e.target.closest&&e.target.closest('button');if(b)b.classList.add('pressed');},true);
document.addEventListener('pointerup',unpress,true);document.addEventListener('pointercancel',unpress,true);
function msg(t,c){const m=$('msg');m.textContent=t;m.className=c||'';}
async function rb(){
  if(!confirm('确定回退到出厂固件？设备会重启。'))return;
  const r=await (await fetch('/api/rollback',{method:'POST',body:''})).json();
  msg(r.ok?'正在重启回到出厂固件…':'回退失败: '+(r.msg||''),r.ok?'ok':'err');
}
async function go(){
  const f=$('f').files[0];
  if(!f){msg('请先选择 firmware.bin');return;}
  msg('准备中…');
  $('fill').style.width='0%';
  const fd=new FormData();
  fd.append('firmware',f,f.name);
  const xhr=new XMLHttpRequest();
  xhr.open('POST','/api/ota');
  xhr.upload.onprogress=e=>{
    if(!e.lengthComputable)return;
    const p=Math.round(e.loaded/e.total*100);
    $('fill').style.width=p+'%';
    msg('上传中 '+p+'%  ('+Math.round(e.loaded/1024)+' KB)');
  };
  xhr.onload=()=>{
    let r={};try{r=JSON.parse(xhr.responseText);}catch(e){}
    if(r.ok){
      $('fill').style.width='100%';
      msg('升级成功，设备正在重启…','ok');
    }else{
      msg('升级失败: '+(r.msg||xhr.status),'err');
    }
  };
  xhr.onerror=()=>msg('上传出错，请检查网络','err');
  xhr.send(fd);
}
</script>
</body>
</html>
)HTML";

// ---- 闹铃设置页 ----
static const char PAGE_ALARM[] = R"HTML(
<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>红灯钟 · 闹铃</title>
<style>
body{font-family:system-ui,sans-serif;max-width:560px;margin:0 auto;padding:14px;background:#151515;color:#eee}
h1{font-size:1.25em}
p.hint{font-size:.85em;color:#999;line-height:1.7}
.arow{border:1px solid #444;border-radius:10px;padding:8px 10px;margin:10px 0}
.arow .r1{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.arow .r1 label.en{font-size:.9em;color:#eee;margin:0}
.days{margin-top:8px;font-size:.85em;color:#aaa}
.days label{display:inline-block;margin:0 8px 0 0;color:#eee}
.days input{width:auto;vertical-align:-2px;margin-right:2px}
input[type=time],input[type=number]{box-sizing:border-box;padding:7px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}
button{padding:9px 14px;border:0;border-radius:6px;background:#c0392b;color:#fff;font-size:.95em;margin:4px 6px 4px 0;transition:transform .08s,filter .12s,box-shadow .12s;-webkit-tap-highlight-color:transparent}
button:hover{filter:brightness(1.12)}
button:active,button.pressed{transform:translateY(1px) scale(.98);filter:brightness(1.4);box-shadow:inset 0 3px 8px rgba(0,0,0,.5)}
button:disabled{opacity:.55;filter:none}
button.gray{background:#555}
#toast{position:fixed;bottom:18px;left:50%;transform:translateX(-50%);background:#333;padding:10px 18px;border-radius:8px;display:none;max-width:90%}
#ring{color:#e74c3c;font-size:.9em;margin-top:8px}
</style>
</head>
<body>
<h1>⏰ 闹铃设置</h1>
<p class="hint">
到点后 <b>GPIO3</b> 驱动蜂鸣器响铃，默认持续 <b>60 秒</b>（每组可单独改，1-600 秒）。<br>
"重复"里的星期<b>一个都不勾 = 只在当天响一次</b>，响完自动关闭。响铃时屏幕会整屏闪烁。<br>
最多 __MAX__ 组。
</p>
<div id="ring"></div>
<div id="list"></div>
<button onclick="addRow()">+ 添加一组</button>
<button onclick="save()">保存闹铃</button>
<fieldset style="border:1px solid #444;border-radius:10px;margin:12px 0;padding:10px 14px">
  <legend style="color:#f66;font-weight:600;padding:0 6px">调试 / 快捷操作</legend>
  <button class="gray" onclick="test()">试听蜂鸣器（2 秒）</button>
  <button class="gray" onclick="stop()">停止响铃</button>
</fieldset>
<button class="gray" onclick="location.href='/'">返回设置</button>
<div id="toast"></div>
<script>
const $=id=>document.getElementById(id);
const DAYS=['日','一','二','三','四','五','六'];
// 按下反馈：移动端浏览器的 :active 状态太短，按下去几乎看不出来，
// 这里用 pointerdown 强制给按钮加 .pressed，配合 CSS 做出明显的按下效果。
const unpress=()=>document.querySelectorAll('button.pressed').forEach(b=>b.classList.remove('pressed'));
document.addEventListener('pointerdown',e=>{const b=e.target.closest&&e.target.closest('button');if(b)b.classList.add('pressed');},true);
document.addEventListener('pointerup',unpress,true);document.addEventListener('pointercancel',unpress,true);
function toast(m){const t=$('toast');t.textContent=m;t.style.display='block';setTimeout(()=>t.style.display='none',3000);}
const pad=n=>(n<10?'0':'')+n;
// a = 服务器返回的一组闹铃：{e:启用, h:时, m:分, d:秒, w:星期掩码}
// 注意：字段名必须和 /api/alarms 的返回一致，写错的话页面永远显示默认值，
// 再一保存就把原来设的闹铃覆盖掉了。
function addRow(a){
  const v={
    enabled:a&&a.e!==undefined?a.e:0,
    hour:   a&&a.h!==undefined?a.h:7,
    minute: a&&a.m!==undefined?a.m:0,
    duration:a&&a.d!==undefined?a.d:60,
    days:   a&&a.w!==undefined?a.w:127
  };
  const d=document.createElement('div'); d.className='arow';
  d.innerHTML=
    '<div class="r1">'+
      '<label class="en"><input type="checkbox" class="a_en" '+(v.enabled?'checked':'')+'> 启用</label>'+
      '<input type="time" class="a_tm" value="'+pad(v.hour)+':'+pad(v.minute)+'">'+
      '<input type="number" class="a_dur" min="1" max="600" step="5" value="'+v.duration+'" style="width:82px"> 秒'+
      '<button class="gray del">删除</button>'+
    '</div>'+
    '<div class="days">重复：'+DAYS.map((x,i)=>
      '<label><input type="checkbox" class="a_d" data-b="'+i+'" '+((v.days>>i&1)?'checked':'')+'>'+x+'</label>').join('')+
    '</div>';
  d.querySelector('.del').onclick=()=>d.remove();
  $('list').appendChild(d);
}
async function load(){
  const a=await (await fetch('/api/alarms')).json();
  $('list').innerHTML='';
  if(!a.length) addRow();
  a.forEach(x=>addRow(x));
}
async function save(){
  const rows=[...document.querySelectorAll('.arow')];
  const parts=rows.map(r=>{
    const en=r.querySelector('.a_en').checked?1:0;
    const tm=r.querySelector('.a_tm').value||'07:00';
    const p=tm.split(':');
    const dur=Math.min(600,Math.max(1,parseInt(r.querySelector('.a_dur').value)||60));
    let days=0;
    r.querySelectorAll('.a_d').forEach(c=>{if(c.checked)days|=1<<+c.dataset.b;});
    return [en,+p[0]||0,+p[1]||0,dur,days].join(',');
  }).join(';');
  const r=await (await fetch('/api/alarms',{method:'POST',body:new URLSearchParams({alarms:parts})})).json();
  toast(r.ok?'已保存':'保存失败: '+(r.msg||''));
  if(r.ok) load();   // 回读服务器状态（比如一次性闹铃响完被自动关掉了）
}
async function test(){
  const r=await (await fetch('/api/alarmtest',{method:'POST',body:''})).json();
  toast(r.ok?'蜂鸣器试听中':'失败');
}
async function stop(){
  const r=await (await fetch('/api/alarmstop',{method:'POST',body:''})).json();
  toast(r.ok?'已停止响铃':'失败');
}
async function poll(){
  try{
    const s=await (await fetch('/api/status')).json();
    $('ring').textContent=s.ring?('🔔 正在响铃，剩余 '+s.ringSec+' 秒'):'';
  }catch(e){}
}
load(); poll(); setInterval(poll,2000);
</script>
</body></html>
)HTML";

// ============================================================
// 工具
// ============================================================

static void jsonEsc(const char *in, char *out, size_t n) {
  size_t j = 0;
  for (size_t i = 0; in[i] && j < n - 1; i++) {
    char c = in[i];
    if (c == '"' || c == '\\') { out[j++] = '\\'; }
    if (j < n - 1) out[j++] = c;
  }
  out[j] = 0;
}

static void ok() { server.send(200, "application/json", "{\"ok\":true}"); }

// ============================================================
// 处理器
// ============================================================

static void hRoot() {
  if (net_mgr::inPortal()) {
    server.send(200, "text/html", PAGE_PORTAL);
  } else {
    String page = PAGE_SETTINGS;
    page.replace("__VER__", FIRMWARE_VER);
    server.send(200, "text/html", page);
  }
}

static void hSave() {
  ClockSettings n = settings_snapshot();
  n.brightness = (uint8_t)constrain(server.arg("bri").toInt(), 0, 7);
  n.blink      = server.arg("blink") == "1";
  n.fmt24      = server.arg("f24") == "1";
  n.blankLead  = server.arg("blank") == "1";
  n.dateShow   = server.arg("dtShow") == "1";
  n.dateInterval = (uint16_t)constrain(server.arg("dtIv").toInt(), 1, DATE_MAX_INTERVAL);
  n.dimEnable  = server.arg("dimEn") == "1";
  strlcpy(n.dimStart, server.arg("dimS").c_str(), sizeof(n.dimStart));
  strlcpy(n.dimEnd,   server.arg("dimE").c_str(),   sizeof(n.dimEnd));
  n.dimLevel = (uint8_t)constrain(server.arg("dimLv").toInt(), 0, 7);
  strlcpy(n.tz,   server.arg("tz").c_str(),   sizeof(n.tz));
  strlcpy(n.ntp1, server.arg("ntp1").c_str(), sizeof(n.ntp1));
  strlcpy(n.ntp2, server.arg("ntp2").c_str(), sizeof(n.ntp2));
  if (!n.tz[0])   strlcpy(n.tz,   "CST-8",          sizeof(n.tz));
  if (!n.ntp1[0]) strlcpy(n.ntp1, "ntp.aliyun.com", sizeof(n.ntp1));
  if (!n.ntp2[0]) strlcpy(n.ntp2, "pool.ntp.org",   sizeof(n.ntp2));
  settings_commit(n);
  net_mgr::applySettings();
  ok();
}

static void hSaveWifi() {
  String s = server.arg("ssid");
  if (!s.length()) {
    server.send(400, "application/json", "{\"ok\":false,\"msg\":\"需要 ssid\"}");
    return;
  }
  ClockSettings n = settings_snapshot();
  strlcpy(n.ssid, s.c_str(), sizeof(n.ssid));
  strlcpy(n.pass, server.arg("pass").c_str(), sizeof(n.pass));
  settings_commit(n);
  restartAtMs = millis() + 2000;  // 先让响应送达，再重启进 STA
  server.send(200, "text/html",
              "<meta charset='utf-8'><body style='background:#151515;color:#eee;"
              "font-family:system-ui'>已保存 WiFi，设备正在重启并尝试连接…</body>");
}

static void hScan() {
  int n = WiFi.scanNetworks();
  String out = "[";
  char esc[66];
  for (int i = 0; i < n; i++) {
    if (i) out += ",";
    jsonEsc(WiFi.SSID(i).c_str(), esc, sizeof(esc));
    out += "{\"s\":\"";
    out += esc;
    out += "\",\"r\":";
    out += String(WiFi.RSSI(i));
    out += "}";
  }
  out += "]";
  WiFi.scanDelete();
  server.send(200, "application/json", out);
}

static void hCell() {
  UiCmd c;
  memset(&c, 0, sizeof(c));
  if (server.arg("clear").toInt()) {
    c.type = UiCmdType::ClearRaw;
  } else {
    c.type = UiCmdType::RawCell;
    c.addr = (uint8_t)(server.arg("a").toInt() & 0x0F);
    c.mask = (uint8_t)(1u << (server.arg("b").toInt() & 0x07));
    c.on   = server.arg("on").toInt() != 0;
  }
  display_push(c);
  ok();
}

static void hPat() {
  String p = server.arg("p");
  UiCmd c;
  memset(&c, 0, sizeof(c));
  if (p == "clock") {
    c.type = UiCmdType::ExitProbe;
  } else {
    c.type = UiCmdType::Pattern;
    for (int i = 0; i < 4; i++) c.d[i] = -1;
    if (p == "1234")      { c.d[0]=1; c.d[1]=2; c.d[2]=3; c.d[3]=4; c.colon = true; }
    else if (p == "8888") { c.d[0]=8; c.d[1]=8; c.d[2]=8; c.d[3]=8; c.colon = true; }
    else if (p == "dash") { for (int i = 0; i < 4; i++) c.d[i] = -2; }
    else if (p == "off")  { }
    else {
      server.send(400, "application/json", "{\"ok\":false,\"msg\":\"bad pattern\"}");
      return;
    }
  }
  display_push(c);
  ok();
}

static void hBri() {
  UiCmd c;
  memset(&c, 0, sizeof(c));
  c.type = UiCmdType::ProbeBri;
  if (server.arg("restore").toInt()) c.bri = 255;
  else c.bri = (uint8_t)(server.arg("v").toInt() & 0x0F);
  display_push(c);
  ok();
}

static void hStatus() {
  ClockSettings cfg = settings_snapshot();
  bool portal = net_mgr::inPortal();
  bool wifiUp = !portal && WiFi.status() == WL_CONNECTED;

  // 当前运行在哪个 app 槽（app0=factory 出厂固件 / app1,app2=OTA 槽）
  const esp_partition_t *running = esp_ota_get_running_partition();
  const char *slot = running ? running->label : "?";

  char ip[16];
  strlcpy(ip, portal ? WiFi.softAPIP().toString().c_str()
                     : (WiFi.localIP().toString().c_str()),
          sizeof(ip));
  char apEsc[28], ssidEsc[36], tzEsc[50], n1Esc[50], n2Esc[50];
  jsonEsc(net_mgr::apSsid(), apEsc, sizeof(apEsc));
  jsonEsc(cfg.ssid, ssidEsc, sizeof(ssidEsc));
  jsonEsc(cfg.tz,   tzEsc,   sizeof(tzEsc));
  jsonEsc(cfg.ntp1, n1Esc,   sizeof(n1Esc));
  jsonEsc(cfg.ntp2, n2Esc,   sizeof(n2Esc));

  char nowS[20] = "-", syncS[20] = "-";
  if (net_mgr::timeValid()) {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    strftime(nowS, sizeof(nowS), "%m-%d %H:%M:%S", &lt);
    uint32_t ls = net_mgr::lastSync();
    if (ls) {
      time_t l = (time_t)ls;
      struct tm lm;
      localtime_r(&l, &lm);
      strftime(syncS, sizeof(syncS), "%m-%d %H:%M:%S", &lm);
    }
  }

  char js[1600];   // 加字段时同步调大，否则 snprintf 会截断 JSON
  snprintf(js, sizeof(js),
    "{\"mode\":\"%s\",\"ap\":\"%s\",\"ip\":\"%s\",\"wifi\":%d,\"ssid\":\"%s\",\"rssi\":%d,"
    "\"now\":\"%s\",\"sync\":%d,\"lastSync\":\"%s\",\"up\":%lu,\"heap\":%u,\"slot\":\"%s\","
    "\"bri\":%d,\"blink\":%d,\"f24\":%d,\"blank\":%d,"
    "\"dimEn\":%d,\"dimS\":\"%s\",\"dimE\":\"%s\",\"dimLv\":%d,"
    "\"dtShow\":%d,\"dtIv\":%u,\"datePh\":%d,\"disp\":\"%s\","
    "\"tz\":\"%s\",\"ntp1\":\"%s\",\"ntp2\":\"%s\","
    "\"ring\":%d,\"ringSec\":%lu,\"alarmN\":%u}",
    portal ? "portal" : "sta", apEsc, ip, wifiUp ? 1 : 0, ssidEsc,
    wifiUp ? WiFi.RSSI() : 0,
    nowS, net_mgr::timeValid() ? 1 : 0, syncS,
    (unsigned long)(millis() / 1000), (unsigned)ESP.getFreeHeap(), slot,
    cfg.brightness, cfg.blink ? 1 : 0, cfg.fmt24 ? 1 : 0, cfg.blankLead ? 1 : 0,
    cfg.dimEnable ? 1 : 0, cfg.dimStart, cfg.dimEnd, cfg.dimLevel,
    cfg.dateShow ? 1 : 0, (unsigned)cfg.dateInterval, display_datePhase() ? 1 : 0,
    display_shown(),
    tzEsc, n1Esc, n2Esc,
    alarm_mgr::isRinging() ? 1 : 0, (unsigned long)alarm_mgr::remainSec(),
    (unsigned)alarm_mgr::list().count);
  server.send(200, "application/json", js);
}

static void h404() {
  if (net_mgr::inPortal()) {  // captive portal：未知路径一律重定向到门户
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "not found");
  }
}

// --- Web OTA ---
// 上传处理：内置 WebServer 的 multipart 是流式的，每凑够 1436 字节回调一次。
// 注意 totalSize 在 START 时是 0（那是"已收字节数"），所以开始时用
// UPDATE_SIZE_UNKNOWN，收尾时由核心按实际写入长度校验镜像。
static void hOtaUpload() {
  HTTPUpload &up = server.upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      Serial.printf("[ota] 开始接收固件: %s\n", up.filename.c_str());
      ota_mgr::start();
      break;
    case UPLOAD_FILE_WRITE:
      if (!ota_mgr::write(up.buf, up.currentSize)) {
        Serial.printf("[ota] 写入中断: %s\n", ota_mgr::error());
      }
      break;
    case UPLOAD_FILE_END:
      if (ota_mgr::state() == ota_mgr::WRITING) ota_mgr::finish();
      break;
  }
}

// POST 收尾：上传体已处理完，这里回结果
static void hOtaDone() {
  bool ok = (ota_mgr::state() == ota_mgr::DONE);
  if (ok) {
    Serial.printf("[ota] 固件写入完成，切换启动分区并重启\n");
    restartAtMs = millis() + 1500;   // 先把响应送出去，再重启
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"升级成功，正在重启\"}");
  } else {
    const char *e = ota_mgr::error();
    String msg = (e && *e) ? e : "未知错误";
    Serial.printf("[ota] 升级失败: %s\n", msg.c_str());
    server.send(200, "application/json",
                String("{\"ok\":false,\"msg\":\"") + msg + "\"}");
  }
}

// 回退到出厂固件：清空 otadata，重启后 bootloader 按约定启动 factory 应用(app0)
static void hRollback() {
  if (ota_mgr::rollbackToFactory()) {
    Serial.println("[ota] 已清空 otadata，重启后回到出厂固件(app0)");
    restartAtMs = millis() + 1500;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"正在重启回到出厂固件\"}");
  } else {
    String msg = ota_mgr::error();
    server.send(200, "application/json",
                String("{\"ok\":false,\"msg\":\"") + msg + "\"}");
  }
}

// --- 闹铃 ---
// GET: 返回所有闹铃组 [{"e":启用,"h":时,"m":分,"d":秒,"w":星期掩码}, ...]
static void hAlarmsGet() {
  AlarmList l = alarm_mgr::list();
  String out = "[";
  for (uint8_t i = 0; i < l.count && i < MAX_ALARMS; i++) {
    const Alarm &a = l.items[i];
    if (i) out += ",";
    out += "{\"e\":";
    out += a.enabled ? 1 : 0;
    out += ",\"h\":";
    out += a.hour;
    out += ",\"m\":";
    out += a.minute;
    out += ",\"d\":";
    out += a.duration;
    out += ",\"w\":";
    out += a.days;
    out += "}";
  }
  out += "]";
  server.send(200, "application/json", out);
}

// POST: body = "启用,时,分,秒,星期掩码;..."（与 GET 的字段一一对应）
static void hAlarmsSave() {
  String s = server.arg("alarms");
  char buf[400];
  strlcpy(buf, s.c_str(), sizeof(buf));

  AlarmList l;
  l.count = 0;
  char *p = buf;
  while (p && *p && l.count < MAX_ALARMS) {
    char *semi = strchr(p, ';');
    if (semi) *semi = 0;
    int e = 0, h = 0, m = 0, d = 0, w = 0;
    if (sscanf(p, "%d,%d,%d,%d,%d", &e, &h, &m, &d, &w) == 5) {
      Alarm &a = l.items[l.count++];
      a.enabled  = e != 0;
      a.hour     = (uint8_t)constrain(h, 0, 23);
      a.minute   = (uint8_t)constrain(m, 0, 59);
      a.duration = (uint16_t)constrain(d, 1, ALARM_MAX_DURATION);
      a.days     = (uint8_t)constrain(w, 0, 127);
    }
    p = semi ? semi + 1 : nullptr;
  }
  alarm_mgr::save(l);
  // 正在响的那一组被取消勾选或删掉了 → 立刻停
  int ri = alarm_mgr::ringingIndex();
  if (ri >= 0 && (ri >= l.count || !l.items[ri].enabled)) alarm_mgr::stop();
  ok();
}

static void webTask(void *) {
  server.on("/", HTTP_GET, hRoot);
  server.on("/probe", HTTP_GET, []() { server.send(200, "text/html", PAGE_PROBE); });
  server.on("/ota", HTTP_GET, []() { server.send(200, "text/html", PAGE_OTA); });
  server.on("/alarm", HTTP_GET, []() {
    String page = PAGE_ALARM;
    page.replace("__MAX__", String(MAX_ALARMS));
    server.send(200, "text/html", page);
  });
  server.on("/api/alarms", HTTP_GET, hAlarmsGet);
  server.on("/api/alarms", HTTP_POST, hAlarmsSave);
  server.on("/api/alarmstop", HTTP_POST, []() { alarm_mgr::stop(); ok(); });
  server.on("/api/alarmtest", HTTP_POST, []() { alarm_mgr::test(2); ok(); });
  server.on("/api/ota", HTTP_POST, hOtaDone, hOtaUpload);
  server.on("/api/rollback", HTTP_POST, hRollback);
  server.on("/api/status", HTTP_GET, hStatus);
  server.on("/api/save", HTTP_POST, hSave);
  server.on("/api/savewifi", HTTP_POST, hSaveWifi);
  server.on("/api/scan", HTTP_GET, hScan);
  server.on("/api/cell", HTTP_POST, hCell);
  server.on("/api/pat", HTTP_POST, hPat);
  server.on("/api/bri", HTTP_POST, hBri);
  server.on("/api/resync", HTTP_POST, []() { net_mgr::ntp_resync(); ok(); });
  server.on("/api/reprovision", HTTP_POST, []() {
    net_mgr::startPortal();
    String m = String("{\"ok\":true,\"msg\":\"已开启热点 ") + net_mgr::apSsid() + "，请连接后重新打开本页\"}";
    server.send(200, "application/json", m);
  });
  server.on("/api/reboot", HTTP_POST, []() {
    restartAtMs = millis() + 1500;
    ok();
  });
  server.on("/api/factory", HTTP_POST, []() {
    settings_clearAll();
    alarm_mgr::clear();   // 闹铃在独立的 NVS 命名空间里，要单独清
    restartAtMs = millis() + 1500;
    ok();
  });
  server.onNotFound(h404);
  server.begin();
  Serial.println("[web] HTTP 服务已启动 (port 80)");

  for (;;) {
    server.handleClient();
    if (restartAtMs && millis() > restartAtMs) {
      Serial.println("[web] 重启...");
      delay(100);
      ESP.restart();
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void begin() {
  xTaskCreate(webTask, "web", TASK_WEB_STACK, nullptr, TASK_WEB_PRIO, nullptr);
}

}  // namespace web_app
