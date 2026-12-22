// Wire protocol between the phone page and the console, plus shared limits.
// Every WebSocket message is binary; byte 0 is the type. web/index.html
// mirrors these numbers - keep the two in sync.
#pragma once

#include <stdint.h>

namespace pc {

// ---- limits ---------------------------------------------------------------
// 8 phones: the DHCP server compiled into the ESP32 Arduino core only tracks
// 8 leases (CONFIG_LWIP_DHCPS_MAX_STATION_NUM=8), so the soft AP is capped at
// 8 stations and the console at 8 players. See README "Player limit".
constexpr int MAX_PLAYERS = 8;
// lwIP gives us 16 sockets. 1 listener + 1 DNS + 13 clients leaves one spare.
constexpr int MAX_CONNS = 13;
// WebSockets: 8 players plus a couple of connections that are mid-handover
// (a phone reconnecting before its old socket has timed out).
constexpr int MAX_WS = MAX_PLAYERS + 2;

constexpr uint8_t PROTO_VERSION = 1;

// ---- phone -> console -------------------------------------------------------
enum : uint8_t {
  C_HELLO = 0x01,  // ver, token[4] (0 = new player)
  C_DIR = 0x02,    // dir: 0 up, 1 right, 2 down, 3 left
  C_VOTE = 0x03,   // game id 0..2
  C_PIX = 0x04,    // n, n * (x, y, colour)   n <= MAX_PIX_PER_MSG
  C_PING = 0x05,   // seq[2]
  C_EXIT = 0x06,   // 1 = vote to end the current game, 0 = retract
};
constexpr int MAX_PIX_PER_MSG = 16;
constexpr int MAX_CLIENT_MSG = 2 + 3 * MAX_PIX_PER_MSG;  // 50 bytes

// ---- console -> phone -------------------------------------------------------
enum : uint8_t {
  S_WELCOME = 0x81,   // ver, slot, r, g, b, token[4], maxPlayers
  S_STATE = 0x82,     // see StateMsg below
  S_EVENT = 0x83,     // kind, arg
  S_PONG = 0x84,      // seq[2]
  S_FULL = 0x85,      // queue position (1 = next in line)
  S_REPLACED = 0x86,  // this controller was taken over by another tab
  S_CANVAS = 0x87,    // 1024 bytes, two 4-bit pixels per byte, row-major
  S_PIXELS = 0x88,    // n, n * (x, y, colour)
  S_SCORES = 0x89,    // winner slot (255 none), n, n * (slot, score[2])
};

enum : uint8_t { MODE_LOBBY = 0, MODE_GAME = 1, MODE_RESULTS = 2 };
enum : uint8_t { GAME_SNAKE = 0, GAME_PAINT = 1, GAME_TRON = 2, GAME_COUNT = 3 };
enum : uint8_t { DIR_UP = 0, DIR_RIGHT = 1, DIR_DOWN = 2, DIR_LEFT = 3 };

enum : uint8_t {
  EV_SPAWN = 1,
  EV_EAT = 2,
  EV_DIE = 3,
  EV_KILL = 4,
  EV_GO = 5,         // round started
  EV_ROUND_WIN = 6,  // you won the round
  EV_COUNT = 7,      // countdown tick, arg = seconds left
  EV_GAME_START = 8, // arg = game id
  EV_YOU_WIN = 9,    // you won the whole game
};

// S_STATE layout (20 bytes).
enum : uint8_t {
  ST_TYPE = 0,
  ST_MODE = 1,
  ST_GAME = 2,   // lobby: currently leading game, or 255
  ST_PHASE = 3,  // tron: 0 countdown, 1 racing, 2 round over
  ST_FLAGS = 4,
  ST_SCORE_LO = 5,
  ST_SCORE_HI = 6,
  ST_RANK = 7,       // 1-based, 0 = unranked
  ST_NPLAYERS = 8,   // players currently online
  ST_TIME = 9,       // seconds left (lobby countdown / game clock), 255 = none
  ST_VOTES = 10,     // 3 bytes: votes per game
  ST_MYVOTE = 13,    // 255 = none
  ST_EXITVOTES = 14,
  ST_EXITNEED = 15,
  ST_ROUND = 16,
  ST_ROUNDS = 17,
  ST_ONLINE = 18,  // bitmask of online player slots
  ST_WINNER = 19,  // results: winner slot, 255 = none
  ST_LEN = 20,
};
enum : uint8_t {
  FL_ALIVE = 1,    // you have something on screen right now
  FL_WAITING = 2,  // you join at the next round / respawn
  FL_EXIT = 4,     // you voted to end the game
};

// Paint: 16-colour palette and the per-player ink budget that stops one
// phone from wiping the canvas.
constexpr int PAINT_COLOURS = 16;
constexpr int INK_CAPACITY = 120;   // pixels
constexpr int INK_PER_SECOND = 40;  // pixels

}  // namespace pc
