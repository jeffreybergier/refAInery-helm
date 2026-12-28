#ifndef RF_DOCUMENT_IO_H
#define RF_DOCUMENT_IO_H
#include <emscripten.h>

/* Copy the string synchronously; the document may disappear before the
 * permission prompt resolves. Never report success on dispatch alone. */
EM_JS(int, document_write, (const char *text, unsigned token), {
  if (!navigator.clipboard || !navigator.clipboard.writeText) return -1;
  const operation = Module.rfCopy = {token: token, status: 0};
  try {
    navigator.clipboard.writeText(UTF8ToString(text)).then(
      () => operation.status = 1, () => operation.status = -1);
    return 0;
  } catch (_) { return -1; }
});

EM_JS(int, document_poll, (unsigned token), {
  const op = Module.rfCopy;
  return op && op.token === token ? op.status : -1;
});

EM_JS(int, document_external, (const char *url), {
  try {
    const target = new URL(UTF8ToString(url));
    window.open(target.href, "_blank", "noopener,noreferrer");
    return 1;
  } catch (_) { return 0; }
});
#endif
