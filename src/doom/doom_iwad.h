// Game data, compiled in from doom_wad_data.c, which tools/make_wad.py makes.
// The symbols are weak: without that file the sketch still builds, and
// doom_iwad_len is 0.

#ifndef DOOM_IWAD_H
#define DOOM_IWAD_H

#ifdef __cplusplus
extern "C" {
#endif

extern const unsigned char doom_wad_data[] __attribute__((weak));
extern const unsigned int doom_wad_size __attribute__((weak));

#ifdef __cplusplus
}
#endif

#define doom_iwad doom_wad_data
#define doom_iwad_len (&doom_wad_size ? doom_wad_size : 0u)

#endif
