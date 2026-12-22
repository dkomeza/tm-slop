// Linux build of the console: the same App and Server as the firmware, with
// the LED panel replaced by PNG screenshots.
//
//   party_sim serve [--port N] [--dns-port N] [--per-ip N] [--ws-per-ip N]
//                   [--seed N] [--speed N] [--no-qr]
//       Runs the real server on localhost. Commands on stdin:
//         shot <file.png> | btn enc | btn sw1 | stats | quit
//   party_sim shots <dir>     scripted players, one PNG per screen
//   party_sim soak <minutes>  random and hostile input against App, no network
#include <cmath>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../../src/core/app.h"
#include "../../src/core/games.h"
#include "../../src/net/plat.h"
#include "../../src/net/server.h"
#include "../../src/web/page_gz.h"

using namespace pc;

// ---- PNG (stored deflate, no dependencies) ---------------------------------

static uint32_t crcTable[256];
static void crcInit() {
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    crcTable[n] = c;
  }
}
static uint32_t crc(const uint8_t *p, size_t n, uint32_t c = 0xFFFFFFFFu) {
  for (size_t i = 0; i < n; i++) c = crcTable[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return c;
}
static void put32(std::vector<uint8_t> &v, uint32_t x) {
  for (int i = 3; i >= 0; i--) v.push_back((uint8_t)(x >> (8 * i)));
}
static void chunk(std::vector<uint8_t> &out, const char *type, const std::vector<uint8_t> &data) {
  put32(out, (uint32_t)data.size());
  std::vector<uint8_t> td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  out.insert(out.end(), td.begin(), td.end());
  put32(out, crc(td.data(), td.size()) ^ 0xFFFFFFFFu);
}
static bool writePng(const char *path, const uint8_t *rgb, int w, int h) {
  std::vector<uint8_t> raw;
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), rgb + (size_t)y * w * 3, rgb + (size_t)(y + 1) * w * 3);
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  uint32_t a = 1, b = 0;
  for (uint8_t v : raw) {
    a = (a + v) % 65521;
    b = (b + a) % 65521;
  }
  for (size_t pos = 0; pos < raw.size();) {
    size_t n = raw.size() - pos > 65535 ? 65535 : raw.size() - pos;
    z.push_back(pos + n == raw.size() ? 1 : 0);
    z.push_back((uint8_t)n);
    z.push_back((uint8_t)(n >> 8));
    z.push_back((uint8_t)~n);
    z.push_back((uint8_t)(~n >> 8));
    z.insert(z.end(), raw.begin() + (long)pos, raw.begin() + (long)(pos + n));
    pos += n;
  }
  put32(z, (b << 16) | a);
  std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<uint8_t> ihdr;
  put32(ihdr, (uint32_t)w);
  put32(ihdr, (uint32_t)h);
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
  chunk(out, "IHDR", ihdr);
  chunk(out, "IDAT", z);
  chunk(out, "IEND", {});
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  fwrite(out.data(), 1, out.size(), f);
  fclose(f);
  return true;
}

// What the panel driver does to one 8-bit channel value: the HUB75 library
// maps it through a CIE 1931 lightness curve to 16 bits and keeps the top
// `bits` of that (PANEL_COLOR_DEPTH in config.h). Returned as the 8-bit value
// that would look the same, so dim colours that the panel rounds to black
// are black in the screenshot too. Set PANEL_BITS=6 (or 5..8) to use it.
static uint8_t panelLevel(uint8_t v, int bits) {
  if (bits <= 0) return v;
  double L = v * 100.0 / 255.0;
  double Y = L <= 8.0 ? L / 903.3 : pow((L + 16.0) / 116.0, 3.0);
  uint32_t y16 = (uint32_t)(Y * 65535.0 + 0.5);
  y16 = (y16 >> (16 - bits)) << (16 - bits);
  Y = y16 / 65535.0;
  L = Y <= 0.008856 ? Y * 903.3 : 116.0 * cbrt(Y) - 16.0;
  int o = (int)(L * 255.0 / 100.0 + 0.5);
  return (uint8_t)(o < 0 ? 0 : o > 255 ? 255 : o);
}

// Render the frame the way the panel looks: round LEDs with dark gaps.
static bool saveFrame(const Frame &f, const char *path, bool dots = true) {
  static const int panelBits = getenv("PANEL_BITS") ? atoi(getenv("PANEL_BITS")) : 0;
  const int S = 12;
  int w = W * S, h = H * S;
  std::vector<uint8_t> img((size_t)w * h * 3, 6);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      for (int j = 0; j < S; j++)
        for (int i = 0; i < S; i++) {
          float dx = i + 0.5f - S / 2.0f, dy = j + 0.5f - S / 2.0f;
          float d2 = dx * dx + dy * dy, r = S * 0.36f;
          float k = !dots ? 1.0f : d2 <= r * r ? 1.0f : d2 <= (r + 1.5f) * (r + 1.5f) ? 0.35f : 0.0f;
          if (k <= 0) continue;
          uint8_t *p = &img[((size_t)(y * S + j) * w + x * S + i) * 3];
          for (int c = 0; c < 3; c++) {
            int v = (int)(panelLevel(f.px[y][x][c], panelBits) * k);
            if (v > p[c]) p[c] = (uint8_t)v;
          }
        }
  return writePng(path, img.data(), w, h);
}

// ---- scripted harness (no network) -------------------------------------------

struct FakeOut : public Outbox {
  uint64_t counts[256] = {0};
  uint64_t bad = 0, kicks = 0;
  uint32_t tokens[MAX_CONNS] = {0};
  int slots[MAX_CONNS];
  uint8_t lastState[MAX_CONNS][ST_LEN];
  FakeOut() {
    for (int &s : slots) s = -1;
    memset(lastState, 0, sizeof(lastState));
  }
  void send(uint32_t conn, const uint8_t *d, size_t n) override {
    if (n < 1) {
      bad++;
      return;
    }
    counts[d[0]]++;
    uint32_t idx = conn & 0xFF;
    bool ok = true;
    switch (d[0]) {
      case S_WELCOME:
        ok = n == 11 && d[2] < MAX_PLAYERS;
        if (ok && idx < MAX_CONNS) {
          slots[idx] = d[2];
          tokens[idx] = d[6] | (d[7] << 8) | (d[8] << 16) | ((uint32_t)d[9] << 24);
        }
        break;
      case S_STATE:
        ok = n == ST_LEN && d[ST_MODE] <= MODE_RESULTS && d[ST_NPLAYERS] <= MAX_PLAYERS;
        if (ok && idx < MAX_CONNS) memcpy(lastState[idx], d, ST_LEN);
        break;
      case S_EVENT: ok = n == 3 && d[1] >= 1 && d[1] <= 9; break;
      case S_PONG: ok = n == 3; break;
      case S_FULL: ok = n == 2 && d[1] >= 1; break;
      case S_REPLACED: ok = n == 1; break;
      case S_CANVAS: ok = n == 1 + CELLS / 2; break;
      case S_PIXELS:
        ok = n >= 5 && n == (size_t)(2 + 3 * d[1]);
        for (size_t k = 0; ok && k < d[1]; k++)
          ok = d[2 + 3 * k] < W && d[3 + 3 * k] < H && d[4 + 3 * k] < PAINT_COLOURS;
        break;
      case S_SCORES: ok = n >= 3 && d[2] <= MAX_PLAYERS && n == (size_t)(3 + 3 * d[2]); break;
      default: ok = false;
    }
    if (!ok) bad++;
  }
  void kick(uint32_t) override { kicks++; }
};

static App app;
static Frame frame;

static void hello(uint32_t conn, uint32_t token = 0) {
  uint8_t m[6] = {C_HELLO, PROTO_VERSION, (uint8_t)token, (uint8_t)(token >> 8),
                  (uint8_t)(token >> 16), (uint8_t)(token >> 24)};
  app.onMessage(conn, m, 6);
}
static void msg2(uint32_t conn, uint8_t type, uint8_t arg) {
  uint8_t m[2] = {type, arg};
  app.onMessage(conn, m, 2);
}

static int cmdShots(const char *dir) {
  FakeOut out;
  AppConfig cfg;
  cfg.maxPlayersPerIp = 0;
  app.begin(12345, &out, cfg);
  uint32_t now = 1000;
  uint32_t seed = 99;
  auto rnd = [&seed]() {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
  };
  auto shot = [&](const char *name) {
    app.render(frame);
    std::string p = std::string(dir) + "/" + name + ".png";
    if (!saveFrame(frame, p.c_str())) {
      fprintf(stderr, "cannot write %s (does the directory exist?)\n", p.c_str());
      exit(1);
    }
    printf("wrote %s\n", p.c_str());
  };
  // steer: players turn at random now and then
  auto run = [&](uint32_t ms, int nPlayers, int turnEvery) {
    for (uint32_t t = 0; t < ms; t += 16) {
      now += 16;
      for (int i = 0; i < nPlayers; i++)
        if (turnEvery && rnd() % (uint32_t)turnEvery == 0)
          msg2(0x100 + (uint32_t)i, C_DIR, (uint8_t)(rnd() % 4));
      app.tick(now);
    }
  };
  auto conn = [](int i) { return (uint32_t)(0x100 + i); };

  run(500, 0, 0);
  shot("01_attract_join");
  run(13000, 0, 0);
  shot("02_attract_demo");

  for (int i = 0; i < 5; i++) {
    app.onOpen(conn(i), 0x0100007Fu);
    hello(conn(i));
  }
  run(300, 0, 0);
  shot("03_lobby_waiting");
  msg2(conn(0), C_VOTE, GAME_SNAKE);
  msg2(conn(1), C_VOTE, GAME_SNAKE);
  msg2(conn(2), C_VOTE, GAME_TRON);
  msg2(conn(3), C_VOTE, GAME_SNAKE);
  run(2000, 0, 0);
  app.button(Button::Encoder);
  app.button(Button::Encoder);
  run(300, 0, 0);
  shot("04_lobby_votes");
  run(11000, 0, 0);
  if (app.mode() != MODE_GAME || app.gameId() != GAME_SNAKE) {
    printf("FAIL: expected snake to start, mode=%d game=%d\n", app.mode(), app.gameId());
    return 1;
  }
  run(900, 5, 0);
  shot("05_snake_spawn");
  run(40000, 5, 40);
  shot("06_snake_mid");
  run(72000, 5, 40);
  shot("07_snake_last_seconds");
  run(9000, 5, 40);
  if (app.mode() != MODE_RESULTS) {
    printf("FAIL: expected results, mode=%d\n", app.mode());
    return 1;
  }
  run(1500, 0, 0);
  shot("08_results");
  run(9000, 0, 0);

  // Three more players, then paint.
  for (int i = 5; i < 8; i++) {
    app.onOpen(conn(i), 0x0100007Fu);
    hello(conn(i));
  }
  run(200, 0, 0);
  for (int i = 0; i < 8; i++) msg2(conn(i), C_VOTE, GAME_PAINT);
  shot("09_lobby_full");
  run(4000, 0, 0);
  if (app.gameId() != GAME_PAINT || app.mode() != MODE_GAME) {
    printf("FAIL: expected paint\n");
    return 1;
  }
  // Everyone scribbles a wandering line in their own colour.
  int px[8], py[8];
  for (int i = 0; i < 8; i++) {
    px[i] = 6 + i * 7;
    py[i] = 4 + (i * 5) % 22;
  }
  for (int step = 0; step < 400; step++) {
    for (int i = 0; i < 8; i++) {
      px[i] += (int)(rnd() % 3) - 1;
      py[i] += (int)(rnd() % 3) - 1;
      if (px[i] < 0) px[i] = 0;
      if (px[i] >= W) px[i] = W - 1;
      if (py[i] < 0) py[i] = 0;
      if (py[i] >= H) py[i] = H - 1;
      uint8_t m[5] = {C_PIX, 1, (uint8_t)px[i], (uint8_t)py[i], (uint8_t)(2 + i)};
      app.onMessage(conn(i), m, 5);
    }
    now += 30;
    app.tick(now);
  }
  shot("10_paint");
  app.button(Button::Sw1);  // back to the lobby

  run(300, 0, 0);
  for (int i = 0; i < 8; i++) msg2(conn(i), C_VOTE, GAME_TRON);
  run(4200, 0, 0);
  if (app.gameId() != GAME_TRON || app.mode() != MODE_GAME) {
    printf("FAIL: expected tron\n");
    return 1;
  }
  run(900, 0, 0);
  shot("11_tron_countdown");
  run(4200, 8, 25);
  shot("12_tron_race");
  for (int k = 0; k < 2000 && app.mode() == MODE_GAME; k++) {
    run(48, 8, 25);
    uint8_t ph = out.lastState[0][ST_PHASE];
    if (ph == TronGame::PH_OVER) break;
  }
  run(700, 0, 0);
  shot("13_tron_round_over");
  for (int k = 0; k < 20000 && app.mode() == MODE_GAME; k++) run(48, 8, 25);
  run(1500, 0, 0);
  shot("14_tron_results");

  // Text-only layouts for when the QR code is switched off.
  FakeOut out2;
  cfg.showQr = false;
  app.begin(777, &out2, cfg);
  now = 1000;
  run(500, 0, 0);
  shot("15_attract_join_noqr");
  for (int i = 0; i < 3; i++) {
    app.onOpen(conn(i), 0x0100007Fu);
    hello(conn(i));
  }
  msg2(conn(0), C_VOTE, GAME_PAINT);
  run(1500, 0, 0);
  shot("16_lobby_noqr");

  printf("messages: bad=%llu kicks=%llu\n", (unsigned long long)out.bad, (unsigned long long)out.kicks);
  return out.bad ? 1 : 0;
}

// Random, mostly hostile traffic straight into App. Run under ASan/UBSan.
static int cmdSoak(int minutes) {
  FakeOut out;
  AppConfig cfg;
  uint32_t seed = 2463534242u;
  auto rnd = [&seed]() {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
  };
  uint64_t ticks = 0, msgs = 0;
  int modesSeen[3] = {0, 0, 0}, gamesSeen[3] = {0, 0, 0};
  for (int pass = 0; pass < 2; pass++) {
    cfg.maxPlayersPerIp = pass == 0 ? 0 : 1;
    app.begin(rnd(), &out, cfg);
    uint32_t conns[MAX_CONNS] = {0};
    uint32_t gen = 1;
    uint32_t now = 5000;
    uint32_t end = now + (uint32_t)minutes * 60000u / 2;
    while (now < end) {
      now += 16;
      int ops = (int)(rnd() % 6);
      for (int k = 0; k < ops; k++) {
        uint32_t i = rnd() % MAX_CONNS;
        uint32_t r = rnd() % 1000;
        if (!conns[i]) {
          if (r < 60) {
            conns[i] = (gen++ << 8) | i;
            out.slots[i] = -1;
            app.onOpen(conns[i], 0x0A000000u + (rnd() % 10));
            if (rnd() % 8) hello(conns[i], rnd() % 3 ? 0 : out.tokens[rnd() % MAX_CONNS]);
          }
          continue;
        }
        if (r < 6) {
          app.onClose(conns[i]);
          conns[i] = 0;
        } else if (r < 400) {
          msg2(conns[i], C_DIR, (uint8_t)(rnd() % 4));
        } else if (r < 470) {
          msg2(conns[i], C_VOTE, (uint8_t)(rnd() % 3));
        } else if (r < 480) {
          msg2(conns[i], C_EXIT, (uint8_t)(rnd() % 2));
        } else if (r < 700) {
          uint8_t m[2 + 3 * MAX_PIX_PER_MSG];
          int n = 1 + (int)(rnd() % MAX_PIX_PER_MSG);
          m[0] = C_PIX;
          m[1] = (uint8_t)n;
          for (int q = 0; q < n; q++) {
            m[2 + 3 * q] = (uint8_t)(rnd() % (W + 4));
            m[3 + 3 * q] = (uint8_t)(rnd() % (H + 4));
            m[4 + 3 * q] = (uint8_t)(rnd() % 18);
          }
          app.onMessage(conns[i], m, (size_t)(2 + 3 * n));
        } else if (r < 760) {
          uint8_t m[3] = {C_PING, (uint8_t)rnd(), (uint8_t)rnd()};
          app.onMessage(conns[i], m, 3);
        } else if (r < 800) {
          hello(conns[i], rnd());
        } else {
          // garbage of any length, including stale and bogus handles
          uint8_t m[80];
          size_t n = rnd() % sizeof(m);
          for (size_t q = 0; q < n; q++) m[q] = (uint8_t)rnd();
          if (n && rnd() % 2) m[0] = (uint8_t)(1 + rnd() % 6);
          uint32_t h = rnd() % 4 == 0 ? rnd() : conns[i];
          app.onMessage(h, m, n);
        }
        msgs++;
      }
      if (rnd() % 4000 == 0) app.button(rnd() % 2 ? Button::Encoder : Button::Sw1);
      app.tick(now);
      if (ticks % 3 == 0) app.render(frame);
      ticks++;
      modesSeen[app.mode()]++;
      if (app.mode() == MODE_GAME) gamesSeen[app.gameId()]++;
      if (!app.selfCheck()) {
        printf("FAIL: selfCheck at t=%u pass=%d mode=%d game=%d\n", now, pass, app.mode(), app.gameId());
        return 1;
      }
      // Occasionally everyone leaves, so attract mode gets exercised too.
      if (rnd() % 20000 == 0) {
        for (int i = 0; i < MAX_CONNS; i++)
          if (conns[i]) {
            app.onClose(conns[i]);
            conns[i] = 0;
          }
        for (int q = 0; q < 2500; q++) {
          now += 16;
          app.tick(now);
          app.render(frame);
          if (!app.selfCheck()) {
            printf("FAIL: selfCheck in attract\n");
            return 1;
          }
        }
      }
    }
  }
  printf("soak ok: ticks=%llu msgs=%llu bad_out=%llu kicks=%llu\n", (unsigned long long)ticks,
         (unsigned long long)msgs, (unsigned long long)out.bad, (unsigned long long)out.kicks);
  printf("  time in lobby/game/results: %d/%d/%d  snake/paint/tron: %d/%d/%d\n", modesSeen[0],
         modesSeen[1], modesSeen[2], gamesSeen[0], gamesSeen[1], gamesSeen[2]);
  printf("  out: welcome=%llu state=%llu event=%llu full=%llu replaced=%llu canvas=%llu pixels=%llu scores=%llu\n",
         (unsigned long long)out.counts[S_WELCOME], (unsigned long long)out.counts[S_STATE],
         (unsigned long long)out.counts[S_EVENT], (unsigned long long)out.counts[S_FULL],
         (unsigned long long)out.counts[S_REPLACED], (unsigned long long)out.counts[S_CANVAS],
         (unsigned long long)out.counts[S_PIXELS], (unsigned long long)out.counts[S_SCORES]);
  bool covered = modesSeen[0] && modesSeen[1] && modesSeen[2] && gamesSeen[0] && gamesSeen[1] && gamesSeen[2];
  if (!covered) printf("FAIL: not every mode was reached\n");
  return (out.bad || !covered) ? 1 : 0;
}

// ---- live server --------------------------------------------------------------

static std::mutex g_lock;
static Server g_server;
static std::atomic<bool> g_quit{false};

static int cmdServe(int argc, char **argv) {
  ServerConfig sc;
  AppConfig ac;
  sc.httpPort = 8080;
  sc.dnsPort = 5354;
  sc.maxWsPerIp = 0;
  ac.maxPlayersPerIp = 0;
  uint32_t seed = 1, speed = 1;
  for (int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() { return i + 1 < argc ? atoi(argv[++i]) : 0; };
    if (a == "--port") sc.httpPort = (uint16_t)val();
    else if (a == "--dns-port") sc.dnsPort = (uint16_t)val();
    else if (a == "--per-ip") ac.maxPlayersPerIp = (uint8_t)val();
    else if (a == "--ws-per-ip") sc.maxWsPerIp = (uint8_t)val();
    else if (a == "--seed") seed = (uint32_t)val();
    else if (a == "--speed") speed = (uint32_t)val();
    else if (a == "--no-qr") ac.showQr = false;
    else {
      fprintf(stderr, "unknown option %s\n", a.c_str());
      return 2;
    }
  }
  signal(SIGPIPE, SIG_IGN);
  sc.ip = inet_addr("127.0.0.1");
  sc.bindIp = htonl(INADDR_ANY);
  sc.page = PAGE_GZ;
  sc.pageLen = PAGE_GZ_LEN;
  app.begin(seed, &g_server, ac);
  if (!g_server.begin(sc, &app)) {
    perror("server begin");
    return 1;
  }
  printf("serving http://127.0.0.1:%u/  (dns udp %u)\n", sc.httpPort, sc.dnsPort);
  fflush(stdout);

  std::thread net([] {
    while (!g_quit) g_server.poll(5, g_lock);
  });

  uint32_t t0 = plat::millis();
  uint64_t frames = 0;
  uint32_t worstFrame = 0, lastFrame = t0;
  char line[256];
  size_t ll = 0;
  while (!g_quit) {
    uint32_t real = plat::millis();
    if (real - lastFrame > worstFrame && frames > 10) worstFrame = real - lastFrame;
    lastFrame = real;
    {
      std::lock_guard<std::mutex> g(g_lock);
      app.tick(1000 + (real - t0) * speed);
      app.render(frame);
    }
    frames++;
    // stdin commands
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(0, &rf);
    struct timeval tv = {0, 16000};
    if (select(1, &rf, nullptr, nullptr, &tv) > 0) {
      char ch;
      ssize_t r = read(0, &ch, 1);
      if (r <= 0) {
        g_quit = true;
      } else if (ch != '\n') {
        if (ll < sizeof(line) - 1) line[ll++] = ch;
      } else {
        line[ll] = 0;
        ll = 0;
        std::lock_guard<std::mutex> g(g_lock);
        if (!strncmp(line, "shot ", 5)) {
          app.render(frame);
          printf("%s %s\n", saveFrame(frame, line + 5) ? "ok" : "ERR", line + 5);
        } else if (!strcmp(line, "btn enc")) {
          app.button(Button::Encoder);
          printf("ok\n");
        } else if (!strcmp(line, "btn sw1")) {
          app.button(Button::Sw1);
          printf("ok\n");
        } else if (!strcmp(line, "stats")) {
          const ServerStats &s = g_server.stats();
          printf("{\"accepted\":%u,\"refused\":%u,\"http\":%u,\"wsOpened\":%u,\"wsClosed\":%u,"
                 "\"wsMessages\":%u,\"dns\":%u,\"protocolErrors\":%u,\"rateKicks\":%u,"
                 "\"overflowKicks\":%u,\"timeouts\":%u,\"evictions\":%u,\"conns\":%d,\"ws\":%d,"
                 "\"online\":%d,\"waiting\":%d,\"mode\":%d,\"game\":%d,\"frames\":%llu,"
                 "\"worstFrameMs\":%u,\"selfCheck\":%s}\n",
                 s.accepted, s.refused, s.httpRequests, s.wsOpened, s.wsClosed, s.wsMessages,
                 s.dnsQueries, s.protocolErrors, s.rateKicks, s.overflowKicks, s.timeouts,
                 s.evictions, g_server.connCount(), g_server.wsCount(), app.onlineCount(),
                 app.waitingCount(), app.mode(), app.gameId(), (unsigned long long)frames,
                 worstFrame, app.selfCheck() ? "true" : "false");
          worstFrame = 0;
        } else if (!strcmp(line, "quit")) {
          g_quit = true;
        } else {
          printf("ERR unknown command\n");
        }
        fflush(stdout);
      }
    }
  }
  net.join();
  return 0;
}

int main(int argc, char **argv) {
  crcInit();
  setvbuf(stdout, nullptr, _IOLBF, 0);
  if (argc >= 3 && !strcmp(argv[1], "shots")) return cmdShots(argv[2]);
  if (argc >= 3 && !strcmp(argv[1], "soak")) return cmdSoak(atoi(argv[2]));
  if (argc >= 2 && !strcmp(argv[1], "serve")) return cmdServe(argc, argv);
  fprintf(stderr, "usage: party_sim serve [options] | shots <dir> | soak <minutes>\n");
  return 2;
}
