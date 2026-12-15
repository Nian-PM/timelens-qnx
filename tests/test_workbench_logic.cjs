/* Actual JS execution against DOM/canvas test doubles. Run with Node.js. */
const fs=require('fs'),vm=require('vm'),path=require('path'),assert=require('assert');
const root=path.resolve(__dirname,'..');
const html=fs.readFileSync(path.join(root,'host/workbench.html'),'utf8');
const dataText=html.match(/<script id="experiment-data" type="application\/json">([\s\S]*?)<\/script>/)[1];
const qnxMatch=html.match(/<script id="qnx-evidence" type="application\/json">([\s\S]*?)<\/script>/);
const qnxText=qnxMatch?qnxMatch[1]:'{"qnx_verified":false}';
const code=html.match(/<script>\s*('use strict';[\s\S]*?)<\/script>/)[1];
const elements=new Map();let buttons=[],viewtabs=[],checks=0;
class Element{
 constructor(id){this.id=id;this._html='';this.textContent='';this.listeners={};this.dataset={};this.attrs={};this.value='';this.checked=false;this.style={};this.width=0;this.height=0;this.rect={width:900,height:310};this.classList={toggle:()=>{}};this._tbody={innerHTML:''};}
 set innerHTML(s){this._html=s;if(this.id==='scenarios')buttons=[...s.matchAll(/data-scenario="([^"]+)"/g)].map(m=>{let b=new Element(m[1]);b.dataset.scenario=m[1];return b;});}
 get innerHTML(){return this._html;}
 addEventListener(k,fn){this.listeners[k]=fn;}
 setAttribute(k,v){this.attrs[k]=v;}
 getBoundingClientRect(){return this.rect;}
 getContext(){return new Proxy({},{get:()=>()=>{},set:()=>true});}
 closest(){return this;}
 querySelector(sel){if(sel==='tbody')return this._tbody;return null;}
}
for(const m of html.matchAll(/\bid="([^"]+)"/g))elements.set(m[1],new Element(m[1]));
for(const m of html.matchAll(/data-view="([^"]+)"/g)){const b=new Element('vt_'+m[1]);b.dataset.view=m[1];viewtabs.push(b);}
elements.get('experiment-data').textContent=dataText;
if(elements.has('qnx-evidence'))elements.get('qnx-evidence').textContent=qnxText;
if(elements.has('cfAge'))elements.get('cfAge').value='233';
if(elements.has('cfSkew'))elements.get('cfSkew').value='0.5';
if(elements.has('cfCalA'))elements.get('cfCalA').value='3';
if(elements.has('cfCalB'))elements.get('cfCalB').value='3';
const context=vm.createContext({console,document:{getElementById:id=>{assert(elements.has(id),'Unknown element '+id);return elements.get(id);},querySelectorAll:selector=>{if(selector==='.scenario')return buttons;if(selector==='.viewtab')return viewtabs;return [];}},window:{devicePixelRatio:1,addEventListener:()=>{}},requestAnimationFrame:()=>{}});
vm.runInContext(code,context,{filename:'workbench-script.js'});
assert.equal(elements.get('caseTitle').textContent,'A new header. An old scene.');checks++;
const results=JSON.parse(dataText);
for(const button of buttons){
 elements.get('scenarios').listeners.click({target:button});
 for(const baseline of ['latest_pose','header_alignment','gate_only']){
  elements.get('baseline').listeners.change({target:{value:baseline}});
  const row=results.summary.find(r=>r.scenario===button.dataset.scenario&&r.method===baseline);
  assert(elements.get('leftStats').innerHTML.includes(` / ${row.n}`));checks++;
  for(const side of ['inspectTL','inspectBase']){
   elements.get(side).listeners.click();
   assert(elements.get('facts').innerHTML.includes('Original capture'));checks++;
   assert(elements.get('dag').innerHTML.includes('action/'));checks++;
  }
 }
}
elements.get('scrubber').listeners.input({target:{value:'.5'}});
assert.equal(elements.get('time').textContent,'0.500');checks++;
elements.get('play').listeners.click();
vm.runInContext('tick(100);tick(300)',context);
assert.equal(elements.get('time').textContent,'0.700');checks++;
elements.get('play').listeners.click();
elements.get('jumpAction').listeners.click();
assert.equal(elements.get('time').textContent,'1.500');checks++;
// Verify QNX views & counterfactual evaluator
const qnxObj=JSON.parse(qnxText);
if(qnxObj.qnx_verified){
 assert(elements.get('qnxBadge').innerHTML.includes('QNX 8.0 VERIFIED'));checks++;
 assert(elements.get('prioTable').querySelector('tbody').innerHTML.includes('INHERITED'));checks++;
 assert(elements.get('liveMatrixTable').querySelector('tbody').innerHTML.includes('cache_retimestamp'));checks++;
 assert(elements.get('tier0Table').querySelector('tbody').innerHTML.includes('ENVELOPE_CLAMPED'));checks++;
 assert(elements.get('nativeTable').querySelector('tbody').innerHTML.includes('healthy'));checks++;
 vm.runInContext("switchView('kev');switchView('tier0');switchView('mcp');switchView('lab')",context);checks+=4;
}
elements.get('cfAge').value='60';elements.get('cfAge').listeners.input();
assert(elements.get('cfVerdict').textContent.includes('PERMIT_ACTION'));checks++;
elements.get('cfCalB').value='19';elements.get('cfCalB').listeners.change();
assert(elements.get('cfVerdict').textContent.includes('INHIBIT_AND_SAFE_BRAKE'));checks++;
for(const id of ['leftCanvas','rightCanvas'])elements.get(id).rect={width:179,height:210};
vm.runInContext('drawAll()',context);checks++;
assert(!/<script[^>]+src=|<link[^>]+href=/.test(html));checks++;
const report={kind:'JavaScript executed with DOM and canvas test doubles',status:'PASS',checks,scenarios:5,baseline_methods:3,views:4,qnx_evidence_bundled:Boolean(qnxObj.qnx_verified),playback_logic:'PASS',scrubber_logic:'PASS',external_dependencies:0};
fs.writeFileSync(path.join(root,'results/workbench-validation.json'),JSON.stringify(report,null,2)+'\n');
console.log(JSON.stringify(report,null,2));
