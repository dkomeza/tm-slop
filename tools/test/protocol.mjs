// Network tests against the simulator build of the real server and game
// code: captive portal, WebSocket protocol, many clients, reconnects, and
// hostile input. Needs only Node 22 (no packages).
//
//   make -C tools/sim && node tools/test/protocol.mjs [filter]
import assert from 'node:assert/strict';
import dgram from 'node:dgram';
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import zlib from 'node:zlib';

import { Client, ROOT, Sim, T, http, sleep } from './lib.mjs';

const filter = process.argv[2];
const tests = [];
const test = (name, fn) => tests.push({ name, fn });
const eq = assert.equal;
const ok = assert.ok;

async function players(sim, n, opts = {}) {
  const list = [];
  for (let i = 0; i < n; i++) {
    const c = await Client.open(sim.port, typeof opts === 'function' ? opts(i) : opts);
    ok(await c.wait(T.S_WELCOME), 'welcome for client ' + i);
    list.push(c);
  }
  return list;
}
async function startGame(cs, game) {
  for (const c of cs) c.send([T.C_VOTE, game]);
  ok(await cs[0].until(() => cs[0].state && cs[0].state.mode === 1 && cs[0].state.game === game, 8000), 'game ' + game + ' started');
}
const pings = async (c, n, gap = 20) => {
  const out = [];
  for (let i = 0; i < n; i++) {
    const ms = await c.ping();
    ok(ms !== null, 'pong arrived');
    out.push(ms);
    await sleep(gap);
  }
  return out.sort((a, b) => a - b);
};

// ---------------------------------------------------------------------------
test('http: serves the embedded page, gzip, identical to web/index.html', async () => {
  const sim = await Sim.start();
  const r = await http(sim.port);
  eq(r.status, 200);
  eq(r.headers['content-encoding'], 'gzip');
  eq(r.headers['cache-control'], 'no-store');
  eq(Number(r.headers['content-length']), r.body.length);
  const html = zlib.gunzipSync(r.body);
  ok(html.equals(fs.readFileSync(path.join(ROOT, 'web', 'index.html'))), 'page matches source (run tools/embed_page.py)');
  const head = await http(sim.port, { method: 'HEAD' });
  eq(head.status, 200);
  eq(head.body.length, 0);
  await sim.stop();
});

test('captive portal: OS probes are redirected until the phone is released', async () => {
  const sim = await Sim.start();
  const portal = `http://127.0.0.1:${sim.port}/`;
  const probes = [
    ['/generate_204', 'connectivitycheck.gstatic.com'],
    ['/gen_204', 'www.google.com'],
    ['/hotspot-detect.html', 'captive.apple.com'],
    ['/library/test/success.html', 'www.apple.com'],
    ['/connecttest.txt', 'www.msftconnecttest.com'],
    ['/ncsi.txt', 'www.msftncsi.com'],
    ['/success.txt', 'detectportal.firefox.com'],
    ['/canonical.html', 'detectportal.firefox.com'],
    ['/', 'example.com'],
    ['/some/deep/page?x=1', 'news.example.org'],
  ];
  for (const [p, host] of probes) {
    const r = await http(sim.port, { path: p, host, localAddress: '127.0.0.2' });
    eq(r.status, 302, p);
    eq(r.headers.location, portal, p);
  }
  eq((await http(sim.port, { path: '/nope' })).status, 404);

  // "Stay connected": this address now passes every probe; others do not.
  const rel = await http(sim.port, { path: '/release', localAddress: '127.0.0.2' });
  eq(rel.status, 302);
  eq(rel.headers.location, portal + '#released');
  eq((await http(sim.port, { path: '/generate_204', host: 'connectivitycheck.gstatic.com', localAddress: '127.0.0.2' })).status, 204);
  const apple = await http(sim.port, { path: '/hotspot-detect.html', host: 'captive.apple.com', localAddress: '127.0.0.2' });
  eq(apple.status, 200);
  ok(apple.body.toString().includes('<TITLE>Success</TITLE>'));
  eq((await http(sim.port, { path: '/connecttest.txt', host: 'www.msftconnecttest.com', localAddress: '127.0.0.2' })).body.toString(), 'Microsoft Connect Test');
  eq((await http(sim.port, { path: '/success.txt', host: 'detectportal.firefox.com', localAddress: '127.0.0.2' })).body.toString(), 'success\n');
  eq((await http(sim.port, { path: '/generate_204', host: 'connectivitycheck.gstatic.com', localAddress: '127.0.0.3' })).status, 302);
  // ...and it can be undone.
  eq((await http(sim.port, { path: '/captive', localAddress: '127.0.0.2' })).status, 302);
  eq((await http(sim.port, { path: '/generate_204', host: 'connectivitycheck.gstatic.com', localAddress: '127.0.0.2' })).status, 302);
  await sim.stop();
});

test('http: malformed and abusive requests are answered or dropped, never fatal', async () => {
  const sim = await Sim.start();
  eq((await http(sim.port, { method: 'POST' })).status, 405);
  eq((await http(sim.port, { raw: 'GARBAGE\r\n\r\n' })).status, 400);
  // Very long target on a foreign host: still just a redirect.
  eq((await http(sim.port, { path: '/' + 'a'.repeat(3000), host: 'x.example' })).status, 302);
  eq((await http(sim.port, { path: '/' + 'a'.repeat(3000) })).status, 404);
  // Header flood.
  const flood = 'GET / HTTP/1.1\r\nHost: a\r\n' + 'X-Junk: ' + 'j'.repeat(150) + '\r\n'.repeat(1) ;
  eq((await http(sim.port, { raw: flood.repeat(1) + ('X-Junk: ' + 'j'.repeat(150) + '\r\n').repeat(60) + '\r\n' })).status, 431);
  // One endless header line.
  const r = await http(sim.port, { raw: 'GET / HTTP/1.1\r\nCookie: ' + 'c'.repeat(20000) });
  ok(r.status === 431 || r.closed, 'endless line rejected');
  // Binary noise.
  for (let i = 0; i < 40; i++) {
    const junk = Buffer.alloc(1 + Math.floor(Math.random() * 600));
    for (let k = 0; k < junk.length; k++) junk[k] = Math.floor(Math.random() * 256);
    await http(sim.port, { raw: junk, timeout: 300 });
  }
  // Upgrade to a wrong path / without a key / wrong version.
  eq((await http(sim.port, { raw: 'GET /nope HTTP/1.1\r\nHost: a\r\nUpgrade: websocket\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nSec-WebSocket-Version: 13\r\n\r\n' })).status, 404);
  eq((await http(sim.port, { raw: 'GET /ws HTTP/1.1\r\nHost: a\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n\r\n' })).status, 426);
  eq((await http(sim.port, { raw: 'GET /ws HTTP/1.1\r\nHost: a\r\nUpgrade: websocket\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nSec-WebSocket-Version: 8\r\n\r\n' })).status, 426);
  eq((await http(sim.port)).status, 200);
  const s = await sim.stats();
  ok(s.selfCheck);
  await sim.stop();
});

test('http: a slow or silent client is timed out and cannot use up the connection table', async () => {
  const sim = await Sim.start();
  const [p] = await players(sim, 1);
  // 30 connections that never send a request. The table has 13 slots.
  const idle = [];
  for (let i = 0; i < 30; i++) {
    const s = net.connect({ port: sim.port, host: '127.0.0.1' });
    s.on('error', () => {});
    idle.push(s);
    await sleep(5);
  }
  // A slowloris: one byte at a time.
  const slow = net.connect({ port: sim.port, host: '127.0.0.1' });
  slow.on('error', () => {});
  let slowClosed = false;
  slow.on('close', () => (slowClosed = true));
  const drip = setInterval(() => !slowClosed && slow.write('X'), 400);
  // Real traffic still gets through while that is going on...
  for (let i = 0; i < 5; i++) eq((await http(sim.port)).status, 200);
  ok((await p.ping()) !== null, 'existing controller unaffected');
  // ...and the server clears them out by itself.
  await sleep(6000);
  clearInterval(drip);
  ok(slowClosed, 'slowloris closed by the request timeout');
  const s = await sim.stats();
  ok(s.conns <= 2, 'idle connections gone, conns=' + s.conns);
  ok(s.evictions > 0 && s.timeouts > 0, 'evictions and timeouts counted');
  ok(!p.closed && (await p.ping()) !== null);
  for (const x of idle) x.destroy();
  await sim.stop();
});

test('ws: hello gives a seat, a colour and a state', async () => {
  const sim = await Sim.start();
  const c = await Client.open(sim.port);
  ok(await c.wait(T.S_WELCOME));
  eq(c.welcome.slot, 0);
  eq(c.welcome.max, 8);
  assert.deepEqual(c.welcome.rgb, [255, 30, 30]);
  ok(c.welcome.token !== 0);
  ok(await c.until(() => c.state));
  eq(c.state.len, 20);
  eq(c.state.mode, 0);
  eq(c.state.n, 1);
  eq(c.state.online, 1);
  const ms = await c.ping();
  ok(ms !== null && ms < 100, 'ping ' + ms);
  // WebSocket-level ping gets a pong with the same payload.
  c.send(Buffer.from('abc'), { opcode: 9 });
  ok(await c.until(() => c.gotPong && c.gotPong.toString() === 'abc'));
  await sim.stop();
});

test('ws: 8 seats, the 9th phone queues, and gets in when a seat frees up', async () => {
  const sim = await Sim.start(['--speed', '10']);
  const cs = await players(sim, 8);
  assert.deepEqual(cs.map((c) => c.welcome.slot), [0, 1, 2, 3, 4, 5, 6, 7]);
  eq(new Set(cs.map((c) => c.welcome.token)).size, 8);
  const ninth = await Client.open(sim.port);
  ok(await ninth.wait(T.S_FULL));
  eq(ninth.full, 1);
  const tenth = await Client.open(sim.port);
  ok(await tenth.wait(T.S_FULL));
  eq(tenth.full, 2);
  ok(!ninth.welcome && !tenth.welcome);
  // An 11th socket is over the WebSocket limit: refused at the HTTP level.
  await assert.rejects(Client.open(sim.port), (e) => e.status === 503);
  let s = await sim.stats();
  eq(s.online, 8);
  eq(s.waiting, 2);
  // Seat 3 leaves. Its seat is held for 20 s (2 s at 10x) in case it comes back...
  cs[3].close();
  await sleep(700);
  ok(!ninth.welcome, 'seat still reserved for the phone that dropped');
  // ...then the first in line gets it, and the next one moves up.
  ok(await ninth.wait(T.S_WELCOME, 4000), 'queued phone promoted');
  eq(ninth.welcome.slot, 3);
  ok(await tenth.until(() => tenth.full === 1, 3000));
  s = await sim.stats();
  eq(s.online, 8);
  eq(s.waiting, 1);
  ok(s.selfCheck);
  await sim.stop();
});

test('reconnect: token restores the same player; old socket is told it was replaced', async () => {
  const sim = await Sim.start();
  const [a, b] = await players(sim, 2);
  a.send([T.C_VOTE, 2]);
  // Drop and come back with the token: same seat, same colour.
  const tok = b.welcome.token;
  b.close();
  ok(await a.until(() => a.state.n === 1));
  const b2 = await Client.open(sim.port, { token: tok });
  ok(await b2.wait(T.S_WELCOME));
  eq(b2.welcome.slot, 1);
  eq(b2.welcome.token, tok);
  // A second tab with the same token takes over; the first is told so.
  const b3 = await Client.open(sim.port, { token: tok });
  ok(await b3.wait(T.S_WELCOME));
  eq(b3.welcome.slot, 1);
  ok(await b2.until(() => b2.replaced), 'old connection got REPLACED');
  ok(await b2.waitClosed(4000), 'old connection closed');
  eq(b2.closeCode, 1000);
  // An unknown token is just a new player.
  const c = await Client.open(sim.port, { token: 0xdeadbeef });
  ok(await c.wait(T.S_WELCOME));
  eq(c.welcome.slot, 2);
  // Rapid reconnect storm: always the same seat, nothing leaks.
  let tk = c.welcome.token;
  let cur = c;
  for (let i = 0; i < 40; i++) {
    if (i % 2) cur.close();
    cur = await Client.open(sim.port, { token: tk });
    ok(await cur.wait(T.S_WELCOME), 'storm welcome ' + i);
    eq(cur.welcome.slot, 2);
  }
  await sleep(2000);
  const s = await sim.stats();
  eq(s.online, 3);
  eq(s.ws, 3);
  ok(s.selfCheck);
  await sim.stop();
});

test('reconnect: one player per phone address, even without a token (captive pop-up has no storage)', async () => {
  const sim = await Sim.start(['--per-ip', '1', '--ws-per-ip', '2']);
  const cs = await players(sim, 8, (i) => ({ localAddress: '127.0.0.' + (i + 1) }));
  assert.deepEqual(cs.map((c) => c.welcome.slot), [0, 1, 2, 3, 4, 5, 6, 7]);
  // Phone .3 opens the page again with no token: it gets its own player back
  // rather than a second one, and the stale page is told.
  const again = await Client.open(sim.port, { localAddress: '127.0.0.3' });
  ok(await again.wait(T.S_WELCOME));
  eq(again.welcome.slot, 2);
  eq(again.welcome.token, cs[2].welcome.token);
  ok(await cs[2].until(() => cs[2].replaced));
  // Phone .5 drops off Wi-Fi and returns later, token lost: same seat.
  cs[4].close();
  await sleep(300);
  const back = await Client.open(sim.port, { localAddress: '127.0.0.5' });
  ok(await back.wait(T.S_WELCOME));
  eq(back.welcome.slot, 4);
  // One address cannot hold more than 2 sockets: the oldest is dropped.
  const x1 = await Client.open(sim.port, { localAddress: '127.0.0.9', hello: false });
  const x2 = await Client.open(sim.port, { localAddress: '127.0.0.9', hello: false });
  const x3 = await Client.open(sim.port, { localAddress: '127.0.0.9', hello: false });
  ok(await x1.waitClosed(2000), 'oldest socket of a greedy address dropped');
  ok(!x2.closed && !x3.closed);
  const s = await sim.stats();
  eq(s.online, 8);
  ok(s.selfCheck);
  await sim.stop();
});

test('reconnect: all 8 phones blink off Wi-Fi at once and are back within seconds', async () => {
  const sim = await Sim.start(['--per-ip', '1', '--ws-per-ip', '2']);
  const cs = await players(sim, 8, (i) => ({ localAddress: '127.0.0.' + (i + 1) }));
  await startGame(cs, 0);
  // The old sockets are still open on the console (it has not noticed yet)
  // when all eight come back: 16 sockets wanted, 13 fit, 10 may be
  // WebSockets. The console makes room by replacing each phone's own stale
  // socket, so nobody should need the page's retry loop.
  const t0 = Date.now();
  let retries = 0;
  const back = await Promise.all(cs.map(async (old, i) => {
    for (let attempt = 0; attempt < 12; attempt++) {
      try {
        const c = await Client.open(sim.port, { localAddress: '127.0.0.' + (i + 1), token: old.welcome.token });
        if (await c.wait(T.S_WELCOME, 2000)) return c;
      } catch (e) {
        // refused or dropped: the page would retry too
      }
      retries++;
      await sleep(Math.min(2000, 250 * 2 ** attempt));
    }
    return null;
  }));
  const took = Date.now() - t0;
  ok(back.every((c) => c), 'everyone reconnected');
  assert.deepEqual(back.map((c) => c.welcome.slot), [0, 1, 2, 3, 4, 5, 6, 7]);
  ok(took < 4000, 'within 4 s: ' + took + ' ms');
  ok(await cs[0].until(() => cs.every((c) => c.replaced || c.closed)), 'stale sockets were told or closed');
  await sleep(1800);
  const s = await sim.stats();
  eq(s.online, 8);
  eq(s.ws, 8);
  ok(s.selfCheck);
  eq(retries, 0, 'no phone had to retry');
  console.log(`      all 8 back in ${took} ms, ${retries} retries`);
  await sim.stop();
});

test('lobby: votes start a game; snake is playable by scripted players', async () => {
  const sim = await Sim.start(['--speed', '4']);
  const cs = await players(sim, 4);
  cs[0].send([T.C_VOTE, 0]);
  ok(await cs[1].until(() => cs[1].state.votes[0] === 1 && cs[1].state.time !== 255), 'vote and countdown visible to others');
  cs[1].send([T.C_VOTE, 2]);
  cs[2].send([T.C_VOTE, 0]);
  cs[3].send([T.C_VOTE, 0]);
  ok(await cs[3].until(() => cs[3].state.mode === 1 && cs[3].state.game === 0, 6000), 'snake started by majority');
  ok(cs.every((c) => c.events.some((e) => e[0] === 8 && e[1] === 0)), 'everyone got GAME_START');
  ok(await cs[0].until(() => cs.every((c) => c.events.some((e) => e[0] === 1)), 4000), 'everyone spawned');
  ok(await cs[0].until(() => cs.every((c) => c.state.flags & 1)), 'everyone alive');
  // Play: random turns for a while.
  const t0 = Date.now();
  while (Date.now() - t0 < 6000) {
    for (const c of cs) if (Math.random() < 0.3) c.send([T.C_DIR, Math.floor(Math.random() * 4)]);
    await sleep(50);
  }
  ok(cs.some((c) => c.events.some((e) => e[0] === 3)), 'somebody crashed');
  ok(cs.every((c) => c.scores), 'scores broadcast');
  ok(cs.every((c) => Date.now() - c.stateAt < 1500), 'state keeps flowing');
  ok(cs[0].state.time < 120 && cs[0].state.time > 60, 'clock runs: ' + cs[0].state.time);
  // Majority exit vote ends the game.
  cs[0].send([T.C_EXIT, 1]);
  ok(await cs[1].until(() => cs[1].state.exitVotes === 1 && cs[1].state.exitNeed === 3));
  cs[1].send([T.C_EXIT, 1]);
  cs[2].send([T.C_EXIT, 1]);
  ok(await cs[3].until(() => cs[3].state.mode !== 1, 3000), 'game ended by vote');
  ok((await sim.stats()).selfCheck);
  await sim.stop();
});

test('snake: runs its full round into results and back to the lobby; tron completes', async () => {
  const sim = await Sim.start(['--speed', '20']);
  const cs = await players(sim, 3);
  await startGame(cs, 0);
  const steer = setInterval(() => cs.forEach((c) => Math.random() < 0.2 && c.send([T.C_DIR, Math.floor(Math.random() * 4)])), 30);
  // Reach either results (somebody scored) or the lobby (nobody did).
  ok(await cs[0].until(() => cs[0].state.mode !== 1, 12000), 'round ended');
  if (cs[0].state.mode === 2) {
    ok(cs[0].state.winner < 8, 'winner announced');
    ok(await cs[0].until(() => cs[0].state.mode === 0, 4000), 'back to lobby after results');
  }
  await startGame(cs, 2);
  ok(await cs[0].until(() => cs[0].state.rounds === 5 && cs[0].state.round >= 1));
  ok(await cs[0].until(() => cs[0].state.round >= 3, 20000), 'tron rounds advance');
  ok(await cs[0].until(() => cs[0].state.mode !== 1, 30000), 'tron finished');
  clearInterval(steer);
  ok((await sim.stats()).selfCheck);
  await sim.stop();
});

test('paint: shared canvas, validation, and the ink limit', async () => {
  const sim = await Sim.start();
  const cs = await players(sim, 3);
  await startGame(cs, 1);
  ok(await cs[0].until(() => cs.every((c) => c.canvas)), 'everyone got the canvas snapshot');
  eq(cs[0].canvas.length, 1025);
  // One stroke reaches everybody, including the sender.
  cs[0].send([T.C_PIX, 3, 1, 1, 2, 2, 1, 2, 3, 1, 2]);
  ok(await cs[2].until(() => cs.every((c) => c.pixels.length === 3)));
  assert.deepEqual(cs[1].pixels, [[1, 1, 2], [2, 1, 2], [3, 1, 2]]);
  // Out-of-range coordinates and colours are ignored; valid ones in the same message still count.
  cs[1].send([T.C_PIX, 4, 64, 0, 3, 0, 32, 3, 5, 5, 16, 6, 6, 3]);
  ok(await cs[0].until(() => cs[0].pixels.length === 4));
  assert.deepEqual(cs[0].pixels[3], [6, 6, 3]);
  // Wrong lengths / counts are ignored outright.
  cs[1].send([T.C_PIX, 2, 7, 7, 3]);
  cs[1].send([T.C_PIX, 17, ...new Array(51).fill(1)]);
  cs[1].send([T.C_PIX, 0]);
  await sleep(300);
  eq(cs[0].pixels.length, 4);
  // One phone tries to wipe the wall: 1200 pixels at once. Only its ink
  // budget (120 + a little refill) lands.
  const before = cs[0].pixels.length;
  let sent = 0;
  for (let y = 10; y < 30 && sent < 1200; y++) {
    for (let x = 0; x < 64; x += 16) {
      const m = [T.C_PIX, 16];
      for (let k = 0; k < 16; k++) m.push(x + k, y, 1);
      cs[2].send(m);
      sent += 16;
    }
    await sleep(12);
  }
  await sleep(500);
  const landed = cs[0].pixels.length - before;
  ok(landed >= 100 && landed <= 220, 'ink-limited: ' + landed + ' of ' + sent + ' pixels landed');
  ok(!cs[2].closed, 'the scribbler is throttled, not kicked');
  // A late joiner gets the current picture.
  const late = await Client.open(sim.port);
  ok(await late.until(() => late.canvas, 3000));
  const at = (c, x, y) => (y * 64 + x) % 2 ? c.canvas[1 + ((y * 64 + x) >> 1)] & 15 : c.canvas[1 + ((y * 64 + x) >> 1)] >> 4;
  eq(at(late, 1, 1), 2);
  eq(at(late, 6, 6), 3);
  await sim.cmd('btn sw1');
  ok(await cs[0].until(() => cs[0].state.mode === 0), 'SW1 returns to the lobby');
  await sim.stop();
});

test('ws: protocol violations close that connection only', async () => {
  const sim = await Sim.start();
  const [good] = await players(sim, 1);
  const cases = [
    ['unmasked frame', (c) => c.raw(c.frame([T.C_PING, 1, 0], { mask: false })), 1002],
    ['16-bit length', (c) => c.raw(c.frame(Buffer.alloc(300, 1))), 1009],
    ['64-bit length', (c) => c.raw(Buffer.from([0x82, 0xff, 0, 0, 0, 0, 0, 1, 0, 0, 1, 2, 3, 4])), 1009],
    ['text frame', (c) => c.send(Buffer.from('hello'), { opcode: 1 }), 1003],
    ['fragmented frame', (c) => c.send([T.C_PING, 1, 0], { fin: false }), 1002],
    ['continuation frame', (c) => c.send([1, 2], { opcode: 0 }), 1002],
    ['reserved bits', (c) => c.send([T.C_PING, 1, 0], { rsv: 0x40 }), 1002],
    ['reserved opcode', (c) => c.send([1], { opcode: 5 }), 1002],
  ];
  for (const [name, fn, code] of cases) {
    const c = await Client.open(sim.port);
    await c.wait(T.S_WELCOME);
    fn(c);
    ok(await c.waitClosed(4000), name + ': closed');
    eq(c.closeCode, code, name + ': close code');
  }
  // Client-initiated close is echoed.
  const c = await Client.open(sim.port);
  await c.wait(T.S_WELCOME);
  c.send(Buffer.from([0x03, 0xe8]), { opcode: 8 });
  ok(await c.waitClosed(4000));
  eq(c.closeCode, 1000);
  // Application-level nonsense is ignored and the connection stays usable.
  const j = await Client.open(sim.port);
  await j.wait(T.S_WELCOME);
  const junk = [[], [0], [0xff], [T.C_DIR], [T.C_DIR, 4], [T.C_DIR, 0, 0], [T.C_VOTE, 3], [T.C_VOTE, 255], [T.C_HELLO, 1, 2], [T.C_PING], [T.C_PING, 1, 2, 3], [T.C_EXIT], [T.S_WELCOME, 1, 2, 3], new Array(125).fill(7), new Array(51).fill(T.C_PIX)];
  for (const m of junk) j.send(m);
  for (let i = 0; i < 60; i++) j.send(Array.from({ length: Math.floor(Math.random() * 60) }, () => Math.floor(Math.random() * 256)));
  ok((await j.ping()) !== null, 'still alive after junk');
  ok((await good.ping()) !== null, 'bystander unaffected');
  const s = await sim.stats();
  ok(s.protocolErrors >= 8);
  ok(s.selfCheck);
  await sim.stop();
});

test('ws: a flooding client is cut off; other players keep their latency', async () => {
  const sim = await Sim.start(['--per-ip', '1', '--ws-per-ip', '2']);
  const cs = await players(sim, 4, (i) => ({ localAddress: '127.0.0.' + (i + 1) }));
  await startGame(cs, 0);
  const calm = await pings(cs[0], 20);
  const bad = await Client.open(sim.port, { localAddress: '127.0.0.66' });
  await bad.wait(T.S_WELCOME);
  await sim.stats();  // resets the frame-time high-water mark
  const flood = (async () => {
    const one = bad.frame([T.C_DIR, 1]);
    const block = Buffer.concat(new Array(500).fill(one));
    for (let i = 0; i < 40 && !bad.closed; i++) {
      bad.raw(block);
      await sleep(5);
    }
  })();
  const during = await pings(cs[0], 40, 10);
  await flood;
  ok(await bad.waitClosed(3000), 'flooder disconnected');
  eq(bad.closeCode, 1008);
  // It may not come straight back...
  await assert.rejects(Client.open(sim.port, { localAddress: '127.0.0.66' }), (e) => e.status === 429);
  // ...while everyone else is fine.
  const again = await Client.open(sim.port, { localAddress: '127.0.0.5' });
  ok(await again.wait(T.S_WELCOME));
  const s = await sim.stats();
  eq(s.rateKicks, 1);
  const p95 = (a) => a[Math.floor(a.length * 0.95)];
  console.log(`      ping p95 calm ${p95(calm).toFixed(1)} ms, during flood ${p95(during).toFixed(1)} ms, worst frame ${s.worstFrameMs} ms`);
  ok(p95(during) < 60, 'latency during flood');
  ok(s.worstFrameMs < 60, 'frame loop not stalled: ' + s.worstFrameMs);
  ok(cs.every((c) => !c.closed));
  await sim.stop();
});

test('ws: a silent socket is dropped (no hello: 4 s, no traffic: 12 s) and the seat is kept', async () => {
  const sim = await Sim.start();
  const mute = await Client.open(sim.port, { hello: false });
  const [p] = await players(sim, 1, { keepalive: false });
  ok(await mute.waitClosed(6000), 'no hello -> kicked');
  eq(mute.closeCode, 1000);
  const tok = p.welcome.token;
  // p goes to sleep: socket open, no pings.
  ok(await p.waitClosed(15000), 'idle controller timed out');
  let s = await sim.stats();
  eq(s.online, 0);
  const back = await Client.open(sim.port, { token: tok });
  ok(await back.wait(T.S_WELCOME));
  eq(back.welcome.slot, 0);
  await sim.stop();
});

test('load: 8 phones play for 15 s with steady state updates and low latency', async () => {
  const sim = await Sim.start();
  const cs = await players(sim, 8);
  await startGame(cs, 0);
  await sim.stats();
  const lat = [];
  let gaps = 0;
  const t0 = Date.now();
  const steer = setInterval(() => cs.forEach((c) => Math.random() < 0.5 && c.send([T.C_DIR, Math.floor(Math.random() * 4)])), 100);
  while (Date.now() - t0 < 15000) {
    const r = await Promise.all(cs.map((c) => c.ping()));
    for (const ms of r) {
      ok(ms !== null, 'pong');
      lat.push(ms);
    }
    for (const c of cs) if (Date.now() - c.stateAt > 1600) gaps++;
    await sleep(100);
  }
  clearInterval(steer);
  lat.sort((a, b) => a - b);
  const s = await sim.stats();
  console.log(`      ${lat.length} pings: median ${lat[lat.length >> 1].toFixed(2)} ms, p99 ${lat[Math.floor(lat.length * 0.99)].toFixed(2)} ms, max ${lat[lat.length - 1].toFixed(2)} ms; worst frame ${s.worstFrameMs} ms; ${s.wsMessages} msgs`);
  eq(gaps, 0, 'no state gaps');
  ok(lat[Math.floor(lat.length * 0.99)] < 40, 'p99 latency');
  ok(s.worstFrameMs < 50, 'frame pacing');
  eq(s.online, 8);
  eq(s.overflowKicks, 0);
  ok(s.selfCheck);
  await sim.stop();
});

test('dns: every name resolves to the console; junk is ignored', async () => {
  const sim = await Sim.start();
  const sock = dgram.createSocket('udp4');
  const ask = (buf) =>
    new Promise((resolve) => {
      const t = setTimeout(() => resolve(null), 400);
      sock.once('message', (m) => {
        clearTimeout(t);
        resolve(m);
      });
      sock.send(buf, sim.dnsPort, '127.0.0.1');
    });
  const query = (name, type, extra = Buffer.alloc(0)) => {
    const parts = name.split('.').map((l) => Buffer.concat([Buffer.from([l.length]), Buffer.from(l)]));
    return Buffer.concat([Buffer.from([0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, extra.length ? 1 : 0]), ...parts, Buffer.from([0, 0, type, 0, 1]), extra]);
  };
  const a = await ask(query('captive.apple.com', 1));
  ok(a, 'answer for A');
  eq(a.readUInt16BE(0), 0x1234);
  eq(a[2] & 0x80, 0x80);
  eq(a[3] & 15, 0);
  eq(a.readUInt16BE(6), 1);
  assert.deepEqual([...a.slice(-4)], [127, 0, 0, 1]);
  // With an EDNS OPT record attached, as real resolvers send.
  const e = await ask(query('connectivitycheck.gstatic.com', 1, Buffer.from([0, 0, 41, 0x10, 0, 0, 0, 0, 0, 0, 0])));
  ok(e && e.readUInt16BE(6) === 1 && e.readUInt16BE(10) === 0);
  // AAAA and HTTPS records: empty NOERROR, so phones fall back to A at once.
  for (const type of [28, 65]) {
    const r = await ask(query('www.google.com', type));
    ok(r, 'answer for type ' + type);
    eq(r.readUInt16BE(6), 0);
    eq(r[3] & 15, 0);
  }
  // Junk: no answer, no crash.
  eq(await ask(Buffer.from([1, 2, 3])), null);
  eq(await ask(Buffer.concat([Buffer.from([0, 1, 0x81, 0x80, 0, 1, 0, 0, 0, 0, 0, 0]), Buffer.from([1, 97, 0, 0, 1, 0, 1])])), null);  // a response
  eq(await ask(Buffer.concat([Buffer.from([0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0]), Buffer.from([63, 97, 98])])), null);  // label runs off the end
  eq(await ask(Buffer.concat([Buffer.from([0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0]), Buffer.from([0xc0, 0x0c, 0, 1, 0, 1])])), null);  // compression loop
  for (let i = 0; i < 300; i++) {
    const junk = Buffer.alloc(Math.floor(Math.random() * 280));
    for (let k = 0; k < junk.length; k++) junk[k] = Math.floor(Math.random() * 256);
    sock.send(junk, sim.dnsPort, '127.0.0.1');
  }
  await sleep(300);
  sock.removeAllListeners('message');
  sock.on('message', () => {});
  ok(await ask(query('still.alive', 1)), 'still answering');
  sock.close();
  await sim.stop();
});

test('fuzz: random bytes after a valid upgrade never upset the server', async () => {
  const sim = await Sim.start();
  const cs = await players(sim, 3);
  await startGame(cs, 1);
  for (let round = 0; round < 60; round++) {
    let c;
    try {
      c = await Client.open(sim.port, { hello: round % 3 !== 0 });
    } catch (e) {
      await sleep(100);
      continue;
    }
    for (let i = 0; i < 12 && !c.closed; i++) {
      const n = 1 + Math.floor(Math.random() * 180);
      const b = Buffer.alloc(n);
      for (let k = 0; k < n; k++) b[k] = Math.floor(Math.random() * 256);
      // Half the time make it a plausible masked binary frame header so the payload reaches the game.
      if (Math.random() < 0.5) {
        b[0] = 0x82;
        b[1] = 0x80 | Math.min(125, Math.max(0, n - 6));
      }
      c.raw(b);
      await sleep(2);
    }
    c.close();
  }
  ok((await cs[0].ping()) !== null);
  const s = await sim.stats();
  ok(s.selfCheck);
  eq(s.online, 3);
  await sim.stop();
});

// ---------------------------------------------------------------------------
let failed = 0;
for (const t of tests) {
  if (filter && !t.name.includes(filter)) continue;
  const t0 = Date.now();
  try {
    await t.fn();
    console.log(`ok    ${t.name} (${Date.now() - t0} ms)`);
  } catch (e) {
    failed++;
    console.log(`FAIL  ${t.name}\n      ${String(e.stack || e).split('\n').slice(0, 6).join('\n      ')}`);
  }
}
console.log(failed ? `\n${failed} test(s) failed` : '\nall tests passed');
process.exit(failed ? 1 : 0);
