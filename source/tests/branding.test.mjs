import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';

const read = path => readFileSync(new URL(`../../${path}`, import.meta.url), 'utf8');

test('HELM uses the product name on browser and iOS launch surfaces', () => {
  const html = read('source/web/index.html');
  assert.match(html, /<title>refAInery<\/title>/);
  assert.match(html, /<canvas [^>]*aria-label="refAInery"/);
  const ios = read('scripts/build_ios_preview.py');
  assert.match(ios, /^NAME = 'refAInery'$/m);
  assert.match(ios, /'CFBundleDisplayName': NAME/);
  assert.match(ios, /BUNDLE_ID = 'test\.refainery\.foundry'/, 'preserve installed identity');
  for (const file of ['source/iOS/account.m', 'source/shared/views.h']) {
    assert.ok(read(file).includes('"HELM"'), file);
  }
});

test('retired branding stays out of application copy', () => {
  for (const file of ['source/web/index.html', 'source/web/boot.js', 'source/shared/views.h',
    'source/shared/main.c', 'source/iOS/account.m', 'source/shared/sync_ui.h']) {
    assert.doesNotMatch(read(file), /\bFoundry\b|plant control|refAInery Lab/i, file);
  }
});
