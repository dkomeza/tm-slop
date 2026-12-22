#include <string.h>

#include "games.h"

namespace pc {

const RGB PAINT_PALETTE[PAINT_COLOURS] = {
    {0, 0, 0},       // 0 black (eraser)
    {255, 255, 255}, // 1 white
    {255, 0, 0},     // 2 red
    {255, 110, 0},   // 3 orange
    {255, 220, 0},   // 4 yellow
    {0, 220, 40},    // 5 green
    {0, 220, 220},   // 6 cyan
    {0, 70, 255},    // 7 blue
    {150, 40, 255},  // 8 purple
    {255, 60, 180},  // 9 pink
    {130, 65, 15},   // 10 brown
    {0, 90, 25},     // 11 dark green
    {0, 25, 120},    // 12 navy
    {110, 110, 110}, // 13 grey
    {255, 170, 110}, // 14 peach
    {150, 255, 0},   // 15 lime
};

void PaintGame::init() {
  memset(canvas_, 0, sizeof(canvas_));
  memset(flash_, 0, sizeof(flash_));
  // A faint invitation that the first scribbles will cover.
  const char *hint = "DRAW!";
  int x0 = (W - 29) / 2, y0 = 12;
  for (int k = 0; hint[k]; k++)
    for (int col = 0; col < 5; col++)
      for (int row = 0; row < 7; row++)
        if (font5Pixel(hint[k], col, row)) canvas_[(y0 + row) * W + x0 + k * 6 + col] = 13;
}

void PaintGame::start(App &, uint32_t now, bool) {
  for (int i = 0; i < MAX_PLAYERS; i++) ink_[i] = INK_CAPACITY * 1000;
  lastInkMs_ = now;
  lastActivity_ = now;
  lastFlush_ = now;
  nPending_ = 0;
  memset(flash_, 0, sizeof(flash_));
}

void PaintGame::onJoin(App &, int slot, uint32_t) {
  // A fresh arrival starts half full so rejoining is not an ink refill.
  if (ink_[slot] > INK_CAPACITY * 500) ink_[slot] = INK_CAPACITY * 500;
}

void PaintGame::sendSnapshot(App &a, int slot) {
  uint8_t msg[1 + CELLS / 2];
  msg[0] = S_CANVAS;
  for (int k = 0; k < CELLS / 2; k++)
    msg[1 + k] = (uint8_t)((canvas_[2 * k] << 4) | (canvas_[2 * k + 1] & 15));
  a.sendTo(slot, msg, sizeof(msg));
}

int PaintGame::onPixels(App &a, int slot, const uint8_t *xyc, int n, uint32_t now) {
  int accepted = 0;
  for (int k = 0; k < n; k++) {
    uint8_t x = xyc[3 * k], y = xyc[3 * k + 1], c = xyc[3 * k + 2];
    if (x >= W || y >= H || c >= PAINT_COLOURS) continue;
    int cell = y * W + x;
    if (canvas_[cell] == c) continue;
    if (ink_[slot] < 1000) break;  // out of ink: the rest is dropped
    ink_[slot] -= 1000;
    canvas_[cell] = c;
    flash_[cell] = 8;
    if (nPending_ == (int)(sizeof(pending_) / sizeof(pending_[0]))) flush(a);
    pending_[nPending_++] = Delta{x, y, c};
    accepted++;
  }
  if (accepted) lastActivity_ = now;
  return accepted;
}

void PaintGame::flush(App &a) {
  int done = 0;
  while (done < nPending_) {
    int n = nPending_ - done;
    if (n > 80) n = 80;
    uint8_t msg[2 + 3 * 80];
    msg[0] = S_PIXELS;
    msg[1] = (uint8_t)n;
    for (int k = 0; k < n; k++) {
      msg[2 + 3 * k] = pending_[done + k].x;
      msg[3 + 3 * k] = pending_[done + k].y;
      msg[4 + 3 * k] = pending_[done + k].c;
    }
    a.broadcast(msg, (size_t)(2 + 3 * n));
    done += n;
  }
  nPending_ = 0;
}

void PaintGame::tick(App &a, uint32_t now) {
  uint32_t dt = now - lastInkMs_;
  if (dt > 1000) dt = 1000;
  lastInkMs_ = now;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    ink_[i] += (int32_t)dt * INK_PER_SECOND;
    if (ink_[i] > INK_CAPACITY * 1000) ink_[i] = INK_CAPACITY * 1000;
  }
  if (now - lastFade_ >= 16) {  // fresh pixels sparkle white for a moment
    lastFade_ = now;
    for (int c = 0; c < CELLS; c++)
      if (flash_[c]) flash_[c]--;
  }
  if (nPending_ && now - lastFlush_ >= 50) {
    flush(a);
    lastFlush_ = now;
  }
}

void PaintGame::render(App &, Frame &f, uint32_t) {
  for (int c = 0; c < CELLS; c++) {
    RGB col = PAINT_PALETTE[canvas_[c] & 15];
    if (flash_[c]) col = mix(col, RGB{255, 255, 255}, flash_[c] * 24);
    f.setCell(c, col);
  }
}

}  // namespace pc
