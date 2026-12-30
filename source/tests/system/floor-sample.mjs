import { sampleCards, sampleStats } from './sample-cards.mjs';

// Opt-in design review data only. No access to coordinator state or Pi history.
// Minutes since submission and last activity are deliberately independent.
const importTasks = ['CSV', 'TSV', 'JSON', 'XML', 'SQLite', 'ZIP', 'Legacy text', 'Clipboard', 'Camera', 'Mail',
  'Network share', 'Local folder', 'Cloud archive', 'Barcode', 'PDF', 'Spreadsheet', 'Backup'].map(name => `Verify ${name} import`);
const goals = [
  ['running', 36, 4, ['Reproduce the lost draft', 'Check the storage quota', 'Trace the last successful write', 'Verify the recovery path'], 'Restore offline drafts after a cold start', 'Keep unsent text when switching rooms, including Japanese input. Reopen the client without a connection and compare both drafts.', 'The second draft is back. Checking what happens when storage fills up.'],
  ['blocked', 95, 17, ['Estimate monthly storage'], 'Choose a retention policy for field recordings', 'Estimate storage for one month of interviews. Do not delete the originals.', 'Keeping both formats takes 38 GB. Should the recorder keep the WAV originals after export?'],
  ['completed', 180, 102, ['Check the date boundary', 'Replay the daylight saving transition'], 'Fix the midnight shift handoff', 'Check shifts that cross midnight in two time zones. Leave completed timesheets alone.', 'Both shifts now appear on their start date. Existing timesheets are unchanged.'],
  ['cancelled', 310, 260, [], 'Try a two-column inventory view', 'Compare narrow and wide layouts using the parts catalogue.', 'Stopped before changing the default layout.'],
  ['failed', 560, 490, ['Verify archive signatures', 'Compare cached headers', 'Check the SDK checksum'], 'Rebuild the simulator image from an empty cache', 'Use a fresh cache and verify the artifact before installation.', 'The archive checksum did not match. No image was installed.'],
  ['completed', 810, 8, importTasks, 'Audit every import path before retiring the old catalogue', 'Compare the old and new catalogue using isolated copies. Include missing labels, duplicate rows and partial transfers.', 'All importers agree on 412 records. The old catalogue is still available.'],
  ['interrupted', 1490, 1420, ['Inspect the export checkpoint'], 'Resume an interrupted photo export', 'Check the last durable checkpoint before copying any more files.', 'The worker stopped during verification. Two batches remain unchecked.'],
  ['completed', 2130, 1860, ['ひらがなの検索', 'カタカナの検索', '漢字の読み順', '英数字の混在', '濁点の正規化'], '日本語の検索結果と並び順を確認する', 'Compare kana, kanji and mixed Latin product names in the search results.', 'かな・漢字・英数字の検索結果を確認しました。'],
  ['cancelled', 2960, 2790, ['Locate the toolchain archive', 'Check for a newer image'], 'Rebuild the simulator image from an empty cache', 'First attempt using the archived toolchain. Stop if a newer image is available.', 'Superseded by the clean build.'],
  ['completed', 4590, 4510, ['Restore an empty directory'], 'Document backup recovery', 'Restore a small archive into an empty directory. Record the steps and the expected file count.', 'All 28 files were restored and verified.'],
  ['completed', 7300, 7040, ['Collect phone traces', 'Collect tablet traces', 'Compare idle wakeups'], 'Compare battery use during background sync on a narrow phone and a tablet', 'Replay the same itinerary on both devices without sending notifications.', 'The tablet stayed idle between changes. The phone woke twice for thumbnails.'],
  ['blocked', 10820, 9870, ['Identify conflicting invoice codes'], 'Reconcile duplicate supplier codes', 'Find duplicate codes without merging records automatically.', 'Two suppliers share the same code. Which record should own the old invoices?'],
  ['completed', 22500, 22300, [], 'Label printer margins', 'Print a calibration sheet with 2 mm margins.', 'The left and right edges now line up.'],
];
const standalone = [
  [12, 2, 'Why is the preview blurry at 2×?', 'The image was scaled twice. Compare the backing size with the logical size.'],
  [105, 64, 'Compare two build logs', 'The second build reused a cached header.'],
  [420, 390, '週末の献立メモ', '土曜日はカレー、日曜日は焼き魚。'],
  [3400, 23, 'Explain the old catalogue format', 'The first column is a stable key, not a row number.'],
  [18600, 18460, 'Sketch a keyboard-only workflow', 'Tab selects the next field. Return adds a line.'],
];
const iso = time => new Date(time).toISOString();
const keyOf = n => n.toString(16).padStart(64, '0');

export function floorSample(now = Date.now()) {
  const ago = minutes => now - minutes * 60000;
  const byKey = new Map();
  const requests = [{id:'request-waiting', title:'Check the overnight archive after the current run',
    status:'queued', rootAgent:'planner', priority:'background', runId:null, cancelRequested:false}];
  function add(title, promptPreview, answerPreview, start, modified, unread, managed = null, job) {
    const key = keyOf(byKey.size + 1);
    byKey.set(key, {key, title, modified, unread, managed, job, promptPreview, answerPreview,
      readAt:unread ? null : iso(modified), digest:{firstActivity:iso(start), lastActivity:iso(modified)}});
    return key;
  }
  goals.forEach(([status, age, last, tasks, title, brief, report], i) => {
    const count = tasks.length;
    const requestId = `request-demo-${i}`, runId = `run-demo-${i}`;
    const rootAgent = i % 3 ? 'planner' : 'engineer';
    const priority = i % 4 === 3 ? 'background' : 'user-initiated';
    const job = {status, rootAgent, priority, receivedAt:iso(ago(age)), updatedAt:iso(ago(last)), cancelRequested:false};
    if (status === 'running') requests.push({id:requestId, title, runId, rootAgent, priority, status, cancelRequested:false});
    const checklist = tasks === importTasks ? tasks.map((format, n) =>
      `${n+1}. ${format}: compare the number of accepted rows, rejected records and preserved annotations. Include an example of any mismatch.`).join('\n') : '';
    const objective = [title, brief, checklist, 'Report what was checked, what changed and anything still waiting for a decision.']
      .filter(Boolean).join('\n\n');
    const run = {objective:objective.slice(0,240), agent:rootAgent, spawned:count, done:0, failed:0, blocked:0, interrupted:0, active:0};
    const outcome = {completed:'complete', cancelled:'interrupted'}[status] ?? status;
    const root = add(title, objective, report, ago(age), ago(last), [1,4,7].includes(i), {
      requestId, runId, agentId:'agent-001', kind:rootAgent, status:outcome, isRoot:true, parentKey:null, depth:0, run,
    }, job);
    let first;
    for (let j = 0; j < count; j++) {
      const task = tasks[j];
      const nested = i === 0 && j === 2; // Also exercise a second level of delegation.
      const state = j === count - 1 ? outcome : 'complete';
      run[{complete:'done',running:'active'}[state] ?? state]++;
      const reply = i === 0 ? [
        'Confirmed on a cold start. Both drafts are intact after selecting the room first.',
        'The quota warning now appears before a draft can be overwritten.',
        'The last write succeeded. It was the restore that picked the wrong room.',
        'Both rooms recovered offline. I’m checking the Japanese keyboard after reconnecting.'
      ][j] : state === 'complete' ? `${task}: checks passed.` : report;
      const key = add(task, `${task}\n\n${brief}`, reply,
        ago(i === 0 ? [32,16,30,10][j] : age-j-1), ago(i === 0 ? [22,6,26,1][j] : last+j), i === 0 && j === 3, {
          requestId, runId, agentId:`agent-${String(j+2).padStart(3,'0')}`, kind:j % 2 ? 'reviewer' : 'researcher',
          title:task, status:state, isRoot:false, parentKey:nested ? first : root, depth:nested ? 2 : 1,
        }, job);
      first ??= key;
    }
  });
  for (const [age,last,title,answer] of standalone) add(title,title,answer,ago(age),ago(last),last < 30);
  const rows = [...byKey.values()].sort((a,b) => b.modified - a.modified).map(session => ({session,revision:session.key}));
  return (method, input) => {
    if (method === 'floor.sessionSnapshot') return {result:{rows,requests}};
    if (method==='floor.requestState') {
      const job=requests.find(r=>r.id===input.id);
      const running=job?.status==='running';
      return job ? {result:{...job,canSteer:running,canWrapUp:running,steering:[],timeBound:'unbound'}} : {status:404};
    }
    const s = byKey.get(input?.key);
    if (method !== 'floor.sessionOperation' || !s) return {status:404};
    if (input.op === 'statistics') return {result:sampleStats(s, byKey)};
    if (input.op === 'detail') return {result:sampleCards(s, new URLSearchParams(input.query))};
    return {status:403};
  };
}
