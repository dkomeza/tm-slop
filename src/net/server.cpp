#include "server.h"

#include <stdio.h>
#include <string.h>

#include "plat.h"
#include "sha1.h"

namespace pc {

static constexpr uint32_t REQ_TIMEOUT_MS = 5000;    // to send a complete request
static constexpr uint32_t RESP_TIMEOUT_MS = 10000;  // to take the whole response
static constexpr uint32_t DRAIN_MS = 1500;
static constexpr uint32_t WS_IDLE_MS = 12000;       // phones ping every 2 s
static constexpr uint32_t RELEASE_MS = 2u * 60 * 60 * 1000;
static constexpr uint32_t PENALTY_MS = 10000;
static constexpr int MAX_HEADER_BYTES = 6000;
static constexpr int RATE_MSGS = 120;    // per second, per connection
static constexpr int RATE_BYTES = 6000;  // per second, per connection

// "Try again later": includes lwIP running short of buffers for a moment.
static bool wouldBlock() {
  return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ENOMEM ||
         errno == ENOBUFS;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool containsNoCase(const char *hay, const char *needle) {
  size_t n = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < n && hay[i] && lower(hay[i]) == needle[i]) i++;
    if (i == n) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------

bool Server::begin(const ServerConfig &cfg, App *app) {
  cfg_ = cfg;
  app_ = app;
  memset(conns_, 0, sizeof(conns_));
  memset(released_, 0, sizeof(released_));
  memset(penalty_, 0, sizeof(penalty_));
  memset(&stats_, 0, sizeof(stats_));
  for (int i = 0; i < MAX_CONNS; i++) {
    conns_[i].fd = -1;
    conns_[i].gen = 1;
  }

  uint8_t b[4];
  memcpy(b, &cfg_.ip, 4);
  snprintf(ipStr_, sizeof(ipStr_), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  if (cfg_.httpPort == 80) {
    snprintf(portal_, sizeof(portal_), "http://%s/", ipStr_);
  } else {
    snprintf(portal_, sizeof(portal_), "http://%s:%u/", ipStr_, (unsigned)cfg_.httpPort);
  }

  listenFd_ = plat::s_socket(AF_INET, SOCK_STREAM, 0);
  if (listenFd_ < 0) return false;
  plat::s_setopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, 1);
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = cfg_.bindIp;
  addr.sin_port = htons(cfg_.httpPort);
  if (plat::s_bind(listenFd_, (struct sockaddr *)&addr, sizeof(addr)) < 0) return false;
  if (plat::s_listen(listenFd_, 8) < 0) return false;
  plat::s_nonblock(listenFd_);

  dnsFd_ = -1;
  if (cfg_.dnsPort) {
    dnsFd_ = plat::s_socket(AF_INET, SOCK_DGRAM, 0);
    if (dnsFd_ < 0) return false;
    addr.sin_port = htons(cfg_.dnsPort);
    if (plat::s_bind(dnsFd_, (struct sockaddr *)&addr, sizeof(addr)) < 0) return false;
    plat::s_nonblock(dnsFd_);
  }
  return true;
}

int Server::wsCount() const {
  int n = 0;
  for (int i = 0; i < MAX_CONNS; i++) n += (conns_[i].st == CS_WS) ? 1 : 0;
  return n;
}

int Server::connCount() const {
  int n = 0;
  for (int i = 0; i < MAX_CONNS; i++) n += (conns_[i].st != CS_FREE) ? 1 : 0;
  return n;
}

Server::Conn *Server::lookup(uint32_t handle) {
  uint32_t idx = handle & 0xFF;
  if (idx >= (uint32_t)MAX_CONNS) return nullptr;
  Conn &c = conns_[idx];
  if (c.st == CS_FREE || handleOf(c) != handle) return nullptr;
  return &c;
}

bool Server::inTable(IpEntry *t, int n, uint32_t ip, uint32_t now) const {
  for (int i = 0; i < n; i++)
    if (t[i].ip == ip && t[i].until && (int32_t)(t[i].until - now) > 0) return true;
  return false;
}

void Server::addTable(IpEntry *t, int n, uint32_t ip, uint32_t until) {
  int pick = 0;
  for (int i = 0; i < n; i++) {
    if (t[i].ip == ip) {
      pick = i;
      break;
    }
    // Otherwise reuse the entry that expires first.
    if (!t[i].until || (t[pick].until && (int32_t)(t[i].until - t[pick].until) < 0)) pick = i;
  }
  t[pick].ip = ip;
  t[pick].until = until ? until : 1;
}

void Server::delTable(IpEntry *t, int n, uint32_t ip) {
  for (int i = 0; i < n; i++)
    if (t[i].ip == ip) t[i].until = 0;
}

// ---------------------------------------------------------------------------
// connections
// ---------------------------------------------------------------------------

void Server::closeConn(Conn &c) {
  if (c.st == CS_FREE) return;
  uint32_t handle = handleOf(c);
  bool notify = c.wsOpen;
  plat::s_close(c.fd);
  c.fd = -1;
  c.st = CS_FREE;
  c.wsOpen = false;
  c.gen = (c.gen + 1) & 0xFFFFFF;
  if (!c.gen) c.gen = 1;
  if (notify) {
    stats_.wsClosed++;
    app_->onClose(handle);
  }
}

void Server::acceptNew(uint32_t now) {
  for (int k = 0; k < 4; k++) {
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    int fd = plat::s_accept(listenFd_, (struct sockaddr *)&from, &fl);
    if (fd < 0) return;
    Conn *slot = nullptr;
    for (int i = 0; i < MAX_CONNS && !slot; i++)
      if (conns_[i].st == CS_FREE) slot = &conns_[i];
    if (!slot) {
      // Table full. Make room in the way that hurts least:
      //  1. the oldest plain HTTP connection from the same address;
      //  2. that address's own controller socket. A phone that dropped off
      //     Wi-Fi and came back still has its old socket here until it times
      //     out; the newcomer is the same phone, so the old one can go. This
      //     only ever costs the caller its own connection;
      //  3. the oldest plain HTTP connection of anybody.
      // Other players' controllers are never sacrificed for a newcomer.
      uint32_t ip = from.sin_addr.s_addr;
      Conn *own = nullptr, *twin = nullptr, *any = nullptr;
      for (int i = 0; i < MAX_CONNS; i++) {
        Conn &c = conns_[i];
        if (c.st == CS_WS) {
          if (c.ip == ip && (!twin || (int32_t)(c.lastRxMs - twin->lastRxMs) < 0)) twin = &c;
          continue;
        }
        if (!any || (int32_t)(c.openedMs - any->openedMs) < 0) any = &c;
        if (c.ip == ip && (!own || (int32_t)(c.openedMs - own->openedMs) < 0)) own = &c;
      }
      slot = own ? own : (twin && cfg_.maxWsPerIp) ? twin : any;
      if (slot) {
        stats_.evictions++;
        closeConn(*slot);
      }
    }
    if (!slot) {
      stats_.refused++;
      plat::s_close(fd);
      continue;
    }
    plat::s_nonblock(fd);
    plat::s_setopt(fd, IPPROTO_TCP, TCP_NODELAY, 1);
    uint32_t gen = slot->gen;
    memset(slot, 0, sizeof(*slot));
    slot->gen = gen;
    slot->fd = fd;
    slot->st = CS_REQ;
    slot->firstLine = true;
    slot->ip = from.sin_addr.s_addr;
    slot->openedMs = slot->lastRxMs = now;
    stats_.accepted++;
  }
}

bool Server::txAppend(Conn &c, const uint8_t *p, size_t n) {
  if (c.txOff && c.txLen + n > (size_t)TX_CAP) {
    memmove(c.tx, c.tx + c.txOff, c.txLen - c.txOff);
    c.txLen = (uint16_t)(c.txLen - c.txOff);
    c.txOff = 0;
  }
  if (c.txLen + n > (size_t)TX_CAP) return false;
  memcpy(c.tx + c.txLen, p, n);
  c.txLen = (uint16_t)(c.txLen + n);
  return true;
}

void Server::flush(Conn &c, uint32_t now) {
  while (c.txOff < c.txLen) {
    int r = plat::s_send(c.fd, c.tx + c.txOff, (size_t)(c.txLen - c.txOff));
    if (r > 0) {
      c.txOff = (uint16_t)(c.txOff + r);
    } else if (r < 0 && wouldBlock()) {
      return;
    } else {
      c.dead = true;
      return;
    }
  }
  c.txOff = c.txLen = 0;
  while (c.bodyLeft) {
    size_t chunk = c.bodyLeft > 2872 ? 2872 : c.bodyLeft;
    int r = plat::s_send(c.fd, c.body, chunk);
    if (r > 0) {
      c.body += r;
      c.bodyLeft -= (size_t)r;
    } else if (r < 0 && wouldBlock()) {
      return;
    } else {
      c.dead = true;
      return;
    }
  }
  if (c.st == CS_RESP || (c.st == CS_WS && c.closeAfterTx)) {
    // Everything is out: half-close and give the peer a moment to finish,
    // so the tail of the response is not cut off by a reset.
    plat::s_shutdown_wr(c.fd);
    c.st = CS_DRAIN;
    c.deadlineMs = now + DRAIN_MS;
  }
}

// ---------------------------------------------------------------------------
// Outbox
// ---------------------------------------------------------------------------

void Server::send(uint32_t handle, const uint8_t *data, size_t len) {
  Conn *c = lookup(handle);
  if (!c || c->st != CS_WS || c->dead || c->closeAfterTx || len > 65535) return;
  uint8_t hdr[4];
  size_t hl;
  hdr[0] = 0x82;  // FIN + binary
  if (len < 126) {
    hdr[1] = (uint8_t)len;
    hl = 2;
  } else {
    hdr[1] = 126;
    hdr[2] = (uint8_t)(len >> 8);
    hdr[3] = (uint8_t)len;
    hl = 4;
  }
  size_t pending = (size_t)(c->txLen - c->txOff);
  if (pending + hl + len > (size_t)TX_CAP) {
    // The phone is not reading. Drop it; the page reconnects and resyncs.
    stats_.overflowKicks++;
    c->dead = true;
    return;
  }
  txAppend(*c, hdr, hl);
  txAppend(*c, data, len);
}

void Server::wsClose(Conn &c, uint16_t code) {
  if (c.closeAfterTx) return;
  uint8_t f[4] = {0x88, 2, (uint8_t)(code >> 8), (uint8_t)code};
  txAppend(c, f, sizeof(f));
  c.closeAfterTx = true;
}

void Server::kick(uint32_t handle) {
  Conn *c = lookup(handle);
  if (c && c->st == CS_WS && !c->dead) wsClose(*c, 1000);
}

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------

static const char *reason(int status) {
  switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 426: return "Upgrade Required";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    default: return "Service Unavailable";
  }
}

void Server::respond(Conn &c, uint32_t now, int status, const char *ctype, const char *extraHdr,
                     const uint8_t *body, size_t len, bool copyBody) {
  int n = snprintf((char *)c.tx, TX_CAP,
                   "HTTP/1.1 %d %s\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %u\r\n"
                   "Cache-Control: no-store\r\n"
                   "Connection: close\r\n"
                   "%s\r\n",
                   status, reason(status), ctype, (unsigned)len, extraHdr ? extraHdr : "");
  if (n < 0 || n >= TX_CAP) {
    c.dead = true;
    return;
  }
  c.txOff = 0;
  c.txLen = (uint16_t)n;
  c.body = nullptr;
  c.bodyLeft = 0;
  if (!c.isHead && len) {
    if (copyBody) {
      if ((size_t)n + len <= (size_t)TX_CAP) {
        memcpy(c.tx + n, body, len);
        c.txLen = (uint16_t)(n + len);
      }
    } else {
      c.body = body;
      c.bodyLeft = len;
    }
  }
  c.st = CS_RESP;
  c.deadlineMs = now + RESP_TIMEOUT_MS;
  stats_.httpRequests++;
}

void Server::redirect(Conn &c, uint32_t now, const char *where) {
  char hdr[96];
  snprintf(hdr, sizeof(hdr), "Location: %s\r\n", where);
  static const char body[] = "<a href=\"/\">Party console</a>";
  respond(c, now, 302, "text/html", hdr, (const uint8_t *)body, sizeof(body) - 1, true);
}

void Server::upgrade(Conn &c, uint32_t now) {
  static const char plain[] = "text/plain";
  if (strcmp(c.path, "/ws") != 0) {
    respond(c, now, 404, plain, nullptr, (const uint8_t *)"not found", 9, true);
    return;
  }
  if (!c.wsVersionOk || !c.wsKey[0]) {
    respond(c, now, 426, plain, "Sec-WebSocket-Version: 13\r\n", (const uint8_t *)"upgrade", 7, true);
    return;
  }
  if (inTable(penalty_, 8, c.ip, now)) {
    respond(c, now, 429, plain, "Retry-After: 10\r\n", (const uint8_t *)"slow down", 9, true);
    return;
  }
  if (cfg_.maxWsPerIp) {
    // One phone only needs one controller. A new socket from the same
    // address replaces its oldest one (typically a half-dead connection).
    int count = 0;
    Conn *oldest = nullptr;
    for (int i = 0; i < MAX_CONNS; i++) {
      Conn &o = conns_[i];
      if (o.st != CS_WS || o.ip != c.ip) continue;
      count++;
      if (!oldest || (int32_t)(o.openedMs - oldest->openedMs) < 0) oldest = &o;
    }
    if (count >= cfg_.maxWsPerIp && oldest) oldest->dead = true;
  }
  // Sockets on their way out (marked dead, or sent a close frame and just
  // flushing it) hold no seat and get no traffic: they do not count.
  auto seated = [](const Conn &o) { return o.st == CS_WS && !o.dead && !o.closeAfterTx; };
  int live = 0;
  for (int i = 0; i < MAX_CONNS; i++) live += seated(conns_[i]) ? 1 : 0;
  if (live >= MAX_WS && cfg_.maxWsPerIp) {
    // No room. When a whole room of phones drops off Wi-Fi and returns, it
    // is their stale sockets that fill the table (the console has not
    // timed them out yet). Make room by dropping a socket that is surplus:
    // this phone's own old one, else the older socket of any address that
    // holds two. A phone only ever plays through its newest socket, so
    // nobody loses a working controller.
    Conn *victim = nullptr;
    bool own = false;
    for (int i = 0; i < MAX_CONNS; i++) {
      Conn &o = conns_[i];
      if (!seated(o)) continue;
      bool mine = o.ip == c.ip;
      bool surplus = mine;
      for (int k = 0; k < MAX_CONNS && !surplus; k++) {
        const Conn &n = conns_[k];
        surplus = &n != &o && seated(n) && n.ip == o.ip && (int32_t)(n.openedMs - o.openedMs) >= 0 &&
                  (n.openedMs != o.openedMs || k > i);
      }
      if (!surplus) continue;
      if (!victim || (mine && !own) || (mine == own && (int32_t)(o.lastRxMs - victim->lastRxMs) < 0)) {
        victim = &o;
        own = mine;
      }
    }
    if (victim) {
      victim->dead = true;
      live--;
    }
  }
  if (live >= MAX_WS) {
    respond(c, now, 503, plain, "Retry-After: 2\r\n", (const uint8_t *)"console full", 12, true);
    return;
  }
  char cat[80];
  int n = snprintf(cat, sizeof(cat), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", c.wsKey);
  uint8_t digest[20];
  sha1((const uint8_t *)cat, (size_t)n, digest);
  char accept[32];
  base64(digest, 20, accept);
  n = snprintf((char *)c.tx, TX_CAP,
               "HTTP/1.1 101 Switching Protocols\r\n"
               "Upgrade: websocket\r\n"
               "Connection: Upgrade\r\n"
               "Sec-WebSocket-Accept: %s\r\n\r\n",
               accept);
  c.txOff = 0;
  c.txLen = (uint16_t)n;
  c.st = CS_WS;
  c.wsOpen = true;
  c.rxLen = 0;
  c.lastRxMs = now;
  c.rateWindowMs = now;
  c.rateBytes = c.rateMsgs = 0;
  stats_.wsOpened++;
  app_->onOpen(handleOf(c), c.ip);
}

void Server::route(Conn &c, uint32_t now) {
  static const char html[] = "text/html; charset=utf-8";
  static const char plain[] = "text/plain";
  if (c.errStatus) {
    respond(c, now, c.errStatus, plain, nullptr, (const uint8_t *)"error", 5, true);
    return;
  }
  if (c.upgradeWs) {
    upgrade(c, now);
    return;
  }
  const char *p = c.path;
  bool ours = !c.host[0] || !strcmp(c.host, ipStr_) || !strcmp(c.host, "localhost");
  bool released = inTable(released_, 16, c.ip, now);

  if (!strcmp(p, "/") || !strcmp(p, "/index.html")) {
    if (!ours) {
      redirect(c, now, portal_);
    } else {
      respond(c, now, 200, html, "Content-Encoding: gzip\r\n", cfg_.page, cfg_.pageLen, false);
    }
    return;
  }
  if (!strcmp(p, "/release")) {
    // The page's "stay connected" button: from now on answer this phone's
    // connectivity probes with "online", so its OS keeps the Wi-Fi and
    // lets the normal browser use it.
    addTable(released_, 16, c.ip, now + RELEASE_MS);
    char where[64];
    snprintf(where, sizeof(where), "%s#released", portal_);
    redirect(c, now, where);
    return;
  }
  if (!strcmp(p, "/captive")) {
    delTable(released_, 16, c.ip);
    redirect(c, now, portal_);
    return;
  }
  // Operating system connectivity probes.
  if (!strcmp(p, "/generate_204") || !strcmp(p, "/gen_204")) {  // Android, Chrome OS
    if (released) {
      respond(c, now, 204, plain, nullptr, nullptr, 0, true);
    } else {
      redirect(c, now, portal_);
    }
    return;
  }
  if (!strcmp(p, "/hotspot-detect.html") || !strcmp(p, "/library/test/success.html")) {  // Apple
    if (released) {
      static const char ok[] = "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>";
      respond(c, now, 200, "text/html", nullptr, (const uint8_t *)ok, sizeof(ok) - 1, true);
    } else {
      redirect(c, now, portal_);
    }
    return;
  }
  if (released) {
    const char *body = nullptr;
    if (!strcmp(p, "/connecttest.txt")) body = "Microsoft Connect Test";  // Windows
    if (!strcmp(p, "/ncsi.txt")) body = "Microsoft NCSI";
    if (!strcmp(p, "/success.txt") || !strcmp(p, "/canonical.html")) body = "success\n";  // Firefox
    if (body) {
      respond(c, now, 200, plain, nullptr, (const uint8_t *)body, strlen(body), true);
      return;
    }
  }
  if (!ours) {
    // Any other site: this is a captive portal, send the browser to us.
    redirect(c, now, portal_);
    return;
  }
  respond(c, now, 404, plain, nullptr, (const uint8_t *)"not found", 9, true);
}

void Server::requestLine(Conn &c, uint32_t now) {
  char *line = c.line;
  line[c.lineLen] = 0;
  if (c.lineLen && line[c.lineLen - 1] == '\r') line[--c.lineLen] = 0;

  if (c.firstLine) {
    c.firstLine = false;
    c.wsVersionOk = false;
    char *sp = strchr(line, ' ');
    if (!sp) {
      c.errStatus = 400;
      return;
    }
    *sp = 0;
    if (!strcmp(line, "HEAD")) {
      c.isHead = true;
    } else if (strcmp(line, "GET") != 0) {
      c.errStatus = 405;
    }
    char *p = sp + 1;
    char *e = strchr(p, ' ');
    if (e) *e = 0;
    if (p[0] != '/') {  // absolute-form request target (proxy style)
      char *s = strstr(p, "://");
      p = s ? strchr(s + 3, '/') : nullptr;
    }
    if (p) {
      char *q = strpbrk(p, "?#");
      if (q) *q = 0;
    }
    // Unknown, oversized or truncated targets fall through to the default
    // route (redirect to the portal, or 404).
    if (!p || c.lineTrunc || strlen(p) >= sizeof(c.path)) p = (char *)"/~";
    strcpy(c.path, p);
    return;
  }

  if (c.lineLen == 0) {  // blank line: end of headers
    route(c, now);
    return;
  }
  char *colon = strchr(line, ':');
  if (!colon) return;
  *colon = 0;
  for (char *s = line; *s; s++) *s = lower(*s);
  char *v = colon + 1;
  while (*v == ' ' || *v == '\t') v++;
  size_t vl = strlen(v);
  while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) v[--vl] = 0;

  if (!strcmp(line, "host")) {
    char *port = strchr(v, ':');
    if (port) *port = 0;
    if (strlen(v) < sizeof(c.host)) {
      strcpy(c.host, v);
    } else {
      strcpy(c.host, "?");  // too long to be us
    }
  } else if (!strcmp(line, "upgrade")) {
    c.upgradeWs = containsNoCase(v, "websocket");
  } else if (!strcmp(line, "sec-websocket-key")) {
    bool ok = vl >= 16 && vl < sizeof(c.wsKey) && !c.lineTrunc;
    for (size_t i = 0; ok && i < vl; i++) {
      char ch = v[i];
      ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
           ch == '+' || ch == '/' || ch == '=';
    }
    if (ok) strcpy(c.wsKey, v);
  } else if (!strcmp(line, "sec-websocket-version")) {
    c.wsVersionOk = !strcmp(v, "13");
  }
}

void Server::feedRequest(Conn &c, const uint8_t *p, int n, uint32_t now) {
  for (int i = 0; i < n; i++) {
    if (c.st != CS_REQ) {
      // The request line ended in an upgrade: the rest is WebSocket data.
      if (c.st == CS_WS) {
        int rest = n - i;
        if (rest > RX_CAP) rest = RX_CAP;
        memcpy(c.rx, p + i, (size_t)rest);
        c.rxLen = (uint16_t)rest;
        parseFrames(c, now);
      }
      return;
    }
    if (++c.hdrBytes > MAX_HEADER_BYTES) {
      c.errStatus = 431;
      route(c, now);
      return;
    }
    char ch = (char)p[i];
    if (ch == '\n') {
      requestLine(c, now);
      c.lineLen = 0;
      c.lineTrunc = false;
    } else if (c.lineLen < sizeof(c.line) - 1) {
      c.line[c.lineLen++] = ch;
    } else {
      c.lineTrunc = true;
    }
  }
}

// ---------------------------------------------------------------------------
// WebSocket
// ---------------------------------------------------------------------------

void Server::parseFrames(Conn &c, uint32_t now) {
  size_t off = 0;
  while (!c.dead && !c.closeAfterTx && c.st == CS_WS) {
    size_t avail = (size_t)c.rxLen - off;
    if (avail < 2) break;
    uint8_t b0 = c.rx[off], b1 = c.rx[off + 1];
    uint8_t op = b0 & 0x0F;
    size_t len = b1 & 0x7F;
    // Clients must mask, our messages are tiny, and we never fragment.
    if ((b0 & 0x70) || !(b1 & 0x80) || !(b0 & 0x80) || len > 125) {
      stats_.protocolErrors++;
      wsClose(c, len > 125 ? 1009 : 1002);
      break;
    }
    if (avail < 6 + len) break;
    uint8_t *mask = &c.rx[off + 2];
    uint8_t *pl = &c.rx[off + 6];
    for (size_t i = 0; i < len; i++) pl[i] ^= mask[i & 3];
    off += 6 + len;

    if (now - c.rateWindowMs >= 1000) {
      c.rateWindowMs = now;
      c.rateBytes = c.rateMsgs = 0;
    }
    c.rateMsgs++;
    c.rateBytes = (uint16_t)(c.rateBytes + 6 + len);
    if (c.rateMsgs > RATE_MSGS || c.rateBytes > RATE_BYTES) {
      stats_.rateKicks++;
      addTable(penalty_, 8, c.ip, now + PENALTY_MS);
      wsClose(c, 1008);
      break;
    }

    switch (op) {
      case 0x2:  // binary
        stats_.wsMessages++;
        app_->onMessage(handleOf(c), pl, len);
        break;
      case 0x8:  // close
        wsClose(c, 1000);
        break;
      case 0x9: {  // ping
        uint8_t hdr[2] = {0x8A, (uint8_t)len};
        if (c.txLen - c.txOff + 2 + len <= (size_t)TX_CAP) {
          txAppend(c, hdr, 2);
          txAppend(c, pl, len);
        }
        break;
      }
      case 0xA:  // pong
        break;
      default:  // text, continuation, reserved
        stats_.protocolErrors++;
        wsClose(c, op == 0x1 ? 1003 : 1002);
        break;
    }
  }
  if (off) {
    memmove(c.rx, c.rx + off, (size_t)c.rxLen - off);
    c.rxLen = (uint16_t)(c.rxLen - off);
  }
}

void Server::readConn(Conn &c, uint32_t now) {
  if (c.st == CS_WS) {
    int space = RX_CAP - c.rxLen;
    if (space <= 0) {  // cannot happen: frames are at most 131 bytes
      c.dead = true;
      return;
    }
    int r = plat::s_recv(c.fd, c.rx + c.rxLen, (size_t)space);
    if (r > 0) {
      c.rxLen = (uint16_t)(c.rxLen + r);
      c.lastRxMs = now;
      parseFrames(c, now);
    } else if (r == 0 || !wouldBlock()) {
      c.dead = true;
    }
    return;
  }
  uint8_t buf[256];
  int r = plat::s_recv(c.fd, buf, sizeof(buf));
  if (r == 0 || (r < 0 && !wouldBlock())) {
    c.dead = true;
    return;
  }
  if (r > 0 && c.st == CS_REQ) feedRequest(c, buf, r, now);
  // CS_RESP / CS_DRAIN: whatever else the client says is ignored.
}

// ---------------------------------------------------------------------------
// DNS: every name resolves to the console
// ---------------------------------------------------------------------------

void Server::handleDns() {
  uint8_t buf[300];
  for (int k = 0; k < 8; k++) {
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    int r = plat::s_recvfrom(dnsFd_, buf, 280, (struct sockaddr *)&from, &fl);
    if (r < 0) return;
    stats_.dnsQueries++;
    if (r < 17) continue;
    if ((buf[2] & 0x80) || (buf[2] & 0x78)) continue;   // a response, or not a standard query
    if (buf[4] != 0 || buf[5] != 1) continue;           // exactly one question
    int pos = 12;
    bool ok = false;
    while (pos < r) {
      uint8_t l = buf[pos];
      if (l == 0) {
        pos++;
        ok = true;
        break;
      }
      if (l & 0xC0) break;  // compression is not valid in a question
      pos += 1 + l;
    }
    if (!ok || pos + 4 > r) continue;
    uint16_t qtype = (uint16_t)((buf[pos] << 8) | buf[pos + 1]);
    uint16_t qclass = (uint16_t)((buf[pos + 2] << 8) | buf[pos + 3]);
    pos += 4;
    bool answer = qtype == 1 && qclass == 1;
    buf[2] = (uint8_t)(0x84 | (buf[2] & 0x01));  // response, authoritative, keep RD
    buf[3] = 0x80;                               // recursion "available", NOERROR
    buf[6] = 0;
    buf[7] = answer ? 1 : 0;
    buf[8] = buf[9] = buf[10] = buf[11] = 0;  // drop authority/additional (EDNS)
    if (answer) {
      static const uint8_t rr[12] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4};
      memcpy(buf + pos, rr, 12);
      memcpy(buf + pos + 12, &cfg_.ip, 4);
      pos += 16;
    }
    plat::s_sendto(dnsFd_, buf, (size_t)pos, (struct sockaddr *)&from, fl);
  }
}

// ---------------------------------------------------------------------------
// main loop
// ---------------------------------------------------------------------------

void Server::poll(int timeoutMs, std::mutex &lock) {
  fd_set rf, wf;
  FD_ZERO(&rf);
  FD_ZERO(&wf);
  int maxfd = -1;
  {
    std::lock_guard<std::mutex> g(lock);
    if (listenFd_ >= 0) {
      FD_SET(listenFd_, &rf);
      maxfd = listenFd_;
    }
    if (dnsFd_ >= 0) {
      FD_SET(dnsFd_, &rf);
      if (dnsFd_ > maxfd) maxfd = dnsFd_;
    }
    for (int i = 0; i < MAX_CONNS; i++) {
      Conn &c = conns_[i];
      if (c.st == CS_FREE) continue;
      FD_SET(c.fd, &rf);
      if (c.txOff < c.txLen || c.bodyLeft) FD_SET(c.fd, &wf);
      if (c.fd > maxfd) maxfd = c.fd;
    }
  }
  struct timeval tv;
  tv.tv_sec = 0;
  tv.tv_usec = timeoutMs * 1000;
  int r = plat::s_select(maxfd + 1, &rf, &wf, &tv);
  if (r < 0) {
    // Should not happen; do not spin if it does.
    tv.tv_sec = 0;
    tv.tv_usec = 5000;
    plat::s_select(0, nullptr, nullptr, &tv);
    FD_ZERO(&rf);
  }
  if (r > 0 && dnsFd_ >= 0 && FD_ISSET(dnsFd_, &rf)) handleDns();  // needs no lock

  std::lock_guard<std::mutex> g(lock);
  uint32_t now = plat::millis();
  if (r > 0) {
    // Read existing connections before accepting, so a recycled descriptor
    // number is never mistaken for a readable one.
    for (int i = 0; i < MAX_CONNS; i++) {
      Conn &c = conns_[i];
      if (c.st != CS_FREE && !c.dead && FD_ISSET(c.fd, &rf)) readConn(c, now);
    }
    if (FD_ISSET(listenFd_, &rf)) acceptNew(now);
  }
  for (int i = 0; i < MAX_CONNS; i++) {
    Conn &c = conns_[i];
    if (c.st == CS_FREE) continue;
    if (!c.dead && c.st != CS_REQ && c.st != CS_DRAIN) flush(c, now);
    if (!c.dead) {
      bool late = false;
      switch (c.st) {
        case CS_REQ: late = now - c.openedMs > REQ_TIMEOUT_MS; break;
        case CS_WS: late = now - c.lastRxMs > WS_IDLE_MS; break;
        default: late = (int32_t)(now - c.deadlineMs) >= 0; break;
      }
      if (late) {
        if (c.st != CS_DRAIN) stats_.timeouts++;
        c.dead = true;
      }
    }
    if (c.dead) closeConn(c);
  }
}

}  // namespace pc
