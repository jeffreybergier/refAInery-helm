import assert from 'node:assert/strict';
import { writeFile } from 'node:fs/promises';
import { join } from 'node:path';

export function validate(cases, known) {
  assert.ok(cases.length, 'no matching scenarios');
  const ids = new Set();
  for (const c of cases) {
    assert.match(c.id, /^HELM-(MESS|FLOOR|UI)-\d{3}$/);
    assert.ok(!ids.has(c.id), `duplicate ${c.id}`);
    ids.add(c.id);
    assert.ok(c.title && typeof c.run === 'function' && c.requirements.length);
    for (const uid of c.requirements) assert.ok(known.has(uid), `unknown requirement ${uid}`);
  }
}

export function oneEffect(events, text, reconcile = false) {
  const sends = events.filter(e => e.kind === 'send' && e.text === text);
  assert.equal(sends.length, 1, `POST count for ${text}`);
  const {op} = sends[0];
  assert.ok(op);
  const effects = events.filter(e => e.kind === 'effect' && e.op === op);
  assert.equal(effects.length, 1, `provider effect count for ${op}`);
  if (reconcile) assert.ok(events.some((e,i) => e.kind === 'lookup' && e.op === op && i > events.indexOf(effects[0])),
    `missing post-acceptance lookup for ${op}`);
  return sends[0];
}

// Self-contained so the driver can run this against the browser's actual RGBA readback.
export function pixels(bytes, rgb, tolerance = 4) {
  let n = 0;
  for (let i = 0; i < bytes.length; i += 4) {
    if (bytes[i+3] > 240 && Math.abs(bytes[i] - rgb[0]) <= tolerance &&
        Math.abs(bytes[i+1] - rgb[1]) <= tolerance && Math.abs(bytes[i+2] - rgb[2]) <= tolerance) ++n;
  }
  return n;
}

export const json = (dir, file, value) => writeFile(join(dir, file), JSON.stringify(value, null, 2) + '\n');
const escape = s => String(s).replace(/[\x00-\x08\x0b\x0c\x0e-\x1f]/g, '').replace(/[&<>"']/g,
  c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&apos;'})[c]);
export async function report(dir, cases, environment) {
  const failed = cases.filter(c => c.status === 'failed').length;
  const skipped = cases.filter(c => c.status === 'not-run').length;
  await json(dir, 'environment.json', environment);
  await json(dir, 'results.json', {platform:environment.platform, cases});
  const rows = cases.map(c => `<tr><td>${c.id}<br>${escape(c.title)}</td><td>${escape(c.requirements.join(', '))}</td>` +
    `<td>${escape(c.status)} (${c.ms} ms)<pre>${escape(c.error || '')}</pre></td>` +
    `<td>${(c.files || []).map(f => `<a href="${c.id}/${encodeURIComponent(f)}">${escape(f)}</a>`).join('<br>')}</td></tr>`);
  await writeFile(join(dir, 'report.html'), `<!doctype html><meta charset="utf-8"><title>HELM system tests</title>
<style>body{font:16px system-ui;margin:2rem}td{vertical-align:top;padding:.75rem;border-top:1px solid #aaa}pre{white-space:pre-wrap}</style>
<h1>HELM · ${escape(environment.platform)}</h1><p>${cases.length-failed-skipped} passed · ${failed} failed · ${skipped} not run.
Synthetic services only. No iOS or manual acceptance implied. <a href="environment.json">Environment</a></p>
<table><tr><th>Scenario</th><th>Partial evidence for</th><th>Result</th><th>Evidence</th></tr>${rows.join('')}</table>`);
  const xml = cases.map(c => `<testcase classname="HELM.${escape(environment.platform)}" name="${c.id} ${escape(c.title)}" time="${c.ms/1000}">` +
    (c.status === 'failed' ? `<failure>${escape(c.error)}</failure>` : c.status === 'not-run' ? '<skipped/>' : '') + '</testcase>');
  await writeFile(join(dir,'junit.xml'), `<testsuite name="HELM" tests="${cases.length}" failures="${failed}" skipped="${skipped}">${xml.join('')}</testsuite>\n`);
}
