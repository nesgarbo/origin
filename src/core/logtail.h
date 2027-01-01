/* Which lines of the kept log go into what is shared: the last ones, of which the frame counters (four lines every few
   seconds on a fast screen) are only the newest. They would push out what happened a few minutes ago, which is what the
   viewer writes about. Pure text. */
#ifndef SB_LOGTAIL_H
#define SB_LOGTAIL_H
#include <string.h>

static inline int lt_frame(const char *s) { /* "<time> [frame] ..." */
  const char *b = strchr(s, '['), *e = strchr(s, '\n');
  return b && (!e || b < e) && !strncmp(b, "[frame]", 7);
}
/* where the last `lines` lines begin, the frame ones before *framesFrom not counted (the newest `frames` of them are
   at or after it): they are to be left out */
static inline char *lt_from(char *text, int lines, int frames, char **framesFrom) {
  char *s = text + strlen(text);
  *framesFrom = text;
  int cut = 0;
  for (char *at = s; at > text && lines > 0;) {
    at--; /* (the newline that ends the line before) */
    while (at > text && at[-1] != '\n')
      at--;
    if (!*at || *at == '\n')
      continue;
    if (lt_frame(at)) {
      if (cut)
        continue;
      if (--frames < 0) {
        cut = 1;
        *framesFrom = s;
        continue;
      }
    }
    s = at;
    lines--;
  }
  return s;
}
#endif
