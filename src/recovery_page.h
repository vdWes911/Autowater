#pragma once

// Built into the firmware, so there is always a way to upload the web pages:
// after the first firmware update, or if a filesystem update fails.
// Served at /recovery, and at / when the web pages are missing.
static const char RECOVERY_PAGE[] =
"<!DOCTYPE html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width'>"
"<title>Watering recovery</title>"
"<style>body{max-width:420px;margin:auto;padding:20px;font:16px system-ui;background:#1b353f;color:#fff}"
"input,button,select{display:block;width:100%;box-sizing:border-box;padding:12px;margin:8px 0 16px;font:inherit}</style>"
"<h1>Watering recovery</h1><p id=m>Loading</p>"
"<form id=s hidden><label>Password<input id=p type=password minlength=8 required></label><button>Sign in</button></form>"
"<form id=u hidden><label>What to update<select id=t><option value=spiffs>Web pages (spiffs.bin)"
"<option value=app>Firmware (firmware.bin)</select></label><input id=f type=file accept=.bin required>"
"<button id=b>Upload</button></form>"
"<script>"
"const H={'X-Autowater':1},show=(t,e)=>{m.textContent=t;s.hidden=e!=s;u.hidden=e!=u};"
"async function go(){const r=await fetch('/api/status');"
"if(r.ok)return show('Upload a file to finish updating or to repair the web pages.',u);"
"show((await r.json()).setup?'Choose a password, at least 8 characters.':'Sign in to continue.',s)}"
"s.onsubmit=async e=>{e.preventDefault();"
"const r=await fetch('/api/login',{method:'POST',headers:H,body:JSON.stringify({password:p.value,remember:true})});"
"r.ok?go():m.textContent=await r.text()};"
"u.onsubmit=e=>{e.preventDefault();const x=new XMLHttpRequest;x.open('POST','/api/ota?type='+t.value);"
"x.setRequestHeader('X-Autowater',1);b.disabled=true;"
"x.upload.onprogress=e=>m.textContent='Uploading '+Math.round(e.loaded/e.total*100)+'%. Keep this page open.';"
"x.onload=()=>{b.disabled=false;if(x.status!=200)return m.textContent=x.responseText;"
"show('Done. Restarting, this page will reload.');setTimeout(()=>location='/',9000)};"
"x.onerror=()=>{b.disabled=false;m.textContent='The upload was interrupted. Try again.'};x.send(f.files[0])};"
"go().catch(()=>m.textContent='Can\\'t reach the controller. Reload to try again.')"
"</script>";
