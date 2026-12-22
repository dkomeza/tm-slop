// HTTP + captive portal + WebSocket + DNS server in a single non-blocking
// select() loop over BSD sockets. Runs unchanged on lwIP (ESP32) and Linux.
//
// Everything a client can send is bounded: request size, header count, frame
// size, message rate, connection lifetime. Nothing here allocates, and no
// call made while holding the lock can block.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <mutex>

#include "../core/app.h"

namespace pc {

struct ServerConfig {
  uint32_t ip = 0;        // the console's address, network byte order
  uint32_t bindIp = 0;    // 0 = any interface
  uint16_t httpPort = 80;
  uint16_t dnsPort = 53;  // 0 = no DNS responder
  uint8_t maxWsPerIp = 2; // 0 = unlimited (simulator)
  const uint8_t *page = nullptr;  // gzip-compressed controller page
  size_t pageLen = 0;
};

struct ServerStats {
  uint32_t accepted, refused, httpRequests, wsOpened, wsClosed, wsMessages;
  uint32_t dnsQueries, protocolErrors, rateKicks, overflowKicks, timeouts, evictions;
};

class Server : public Outbox {
 public:
  bool begin(const ServerConfig &cfg, App *app);

  // One pass: wait up to timeoutMs for network activity with the lock
  // released, then take it and handle whatever is ready.
  void poll(int timeoutMs, std::mutex &lock);

  // Outbox (called with the lock held, from any thread).
  void send(uint32_t conn, const uint8_t *data, size_t len) override;
  void kick(uint32_t conn) override;

  const ServerStats &stats() const { return stats_; }
  int wsCount() const;
  int connCount() const;

 private:
  // Must hold the 1 KB canvas snapshot frame plus a few queued messages.
  static constexpr int TX_CAP = 1792;
  static constexpr int RX_CAP = 256;
  enum : uint8_t { CS_FREE, CS_REQ, CS_RESP, CS_WS, CS_DRAIN };

  struct Conn {
    int fd;
    uint8_t st;
    bool wsOpen;        // App::onOpen was delivered, onClose is owed
    bool closeAfterTx;  // flush, then close politely
    bool dead;          // close at the end of this pass
    uint32_t gen;
    uint32_t ip;
    uint32_t openedMs, lastRxMs, deadlineMs;
    // HTTP request parsing
    bool firstLine, lineTrunc, isHead, upgradeWs, wsVersionOk;
    uint16_t errStatus;
    uint16_t lineLen, hdrBytes;
    char line[200];
    char path[48];
    char host[48];
    char wsKey[32];
    // output: tx[] first, then the static body
    uint16_t txLen, txOff;
    const uint8_t *body;
    size_t bodyLeft;
    uint8_t tx[TX_CAP];
    // WebSocket input
    uint16_t rxLen;
    uint8_t rx[RX_CAP];
    uint32_t rateWindowMs;
    uint16_t rateBytes, rateMsgs;
  };
  struct IpEntry {
    uint32_t ip;
    uint32_t until;
  };

  uint32_t handleOf(const Conn &c) const {
    return (c.gen << 8) | (uint32_t)(&c - conns_);
  }
  Conn *lookup(uint32_t handle);
  void acceptNew(uint32_t now);
  void closeConn(Conn &c);
  void readConn(Conn &c, uint32_t now);
  void feedRequest(Conn &c, const uint8_t *p, int n, uint32_t now);
  void requestLine(Conn &c, uint32_t now);
  void route(Conn &c, uint32_t now);
  void upgrade(Conn &c, uint32_t now);
  void respond(Conn &c, uint32_t now, int status, const char *ctype, const char *extraHdr,
               const uint8_t *body, size_t len, bool copyBody);
  void redirect(Conn &c, uint32_t now, const char *where);
  void parseFrames(Conn &c, uint32_t now);
  void wsClose(Conn &c, uint16_t code);
  bool txAppend(Conn &c, const uint8_t *p, size_t n);
  void flush(Conn &c, uint32_t now);
  void handleDns();
  bool inTable(IpEntry *t, int n, uint32_t ip, uint32_t now) const;
  void addTable(IpEntry *t, int n, uint32_t ip, uint32_t until);
  void delTable(IpEntry *t, int n, uint32_t ip);

  ServerConfig cfg_;
  App *app_ = nullptr;
  int listenFd_ = -1;
  int dnsFd_ = -1;
  char ipStr_[20];
  char portal_[40];
  Conn conns_[MAX_CONNS];
  IpEntry released_[16];  // phones told the OS "this network is fine"
  IpEntry penalty_[8];    // addresses kicked for flooding
  ServerStats stats_;
};

}  // namespace pc
