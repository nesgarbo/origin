/* Sign in: a code to scan with the phone on the left, email and password on the right. */
#include "screens/login.h"
#include "screens/splash.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/store.h"
#include "core/json.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/qr.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/glass.h"
#include "ui/widgets.h"
#include "ui/osk.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include "core/hit.h"
#include "core/nuvio.h"
#include "screens/profiles.h"
#include "core/sync.h"
#include "screens/board.h"
#include <stdlib.h>
#include <math.h>
#include "core/form.h"
#include "screens/phone.h"

static struct {
  int zone; /* 0 email, 1 password, 2 button, 3 the service (Stremio | Nuvio) */
  int svc, polling, loadingProfiles,
      adding; /* svc: 0 Stremio, 1 Nuvio; adding: the other account waits, Back returns to it */
  int editing; /* OK on a field: typing goes in */
  char email[128], pass[128], err[256];
  char code[32], link[400], stat[128];
  int qrOk, started;
  double pollAt;
  unsigned pollReq;
  int revealed;
  double revealAt;
  Timer1 in;
  int done;
  Timer1 doneT;
  int left;
  double doneAt;
  int restarting;
  Timer1 restart;
  Nudge nudge;
  double t0;
  Osk osk;
  /* a phone */
  int stage, sheet, otherOpen, showPass, busy, errKind, qrErr, opened, wantFocus, shown, placed;
  float sheetK, kbS;
} L;

enum { ST_INTRO, ST_WAYS, ST_EMAIL };
enum { ER_NONE, ER_CREDENTIALS, ER_NET, ER_OTHER, ER_NO_EMAIL, ER_NO_PASS, ER_BAD_EMAIL };
static int err_kind(const char *e) { /* what a service said, as one of the few things a person can do something about */
  if (!e || !*e)
    return ER_OTHER;
  if (!strcmp(e, "No connection"))
    return ER_NET;
  if (strstr(e, "assphrase") || strstr(e, "assword") || strstr(e, "not found") || strstr(e, "Wrong") ||
      strstr(e, "nvalid"))
    return ER_CREDENTIALS;
  return ER_OTHER;
}
static void reveal(void) {
  if (L.revealed)
    return;
  L.revealed = 1;
  timer_start(&L.in, 0.79f);
}
static void on_read(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  L.pollReq = 0;
  if (status != 200 || L.done || L.svc)
    return;
  cJSON *j = net_json(body);
  if (!j)
    return;
  const cJSON *r = js_obj(j, "result");
  const char *ak = js_str(r, "authKey", NULL);
  if (!ak)
    ak = js_str(r, "auth_key", NULL);
  if (ak && *ak) {
    char k[256];
    snprintf(k, sizeof k, "%s", ak);
    cJSON_Delete(j);
    extern void login_finish(const char *);
    login_finish(k);
    return;
  }
  cJSON_Delete(j);
}
static void on_create(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  if (L.svc)
    return;
  cJSON *j = status == 200 ? net_json(body) : NULL;
  const char *code = js_str(j, "code", NULL), *link = js_str(j, "link", NULL);
  if (!code || !*code) {
    L.qrErr = status == 0 ? 1 : 2; /* (a phone says which, with a way to try again) */
    snprintf(L.stat, sizeof L.stat, "%s", T("QR unavailable — use email"));
    reveal();
    cJSON_Delete(j);
    return;
  }
  snprintf(L.code, sizeof L.code, "%s", code);
  snprintf(L.link, sizeof L.link, "%s", link ? link : "");
  if (!L.link[0])
    snprintf(L.link, sizeof L.link, "https://link.stremio.com/%s", code);
  L.stat[0] = 0;
  L.qrErr = 0;
  L.qrOk = 1; /* (no status under the code: it simply works) */
  L.pollAt = app_now() + 2.5;
  reveal(); /* everything comes in once the code is drawn */
  cJSON_Delete(j);
}
static void on_nv_qr(int ok, const char *err, void *ud) {
  (void)ud;
  if (!L.svc)
    return;
  if (!ok) {
    L.qrErr = err && !strcmp(err, "No connection") ? 1 : 2;
    snprintf(L.stat, sizeof L.stat, "%s", T(err && *err ? err : "QR unavailable \xe2\x80\x94 use email"));
    reveal();
    return;
  }
  snprintf(L.code, sizeof L.code, "%s", nv_qr_code());
  snprintf(L.link, sizeof L.link, "%s", nv_qr_link());
  L.stat[0] = 0;
  L.qrErr = 0;
  L.qrOk = 1;
  L.pollAt = app_now() + nv_qr_poll_s();
  reveal();
}
static void start_qr(void) {
  if (L.started)
    return;
  L.started = 1;
  L.stat[0] = 0;
  L.qrOk = 0;
  L.qrErr = 0;
  if (L.svc)
    nv_qr_start(on_nv_qr, NULL);
  else
    net_get("https://link.stremio.com/api/create", on_create, NULL);
}
static void set_service(int v) { /* only the chosen service is asked: a Stremio user never reaches Nuvio's server */
  if (v == L.svc || (v && !nv_configured()) || L.done || L.loadingProfiles || L.adding)
    return;
  L.svc = v;
  if (L.pollReq)
    net_cancel(L.pollReq);
  L.pollReq = 0;
  L.polling = 0;
  L.qrOk = 0;
  L.code[0] = L.link[0] = L.stat[0] = L.err[0] = 0;
  L.started = 0;
  start_qr();
}
static void step(void) {
  if (--L.left <= 0 && !L.restarting) {
    L.restarting = 1;
    timer_start(&L.restart, 0.5f);
  }
}
static void on_user(int ok, const char *err, void *ud) {
  (void)ok;
  (void)err;
  (void)ud;
  step();
}
static void on_addons(int changed, void *ud) {
  (void)changed;
  (void)ud;
  step();
}
static void on_lib(int changed, void *ud) {
  (void)changed;
  (void)ud;
  step();
}
/* signed in: the two halves step back, a slim line runs while the account comes down (library, addons), then
   the start screen fades in over it and Home is revealed from there like at any start: complete, never in pieces */
void login_finish(const char *ak) {
  if (L.done)
    return;
  L.done = 1;
  L.editing = 0;
  SDL_StopTextInput();
  plat_browser_sheet_close(); /* approved in the sheet: the sheet goes and the app is there */
  plat_field_focus(-1);
  plat_field_set_text(1, "");
  timer_start(&L.doneT, 0.6f);
  L.doneAt = app_now();
  L.left = 3;
  sb_finish_login(ak, on_user, NULL);
  sb_sync_addons(on_addons, NULL);
  sb_pull_library(on_lib, NULL);
}
void login_profile_go(int index) {
  if (L.done)
    return;
  nv_profile_select(index);
  L.done = 1;
  L.editing = 0;
  SDL_StopTextInput();
  osk_close(&L.osk);
  timer_start(&L.doneT, 0.6f);
  L.doneAt = app_now();
  L.left = 2;
  sb_sync_addons(on_addons, NULL);
  sb_pull_library(on_lib, NULL);
}
static void on_profiles(int ok, const char *err, void *ud) {
  (void)ud;
  L.loadingProfiles = 0;
  if (!ok) {
    if (!nv_signed_in()) {
      login_back_to_form();
    }
    snprintf(L.err, sizeof L.err, "%s", T(err && *err ? err : "Sign-in failed"));
    L.errKind = err_kind(err);
    return;
  }
  if (getenv("SB_NV_PROFILE")) {
    login_profile_go(atoi(getenv("SB_NV_PROFILE")));
    return;
  } /* development: chosen without the remote */
  profiles_open(PF_SIGNIN);
}
static void nv_signed(void) {
  L.qrOk = 0;
  L.loadingProfiles = 1;
  L.editing = 0;
  SDL_StopTextInput();
  plat_browser_sheet_close();
  plat_field_focus(-1);
  osk_close(&L.osk);
  nv_pull_profiles(on_profiles, NULL);
}
void login_back_to_form(void) {
  nv_logout();
  L.loadingProfiles = 0;
  L.svc = 1;
  L.started = 0;
  L.err[0] = 0;
  start_qr();
}
static void on_nv_poll(int ok, const char *err, void *ud) {
  (void)ud;
  L.polling = 0;
  if (L.done)
    return;
  if (ok) {
    L.svc = 1;
    nv_signed();
    return;
  }
  if (!L.svc)
    return;
  if (err && !strcmp(err, "expired")) {
    L.started = 0;
    start_qr();
    return;
  } /* a fresh code */
  L.pollAt = app_now() + nv_qr_poll_s();
}
static void on_nv_login(int ok, const char *err, void *ud) {
  (void)ud;
  L.busy = 0;
  if (!ok) {
    snprintf(L.err, sizeof L.err, "%s", T(err && *err ? err : "Sign-in failed"));
    L.errKind = err_kind(err);
    return;
  }
  L.err[0] = 0;
  L.errKind = ER_NONE;
  nv_signed();
}
static void on_login(int ok, const char *err, void *ud) {
  (void)ud;
  L.busy = 0;
  if (!ok) {
    snprintf(L.err, sizeof L.err, "%s", err && *err ? err : T("Sign-in failed"));
    L.errKind = err_kind(err);
    return;
  }
  L.err[0] = 0;
  L.errKind = ER_NONE; /* sb_login stored the key and the user */
  login_finish(sb_auth_key());
}
static void do_email(void) {
  if (form_touch()) { /* a phone says which field is wrong, under it, and puts the keyboard there */
    if (L.busy)
      return;
    size_t n = strlen(L.email), a = 0;
    while (a < n && (L.email[a] == ' ' || L.email[a] == '\n' || L.email[a] == '\t'))
      a++;
    while (n > a && (L.email[n - 1] == ' ' || L.email[n - 1] == '\n' || L.email[n - 1] == '\t'))
      n--;
    memmove(L.email, L.email + a, n - a); /* (a pasted address often carries a space) */
    L.email[n - a] = 0;
    L.errKind = !L.email[0] ? ER_NO_EMAIL : !strchr(L.email, '@') ? ER_BAD_EMAIL : !L.pass[0] ? ER_NO_PASS : ER_NONE;
    if (L.errKind) {
      L.wantFocus = L.errKind == ER_NO_PASS ? 1 : 0;
      return;
    }
    L.busy = 1;
    L.err[0] = 0;
    if (L.svc)
      nv_login_email(L.email, L.pass, on_nv_login, NULL);
    else
      sb_login(L.email, L.pass, on_login, NULL);
    return;
  }
  if (!L.email[0] || !L.pass[0]) {
    snprintf(L.err, sizeof L.err, "%s", T("Enter email and password"));
    return;
  }
  L.err[0] = 0;
  toast(T("Signing in…"), 1500, NULL);
  if (L.svc)
    nv_login_email(L.email, L.pass, on_nv_login, NULL);
  else
    sb_login(L.email, L.pass, on_login, NULL);
}
static void enter(const void *p) {
  if (p && !strncmp((const char *)p, "load:", 5)) {
    memset(&L.nudge, 0, sizeof L.nudge);
    L.done = 0;
    L.restarting = 0;
    login_profile_go(atoi((const char *)p + 5));
    return;
  } /* a profile new on this device */
  if (p && !strncmp((const char *)p, "add:", 4)) {
    L.adding = 1;
    L.svc = atoi((const char *)p + 4);
    L.done = 0;
    L.restarting = 0;
    L.started = 0;
    L.qrOk = 0;
    L.code[0] = L.link[0] = L.stat[0] = L.err[0] = L.email[0] = L.pass[0] = 0;
  }
  if (acct_is_nuvio() && nv_signed_in()) {
    L.svc = 1;
    reveal();
    nv_signed();
    return;
  } /* signed in, no profile chosen yet */
  L.zone = 0;
  L.editing = 0;
  if (form_touch()) /* the first start explains; once it has been read the sign-in starts at the ways in */
    L.stage = L.adding || store_get("phoneIntro", NULL) ? ST_WAYS : ST_INTRO;
  L.wantFocus = -1;
  L.sheet = 0;
  L.t0 = app_now();
  if (!L.revealed)
    L.revealAt = app_now() + 1.6; /* the halves wait for the QR code (1.6 s at most), then rise in together */
  start_qr();
}
static void leave(void) {
  for (int i = 0; i < 2; i++)
    plat_field_hide(i);
  L.placed = L.shown = 0;
  plat_browser_sheet_close();
  if (L.pollReq)
    net_cancel(L.pollReq);
  L.pollReq = 0;
  SDL_StopTextInput();
  L.editing = 0;
}
static void login_browser(int a, int b);
static void ph_field(int z, int b);
static void ph_signin(int a, int b);
static void ph_blur(void);
static void ph_stage(int st, int b);

#if SB_PRECISE_POINTER_NAV
void login_tab(int reverse) {
  if (L.done || L.loadingProfiles)
    return;
  int order[] = { 3, 4, 0, 1, 2 };
  int i = 0;
  while (i < 4 && order[i] != L.zone)
    i++;
  do {
    i = (i + (reverse ? 4 : 1)) % 5;
  } while ((order[i] == 3 && !nv_configured()) || (order[i] == 4 && !L.qrOk));
  L.zone = order[i];
  L.editing = L.zone < 2;
  if (L.editing)
    SDL_StartTextInput();
  else
    SDL_StopTextInput();
}
#endif

static int key(int k) {
  if (L.done)
    return 1;
  if (form_touch()) {
    if (L.sheet && (k == K_BACK || k == K_OK)) {
      L.sheet = 0;
      return 1;
    }
    if (plat_field_native() && k == K_OK &&
        plat_field_focused() >= 0) { /* (a script's Return: the field's own comes by itself) */
      if (plat_field_focused() == 0)
        L.wantFocus = 1;
      else
        ph_signin(0, 0);
      return 1;
    }
    if (L.editing && k == K_OK) { /* a keyboard's Return (SDL's input): on to the password, then send */
      if (L.zone == 0)
        ph_field(1, 0);
      else
        ph_signin(0, 0);
      return 1;
    }
    if (k == K_BACK && (L.editing || plat_field_focused() >= 0)) { /* Back puts the keyboard away */
      ph_blur();
      return 1;
    }
    if (k == K_BACK && L.stage == ST_EMAIL) {
      ph_stage(ST_WAYS, 0);
      return 1;
    }
  }
  if (L.editing && L.osk.open) {
    char *f = L.zone ? L.pass : L.email;
    int r = osk_key(&L.osk, k, f, 128);
    if (r == 2) {
      osk_close(&L.osk);
      L.editing = 0;
      L.zone = L.zone == 0 ? 1 : 2;
    } else if (!r && (k == K_UP)) {
      osk_close(&L.osk);
      L.editing = 0;
    }
    return 1;
  }
  if (L.editing) {
    if (k == K_BACK) {
      char *f = L.zone ? L.pass : L.email;
      size_t n = strlen(f);
      if (n) {
        n--;
        while (n && (f[n] & 0xc0) == 0x80)
          n--;
        f[n] = 0;
      } else {
        L.editing = 0;
        SDL_StopTextInput();
      }
      return 1;
    }
    if (k == K_OK || k == K_DOWN) {
      L.editing = 0;
      SDL_StopTextInput();
      L.zone = L.zone == 0 ? 1 : 2;
      return 1;
    }
    if (k == K_UP) {
      L.editing = 0;
      SDL_StopTextInput();
      return 1;
    }
    return 1;
  }
  if (k == K_BACK && L.adding && !L.loadingProfiles) {
    L.adding = 0;
    L.qrOk = 0;
    if (acct_restore_kept()) {
      board_invalidate_all();
      topNav.idx = NAV_HOME;
      app_go(SCR_HOME, NULL, 1);
      sync_after_switch();
      profiles_at_start();
    }
    return 1;
  }
  if (k == K_BACK) {
    app_quit();
    return 1;
  } /* nowhere to go back to: Back closes the app */
#if SB_PRECISE_POINTER_NAV
  if (L.zone == 4) {
    if (k == K_OK && L.qrOk)
      login_browser(0, 0);
    else if (k == K_RIGHT || k == K_DOWN)
      L.zone = 0;
    else if (k == K_UP && nv_configured())
      L.zone = 3;
    return 1;
  }
  if (k == K_LEFT && L.zone < 3 && L.qrOk) {
    L.zone = 4;
    return 1;
  }
#endif
  if (L.zone == 3) {
    if (k == K_LEFT)
      set_service(0);
    else if (k == K_RIGHT)
      set_service(1);
    else if (k == K_OK)
      set_service(!L.svc);
    else if (k == K_DOWN)
      L.zone = 0;
    else
      nudge_start(&L.nudge, k);
    return 1;
  }
  if (k == K_UP && L.zone == 0 && nv_configured()) {
    L.zone = 3;
    return 1;
  }
  if ((k == K_DOWN && L.zone == 2) || (k == K_UP && L.zone == 0) || k == K_LEFT || k == K_RIGHT) {
    nudge_start(&L.nudge, k);
    return 1;
  }
  if (k == K_DOWN)
    L.zone = L.zone < 2 ? L.zone + 1 : 2;
  else if (k == K_UP)
    L.zone = L.zone > 0 ? L.zone - 1 : 0;
  else if (k == K_OK) {
    if (L.zone < 2) {
      L.editing = 1;
      if (plat_text_input())
        SDL_StartTextInput();
      else
        osk_open(&L.osk);
    } else
      do_email();
  }
  return 1;
}
static void text(const char *s) {
  if (form_touch() && plat_field_native()) { /* (a development script types; people type in the field itself) */
    plat_field_type(s);
    return;
  }
  if (!L.editing || L.done)
    return;
  char *f = L.zone ? L.pass : L.email;
  if (s[0] == '\b') {
    size_t n = strlen(f);
    if (n) {
      n--;
      while (n && (f[n] & 0xc0) == 0x80)
        n--;
      f[n] = 0;
    }
    return;
  } /* a keyboard's Backspace */
  if (strlen(f) + strlen(s) < 127)
    strcat(f, s);
}
/* a phone: the native fields' words, their return key, the keyboard's height and the sheet's slide */
static void phone_tick(float dt) {
  if (plat_field_native() && L.stage == ST_EMAIL && !L.done) {
    char b[128];
    plat_field_text(0, b, sizeof b);
    snprintf(L.email, sizeof L.email, "%s", b);
    plat_field_text(1, b, sizeof b);
    snprintf(L.pass, sizeof L.pass, "%s", b);
    int id, ev;
    while ((ev = plat_field_poll(&id)) != PF_EV_NONE)
      if (ev == PF_EV_RETURN) {
        if (id == 0)
          L.wantFocus = 1;
        else
          ph_signin(0, 0);
      }
    if ((L.errKind == ER_NO_EMAIL || L.errKind == ER_BAD_EMAIL) && L.email[0] && strchr(L.email, '@'))
      L.errKind = ER_NONE;
    if (L.errKind == ER_NO_PASS && L.pass[0])
      L.errKind = ER_NONE; /* the mistake is mended: its words go */
  }
  if (L.wantFocus >= 0 && L.stage == ST_EMAIL && (L.placed & (1 << L.wantFocus))) {
    if (plat_field_native())
      plat_field_focus(L.wantFocus);
    else
      ph_field(L.wantFocus, 0);
    L.wantFocus = -1;
  }
  float kb = L.stage == ST_EMAIL ? plat_keyboard_height() : 0, k = dt * 14 > 1 ? 1 : dt * 14;
  L.kbS += (kb - L.kbS) * k;
  float sk = L.sheet ? 1 : 0, ks = dt * 12 > 1 ? 1 : dt * 12;
  L.sheetK += (sk - L.sheetK) * ks;
  if (fabsf(L.sheetK - sk) < 0.004f)
    L.sheetK = sk;
}
static void tick(float dt) {
  if (form_touch())
    phone_tick(dt);
  timer_tick(&L.in, dt);
  nudge_tick(&L.nudge, dt);
  osk_tick(&L.osk, dt);
  if (!L.revealed && app_now() >= L.revealAt)
    reveal();
  if (L.svc) {
    if (L.qrOk && !L.done && !L.polling && app_now() >= L.pollAt) {
      L.polling = 1;
      nv_qr_poll(on_nv_poll, NULL);
    }
  } else if (L.qrOk && !L.done && !L.pollReq && app_now() >= L.pollAt) {
    char u[320];
    snprintf(u, sizeof u, "https://link.stremio.com/api/read?code=%s", L.code);
    L.pollReq = net_get(u, on_read, NULL);
    L.pollAt = app_now() + 2.5;
  }
  if (L.done) {
    timer_tick(&L.doneT, dt);
    if (!L.restarting && app_now() - L.doneAt > 9) {
      L.restarting = 1;
      timer_start(&L.restart, 0.5f);
    } /* a slow network never keeps it here */
    if (L.restarting && timer_tick(&L.restart, dt) >= 1 &&
        !L.restart.on) { /* the app restarts behind the start screen */
      L.restart.on = 0;
      L.restarting = 2;
#if !SB_PRECISE_POINTER_NAV
      app_splash_done = 0;
      splash_start(1, L.doneAt);
#endif
      topNav.idx = NAV_HOME;
      app_go(SCR_HOME, NULL, 1);
      memset(&L, 0, sizeof L);
    }
  }
}
/* the glow: two big soft discs wandering slowly (as rings of falling alpha: no radial shader needed) */
static void blob(float cx, float cy, uint32_t c, float peak) {
  float R = 550;
  gfx_alpha_tex(gfx_radial_tex(), cx - R, cy - R, 2 * R, 2 * R,
                col_alpha(c, peak * 0.55f)); /* a soft disc from a small texture: one cheap quad */
}
static void sw_act(int v, int b) {
  (void)b;
  set_service(v);
}
static void zone_focus(int z, int b) {
  (void)b;
  if (L.zone != z) {
    if (L.editing && app_scroll_hold())
      return; /* a desktop: the pointer passing over the other field leaves the typing alone (a click moves it) */
    if (L.editing) {
      L.editing = 0;
      SDL_StopTextInput();
      osk_close(&L.osk);
    }
    L.zone = z;
  }
}
static double glowT0 = -1; /* the glows' own clock: kept past signing in, the start screen carries them on */
void login_glows_draw(void) {
} /* 3.0.0: the first screens sit on Home's flat page colour, no glows (kept: the guide calls it) */
/* the glows, small, for the glass over them (made in the tick each frame: they move; never while drawing, no target is
 * nested) */
static GfxTarget glowT;
static int glowOk = -1, glowFresh;
void login_glow_bake(void) {
  if (glowOk < 1)
    return; /* nothing under the controls to bend any more: no target, no bake (one GPU target switch less) */
  int w, h;
  gfx_screen_target_size(384, 216, &w, &h);
  if (glowT.fbo && (glowT.w != w || glowT.h != h)) {
    gfx_target_free(&glowT);
    glowOk = -1;
    glowFresh = 0;
  }
  if (glowOk < 0)
    glowOk = gfx_target_create(&glowT, w, h);
  if (!glowOk)
    return;
  {
    extern unsigned app_frame(void);
    if (glowFresh && app_frame() % 4)
      return;
  } /* (every fourth frame: they drift slowly) */
  gfx_target_begin(&glowT, PAGE | 0xff000000u);
  login_backdrop_draw();
  gfx_target_end();
  glowFresh = 1;
}
GLuint login_glow_tex(void) {
  return glowOk > 0 && glowFresh ? glowT.tex : 0;
}
/* the liquid glass over the glows (the bar's), and the accent's glass lit over it when focused */
static void lpill(float x, float y, float w, float h, float r, int foc, int seed) {
  (void)seed;
  gfx_rrect(x, y, w, h, r, foc ? WHITE_A(255) : WHITE_A(22));
} /* a field, a button or the switch's track: a flat light-grey shape at rest, white with dark words when focused (the
     top bar's focus) */
#define INK (PAGE | 0xff000000u) /* the words on a focused, white control */
void login_backdrop_draw(void) {
  gfx_rect(0, 0, SB_W, SB_H, PAGE | 0xff000000u);
} /* Home's own page colour, flat: the sign-in, Who's watching, the guide and the loading after signing in */

/* ---- a phone (core/form.h): one column. A first start explains what Origin is; then the ways in: the service's own
   page in a browser sheet (the code is approved there and the app goes on by itself, the same polling as the TV's code,
   and closes the sheet), a code for another device, or email and password in the phone's own text fields (paste, the
   password manager and the right keyboard work: plat_field_*). Where there are no native fields (Android for now) the
   same page types through SDL's text input and draws the text itself ---- */
#define PH_SITE_STREMIO "https://www.stremio.com/register"
#define PH_SITE_NUVIO "https://nuvio.tv"
#define PH_FORGOT_STREMIO "https://web.stremio.com/#/intro"
static const uint32_t PH_ERR = 0xffff8a8au;

static float col_w(void) {
  float W = SB_W - 2 * PH_M;
  return W > 440 ? 440 : W;
}
static float para(const char *s, float x, float y, float w, int px, int wt, uint32_t c, int al, float lh,
                  int maxLines) {
  int n = text_wrap_count(s, w, maxLines, px, wt, 0);
  text_draw_wrapped(s, al == ALIGN_CENTER ? x + w / 2 : x, y, w, maxLines, px, wt, c, 0, al, lh);
  return (n < 1 ? 1 : n) * lh;
}
/* a button: 0 the accent, 1 a quiet one, 2 one that waits */
static void ph_button(const char *label, float x, float y, float w, float h, int style, HitFn act, int a, int b) {
  int pr = style != 2 && touch_pressed(NULL, act, a, b);
  uint32_t acc = ACC | 0xff000000u;
  uint32_t bg = style == 0 ? (pr ? col_alpha(acc, 0.7f) : acc) : style == 1 ? WHITE_A(pr ? 60 : 30) : WHITE_A(20);
  uint32_t fg = style == 0 ? (ACC_FG | 0xff000000u) : style == 1 ? PH_TXT : PH_TXT2;
  gfx_rrect(x, y, w, h, 12, bg);
  text_draw(label, x + w / 2, y + h / 2 - text_line_height(PH_TX_BODY + 2) / 2.0f, PH_TX_BODY + 2, 700, fg, 0, w - 24,
            ALIGN_CENTER);
  if (style != 2)
    hit_act(x, y, w, h, act, a, b);
}
/* a line that is only a link */
static void ph_link(const char *label, float cx, float y, float w, HitFn act, int a, int b, uint32_t col) {
  int pr = touch_pressed(NULL, act, a, b);
  text_draw(label, cx, y + (PH_TOUCH - text_line_height(PH_TX_BODY)) / 2.0f, PH_TX_BODY, 600,
            pr ? col_alpha(col, 0.6f) : col, 0, w, ALIGN_CENTER);
  hit_act(cx - w / 2, y, w, PH_TOUCH, act, a, b);
}

static void ph_blur(void) {
  if (L.editing || plat_field_focused() >= 0) {
    plat_field_focus(-1);
    L.editing = 0;
    SDL_StopTextInput();
  }
}
static void ph_bg(int a, int b) { /* a tap on the page itself puts the keyboard away */
  (void)a;
  (void)b;
  ph_blur();
}
static void ph_field(int z, int b) {
  (void)b;
  if (L.done || L.loadingProfiles)
    return;
  L.zone = z;
  L.editing = 1;
  if (plat_field_native())
    plat_field_focus(z);
  else
    SDL_StartTextInput();
}
static void ph_signin(int a, int b) {
  (void)a;
  (void)b;
  ph_blur();
  do_email();
}
static void login_browser(int a, int b) {
  (void)a;
  (void)b;
  if (!L.link[0])
    return;
  if (plat_browser_sheet(L.link))
    L.opened = 1;
  else
    toast(T("Could not open the link"), 2000, NULL);
}
static void ph_open(int which, int b) { /* 0 the account page, 1 the password page */
  (void)b;
  const char *u = which ? (L.svc ? NULL : PH_FORGOT_STREMIO) : (L.svc ? PH_SITE_NUVIO : PH_SITE_STREMIO);
  if (u && !plat_browser_sheet(u))
    toast(T("Could not open the link"), 2000, NULL);
}
static void ph_svc(int v, int b) {
  (void)b;
  set_service(v);
  L.opened = 0;
  L.qrErr = 0;
  L.errKind = ER_NONE;
}
static void ph_retry(int a, int b) {
  (void)a;
  (void)b;
  L.qrErr = 0;
  L.started = 0;
  L.stat[0] = 0;
  start_qr();
}
static void ph_stage(int st, int b) {
  (void)b;
  ph_blur();
  if (st == ST_WAYS && L.stage == ST_INTRO) {
    store_set("phoneIntro", "1");
    store_flush();
  }
  L.stage = st;
  L.errKind = ER_NONE;
  if (st == ST_EMAIL)
    L.wantFocus = 0; /* the keyboard opens on the email, as on any sign-in page */
}
static void ph_sheet(int on, int b) {
  (void)b;
  L.sheet = on;
}
static void ph_cancel(int a, int b) { /* adding another account: back to the one that waits */
  (void)a;
  (void)b;
  key(K_BACK);
}
static void ph_other(int a, int b) {
  (void)a;
  (void)b;
  L.otherOpen = !L.otherOpen;
}
static void ph_eye(int a, int b) {
  (void)a;
  (void)b;
  L.showPass = !L.showPass;
}

/* a field's box. Native: the system's field sits inside it (it is transparent). Else the box draws the text and a caret
 */
static void ph_input(float x, float y, float w, int z, const char *ph, const char *val, int kind, int ret,
                     float rightRoom) {
  int native = plat_field_native();
  int on = native ? plat_field_focused() == z : (L.editing && L.zone == z);
  gfx_rrect(x, y, w, 52, 12, on ? WHITE_A(36) : WHITE_A(20));
  if (on)
    gfx_ring(x, y, w, 52, 12, 1.5f, col_alpha(ACC | 0xff000000u, 0.9f));
  int secret = kind == PF_PASSWORD && !L.showPass;
  if (native) {
    plat_field_place(z, x + 14, y, w - 28 - rightRoom, 52, ph, kind, ret, secret, ACC | 0xff000000u);
    L.shown |= 1 << z;
    return;
  }
  char shown[300];
  if (secret) {
    size_t k = 0;
    for (const char *c = val; *c && k + 4 < sizeof shown; c++)
      if (((unsigned char)*c & 0xc0) != 0x80) {
        memcpy(shown + k, "\xe2\x80\xa2", 3);
        k += 3;
      }
    shown[k] = 0;
  } else
    snprintf(shown, sizeof shown, "%s", val);
  float ty = y + 26 - text_line_height(PH_TX_BODY + 3) / 2.0f, tw = 0;
  if (*shown)
    tw = text_draw(shown, x + 14, ty, PH_TX_BODY + 3, 500, PH_TXT, 0, w - 28 - rightRoom, ALIGN_LEFT);
  else
    text_draw(ph, x + 14, ty, PH_TX_BODY + 3, 500, PH_TXT2, 0, w - 28 - rightRoom, ALIGN_LEFT);
  if (on && fmod(app_now(), 1.0) < 0.6)
    gfx_rect(x + 14 + tw + 1, y + 14, 2, 24, ACC | 0xff000000u);
  hit_act(x, y, w - rightRoom, 52, ph_field, z, 0);
}
static void fields_trim(void) { /* the fields that this frame did not place go away (and take the keyboard with them) */
  for (int i = 0; i < 2; i++)
    if ((L.placed & (1 << i)) && !(L.shown & (1 << i)))
      plat_field_hide(i);
  L.placed = L.shown;
  L.shown = 0;
}

static void draw_wordmark(float y, int px) {
  float ww = splash_wordmark_width(px);
  splash_wordmark_draw((SB_W - ww) / 2, y, px, PH_TXT);
}
/* the first start: what this is, in a few words, before it asks for anything */
static void draw_intro(float top) {
  float W = col_w(), x = (SB_W - W) / 2, y = top + SB_H * 0.07f;
  draw_wordmark(y, 40);
  y += 40 * 1.5f + 22;
  y += para(T("Your Stremio or Nuvio library, on your phone"), x, y, W, 28, 800, PH_TXT, ALIGN_LEFT, 34, 3) + 10;
  y += para(T("Origin hosts nothing. It starts empty and plays what the addons in your account return."), x, y, W,
            PH_TX_ROW - 1, 500, PH_TXT2, ALIGN_LEFT, 22, 4) +
       26;
  static const char *const icon[3] = { "g_sync", "set_addon", "g_bolt" };
  static const char *const line[3] = { "Your library and progress follow your account.",
                                       "Your addons bring the titles, so there is nothing to download first.",
                                       "A fast player with subtitles, audio tracks and gestures." };
  for (int i = 0; i < 3; i++) {
    gfx_rrect(x, y, 40, 40, 20, col_alpha(ACC | 0xff000000u, 0.22f));
    icon_draw(icon[i], x + 10, y + 10, 20, ACC | 0xff000000u);
    float h = para(T(line[i]), x + 56, y + 2, W - 56, PH_TX_BODY + 1, 500, PH_TXT, ALIGN_LEFT, 20, 3);
    y += (h < 40 ? 40 : h + 4) + 16;
  }
  float b, t, l, r;
  form_safe(&t, &b, &l, &r);
  float by = SB_H - b - 20 - 52 - 8 - PH_TOUCH;
  ph_button(T("Sign in"), x, by, W, 52, 0, ph_stage, ST_WAYS, 0);
  ph_link(T("What do I need?"), SB_W / 2, by + 52 + 8, W, ph_sheet, 1, 0, PH_TXT2);
}
/* the ways in: the browser first, a code for another device, email last */
static void draw_ways(float top) {
  float W = col_w(), x = (SB_W - W) / 2, y = top + 20;
  if (L.adding) {
    ph_link(T("Cancel"), x + 28, y - 6, 80, ph_cancel, 0, 0, PH_TXT2);
  }
  draw_wordmark(y, 28);
  y += 28 * 1.5f + 18;
  text_draw(T("Sign in"), x, y, PH_TX_H1 + 2, 800, PH_TXT, -0.4f, W, ALIGN_LEFT);
  y += text_line_height(PH_TX_H1 + 2) + 4;
  y += para(T("Use the account you already have. Your library and addons come with it."), x, y, W, PH_TX_BODY + 1, 500,
            PH_TXT2, ALIGN_LEFT, 21, 3) +
       18;
  if (nv_configured() && !L.adding) { /* which account: Stremio | Nuvio */
    float hw = W / 2;
    gfx_rrect(x, y, W, 40, 20, WHITE_A(20));
    gfx_rrect(x + 3 + L.svc * hw, y + 3, hw - 6, 34, 17, WHITE_A(255));
    for (int i = 0; i < 2; i++) {
      text_draw(i ? "Nuvio" : "Stremio", x + hw * i + hw / 2, y + 20 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY,
                700, L.svc == i ? RGB(18, 18, 20) : PH_TXT, 0, 0, ALIGN_CENTER);
      hit_act(x + hw * i, y, hw, 40, ph_svc, i, 0);
    }
    y += 48;
  }
  y += para(T(L.svc ? "Your Nuvio account and its profiles." : "Your Stremio account: library, progress and addons."),
            x, y, W, PH_TX_SMALL + 1, 500, PH_TXT2, ALIGN_LEFT, 18, 2) +
       16;
  if (L.qrErr) { /* offline, or the service did not answer: said, with a way to try again */
    const char *m = L.qrErr == 1 ? "No connection. Check your internet and try again."
                                 : "The sign-in service did not answer. Try again in a moment.";
    float h = para(T(m), x + 14, y + 14, W - 28, PH_TX_BODY, 500, PH_ERR, ALIGN_LEFT, 20, 3);
    gfx_rrect(x, y, W, h + 28, 12, WHITE_A(14));
    para(T(m), x + 14, y + 14, W - 28, PH_TX_BODY, 500, PH_ERR, ALIGN_LEFT, 20, 3);
    y += h + 28 + 10;
    ph_button(T("Try again"), x, y, W, 52, 0, ph_retry, 0, 0);
    y += 52 + 16;
  } else if (!L.qrOk) {
    ph_button(T("Getting a sign-in code…"), x, y, W, 52, 2, NULL, 0, 0);
    y += 52 + 10;
  } else {
    ph_button(T("Continue in browser"), x, y, W, 52, 0, login_browser, 0, 0);
    y += 52 + 10;
    y += para(T(L.opened ? "Waiting for your approval…"
                         : "A secure page opens here. Approve there and Origin goes on by itself."),
              x, y, W, PH_TX_SMALL + 1, 500, PH_TXT2, ALIGN_CENTER, 18, 3) +
         6;
    /* a code for another device, folded away until asked for */
    float ry = y;
    int pr = touch_pressed(NULL, ph_other, 0, 0);
    text_draw(T("Approve from another device"), x + 4, ry + 24 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 600,
              pr ? PH_TXT2 : PH_TXT, 0, W - 40, ALIGN_LEFT);
    icon_draw_rot("ph_down", x + W - 24, ry + 14, 20, PH_TXT2, L.otherOpen ? 180 : 0);
    hit_act(x, ry, W, 48, ph_other, 0, 0);
    y += 48;
    if (L.otherOpen) {
      qr_draw(L.link, SB_W / 2 - 80, y + 4, 160, 12, 8);
      y += 4 + 160 + 10;
      text_draw(L.code, SB_W / 2 + 2, y, 22, 800, PH_TXT, 4, W, ALIGN_CENTER);
      y += text_line_height(22) + 6;
      y += para(T("Scan this code with another device's camera, or open the link there and enter the code."), x, y, W,
                PH_TX_SMALL + 1, 500, PH_TXT2, ALIGN_CENTER, 18, 3) +
           8;
    }
  }
  gfx_rect(x, y + 12, W / 2 - 24, 1, WHITE_A(40));
  gfx_rect(x + W / 2 + 24, y + 12, W / 2 - 24, 1, WHITE_A(40));
  text_draw(T("or"), SB_W / 2, y + 12 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 600, PH_TXT2, 0, 0,
            ALIGN_CENTER);
  y += 28;
  ph_button(T("Use email and password"), x, y, W, 52, 1, ph_stage, ST_EMAIL, 0);
  float b, t, l, r;
  form_safe(&t, &b, &l, &r);
  float ly = SB_H - b - PH_TOUCH - 8;
  if (ly > y + 52 + 8)
    ph_link(T("What do I need?"), SB_W / 2, ly, W, ph_sheet, 1, 0, PH_TXT2);
}
/* email and password; the keyboard may cover the lower part of the page, which then moves up by as much as it must */
static void draw_email(float top, float shift) {
  float W = col_w(), x = (SB_W - W) / 2, y = top + 8 - shift;
  int pr = touch_pressed(NULL, ph_stage, ST_WAYS, 0);
  icon_draw("ph_back", x - 6, y + 10, 24, pr ? PH_TXT2 : PH_TXT);
  text_draw(T("Other ways to sign in"), x + 22, y + 22 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 600,
            pr ? PH_TXT2 : PH_TXT, 0, W - 30, ALIGN_LEFT);
  hit_act(x - 8, y, W, 44, ph_stage, ST_WAYS, 0);
  y += 52;
  text_draw(T("Sign in with email"), x, y, PH_TX_H1 + 2, 800, PH_TXT, -0.4f, W, ALIGN_LEFT);
  y += text_line_height(PH_TX_H1 + 2) + 2;
  text_draw(T(L.svc ? "Your Nuvio account" : "Your Stremio account"), x, y, PH_TX_BODY + 1, 500, PH_TXT2, 0, W,
            ALIGN_LEFT);
  y += 34;
  ph_input(x, y, W, 0, T("Email"), L.email, PF_EMAIL, PF_NEXT, 0);
  y += 56;
  if (L.errKind == ER_NO_EMAIL || L.errKind == ER_BAD_EMAIL) {
    text_draw(T(L.errKind == ER_NO_EMAIL ? "Enter your email" : "That does not look like an email address"), x + 4, y,
              PH_TX_SMALL + 1, 600, PH_ERR, 0, W, ALIGN_LEFT);
    y += 20;
  }
  y += 6;
  ph_input(x, y, W, 1, T("Password"), L.pass, PF_PASSWORD, PF_GO, 48);
  {
    int pe = touch_pressed(NULL, ph_eye, 0, 0);
    icon_draw(L.showPass ? "eyeOff" : "eye", x + W - 38, y + 14, 24, pe ? PH_TXT : PH_TXT2);
    hit_act(x + W - 52, y, 52, 52, ph_eye, 0, 0);
  }
  y += 56;
  {
    const char *m = NULL;
    switch (L.errKind) {
    case ER_NO_PASS:
      m = "Enter your password";
      break;
    case ER_CREDENTIALS:
      m = "Wrong email or password. Check them and try again.";
      break;
    case ER_NET:
      m = "No connection. Check your internet and try again.";
      break;
    case ER_OTHER:
      m = L.err[0] ? L.err : "Sign-in failed";
      break;
    }
    if (m)
      y += para(T(m), x + 4, y, W - 8, PH_TX_SMALL + 1, 600, PH_ERR, ALIGN_LEFT, 18, 3) + 2;
  }
  y += 12;
  const char *bl = L.busy ? "Signing in…" : L.errKind == ER_NET || L.errKind == ER_OTHER ? "Try again" : "Sign in";
  ph_button(T(bl), x, y, W, 52, L.busy ? 2 : 0, ph_signin, 0, 0);
  y += 52 + 6;
  if (!L.svc)
    ph_link(T("Forgot your password?"), SB_W / 2, y, W, ph_open, 1, 0, PH_TXT2);
}
/* the sheet that says what is needed: an account, and addons */
static void draw_sheet(void) {
  float k = L.sheetK;
  if (k < 0.004f)
    return;
  float W = col_w(), x = (SB_W - W) / 2, b, t, l, r;
  form_safe(&t, &b, &l, &r);
  hit_act(0, 0, SB_W, SB_H, ph_sheet, 0, 0);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(150 * k)));
  const char *h1 = "An account",
             *p1 = "Origin signs in to the Stremio or Nuvio account you already have. It cannot create "
                   "one for you.",
             *h2 = "Addons",
             *p2 = "Titles come from the addons in your account. Origin has none of its own and hosts nothing, so "
                   "without addons it stays empty.";
  float hh = 26 + 24 + 16 + 24 + para("", 0, 0, W, 1, 1, 0, 0, 1, 1) * 0;
  int n1 = text_wrap_count(T(p1), W - 44, 4, PH_TX_BODY + 1, 500, 0),
      n2 = text_wrap_count(T(p2), W - 44, 5, PH_TX_BODY + 1, 500, 0);
  hh += 22 + n1 * 21 + 18 + 22 + n2 * 21 + 22 + 52 + 8 + 52 + 16 + b;
  float sy = SB_H - hh * k;
  hit_shield(0, sy, SB_W, hh + 60);
  gfx_rrect(0, sy, SB_W, hh + 60, 22, PH_SURF);
  gfx_rrect(SB_W / 2 - 18, sy + 8, 36, 4, 2, WHITE_A(60));
  float y = sy + 26;
  text_draw(T("What you need"), x, y, 20, 800, PH_TXT, -0.2f, W, ALIGN_LEFT);
  y += 38;
  const char *hs[2] = { h1, h2 }, *ps[2] = { p1, p2 };
  for (int i = 0; i < 2; i++) {
    gfx_rrect(x, y + 1, 28, 28, 14, col_alpha(ACC | 0xff000000u, 0.25f));
    char num[4];
    snprintf(num, sizeof num, "%d", i + 1);
    text_draw(num, x + 14, y + 15 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 800, ACC | 0xff000000u, 0, 0,
              ALIGN_CENTER);
    text_draw(T(hs[i]), x + 44, y + 2, PH_TX_BODY + 2, 700, PH_TXT, 0, W - 44, ALIGN_LEFT);
    y += 24 + para(T(ps[i]), x + 44, y + 24, W - 44, PH_TX_BODY + 1, 500, PH_TXT2, ALIGN_LEFT, 21, 5) + 18;
  }
  y += 4;
  ph_button(T(L.svc ? "Create a Nuvio account" : "Create a Stremio account"), x, y, W, 52, 1, ph_open, 0, 0);
  y += 60;
  ph_button(T("Got it"), x, y, W, 52, 0, ph_sheet, 0, 0);
}
static void draw_phone(void) {
  login_backdrop_draw();
  float top = phone_top_inset();
  hit_act(0, 0, SB_W, SB_H, ph_bg, 0, 0); /* below everything: a tap on empty page closes the keyboard */
  if (L.done || L.loadingProfiles) {
    draw_wordmark(SB_H * 0.08f, 34);
    text_draw(T(L.done ? "Signing in…" : "Loading profiles…"), SB_W / 2, SB_H * 0.08f + 96, PH_TX_ROW, 600, PH_TXT2, 0,
              col_w(), ALIGN_CENTER);
    L.shown = 0;
    fields_trim();
    return;
  }
  if (L.stage == ST_INTRO && !L.adding)
    draw_intro(top);
  else if (L.stage == ST_EMAIL) {
    /* the page moves up only as far as the button needs, and never past the email's top */
    float shift = 0, kb = L.kbS;
    if (kb > 1) {
      float need = top + 8 + 52 + 34 + 56 + 56 + 12 + 52 + 12 + 40 - (SB_H - kb), keep = 52 + 8;
      shift = need > 0 ? (need < keep ? need : keep) : 0;
    }
    draw_email(top, shift);
  } else
    draw_ways(top);
  if (L.stage != ST_EMAIL)
    L.shown = 0;
  fields_trim();
  draw_sheet();
}
static void draw(void) {
  if (form_touch()) {
    draw_phone();
    return;
  }
  int rtl = app_rtl();
  /* the box: QR half | divider | form half, centred */
  float h2 = text_line_height(40), qrH = h2 + 10 + text_line_height(24) + 26 + 300 + 20 + text_line_height(46) +
                                         (L.stat[0] ? 14 + text_line_height(24) : 0);
#if SB_PRECISE_POINTER_NAV
  qrH += 76;
#endif
  float lin = 18 * 2 + text_line_height(28),
        fH = h2 + 22 + lin + 16 + lin + 16 + 10 + (16 * 2 + text_line_height(29)) + 16 + 28;
  float qrW = 300,
        fW = 520; /* the code's half is as wide as its widest line (the web's flex box), then the box is centred */
  {
    const char *ls[3] = { T("Sign in with your phone"), T("Scan the code with your camera"), L.stat };
    const int px[3] = { 40, 24, 24 }, wt[3] = { 700, 400, 400 };
    for (int i = 0; i < 3; i++) {
      float w = text_width(ls[i], px[i], wt[i], 0);
      if (w > qrW)
        qrW = w;
    }
    float cw = text_width(L.code, 46, 800, 9) + 9;
    if (cw > qrW)
      qrW = cw;
  }
#if SB_PRECISE_POINTER_NAV
  const char *browser = T("Sign in with your browser");
  qrW = fmaxf(qrW, text_width(browser, 26, 600, 0) + 48);
#endif
  float boxW = qrW + 90 + 1 + 90 + fW, boxH = qrH > fH ? qrH : fH, bx = rtl ? SB_W / 2 - fW - 90 : SB_W / 2 - qrW - 90, by = SB_H / 2 - boxH / 2;
  by -= L.osk.a.v * (osk_height() + 30) / 2; /* the keyboard below: the box moves up to share the screen */
  float doneK =
      L.done ? ease_apply(EASE_OUT, timer_x(&L.doneT) * 0.6f / 0.45f > 1 ? 1 : timer_x(&L.doneT) * 0.6f / 0.45f) : 0;
  float boxA = L.done ? 1 - (timer_x(&L.doneT) * 0.6f / 0.35f > 1 ? 1 : timer_x(&L.doneT) * 0.6f / 0.35f) : 1;
  if (profiles_is_open() || L.loadingProfiles)
    boxA = 0; /* the profiles have the screen */
  if (boxA > 0.001f) {
    gfx_opacity_push(boxA);
    gfx_scale_push(1 - 0.04f * doneK, 1 - 0.04f * doneK, SB_W / 2, SB_H / 2);
    float inX = L.in.on ? timer_x(&L.in) : (L.revealed ? 1 : 0);
    float k1 = L.revealed ? ease_apply(EASE_OUT, inX * 0.79f / 0.7f > 1 ? 1 : inX * 0.79f / 0.7f) : 0,
          k2 = L.revealed ? ease_apply(EASE_OUT, (inX * 0.79f - 0.09f) / 0.7f < 0 ? 0 : (inX * 0.79f - 0.09f) / 0.7f)
                          : 0;
    if (nv_configured() && L.osk.a.v < 0.01f) { /* which account: Stremio | Nuvio */
      static const char *const N[2] = { "Stremio", "Nuvio" };
      float sw = 220, sh = 72, sx = SB_W / 2 - sw, sy = by - 112;
      int foc = L.zone == 3;
      gfx_opacity_push(k1 < 0.004f ? 0.004f : k1);
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      lpill(sx + nx, sy + ny, 2 * sw, sh, sh / 2, 0, 7);
      for (int i = 0; i < 2; i++) {
        float x = sx + i * sw;
        int sel = L.svc == i;
        if (sel)
          gfx_rrect(x + 6 + nx, sy + 6 + ny, sw - 12, sh - 12, (sh - 12) / 2, foc ? WHITE_A(255) : WHITE_A(40));
        text_draw(N[i], x + sw / 2 + nx, sy + sh / 2 - text_line_height(30) / 2 + ny, 30, 700,
                  sel && foc ? INK : sel ? WHITE_A(255) : WHITE_A(150), 0, 0, ALIGN_CENTER);
        hit_add(x, sy, sw, sh, NULL, sw_act, i, 0);
      }
      gfx_opacity_pop();
    }
    { /* the name, at the top start corner (as Home's bar has its picture there), coming in with the form */
      float ww = splash_wordmark_width(48);
      gfx_opacity_push(k1);
      splash_wordmark_draw(rtl ? SB_W - 96 - ww : 96, 72, 48, WHITE_A(255));
      gfx_opacity_pop();
    }
    /* QR half */
    float qx = rtl ? bx + boxW - qrW : bx, qcx = qx + qrW / 2, y = by + (boxH - qrH) / 2;
    gfx_opacity_push(k1 < 0.004f ? 0.004f : k1);
    gfx_offset_push(0, 18 * (1 - k1));
#if SB_PRECISE_POINTER_NAV
    text_draw(T("Sign in"), qcx, y, 40, 700, WHITE_A(255), 0, qrW, ALIGN_CENTER);
    y += h2 + 10;
    int hover = app_ptr_over(qx, y, qrW, 54);
    gfx_rrect(qx, y, qrW, 54, 12, WHITE_A(L.qrOk ? (hover ? 235 : 210) : 32));
    text_draw(browser, qcx, y + (54 - text_line_height(26)) / 2, 26, 600,
              L.qrOk ? INK : WHITE_A(160), 0, qrW - 20, ALIGN_CENTER);
    if (L.qrOk) {
      if (L.zone == 4)
        gfx_ring(qx - 4, y - 4, qrW + 8, 62, 16, 2, WHITE_A(245));
      hit_act(qx, y, qrW, 54, login_browser, 0, 0);
    }
    y += 76;
#else
    text_draw(T("Sign in with your phone"), qcx, y, 40, 700, WHITE_A(255), 0, qrW, ALIGN_CENTER);
    y += h2 + 10;
#endif
    text_draw(T("Scan the code with your camera"), qcx, y, 24, 400, WHITE_A(191), 0, qrW, ALIGN_CENTER);
    y += text_line_height(24) + 26;
    if (L.qrOk)
      qr_draw(L.link, qcx - 150, y, 300, 18, 12);
    else
      gfx_rrect(qcx - 150, y, 300, 300, 18, WHITE_A(255));
    y += 300 + 20;
    text_draw(L.code, qcx + 4.5f, y, 46, 800, WHITE_A(255), 9, 0, ALIGN_CENTER);
    y += text_line_height(46) + 14;
    text_draw(L.stat, qcx, y, 24, 400, WHITE_A(191), 0, qrW, ALIGN_CENTER);
    gfx_offset_pop();
    gfx_opacity_pop();
    /* the divider */
    gfx_rect(rtl ? bx + fW + 90 : bx + qrW + 90, by, 1, boxH, WHITE_A((int)(36 * k1)));
    /* the form */
    float fx = rtl ? bx : bx + qrW + 90 + 1 + 90;
    y = by + (boxH - fH) / 2;
    gfx_opacity_push(k2 < 0.004f ? 0.004f : k2);
    gfx_offset_push(0, 18 * (1 - k2));
    text_draw(T("Or use email"), rtl ? fx + fW : fx, y, 40, 700, WHITE_A(255), 0, fW, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    y += h2 + 22;
    for (int f = 0; f < 2; f++) {
      int foc = L.zone == f;
      const char *v = f ? L.pass : L.email;
      char shown[256];
      if (f) {
        size_t n = 0;
        for (const char *p = v; *p; p++)
          if ((*p & 0xc0) != 0x80)
            n++;
        for (size_t i = 0; i < n && i < 120; i++) {
          shown[i * 3] = (char)0xe2;
          shown[i * 3 + 1] = (char)0x80;
          shown[i * 3 + 2] = (char)0xa2;
        }
        shown[(n < 120 ? n : 120) * 3] = 0;
      } else
        snprintf(shown, sizeof shown, "%s", v);
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      hit_add(fx, y, fW, lin, zone_focus, NULL, f, 0);
      lpill(fx + nx, y + ny, fW, lin, 14, foc, 4 + f);
      if (shown[0])
        text_draw(shown, rtl ? fx + fW - 26 + nx : fx + 26 + nx, y + 18 + ny, 28, foc ? 500 : 400,
                  foc ? INK : WHITE_A(255), 0, fW - 52, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      else
        text_draw(T(f ? "Password" : "Email"), rtl ? fx + fW - 26 + nx : fx + 26 + nx, y + 18 + ny, 28, 400,
                  foc ? col_alpha(INK, 0.6f) : WHITE_A(150), 0, fW - 52, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      if (foc && L.editing && ((int)(app_now() * 2) & 1)) {
        float cw = text_width(shown, 28, 500, 0);
        gfx_rect((rtl ? fx + fW - 26 - cw - 3 : fx + 26 + cw + 2) + nx, y + 18 + 2 + ny, 3, text_line_height(28) - 4,
                 INK);
      }
      y += lin + 16;
    }
    y += 10;
    {
      int foc = L.zone == 2;
      const char *lbl = T("Sign in");
      float bw = text_width(lbl, 29, 700, 0.2f) + 92, bh = 16 * 2 + text_line_height(29), bxx = fx + fW / 2 - bw / 2;
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      hit_add(bxx, y, bw, bh, zone_focus, NULL, 2, 0);
      lpill(bxx + nx, y + ny, bw, bh, bh / 2, foc, 6);
      text_draw(lbl, bxx + bw / 2 + nx, y + 16 + ny, 29, 700, foc ? INK : WHITE_A(255), 0.2f, 0, ALIGN_CENTER);
      y += bh + 16;
    }
    if (L.err[0])
      text_draw(L.err, rtl ? fx + fW : fx, y, 24, 400, RGB(0xff, 0x9a, 0x9a), 0, fW, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    if (L.osk.a.v > 0.001f) {
      float kw = 10 * 76 + 9 * 8;
      osk_draw(&L.osk, fx + fW / 2 - kw / 2 + (L.osk.a.v < 1 ? 0 : 0), by + boxH + 30, kw);
    } /* the TV's keyboard under the fields */
    gfx_offset_pop();
    gfx_opacity_pop();
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  if (L.done) { /* "Signed in! Loading…" with the running line */
    float x = timer_x(&L.doneT) * 0.6f;
    float da = x < 0.2f ? 0 : (x - 0.2f) / 0.4f > 1 ? 1 : (x - 0.2f) / 0.4f;
    login_loading_draw(L.doneAt, da);
  }
}
void login_loading_draw(double since, float a) {
  if (a <= 0.004f)
    return;
  gfx_opacity_push(a);
  text_draw(T("Signed in! Loading…"), SB_W / 2, SB_H / 2 - 44, 32, 700, WHITE_A(255), 0, 0, ALIGN_CENTER);
  float ly = SB_H / 2 - 44 + text_line_height(32) + 28, lx = SB_W / 2 - 190;
  gfx_rrect(lx, ly, 380, 4, 2, WHITE_A(31));
  gfx_clip_push(lx, ly, 380, 4);
  float ph = fmodf((float)(app_now() - since) / 1.25f, 1), p = ease_apply(EASE_IN_OUT, ph),
        sx = lx + 380 * 0.42f * (-1 + 3.4f * p);
  gfx_rrect_h(sx, ly, 380 * 0.21f, 4, 2, WHITE_A(0), WHITE_A(255));
  gfx_rrect_h(sx + 380 * 0.21f, ly, 380 * 0.21f, 4, 2, WHITE_A(255), WHITE_A(0));
  gfx_clip_pop();
  gfx_opacity_pop();
}
Screen loginScreen = { enter, leave, key, tick, draw, NULL, NULL, text };
