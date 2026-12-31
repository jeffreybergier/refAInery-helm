#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include "composer.h"
#include "window.h"

int rf_ios_copy(const char *text)
{
  NSString *value = [NSString stringWithUTF8String:text];
  UIPasteboard *board = [UIPasteboard generalPasteboard];
  if (!value || !board) return 0;
  NSInteger before = [board changeCount];
  [board setString:value];
  return [board changeCount] != before;
}

int rf_ios_open_external(const char *url)
{
  NSURL *target = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  return target && [[UIApplication sharedApplication] openURL:target];
}

/* Let UIKit evaluate the keyboard's actual curve, including system curves
 * without a public UIViewAnimationCurve name. The transparent, noninteractive
 * marker outlives a resigning editor. No block retains an App or RFComposer. */
static UIView *keyboardClock; /* Borrowed from the host until completion. */

double rf_ios_keyboard_phase(void)
{
  CALayer *layer = [[keyboardClock layer] presentationLayer];
  return layer ? [layer position].y / 100.0 : -1.;
}

static void track_keyboard(UIView *host, NSTimeInterval duration, NSUInteger curve)
{
  UIView *marker = [[UIView alloc] initWithFrame:CGRectMake(-2, 0, 1, 1)];
  [marker setUserInteractionEnabled:NO];
  [marker setCenter:CGPointMake(-2, 0)];
  [host addSubview:marker];
  keyboardClock = marker;
  [UIView animateWithDuration:duration delay:0
    options:(curve << 16) | UIViewAnimationOptionAllowUserInteraction
    animations:^{ [marker setCenter:CGPointMake(-2, 100)]; }
    completion:^(BOOL finished) {
      (void)finished;
      if (keyboardClock == marker) keyboardClock = nil;
      [marker removeFromSuperview];
    }];
  [marker release];
}

/* The SDL window retains its normal bounds. Only the usable content area
 * shrinks, so both UIKit selection handles and SDL buttons stay hittable. */
@interface RFComposer : NSObject <UITextViewDelegate> {
  void *context_;
  UIView *field_;
  UITextView *composer_; /* Non-owning aliases; field_ owns the active view. */
  UITextField *search_;
  NSString *committed_;
  BOOL marked_, covered_;
  NSTimeInterval keyboardDuration_;
  NSUInteger keyboardCurve_;
}
- (id)initWithHost:(UIView *)host context:(void *)context ink:(SDL_Color)ink
            search:(BOOL)search;
- (BOOL)place:(CGRect)frame draft:(const char *)draft;
- (void)close;
@end

@implementation RFComposer
- (id)initWithHost:(UIView *)host context:(void *)context ink:(SDL_Color)ink
            search:(BOOL)search
{
  self = [super init];
  if (!self) return nil;
  context_ = context;
  UIColor *color = [UIColor colorWithRed:ink.r / 255.0 green:ink.g / 255.0
                                   blue:ink.b / 255.0 alpha:1.0];
  if (search) {
    search_ = [[UITextField alloc] initWithFrame:CGRectZero];
    field_ = search_;
    [search_ setTextColor:color];
    [search_ setFont:[UIFont systemFontOfSize:15]];
    [search_ setAccessibilityLabel:@"Search sessions"];
    [search_ setPlaceholder:@"Search sessions"];
    [search_ setReturnKeyType:UIReturnKeySearch];
    [search_ setContentVerticalAlignment:UIControlContentVerticalAlignmentCenter];
    [search_ addTarget:self action:@selector(searchChanged:)
      forControlEvents:UIControlEventEditingChanged];
  } else {
    composer_ = [[UITextView alloc] initWithFrame:CGRectZero];
    field_ = composer_;
    [composer_ setTextColor:color];
    [composer_ setFont:[UIFont systemFontOfSize:15]];
    [composer_ setAccessibilityLabel:@"Composer"];
    [composer_ setReturnKeyType:UIReturnKeyDefault];
    [composer_ setDelegate:self];
  }
  [field_ setOpaque:NO];
  [field_ setBackgroundColor:[UIColor clearColor]];
  [host addSubview:field_];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:self selector:@selector(keyboardFrame:)
                 name:UIKeyboardWillChangeFrameNotification object:nil];
  [center addObserver:self selector:@selector(keyboardFrame:)
                 name:UIKeyboardWillShowNotification object:nil];
  [center addObserver:self selector:@selector(keyboardHidden:)
                 name:UIKeyboardWillHideNotification object:nil];
  return self;
}

- (void)keyboard:(NSNotification *)note covered:(double)fraction editor:(double)editor
{
  NSDictionary *info = [note userInfo];
  NSNumber *duration = [info objectForKey:UIKeyboardAnimationDurationUserInfoKey];
  NSNumber *curve = [info objectForKey:UIKeyboardAnimationCurveUserInfoKey];
  if (duration) keyboardDuration_ = [duration doubleValue];
  if (curve) keyboardCurve_ = [curve unsignedIntegerValue];
  covered_ = fraction > 0;
  NSTimeInterval seconds = [UIView areAnimationsEnabled] ? keyboardDuration_ : 0;
  Uint32 ms = seconds > 0 && seconds < 5 ? (Uint32)(seconds * 1000 + .5) : 0;
  if (rf_ios_keyboard(context_, fraction, editor, ms))
    track_keyboard([field_ superview], seconds, keyboardCurve_);
}

- (void)keyboardFrame:(NSNotification *)note
{
  UIView *host = [field_ superview];
  UIWindow *window = [host window];
  NSValue *end = [[note userInfo] objectForKey:UIKeyboardFrameEndUserInfoKey];
  CGFloat height = CGRectGetHeight([host bounds]);
  if (!window || !end || height <= 0) return;
  CGRect screen = [end CGRectValue];
  CGRect local = [host convertRect:[window convertRect:screen fromWindow:nil]
                          fromView:window];
  CGRect overlap = CGRectIntersection([host bounds], local);
  double covered = CGRectIsNull(overlap) ? 0 : CGRectGetHeight(overlap);
  /* Three lines plus the native text container padding and SDL border. */
  CGFloat preferred = search_ ? 0 : 3 * [[composer_ font] lineHeight] + 20;
  [self keyboard:note covered:covered / height editor:preferred / height];
}

- (void)keyboardHidden:(NSNotification *)note
{
  [self keyboard:note covered:0 editor:0];
}

- (BOOL)place:(CGRect)frame draft:(const char *)draft
{
  if (!CGRectEqualToRect(frame, [field_ frame])) [field_ setFrame:frame];
  /* Don't reset the caret, scroll offset or undo stack on SDL redraws. */
  if (!marked_ && (!committed_ || strcmp([committed_ UTF8String], draft))) {
    NSString *value = [[NSString alloc] initWithUTF8String:draft];
    if (!value) return NO;
    [committed_ release];
    committed_ = value;
    if (search_) {
      [search_ setText:value];
    } else {
      [composer_ setText:value];
      NSRange tail = NSMakeRange([value length], 0);
      [composer_ setSelectedRange:tail];
      [composer_ scrollRangeToVisible:tail];
    }
  }
  return [field_ isFirstResponder] || [field_ becomeFirstResponder];
}

- (void)changed:(NSString *)value marked:(BOOL)marked
{
  marked_ = marked;
  if (marked_) {
    rf_ios_edit(context_, NULL, 0, 1);
    return;
  }
  if (rf_ios_edit(context_, [value UTF8String],
                  [value lengthOfBytesUsingEncoding:NSUTF8StringEncoding], 0)) {
    NSString *copy = [value copy];
    [committed_ release];
    committed_ = copy;
  } else {
    if (search_) [search_ setText:committed_];
    else [composer_ setText:committed_];
  }
}

- (void)searchChanged:(UITextField *)field
{
  [self changed:[field text] marked:[field markedTextRange] != nil];
}

- (void)textViewDidChange:(UITextView *)view
{
  [self changed:[view text] marked:[view markedTextRange] != nil];
}

- (void)textViewDidChangeSelection:(UITextView *)view
{
  /* A conversion can finish without changing the displayed string. */
  if (marked_ && ![view markedTextRange]) [self textViewDidChange:view];
}

- (void)close
{
  [composer_ setDelegate:nil];
  [search_ removeTarget:self action:@selector(searchChanged:)
       forControlEvents:UIControlEventEditingChanged];
  /* Capture WillHide before detaching. Some keyboards defer it until after
   * close, in which case reuse the last timing without borrowing context_. */
  [field_ resignFirstResponder];
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  if (covered_) [self keyboardHidden:nil];
  [field_ removeFromSuperview];
}

- (void)dealloc
{
  [field_ release];
  [committed_ release];
  [super dealloc];
}
@end

static RFComposer *editor;

int rf_ios_editor_show(SDL_Window *window, void *context, SDL_Rect box,
                       int width, int height, SDL_Color ink, const char *draft,
                       int search)
{
  if (width <= 0 || height <= 0) return 0;
  UIView *host = rf_ios_host_view(window);
  if (!host) return 0;
  if (!editor) editor = [[RFComposer alloc] initWithHost:host context:context
                                                     ink:ink search:!!search];
  CGFloat sx = CGRectGetWidth([host bounds]) / width;
  CGFloat sy = CGRectGetHeight([host bounds]) / height;
  CGRect frame = CGRectMake(box.x * sx, box.y * sy, box.w * sx, box.h * sy);
  return [editor place:CGRectInset(frame, search ? 10 : 3, 1) draft:draft];
}

void rf_ios_editor_close(void)
{
  [editor close];
  [editor release];
  editor = nil;
}
