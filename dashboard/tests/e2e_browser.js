// The dashboard in a browser against the firmware simulator: settings, Manual
// mode, an automatic run on the simulated wheel pack, labels, registers, and
// the finished run read back from its copy on Runs.
//   node dashboard/tests/e2e_browser.js [shots folder] [color scheme] [device scale]
// Needs Node's playwright package and a built simulator. Starts the dashboard itself.
// SIM_ARGS adds simulator options, for example SIM_ARGS="--angle-src 1". --noise 0.09 keeps the
// Start noise check from failing by chance (firmware/README.md, `--noise`).
const { chromium } = require('playwright');
const { spawn } = require('child_process');
const fs = require('fs'), os = require('os'), path = require('path');
const SHOTS = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'sc-shots-'));
const SCHEME = process.argv[3] || 'dark';
const DPR = Number(process.argv[4] || 1);
const PORT = 8000 + Math.floor(Math.random() * 900);
const URL = `http://127.0.0.1:${PORT}/`;
const out = (n) => path.join(SHOTS, `${n}.png`);
let failPage = null;  // for a screenshot when a step fails
(async () => {
  fs.mkdirSync(SHOTS, {recursive: true});
  const runs = fs.mkdtempSync(path.join(os.tmpdir(), 'sc-runs-'));
  const app = spawn('python3', ['-m', 'safecracker_dashboard', '--sim', '--sim-speed', '20', `--sim-args=--wheel-pack --noise 0.09 ${process.env.SIM_ARGS || ''}`.trim(),
    '--runs', runs, '--no-browser', '--ui-port', String(PORT)], {cwd: path.join(__dirname, '..'), stdio: 'ignore'});
  process.on('exit', () => app.kill());
  for (let i = 0; i < 100; i++) { try { await fetch(URL); break; } catch (e) { await new Promise(r => setTimeout(r, 200)); } }
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, deviceScaleFactor: DPR, colorScheme: SCHEME});
  const p = await ctx.newPage();
  failPage = p;
  const errs = [];
  p.on('console', m => { if (m.type() === 'error') errs.push(m.text().slice(0, 200)); });
  p.on('pageerror', e => errs.push('pageerror ' + e.message.slice(0, 200)));
  await p.goto(URL); await p.waitForTimeout(3000);
  const state = async () => (await p.locator('.sc-state-name').first().textContent()).trim();
  const waitState = async (s, ms = 15000) => { const t0 = Date.now(); while (Date.now() - t0 < ms) { if (await state() === s) return; await p.waitForTimeout(100); } throw new Error('state ' + s + ' not reached, at ' + await state()); };
  const btn = (t) => p.locator('ix-button:visible').filter({has: p.locator(`:scope > div:text-is("${t}")`)}).first();
  const tab = (t) => p.locator('.sc-tab', {hasText: t}).first();
  const slug = (t) => 'f-' + t.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '');
  // Typed again when the field lost keys: a redraw of the field while typing can drop some.
  const typeIn = async (label, text) => {
    const f = p.locator(`ix-input.${slug(label)}:visible`).first().locator('input');
    for (let i = 0; i < 3; i++) {
      await f.click(); await f.press('Control+a'); await f.type(String(text));
      if (await f.inputValue() === String(text)) break;
    }
    await f.press('Tab');
  };
  const stallTag = () => p.locator('text=Stall detection off').first().isVisible();
  const waitTag = async (on, ms = 20000) => { const t0 = Date.now(); while (Date.now() - t0 < ms) { if (await stallTag() === on) return; await p.waitForTimeout(100); } throw new Error('stall tag not ' + (on ? 'shown' : 'hidden')); };
  // The angle source through the restart banner, then back through Settings (firmware PR #107)
  const restartSteps = async () => {
    if (await state() !== 'Ready') { await btn('Reset').click(); await waitState('Ready'); }
    await tab('Console').click();
    await typeIn('Line', '{"t":"cmd","op":"set","k":"angle_src","v":1}'); await p.locator('ix-input.f-line input').press('Enter');
    await p.waitForTimeout(800);
    await p.screenshot({path: out('13-restart-banner')});
    await btn('Restart now').click(); await waitTag(true); await waitState('Ready');
    await tab('Settings').click(); await p.waitForTimeout(500);
    await p.screenshot({path: out('14-angle-steps'), fullPage: true});
    await p.locator('ix-select.f-source').click(); await p.waitForTimeout(300);
    await p.locator('ix-select-item:visible', {hasText: 'Angle sensor'}).first().click(); await p.waitForTimeout(300);
    await btn('Use it and restart the robot').click(); await waitTag(false); await waitState('Ready');
    const grad = await p.locator('tr[data-k="grad"]:visible').first().textContent();
    console.log('grad after two restarts:', grad.trim());
    if (!/100/.test(grad)) throw new Error('run value grad not sent again after the restart');
    await p.screenshot({path: out('14b-angle-sensor'), fullPage: true});
  };
  // Resume and End run (firmware PR #123): Stopped with a run in progress
  const panel = (text) => p.locator('.sc-panel', {hasText: text}).first();
  const endRun = async (shot) => {
    await btn('End run…').click(); await p.waitForTimeout(600);
    const dialog = p.locator('.q-dialog');
    if (!(await dialog.isVisible())) throw new Error('no confirmation before End run');
    if (shot) await p.screenshot({path: out(shot)});
    await dialog.locator('ix-button', {hasText: 'Keep run'}).click(); await p.waitForTimeout(600);
    if (await dialog.isVisible()) throw new Error('Keep run did not close the confirmation');
    await btn('Reset').click(); await p.waitForTimeout(600);  // in Production mode Reset is End run: it asks too
    await dialog.locator('ix-button', {hasText: 'End run'}).click();
    await waitState('Ready', 15000);
  };
  const resumeSteps = async () => {
    await panel('the run is in progress on the robot').waitFor({timeout: 10000});
    await p.screenshot({path: out('09-stopped-run')});
    await btn('Resume').click(); await waitState('Running', 20000);
    await p.waitForTimeout(3000);
    await p.keyboard.press('Escape'); await waitState('Stopped', 10000);
    // A restart leaves the robot in Stopped with the run in progress.
    await tab('Console').click();
    await typeIn('Line', '{"t":"cmd","op":"restart"}'); await p.locator('ix-input.f-line input').press('Enter');
    await p.waitForTimeout(3000); await waitState('Stopped', 20000);
    await tab('Run').click();
    await panel('the run is in progress on the robot').waitFor({timeout: 10000});
    await btn('Resume').click();
    await p.locator('text=after a robot restart').first().waitFor({timeout: 30000});
    await waitState('Running', 15000);
    await p.waitForTimeout(1500);
    await p.screenshot({path: out('10-resumed'), fullPage: true});
    // The dial position set in a Manual session, which leaves the run in progress.
    await p.keyboard.press('Escape'); await waitState('Stopped', 10000);
    await p.locator('ix-select.f-mode').click(); await p.waitForTimeout(300);
    await p.locator('ix-select-item:visible', {hasText: 'Manual'}).first().click(); await p.waitForTimeout(600);
    await panel('this Manual session leaves it so').waitFor({timeout: 10000});
    await btn('Reset').click(); await waitState('Ready');
    await btn('Start').click(); await waitState('Running');
    await tab('Manual').click(); await p.waitForTimeout(300);
    await btn('Set zero').click(); await p.waitForTimeout(500);
    await p.screenshot({path: out('11-manual-in-run')});
    await btn('Resume the run').click();
    const resumed = () => p.locator('.sc-kv > div', {hasText: /^Resumed$/}).count();
    const t0 = Date.now(); while (await resumed() < 3 && Date.now() - t0 < 30000) await p.waitForTimeout(200);
    if (await resumed() < 3) throw new Error('the resume after the Manual session is not in the run facts');
    await waitState('Running', 15000);
    const facts = (await panel('Run folder').textContent()).replace(/\s+/g, ' ');
    console.log('resumed:', facts.match(/Resumed.*?(?=Stored on the robot|Load cell|$)/)?.[0]);
    await p.keyboard.press('Escape'); await waitState('Stopped', 10000);
    await endRun('12-end-run');
  };
  // Format run storage asks first (firmware PR #116)
  const formatSteps = async () => {
    await tab('Settings').click(); await p.waitForTimeout(500);
    await btn('Format run storage').click(); await p.waitForTimeout(600);
    const dialog = p.locator('.q-dialog');
    if (!(await dialog.isVisible())) throw new Error('no confirmation before Format');
    await p.screenshot({path: out('15-format-confirm')});
    await dialog.locator('ix-button', {hasText: 'Cancel'}).click(); await p.waitForTimeout(600);
    if (await dialog.isVisible()) throw new Error('Cancel did not close the confirmation');
    await btn('Format run storage').click(); await p.waitForTimeout(600);
    await dialog.locator('ix-button', {hasText: 'Format run storage'}).click();
    await p.locator('text=Run storage formatted').first().waitFor({timeout: 10000});
    const now = await p.locator('.sc-sub', {hasText: 'formatted at this start'}).first().textContent();
    console.log('storage:', now.trim());
    await p.screenshot({path: out('16-format-done'), fullPage: true});
  };
  console.log('state', await state());
  await waitState('Ready');
  await p.screenshot({path: out('01-run-ready')});
  // Run settings through the table and the editor
  await tab('Run').click();
  await p.locator('tr[data-k="grad"]').first().click(); await p.waitForTimeout(300);
  await typeIn('New value', '100'); await btn('Set').click(); await p.waitForTimeout(500);
  // the rest through the console
  await tab('Console').click();
  const lines = [['n_read',1],['cr_mid_mnum',9000],['cr_span_mnum',6000],['rd_stop_unm',2000],['feed_mnps',1000]];
  for (const [k,v] of lines) { await typeIn('Line', `{"t":"cmd","op":"set","k":"${k}","v":${v}}`); await p.locator('ix-input.f-line input').press('Enter'); await p.waitForTimeout(200); }
  await p.waitForTimeout(500);
  await p.screenshot({path: out('02-console')});
  // Manual mode in one action: Stop, the mode change, Reset and Start
  await tab('Manual').click(); await p.waitForTimeout(300);
  await p.screenshot({path: out('03a-manual-start')});
  await btn('Start Manual mode').click(); await waitState('Running', 20000);
  if (await btn('Start Manual mode').isVisible()) throw new Error('Start Manual mode still shown in Manual mode');
  await btn('Set zero').click(); await p.waitForTimeout(500);
  await typeIn('Number', '15'); await btn('Go').click(); await p.waitForTimeout(2500);
  await typeIn('Toward number', '22'); await btn('Read').click(); await p.waitForTimeout(4000);
  console.log('read result:', (await p.locator('.sc-sub', {hasText: 'Ended'}).first().textContent().catch(() => 'none')));
  const hold = btn('Higher numbers'); const bb = await hold.boundingBox();
  await p.mouse.move(bb.x + 10, bb.y + 10); await p.mouse.down(); await p.waitForTimeout(600); await p.mouse.up(); await p.waitForTimeout(800);
  console.log('readout', await p.locator('.sc-readout').textContent());
  await p.screenshot({path: out('03-manual')});
  // The Manual cycles (firmware PR #168): the wheel pack opens on 35-80-53, reads 5.5 and 12.5 with
  // every wheel on 50, and counts 3 wheels.
  const cyclePanel = (h) => p.locator('.sc-panel:visible').filter({has: p.locator(`h2:text-is("${h}")`)}).last();
  const wheelField = {'Trial combination': (k) => `f-${['first', 'second', 'third', 'fourth'][k - 1]}-number`, 'Contact points': (k) => `f-park-wheel-${k}-at`};
  const wheelIn = async (panel, k, v) => { const f = cyclePanel(panel).locator(`ix-input.${wheelField[panel](k)}`).first().locator('input'); await f.click(); await f.press('Control+a'); await f.type(String(v)); await f.press('Tab'); await p.waitForTimeout(200); };
  const cycleDone = async (panel, re, ms = 120000) => { const t0 = Date.now(); while (Date.now() - t0 < ms) { const t = await cyclePanel(panel).locator('.sc-sub').last().textContent(); if (re.test(t)) return t; await p.waitForTimeout(250); } throw new Error(panel + ' cycle did not end'); };
  for (const [k, v] of [[1, 35], [2, 80], [3, 53]]) await wheelIn('Trial combination', k, v);
  await btn('Try combination').click();
  console.log('try:', await cycleDone('Trial combination', /opened|Stopped|ended/));
  await wheelIn('Contact points', 1, 50);
  await btn('Read contact points').click();
  console.log('position:', await cycleDone('Contact points', /width|Stopped|ended|rejected/));
  await btn('Count wheels').click();
  console.log('count:', await cycleDone('Wheel count', /wheels\.|count|Stopped|ended/));
  await p.screenshot({path: out('03b-manual-cycles'), fullPage: true});
  await tab('Readings').click(); await p.waitForTimeout(1500);
  await p.screenshot({path: out('04-readings-manual')});
  // Auto run
  await btn('Stop').click(); await waitState('Stopped');
  await p.locator('ix-select.f-mode').click(); await p.waitForTimeout(300);
  await p.locator('ix-select-item:visible', {hasText: 'Auto'}).first().click(); await p.waitForTimeout(600);
  await btn('Reset').click(); await waitState('Ready');
  await tab('Run').click();
  // Start copies the Manual session's run file to the laptop first (copy before Start).
  await btn('Start').click();
  await p.locator('.q-notification', {hasText: /Copied run \d+ to the laptop/}).first().waitFor({timeout: 15000});
  console.log('copy:', (await p.locator('.q-notification', {hasText: 'Copied run'}).first().textContent()).trim());
  await p.waitForTimeout(8000);
  await p.screenshot({path: out('05-run-mid')});
  await waitState('Finished', 480000);  // phases 1 to 8 on the wheel pack: about 60 simulated minutes
  await p.waitForTimeout(1000);
  await p.screenshot({path: out('06-run-done'), fullPage: true});
  await tab('Readings').click(); await p.waitForTimeout(800);
  await p.locator('tr[data-n]').nth(3).click(); await p.waitForTimeout(800);
  await p.keyboard.press('1'); await p.waitForTimeout(500);
  await p.screenshot({path: out('07-readings-run'), fullPage: true});
  await tab('Settings').click(); await p.waitForTimeout(500);
  await btn('Read registers').click(); await p.waitForTimeout(1500);
  await p.screenshot({path: out('08-settings'), fullPage: true});
  // The simulator's hello names its firmware "sim", not a commit, so no release follows it
  const fw = (await p.locator('.sc-panel').filter({has: p.locator('h2:text-is("Firmware")')})
    .locator('.sc-kv > :nth-child(2)').first().textContent()).trim();
  console.log('firmware version:', fw);
  if (fw !== 'sim') throw new Error('Settings shows the firmware version as ' + fw);
  // The run above sent health records: the panel shows the newest
  const health = (await p.locator('.sc-panel').filter({has: p.locator('h2:text-is("Robot health")')})
    .locator('.sc-kv').first().textContent()).trim();
  console.log('health:', health.slice(0, 160));
  if (!/Samples missed\d/.test(health)) throw new Error('Settings shows no health record: ' + health);
  console.log('runs:', (await p.locator('.sc-sub', {hasText: 'copied to the laptop'}).first().textContent()).trim());
  // Esc is Stop, except while typing
  await btn('Reset').click(); await waitState('Ready');
  await btn('Start').click(); await p.waitForTimeout(2000);
  await p.keyboard.press('Escape'); await waitState('Stopped', 10000);
  // Runs: the finished run, copied before that Start, read back from its copy
  await tab('Runs').click(); await p.waitForTimeout(800);
  await p.locator('tr[data-f^="run-2-"]').first().click();
  await p.locator('tr[data-n]:visible').first().waitFor({timeout: 30000});
  await p.locator('tr[data-n]:visible').nth(2).click(); await p.waitForTimeout(800);
  await p.keyboard.press('2'); await p.waitForTimeout(800);
  console.log('stored run:', (await p.locator('.sc-sub', {hasText: 'Tables in'}).first().textContent()).trim());
  await p.screenshot({path: out('09-runs'), fullPage: true});
  if (process.env.E2E_NO_RESTART) await endRun(); else { await resumeSteps(); await restartSteps(); }
  await formatSteps();
  console.log('errors', JSON.stringify(errs));
  if (errs.length) throw new Error('page errors');
  await b.close();
  console.log('PASS, screenshots in', SHOTS);
  process.exit(0);
})().catch(async e => {
  console.error('FAIL', e.message);
  if (failPage) await failPage.screenshot({path: out('fail'), fullPage: true}).catch(() => {});
  process.exit(1);
});
