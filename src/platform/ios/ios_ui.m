/* iOS: what only UIKit and AVFoundation can do, for plat_ios.c. Every call may come from any thread; UIKit gets them on
   the main one. */
#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <SafariServices/SafariServices.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <stdatomic.h>

static atomic_int bright = -1; /* the screen's brightness 0-100, kept for the thread that asks */

static UIWindow *ui_window(SDL_Window *w) {
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  return w && SDL_GetWindowWMInfo(w, &i) && i.subsystem == SDL_SYSWM_UIKIT ? i.info.uikit.window : nil;
}
static void on_main(void (^b)(void)) {
  if ([NSThread isMainThread])
    b();
  else
    dispatch_async(dispatch_get_main_queue(), b);
}

/* the screen's turn: 0 as the device browses (a phone upright, a tablet either way), 1 sideways for a film. SDL reads
   its hint when UIKit asks which turns are allowed; the system is asked to ask again */
void ios_ui_orientation(int landscape) {
  BOOL pad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
  SDL_SetHint(SDL_HINT_ORIENTATIONS, landscape ? "LandscapeLeft LandscapeRight"
                                      : pad     ? "Portrait PortraitUpsideDown LandscapeLeft LandscapeRight"
                                                : "Portrait");
  on_main(^{
    UIInterfaceOrientationMask m = landscape ? UIInterfaceOrientationMaskLandscape
                                   : pad     ? UIInterfaceOrientationMaskAll
                                             : UIInterfaceOrientationMaskPortrait;
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes) {
      if (![s isKindOfClass:UIWindowScene.class])
        continue;
      UIWindowScene *ws = (UIWindowScene *)s;
      if (@available(iOS 16.0, *)) {
        [ws.windows.firstObject.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
        [ws requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                     initWithInterfaceOrientations:m]
                                    errorHandler:^(NSError *e) {
                                      (void)e;
                                    }];
      } else { /* (iOS 15: the device is told which way to turn) */
        [UIDevice.currentDevice setValue:@(landscape ? UIInterfaceOrientationLandscapeRight
                                                      : UIInterfaceOrientationPortrait)
                                  forKey:@"orientation"];
        [UIViewController attemptRotationToDeviceOrientation];
      }
    }
  });
}
void ios_ui_immersive(SDL_Window *w, int on) {
  SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, on ? "1" : "0"); /* 1: dimmed until touched, 0: shown */
  UIWindow *uw = ui_window(w);
  on_main(^{
    [uw.rootViewController setNeedsUpdateOfHomeIndicatorAutoHidden];
  });
}
void ios_ui_haptic(void) {
  on_main(^{
    UIImpactFeedbackGenerator *g = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
    [g impactOccurred];
  });
}
/* the status bar, notch and home indicator's room, in points (the caller turns them into pixels) */
void ios_ui_safe_area(SDL_Window *w, float *top, float *bottom, float *left, float *right) {
  UIWindow *uw = ui_window(w);
  UIEdgeInsets i = uw ? uw.safeAreaInsets : UIEdgeInsetsZero;
  *top = (float)i.top;
  *bottom = (float)i.bottom;
  *left = (float)i.left;
  *right = (float)i.right;
}
int ios_ui_brightness_get(void) {
  int b = atomic_load(&bright);
  on_main(^{
    atomic_store(&bright, (int)(UIScreen.mainScreen.brightness * 100 + .5));
  });
  return b;
}
int ios_ui_brightness_set(int pct) {
  if (pct > 100)
    pct = 100;
  atomic_store(&bright, pct);
  on_main(^{
    UIScreen.mainScreen.brightness = pct / 100.0;
  });
  return 1;
}
int ios_ui_volume_get(void) {
  return (int)([AVAudioSession sharedInstance].outputVolume * 100 + .5);
}
int ios_ui_open_url(const char *url) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  if (!u)
    return 0;
  on_main(^{
    [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
  });
  return 1;
}

/* ---- real text fields over the canvas ----
   A UITextField is made per id the first time the page places it, as a subview of SDL's own view (so that the system
   keyboard, the paste menu, the caret, selection and AutoFill belong to it). The page draws the box; the field is
   transparent. Everything here runs on the main thread (on_main). */
#define NFIELDS 4
@interface OriginField : NSObject <UITextFieldDelegate>
@property(nonatomic, strong) UITextField *tf;
@property(nonatomic) int ident;
@end
static OriginField *fields[NFIELDS];
static atomic_int kbHeight, focusedId = -1, pendingEv[8], pendingN;
static UIView *field_host(SDL_Window *w) {
  return ui_window(w).rootViewController.view;
}
static void push_event(int ev, int id) {
  int n = atomic_load(&pendingN);
  if (n < 8) {
    atomic_store(&pendingEv[n], ev * 16 + id);
    atomic_store(&pendingN, n + 1);
  }
}
@implementation OriginField
- (BOOL)textFieldShouldReturn:(UITextField *)t {
  push_event(1, self.ident);
  return NO; /* the page decides: on to the next field, or send the form */
}
- (void)textFieldDidBeginEditing:(UITextField *)t {
  atomic_store(&focusedId, self.ident);
}
- (void)textFieldDidEndEditing:(UITextField *)t {
  if (atomic_load(&focusedId) == self.ident)
    atomic_store(&focusedId, -1);
}
@end
static void keyboard_changed(NSNotification *n) {
  UIWindow *w = nil;
  for (UIScene *s in UIApplication.sharedApplication.connectedScenes)
    if ([s isKindOfClass:UIWindowScene.class] && ((UIWindowScene *)s).windows.firstObject)
      w = ((UIWindowScene *)s).windows.firstObject;
  CGRect f = [n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
  if (!w || [n.name isEqualToString:UIKeyboardWillHideNotification]) {
    atomic_store(&kbHeight, 0);
    return;
  }
  CGRect r = [w convertRect:f fromWindow:nil];
  float h = (float)(w.bounds.size.height - r.origin.y);
  atomic_store(&kbHeight, h > 0 ? (int)(h * 100) : 0); /* points x 100 */
}
static void keyboard_observe(void) {
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    for (NSString *nm in @[ UIKeyboardWillChangeFrameNotification, UIKeyboardWillHideNotification ])
      [NSNotificationCenter.defaultCenter addObserverForName:nm
                                                      object:nil
                                                       queue:NSOperationQueue.mainQueue
                                                  usingBlock:^(NSNotification *n) {
                                                    keyboard_changed(n);
                                                  }];
  });
}
static UIColor *argb(uint32_t c) {
  return [UIColor colorWithRed:((c >> 16) & 255) / 255.0
                         green:((c >> 8) & 255) / 255.0
                          blue:(c & 255) / 255.0
                         alpha:((c >> 24) & 255) / 255.0];
}
/* x, y, w, h in points; kind 0 text, 1 email, 2 password; ret 0 next, 1 go, 2 done */
void ios_ui_field_place(SDL_Window *win, int id, float x, float y, float w, float h, const char *ph, int kind, int ret,
                        int secure, uint32_t tint) {
  if (id < 0 || id >= NFIELDS)
    return;
  NSString *hint = [NSString stringWithUTF8String:ph ? ph : ""];
  on_main(^{
    keyboard_observe();
    UIView *host = field_host(win);
    if (!host)
      return;
    OriginField *f = fields[id];
    if (!f) {
      f = fields[id] = [OriginField new];
      f.ident = id;
      UITextField *t = [[UITextField alloc] initWithFrame:CGRectZero];
      t.delegate = f;
      t.backgroundColor = UIColor.clearColor;
      t.borderStyle = UITextBorderStyleNone;
      t.textColor = argb(0xfff2f1f6);
      t.keyboardAppearance = UIKeyboardAppearanceDark;
      t.autocapitalizationType = UITextAutocapitalizationTypeNone;
      t.autocorrectionType = UITextAutocorrectionTypeNo;
      t.spellCheckingType = UITextSpellCheckingTypeNo;
      t.clearButtonMode = UITextFieldViewModeNever;
      t.font = [UIFont systemFontOfSize:17];
      f.tf = t;
      [host addSubview:t];
    }
    UITextField *t = f.tf;
    if (t.superview != host)
      [host addSubview:t];
    CGRect fr = CGRectMake(x, y, w, h);
    if (!CGRectEqualToRect(t.frame, fr))
      t.frame = fr;
    t.hidden = NO;
    t.tintColor = argb(tint);
    if (![t.placeholder isEqualToString:hint] || !t.attributedPlaceholder)
      t.attributedPlaceholder = [[NSAttributedString alloc]
          initWithString:hint
              attributes:@{NSForegroundColorAttributeName : argb(0xa8f2f1f6), NSFontAttributeName : [UIFont systemFontOfSize:17]}];
    UIKeyboardType kt = kind == 1 ? UIKeyboardTypeEmailAddress : UIKeyboardTypeDefault;
    if (t.keyboardType != kt) {
      t.keyboardType = kt;
      if (t.isFirstResponder)
        [t reloadInputViews];
    }
    t.returnKeyType = ret == 1 ? UIReturnKeyGo : ret == 0 ? UIReturnKeyNext : UIReturnKeyDone;
    t.enablesReturnKeyAutomatically = NO;
    if (kind == 1)
      t.textContentType = UITextContentTypeUsername; /* the manager offers its logins on the email */
    else if (kind == 2)
      t.textContentType = UITextContentTypePassword;
    else
      t.textContentType = nil;
    if (t.secureTextEntry != (secure ? YES : NO)) { /* a toggle that keeps what was typed (UIKit empties it) */
      NSString *keep = t.text;
      t.text = @"";
      t.secureTextEntry = secure ? YES : NO;
      t.text = keep;
      t.font = [UIFont systemFontOfSize:17];
    }
  });
}
void ios_ui_field_hide(int id) {
  if (id < 0 || id >= NFIELDS)
    return;
  on_main(^{
    OriginField *f = fields[id];
    if (!f || f.tf.hidden)
      return;
    if (f.tf.isFirstResponder)
      [f.tf resignFirstResponder];
    f.tf.hidden = YES;
  });
}
int ios_ui_field_text(int id, char *out, int cap) {
  __block int n = 0;
  if (id < 0 || id >= NFIELDS || cap < 1)
    return 0;
  void (^rd)(void) = ^{
    OriginField *f = fields[id];
    const char *u = f ? f.tf.text.UTF8String : "";
    snprintf(out, (size_t)cap, "%s", u ? u : "");
    n = (int)strlen(out);
  };
  if ([NSThread isMainThread])
    rd();
  else
    dispatch_sync(dispatch_get_main_queue(), rd);
  return n;
}
void ios_ui_field_set_text(int id, const char *s) {
  if (id < 0 || id >= NFIELDS)
    return;
  NSString *v = [NSString stringWithUTF8String:s ? s : ""];
  on_main(^{
    if (fields[id])
      fields[id].tf.text = v;
  });
}
void ios_ui_field_focus(int id) {
  on_main(^{
    if (id < 0) {
      for (int i = 0; i < NFIELDS; i++)
        if (fields[i].tf.isFirstResponder)
          [fields[i].tf resignFirstResponder];
      return;
    }
    if (id < NFIELDS && fields[id] && !fields[id].tf.hidden)
      [fields[id].tf becomeFirstResponder];
  });
}
int ios_ui_field_focused(void) {
  return atomic_load(&focusedId);
}
int ios_ui_field_poll(int *id) {
  int n = atomic_load(&pendingN);
  if (n <= 0)
    return 0;
  int e = atomic_load(&pendingEv[0]);
  for (int i = 1; i < n; i++)
    atomic_store(&pendingEv[i - 1], atomic_load(&pendingEv[i]));
  atomic_store(&pendingN, n - 1);
  *id = e % 16;
  return e / 16;
}
float ios_ui_keyboard_height(void) {
  return atomic_load(&kbHeight) / 100.0f;
}
void ios_ui_field_type(const char *utf8) {
  NSString *v = [NSString stringWithUTF8String:utf8 ? utf8 : ""];
  on_main(^{
    int id = atomic_load(&focusedId);
    if (id >= 0 && id < NFIELDS && fields[id])
      [fields[id].tf insertText:v];
  });
}

/* ---- the service's page in a sheet ---- */
@interface OriginSheet : NSObject <SFSafariViewControllerDelegate>
@end
static SFSafariViewController *sheet;
static OriginSheet *sheetDelegate;
@implementation OriginSheet
- (void)safariViewControllerDidFinish:(SFSafariViewController *)c {
  sheet = nil;
}
@end
int ios_ui_sheet_open(SDL_Window *w, const char *url) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  if (!u || !([u.scheme isEqualToString:@"https"]))
    return 0;
  on_main(^{
    UIViewController *top = ui_window(w).rootViewController;
    while (top.presentedViewController)
      top = top.presentedViewController;
    if (!top || sheet)
      return;
    SFSafariViewControllerConfiguration *c = [SFSafariViewControllerConfiguration new];
    c.barCollapsingEnabled = YES;
    sheet = [[SFSafariViewController alloc] initWithURL:u configuration:c];
    sheet.preferredBarTintColor = argb(0xff121214);
    sheet.preferredControlTintColor = UIColor.whiteColor;
    sheet.dismissButtonStyle = SFSafariViewControllerDismissButtonStyleClose;
    if (!sheetDelegate)
      sheetDelegate = [OriginSheet new];
    sheet.delegate = sheetDelegate;
    [top presentViewController:sheet animated:YES completion:nil];
  });
  return 1;
}
void ios_ui_sheet_close(void) {
  on_main(^{
    if (sheet) {
      [sheet dismissViewControllerAnimated:YES completion:nil];
      sheet = nil;
    }
  });
}
