// SPDX-License-Identifier: GPL-3.0-or-later
/* vita.h - what the PS Vita versions add to the window program: folders, a log, worker threads. */
#ifndef STRIKE_VITA_H
#define STRIKE_VITA_H
#include <stdbool.h>
#include <stdint.h>

enum { VITA_W = 960, VITA_H = 544 };
extern const char vita_title_id[];                  /* made by tools/build_vita.py */

void vita_start(const char *data);                  /* clocks, folders, the worker threads; data: "ux0:data/NAME/" */
void vita_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));      /* DATA/log.txt, begun anew at each start */
void vita_awake(void);                              /* once a picture: the console must not go to sleep in a mission without input */
uint64_t vita_us(void);
void vita_date(int64_t unix_time, int out[5]);        /* year, month, day, hour, minute, by the console's clock; SDL's are wrong */
/* what the last second was like, into the log (with the word "stats" in args.txt) */
extern bool vita_stats;
void vita_count(int what, uint64_t us);
enum { COUNT_GAME, COUNT_VIEW, COUNT_VIDEO, COUNT_MAP, COUNT_PICTURES, COUNT_KINDS };
int vita_args(char **argv, int max, const char *data);      /* DATA/args.txt, for tests: the options of main.c, by blanks */

uint8_t *video_buffer(void);                        /* video.c: where to draw the next picture of the world, VIEW_BUF_W a line */
void video_world(const uint32_t *colors, int w, int h, int k);      /* it is drawn: instead of video_picture */
#define VIEW_BUF_W 1152
#define VIEW_BUF_H 640
#ifdef SHADER_DEV
const void *shader_compile(int program);            /* shader_dev.c; also writes it to DATA/shaders */
#endif
#endif
