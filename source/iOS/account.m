#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <Security/Security.h>
#import <AIKeychainStore.h>
#include "account.h"
#include "noc_platform.h"
#include "window.h"

static NSString *const kAccount = @"refAInery.HELM";

/* Only one Internet Password in this app's private group. Changing hosts
 * requires sign-out: never submit a saved token to an edited origin. */
static AIKeychainStore *savedStore(NSError **error)
{
  return [AIKeychainStore internetPasswordStoreForKey:kAccount error:error];
}

int rf_ios_credentials(RFNocProfile *profile)
{
  @autoreleasepool {
    NSError *error = nil;
    AIKeychainStore *store = savedStore(&error);
    if (!store) return [error code] == errSecItemNotFound ? 0 : -1;
    NSString *token = [store stringForKey:kAccount error:&error];
    return rf_noc_profile_set(profile, [[store serverURLString] UTF8String],
                              [token UTF8String]) ? 1 : -1;
  }
}

static BOOL saveProfile(const RFNocProfile *profile, BOOL replacing)
{
  NSString *origin = [NSString stringWithUTF8String:profile->origin];
  NSError *error = nil;
  AIKeychainStore *store = savedStore(&error);
  if (replacing) {
    if (![[store serverURLString] isEqualToString:origin]) return NO;
  } else {
    if (store || [error code] != errSecItemNotFound) return NO;
    store = [[[AIKeychainStore alloc] initWithServer:[NSURL URLWithString:origin]
        protocolType:AIKeychainProtocolHTTPS
        authenticationType:AIKeychainAuthenticationDefault
        securityDomain:nil] autorelease];
    [store setLabel:@"refAInery NOC"];
    [store setAccessibility:AIKeychainAccessibilityWhenUnlockedThisDeviceOnly];
  }
  return [store setString:[NSString stringWithUTF8String:profile->pat]
                   forKey:kAccount error:&error];
}

static UIColor *ink(SDL_Color c)
{
  return [UIColor colorWithRed:c.r/255.0 green:c.g/255.0 blue:c.b/255.0 alpha:1];
}

/* Reuse the home screen's FLOOR illustration. Copy one frame from the
 * shared ARGB atlas so UIKit can scroll it with the fields. */
static UIImage *room(SDL_Renderer *renderer, const RFTheme *theme)
{
  RFFactory factory = {0};
  rf_factory_draw(&factory, renderer, theme, RF_ROOM_FLOOR, (SDL_Rect){0,0,1,1}, 0);
  UIImage *image = nil;
  if (factory.theme) {
    SDL_Surface *s = factory.surface;
    int h = s->h/RF_ROOM_COUNT;
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate((char *)s->pixels+RF_ROOM_FLOOR*h*s->pitch,
      s->w, h, 8, s->pitch, space, kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst);
    if (context) {
      CGImageRef snapshot = CGBitmapContextCreateImage(context);
      if (snapshot) image = [UIImage imageWithCGImage:snapshot];
      CGImageRelease(snapshot);
      CGContextRelease(context);
    }
    CGColorSpaceRelease(space);
  }
  rf_factory_clear(&factory);
  return image;
}

/* Attributed placeholders are unavailable on the iOS 5 deployment floor. */
@interface RFAccountField : UITextField {
  UIColor *hintColor_;
}
@property(nonatomic, retain) UIColor *hintColor;
@end

@implementation RFAccountField
@synthesize hintColor = hintColor_;
- (void)drawPlaceholderInRect:(CGRect)rect
{
  UILabel *hint = [[UILabel alloc] initWithFrame:rect];
  [hint setFont:[self font]];
  [hint setTextColor:hintColor_];
  [hint setText:[self placeholder]];
  [hint drawTextInRect:rect];
  [hint release];
}
- (void)dealloc
{
  [hintColor_ release];
  [super dealloc];
}
@end

@interface RFAccountView : UIScrollView <UITextFieldDelegate> {
  const RFTheme *theme_;
  UIImageView *room_;
  UIView *panel_;
  UITextField *server_, *token_;
  UILabel *title_, *message_;
  UIView *wordmark_;
  UIButton *connect_, *back_, *forget_;
  CGFloat keyboard_;
  BOOL saved_, retry_, confirm_, busy_;
  RFNocProfile pending_;
}
@property(nonatomic, assign) BOOL finished;
@end

@implementation RFAccountView
@synthesize finished = finished_;

- (UILabel *)label:(NSString *)text y:(CGFloat)y size:(CGFloat)size
{
  UILabel *label = [[[UILabel alloc] initWithFrame:CGRectMake(20,y,240,26)] autorelease];
  [label setAutoresizingMask:UIViewAutoresizingFlexibleWidth];
  [label setBackgroundColor:[UIColor clearColor]];
  [label setTextColor:ink(theme_->ink)];
  [label setFont:[UIFont boldSystemFontOfSize:size]];
  [label setText:text];
  [panel_ addSubview:label];
  return label;
}

- (UITextField *)field:(NSString *)hint y:(CGFloat)y secure:(BOOL)secure
{
  RFAccountField *field = [[[RFAccountField alloc] initWithFrame:CGRectMake(20,y,240,44)] autorelease];
  [field setAutoresizingMask:UIViewAutoresizingFlexibleWidth];
  [field setBackgroundColor:ink(theme_->plate)];
  [[field layer] setBorderWidth:1];
  [[field layer] setBorderColor:[ink(theme_->edge) CGColor]];
  [[field layer] setCornerRadius:8];
  [field setLeftView:[[[UIView alloc] initWithFrame:CGRectMake(0,0,10,1)] autorelease]];
  [field setLeftViewMode:UITextFieldViewModeAlways];
  [field setContentVerticalAlignment:UIControlContentVerticalAlignmentCenter];
  [field setTextColor:ink(theme_->ink)];
  [field setFont:[UIFont systemFontOfSize:16]];
  [field setHintColor:ink(theme_->dim)];
  [field setPlaceholder:hint];
  [field setKeyboardAppearance:theme_ == &rf_after_hours ? UIKeyboardAppearanceAlert : UIKeyboardAppearanceDefault];
  [field setAccessibilityLabel:secure ? @"Personal access token" : @"Server URL"];
  [field setAutocorrectionType:UITextAutocorrectionTypeNo];
  [field setAutocapitalizationType:UITextAutocapitalizationTypeNone];
  [field setSecureTextEntry:secure];
  [field setKeyboardType:secure ? UIKeyboardTypeASCIICapable : UIKeyboardTypeURL];
  [field setReturnKeyType:secure ? UIReturnKeyGo : UIReturnKeyNext];
  [field setDelegate:self];
  [panel_ addSubview:field];
  return field;
}

- (UIButton *)button:(NSString *)text frame:(CGRect)rect color:(SDL_Color)color action:(SEL)action
{
  UIButton *button = [UIButton buttonWithType:UIButtonTypeCustom];
  [button setFrame:rect];
  [button setTitle:text forState:UIControlStateNormal];
  [button setTitleColor:ink(color) forState:UIControlStateNormal];
  [button setTitleColor:ink(theme_->dim) forState:UIControlStateHighlighted];
  [[button titleLabel] setFont:[UIFont boldSystemFontOfSize:16]];
  [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
  [panel_ addSubview:button];
  return button;
}

- (id)initWithFrame:(CGRect)frame theme:(const RFTheme *)theme renderer:(SDL_Renderer *)renderer
{
  if (!(self = [super initWithFrame:frame])) return nil;
  theme_ = theme;
  [self setAutoresizingMask:UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight];
  [self setBackgroundColor:ink(theme_->soot)];
  room_ = [[[UIImageView alloc] initWithImage:room(renderer, theme)] autorelease];
  [room_ setContentMode:UIViewContentModeScaleAspectFit];
  [self addSubview:room_];
  panel_ = [[[UIView alloc] initWithFrame:CGRectMake(0,0,280,424)] autorelease];
  [self addSubview:panel_];
  [[self label:@"HELM" y:4 size:13] setTextColor:ink(theme_->brass)];
  // Separate runs also work on iOS 5, before UILabel supported attributed text.
  wordmark_ = [[[UIView alloc] initWithFrame:CGRectMake(20,30,240,36)] autorelease];
  [wordmark_ setIsAccessibilityElement:YES];
  [wordmark_ setAccessibilityLabel:@"refAInery"];
  [panel_ addSubview:wordmark_];
  CGFloat x = 0;
  for (NSString *part in [NSArray arrayWithObjects:@"ref", @"AI", @"nery", nil]) {
    UILabel *run = [[[UILabel alloc] initWithFrame:CGRectZero] autorelease];
    [run setBackgroundColor:[UIColor clearColor]];
    [run setFont:[UIFont boldSystemFontOfSize:29]];
    [run setTextColor:ink([part isEqualToString:@"AI"] ? theme_->brass : theme_->ink)];
    [run setText:part];
    [run sizeToFit];
    [run setFrame:CGRectMake(x,0,[run frame].size.width,36)];
    x = CGRectGetMaxX([run frame]);
    [wordmark_ addSubview:run];
  }
  title_ = [self label:@"Account" y:32 size:29];
  [title_ setFrame:CGRectMake(20,30,240,36)];
  [self label:@"Server URL" y:82 size:14];
  server_ = [self field:@"https://noc.example.com" y:108 secure:NO];
  [self label:@"Personal access token" y:160 size:14];
  token_ = [self field:@"rfn_…" y:186 secure:YES];
  message_ = [self label:nil y:236 size:13];
  [message_ setFrame:CGRectMake(20,236,240,54)];
  [message_ setFont:[UIFont systemFontOfSize:13]];
  [message_ setNumberOfLines:3];
  connect_ = [self button:nil frame:CGRectMake(20,298,240,46) color:theme_->soot action:@selector(connect)];
  [connect_ setAutoresizingMask:UIViewAutoresizingFlexibleWidth];
  [connect_ setBackgroundColor:ink(theme_->brass)];
  [[connect_ layer] setCornerRadius:9];
  back_ = [self button:@"Cancel" frame:CGRectMake(12,352,90,46) color:theme_->ink action:@selector(cancel)];
  forget_ = [self button:@"Sign Out" frame:CGRectMake(138,352,130,46) color:theme_->brass action:@selector(forget)];
  [forget_ setAutoresizingMask:UIViewAutoresizingFlexibleLeftMargin];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillChangeFrameNotification object:nil];
  [center addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillHideNotification object:nil];
  [self reload];
  return self;
}

- (void)dealloc
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  rf_noc_profile_clear(&pending_);
  [super dealloc];
}

- (void)layoutSubviews
{
  [super layoutSubviews];
  CGSize size = [self bounds].size;
  CGFloat w = MIN(408,size.width), h = saved_ ? 412 : 366;
  CGFloat space = size.height-keyboard_-h;
  CGFloat art = space >= 128 ? MIN(220,space-48) : 0;
  CGFloat y = MAX(keyboard_ ? 2 : 12,(space-art)/2);
  [room_ setFrame:CGRectMake((size.width-w)/2,y,w,art)];
  y += art;
  [panel_ setFrame:CGRectMake(floor((size.width-w)/2),floor(y),w,h)];
  [self setContentSize:CGSizeMake(size.width,y+h+20+keyboard_)];
}

- (void)revealField
{
  if (!keyboard_) return;
  UITextField *field = [token_ isFirstResponder] ? token_ : server_;
  CGRect rect = [field frame];
  rect.origin.y += [panel_ frame].origin.y-26;
  rect.size.height += keyboard_+34;
  [self scrollRectToVisible:rect animated:YES];
}

- (void)keyboard:(NSNotification *)note
{
  CGRect screen = [[[note userInfo] objectForKey:UIKeyboardFrameEndUserInfoKey] CGRectValue];
  CGRect local = [self convertRect:[[self window] convertRect:screen fromWindow:nil] fromView:[self window]];
  keyboard_ = [[note name] isEqual:UIKeyboardWillHideNotification] ? 0 :
    CGRectGetHeight(CGRectIntersection(local,[self bounds]));
  [self setNeedsLayout];
  [self layoutIfNeeded];
  [self revealField];
}

- (void)textFieldDidBeginEditing:(UITextField *)field
{
  (void)field;
  [self revealField];
}

- (BOOL)textFieldShouldReturn:(UITextField *)field
{
  if (field == server_) [token_ becomeFirstResponder];
  else [self connect];
  return NO;
}

- (void)notice:(NSString *)text
{
  [message_ setTextColor:ink(theme_->brass)];
  [message_ setText:text];
}

- (void)reload
{
  NSError *error = nil;
  AIKeychainStore *store = savedStore(&error);
  saved_ = store != nil;
  retry_ = !saved_ && [error code] != errSecItemNotFound;
  confirm_ = NO;
  [server_ setText:[store serverURLString]];
  [server_ setEnabled:!saved_ && !retry_];
  [token_ setText:nil];
  [token_ setEnabled:!retry_];
  [title_ setHidden:!saved_];
  [wordmark_ setHidden:saved_];
  [back_ setHidden:!saved_];
  [forget_ setHidden:!saved_];
  [forget_ setTitle:@"Sign Out" forState:UIControlStateNormal];
  [connect_ setEnabled:YES];
  [connect_ setAlpha:1];
  [connect_ setTitle:retry_ ? @"Try Again" : saved_ ? @"Update Token" : @"Connect" forState:UIControlStateNormal];
  [message_ setTextColor:ink(theme_->dim)];
  [message_ setText:saved_ ? @"A new token opens a separate cache. Sign out to change servers." :
    @"Connect to NOC to save the server and token in Keychain on this device."];
  if (retry_) [self notice:@"Keychain unavailable. Unlock this device and try again."];
  [self setNeedsLayout];
}

- (void)cancel
{
  if (confirm_) [self reload];
  else finished_ = YES;
}

- (void)forget
{
  [self endEditing:YES];
  if (!confirm_) {
    confirm_ = YES;
    [token_ setText:nil];
    [token_ setEnabled:NO];
    [connect_ setEnabled:NO];
    [connect_ setAlpha:0.4];
    [forget_ setTitle:@"Sign Out Now" forState:UIControlStateNormal];
    [self notice:@"Remove the Keychain entry? Cached data and unsent messages stay on this device."];
    return;
  }
  NSError *error = nil;
  if ([savedStore(&error) removeItemForKey:kAccount error:&error]) [self reload];
  else [self notice:@"Could not remove the Keychain entry. Try again."];
}

- (void)checked:(NSNumber *)result
{
  busy_ = NO;
  [panel_ setUserInteractionEnabled:YES];
  [connect_ setTitle:saved_ ? @"Update Token" : @"Connect" forState:UIControlStateNormal];
  long status = [result longValue];
  if (status == 200) {
    if (saveProfile(&pending_, saved_)) finished_ = YES;
    else [self notice:@"Could not save to Keychain. Unlock this device and retry."];
  } else if (status == 401 || status == 403) {
    [self notice:@"Access denied. Check your server and token."];
  } else {
    [self notice:@"Could not reach NOC. Check the HTTPS address and your connection."];
  }
  rf_noc_profile_clear(&pending_);
}

- (void)check:(id)unused
{
  (void)unused;
  @autoreleasepool {
    NSString *ca = [[NSBundle mainBundle] pathForResource:@"cacert" ofType:@"pem"];
    long status = rf_noc_profile_check(&pending_, [ca fileSystemRepresentation]);
    [self performSelectorOnMainThread:@selector(checked:) withObject:[NSNumber numberWithLong:status]
                         waitUntilDone:NO];
  }
}

- (void)connect
{
  if (busy_ || confirm_) return;
  if (retry_) { [self reload]; return; }
  [self endEditing:YES];
  NSCharacterSet *spaces = [NSCharacterSet whitespaceAndNewlineCharacterSet];
  NSString *origin = [[server_ text] stringByTrimmingCharactersInSet:spaces];
  NSString *token = [[token_ text] stringByTrimmingCharactersInSet:spaces];
  if (!rf_noc_profile_set(&pending_, [origin UTF8String], [token UTF8String])) {
    [self notice:@"Enter an HTTPS server without a path and a complete rfn_ token."];
    return;
  }
  busy_ = YES;
  [panel_ setUserInteractionEnabled:NO];
  [message_ setText:nil];
  [connect_ setTitle:@"Connecting…" forState:UIControlStateNormal];
  [NSThread detachNewThreadSelector:@selector(check:) toTarget:self withObject:nil];
}
@end

int rf_ios_account(SDL_Window *window, const RFTheme *editing)
{
  @autoreleasepool {
    RFNocProfile profile = {0};
    int found = rf_ios_credentials(&profile);
    rf_noc_profile_clear(&profile);
    if (!editing && found == 1) return 1;
    const RFTheme *theme = editing ? editing : &rf_after_hours;
    rf_ios_window_theme(window, theme);
    UIView *host = rf_ios_host_view(window);
    if (!host) return 0;
    RFAccountView *view = [[RFAccountView alloc] initWithFrame:[host bounds]
        theme:theme renderer:SDL_GetRenderer(window)];
    [host addSubview:view];
    BOOL quit = NO;
    while (![view finished] && !quit) {
      @autoreleasepool {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, 30) && event.type == SDL_QUIT) quit = YES;
      }
    }
    [view endEditing:YES];
    [view removeFromSuperview];
    [view release];
    return !quit;
  }
}
