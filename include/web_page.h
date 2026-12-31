#pragma once

// The whole web UI: one self-contained page (no CDN), served at "/". It
// polls /api/state every 2 s, /api/history every 30 s while Trends is open,
// and posts settings back. Charts are hand-drawn SVG.

static const char kIndexHtml[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Air Monitor</title>
<style>
:root{--bg:#0e1116;--tile:#1c2128;--line:#30363d;--muted:#9aa4af;--text:#e6edf3;
--good:#2ea043;--moderate:#d4a72c;--poor:#e8710a;--bad:#da3633;--badfill:#dc1f1f;--badline:#ff8a80;--accent:#58a6ff}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;background:var(--bg);color:var(--text);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
header{position:sticky;top:0;z-index:1;background:var(--bg);border-bottom:1px solid var(--line);
display:flex;flex-wrap:wrap;align-items:center;gap:8px 16px;padding:10px 16px}
header h1{font-size:18px;margin:0}
#clock{color:var(--muted);flex:1}
nav{display:flex;gap:4px}
nav button,.seg{background:none;border:1px solid transparent;color:var(--muted);font:inherit;padding:6px 12px;border-radius:8px;cursor:pointer}
nav button.on,.seg.on{color:var(--text);background:var(--tile);border-color:var(--line)}
main{max-width:980px;margin:0 auto;padding:16px}
.tiles{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:12px}
.tile{background:var(--tile);border:2px solid var(--line);border-radius:12px;padding:10px 12px}
.tile .n{color:var(--muted);font-size:13px}.tile .v{font-size:34px;font-weight:600;line-height:1.2}
.tile .f{font-size:13px;min-height:18px}
/* Bad is a solid red, not a tint, like on the device. */
.tile.bad{border-color:var(--badline)!important;background:var(--badfill)!important}.tile.bad .n,.tile.bad .f{color:#fff!important}
h2{font-size:15px;color:var(--muted);font-weight:600;margin:22px 0 10px}
dl{display:grid;grid-template-columns:max-content 1fr;gap:4px 16px;margin:0}
dt{color:var(--muted)}dd{margin:0;overflow-wrap:anywhere}
.charts{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(440px,100%),1fr));gap:14px;margin-top:12px}
.chart{background:var(--tile);border-radius:12px;padding:10px 12px}
.chart .hd{display:flex;justify-content:space-between;gap:8px;font-size:14px}
.chart .hd span{color:var(--muted)}
svg{width:100%;height:auto;display:block}svg text{fill:var(--muted);font-size:11px}
section.card{background:var(--tile);border-radius:12px;padding:12px 14px;margin-bottom:14px}
section.card h3{margin:0 0 10px;font-size:15px}
label{display:block;margin:8px 0}
input,select{font:inherit;color:var(--text);background:var(--bg);border:1px solid var(--line);border-radius:8px;padding:6px 8px}
input[type=number]{width:90px}input[type=range]{width:min(320px,100%);vertical-align:middle}
.row{display:flex;flex-wrap:wrap;align-items:center;gap:8px 14px}
table{border-collapse:collapse}td,th{padding:4px 8px 4px 0;text-align:left;font-weight:normal}th{color:var(--muted);font-size:13px}
button.act{font:inherit;color:var(--text);background:#21262d;border:1px solid var(--line);border-radius:8px;padding:7px 14px;cursor:pointer}
button.primary{background:#238636;border-color:#2ea043}
a.act{font:inherit;color:var(--text);background:#21262d;border:1px solid var(--line);border-radius:8px;padding:7px 14px;text-decoration:none}
.note{color:var(--muted);font-size:13px}.note a{color:var(--accent)}.msg{margin-left:10px}.err{color:#ff7b72}.ok{color:#56d364}
#nets button{display:block;width:100%;text-align:left;margin:4px 0}
.layout{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;max-width:480px;margin-top:12px}
.layout .tile{cursor:pointer;user-select:none;-webkit-user-select:none}
.layout .tile.pick{outline:3px solid var(--accent);outline-offset:2px}
.layout .tile .v{font-size:26px}
/* Large's big tile, as on the device: name and unit top left, value centered under them. */
.layout .tile.big{grid-column:1/-1;padding:8px 14px}
.layout .tile.big .n{font-size:30px;color:var(--text);line-height:1.2}.layout .tile.big .n span{font-size:21px;margin-left:6px}
.layout .tile.big .v{font-size:72px;line-height:1.05;text-align:center}
.layout .tile.big .f{display:none}
.layout .tile.off{opacity:.45}
.layout .offnote{grid-column:1/-1;color:var(--muted);font-size:13px;margin-top:6px}
</style></head><body>
<header><h1>Air Monitor</h1><span id="clock"></span>
<nav><button data-tab="now" class="on">Now</button><button data-tab="trends">Trends</button><button data-tab="layout">Layout</button><button data-tab="settings">Settings</button></nav></header>
<main>
<section id="now">
<div class="tiles" id="tiles"></div>
<h2>Device</h2><dl id="info"></dl>
</section>

<section id="trends" hidden>
<div class="row"><button class="seg on" data-range="hour">Last hour</button><button class="seg" data-range="day">Last 24 h</button><button class="seg" data-range="7d">7 days</button><button class="seg" data-range="30d">30 days</button><button class="seg" data-range="1y">1 year</button>
<span class="note" id="trendnote"></span></div>
<div class="charts" id="charts"></div>
<div class="row" style="margin-top:16px"><span>Download 5-minute data (CSV):</span><select id="months"></select><a class="act" id="dl" href="#">Download</a><span class="note" id="dlnote"></span></div>
</section>

<section id="layout" hidden>
<section class="card"><h3>Dashboard layout</h3>
<div class="row"><span>Screen</span><button class="seg" data-layout="full">Full: all nine</button><button class="seg" data-layout="large">Large: one big, three under it</button></div>
<div class="note" style="margin-top:8px">On the monitor's screen: swipe left or right to switch between the two. Press and hold any tile in Full to choose where it goes in Large (the big spot or one of the three under it). In Large, hold a small tile to make it the big one, or hold the big one to step through the readings not on the screen.</div>
<div class="note" style="margin-top:8px">In Large, any reading that turns yellow, orange or red takes the big spot: worst color first, then by health effect. Your layout comes back when the readings are good again. To get it back sooner, hold the big tile.</div>
<div class="note" style="margin-top:8px">Tap a tile, then tap another to swap them. In Large, the first reading is the big one and the next three sit under it. Each change is saved to the monitor right away; its screen, the Now tab and the trend charts all use this order.</div>
<div class="layout" id="layoutgrid"></div>
<div class="row" style="margin-top:12px"><button class="act" id="deforder">Reset to default order</button><span class="msg" id="layoutmsg"></span></div>
</section>
</section>

<section id="settings" hidden>
<section class="card" id="setupbanner" hidden style="border:1px solid var(--accent)"><h3>Wi-Fi setup</h3>
<ol style="margin:0;padding-left:22px"><li>Tap your home network in the list below.</li><li>Type its password.</li><li>Tap <b>Save and reconnect</b>, then watch this box.</li></ol>
<div id="setupstat" style="margin-top:10px;font-weight:600"></div>
<div id="setupnext" style="margin-top:4px"></div>
</section>
<section class="card"><h3>Wi-Fi</h3>
<div class="note">Current network: <b id="curssid">-</b>. Saving reconnects the monitor; if the new network can't be reached it opens the <b>SEN66-Setup</b> hotspot after 90 s so you can try again. The monitor only uses 2.4 GHz networks.</div>
<div class="row" style="margin-top:8px"><button class="act" id="scan">Scan for networks</button><span class="note" id="scanmsg"></span></div>
<div id="nets"></div>
<label>Network name <input id="ssid" maxlength="32" autocomplete="off"></label>
<label>Password <input id="pass" type="password" maxlength="64" autocomplete="new-password"> <label style="display:inline"><input type="checkbox" id="showpass"> show</label></label>
<button class="act primary" id="savewifi">Save and reconnect</button><span class="msg" id="wifimsg"></span>
</section>

<section class="card"><h3>Color limits</h3>
<div class="note">A reading is Good up to the first number, Moderate up to the second, Poor up to the third, Bad above. PM2.5 and PM10 default to the US EPA AQI breakpoints; PM1 and PM4 have no official scale and start at PM2.5's.</div>
<table><thead><tr><th></th><th>Good &le;</th><th>Moderate &le;</th><th>Poor &le;</th></tr></thead><tbody id="limits"></tbody></table>
<button class="act" id="deflimits" style="margin-top:8px">Restore default limits</button>
</section>

<section class="card"><h3>Comfort ranges</h3>
<div class="note">Comfortable between the middle two numbers (green), slightly off out to the outer numbers (yellow), far off beyond (orange).</div>
<table><thead><tr><th></th><th>Far below</th><th>Comfortable from</th><th>to</th><th>Far above</th></tr></thead><tbody id="comfort"></tbody></table>
<button class="act" id="defcomfort" style="margin-top:8px">Restore default ranges</button>
</section>

<section class="card"><h3>Units &amp; clock</h3>
<div class="row"><span>Temperature</span><label style="display:inline"><input type="radio" name="tu" value="f"> &deg;F</label><label style="display:inline"><input type="radio" name="tu" value="c"> &deg;C</label></div>
<div class="row"><span>Clock</span><label style="display:inline"><input type="radio" name="ck" value="12"> 12 h</label><label style="display:inline"><input type="radio" name="ck" value="24"> 24 h</label></div>
<label>Time zone <select id="tz"></select></label>
<label id="tzcustomrow" hidden>POSIX TZ string <input id="tzcustom" style="width:240px"></label>
</section>

<section class="card"><h3>Screen</h3>
<label>Brightness <input type="range" id="bl" min="1" max="255"> <span id="blv"></span></label>
<label><input type="checkbox" id="nd"> Dim at night</label>
<div class="row"><label style="display:inline">from <input type="time" id="ns"></label><label style="display:inline">to <input type="time" id="ne"></label></div>
<label>Night brightness <input type="range" id="nbl" min="1" max="255"> <span id="nblv"></span></label>
<div class="note">Night dimming needs the clock (set from the internet over Wi-Fi).</div>
</section>

<section class="card"><h3>Battery</h3>
<label>Capacity <input type="number" id="bat" min="100" max="50000" step="100"> mAh</label>
<div class="note">One 18650 is about 2500-3500 mAh (printed on the cell); for cells in parallel, add them up. The level is counted in and out of the cell against this and checked against the cell voltage on battery. 100% is where the charger stops, which can be short of the rated capacity (the Now tab says how far); time left is worked out from the charge really held. Until it has a starting point the level comes from the voltage, which says nothing while charging (the charger lifts it), so it can show "charging" until the first full charge or unplug.</div>
<div class="row" style="margin-top:8px"><button class="act" id="batreset">Start the level over</button><span class="note" id="batresetmsg"></span></div>
<div class="note">After changing or adding cells (set the capacity too), or if the level is clearly wrong.</div>
<div class="row" style="margin-top:12px"><button class="act" id="poweroff">Turn off</button><span class="note" id="poweroffmsg"></span></div>
<div class="note">For travel or storage: the sensor, screen and Wi-Fi stop. It turns back on the next time USB is plugged in (within 30 s), or with RST. On the monitor itself: hold the top bar (the clock) for 2 s. Off, it still draws about 7 mA from the battery (the Now tab shows what it used last time), so for more than about 3 weeks take the cells out.</div>
</section>

<section class="card"><h3>CO2</h3>
<label>Altitude <input type="number" id="alt" min="0" max="5000"> m <span class="note" id="altft"></span></label>
<div class="note">Used for the CO2 sensor's pressure compensation. Changing it pauses measurement for a few seconds.</div>
<h3 style="margin-top:14px">Calibrate</h3>
<div class="note">Put the monitor in fresh air (or beside a trusted meter) for 10+ minutes, away from people, then set the true CO2 level and calibrate. Fresh outdoor air is about 430 ppm.</div>
<div class="row" style="margin-top:8px"><span>Sensor now: <b id="co2now">-</b></span>
<label style="display:inline">True CO2 <input type="number" id="target" min="400" max="2000" value="430"> ppm</label>
<button class="act" id="calib">Calibrate</button></div>
<div class="note" id="calibmsg"></div>
</section>

<section class="card"><h3>Updates</h3>
<div id="fwline">-</div>
<div id="fwstatus" style="margin-top:4px"></div>
<label><input type="checkbox" id="fwauto"> Install new versions automatically, between 3 and 5 AM while on USB power</label>
<div class="note" id="fwnote"></div>
<div class="row" style="margin-top:8px"><button class="act" id="fwcheck">Check now</button><button class="act primary" id="fwinstall" hidden>Install</button><span class="msg" id="fwmsg"></span></div>
<div class="note" style="margin-top:8px">New versions come from the project's <a id="fwlink" href="#" target="_blank" rel="noopener">releases on GitHub</a>; the monitor checks every 6 hours. Installing restarts it, which takes about a minute. A new version that cannot get Wi-Fi and a sensor reading within 5 minutes is undone by itself. Settings, history and the log are kept.</div>
<div class="note" id="fwpush" hidden>This monitor also takes builds pushed from your PC over the network (<code>tools/push_update.py</code>, signed with your push key).</div>
</section>

<button class="act primary" id="save">Save settings</button><span class="msg" id="savemsg"></span>
<div class="note" style="margin-top:10px">Wi-Fi, calibration and updates have their own buttons above.</div>
</section>
</main>
<script>
const $=id=>document.getElementById(id);
// Banded metrics, in the device's order (also tiles, charts, limit rows).
const M=[{k:'co2',name:'CO2',unit:'ppm',dp:0,step:50,span:200},
 {k:'pm1',name:'PM1.0',unit:'µg/m³',dp:1,step:1,span:5},
 {k:'pm25',name:'PM2.5',unit:'µg/m³',dp:1,step:1,span:5},
 {k:'pm4',name:'PM4.0',unit:'µg/m³',dp:1,step:1,span:5},
 {k:'pm10',name:'PM10',unit:'µg/m³',dp:1,step:1,span:5},
 {k:'voc',name:'VOC index',unit:'',dp:0,step:10,span:50},
 {k:'nox',name:'NOx index',unit:'',dp:0,step:5,span:10}];
const DEFAULT_LIMITS={co2:[800,1000,1500],pm1:[9,35.4,55.4],pm25:[9,35.4,55.4],pm4:[9,35.4,55.4],pm10:[54,154,254],voc:[150,250,400],nox:[20,150,300]};
// Comfort metrics: two-sided ranges [far low, ok from, ok to, far high], degC and %RH.
const C=[{k:'temp',name:'Temperature',dp:1,step:1,span:4,comfort:true},{k:'rh',name:'Humidity',unit:'%',dp:0,step:5,span:20,comfort:true}];
const DEFAULT_COMFORT={temp:[17.22,20,23.89,26.67],rh:[20,30,60,70]};
const ALL=M.concat(C),DEFAULT_ORDER=ALL.map(m=>m.k);
// All readings in the saved tile order (the device's dashboard, Now, charts).
function ordered(){const o=S&&S.tileOrder,list=o?o.map(k=>ALL.find(m=>m.k===k)).filter(Boolean):[];return list.length===ALL.length?list:ALL}
const COMFORT_LABEL={temp:['Cold','Cool','Comfortable','Warm','Hot'],rh:['Very dry','Dry','Comfortable','Humid','Very humid']};
const COMFORT_BAND=[2,1,0,1,2],COMFORT_LINE=['--poor','--moderate','--moderate','--poor'];
let comfortInF=false;  // unit the temperature comfort inputs were filled in
function comfortIdx(k,v){if(v==null||!S)return -1;const c=S.comfort[k];return v<c[0]?0:v<c[1]?1:v<=c[2]?2:v<=c[3]?3:4}
function unitOf(m){return m.k==='temp'?(S&&S.useFahrenheit?'\u00b0F':'\u00b0C'):m.unit}
const TZ=[['Eastern','EST5EDT,M3.2.0,M11.1.0'],['Central','CST6CDT,M3.2.0,M11.1.0'],['Mountain','MST7MDT,M3.2.0,M11.1.0'],
 ['Arizona','MST7'],['Pacific','PST8PDT,M3.2.0,M11.1.0'],['Alaska','AKST9AKDT,M3.2.0,M11.1.0'],['Hawaii','HST10'],['UTC','UTC0']];
const BAND=['Good','Moderate','Poor','Bad'],BANDVAR=['--good','--moderate','--poor','--bad'];
let S=null,range='hour',tab='now',lastState=null;

// Throws when the monitor does not answer within `ms` (e.g. a phone that
// dropped off the setup hotspot), so callers can say so.
async function api(path,body,ms=15000){
 const ctl=new AbortController(),timer=setTimeout(()=>ctl.abort(),ms);
 try{const r=await fetch(path,Object.assign({signal:ctl.signal},body===undefined?{}:{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)}));
  const j=await r.json().catch(()=>({ok:false,error:'Bad reply'}));
  if(!r.ok&&j.ok===undefined)j.ok=false;
  return j;}finally{clearTimeout(timer);}}
const sleep=ms=>new Promise(ok=>setTimeout(ok,ms));
const NOANSWER='No answer from the monitor. Is your phone still on the SEN66-Setup Wi-Fi?';
function fmt(v,dp){return v==null?'--':Number(v).toFixed(dp)}
function band(k,v){if(v==null||!S)return -1;const l=S.limits[k];return v<=l[0]?0:v<=l[1]?1:v<=l[2]?2:3}
function tile(name,value,foot,b,k){
 const c=b>=0?`var(${BANDVAR[b]})`:'var(--line)';
 const bg=b>=0?`color-mix(in srgb,var(${BANDVAR[b]}) 22%,var(--tile))`:'var(--tile)';
 return `<div class="tile${b===3?' bad':''}" data-k="${k}" style="border-color:${c};background:${bg}"><div class="n">${name}</div><div class="v">${value}</div><div class="f" style="color:${b>=0?c:'var(--muted)'}">${foot}</div></div>`;}
function toF(c){return c*9/5+32}

// One reading's tile: band-colored, or comfort-colored for temperature and humidity.
function tileFor(m,r){
 if(m.k==='temp'){const f=S&&S.useFahrenheit,t=r.tempC,i=comfortIdx('temp',t);
  return tile(`Temperature &deg;${f?'F':'C'}`,t==null?'--':fmt(f?toF(t):t,1),i>=0?COMFORT_LABEL.temp[i]:'',i>=0?COMFORT_BAND[i]:-1,m.k);}
 if(m.k==='rh'){const i=comfortIdx('rh',r.rh);
  return tile('Humidity %',fmt(r.rh,0),i>=0?COMFORT_LABEL.rh[i]:'',i>=0?COMFORT_BAND[i]:-1,m.k);}
 const b=band(m.k,r[m.k]);return tile(`${m.name} ${m.unit}`,fmt(r[m.k],m.dp),b>=0?BAND[b]:'',b,m.k);}
function renderNow(st){
 const r=st.readings;
 $('tiles').innerHTML=ordered().map(m=>tileFor(m,r)).join('');
 const s=st.sensor,w=st.wifi,age=s.ageMs?Math.round(s.ageMs/1000)+' s ago':'-';
 const up=st.uptimeS,uptime=`${Math.floor(up/3600)}h ${Math.floor(up/60)%60}m`;
 const rows=[['Sensor',`${s.state} (serial ${s.serial||'-'})`],['Last reading',age],['Wi-Fi',w.status],['IP',w.ip],
  ['Clock',st.clock.text],['Uptime',uptime],['History',st.history],['Long-term log',st.longLog],['Errors',`${s.errors}${s.lastError?' - '+s.lastError:''}`]];
 if(s.vocBaseline)rows.push(['VOC baseline',s.vocBaseline]);
 const u=st.update;if(u)rows.push(['Firmware',u.version+(u.release?'':' (development build)')+(u.available?`, ${u.latest} available`:'')]);
 if(s.calibration)rows.push(['CO2 calibration',s.calibration]);
 const p=st.power;
 rows.push(['Power',p.source==='battery'?'Battery, saving power':p.source==='usb'?(p.charging?`USB, charging ${Math.round(-p.currentMa)} mA`:'USB'):'USB (no battery monitor)']);
 if(p.monitor)rows.push(['Battery',`${fmt(p.volts,2)} V, ${p.percent==null?(p.charging?'charging':'-'):fmt(p.percent,0)+'%'+(p.percentFrom==='voltage'?' (from voltage)':'')}, ${Math.round(Math.abs(p.currentMa))} mA ${p.currentMa>=0?'out':'in'}`]);
 if(p.monitor&&p.fullOfRated!=null&&p.fullOfRated<99.5)rows.push(['Full charge',`${fmt(p.fullOfRated,0)}% of the rated capacity (where the charger stops)`]);
 if(p.source==='battery'&&p.monitor)rows.push(['On battery',`${Math.floor(p.onBatteryS/3600)}h ${Math.floor(p.onBatteryS/60)%60}m, ${fmt(p.mAhUsed,0)} mAh used${p.hoursLeft==null?'':`, about ${fmt(p.hoursLeft,0)} h left`}`]);
 const o=p.lastOff;if(o)rows.push(['Last off',`${o.seconds?`${Math.floor(o.seconds/3600)}h ${Math.floor(o.seconds/60)%60}m`:'how long not known'}${o.mAh==null?'':`, ${fmt(o.mAh,1)} mAh from the battery${o.batterySeconds>=60?` (${fmt(o.mAh*3600/o.batterySeconds,1)} mA average)`:''}`}; turned on by ${o.byUsb?'USB':'RST, or USB after the battery ran out'}`]);
 $('info').innerHTML=rows.map(([a,b])=>`<dt>${a}</dt><dd>${esc(b)}</dd>`).join('');}
function esc(s){return String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}

async function pollState(){
 try{if(!S){S=await api('/api/settings');fillSettings();}
  const st=await api('/api/state',undefined,8000);lastState=st;
  $('clock').textContent=st.clock.valid?st.clock.text:'';
  if(tab==='now')renderNow(st);
  if(tab==='layout')renderLayout();
  $('co2now').textContent=st.readings.co2==null?'--':st.readings.co2+' ppm';
  if(st.sensor.calibration)$('calibmsg').textContent='Last calibration: '+st.sensor.calibration;
  if(SETUP)renderSetup(st.wifi);
  if(st.update)renderUpdate(st.update);
 }catch(e){$('clock').textContent='(monitor not answering)';if(SETUP)setupLost();}}

// Setup banner: how the monitor's attempt on the saved network is going.
function setupLine(text,color,next){
 $('setupstat').innerHTML=text;$('setupstat').style.color=color?`var(${color})`:'';$('setupnext').innerHTML=next||'';}
function reachAt(ip){return `Switch your phone back to your usual Wi-Fi, then open <b>http://sen66-air-monitor.local</b>${ip&&ip!=='--'?` or <b>http://${esc(ip)}</b>`:''}.`}
function renderSetup(w){
 const s=w.setup,n=esc(s.ssid);
 switch(s.step){
  case 'waiting':case 'phone':return setupLine('Connected to the monitor. Pick your network below.','--accent');
  case 'joining':return setupLine(`Joining ${n}...`,'--moderate','This takes up to 20 seconds.');
  case 'joined':return setupLine(`Connected to ${n}.`,'--good',`Done${s.secondsLeft?`: this hotspot turns off in ${s.secondsLeft} s`:''}. ${reachAt(w.ip)}`);
  case 'wrongPassword':return setupLine(`${n} refused the password.`,'--bad','Check it (tap "show") and tap Save again.');
  case 'notFound':return setupLine(`${n} was not found.`,'--bad','Check the name, or pick it from the list. The monitor only sees 2.4 GHz networks.');
  case 'failed':return setupLine(`Could not join ${n}.`,'--bad','Tap Save to try again.');
  default:return setupLine('The setup hotspot is off.','');}}
function setupLost(){
 const w=lastState&&lastState.wifi;
 if(w&&w.setup.step==='joined')setupLine(`Connected to ${esc(w.setup.ssid)}. The setup hotspot is now off.`,'--good',reachAt(w.ip));
 else setupLine(NOANSWER,'--bad','If your phone left it, rejoin SEN66-Setup. The monitor\'s screen also shows how setup is going.');}

function dateLabel(epoch){return new Date(epoch*1000).toLocaleDateString([], {month:'short',day:'numeric'})}
function timeLabel(epoch){return new Date(epoch*1000).toLocaleTimeString([], {hour:'numeric',minute:'2-digit',hour12:!(S&&S.use24HourClock)})}
function chart(m,raw,bucket,now){
 const W=600,H=210,L=46,R=10,T=10,B=24,pw=W-L-R,ph=H-T-B,n=raw.length;
 const f=m.k==='temp'&&S.useFahrenheit,cv=v=>v==null?null:(f?toF(v):v),vals=raw.map(cv);
 let lo=Infinity,hi=-Infinity,last=null,lastRaw=null;
 vals.forEach((v,i)=>{if(v!=null){lo=Math.min(lo,v);hi=Math.max(hi,v);last=v;lastRaw=raw[i]}});
 const title=`<b>${m.name} ${unitOf(m)}</b>`;
 if(last==null)return `<div class="chart"><div class="hd">${title}</div><svg viewBox="0 0 ${W} ${H}"><text x="${W/2}" y="${H/2}" text-anchor="middle">Collecting data...</text></svg></div>`;
 const floor=m.k==='temp'?-Infinity:0;
 let a0=Math.max(floor,Math.floor((lo-(hi-lo)*.1)/m.step)*m.step),a1=Math.ceil((hi+(hi-lo)*.1)/m.step)*m.step;
 if(a1-a0<m.span){const mid=(lo+hi)/2;a0=Math.max(floor,Math.floor((mid-m.span/2)/m.step)*m.step);a1=a0+m.span;}
 const x=i=>L+pw*i/(n-1),y=v=>T+ph*(1-(v-a0)/(a1-a0));
 let g='';
 for(let i=0;i<=2;i++){const v=a0+(a1-a0)*i/2,yy=y(v).toFixed(1);
  g+=`<line x1="${L}" x2="${W-R}" y1="${yy}" y2="${yy}" stroke="var(--line)"/><text x="${L-6}" y="${(+yy+4).toFixed(1)}" text-anchor="end">${+v.toFixed(m.dp)}</text>`;}
 // Dashed lines where the color changes: band limits, or comfort boundaries.
 const lines=m.comfort?S.comfort[m.k].map((v,i)=>[cv(v),COMFORT_LINE[i]]):S.limits[m.k].map((v,i)=>[v,BANDVAR[i+1]]);
 lines.forEach(([v,c])=>{if(v>a0&&v<a1){const yy=y(v).toFixed(1);g+=`<line x1="${L}" x2="${W-R}" y1="${yy}" y2="${yy}" stroke="var(${c})" stroke-dasharray="4 4" opacity=".7"/>`}});
 let d='',pen=false;
 vals.forEach((v,i)=>{if(v==null){pen=false;return}d+=(pen?'L':'M')+x(i).toFixed(1)+' '+y(v).toFixed(1);pen=true});
 const span=(n-1)*bucket,lab=span>=172800?dateLabel:timeLabel;
 const labels=now?[lab(now-span),lab(now-span/2),'now']:[range==='hour'?'-1 h':'-24 h',range==='hour'?'-30 min':'-12 h','now'];
 g+=`<text x="${L}" y="${H-6}">${labels[0]}</text><text x="${L+pw/2}" y="${H-6}" text-anchor="middle">${labels[1]}</text><text x="${W-R}" y="${H-6}" text-anchor="end">${labels[2]}</text>`;
 const b=m.comfort?COMFORT_BAND[comfortIdx(m.k,lastRaw)]:band(m.k,last),col=`var(${BANDVAR[Math.max(b,0)]})`;
 g+=`<path d="${d}" fill="none" stroke="${col}" stroke-width="2" stroke-linejoin="round"/>`;
 return `<div class="chart"><div class="hd">${title}<span>now ${fmt(last,m.dp)} &middot; min ${fmt(lo,m.dp)} &middot; max ${fmt(hi,m.dp)}</span></div><svg viewBox="0 0 ${W} ${H}">${g}</svg></div>`;}
async function loadMonths(){
 const r=await api('/api/log/months').catch(()=>({months:[]}));
 const ms=(r.months||[]).slice().reverse();
 $('months').innerHTML=ms.map(m=>`<option value="${m.month}">${m.month} (${m.records} rows)</option>`).join('');
 $('dl').hidden=!ms.length;$('months').hidden=!ms.length;
 $('dlnote').textContent=ms.length?'':'No data logged yet (the first 5-minute record is written once the clock is set).';
 setDl();}
function setDl(){$('dl').href='/api/log.csv?month='+$('months').value;}
async function pollHistory(){
 if(tab!=='trends'||!S)return;
 const long=['7d','30d','1y'].includes(range);
 try{const h=await api(long?'/api/longterm?range='+range:'/api/history?range='+range);
  if(h.ok===false){$('charts').innerHTML='';$('trendnote').textContent=h.error;return;}
  $('charts').innerHTML=ordered().map(m=>chart(m,h[m.k],h.bucketSeconds,h.now)).join('');
  $('trendnote').textContent=long?(lastState?'Long-term log '+lastState.longLog:''):(h.now?'':'(clock not set: times are relative)');
 }catch(e){}}

function fillSettings(){
 $('curssid').textContent=S.wifiSsid||'(none)';
 $('limits').innerHTML=M.map(m=>`<tr><td>${m.name}</td>${[0,1,2].map(i=>`<td><input type="number" step="any" min="0" id="lim_${m.k}_${i}" value="${S.limits[m.k][i]}"></td>`).join('')}</tr>`).join('');
comfortInF=S.useFahrenheit;
 const cr=(k,label,conv)=>`<tr><td>${label}</td>${[0,1,2,3].map(i=>`<td><input type="number" step="any" id="cf_${k}_${i}" value="${+conv(S.comfort[k][i]).toFixed(1)}"></td>`).join('')}</tr>`;
 $('comfort').innerHTML=cr('temp',`Temperature ${comfortInF?'\u00b0F':'\u00b0C'}`,v=>comfortInF?toF(v):v)+cr('rh','Humidity %',v=>v);
 document.querySelector(`input[name=tu][value="${S.useFahrenheit?'f':'c'}"]`).checked=true;
 document.querySelector(`input[name=ck][value="${S.use24HourClock?'24':'12'}"]`).checked=true;
 const known=TZ.find(z=>z[1]===S.timeZone);
 $('tz').innerHTML=TZ.map(z=>`<option value="${z[1]}">${z[0]}</option>`).join('')+'<option value="custom">Custom...</option>';
 $('tz').value=known?S.timeZone:'custom';$('tzcustom').value=S.timeZone;$('tzcustomrow').hidden=!!known;
 $('bl').value=S.backlight;$('nbl').value=S.nightBacklight;$('nd').checked=S.nightDim;
 $('ns').value=S.nightStart;$('ne').value=S.nightEnd;$('alt').value=S.altitude;$('bat').value=S.batteryMah;showSliders();}
function showSliders(){
 $('blv').textContent=Math.round($('bl').value/2.55)+'%';$('nblv').textContent=Math.round($('nbl').value/2.55)+'%';
 $('altft').textContent=`(${Math.round($('alt').value*3.281)} ft)`;}
// Updates card (Settings): what runs, what GitHub has, and the last outcome.
function when(epoch){return new Date(epoch*1000).toLocaleString([],{month:'short',day:'numeric',hour:'numeric',minute:'2-digit'})}
function renderUpdate(u){
 let line=`Running <b>${esc(u.version)}</b>${u.release?'':' (development build)'}`;
 if(u.latest)line+=` &middot; latest release <b>${esc(u.latest)}</b>${u.checkedAt?` <span class="note">(checked ${when(u.checkedAt)})</span>`:''}`;
 $('fwline').innerHTML=line;
 const ph=u.phase,busy=ph!=='idle';
 const status=u.verifying?'Just installed: checking that Wi-Fi and the sensor work (up to 5 minutes).'
  :ph==='checking'?'Checking GitHub...':ph==='downloading'?`Installing ${esc(u.target)}: ${u.progress}%`
  :ph==='restarting'?`Restarting into ${esc(u.target)}...`:u.message?esc(u.message)+(u.messageAt?` <span class="note">(${when(u.messageAt)})</span>`:''):'';
 $('fwstatus').innerHTML=status;
 $('fwinstall').hidden=!(u.available&&!busy&&!u.verifying);
 $('fwinstall').textContent=`Install ${u.latest} now`;
 $('fwcheck').disabled=busy;
 if(document.activeElement!==$('fwauto'))$('fwauto').checked=u.auto;
 $('fwnote').textContent=!u.release?'This is a development build, so it never installs a new version by itself; Install now still works.'
  :u.skipped&&u.available?`${u.latest} was undone here once, so it is not installed automatically; Install now still works.`:'';
 $('fwlink').href=`https://github.com/${u.repo}/releases`;
 $('fwpush').hidden=!u.push;}
async function fwAction(body){
 let r;try{r=await api('/api/update',body);}catch(e){r={ok:false,error:'No answer from the monitor'};}
 msg('fwmsg',r.ok?'':(r.error||'Failed'),r.ok);pollState();}

function msg(id,text,ok){const e=$(id);e.textContent=text;e.className='msg '+(ok?'ok':'err');}

async function saveSettings(){
 const limits={};for(const m of M)limits[m.k]=[0,1,2].map(i=>parseFloat($(`lim_${m.k}_${i}`).value));
 const fromF=v=>comfortInF?(v-32)*5/9:v,comfort={temp:[0,1,2,3].map(i=>+fromF(parseFloat($(`cf_temp_${i}`).value)).toFixed(2)),rh:[0,1,2,3].map(i=>parseFloat($(`cf_rh_${i}`).value))};
 const body={limits,comfort,useFahrenheit:document.querySelector('input[name=tu]:checked').value==='f',
  use24HourClock:document.querySelector('input[name=ck]:checked').value==='24',
  timeZone:$('tz').value==='custom'?$('tzcustom').value.trim():$('tz').value,
  backlight:+$('bl').value,nightDim:$('nd').checked,nightStart:$('ns').value,nightEnd:$('ne').value,
  nightBacklight:+$('nbl').value,altitude:+$('alt').value,batteryMah:+$('bat').value};
 const r=await api('/api/settings',body);
 if(r.ok){S=r.settings;fillSettings();msg('savemsg','Saved',true);}else msg('savemsg',r.error||'Failed',false);}

// The monitor's list (networks, strongest first, one per name) comes back
// at once; refresh starts a new scan, polled until done. A scan briefly
// takes the radio off the hotspot's channel, so a few missed replies are
// retried before giving up.
async function scan(refresh){
 const m=$('scanmsg');m.className='note';m.textContent='Scanning...';let fails=0;
 for(let i=0;i<30;i++){
  let r;
  try{r=await api('/api/wifi/scan'+(refresh?'?refresh=1':''),undefined,6000);refresh=false;fails=0;}
  catch(e){if(++fails>=4){m.className='note err';m.textContent=NOANSWER;return;}await sleep(1000);continue;}
  $('nets').innerHTML=r.networks.map(n=>`<button class="act" data-ssid="${esc(n.ssid)}">${esc(n.ssid)} <span class="note">${n.rssi} dBm${n.secure?'':' (open)'}</span></button>`).join('');
  if(!r.scanning){m.textContent=r.networks.length?'Tap your network:':'No networks found. Tap the scan button to try again.';return;}
  m.textContent=r.networks.length?'Tap your network (still scanning...)':'Scanning...';
  await sleep(1000);}
 m.textContent='Scan timed out. Tap the scan button to try again.';}

async function saveWifi(){
 const ssid=$('ssid').value.trim(),pass=$('pass').value;
 if(!ssid)return msg('wifimsg','Enter a network name',false);
 // Over the hotspot there is nothing to lose, and some phones' sign-in
 // windows do not show confirm() dialogs.
 if(!SETUP&&!confirm(`Switch the monitor to "${ssid}"? It will disconnect from the current network. If you are on a different network than the new one, this page will stop updating.`))return;
 msg('wifimsg','Saving...',true);
 let r;
 try{r=await api('/api/wifi',{ssid,password:pass},8000);}catch(e){return msg('wifimsg',NOANSWER,false);}
 if(!r.ok)return msg('wifimsg',r.error||'Failed',false);
 if(!SETUP)return msg('wifimsg','Saved. Reconnecting; check the monitor\'s Details screen for its new IP.',true);
 msg('wifimsg','Saved. See the status at the top.',true);
 setupLine(`Joining ${esc(ssid)}...`,'--moderate','This takes up to 20 seconds.');
 $('setupbanner').scrollIntoView({behavior:'smooth'});}

async function calibrate(){
 const target=+$('target').value;
 if(!confirm(`Set the sensor's CO2 reading to ${target} ppm? Only do this after 10+ minutes in a steady environment at that level.`))return;
 const r=await api('/api/calibrate',{target});
 $('calibmsg').textContent=r.ok?'Calibrating... (a few seconds)':(r.error||'Failed');}

// Layout tab: the device's dashboard in the saved order and layout, with
// live values. Full: 3x3. Large: the first tile wide, three under it, and
// the rest dimmed below (not on the screen, but still swappable). The first
// tap picks a tile, the second swaps it with the tapped one and saves.
let pick=null;
function renderLayout(){
 const r=lastState?lastState.readings:{},large=!!S&&S.screenLayout==='large',g=$('layoutgrid');
 document.querySelectorAll('.seg[data-layout]').forEach(b=>b.classList.toggle('on',!!S&&b.dataset.layout===S.screenLayout));
 g.innerHTML=ordered().map(m=>tileFor(m,r)).join('');
 if(large){const t=g.children,m=ordered()[0];t[0].classList.add('big');for(let i=4;i<t.length;i++)t[i].classList.add('off');
  t[0].querySelector('.n').innerHTML=`${m.k==='temp'?'Temp':m.name}<span>${unitOf(m)||''}</span>`;
  t[4].insertAdjacentHTML('beforebegin','<div class="offnote">Not on the screen in Large. Tap one, then a tile above, to swap it in.</div>');}
 const p=pick&&g.querySelector(`[data-k="${pick}"]`);if(p)p.classList.add('pick');}
async function saveLayout(body){
 msg('layoutmsg','Saving...',true);
 let r;try{r=await api('/api/settings',body,8000);}catch(e){return msg('layoutmsg','No answer from the monitor',false);}
 if(r.ok){S=r.settings;msg('layoutmsg','Saved',true);}else msg('layoutmsg',r.error||'Failed',false);
 renderLayout();}
const saveOrder=order=>saveLayout({tileOrder:order});
document.querySelectorAll('.seg[data-layout]').forEach(b=>b.onclick=()=>{if(S&&S.screenLayout!==b.dataset.layout)saveLayout({screenLayout:b.dataset.layout});});
$('layoutgrid').onclick=e=>{
 const t=e.target.closest('.tile');if(!t||!S)return;const k=t.dataset.k;
 if(!pick||pick===k){pick=pick===k?null:k;return renderLayout();}
 const o=ordered().map(m=>m.k),a=o.indexOf(pick),b=o.indexOf(k);[o[a],o[b]]=[o[b],o[a]];pick=null;
 saveOrder(o);};
$('deforder').onclick=()=>{pick=null;saveOrder(DEFAULT_ORDER);};

function showTab(name){
 tab=name;document.querySelectorAll('nav button').forEach(x=>x.classList.toggle('on',x.dataset.tab===name));
 for(const t of ['now','trends','layout','settings'])$(t).hidden=t!==tab;
 if(tab==='trends'){pollHistory();loadMonths();}if(tab==='now'&&lastState)renderNow(lastState);
 if(tab==='layout')renderLayout();}
document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>showTab(b.dataset.tab));
// Reached over the SEN66-Setup hotspot: go straight to Wi-Fi setup.
const SETUP=location.hostname==='192.168.4.1';
document.querySelectorAll('.seg[data-range]').forEach(b=>b.onclick=()=>{range=b.dataset.range;
 document.querySelectorAll('.seg[data-range]').forEach(x=>x.classList.toggle('on',x===b));pollHistory();});
$('months').onchange=setDl;
$('tz').onchange=()=>{$('tzcustomrow').hidden=$('tz').value!=='custom'};
['bl','nbl','alt'].forEach(id=>$(id).oninput=showSliders);
$('showpass').onchange=()=>{$('pass').type=$('showpass').checked?'text':'password'};
$('nets').onclick=e=>{const b=e.target.closest('button');if(b){$('ssid').value=b.dataset.ssid;$('pass').focus();}};
$('scan').onclick=()=>scan(true);$('savewifi').onclick=saveWifi;$('save').onclick=saveSettings;$('calib').onclick=calibrate;
$('fwcheck').onclick=()=>fwAction({action:'check'});
$('fwinstall').onclick=()=>{const v=lastState&&lastState.update.latest;if(confirm(`Install ${v}? The monitor restarts, which takes about a minute.`))fwAction({action:'install'});};
$('fwauto').onchange=()=>fwAction({auto:$('fwauto').checked});
$('batreset').onclick=async()=>{if(!confirm('Forget the counted battery level? It starts again from the cell voltage after a minute on battery, or at the next full charge.'))return;
 const r=await api('/api/battery/reset',{});$('batresetmsg').textContent=r.ok?' Done':' '+(r.error||'Failed');};
$('poweroff').onclick=async()=>{const rst=lastState&&lastState.power.offNeedsRst;
 if(!confirm(rst?'Turn the monitor off? Press RST on it to turn it back on.':'Turn the monitor off? It turns back on the next time USB is plugged in (within 30 s), or with RST.'))return;
 const r=await api('/api/power/off',{}).catch(()=>({ok:false,error:'No answer'}));$('poweroffmsg').textContent=r.ok?' Turning off':' Not now: '+(r.error||'failed');};
$('defcomfort').onclick=()=>{DEFAULT_COMFORT.temp.forEach((v,i)=>$(`cf_temp_${i}`).value=+(comfortInF?toF(v):v).toFixed(1));DEFAULT_COMFORT.rh.forEach((v,i)=>$(`cf_rh_${i}`).value=v)};
$('deflimits').onclick=()=>{for(const m of M)DEFAULT_LIMITS[m.k].forEach((v,i)=>$(`lim_${m.k}_${i}`).value=v)};

// Over the hotspot the network list comes first; pollState() loads the
// settings (and retries them if this phone's first request is lost).
if(SETUP){$('setupbanner').hidden=false;$('scan').textContent='Scan again';showTab('settings');
 setupLine('Connected to the monitor. Pick your network below.','--accent');scan(false);}
pollState();setInterval(pollState,2000);setInterval(pollHistory,30000);
</script></body></html>)HTML";
