#ifndef BINK_FFMPEG_H_
#define BINK_FFMPEG_H_

#include <bink_compat.h>

HBINK bink_ffmpeg_open(const char* name, unsigned flags);
void bink_ffmpeg_close(HBINK bnk);
int bink_ffmpeg_copy_to_buffer(HBINK bnk, void* dest, int destpitch, unsigned destheight, unsigned destx, unsigned desty);
int bink_ffmpeg_do_frame(HBINK bnk);
void bink_ffmpeg_next_frame(HBINK bnk);
int bink_ffmpeg_wait(HBINK bnk);
void bink_ffmpeg_set_sound_track(unsigned track);
BINKSNDOPEN bink_compat_sound_open(void);

#endif
