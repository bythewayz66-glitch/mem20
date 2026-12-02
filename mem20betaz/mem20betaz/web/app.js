const $=(s)=>document.querySelector(s); const state={base:localStorage.getItem('betaz_api_base')||''}; $('#api-base').value=state.base; const base=()=>state.base.trim().replace(/\/$/,'');
async function api(path,opts={}){const r=await fetch(base()+path,{headers:{'Content-Type':'application/json'},...opts}); const d=await r.json().catch(()=>({})); if(!r.ok) throw new Error(d.error||r.statusText); return d;}
function toast(m){const t=$('#toast'); t.textContent=m; t.hidden=false; setTimeout(()=>t.hidden=true,2200);}
function stat(k,v){return `<div class="stat"><div class="k">${k}</div><div class="v">${v}</div></div>`;}
function renderPeers(peers){$('#peers').innerHTML=Object.entries(peers||{}).map(([k,p])=>`<div class="card"><h3>${k} <span class="${p&&p.ok?'ok':'bad'}">${p&&p.ok?'ok':'err'}</span></h3><p>${JSON.stringify(p,null,2)}</p></div>`).join('');}
async function runStatus(){try{const d=await api('/api/status',{method:'POST',body:'{}'}); renderPeers(d.peers); const ok=Object.values(d.peers||{}).filter(p=>p&&p.ok).length; $('#stats').innerHTML=stat('peers',`${ok}/6`)+stat('runs',d.stored.runs)+stat('findings',d.stored.findings)+stat('failing',d.stored.failing);}catch(e){toast(String(e));}}
async function runDoctor(){try{const d=await api('/api/doctor'); $('#doctor').hidden=false; $('#doctor').textContent=JSON.stringify(d,null,2);}catch(e){toast(String(e));}}
async function runProbe(){try{const t=$('#probe-target').value.trim()||'all'; const d=await api('/api/probe',{method:'POST',body:JSON.stringify({target:t})}); $('#probe').textContent=JSON.stringify(d,null,2); runStatus();}catch(e){toast(String(e));}}
async function runReport(){try{const d=await api('/api/report'); $('#report').textContent=JSON.stringify(d,null,2);}catch(e){toast(String(e));}}
async function runFailing(){try{const d=await api('/api/failing'); $('#report').textContent=JSON.stringify(d,null,2);}catch(e){toast(String(e));}}
async function loadFindings(){try{const d=await api('/api/findings'); $('#findings').innerHTML=(d.findings||[]).map(f=>`<li>${f.probe_id} [${f.status}] ${f.observed}</li>`).reverse().join('');}catch(e){}}
$('#api-save').onclick=()=>{state.base=$('#api-base').value.trim(); localStorage.setItem('betaz_api_base',state.base); runStatus();};
$('#run-probe').onclick=runProbe; $('#run-doctor').onclick=runDoctor; $('#run-report').onclick=runReport; $('#run-failing').onclick=runFailing; $('#refresh-findings').onclick=loadFindings;
runStatus(); loadFindings();
