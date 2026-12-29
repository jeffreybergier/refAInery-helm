/* Test translation unit: the original UIKit bridge still does the write. */
#define rf_ios_copy production_copy
#include "composer_original.m"
#undef rf_ios_copy

// @relation(RF-SWT-BUNK-UI, scope=range_start, role=Test)
int rf_ios_copy(const char *text)
{
  static unsigned attempt;
  int result = production_copy(text);
  NSString *expected = @"Snow 雪\nSecond line  ";
  NSString *actual = [[UIPasteboard generalPasteboard] string];
  BOOL ok = result && [actual isEqualToString:expected];
  NSString *path = [NSHomeDirectory() stringByAppendingPathComponent:
    [NSString stringWithFormat:@"Documents/copy-%u", ++attempt]];
  [(ok ? @"PASS" : @"FAIL") writeToFile:path atomically:YES
    encoding:NSUTF8StringEncoding error:NULL];
  return result;
}
// @relation(RF-SWT-BUNK-UI, scope=range_end)
