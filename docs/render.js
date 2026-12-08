// Render docs/<name>.svg to docs/<name>.png with the local playwright chromium.
// Run from any directory with playwright-core installed (npm i playwright-core),
// with Chromium from `npx playwright install chromium`:
//   node /path/to/repo/docs/render.js [wiring wiring-phase1 step_a step_c]
// CHROMIUM=/path/to/chrome overrides the browser.
const fs = require('fs');
const path = require('path');
const { chromium } = require(require.resolve('playwright-core', { paths: [process.cwd()] }));

(async () => {
  const names = process.argv.slice(2).length ? process.argv.slice(2) : ['wiring', 'wiring-phase1', 'step_a', 'step_c'];
  const browser = await chromium.launch({
    executablePath: process.env.CHROMIUM || undefined,
    args: ['--no-sandbox'],
  });
  for (const name of names) {
    const svg = path.join(__dirname, `${name}.svg`);
    const head = fs.readFileSync(svg, 'utf8').slice(0, 400);
    const width = Number(head.match(/width="(\d+)"/)[1]);
    const height = Number(head.match(/height="(\d+)"/)[1]);
    const page = await browser.newPage({ viewport: { width, height }, deviceScaleFactor: 2 });
    await page.goto(`file://${svg}`);
    await page.screenshot({ path: path.join(__dirname, `${name}.png`) });
    await page.close();
  }
  await browser.close();
})();
