// SPDX-License-Identifier: MIT
// Einrichtungsseite, die das Gerät in seinem eigenen WLAN ausliefert (ohne externe Dateien).
#include "owui/provisioning.h"

namespace owui {

const char* SetupPageHtml() {
    return R"HTML(<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>OWUI Ink</title>
<style>
*{box-sizing:border-box}body{margin:0;font:17px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;background:#fff;color:#1a1a1a}
main{max-width:520px;margin:0 auto;padding:22px 18px 48px}h1{font-size:26px;margin:4px 0 2px}
.sub{color:#7a7a7a;margin:0 0 20px}fieldset{border:0;border-top:2px solid #111;margin:0 0 22px;padding:14px 0 0}
legend{font-weight:600;padding-right:8px}label{display:block;margin:12px 0 4px;font-weight:600;font-size:15px}
input,select{width:100%;padding:12px;font:inherit;border:2px solid #111;border-radius:10px;background:#fff;color:#111}
.hint{color:#7a7a7a;font-size:14px;margin:4px 0 0}.tabs{display:flex;gap:8px;margin:6px 0 4px}
.tabs button{flex:1;padding:11px;font:inherit;border:2px solid #111;border-radius:10px;background:#fff;color:#111}
.tabs button.on{background:#111;color:#fff}button.go{width:100%;padding:15px;font:600 18px system-ui,sans-serif;border:0;border-radius:12px;background:#111;color:#fff}
#msg{margin:16px 0 0;padding:14px;border-radius:10px;background:#f2f2f2;display:none}#msg.err{background:#111;color:#fff}
.row{display:flex;gap:8px}.row input{flex:1}.row button{padding:0 14px;border:2px solid #111;border-radius:10px;background:#fff;font:inherit}
.chk{display:flex;gap:10px;align-items:center;font-weight:400;margin-top:14px}.chk input{width:auto}
[hidden]{display:none!important}
</style></head><body><main>
<h1>OWUI Ink</h1><p class="sub" data-t="sub">Einrichtung</p>
<form id="f" autocomplete="off">
<fieldset><legend data-t="wifi">WLAN</legend>
<label for="ssid" data-t="net">Netzwerk</label>
<div class="row"><select id="ssidsel"></select><button type="button" id="rescan" aria-label="neu suchen">↻</button></div>
<input id="ssid" name="ssid" hidden autocapitalize="off" spellcheck="false">
<label for="pass" data-t="pw">Passwort</label>
<input id="pass" name="pass" type="password" autocapitalize="off" spellcheck="false">
<label class="chk"><input type="checkbox" id="showpw"> <span data-t="show">Passwort anzeigen</span></label>
</fieldset>
<fieldset><legend data-t="conn">Verbindung</legend>
<div class="tabs"><button type="button" id="t-hub" class="on" data-t="byhub">Mit Hub koppeln</button><button type="button" id="t-man" data-t="byhand">Selbst eintragen</button></div>
<div id="p-hub">
<label for="hub" data-t="hub">Hub-Adresse</label><input id="hub" name="hub" inputmode="url" placeholder="http://192.168.1.20:8810" autocapitalize="off" spellcheck="false">
<label for="code" data-t="code">Kopplungscode (nur bei Hubs ohne Konten)</label><input id="code" name="code" inputmode="numeric" maxlength="7" placeholder="123 456">
<p class="hint" data-t="codehint">Hub mit Konten: Feld leer lassen. Das Gerät zeigt dann einen Code, den du im Hub unter „Konto“ eingibst. Hub ohne Konten: im Hub unter „Einrichtung“ einen Code erzeugen.</p>
</div>
<div id="p-man" hidden>
<label for="url" data-t="url">OpenWebUI-Adresse zu Hause</label><input id="url" name="url" inputmode="url" placeholder="http://192.168.1.10:3000" autocapitalize="off" spellcheck="false">
<label for="url2" data-t="url2">Adresse für unterwegs (optional)</label><input id="url2" name="url2" inputmode="url" placeholder="https://owui.example.org" autocapitalize="off" spellcheck="false">
<label for="key" data-t="key">API-Schlüssel</label><input id="key" name="key" autocapitalize="off" spellcheck="false" placeholder="sk-…">
<p class="hint" data-t="keyhint">In OpenWebUI unter Einstellungen → Konto → API-Schlüssel.</p>
<label for="hub2" data-t="hubopt">Hub-Adresse (optional, für Bücher und Fotos)</label><input id="hub2" inputmode="url" autocapitalize="off" spellcheck="false">
</div>
<label class="chk" id="forcewrap" hidden><input type="checkbox" name="force" value="1"> <span data-t="force">Trotzdem speichern (OpenWebUI ist von hier gerade nicht erreichbar)</span></label>
</fieldset>
<input type="hidden" name="lang" id="lang">
<button class="go" type="submit" data-t="save">Verbinden und speichern</button>
<div id="msg" role="status"></div>
</form></main>
<script>
const EN={sub:"Setup",wifi:"Wi-Fi",net:"Network",pw:"Password",show:"Show password",conn:"Connection",byhub:"Pair with hub",byhand:"Enter manually",
hub:"Hub address",code:"Pairing code (only for hubs without accounts)",codehint:"Hub with accounts: leave empty. The device then shows a code that you enter in the hub under “Account”. Hub without accounts: create a code in the hub under “Setup”.",
url:"OpenWebUI address at home",url2:"Address on the go (optional)",key:"API key",keyhint:"In OpenWebUI under Settings → Account → API keys.",
hubopt:"Hub address (optional, for books and photos)",force:"Save anyway (OpenWebUI cannot be reached from here right now)",save:"Connect and save",
other:"Other network …",none:"No networks found",wait:"Please wait …"};
const en=!/^de/i.test(navigator.language||"");const $=id=>document.getElementById(id);
$("lang").value=en?"en":"de";if(en){document.documentElement.lang="en";document.querySelectorAll("[data-t]").forEach(e=>{const k=e.dataset.t;if(EN[k])e.textContent=EN[k];});}
const T=k=>en?EN[k]:{other:"Anderes Netzwerk …",none:"Keine Netzwerke gefunden",wait:"Bitte warten …"}[k];
let mode="hub";function tab(m){mode=m;$("t-hub").classList.toggle("on",m=="hub");$("t-man").classList.toggle("on",m=="man");$("p-hub").hidden=m!="hub";$("p-man").hidden=m!="man";}
$("t-hub").onclick=()=>tab("hub");$("t-man").onclick=()=>tab("man");
$("showpw").onchange=e=>$("pass").type=e.target.checked?"text":"password";
function pick(){const v=$("ssidsel").value;$("ssid").hidden=v!="";if(v!="")$("ssid").value=v;else $("ssid").focus();}
$("ssidsel").onchange=pick;
async function scan(){try{const r=await fetch("/scan");const j=await r.json();const s=$("ssidsel");s.innerHTML="";
for(const n of j.networks){const o=document.createElement("option");o.value=n;o.textContent=n;s.appendChild(o);}
const o=document.createElement("option");o.value="";o.textContent=j.networks.length?T("other"):T("none");s.appendChild(o);pick();}catch(e){}}
$("rescan").onclick=scan;scan();
function show(t,err){const m=$("msg");m.textContent=t;m.className=err?"err":"";m.style.display="block";}
async function poll(){try{const r=await fetch("/status");const j=await r.json();show(j.message+(j.code?" "+j.code:""),j.state=="failed");
$("forcewrap").hidden=!j.unreachable;if(j.state=="joining"||j.state=="pairing"||j.state=="approve"||j.state=="checking")setTimeout(poll,1000);}
catch(e){setTimeout(poll,2000);}}
$("f").onsubmit=async e=>{e.preventDefault();const p=new URLSearchParams(new FormData($("f")));
if(mode=="hub"){p.delete("url");p.delete("url2");p.delete("key");}else{p.delete("code");p.set("hub",$("hub2").value);}
show(T("wait"));try{const r=await fetch("/setup",{method:"POST",headers:{"Content-Type":"application/x-www-form-urlencoded"},body:p.toString()});
const j=await r.json();if(!r.ok&&j.message){show(j.message,true);const f=j.field=="code"?"code":j.field=="hub"?(mode=="hub"?"hub":"hub2"):j.field=="wifi"?"ssid":j.field;if($(f))$(f).focus();return;}
show(j.message);poll();}catch(err){show(T("wait"));setTimeout(poll,1500);}};
</script></body></html>)HTML";
}

}  // namespace owui
