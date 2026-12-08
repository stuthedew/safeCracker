// Render the SVG drawings to PNG at 2x for phones.
// Run from the repository root: node docs/breadboard/render.js
const { chromium } = require('playwright');
const path = require('path');
const fs = require('fs');
(async () => {
  const dir = __dirname;
  const browser = await chromium.launch();
  for (const name of ['layout', 'stage1', 'stage2', 'stage3']) {
    const svg = fs.readFileSync(path.join(dir, name + '.svg'), 'utf8');
    const w = parseInt(svg.match(/width="(\d+)"/)[1]);
    const h = parseInt(svg.match(/height="(\d+)"/)[1]);
    const page = await browser.newPage({ viewport: { width: w, height: h }, deviceScaleFactor: 2 });
    await page.setContent(`<html><body style="margin:0">${svg}</body></html>`);
    await page.screenshot({ path: path.join(dir, name + '.png'), clip: { x: 0, y: 0, width: w, height: h } });
    await page.close();
  }
  await browser.close();
})();
