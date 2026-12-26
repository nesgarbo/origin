#ifndef SB_SUBPICK_H
#define SB_SUBPICK_H
#include "core/video.h"
#include "core/subs.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

/* The MKV index is the ordinal among all subtitle tracks, including bitmap tracks.
   Reject a contradictory language or a non-text codec even when the ordinal matches. */
static inline int native_text_match(const VidTrack *file, const VidTrack *backend) {
  const char *c = backend->codec;
  if (file->idx != backend->idx || (*c && strcasecmp(c, "srt") && strcasecmp(c, "subrip") &&
                                    strcasecmp(c, "webvtt") && strcasecmp(c, "text")))
    return 0;
  return !*file->lang || !*backend->lang || !strcasecmp(file->lang, "und") ||
         !strcasecmp(backend->lang, "und") || subs_lang_match(file->lang, backend->lang);
}

/* What a track is, when only its name says so (many files leave the flags out): one of these words in it */
static inline int track_named(const char *name, const char *const *words) {
  for (; *words; words++)
    for (const char *p = name; *p; p++)
      if (!strncasecmp(p, *words, strlen(*words)) && (p == name || !isalpha((unsigned char)p[-1])))
        return 1;
  return 0;
}
/* people talking about the film, over it (a commentary, a description of the picture): never what one wants to hear or
   read unless it was asked for */
static inline int track_is_comment(const char *name) {
  static const char *const words[] = { "comment",     "coment",      "komment",     "audio descri",
                                       "audiodescri", "audiodeskri", "descriptive", "described video",
                                       "description", "dvs",         NULL };
  return track_named(name, words);
}
/* only some of the lines: the forced ones, or the signs and songs of a dubbed film */
static inline int track_is_forced(const VidTrack *t) {
  static const char *const words[] = { "forced", "forzad", "forc\xc3\xa9", "signs", "songs", "s&s", NULL };
  static const char *const all[] = { "full", "dialog", NULL }; /* ("Full + Signs") */
  return t->forced || (track_named(t->name, words) && !track_named(t->name, all));
}
static inline int track_is_partial(const VidTrack *t) {
  return track_is_forced(t) || track_is_comment(t->name);
}

static inline const VidTrack *find_embedded_sub(const VidTrack *tracks, int n, const char *want) {
  const VidTrack *best = NULL;
  for (int i = 0; i < n; i++) {
    const VidTrack *track = &tracks[i];
    const char *lang = track->lang;
    if (!*lang || (!strncasecmp(lang, "und", 3) && (!lang[3] || lang[3] == '-' || lang[3] == '_')))
      lang = track->name;
    if (subs_lang_match(lang, want) && (!best || (track_is_partial(best) && !track_is_partial(track))))
      best = track;
  }
  return best;
}

static inline const VidTrack *file_first_track(const VidTrack *tracks, int n, const char *want) {
  const VidTrack *exact = find_embedded_sub(tracks, n, want);
  const char *fallback = subs_lang_fallback(want);
  return exact || !fallback ? exact : find_embedded_sub(tracks, n, fallback);
}
/* Settings > Subtitles > "Forced subtitles": with no other subtitle chosen, the file's forced track in the language of
   the sound (the lines it translates: signs, a scene in another language), as Stremio does. None for a sound with no
   language */
static inline const VidTrack *find_forced_sub(const VidTrack *tracks, int n, const char *audio) {
  if (!audio || !*audio || !strncasecmp(audio, "und", 3))
    return NULL;
  const char *fallback = subs_lang_fallback(audio);
  for (int i = 0; i < n; i++) {
    const char *lang = tracks[i].lang;
    if (!*lang || (!strncasecmp(lang, "und", 3) && (!lang[3] || lang[3] == '-' || lang[3] == '_')))
      lang = tracks[i].name;
    if (track_is_forced(&tracks[i]) && (subs_lang_match(lang, audio) || (fallback && subs_lang_match(lang, fallback))))
      return &tracks[i];
  }
  return NULL;
}
#endif
