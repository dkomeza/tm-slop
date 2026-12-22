// Test helpers: start the simulator, and a deliberately low-level WebSocket
// client (raw TCP) so tests can also send broken frames and pick the source
// address (127.0.0.x stands in for different phones).
import { spawn } from 'node:child_process';
import crypto from 'node:crypto';
import net from 'node:net';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
export const SIM = path.join(ROOT, 'tools', 'sim', 'build', 'party_sim');

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let nextPort = 18080 + (process.pid % 500) * 4;

export class Sim {
  static async start(args = []) {
    const s = new Sim();
    s.port = nextPort++;
    s.dnsPort = nextPort++;
    s.stderr = '';
    s.lines = [];
    s.waiters = [];
    s.proc = spawn(SIM, ['serve', '--port', String(s.port), '--dns-port', String(s.dnsPort), ...args], {
      env: { ...process.env, ASAN_OPTIONS: 'detect_leaks=0:abort_on_error=0', UBSAN_OPTIONS: 'print_stacktrace=1' },
    });
    s.exited = new Promise((r) => s.proc.on('exit', (code, sig) => r({ code, sig })));
    let buf = '';
    s.proc.stdout.on('data', (d) => {
      buf += d;
      let i;
      while ((i = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, i);
        buf = buf.slice(i + 1);
        const w = s.waiters.shift();
        if (w) w(line);
        else s.lines.push(line);
      }
    });
    s.proc.stderr.on('data', (d) => (s.stderr += d));
    const first = await s.line();
    if (!first.startsWith('serving')) throw new Error('sim did not start: ' + first + s.stderr);
    return s;
  }
  line() {
    if (this.lines.length) return Promise.resolve(this.lines.shift());
    return new Promise((r) => this.waiters.push(r));
  }
  async cmd(c) {
    this.proc.stdin.write(c + '\n');
    return this.line();
  }
  async stats() {
    return JSON.parse(await this.cmd('stats'));
  }
  async stop() {
    this.proc.stdin.write('quit\n');
    const r = await Promise.race([this.exited, sleep(3000).then(() => null)]);
    if (!r) {
      this.proc.kill('SIGKILL');
      throw new Error('sim did not quit');
    }
    const bad = /AddressSanitizer|runtime error|LeakSanitizer|Segmentation/.test(this.stderr);
    if (r.code !== 0 || bad) throw new Error(`sim exit ${r.code} ${r.sig}\n${this.stderr}`);
  }
}

// One raw HTTP exchange. Returns {status, headers, body} or {closed:true}.
export function http(port, { path: p = '/', host, method = 'GET', localAddress, raw, timeout = 8000 } = {}) {
  return new Promise((resolve) => {
    const sock = net.connect({ port, host: '127.0.0.1', localAddress });
    const chunks = [];
    const done = (extra) => {
      clearTimeout(t);
      sock.destroy();
      const buf = Buffer.concat(chunks);
      const i = buf.indexOf('\r\n\r\n');
      if (i < 0) return resolve({ closed: true, bytes: buf.length, ...extra });
      const head = buf.slice(0, i).toString('latin1').split('\r\n');
      const headers = {};
      for (const h of head.slice(1)) {
        const k = h.indexOf(':');
        headers[h.slice(0, k).toLowerCase()] = h.slice(k + 1).trim();
      }
      resolve({ status: parseInt(head[0].split(' ')[1], 10), headers, body: buf.slice(i + 4), ...extra });
    };
    const t = setTimeout(() => done({ timedOut: true }), timeout);
    sock.on('connect', () => {
      sock.write(raw !== undefined ? raw : `${method} ${p} HTTP/1.1\r\nHost: ${host ?? '127.0.0.1:' + port}\r\nUser-Agent: test\r\n\r\n`);
    });
    sock.on('data', (d) => chunks.push(d));
    sock.on('close', () => done({}));
    sock.on('error', () => done({ error: true }));
  });
}

export const T = {
  C_HELLO: 1, C_DIR: 2, C_VOTE: 3, C_PIX: 4, C_PING: 5, C_EXIT: 6,
  S_WELCOME: 0x81, S_STATE: 0x82, S_EVENT: 0x83, S_PONG: 0x84, S_FULL: 0x85,
  S_REPLACED: 0x86, S_CANVAS: 0x87, S_PIXELS: 0x88, S_SCORES: 0x89,
};

export class Client {
  // opts: localAddress, token, hello (default true), keepalive (default true), path
  static open(port, opts = {}) {
    const c = new Client();
    c.port = port;
    c.msgs = [];
    c.waiters = [];
    c.closed = false;
    c.closeCode = null;
    c.state = null;
    c.events = [];
    c.canvas = null;
    c.pixels = [];
    c.counts = {};
    c.buf = Buffer.alloc(0);
    return new Promise((resolve, reject) => {
      const key = crypto.randomBytes(16).toString('base64');
      const sock = net.connect({ port, host: '127.0.0.1', localAddress: opts.localAddress });
      c.sock = sock;
      sock.setNoDelay(true);
      let upgraded = false;
      const fail = (why) => {
        if (!upgraded) reject(Object.assign(new Error(why), { status: c.httpStatus }));
      };
      sock.on('connect', () => {
        sock.write(
          `GET ${opts.path ?? '/ws'} HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n` +
            `Sec-WebSocket-Key: ${key}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://127.0.0.1:${port}\r\n\r\n`,
        );
      });
      sock.on('data', (d) => {
        c.buf = Buffer.concat([c.buf, d]);
        if (!upgraded) {
          const i = c.buf.indexOf('\r\n\r\n');
          if (i < 0) return;
          const head = c.buf.slice(0, i).toString('latin1');
          c.buf = c.buf.slice(i + 4);
          c.httpStatus = parseInt(head.split(' ')[1], 10);
          if (c.httpStatus !== 101) return fail('upgrade refused: ' + c.httpStatus);
          const want = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
          if (!head.includes('Sec-WebSocket-Accept: ' + want)) return fail('bad accept key');
          upgraded = true;
          if (opts.hello !== false) c.hello(opts.token ?? 0);
          // Like the page, ping so the console does not time us out.
          if (opts.keepalive !== false && opts.hello !== false) {
            c.keep = setInterval(() => c.send([T.C_PING, 0, 0]), 3000);
            c.keep.unref();
          }
          resolve(c);
        }
        c.parse();
      });
      sock.on('close', () => {
        c.closed = true;
        clearInterval(c.keep);
        for (const w of c.waiters.splice(0)) w.resolve(null);
        fail('closed before upgrade');
      });
      sock.on('error', () => fail('socket error'));
    });
  }
  parse() {
    for (;;) {
      if (this.buf.length < 2) return;
      const op = this.buf[0] & 15;
      let len = this.buf[1] & 127;
      let off = 2;
      if (this.buf[1] & 128) throw new Error('server sent a masked frame');
      if (len === 126) {
        if (this.buf.length < 4) return;
        len = this.buf.readUInt16BE(2);
        off = 4;
      } else if (len === 127) throw new Error('server sent a 64-bit length');
      if (this.buf.length < off + len) return;
      const payload = this.buf.slice(off, off + len);
      this.buf = this.buf.slice(off + len);
      if (op === 8) {
        this.closeCode = len >= 2 ? payload.readUInt16BE(0) : 1005;
        continue;
      }
      if (op === 10) {
        this.gotPong = payload;
        continue;
      }
      if (op !== 2) throw new Error('unexpected opcode ' + op);
      this.onMsg(payload);
    }
  }
  onMsg(m) {
    const t = m[0];
    this.counts[t] = (this.counts[t] || 0) + 1;
    if (t === T.S_WELCOME) this.welcome = { slot: m[2], rgb: [m[3], m[4], m[5]], token: m.readUInt32LE(6), max: m[10] };
    if (t === T.S_STATE) {
      this.state = { mode: m[1], game: m[2], phase: m[3], flags: m[4], score: m[5] | (m[6] << 8), rank: m[7], n: m[8], time: m[9], votes: [m[10], m[11], m[12]], myVote: m[13], exitVotes: m[14], exitNeed: m[15], round: m[16], rounds: m[17], online: m[18], winner: m[19], len: m.length };
      this.stateAt = Date.now();
    }
    if (t === T.S_EVENT) this.events.push([m[1], m[2]]);
    if (t === T.S_FULL) this.full = m[1];
    if (t === T.S_REPLACED) this.replaced = true;
    if (t === T.S_CANVAS) this.canvas = Buffer.from(m);
    if (t === T.S_PIXELS) for (let k = 0; k < m[1]; k++) this.pixels.push([m[2 + 3 * k], m[3 + 3 * k], m[4 + 3 * k]]);
    if (t === T.S_SCORES) this.scores = m;
    for (let i = 0; i < this.waiters.length; i++) {
      const w = this.waiters[i];
      if (w.type === t && (!w.pred || w.pred(m))) {
        this.waiters.splice(i, 1);
        w.resolve(m);
        return;
      }
    }
  }
  // Resolves with the next message of `type` (matching pred), or null on timeout/close.
  wait(type, timeout = 3000, pred) {
    return new Promise((resolve) => {
      const w = { type, pred, resolve };
      this.waiters.push(w);
      setTimeout(() => {
        const i = this.waiters.indexOf(w);
        if (i >= 0) {
          this.waiters.splice(i, 1);
          resolve(null);
        }
      }, timeout);
    });
  }
  async until(fn, timeout = 5000) {
    const end = Date.now() + timeout;
    while (Date.now() < end) {
      if (fn()) return true;
      await sleep(15);
    }
    return false;
  }
  frame(payload, { opcode = 2, mask = true, fin = true, rsv = 0 } = {}) {
    const p = Buffer.from(payload);
    const head = [((fin ? 0x80 : 0) | rsv | opcode), 0];
    let ext = Buffer.alloc(0);
    if (p.length < 126) head[1] = p.length;
    else {
      head[1] = 126;
      ext = Buffer.alloc(2);
      ext.writeUInt16BE(p.length);
    }
    if (!mask) return Buffer.concat([Buffer.from(head), ext, p]);
    head[1] |= 0x80;
    const key = crypto.randomBytes(4);
    const out = Buffer.from(p);
    for (let i = 0; i < out.length; i++) out[i] ^= key[i & 3];
    return Buffer.concat([Buffer.from(head), ext, key, out]);
  }
  send(bytes, opts) {
    if (!this.closed) this.sock.write(this.frame(bytes, opts));
  }
  raw(buf) {
    if (!this.closed) this.sock.write(buf);
  }
  hello(token = 0) {
    const b = Buffer.alloc(6);
    b[0] = T.C_HELLO;
    b[1] = 1;
    b.writeUInt32LE(token >>> 0, 2);
    this.send(b);
  }
  async ping() {
    this.seq = ((this.seq || 0) + 1) & 0xffff;
    const seq = this.seq;
    const t0 = process.hrtime.bigint();
    const p = this.wait(T.S_PONG, 3000, (m) => (m[1] | (m[2] << 8)) === seq);
    this.send([T.C_PING, seq & 255, seq >> 8]);
    const m = await p;
    return m ? Number(process.hrtime.bigint() - t0) / 1e6 : null;
  }
  close() {
    this.sock.destroy();
    this.closed = true;
  }
  waitClosed(timeout = 3000) {
    return this.until(() => this.closed, timeout);
  }
}
