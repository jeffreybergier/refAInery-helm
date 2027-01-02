import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { homedir } from 'node:os';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { services } from './services.mjs';
import { pixels } from './evidence.mjs';

const fragmentPattern=/^#\/[a-zA-Z0-9._~/-]*(?:\?[a-zA-Z]+=[a-z0-9_-]+(?:&[a-zA-Z]+=[a-z0-9_-]+)*)?$/;

async function pw(...args) {
  const {stdout} = await promisify(execFile)(join(homedir(),'.local/bin/pw'),args,
    {timeout:15000, maxBuffer:16*1024*1024});
  return JSON.parse(stdout);
}
const snapshot = `(() => {
  const frame = document.querySelector('#helm-frame');
  const field = document.querySelector('.ime');
  const rect = field?.getBoundingClientRect();
  const aim = document.getElementById('helm-aim');
  return {...JSON.parse(frame?.dataset.state || '{"labels":[],"controls":[],"panes":[]}'),
    title:document.title, url:location.origin + location.pathname, status:document.querySelector('#status')?.textContent,
    trusted:aim?.dataset.trusted === 'true', point:aim?.dataset.click, step:aim?.dataset.step,
    dpr:devicePixelRatio, browser:navigator.userAgent,
    editor:field ? {value:field.value, type:field.type, focused:document.activeElement===field,
      selection:field.value.slice(field.selectionStart,field.selectionEnd),
      scrollable:field.scrollHeight>field.clientHeight, x:rect.x,y:rect.y,w:rect.width,h:rect.height} : null};
})()`;

export const match = (s, pattern, type='labels') => s[type].findLast(l => l.screen === s.leaf &&
  l.y+l.h > 0 && l.y < s.height && (typeof pattern === 'string' ? l.text === pattern : pattern.test(l.text)));

class Browser {
  constructor(tab, url) { this.tab = tab; this.url = url; this.seq = 0; this.log = []; }
  read(expression) { return pw('evaljs',this.tab,expression); }
  async state() {
    const s = await this.read(snapshot);
    assert.equal(s.url,this.url,'test tab left fixture origin');
    return s;
  }
  async wait(predicate, description, timeout=14000) {
    const deadline = Date.now()+timeout;
    let s;
    do {
      s = await this.state();
      if (s.frame && !s.moving && await predicate(s)) {
        this.log.push({time:Date.now(), check:description, frame:s.frame, title:s.title});
        return s;
      }
      await delay(80);
    } while (Date.now() < deadline);
    throw Error(`Timeout: ${description} on ${s.title} (${s.status}); ${s.labels.map(l=>l.text).join(' | ').slice(-450)}`);
  }
  label(text) { return this.wait(s=>match(s,text), `painted ${text}`); }
  home() { return this.wait(s=>s.leaf===0 && match(s,'Sync Status','controls'), 'interactive HELM Home'); }
  async raw(args) {
    // Same-document fragment navigation; no evaluation of input code in the page.
    const step = String(++this.seq);
    const s = await this.state();
    await pw('goto',this.tab,this.url+'#'+new URLSearchParams({...args,step}));
    return this.wait(next => next.step === step && next.frame >= s.frame, `browser input ${Object.keys(args).join('/')}`);
  }
  async at(x,y,{double=false, denyClipboard=false} = {}) {
    x = Math.floor(x); y = Math.floor(y);
    await this.raw({x,y,denyClipboard});
    await pw('click',this.tab,'--selector','#helm-aim');
    if (double) await pw('click',this.tab,'--selector','#helm-aim');
    await this.wait(s=>s.trusted && s.point === `${x},${y}`,`trusted canvas click ${x},${y}`);
  }
  documentCalls() {
    return this.read("JSON.parse(document.getElementById('helm-aim').dataset.documentCalls)");
  }
  drag(x,y,dx,dy) { return this.raw({x,y,drag:`${dx},${dy}`}); }
  async click(text) {
    const s = await this.wait(s=>match(s,text,'controls') || match(s,text), `target ${text}`);
    const l = match(s,text,'controls') || match(s,text);
    assert.ok(!l.disabled, `${text} disabled`);
    await this.at(l.x+l.w/2,l.y+l.h/2);
  }
  async press(key) {
    await this.state(); await pw('press',this.tab,key);
    this.log.push({time:Date.now(), key});
  }
  async fill(value) {
    await this.wait(s=>s.editor?.focused,'focused native editor');
    const {content} = await pw('snapshot',this.tab,'--selector','.ime','--all');
    const id = content?.match(/\[(e[\w-]+)\]$/)?.[1];
    assert.ok(id, 'pw did not find the native text field');
    await pw('fill',this.tab,id,value);
    return this.wait(s=>s.editor?.value === value,'native edit');
  }
  async edit() {
    await this.press('Tab');
    return this.wait(s=>s.editor?.focused,'native composer');
  }
  async fragment() { return (await this.read('({hash:location.hash})')).hash; }
  async follow(fragment) {
    assert.match(fragment,/^#\//);
    await pw('goto',this.tab,this.url+fragment);
  }
  async fresh(fragment,verify) {
    assert.match(fragment,fragmentPattern);
    const tab=String((await pw('open',this.url+fragment)).tabId);
    try { await verify(new Browser(tab,this.url)); }
    finally { await pw('close',tab); }
  }
  async reload(fragment='') {
    if (fragment) assert.match(fragment,fragmentPattern);
    // Explicit full navigation even if the current URL has a test fragment.
    await this.state();
    await pw('goto',this.tab,'about:blank');
    await pw('goto',this.tab,this.url+fragment);
    if (!fragment) await this.home();
  }
  async open(name) {
    await this.click('MESS');
    await this.click('All Chats');
    await this.click(name);
    return this.wait(s=>s.title === name && s.leaf === 3,`open ${name}`);
  }
  async capture() {
    // One browser task: a redraw cannot separate the PNG from its metadata.
    const {state,data} = await this.read(`({state:${snapshot},data:document.getElementById('helm-frame').toDataURL()})`);
    assert.equal(state.url,this.url);
    assert.ok(data.startsWith('data:image/png;base64,'));
    return {state, png:Buffer.from(data.split(',')[1],'base64')};
  }
  async wheel(delta) {
    const s = await this.state(), p = s.panes.find(p=>p.screen===s.leaf);
    return this.raw({x:p.x+Math.floor(p.width/2),y:p.top+Math.floor(p.height/2),wheel:delta});
  }
  async resize(width,height) {
    await this.raw(height === undefined ? {width} : {width,height});
    return this.wait(s=>s.width===width && (height === undefined || s.height===height),
      height === undefined ? `logical width ${width}` : `logical viewport ${width}x${height}`);
  }
  async emojiInk(rect) {
    const ink = await this.read(`(() => {
      const c=document.getElementById('helm-frame'), s=JSON.parse(c.dataset.state);
      const r=${JSON.stringify(rect)}, width=Math.round(r.w*s.ratio), height=Math.round(r.h*s.ratio);
      const d=c.getContext('2d').getImageData(Math.round(r.x*s.ratio),Math.round(r.y*s.ratio),width,height).data;
      let top=height, bottom=-1, yellow=0, dark=0;
      for(let i=0;i<d.length;i+=4) {
        if(d[i]>210 && d[i+1]>145 && d[i+2]<95) {
          const y=Math.floor(i/4/width); top=Math.min(top,y); bottom=Math.max(bottom,y); yellow++;
        } else if(d[i]<80 && d[i+1]<75 && d[i+2]<70) dark++;
      }
      return {top,bottom,height,yellow,dark};
    })()`);
    this.log.push({time:Date.now(),rect,ink});
    return ink;
  }
  async count(rgb, rect) {
    const {n} = await this.read(`(() => {
      const c=document.getElementById('helm-frame'), s=JSON.parse(c.dataset.state);
      const r=${JSON.stringify(rect || null)} || {x:0,y:0,w:s.width,h:s.height};
      const data=c.getContext('2d').getImageData(...[r.x,r.y,r.w,r.h].map(n=>Math.round(n*s.ratio))).data;
      return {n:(${pixels.toString()})(data,${JSON.stringify(rgb)})};
    })()`);
    this.log.push({time:Date.now(),rect,rgb,pixels:n});
    return n;
  }
}

export async function withBrowser(fn, options) {
  const fixture = await services(options);
  let tab;
  try {
    tab = String((await pw('open',fixture.url)).tabId);
    const driver = new Browser(tab,fixture.url);
    await driver.home();
    return await fn({driver,fixture});
  } finally {
    try { if (tab) await pw('close',tab); } finally { await fixture.close(); }
  }
}
