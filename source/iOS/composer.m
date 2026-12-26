#import <UIKit/UIKit.h>
#include "composer.h"
#include <SDL_syswm.h>

/* The SDL window retains its normal bounds. Only the usable content area
 * shrinks, so both UIKit selection handles and SDL buttons stay hittable. */
@interface RFComposer : NSObject <UITextViewDelegate> {
  void *context_;
  UITextView *field_;
  NSString *committed_;
  BOOL marked_;
}
- (id)initWithHost:(UIView *)host context:(void *)context ink:(SDL_Color)ink;
- (BOOL)place:(CGRect)frame draft:(const char *)draft;
- (void)close;
@end

@implementation RFComposer
- (id)initWithHost:(UIView *)host context:(void *)context ink:(SDL_Color)ink
{
  self = [super init];
  if (!self) return nil;
  context_ = context;
  field_ = [[UITextView alloc] initWithFrame:CGRectZero];
  [field_ setOpaque:NO];
  [field_ setBackgroundColor:[UIColor clearColor]];
  [field_ setTextColor:[UIColor colorWithRed:ink.r / 255.0 green:ink.g / 255.0
                                      blue:ink.b / 255.0 alpha:1.0]];
  [field_ setFont:[UIFont systemFontOfSize:15]];
  [field_ setAccessibilityLabel:@"Composer"];
  [field_ setReturnKeyType:UIReturnKeyDefault];
  [field_ setDelegate:self];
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
  CGFloat preferred = 3 * [[field_ font] lineHeight] + 20;
  rf_ios_keyboard(context_, covered / height, preferred / height);
}

- (void)keyboardHidden:(NSNotification *)note
{
  (void)note;
  rf_ios_keyboard(context_, 0, 0);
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
    [field_ setText:value];
    NSRange tail = NSMakeRange([value length], 0);
    [field_ setSelectedRange:tail];
    [field_ scrollRangeToVisible:tail];
  }
  return [field_ isFirstResponder] || [field_ becomeFirstResponder];
}

- (void)textViewDidChange:(UITextView *)view
{
  marked_ = [view markedTextRange] != nil;
  if (marked_) {
    rf_ios_edit(context_, NULL, 0, 1);
    return;
  }
  NSString *value = [view text];
  if (rf_ios_edit(context_, [value UTF8String],
                  [value lengthOfBytesUsingEncoding:NSUTF8StringEncoding], 0)) {
    NSString *copy = [value copy];
    [committed_ release];
    committed_ = copy;
  } else {
    [view setText:committed_];
  }
}

- (void)textViewDidChangeSelection:(UITextView *)view
{
  /* A conversion can finish without changing the displayed string. */
  if (marked_ && ![view markedTextRange]) [self textViewDidChange:view];
}

- (void)close
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [field_ setDelegate:nil];
  [field_ resignFirstResponder];
  [field_ removeFromSuperview];
  rf_ios_keyboard(context_, 0, 0);
}

- (void)dealloc
{
  [field_ release];
  [committed_ release];
  [super dealloc];
}
@end

static RFComposer *editor;

static UIView *host_view(SDL_Window *window)
{
  SDL_SysWMinfo info;
  SDL_VERSION(&info.version);
  if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_UIKIT) return nil;
  return [[info.info.uikit.window rootViewController] view];
}

/* SDL 2.0.3 reports backing pixels, UIKit lays out the same view in points. */
void rf_ios_view_points(SDL_Window *window, int *width, int *height)
{
  UIView *host = host_view(window);
  if (!host || CGRectIsEmpty([host bounds])) return;
  *width = (int)CGRectGetWidth([host bounds]);
  *height = (int)CGRectGetHeight([host bounds]);
}

int rf_ios_editor_show(SDL_Window *window, void *context, SDL_Rect box,
                       int width, int height, SDL_Color ink, const char *draft)
{
  if (width <= 0 || height <= 0) return 0;
  UIView *host = host_view(window);
  if (!host) return 0;
  if (!editor) editor = [[RFComposer alloc] initWithHost:host context:context ink:ink];
  CGFloat sx = CGRectGetWidth([host bounds]) / width;
  CGFloat sy = CGRectGetHeight([host bounds]) / height;
  CGRect frame = CGRectMake(box.x * sx, box.y * sy, box.w * sx, box.h * sy);
  return [editor place:CGRectInset(frame, 3, 1) draft:draft];
}

void rf_ios_editor_close(void)
{
  [editor close];
  [editor release];
  editor = nil;
}
