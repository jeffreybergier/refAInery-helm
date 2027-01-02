import { withBrowser } from './browser.mjs';
import { floorSample } from './floor-sample.mjs';

// Keep the disposable listener alive for interactive review; withBrowser owns cleanup.
const stopped = new Promise(resolve => {
  process.once('SIGINT', resolve);
  process.once('SIGTERM', resolve);
});
await withBrowser(async ({driver}) => {
  await driver.click('FLOOR'); await driver.click('Managed Sessions');
  await driver.label('Restore offline drafts after a cold start');
  console.log(`FLOOR sample in tab ${driver.tab}. Static data; Ctrl+C closes the preview.`);
  await stopped;
}, {floor:floorSample()});
