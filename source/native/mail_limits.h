#ifndef RF_MAIL_LIMITS_H
#define RF_MAIL_LIMITS_H

#include <string.h>

#define RF_MAIL_TRANSFER (25u * 1024 * 1024)
#define RF_MAIL_IMAGE (5u * 1024 * 1024)
#define RF_MAIL_TEXT (512u * 1024)
#define RF_MAIL_EDGE 2048

static inline int rf_mail_download_path(const char *path)
{
  static const char prefix[]="/api/mess/mail/attachment?";
  return !strncmp(path,prefix,sizeof prefix-1);
}
#endif
