/* Forced include for the two Apple GCC 4.2 / Tiger slices only. */
#ifndef RF_MAC_LEGACY_H
#define RF_MAC_LEGACY_H
#include <stddef.h>

/* Keep the schema checks compile-time checks even in C99. */
#define RF_ASSERT_NAME_(n) rf_static_assert_##n
#define RF_ASSERT_NAME(n) RF_ASSERT_NAME_(n)
#define _Static_assert(test, message) \
  typedef char RF_ASSERT_NAME(__LINE__)[(test) ? 1 : -1]

/* md4c assumes every GNU compiler has the GCC 4.5 intrinsic. */
#define __builtin_unreachable() __builtin_trap()

static inline size_t rf_mac_strnlen(const char *text, size_t cap)
{
  size_t n = 0;
  while (n < cap && text[n]) ++n;
  return n;
}
#define strnlen rf_mac_strnlen
#endif
