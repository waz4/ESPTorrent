// The page a phone gets on the setup hotspot (net.h): pick the network, type its
// password. It has to work with no internet, so everything is inline. The
// colours are the board’s.
#pragma once

#include "host.h"

static const char SETUP_PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESPTorrent Wi-Fi</title>
<style>
:root{color-scheme:dark}
body{margin:0;background:#000;color:#F2F4F7;font:16px -apple-system,system-ui,sans-serif;padding:28px 16px 40px;max-width:480px;margin:auto}
h1{font-size:26px;font-weight:600;margin:0 0 4px}
.m{color:#8B93A1;margin:0 0 20px;font-size:15px}
#l{display:flex;flex-direction:column;gap:8px;margin-bottom:24px}
.n{display:flex;align-items:center;justify-content:space-between;gap:12px;background:#121417;border:2px solid #121417;border-radius:16px;padding:14px 16px;color:inherit;font:inherit;text-align:left;width:100%}
.n span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.n small{color:#8B93A1;font-size:14px;flex:none}
.n.on{border-color:#46B4FF;background:#0a1923}
input{box-sizing:border-box;width:100%;background:#121417;border:2px solid #1C1F24;border-radius:14px;color:inherit;font:inherit;padding:14px 16px;margin:0 0 10px}
input:focus{outline:none;border-color:#46B4FF}
.c{display:flex;gap:10px;align-items:center;color:#8B93A1;font-size:15px;margin:2px 0 22px}
.c input{width:20px;height:20px;margin:0;accent-color:#46B4FF}
.go{width:100%;background:#46B4FF;color:#000;border:0;border-radius:16px;padding:16px;font:inherit;font-weight:600}
.go:disabled{opacity:.4}
#s{margin:18px 0 0;color:#8B93A1;min-height:22px}
#s.ok{color:#5FD38D}#s.bad{color:#FF8F45}
</style></head><body>
<h1>Wi-Fi</h1>
<p class="m">Pick the network ESPTorrent should join</p>
<div id="l"><p class="m">Looking for networks...</p></div>
<form id="f">
<input id="n" placeholder="Network name" autocomplete="off" autocapitalize="none" autocorrect="off" spellcheck="false" maxlength="32">
<input id="p" type="password" placeholder="Password" autocomplete="off" maxlength="63">
<label class="c"><input type="checkbox" id="v">Show password</label>
<button class="go" id="b">Connect</button>
</form>
<p id="s"></p>
<script>
var $=function(i){return document.getElementById(i)},lost=0;
function esc(t){return t.replace(/[&<>"]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]})}
function say(t,c){var s=$('s');s.textContent=t;s.className=c||''}
function scan(){
 fetch('/scan').then(function(r){return r.json()}).then(function(j){
  if(j.busy){setTimeout(scan,1000);return}
  var l=$('l');l.innerHTML='';
  if(!j.length){l.innerHTML='<p class="m">No networks found. Type the name below.</p>';return}
  j.forEach(function(w){
   var b=document.createElement('button');b.type='button';b.className='n';
   b.innerHTML='<span>'+esc(w.s)+'</span><small>'+(w.r>-60?'Strong':w.r>-72?'Good':'Weak')+(w.k?'':', open')+'</small>';
   b.onclick=function(){$('n').value=w.s;[].forEach.call(document.querySelectorAll('.n'),function(x){x.classList.remove('on')});b.classList.add('on');$('p').focus()};
   l.appendChild(b)})
 }).catch(function(){setTimeout(scan,2000)})
}
function poll(){
 fetch('/status').then(function(r){return r.json()}).then(function(j){
  lost=0;
  if(j.st=='done'){say('Connected to '+j.ssid+'. The board’s page is at )HTML" TORRENT_HOST R"HTML(.local on that network.','ok');$('b').disabled=false;return}
  if(j.st=='failed'){say('Could not join '+j.ssid+'. Check the password and try again.','bad');$('b').disabled=false;return}
  setTimeout(poll,1000)
 }).catch(function(){
  if(++lost>8)say('The phone left the setup network. Check the board’s screen.','');
  setTimeout(poll,1500)
 })
}
$('v').onchange=function(){$('p').type=$('v').checked?'text':'password'};
$('f').onsubmit=function(e){
 e.preventDefault();var n=$('n').value.trim(),p=$('p').value;
 if(!n){say('Pick a network or type its name.','bad');return}
 if(p.length&&p.length<8){say('A Wi-Fi password has 8 characters or more.','bad');return}
 $('b').disabled=true;say('Connecting to '+n+'...');lost=0;
 fetch('/connect',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'ssid='+encodeURIComponent(n)+'&pass='+encodeURIComponent(p)})
  .then(function(){setTimeout(poll,1000)}).catch(function(){setTimeout(poll,1000)})
};
scan();
</script>
</body></html>
)HTML";
