/* tests/logtail/logtail_test.c : the lines of the log that are shared (src/core/logtail.h) */
#include "core/logtail.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

/* what is shared of a text, as applog.c goes through it: how many frame lines and others, and the first line */
static void shared(const char *text, int lines, int frames, int *nf, int *no, char first[64]) {
  char *t = strdup(text), *from, *s = lt_from(t, lines, frames, &from);
  *nf = *no = 0;
  first[0] = 0;
  while (*s) {
    size_t n = strcspn(s, "\n");
    int f = lt_frame(s);
    if (n && (s >= from || !f)) {
      ++*(f ? nf : no);
      if (!first[0])
        snprintf(first, 64, "%.*s", (int)(n < 63 ? n : 63), s);
    }
    s += n + (s[n] == '\n');
  }
  free(t);
}
int main(void) {
  static char t[400000];
  size_t n = 0;
  int nf, no;
  char first[64];
  for (int i = 0; i < 1000; i++) { /* four frame lines to one that says something */
    for (int k = 0; k < 4; k++)
      n += (size_t)snprintf(t + n, sizeof t - n, "T%d [frame] %d drawn\n", i, k);
    n += (size_t)snprintf(t + n, sizeof t - n, "T%d [player] x [frame] y\n", i);
  }
  shared(t, 400, 60, &nf, &no, first);
  assert(nf == 60 && no == 340 && !strncmp(first, "T660 [player]", 13));
  /* fewer than asked for: all of it, the newest frame lines too; no newline at the end */
  shared("a [x] 1\n\nb [frame] 2\nc [frame] 3\nd [x] 4", 400, 1, &nf, &no, first);
  assert(nf == 1 && no == 2 && !strcmp(first, "a [x] 1"));
  shared("a [frame] 1\nb [frame] 2\n", 400, 60, &nf, &no, first);
  assert(nf == 2 && !no);
  shared("one\ntwo\nthree\n", 2, 60, &nf, &no, first);
  assert(no == 2 && !strcmp(first, "two"));
  shared("", 400, 60, &nf, &no, first);
  assert(!nf && !no);
  puts("logtail: ok");
  return 0;
}
