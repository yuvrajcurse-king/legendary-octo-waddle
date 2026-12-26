#pragma once
// QUADREST 0.6.0 - the page the phone loads from the PC (served over your own Wi-Fi, nothing external is loaded).
// Split into pieces so every literal stays far below the 16 KB limit of older MSVC compilers.
#include <string>

namespace quadrest::remote {

inline std::string pageHtml() {
    static const char* kHead = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><meta name="theme-color" content="#0a0e15">
<title>QUADREST Remote</title><style>
:root{--bg:#0a0e15;--card:#111721;--bd:#242d3e;--tx:#e8eef8;--mu:#8a97ae;--ac:#24b2ff;--gr:#2ed678;--am:#ffb800;--rd:#ff5252;--pu:#a064ff;--or:#ffaa14}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}body{margin:0;background:var(--bg);color:var(--tx);font:15px system-ui,-apple-system,Segoe UI,Roboto,sans-serif;padding:env(safe-area-inset-top) 14px 28px}
h1{font-size:19px;margin:16px 0 2px}.sub{color:var(--mu);font-size:12.5px}.row{display:flex;gap:10px}.row>*{flex:1}
.card{background:var(--card);border:1px solid var(--bd);border-radius:16px;padding:14px;margin-top:12px}
.pill{display:inline-block;padding:5px 12px;border-radius:20px;font-size:12px;font-weight:700;border:1px solid;margin-top:8px}
.big{font-size:30px;font-weight:700;line-height:1.1}.lbl{color:var(--mu);font-size:12px;margin-bottom:4px}.sm{font-size:12px;color:var(--mu);margin-top:2px}
button{font:inherit;color:var(--tx);background:#18212f;border:1px solid var(--bd);border-radius:12px;padding:13px 10px;width:100%}button:active{filter:brightness(1.4)}
button.on{background:#0f3a57;border-color:var(--ac);color:var(--ac);font-weight:700}button:disabled{opacity:.4}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:8px}input{width:100%;font-size:26px;letter-spacing:.4em;text-align:center;background:#0d131c;color:var(--tx);border:1px solid var(--bd);border-radius:12px;padding:14px}
.err{color:var(--rd);font-size:13px;min-height:18px;margin-top:8px}.li{padding:7px 0;border-bottom:1px solid #1c2535;display:flex;justify-content:space-between;gap:10px;font-size:13.5px}.li:last-child{border:0}
canvas{width:100%;height:120px;display:block;margin-top:6px}.hide{display:none}.lock{color:var(--mu);font-size:12.5px;margin-top:8px}</style></head><body>
)HTML";
    static const char* kBody = R"HTML(<div id="login" class="hide"><h1>QUADREST Remote</h1><div class="sub">Enter the 6-digit PIN shown on your PC (Phone Remote tab).</div>
<div class="card"><input id="pin" inputmode="numeric" maxlength="6" placeholder="------" autocomplete="off"><button id="go" style="margin-top:12px" class="on">Connect</button><div class="err" id="lerr"></div></div></div>
<div id="app" class="hide"><h1 id="host">QUADREST</h1><div class="sub" id="meta"></div><span class="pill" id="st"></span>
<div class="row" style="margin-top:12px"><div class="card" style="margin-top:0"><div class="lbl">CPU</div><div class="big" id="cpu">--</div><div class="sm" id="cpu2"></div></div>
<div class="card" style="margin-top:0"><div class="lbl">RAM</div><div class="big" id="ram">--</div><div class="sm" id="ram2"></div></div></div>
<div class="row"><div class="card"><div class="lbl">GPU</div><div class="big" id="gpu">--</div></div><div class="card"><div class="lbl">Temperature</div><div class="big" id="tmp">--</div><div class="sm" id="tmp2"></div></div></div>
<div class="card"><div class="lbl">Live (recent) &nbsp;<span style="color:var(--ac)">CPU</span> <span style="color:var(--gr)">RAM</span> <span style="color:var(--pu)">GPU</span></div><canvas id="cv" width="640" height="240"></canvas></div>
<div class="card"><div class="lbl">Task mode</div><div class="grid" id="modes"></div><div class="lock" id="lockmsg"></div></div>
<div class="card"><div class="lbl">Monitoring</div><div class="row"><button id="mon"></button><button id="rst">Restore defaults</button></div><div class="sm" id="chg" style="margin-top:8px"></div></div>
<div class="card"><div class="lbl">Memory pressure: <b id="mem" style="color:var(--tx)"></b></div><div id="top"></div></div>
<div class="card"><div class="lbl">Advice</div><div id="recs"></div></div>
<div class="sub" style="text-align:center;margin-top:16px">Optimizations that change your PC are approved on the PC itself.<br>QUADREST <span id="ver"></span> &middot; your data stays on your Wi-Fi.</div></div>
)HTML";
    static const char* kScript = R"HTML(<script>
var tok=localStorage.qt||"",M=["Balanced","Gaming","Coding","Video Editing","Heavy Task"],ORDER=[1,2,3,4,0],busy=0,last=null,$=function(i){return document.getElementById(i)};
function T(i,t){$(i).textContent=t}
function api(p,b){return fetch(p,{method:b===undefined?"GET":"POST",headers:{"X-Token":tok,"Content-Type":"application/x-www-form-urlencoded"},body:b}).then(function(r){return r.json().then(function(j){return{s:r.status,j:j}})})}
function show(a){$("login").className=a?"hide":"";$("app").className=a?"":"hide"}
function login(pin){return api("/api/login","pin="+pin).then(function(r){if(r.s==200){tok=r.j.token;localStorage.qt=tok;localStorage.qp=pin;T("lerr","");return true}T("lerr",r.j.error||"Failed");return false})}
function mk(){var g=$("modes");ORDER.forEach(function(m){var b=document.createElement("button");b.id="m"+m;b.textContent=M[m];b.onclick=function(){cmd("/api/mode","mode="+m)};g.appendChild(b)})}
function cmd(p,b){api(p,b).then(function(r){if(r.s==403)T("lockmsg",r.j.error);tick()})}
function pct(v){return v<0?"N/A":Math.round(v)+"%"}
function render(s){last=s;T("host",s.host);T("meta",s.os+" \u00b7 up "+Math.floor(s.up/3600)+"h "+Math.floor(s.up%3600/60)+"m \u00b7 health "+s.hs+" ("+s.hv+")");var p=$("st"),c={g:"#2ed678",a:"#ffb800",r:"#ff5252",m:"#8a97ae"}[s.sc];T("st",s.st);p.style.color=c;p.style.borderColor=c;
T("cpu",pct(s.cpu));T("cpu2",s.clk||"");T("ram",pct(s.ram));T("ram2",s.ramu.toFixed(1)+" / "+s.ramt.toFixed(0)+" GB");T("gpu",pct(s.gpu));T("tmp",s.temp<0?"N/A":Math.round(s.temp)+"\u00b0C");T("tmp2",s.temp<0?"":s.ts);
ORDER.forEach(function(m){var b=$("m"+m);b.className=s.mode==m?"on":"";b.disabled=!s.ctl||s.forced});T("lockmsg",s.forced?"Mode is set by your organization.":(!s.ctl?"Control from phone is switched off on the PC (view only).":""));
var mb=$("mon");mb.textContent=s.mon?"Pause monitoring":"Resume monitoring";mb.disabled=!s.ctl;mb.onclick=function(){cmd("/api/monitor","on="+(s.mon?0:1))};$("rst").disabled=!s.ctl;$("rst").onclick=function(){if(confirm("Restore all Windows settings QUADREST changed?"))cmd("/api/restore","")};
T("chg",s.chg>0?s.chg+" reversible change(s) active on the PC":"No changes applied");T("mem",s.mem);T("ver",s.ver);
var t=$("top");t.textContent="";s.top.forEach(function(x){var d=document.createElement("div");d.className="li";var a=document.createElement("span"),b=document.createElement("span");a.textContent=x.n;b.textContent=x.mb+" MB";b.style.color="#8a97ae";d.appendChild(a);d.appendChild(b);t.appendChild(d)});
var r=$("recs");r.textContent="";(s.al.length||s.recs.length?s.al.concat(s.recs):["Nothing needs your attention."]).forEach(function(x){var d=document.createElement("div");d.className="li";d.textContent=x;r.appendChild(d)});draw(s.h)}
function draw(h){var c=$("cv"),x=c.getContext("2d"),W=c.width,H=c.height;x.clearRect(0,0,W,H);x.strokeStyle="#1e2838";x.lineWidth=1;for(var i=0;i<=4;i++){var y=H*i/4;x.beginPath();x.moveTo(0,y);x.lineTo(W,y);x.stroke()}
[[h.g,"#a064ff"],[h.c,"#24b2ff"],[h.r,"#2ed678"]].forEach(function(l){var a=l[0];if(!a||a.length<2)return;x.strokeStyle=l[1];x.lineWidth=3;x.lineJoin="round";x.beginPath();a.forEach(function(v,i){var px=W*i/(a.length-1),py=H-H*Math.max(0,Math.min(100,v))/100;i?x.lineTo(px,py):x.moveTo(px,py)});x.stroke()})}
function tick(){if(busy)return;busy=1;api("/api/state").then(function(r){busy=0;if(r.s==200){show(1);render(r.j)}else if(r.s==401){var p=localStorage.qp;if(p&&!tick.t){tick.t=1;login(p).then(function(ok){tick.t=0;if(ok)tick();else show(0)})}else show(0)}}).catch(function(){busy=0;if(last){T("st","PC not reachable");$("st").style.color="#ff5252"}})}
$("go").onclick=function(){var p=$("pin").value;if(p.length!=6){T("lerr","Enter all 6 digits");return}login(p).then(function(ok){if(ok)tick()})};
$("pin").onkeydown=function(e){if(e.key=="Enter")$("go").click()};mk();tick();setInterval(tick,1500);
</script></body></html>)HTML";
    return std::string(kHead) + kBody + kScript;
}

} // namespace quadrest::remote
