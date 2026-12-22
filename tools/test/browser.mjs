// Drives the real controller page in headless Chromium (phone emulation,
// real touch events) against the simulator, and saves a screenshot of every
// view to tools/sim/build/web-shots/.
//
// Needs Playwright, which is deliberately not a dependency of this repo:
//   PLAYWRIGHT_MODULE=/path/to/node_modules/playwright/index.mjs node tools/test/browser.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import { Client, ROOT, Sim, T, http, sleep } from './lib.mjs';

const { chromium } = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const OUT = path.join(ROOT, 'tools', 'sim', 'build', 'web-shots');
fs.mkdirSync(OUT, { recursive: true });
const ok = assert.ok;
const eq = assert.equal;

const PHONE = {
  viewport: { width: 390, height: 664 },  // iPhone-sized, with browser chrome taken off
  deviceScaleFactor: 2,
  isMobile: true,
  hasTouch: true,
  userAgent: 'Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Mobile/15E148',  // captive pop-up: no "Safari/"
};

const browser = await chromium.launch();
const errors = [];

async function newPhone(sim, opts = {}) {
  const context = await browser.newContext({ ...PHONE, ...opts });
  const page = await context.newPage();
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => m.type() === 'error' && !/WebSocket|ERR_|Failed to load/.test(m.text()) && errors.push(m.text()));
  await page.addInitScript(() => {
    window.__sent = [];
    const orig = WebSocket.prototype.send;
    WebSocket.prototype.send = function (d) {
      window.__sent.push(Array.from(new Uint8Array(d.buffer || d)));
      return orig.call(this, d);
    };
  });
  const cdp = await context.newCDPSession(page);
  const touch = (type, pts) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: pts.map(([x, y]) => ({ x, y, id: 1 })) });
  const phone = {
    context, page,
    shot: (name) => page.screenshot({ path: path.join(OUT, name + '.png') }),
    view: () => page.evaluate(() => document.querySelector('.view.on').id),
    waitView: (id, timeout = 8000) => page.waitForSelector('#' + id + '.on', { timeout }),
    sent: (type) => page.evaluate((t) => window.__sent.filter((m) => m[0] === t), type),
    async swipe(x1, y1, x2, y2, steps = 5) {
      await touch('touchStart', [[x1, y1]]);
      for (let i = 1; i <= steps; i++) {
        await touch('touchMove', [[x1 + ((x2 - x1) * i) / steps, y1 + ((y2 - y1) * i) / steps]]);
        await sleep(8);
      }
      await touch('touchEnd', []);
    },
    async path(points) {
      await touch('touchStart', [points[0]]);
      for (const p of points.slice(1)) {
        await touch('touchMove', [p]);
        await sleep(8);
      }
      await touch('touchEnd', []);
    },
    async tap(x, y) {
      await touch('touchStart', [[x, y]]);
      await sleep(30);
      await touch('touchEnd', []);
    },
  };
  await page.goto(`http://127.0.0.1:${sim.port}/`);
  return phone;
}

const steps = [];
const step = (name, fn) => steps.push({ name, fn });

step('lobby, voting, steering pad, results', async () => {
  const sim = await Sim.start(['--speed', '3']);
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  eq(await ph.page.textContent('#name'), 'RED');
  await sleep(400);  // colour fades in
  eq(await ph.page.evaluate(() => getComputedStyle(document.getElementById('bar')).backgroundColor), 'rgb(255, 30, 30)');
  ok(await ph.page.isVisible('#tip'), 'pop-up browser tip shown for a captive-portal user agent');
  await ph.shot('01_lobby');

  // Two more players (raw clients) so the lobby shows votes.
  const a = await Client.open(sim.port);
  const b = await Client.open(sim.port);
  await a.wait(T.S_WELCOME);
  await b.wait(T.S_WELCOME);
  a.send([T.C_VOTE, 2]);
  await ph.page.tap('.game[data-g="0"]');
  await ph.page.waitForSelector('.game[data-g="0"].mine');
  ok(await a.until(() => a.state.votes[0] === 1), 'page vote reached the console');
  await ph.shot('02_lobby_voted');
  b.send([T.C_VOTE, 0]);
  await ph.waitView('v-pad');
  await sleep(700);
  await ph.shot('03_pad_snake');

  // Swipes in all four directions, anywhere on the pad, without lifting between two of them.
  const box = await ph.page.locator('#pad').boundingBox();
  const cx = box.x + box.width / 2, cy = box.y + box.height / 2;
  await ph.page.evaluate(() => (window.__sent.length = 0));
  await ph.swipe(cx - 100, cy + 150, cx - 100, cy + 60);  // up, bottom-left corner
  await sleep(150);
  await ph.swipe(cx + 20, cy - 80, cx + 110, cy - 70);  // right
  await sleep(150);
  await ph.path([[cx, cy], [cx, cy + 40], [cx - 40, cy + 45]]);  // down then left in one stroke
  await sleep(150);
  assert.deepEqual((await ph.sent(2)).map((m) => m[1]), [0, 1, 2, 3], 'swipes -> up, right, down, left');
  // Taps near the edges steer too.
  await ph.page.evaluate(() => (window.__sent.length = 0));
  await ph.tap(cx, box.y + 30);
  await sleep(160);
  await ph.tap(box.x + box.width - 25, cy);
  await sleep(160);
  await ph.tap(cx, box.y + box.height - 30);
  await sleep(160);
  await ph.tap(box.x + 25, cy);
  await sleep(160);
  assert.deepEqual((await ph.sent(2)).map((m) => m[1]), [0, 1, 2, 3], 'edge taps -> up, right, down, left');
  // Keyboard, for desktop browsers.
  await ph.page.keyboard.press('ArrowUp');
  eq((await ph.sent(2)).pop()[1], 0);

  // Let it crash at some point and catch the dead state.
  await ph.page.waitForFunction(() => document.getElementById('pad').className === 'dead', null, { timeout: 60000 }).catch(() => {});
  await ph.shot('04_pad_crashed');

  // Results (only shown if somebody scored; steer the raw clients a bit so someone eats).
  await sim.cmd('btn sw1');
  await sleep(500);
  await ph.shot('05_after_game_' + (await ph.view()).slice(2));
  await sim.stop();
  await ph.context.close();
});

step('results screen', async () => {
  const sim = await Sim.start(['--speed', '20']);
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  const a = await Client.open(sim.port);
  await a.wait(T.S_WELCOME);
  let got = false;
  for (let attempt = 0; attempt < 4 && !got; attempt++) {
    await ph.waitView('v-lobby', 20000);
    a.send([T.C_VOTE, 2]);
    await ph.page.tap('.game[data-g="2"]');
    await ph.waitView('v-pad');
    got = await ph.waitView('v-results', 40000).then(() => true, () => false);
  }
  ok(got, 'results view reached');
  await ph.shot('06_results');
  await sim.stop();
  await ph.context.close();
});

step('tron pad', async () => {
  const sim = await Sim.start();
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  await ph.page.tap('.game[data-g="2"]');
  await ph.waitView('v-pad');
  await sleep(1300);
  await ph.shot('07_pad_tron_countdown');
  await sim.stop();
  await ph.context.close();
});

step('paint: draw by touch, palette, bigger view, landscape', async () => {
  const sim = await Sim.start();
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  const a = await Client.open(sim.port);
  await a.wait(T.S_WELCOME);
  a.send([T.C_VOTE, 1]);
  await ph.page.tap('.game[data-g="1"]');
  await ph.waitView('v-paint');
  await sleep(300);
  const box = await ph.page.locator('#cv').boundingBox();
  const cell = box.width / 64;
  ok(cell >= 5, 'cells are at least 5 px: ' + cell);
  const at = (x, y) => [box.x + (x + 0.5) * cell, box.y + (y + 0.5) * cell];
  // A diagonal drag from (10,5) to (30,25) in the player's own colour (red = palette 2).
  a.pixels.length = 0;
  await ph.path([at(10, 5), at(15, 10), at(22, 17), at(30, 25)]);
  ok(await a.until(() => a.pixels.length >= 21, 3000), 'stroke arrived at another client: ' + a.pixels.length);
  ok(a.pixels.every(([x, y, c]) => c === 2 && x - y === 5 && x >= 10 && x <= 30), 'stroke is the diagonal, gap-free');
  eq(new Set(a.pixels.map((p) => p[0])).size, 21, 'every cell of the line was drawn');
  // Pick yellow, draw a horizontal line.
  await ph.page.tap('#pal button[data-c="4"]');
  a.pixels.length = 0;
  await ph.path([at(40, 8), at(55, 8)]);
  ok(await a.until(() => a.pixels.length >= 16, 3000));
  ok(a.pixels.every(([x, y, c]) => c === 4 && y === 8));
  // Another player draws: it shows up on the phone.
  const m = [T.C_PIX, 12];
  for (let k = 0; k < 12; k++) m.push(20 + k, 28, 6);
  a.send(m);
  await sleep(300);
  await ph.shot('08_paint');
  // "Bigger": rotated view, drawing still lands where the finger is.
  await ph.page.tap('#rotBtn');
  await sleep(200);
  const rb = await ph.page.locator('#cv').boundingBox();
  const rc = rb.width / 32;
  ok(rc > cell, 'rotated cells are bigger: ' + rc + ' vs ' + cell);
  const rat = (x, y) => [rb.x + (31 - y + 0.5) * rc, rb.y + (x + 0.5) * rc];  // wall (x,y) -> screen
  a.pixels.length = 0;
  await ph.path([rat(5, 20), rat(5, 30)]);
  ok(await a.until(() => a.pixels.length >= 11, 3000));
  ok(a.pixels.every(([x, y]) => x === 5 && y >= 20 && y <= 30), 'rotated stroke maps to the right wall pixels');
  await ph.shot('09_paint_bigger');
  // Run out of ink.
  for (let row = 0; row < 12; row++) await ph.path([rat(8 + row, 0), rat(8 + row, 31)]);
  await sleep(100);
  await ph.shot('10_paint_out_of_ink');
  await ph.page.tap('#rotBtn');
  // Landscape phone.
  await ph.page.setViewportSize({ width: 760, height: 360 });
  await sleep(300);
  await ph.shot('11_paint_landscape');
  await ph.page.setViewportSize(PHONE.viewport);
  // Leave vote: with 2 players both must agree.
  await ph.page.tap('#exitBtn2');
  ok(await a.until(() => a.state.exitVotes === 1));
  a.send([T.C_EXIT, 1]);
  await ph.waitView('v-lobby');
  await sim.stop();
  await ph.context.close();
});

step('sleep / drop / reconnect keeps the seat', async () => {
  const sim = await Sim.start();
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  const a = await Client.open(sim.port);
  await a.wait(T.S_WELCOME);
  eq(a.welcome.slot, 1);
  // Wi-Fi drops.
  await ph.context.setOffline(true);
  await ph.page.evaluate(() => window.dispatchEvent(new Event('offline')));
  await ph.waitView('v-connect', 15000);
  ok(await a.until(() => a.state.n === 1, 15000), 'console noticed the phone is gone');
  await sleep(2500);
  await ph.shot('12_reconnecting');
  eq(await ph.page.textContent('#cTitle'), 'Reconnecting\u2026');
  // ...and comes back: same player.
  await ph.context.setOffline(false);
  await ph.waitView('v-lobby', 8000);
  eq(await ph.page.textContent('#name'), 'RED');
  ok(await a.until(() => a.state.n === 2 && a.state.online === 3));
  // Reload (the captive pop-up being reopened): token in storage keeps the seat.
  await ph.page.reload();
  await ph.waitView('v-lobby');
  eq(await ph.page.textContent('#name'), 'RED');
  // Second tab on the same phone takes over; the first says so and can take it back.
  const page2 = await ph.context.newPage();
  await page2.goto(`http://127.0.0.1:${sim.port}/`);
  await page2.waitForSelector('#v-lobby.on');
  eq(await page2.textContent('#name'), 'RED');
  await ph.waitView('v-replaced');
  await ph.shot('13_replaced');
  await ph.page.tap('#takeBtn');
  await ph.waitView('v-lobby');
  await page2.waitForSelector('#v-replaced.on');
  eq((await sim.stats()).online, 2);
  await sim.stop();
  await ph.context.close();
});

step('console full', async () => {
  const sim = await Sim.start(['--speed', '10']);
  const cs = [];
  for (let i = 0; i < 8; i++) {
    const c = await Client.open(sim.port);
    await c.wait(T.S_WELCOME);
    cs.push(c);
  }
  const ph = await newPhone(sim);
  await ph.waitView('v-full');
  await sleep(300);
  await ph.shot('14_full');
  cs[5].close();
  await ph.waitView('v-lobby', 8000);  // promoted once the seat's 20 s hold (2 s here) runs out
  eq(await ph.page.textContent('#name'), 'CYAN');
  await ph.shot('15_lobby_cyan_8_players');
  await sim.stop();
  await ph.context.close();
});

step('help and "stay connected" (captive portal release)', async () => {
  const sim = await Sim.start();
  const ph = await newPhone(sim);
  await ph.waitView('v-lobby');
  eq((await http(sim.port, { path: '/generate_204', host: 'connectivitycheck.gstatic.com' })).status, 302);
  await ph.page.tap('#helpBtn');
  await sleep(200);
  await ph.shot('16_help');
  await Promise.all([ph.page.waitForURL(/127\.0\.0\.1:\d+\/$/), ph.page.tap('#stayBtn')]);
  await ph.page.waitForSelector('#help.on');
  eq(await ph.page.textContent('#hTitle'), 'You are set');
  await sleep(200);
  await ph.shot('17_released');
  eq((await http(sim.port, { path: '/generate_204', host: 'connectivitycheck.gstatic.com' })).status, 204);
  await ph.page.tap('#helpClose');
  await ph.waitView('v-lobby');
  eq(await ph.page.textContent('#name'), 'RED');
  await sim.stop();
  await ph.context.close();
});

step('small and large screens, white player (dark text on light bar)', async () => {
  const sim = await Sim.start();
  const cs = [];
  for (let i = 0; i < 7; i++) {
    const c = await Client.open(sim.port);
    await c.wait(T.S_WELCOME);
    cs.push(c);
  }
  const small = await newPhone(sim, { viewport: { width: 320, height: 480 }, userAgent: 'Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Mobile Safari/537.36' });
  await small.waitView('v-lobby');
  eq(await small.page.textContent('#name'), 'WHITE');
  ok(!(await small.page.isVisible('#tip')), 'no pop-up tip in a normal browser');
  await small.shot('18_lobby_small_white');
  cs[0].send([T.C_VOTE, 1]);
  for (const c of cs) c.send([T.C_VOTE, 1]);
  await small.page.tap('.game[data-g="1"]');
  await small.waitView('v-paint');
  await sleep(300);
  await small.shot('19_paint_small');
  await small.page.setViewportSize({ width: 430, height: 860 });
  await sleep(300);
  await small.shot('20_paint_tall');
  await sim.cmd('btn enc');  // encoder push: next game (tron)
  await small.waitView('v-pad');
  await small.page.setViewportSize({ width: 320, height: 480 });
  await sleep(400);
  await small.shot('21_pad_small');
  await sim.stop();
  await small.context.close();
});

let failed = 0;
const filter = process.argv[2];
for (const s of steps) {
  if (filter && !s.name.includes(filter)) continue;
  const t0 = Date.now();
  try {
    await s.fn();
    console.log(`ok    ${s.name} (${Date.now() - t0} ms)`);
  } catch (e) {
    failed++;
    console.log(`FAIL  ${s.name}\n      ${String(e.stack || e).split('\n').slice(0, 8).join('\n      ')}`);
  }
}
await browser.close();
if (errors.length) {
  failed++;
  console.log('page errors:\n  ' + errors.join('\n  '));
}
console.log(failed ? `\n${failed} failure(s)` : `\nall browser checks passed; screenshots in ${path.relative(ROOT, OUT)}/`);
process.exit(failed ? 1 : 0);
