// Fictional FLOOR data, using the same typed cards and statistics shape as the client API.
import { reading } from '../../../scripts/synthetic-hub.mjs';
const iso = ms => new Date(ms).toISOString();
export function sampleCards(s, query) {
  const tier = Number(query.get('tier') || 2), first = Date.parse(s.digest.firstActivity);
  const cards = [], rich = query.get('format')==='doc-v1';
  function add(level, fraction, kind, title, text, context, failed=false) {
    if (level > tier) return;
    const markdown = ['call','result'].includes(kind) ? '\x60\x60\x60\n'+text+'\n\x60\x60\x60' : text;
    cards.push({kind,title,context,failed,line:Math.round(fraction*100)+1,
      timestamp:iso(first + (s.modified-first)*fraction),body:[rich ? {format:'document',document:reading(markdown)} : {format:'plain',text}]});
  }
  add(1,0,s.managed ? 'goal':'prompt',s.managed ? 'Submitted goal':'User prompt',s.promptPreview);
  if (s.managed?.requestId === 'request-demo-0' && s.managed.isRoot) {
    add(2,.08,'answer','Agent reply','I’ll start with two drafts and a clean restart. One room will use the Japanese keyboard.');
    add(3,.12,'spawn','Agent spawned','Trace the first write after reconnecting.','Reproduce the lost draft · researcher');
    add(4,.16,'thinking','Thinking','Check the saved revision before changing how the editor restores text.','Engineer');
    add(3,.21,'call','Tool call','{"file":"drafts.c","range":"88–162"}','read');
    add(3,.24,'result','Tool result','Saved revisions are scoped to the active room. The restore path reads the previous room before switching.','read');
    add(2,.38,'report','Agent returned','Reproduced it. The draft is on disk, but the editor opens the wrong revision.','Researcher · complete');
    add(2,.54,'prompt','User prompt','Does this also happen offline?');
    add(2,.63,'answer','Agent reply','Yes. I changed the order so the room is selected before we restore its draft.');
    add(3,.76,'call','Tool call','make test-drafts','bash');
    add(3,.79,'result','Tool failed','Quota test: missing simulated storage limit. No live storage was modified.','bash',true);
  }
  const finished = s.job && s.job.status !== 'running';
  add(finished ? 1 : 2,1,finished ? 'report':'answer',finished ? 'Goal report':'Agent reply',s.answerPreview,
    finished ? s.job.status : undefined,['blocked','failed','interrupted'].includes(s.job?.status));
  const cursor = `${cards.length}.101.${s.key.slice(-43)}.${String(tier).padStart(43,'0')}`;
  const after = query.get('after');
  const live=!query.has('tip');
  return {entries:after===cursor ? [] : cards.reverse(),cursor,nextOffset:null,
    ...(s.managed ? {canReply:live && !!finished} : {followup:live ? 'idle' : null}),
    ...(after && {reset:after!==cursor,deltaMore:false})};
}

function sampleUsage(n) {
  const input = n*380, output = n*146, cacheRead = n*720, cacheWrite = n*64;
  const values = {input,output,cacheRead,cacheWrite,totalTokens:input+output+cacheRead+cacheWrite,cost:n*.024};
  return {records:n,metrics:Object.fromEntries(Object.entries(values).map(([k,value])=>[k,{value,recorded:n}]))};
}
export function sampleStats(s, sessions) {
  const children = s.managed?.isRoot ? [...sessions.values()].filter(c => c.managed?.runId===s.managed.runId && c!==s) : [];
  const first = Date.parse(s.digest.firstActivity);
  const delegations = children.map(c=>({title:c.title,startMs:Date.parse(c.digest.firstActivity),
    endMs:c.managed.status==='running' ? null : Math.min(c.modified,s.modified)}));
  function summary(n) {
    const last = n===1 ? s.modified : Math.max(s.modified,...children.map(c=>c.modified));
    const spanMs = last-first, widthMs = Math.ceil((spanMs+1)/16);
    const buckets = [1,3,5,2,0,4,7,3,6,1,2,5,2,4,1,2].map((v,i)=>({responses:v*n,toolCalls:(v*(i%3+1)+i%2)*n,
      toolErrors:i===12 ? 1 : 0,compactions:i===8 ? 1 : 0,subagentSpawns:0,subagentReturns:0}));
    for (const d of delegations) {
      buckets[Math.floor((d.startMs-first)/widthMs)].subagentSpawns++;
      if (d.endMs) buckets[Math.floor((d.endMs-first)/widthMs)].subagentReturns++;
    }
    const assistantResponses = buckets.reduce((a,b)=>a+b.responses,0), toolCalls=buckets.reduce((a,b)=>a+b.toolCalls,0);
    const usage = sampleUsage(assistantResponses);
    return {firstActivity:iso(first),lastActivity:iso(last),spanMs,assistantResponses,toolCalls,usage,
      activity:{widthMs,buckets,delegations},byModel:[{provider:'sample',model:'Sample Mini',usage}],
      byTool:[{name:'read',calls:toolCalls-24*n},{name:'edit',calls:16*n},{name:'bash',calls:8*n}]};
  }
  const data = summary(1);
  if (children.length) data.rollup = {...summary(1+children.length),missing:0,agents:[s,...children].map(c=>({
    id:c.managed.agentId,key:c.key,title:c.title,agent:c.managed.kind,depth:c.managed.depth,usage:data.usage}))};
  return data;
}
