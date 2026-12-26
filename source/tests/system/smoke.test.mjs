// Opt-in: exercises the built test binary. Run before developing scenarios.
import test from 'node:test';
import assert from 'node:assert/strict';
import { withBrowser } from './browser.mjs';

test('a trusted canvas click changes the painted screen and a real frame is readable', {timeout:30000}, async () => {
  await withBrowser(async ({driver}) => {
    await driver.wait(s => s.labels.some(l => l.text === 'PLANT CONTROL'), 'home');
    await driver.click('MESS');
    const screen = await driver.wait(s => s.title === 'MESS' && s.labels.some(l => l.text === 'Fixture LINE'), 'MESS list');
    assert.equal(screen.trusted, true);
    const {state,png} = await driver.capture();
    assert.equal(state.title,'MESS');
    assert.ok(png.length > 1000);
  });
});
