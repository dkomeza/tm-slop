// Platform interface of the engine. The board implementation is in
// tm-slop.ino, the PC test harness in tools/host.

#ifndef HEADER_ISYSTEME32
#define HEADER_ISYSTEME32

#ifdef __cplusplus
extern "C" {
#endif

// Memory for the zone allocator. Called once.
void* I_ZoneBase(unsigned int* size);

// Time in 1/35 s tics.
int I_GetTime_e32(void);

// Called while the game waits for the next tic.
void I_Yield(void);

// Post pending key events with D_PostEvent().
void I_ProcessKeyEvents(void);

// Buttons and knob on the board.
#define BOARD_FIRE 1
#define BOARD_WALK 2
int I_BoardButtons(void);
int I_BoardKnob(void);      // 0-4095, or -1 without a knob

// Show a finished 64x32 RGB888 frame.
void I_ShowPanel(const unsigned char* rgb);

void I_Error(const char *error, ...) __attribute__((noreturn, format(printf, 1, 2)));

// One line of log output, without the newline.
void I_Print(const char* line);

// Save games and settings, about 1 KB.
void SramRead(unsigned char* dst, unsigned int size, unsigned int offset);
void SramWrite(const unsigned char* src, unsigned int size, unsigned int offset);

#ifdef __cplusplus
}
#endif

#endif
