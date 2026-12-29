#ifndef RF_IOS_PODCAST_NETWORK_H
#define RF_IOS_PODCAST_NETWORK_H
#import <SystemConfiguration/SystemConfiguration.h>
#import <SystemConfiguration/CaptiveNetwork.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdbool.h>

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
/* The build SDK predates Network.framework. Resolve this public API once on
 * iOS 12+, and retain the process-wide monitor for the life of the app. */
static int modern_wifi(int *out)
{
  static dispatch_once_t once;
  static void *monitor;
  static _Atomic int wifi = -1;
  dispatch_once(&once, ^{
    void *library = dlopen("/System/Library/Frameworks/Network.framework/Network", RTLD_LAZY | RTLD_LOCAL);
    if (!library) return;
    void *(*create)(void) = (void *(*)(void))dlsym(library, "nw_path_monitor_create");
    void (*set_queue)(void *, dispatch_queue_t) =
        (void (*)(void *, dispatch_queue_t))dlsym(library, "nw_path_monitor_set_queue");
    void (*set_handler)(void *, void (^)(void *)) =
        (void (*)(void *, void (^)(void *)))dlsym(library, "nw_path_monitor_set_update_handler");
    void (*start)(void *) = (void (*)(void *))dlsym(library, "nw_path_monitor_start");
    int (*status)(void *) = (int (*)(void *))dlsym(library, "nw_path_get_status");
    bool (*uses_type)(void *, int) = (bool (*)(void *, int))dlsym(library, "nw_path_uses_interface_type");
    if (!create || !set_queue || !set_handler || !start || !status || !uses_type ||
        !(monitor = create())) { dlclose(library); return; }
    set_queue(monitor, dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0));
    set_handler(monitor, ^(void *path) {
      /* Public Network.framework constants, unavailable in the build SDK. */
      enum { path_satisfied = 1, path_unsatisfied = 2, interface_wifi = 1 };
      int value = status(path);
      atomic_store_explicit(&wifi, value == path_satisfied ? (int)uses_type(path, interface_wifi) :
          value == path_unsatisfied ? 0 : -1, memory_order_relaxed);
    });
    start(monitor);
  });
  if (!monitor) return 0;
  *out = atomic_load_explicit(&wifi, memory_order_relaxed);
  return 1;
}

int rf_podcast_wifi(void)
{
  int wifi;
  if (modern_wifi(&wifi)) return wifi;

  struct sockaddr_in address = {.sin_len = sizeof address, .sin_family = AF_INET};
  SCNetworkReachabilityRef route =
      SCNetworkReachabilityCreateWithAddress(NULL, (const struct sockaddr *)&address);
  if (!route) return -1;
  SCNetworkReachabilityFlags flags = 0;
  Boolean known = SCNetworkReachabilityGetFlags(route, &flags);
  CFRelease(route);
  if (!known) return -1;
  if (!(flags & kSCNetworkReachabilityFlagsReachable) || (flags & kSCNetworkReachabilityFlagsIsWWAN))
    return 0;
  if (flags & kSCNetworkReachabilityFlagsConnectionRequired) return -1;

  /* Reachability alone does not distinguish Ethernet or VPN from Wi-Fi.
   * On legacy systems an associated Wi-Fi network is positive evidence. */
  CFArrayRef interfaces = CNCopySupportedInterfaces();
  if (!interfaces) return -1;
  wifi = -1;
  for (CFIndex i = 0; i < CFArrayGetCount(interfaces); ++i) {
    CFDictionaryRef network = CNCopyCurrentNetworkInfo(CFArrayGetValueAtIndex(interfaces, i));
    if (!network) continue;
    if (CFDictionaryContainsKey(network, kCNNetworkInfoKeySSID)) wifi = 1;
    CFRelease(network);
    if (wifi == 1) break;
  }
  CFRelease(interfaces);
  return wifi;
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)
#endif
